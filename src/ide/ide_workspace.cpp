/**
 * @file    ide_workspace.cpp
 * @module  Boost.IDE.Work (BoostIDEWork.dll)
 * @purpose .bscx görsel proje manifestlerinin yapısal JSON biçiminde okunması ve
 *          diske yazılması (`boost_ide_load_manifest`, `boost_ide_save_manifest`) ile
 *          aktif Boost kaynak dosyalarının `cmp.exe` üzerinden EXE, GUI-EXE, DLL,
 *          BIB ve BCFMLZU (`_bin_`/`_hash_`/`w11`) hedeflerine derlenip çalıştırılması
 *          (`boost_ide_build_and_run_file`, `boost_ide_build_target`) işlevlerini saf
 *          C-ABI sınırında gerçekleştirir.
 *          Bağımlılıklar: <windows.h>, boost_ide.h, boost_utf.h.
 */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "boost_bcfmlzu.h"
#include "boost_ide.h"
#include "boost_utf.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace {

// Kaçak bir kullanıcı programının 16 GB RAM bütçesini tüketmesini önlemek için 1 MB günlük tavanı.
constexpr size_t kMaxCapturedLogBytes = 1024u * 1024u;
constexpr DWORD kCompileTimeoutMs = 60000u;
constexpr DWORD kRunTimeoutMs = 15000u;
constexpr size_t kMaxJsonDepth = 64u;

/**
 * @brief  Win32 çekirdek tutamaçlarını (HANDLE: boru, süreç, iş parçacığı) kapsam
 *         sonunda deterministik kapatan RAII sarmalayıcısı.
 * @note   Sahiplik (ownership): Tekil sahiplik; kopyalama yasaktır, taşıma noexcept'tir.
 */
class ScopedWinHandle {
public:
    ScopedWinHandle() noexcept = default;

    explicit ScopedWinHandle(HANDLE handle) noexcept
        : m_handle(handle) {}

    ~ScopedWinHandle() noexcept {
        Reset();
    }

    ScopedWinHandle(const ScopedWinHandle&) = delete;
    ScopedWinHandle& operator=(const ScopedWinHandle&) = delete;

    ScopedWinHandle(ScopedWinHandle&& other) noexcept
        : m_handle(other.m_handle) {
        other.m_handle = nullptr;
    }

    ScopedWinHandle& operator=(ScopedWinHandle&& other) noexcept {
        if (this != &other) {
            Reset();
            m_handle = other.m_handle;
            other.m_handle = nullptr;
        }
        return *this;
    }

    void Reset(HANDLE newHandle = nullptr) noexcept {
        if (m_handle != nullptr && m_handle != INVALID_HANDLE_VALUE) {
            CloseHandle(m_handle);
        }
        m_handle = newHandle;
    }

    HANDLE Get() const noexcept { return m_handle; }
    HANDLE* Put() noexcept {
        Reset();
        return &m_handle;
    }
    explicit operator bool() const noexcept {
        return m_handle != nullptr && m_handle != INVALID_HANDLE_VALUE;
    }

private:
    HANDLE m_handle = nullptr;
};

/**
 * @brief  Çok baytlı UTF-8 karakterlerini (Türkçe harfler vb.) ortasından kesmeden
 *         sabit boyutlu C karakter dizisine güvenli kopyalama yapar.
 */
void CopyUtf8Bounded(char* dst, size_t dstCap, std::string_view src) noexcept {
    if (dst == nullptr || dstCap == 0u) {
        return;
    }
    size_t len = std::min(src.size(), dstCap - 1u);
    // UTF-8 devam baytı (10xxxxxx) üzerinde bölünme oluşursa karakter sınırına geri çekilir.
    while (len > 0u && len < src.size() &&
           (static_cast<unsigned char>(src[len]) & 0xC0u) == 0x80u) {
        --len;
    }
    if (len > 0u) {
        std::memcpy(dst, src.data(), len);
    }
    dst[len] = '\0';
}

/**
 * @brief  UTF-8 metni UTF.dll üzerinden Windows UTF-16 geniş dizisine dönüştürür.
 */
bool Utf8ToWide(std::string_view utf8, std::wstring& outWide) {
    outWide.clear();
    if (utf8.empty()) {
        return true;
    }
    size_t required = 0u;
    if (boost_utf8_to_utf16(utf8.data(), utf8.size(), nullptr, 0u, &required) != BOOST_UTF_OK) {
        return false;
    }
    std::vector<uint16_t> buf(required + 1u, 0u);
    if (boost_utf8_to_utf16(utf8.data(), utf8.size(), buf.data(), buf.size(), &required) != BOOST_UTF_OK) {
        return false;
    }
    outWide.assign(reinterpret_cast<const wchar_t*>(buf.data()), required);
    return true;
}

/**
 * @brief  Windows UTF-16 geniş dizisini UTF.dll üzerinden UTF-8 metnine dönüştürür.
 */
bool WideToUtf8(std::wstring_view wide, std::string& outUtf8) {
    outUtf8.clear();
    if (wide.empty()) {
        return true;
    }
    const auto* raw16 = reinterpret_cast<const uint16_t*>(wide.data());
    size_t required = 0u;
    if (boost_utf16_to_utf8(raw16, wide.size(), nullptr, 0u, &required) != BOOST_UTF_OK) {
        return false;
    }
    std::vector<char> buf(required + 1u, '\0');
    if (boost_utf16_to_utf8(raw16, wide.size(), buf.data(), buf.size(), &required) != BOOST_UTF_OK) {
        return false;
    }
    outUtf8.assign(buf.data(), required);
    return true;
}

/**
 * @brief  Metni ASCII küçük harfe çevirir (anahtar ve uzantı karşılaştırmaları için).
 */
std::string ToLowerAscii(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (char ch : text) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    }
    return out;
}

/**
 * @brief  Manifest yapısını ticari Windows x64 + D3D11/AVX2 varsayılanlarıyla sıfırlar.
 */
void SetDefaultManifest(BoostManifestConfig& cfg) noexcept {
    std::memset(&cfg, 0, sizeof(cfg));
    CopyUtf8Bounded(cfg.app_name, sizeof(cfg.app_name), "BoostApp");
    CopyUtf8Bounded(cfg.version, sizeof(cfg.version), "1.0.0");
    CopyUtf8Bounded(cfg.target_arch, sizeof(cfg.target_arch), "x64");
    cfg.render_backend = 0; // BOOST_BACKEND_AUTO
    cfg.enable_gpu = 1;
    cfg.enable_cpu_fallback = 1;
    cfg.perm_filesystem = 1;
    cfg.perm_network = 0;
    cfg.perm_console = 1;
    cfg.win11_mica = 1;
}

/**
 * @brief  RFC 8259 JSON metin değişmezi için özel karakterleri kaçış dizisine çevirir.
 */
std::string EscapeJsonString(std::string_view input) {
    std::string out;
    out.reserve(input.size() + 8u);
    for (unsigned char ch : input) {
        switch (ch) {
            case '"':  out.append("\\\""); break;
            case '\\': out.append("\\\\"); break;
            case '\b': out.append("\\b"); break;
            case '\f': out.append("\\f"); break;
            case '\n': out.append("\\n"); break;
            case '\r': out.append("\\r"); break;
            case '\t': out.append("\\t"); break;
            default:
                if (ch < 0x20u) {
                    char hexBuf[8] = {};
                    std::snprintf(hexBuf, sizeof(hexBuf), "\\u%04X", static_cast<unsigned int>(ch));
                    out.append(hexBuf);
                } else {
                    out.push_back(static_cast<char>(ch));
                }
                break;
        }
    }
    return out;
}

/**
 * @brief  Ayrıştırılmış tekil JSON yaprak değerini ve türünü saklar.
 */
struct FlatJsonValue {
    enum class Kind : uint8_t {
        String = 0,
        Number = 1,
        Bool = 2,
        Null = 3
    };
    Kind kind = Kind::Null;
    std::string text;
};

/**
 * @brief  Harici paket kullanmadan RFC 8259 uyumlu .bscx JSON manifestlerini
 *         doğrulayan ve düzleştirilmiş anahtar haritasına çıkaran özyinelemeli
 *         inişli (recursive-descent) JSON ayrıştırıcısı.
 * @note   Sahiplik: Girdi metnini yalnızca salt-okunur string_view ile gözlemler.
 *         Thread-safety: Her çağrıda yerel örnek oluşturulur, tamamen güvenlidir.
 */
class ManifestJsonParser {
public:
    explicit ManifestJsonParser(std::string_view src) noexcept
        : m_src(src) {}

    bool Parse(std::unordered_map<std::string, FlatJsonValue>& outMap) {
        outMap.clear();
        SkipWhitespace();
        if (IsAtEnd() || Peek() != '{') {
            return false;
        }
        if (!ParseObject("", outMap, 0u)) {
            return false;
        }
        SkipWhitespace();
        return IsAtEnd();
    }

private:
    bool IsAtEnd() const noexcept { return m_pos >= m_src.size(); }

    char Peek(size_t offset = 0u) const noexcept {
        return (m_pos + offset < m_src.size()) ? m_src[m_pos + offset] : '\0';
    }

    char Advance() noexcept { return m_src[m_pos++]; }

    void SkipWhitespace() noexcept {
        while (!IsAtEnd()) {
            const char ch = Peek();
            if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') {
                ++m_pos;
            } else {
                break;
            }
        }
    }

    bool MatchLiteral(std::string_view lit) noexcept {
        if (m_pos + lit.size() > m_src.size()) {
            return false;
        }
        if (m_src.substr(m_pos, lit.size()) != lit) {
            return false;
        }
        m_pos += lit.size();
        return true;
    }

    bool ParseString(std::string& outStr) {
        if (Peek() != '"') {
            return false;
        }
        Advance();
        outStr.clear();
        while (!IsAtEnd()) {
            const char ch = Advance();
            if (ch == '"') {
                return true;
            }
            if (static_cast<unsigned char>(ch) < 0x20u) {
                return false;
            }
            if (ch == '\\') {
                if (IsAtEnd()) {
                    return false;
                }
                const char esc = Advance();
                switch (esc) {
                    case '"':  outStr.push_back('"'); break;
                    case '\\': outStr.push_back('\\'); break;
                    case '/':  outStr.push_back('/'); break;
                    case 'b':  outStr.push_back('\b'); break;
                    case 'f':  outStr.push_back('\f'); break;
                    case 'n':  outStr.push_back('\n'); break;
                    case 'r':  outStr.push_back('\r'); break;
                    case 't':  outStr.push_back('\t'); break;
                    case 'u': {
                        uint32_t cp = 0u;
                        for (int i = 0; i < 4; ++i) {
                            if (IsAtEnd() || std::isxdigit(static_cast<unsigned char>(Peek())) == 0) {
                                return false;
                            }
                            const char h = Advance();
                            cp <<= 4u;
                            if (h >= '0' && h <= '9') {
                                cp |= static_cast<uint32_t>(h - '0');
                            } else if (h >= 'a' && h <= 'f') {
                                cp |= static_cast<uint32_t>(10 + (h - 'a'));
                            } else {
                                cp |= static_cast<uint32_t>(10 + (h - 'A'));
                            }
                        }
                        if (cp <= 0x7Fu) {
                            outStr.push_back(static_cast<char>(cp));
                        } else if (cp <= 0x7FFu) {
                            outStr.push_back(static_cast<char>(0xC0u | (cp >> 6u)));
                            outStr.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
                        } else {
                            outStr.push_back(static_cast<char>(0xE0u | (cp >> 12u)));
                            outStr.push_back(static_cast<char>(0x80u | ((cp >> 6u) & 0x3Fu)));
                            outStr.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
                        }
                        break;
                    }
                    default:
                        return false;
                }
            } else {
                outStr.push_back(ch);
            }
        }
        return false;
    }

    bool ParseNumber(std::string& outNum) {
        const size_t start = m_pos;
        if (Peek() == '-') {
            Advance();
        }
        if (IsAtEnd() || std::isdigit(static_cast<unsigned char>(Peek())) == 0) {
            return false;
        }
        if (Peek() == '0') {
            Advance();
        } else {
            while (!IsAtEnd() && std::isdigit(static_cast<unsigned char>(Peek())) != 0) {
                Advance();
            }
        }
        if (Peek() == '.') {
            Advance();
            if (IsAtEnd() || std::isdigit(static_cast<unsigned char>(Peek())) == 0) {
                return false;
            }
            while (!IsAtEnd() && std::isdigit(static_cast<unsigned char>(Peek())) != 0) {
                Advance();
            }
        }
        if (Peek() == 'e' || Peek() == 'E') {
            Advance();
            if (Peek() == '+' || Peek() == '-') {
                Advance();
            }
            if (IsAtEnd() || std::isdigit(static_cast<unsigned char>(Peek())) == 0) {
                return false;
            }
            while (!IsAtEnd() && std::isdigit(static_cast<unsigned char>(Peek())) != 0) {
                Advance();
            }
        }
        outNum.assign(m_src.substr(start, m_pos - start));
        return true;
    }

    bool ParseValue(
        const std::string& path,
        std::unordered_map<std::string, FlatJsonValue>& outMap,
        size_t depth
    ) {
        if (depth > kMaxJsonDepth) {
            return false;
        }
        SkipWhitespace();
        if (IsAtEnd()) {
            return false;
        }
        const char ch = Peek();
        if (ch == '{') {
            return ParseObject(path, outMap, depth + 1u);
        }
        if (ch == '[') {
            return ParseArray(path, outMap, depth + 1u);
        }
        if (ch == '"') {
            std::string strVal;
            if (!ParseString(strVal)) {
                return false;
            }
            outMap[ToLowerAscii(path)] = FlatJsonValue{ FlatJsonValue::Kind::String, std::move(strVal) };
            return true;
        }
        if (ch == '-' || std::isdigit(static_cast<unsigned char>(ch)) != 0) {
            std::string numVal;
            if (!ParseNumber(numVal)) {
                return false;
            }
            outMap[ToLowerAscii(path)] = FlatJsonValue{ FlatJsonValue::Kind::Number, std::move(numVal) };
            return true;
        }
        if (MatchLiteral("true")) {
            outMap[ToLowerAscii(path)] = FlatJsonValue{ FlatJsonValue::Kind::Bool, "true" };
            return true;
        }
        if (MatchLiteral("false")) {
            outMap[ToLowerAscii(path)] = FlatJsonValue{ FlatJsonValue::Kind::Bool, "false" };
            return true;
        }
        if (MatchLiteral("null")) {
            outMap[ToLowerAscii(path)] = FlatJsonValue{ FlatJsonValue::Kind::Null, "null" };
            return true;
        }
        return false;
    }

    bool ParseObject(
        const std::string& prefix,
        std::unordered_map<std::string, FlatJsonValue>& outMap,
        size_t depth
    ) {
        if (depth > kMaxJsonDepth || Peek() != '{') {
            return false;
        }
        Advance();
        SkipWhitespace();
        if (Peek() == '}') {
            Advance();
            return true;
        }
        while (true) {
            SkipWhitespace();
            std::string key;
            if (!ParseString(key)) {
                return false;
            }
            SkipWhitespace();
            if (Peek() != ':') {
                return false;
            }
            Advance();
            const std::string childPath = prefix.empty() ? key : (prefix + "." + key);
            if (!ParseValue(childPath, outMap, depth + 1u)) {
                return false;
            }
            SkipWhitespace();
            if (Peek() == ',') {
                Advance();
                continue;
            }
            if (Peek() == '}') {
                Advance();
                return true;
            }
            return false;
        }
    }

    bool ParseArray(
        const std::string& prefix,
        std::unordered_map<std::string, FlatJsonValue>& outMap,
        size_t depth
    ) {
        if (depth > kMaxJsonDepth || Peek() != '[') {
            return false;
        }
        Advance();
        SkipWhitespace();
        if (Peek() == ']') {
            Advance();
            return true;
        }
        size_t index = 0u;
        while (true) {
            const std::string elemPath = prefix + "[" + std::to_string(index++) + "]";
            if (!ParseValue(elemPath, outMap, depth + 1u)) {
                return false;
            }
            SkipWhitespace();
            if (Peek() == ',') {
                Advance();
                continue;
            }
            if (Peek() == ']') {
                Advance();
                return true;
            }
            return false;
        }
    }

    std::string_view m_src;
    size_t m_pos = 0u;
};

void ReadFlagFromMap(
    const std::unordered_map<std::string, FlatJsonValue>& map,
    std::initializer_list<const char*> keys,
    int32_t& outFlag
) noexcept {
    for (const char* key : keys) {
        const auto it = map.find(key);
        if (it == map.end()) {
            continue;
        }
        const std::string lowered = ToLowerAscii(it->second.text);
        if (lowered == "true" || lowered == "1" || lowered == "yes" || lowered == "on") {
            outFlag = 1;
            return;
        }
        if (lowered == "false" || lowered == "0" || lowered == "no" || lowered == "off") {
            outFlag = 0;
            return;
        }
    }
}

void ReadStringFromMap(
    const std::unordered_map<std::string, FlatJsonValue>& map,
    std::initializer_list<const char*> keys,
    char* dst,
    size_t dstCap
) noexcept {
    for (const char* key : keys) {
        const auto it = map.find(key);
        if (it != map.end() && it->second.kind != FlatJsonValue::Kind::Null) {
            CopyUtf8Bounded(dst, dstCap, it->second.text);
            return;
        }
    }
}

void ReadRenderBackendFromMap(
    const std::unordered_map<std::string, FlatJsonValue>& map,
    int32_t& outBackend
) noexcept {
    const std::array<const char*, 4> keys = {
        "render.backend_id",
        "render.backend",
        "render_backend",
        "backend"
    };
    for (const char* key : keys) {
        const auto it = map.find(key);
        if (it == map.end()) {
            continue;
        }
        const std::string lowered = ToLowerAscii(it->second.text);
        if (lowered == "0" || lowered == "auto") {
            outBackend = 0;
            return;
        }
        if (lowered == "1" || lowered == "gpu" || lowered == "d3d11" || lowered == "d3d11_gpu") {
            outBackend = 1;
            return;
        }
        if (lowered == "2" || lowered == "cpu" || lowered == "software" || lowered == "cpu_software") {
            outBackend = 2;
            return;
        }
    }
}

/**
 * @brief  Windows CommandLineToArgvW kurallarına göre argümanı güvenle çift tırnaklar;
 *         sondaki ters eğik çizginin (\" tuzağı) komut satırını bozmasını önler.
 */
std::wstring QuoteWindowsArg(std::wstring_view arg) {
    std::wstring out;
    out.reserve(arg.size() + 4u);
    out.push_back(L'"');

    size_t backslashCount = 0u;
    for (wchar_t ch : arg) {
        if (ch == L'\\') {
            ++backslashCount;
        } else if (ch == L'"') {
            out.append(backslashCount * 2u + 1u, L'\\');
            out.push_back(L'"');
            backslashCount = 0u;
        } else {
            if (backslashCount > 0u) {
                out.append(backslashCount, L'\\');
                backslashCount = 0u;
            }
            out.push_back(ch);
        }
    }
    if (backslashCount > 0u) {
        out.append(backslashCount * 2u, L'\\');
    }
    out.push_back(L'"');
    return out;
}

std::filesystem::path GetCurrentModuleDirectory() {
    HMODULE selfModule = nullptr;
    const BOOL ok = GetModuleHandleExW(
        GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCWSTR>(&GetCurrentModuleDirectory),
        &selfModule
    );
    if (ok == FALSE || selfModule == nullptr) {
        return {};
    }
    std::wstring buf(MAX_PATH, L'\0');
    for (;;) {
        const DWORD len = GetModuleFileNameW(selfModule, buf.data(), static_cast<DWORD>(buf.size()));
        if (len == 0u) {
            return {};
        }
        if (len < static_cast<DWORD>(buf.size()) - 1u) {
            buf.resize(len);
            return std::filesystem::path(buf).parent_path();
        }
        buf.resize(buf.size() * 2u);
    }
}

std::filesystem::path GetProcessExeDirectory() {
    std::wstring buf(MAX_PATH, L'\0');
    for (;;) {
        const DWORD len = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
        if (len == 0u) {
            return {};
        }
        if (len < static_cast<DWORD>(buf.size()) - 1u) {
            buf.resize(len);
            return std::filesystem::path(buf).parent_path();
        }
        buf.resize(buf.size() * 2u);
    }
}

/**
 * @brief  cmp.exe yolunu verilen açık yol, yürütülebilir dizini, DLL dizini, çalışma
 *         dizini ve PATH sırasıyla çözümler.
 */
bool ResolveCmpExecutable(const char* explicitPathUtf8, std::filesystem::path& outPath) {
    std::error_code ec;
    if (explicitPathUtf8 != nullptr && explicitPathUtf8[0] != '\0') {
        std::wstring explicitWide;
        if (Utf8ToWide(explicitPathUtf8, explicitWide)) {
            std::filesystem::path candidate(explicitWide);
            if (std::filesystem::is_regular_file(candidate, ec)) {
                outPath = std::move(candidate);
                return true;
            }
        }
    }

    const std::array<std::filesystem::path, 4> searchDirs = {
        GetProcessExeDirectory(),
        GetCurrentModuleDirectory(),
        std::filesystem::current_path(ec),
        std::filesystem::path(L"C:\\Boost\\build")
    };

    for (const auto& dir : searchDirs) {
        if (dir.empty()) {
            continue;
        }
        const std::filesystem::path candidate = dir / L"cmp.exe";
        ec.clear();
        if (std::filesystem::is_regular_file(candidate, ec)) {
            outPath = candidate;
            return true;
        }
    }

    std::wstring foundPath(MAX_PATH, L'\0');
    const DWORD foundLen = SearchPathW(
        nullptr,
        L"cmp.exe",
        nullptr,
        static_cast<DWORD>(foundPath.size()),
        foundPath.data(),
        nullptr
    );
    if (foundLen > 0u && foundLen < static_cast<DWORD>(foundPath.size())) {
        foundPath.resize(foundLen);
        outPath = std::filesystem::path(foundPath);
        return true;
    }

    return false;
}

/**
 * @brief  Alt süreci CreateProcessW ve yönlendirilmiş anonim boru (anonymous pipe) ile
 *         penceresiz (CREATE_NO_WINDOW) yürütür, standart çıktı + hata akışını kilitlenme
 *         (pipe deadlock) olmadan zaman aşımı güvencesiyle toplar.
 */
bool RunProcessCaptured(
    const std::wstring& exePath,
    const std::wstring& commandLine,
    const std::wstring& workingDir,
    DWORD timeoutMs,
    std::string& outOutput,
    DWORD& outExitCode,
    std::string& outError
) {
    outOutput.clear();
    outExitCode = 1u;
    outError.clear();

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = static_cast<DWORD>(sizeof(sa));
    sa.bInheritHandle = TRUE;
    sa.lpSecurityDescriptor = nullptr;

    ScopedWinHandle readPipe;
    ScopedWinHandle writePipe;
    if (CreatePipe(readPipe.Put(), writePipe.Put(), &sa, 0u) == FALSE) {
        outError = "Standart çıktı borusu (CreatePipe) oluşturulamadı.";
        return false;
    }

    // Okuma ucu alt sürece miras bırakılmaz; böylece çocuk çıkınca EOF kesin algılanır.
    SetHandleInformation(readPipe.Get(), HANDLE_FLAG_INHERIT, 0u);

    STARTUPINFOW si{};
    si.cb = static_cast<DWORD>(sizeof(si));
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = writePipe.Get();
    si.hStdError = writePipe.Get();
    si.hStdInput = nullptr;

    PROCESS_INFORMATION pi{};
    std::wstring mutableCmd(commandLine);
    const wchar_t* workDirPtr = workingDir.empty() ? nullptr : workingDir.c_str();

    const BOOL started = CreateProcessW(
        exePath.empty() ? nullptr : exePath.c_str(),
        mutableCmd.data(),
        nullptr,
        nullptr,
        TRUE,
        CREATE_NO_WINDOW,
        nullptr,
        workDirPtr,
        &si,
        &pi
    );

    // Ebeveyn süreçteki yazma ucu hemen kapatılır (aksi hâlde boru sonsuza kadar açık kalır).
    writePipe.Reset();

    if (started == FALSE) {
        const DWORD err = GetLastError();
        outError = "CreateProcessW başarısız oldu (Win32 hata kodu: " + std::to_string(err) + ").";
        return false;
    }

    ScopedWinHandle childProc(pi.hProcess);
    ScopedWinHandle childThread(pi.hThread);

    const ULONGLONG startTick = GetTickCount64();
    std::array<char, 4096> chunk{};
    bool timedOut = false;

    for (;;) {
        DWORD available = 0u;
        const BOOL peekOk = PeekNamedPipe(readPipe.Get(), nullptr, 0u, nullptr, &available, nullptr);
        if (peekOk != FALSE && available > 0u) {
            const DWORD toRead = std::min<DWORD>(available, static_cast<DWORD>(chunk.size()));
            DWORD bytesRead = 0u;
            if (ReadFile(readPipe.Get(), chunk.data(), toRead, &bytesRead, nullptr) != FALSE && bytesRead > 0u) {
                if (outOutput.size() < kMaxCapturedLogBytes) {
                    const size_t room = kMaxCapturedLogBytes - outOutput.size();
                    outOutput.append(chunk.data(), std::min<size_t>(room, static_cast<size_t>(bytesRead)));
                }
            }
            continue;
        }

        const DWORD waitRes = WaitForSingleObject(childProc.Get(), 15u);
        if (waitRes == WAIT_OBJECT_0) {
            for (;;) {
                DWORD remAvail = 0u;
                if (PeekNamedPipe(readPipe.Get(), nullptr, 0u, nullptr, &remAvail, nullptr) == FALSE || remAvail == 0u) {
                    break;
                }
                const DWORD toRead = std::min<DWORD>(remAvail, static_cast<DWORD>(chunk.size()));
                DWORD bytesRead = 0u;
                if (ReadFile(readPipe.Get(), chunk.data(), toRead, &bytesRead, nullptr) == FALSE || bytesRead == 0u) {
                    break;
                }
                if (outOutput.size() < kMaxCapturedLogBytes) {
                    const size_t room = kMaxCapturedLogBytes - outOutput.size();
                    outOutput.append(chunk.data(), std::min<size_t>(room, static_cast<size_t>(bytesRead)));
                }
            }
            break;
        }

        const ULONGLONG elapsed = GetTickCount64() - startTick;
        if (elapsed >= static_cast<ULONGLONG>(timeoutMs)) {
            timedOut = true;
            TerminateProcess(childProc.Get(), 124u);
            WaitForSingleObject(childProc.Get(), 2000u);
            break;
        }
    }

    if (timedOut) {
        outExitCode = 124u;
        outError = "Süreç zaman aşımına uğradı ve sonlandırıldı (" + std::to_string(timeoutMs) + " ms).";
        return false;
    }

    if (GetExitCodeProcess(childProc.Get(), &outExitCode) == FALSE) {
        outExitCode = 1u;
    }
    return true;
}

/**
 * @brief  Derleme çıktıları için proje içi `build/` klasörünü hazırlar; salt-okunur
 *         dizinlerde güvenli olarak sistem geçici klasörüne (temp/BoostIDEBuild) döner.
 */
std::filesystem::path ResolveBuildOutputDirectory(const std::filesystem::path& inputPath) {
    std::error_code ec;
    const std::filesystem::path projectBuild = inputPath.parent_path() / L"build";
    if (std::filesystem::is_directory(projectBuild, ec) || std::filesystem::create_directories(projectBuild, ec)) {
        return projectBuild;
    }
    ec.clear();
    const std::filesystem::path fallbackDir = std::filesystem::temp_directory_path(ec) / L"BoostIDEBuild";
    ec.clear();
    std::filesystem::create_directories(fallbackDir, ec);
    return fallbackDir;
}

void AppendWithNewline(std::string& log, std::string_view chunk) {
    if (chunk.empty()) {
        return;
    }
    log.append(chunk);
    if (log.back() != '\n') {
        log.push_back('\n');
    }
}

constexpr int32_t kBuildKindLinuxElf64 = 5;
constexpr int32_t kBuildKindMacosMacho64 = 6;

const char* BuildKindLabel(int32_t buildKind) noexcept {
    switch (buildKind) {
        case BOOST_IDE_BUILD_EXE:     return "Windows EXE (PE64 Derle ve Çalıştır)";
        case BOOST_IDE_BUILD_GUI_EXE: return "Windows GUI EXE (.bst + .bsd)";
        case BOOST_IDE_BUILD_DLL:     return "Windows DLL (Paylaşımlı Kütüphane)";
        case BOOST_IDE_BUILD_BIB:     return "BIB (Boost Ara İkili Paket)";
        case BOOST_IDE_BUILD_BCFMLZU: return "BCFMLZU (_bin_ / _hash_ / w11)";
        case kBuildKindLinuxElf64:    return "Linux ELF64 (x86-64 Çapraz Platform)";
        case kBuildKindMacosMacho64:  return "macOS Mach-O64 (x86-64 Çapraz Platform)";
        default:                      return "Bilinmeyen Hedef";
    }
}

/**
 * @brief  BoostCrossTarget.dll kütüphanesini çalışma zamanında dinamik yükleyerek
 *         Linux ELF64 / macOS Mach-O64 üretimi ve PE64/ELF64/MACH-O64 başlık
 *         doğrulaması için güvenli C-ABI köprüsü sağlar.
 * @note   Sahiplik: HMODULE kapsam sonunda FreeLibrary ile serbest bırakılır.
 */
class ScopedCrossTargetDll {
public:
    using EmitFn = int32_t (*)(const uint8_t*, size_t, const char*, char*, size_t);
    using VerifyFn = int32_t (*)(const char*, char*, size_t);

    ScopedCrossTargetDll() noexcept {
        const std::array<std::filesystem::path, 3> dirs = {
            GetProcessExeDirectory(),
            GetCurrentModuleDirectory(),
            std::filesystem::path(L"C:\\Boost\\build")
        };
        for (const auto& dir : dirs) {
            if (dir.empty()) {
                continue;
            }
            const std::filesystem::path cand = dir / L"BoostCrossTarget.dll";
            m_mod = LoadLibraryW(cand.c_str());
            if (m_mod != nullptr) {
                break;
            }
        }
        if (m_mod == nullptr) {
            m_mod = LoadLibraryW(L"BoostCrossTarget.dll");
        }
        if (m_mod != nullptr) {
            m_emitLinux = reinterpret_cast<EmitFn>(GetProcAddress(m_mod, "boost_cross_emit_linux_elf64"));
            m_emitMacos = reinterpret_cast<EmitFn>(GetProcAddress(m_mod, "boost_cross_emit_macos_macho64"));
            m_verifyBin = reinterpret_cast<VerifyFn>(GetProcAddress(m_mod, "boost_cross_verify_binary"));
        }
    }

    ~ScopedCrossTargetDll() noexcept {
        if (m_mod != nullptr) {
            FreeLibrary(m_mod);
            m_mod = nullptr;
        }
    }

    ScopedCrossTargetDll(const ScopedCrossTargetDll&) = delete;
    ScopedCrossTargetDll& operator=(const ScopedCrossTargetDll&) = delete;

    bool IsLoaded() const noexcept { return m_mod != nullptr; }
    EmitFn EmitLinux() const noexcept { return m_emitLinux; }
    EmitFn EmitMacos() const noexcept { return m_emitMacos; }
    VerifyFn VerifyBinary() const noexcept { return m_verifyBin; }

private:
    HMODULE m_mod = nullptr;
    EmitFn m_emitLinux = nullptr;
    EmitFn m_emitMacos = nullptr;
    VerifyFn m_verifyBin = nullptr;
};

/**
 * @brief  Verilen dosya `.bst` değilse (.bsd/.bsa/.bscx), aynı klasördeki ana `.bst`
 *         giriş dosyasını öncelik sırasına (`main.bst` > `yeni.bst` > `app.bst` > ilk `.bst`)
 *         göre deterministik olarak çözümler.
 * @param  inputPath   Kullanıcının aktif sekmesindeki dosya yolu.
 * @param  outBstPath  Çözümlenen `.bst` giriş dosyasının tam yolu.
 * @return Geçerli bir `.bst` dosyası bulunduysa true, aksi halde false.
 */
bool ResolveProjectEntryBst(
    const std::filesystem::path& inputPath,
    std::filesystem::path& outBstPath
) {
    std::string extUtf8;
    if (WideToUtf8(inputPath.extension().wstring(), extUtf8) && ToLowerAscii(extUtf8) == ".bst") {
        outBstPath = inputPath;
        return true;
    }

    const std::filesystem::path parentDir = inputPath.parent_path();
    if (parentDir.empty()) {
        return false;
    }

    std::error_code ec;
    if (!std::filesystem::is_directory(parentDir, ec)) {
        return false;
    }

    // Öncelik sırası: main.bst > yeni.bst > app.bst > alfabetik ilk .bst.
    const std::array<const wchar_t*, 3> preferredNames = {
        L"main.bst",
        L"yeni.bst",
        L"app.bst"
    };
    for (const wchar_t* name : preferredNames) {
        const std::filesystem::path cand = parentDir / name;
        ec.clear();
        if (std::filesystem::is_regular_file(cand, ec)) {
            outBstPath = cand;
            return true;
        }
    }

    std::vector<std::filesystem::path> allBst;
    ec.clear();
    for (const auto& entry : std::filesystem::directory_iterator(parentDir, ec)) {
        if (ec) {
            break;
        }
        std::error_code fEc;
        if (!entry.is_regular_file(fEc)) {
            continue;
        }
        std::string candExt;
        if (WideToUtf8(entry.path().extension().wstring(), candExt) && ToLowerAscii(candExt) == ".bst") {
            allBst.push_back(entry.path());
        }
    }
    if (allBst.empty()) {
        return false;
    }

    std::sort(allBst.begin(), allBst.end(), [](const std::filesystem::path& a, const std::filesystem::path& b) {
        std::string sa;
        std::string sb;
        WideToUtf8(a.filename().wstring(), sa);
        WideToUtf8(b.filename().wstring(), sb);
        return ToLowerAscii(sa) < ToLowerAscii(sb);
    });
    outBstPath = allBst.front();
    return true;
}

/**
 * @brief  Hedef `.bst` dosyasının `use "...bsd"` bildirimi içerip içermediğini denetler.
 * @note   Satır içi `//` yorumları ayıklanarak yalnızca etkin kod satırları incelenir;
 *         böylece yorum satırına alınmış `use` ifadeleri yanlış GUI geçişi tetiklemez.
 */
bool FileUsesBsdScreen(const std::filesystem::path& bstPath) {
    std::ifstream ifs(bstPath, std::ios::binary);
    if (!ifs.is_open()) {
        return false;
    }

    std::string line;
    while (std::getline(ifs, line)) {
        const size_t commentPos = line.find("//");
        if (commentPos != std::string::npos) {
            line.erase(commentPos);
        }
        const std::string low = ToLowerAscii(line);
        const size_t usePos = low.find("use");
        if (usePos == std::string::npos) {
            continue;
        }
        // `use` kelimesinin bağımsız bir anahtar sözcük olduğunu doğrula (ör. `user` elenir).
        if (usePos > 0u) {
            const unsigned char prev = static_cast<unsigned char>(low[usePos - 1u]);
            if (std::isalnum(prev) != 0 || prev == '_') {
                continue;
            }
        }
        const size_t afterUse = usePos + 3u;
        if (afterUse >= low.size() || (low[afterUse] != ' ' && low[afterUse] != '\t' && low[afterUse] != '"')) {
            continue;
        }
        const size_t q0 = low.find('"', afterUse);
        if (q0 == std::string::npos) {
            continue;
        }
        const size_t q1 = low.find('"', q0 + 1u);
        if (q1 == std::string::npos || q1 <= q0 + 4u) {
            continue;
        }
        const std::string_view quoted(low.data() + q0 + 1u, q1 - q0 - 1u);
        if (quoted.size() >= 4u && quoted.substr(quoted.size() - 4u) == ".bsd") {
            return true;
        }
    }
    return false;
}

/**
 * @brief  Üretilen Windows GUI uygulamasını (`_gui.exe`) gerçek pencereli süreç olarak
 *         başlatır; IDE derleme iş parçacığını kilitlemeden ilk 150 ms içinde erken çökme
 *         olup olmadığını denetler.
 */
bool LaunchGuiProcessDetached(
    const std::wstring& exePath,
    const std::wstring& workingDir,
    DWORD& outPid,
    DWORD& outEarlyExitCode,
    bool& outExitedEarly,
    std::string& outError
) {
    outPid = 0u;
    outEarlyExitCode = 0u;
    outExitedEarly = false;
    outError.clear();

    STARTUPINFOW si{};
    si.cb = static_cast<DWORD>(sizeof(si));
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_SHOWNORMAL;

    PROCESS_INFORMATION pi{};
    std::wstring cmdLine = QuoteWindowsArg(exePath);
    const wchar_t* workDirPtr = workingDir.empty() ? nullptr : workingDir.c_str();

    const BOOL ok = CreateProcessW(
        exePath.c_str(),
        cmdLine.data(),
        nullptr,
        nullptr,
        FALSE,
        0u,
        nullptr,
        workDirPtr,
        &si,
        &pi
    );
    if (ok == FALSE) {
        outError = "GUI uygulaması başlatılamadı (Win32 hata kodu: " + std::to_string(GetLastError()) + ").";
        return false;
    }

    ScopedWinHandle proc(pi.hProcess);
    ScopedWinHandle thr(pi.hThread);
    outPid = pi.dwProcessId;

    // İlk 150 ms beklenerek eksik DLL veya anında çökme durumu yakalanır; uygulama açık
    // kalmaya devam ederse WAIT_TIMEOUT ile IDE akışı serbest bırakılır.
    const DWORD waitRes = WaitForSingleObject(proc.Get(), 150u);
    if (waitRes == WAIT_OBJECT_0) {
        outExitedEarly = true;
        if (GetExitCodeProcess(proc.Get(), &outEarlyExitCode) == FALSE) {
            outEarlyExitCode = 1u;
        }
    }
    return true;
}

/**
 * @brief  Derleme sonrası üretilen ana çıktı (`.exe`/`.dll`/`.bib`), yerel `boostcode.bib`,
 *         çalışma zamanı DLL'leri ve BCFMLZU yan ürünlerinin (`_bin_`, `_hash_`, `w11`)
 *         yol ve boyut özetini Çıktı Konsolu günlüğüne ekler.
 */
void AppendArtifactSummary(
    std::string& fullLog,
    const std::filesystem::path& outDir,
    const std::filesystem::path& inputDir,
    const std::filesystem::path& primaryArtifact
) {
    std::error_code ec;
    auto logFileEntry = [&](const char* tag, const std::filesystem::path& p) {
        ec.clear();
        if (!std::filesystem::is_regular_file(p, ec)) {
            return;
        }
        std::string utf8Path;
        WideToUtf8(p.wstring(), utf8Path);
        ec.clear();
        const uintmax_t sz = std::filesystem::file_size(p, ec);
        fullLog.append("[Boost Çıktı] ");
        fullLog.append(tag);
        fullLog.append(": ");
        fullLog.append(utf8Path);
        fullLog.append(" (");
        fullLog.append(std::to_string(sz));
        fullLog.append(" bayt)\n");
    };

    logFileEntry("Ana Çıktı", primaryArtifact);

    // exe.dll yerel PE64 derlemesinin ürettiği boostcode.bib (ana çıktı zaten boostcode.bib değilse)
    const std::filesystem::path sidecarBib = outDir / L"boostcode.bib";
    ec.clear();
    if (std::filesystem::is_regular_file(sidecarBib, ec) &&
        !std::filesystem::equivalent(sidecarBib, primaryArtifact, ec)) {
        logFileEntry("boostcode.bib", sidecarBib);
    }

    // BCFMLZU uzantısız paket dosyaları (_bin_, _hash_, w11)
    const std::array<std::pair<const char*, const wchar_t*>, 3> sidecars = {{
        { "_bin_",  L"_bin_"  },
        { "_hash_", L"_hash_" },
        { "w11",    L"w11"    }
    }};
    for (const auto& [label, fileName] : sidecars) {
        const std::filesystem::path inOut = outDir / fileName;
        ec.clear();
        if (std::filesystem::is_regular_file(inOut, ec)) {
            logFileEntry(label, inOut);
        } else {
            const std::filesystem::path inSrc = inputDir / fileName;
            ec.clear();
            if (std::filesystem::is_regular_file(inSrc, ec)) {
                logFileEntry(label, inSrc);
            }
        }
    }

    // Yerel PE64 çıktısının yanına kopyalanan çalışma zamanı DLL'lerini özetle
    const std::array<const wchar_t*, 3> runtimeDlls = {
        L"boostmain.dll",
        L"boost45.dll",
        L"boosthybrid.dll"
    };
    std::string deployedRuntimes;
    for (const wchar_t* dllName : runtimeDlls) {
        ec.clear();
        if (std::filesystem::is_regular_file(outDir / dllName, ec)) {
            std::string dllUtf8;
            if (WideToUtf8(dllName, dllUtf8)) {
                if (!deployedRuntimes.empty()) {
                    deployedRuntimes.append(", ");
                }
                deployedRuntimes.append(dllUtf8);
            }
        }
    }
    if (!deployedRuntimes.empty()) {
        fullLog.append("[Boost Çıktı] Çalışma Zamanı DLL'leri: ");
        fullLog.append(deployedRuntimes);
        fullLog.push_back('\n');
    }
}

/// @brief `_bin_` BCFMLZU paketinin ilk 7 baytının `BOOST_BCFMLZU_MAGIC` ("BCFMLZU") ile
///        başladığını harici DLL çağrısı olmadan sıfır-maliyetli dosya okumasıyla doğrular.
bool VerifyBcfmlzuMagicHeader(const std::filesystem::path& binPath) noexcept {
    try {
        std::ifstream ifs(binPath, std::ios::binary);
        if (!ifs.is_open()) {
            return false;
        }
        char magicBuf[8] = {};
        ifs.read(magicBuf, 7);
        if (ifs.gcount() < 7) {
            return false;
        }
        return std::memcmp(magicBuf, BOOST_BCFMLZU_MAGIC, 7u) == 0;
    } catch (...) {
        return false;
    }
}

/// @brief QueryPerformanceCounter ile milisaniye cinsinden geçen süreyi hesaplar.
double MeasureElapsedMs(LARGE_INTEGER start, LARGE_INTEGER end, LARGE_INTEGER freq) noexcept {
    if (freq.QuadPart <= 0) {
        return 0.0;
    }
    return (static_cast<double>(end.QuadPart - start.QuadPart) * 1000.0) /
           static_cast<double>(freq.QuadPart);
}

} // namespace

BOOST_EXTERN_C_BEGIN

BOOST_IDE_WORK_API int32_t boost_ide_load_manifest(
    const char* path_utf8,
    BoostManifestConfig* out_cfg
) {
    try {
        if (path_utf8 == nullptr || path_utf8[0] == '\0' || out_cfg == nullptr) {
            return -1;
        }

        SetDefaultManifest(*out_cfg);

        std::wstring widePath;
        if (!Utf8ToWide(path_utf8, widePath)) {
            return -2;
        }

        std::ifstream ifs(std::filesystem::path(widePath), std::ios::binary);
        if (!ifs.is_open()) {
            return -2;
        }

        std::ostringstream ss;
        ss << ifs.rdbuf();
        if (ifs.bad()) {
            return -2;
        }
        std::string content = ss.str();

        if (content.size() >= 3u &&
            static_cast<unsigned char>(content[0]) == 0xEFu &&
            static_cast<unsigned char>(content[1]) == 0xBBu &&
            static_cast<unsigned char>(content[2]) == 0xBFu) {
            content.erase(0u, 3u);
        }

        if (boost_utf8_validate(content.data(), content.size()) == 0) {
            return -3;
        }

        std::unordered_map<std::string, FlatJsonValue> parsed;
        ManifestJsonParser parser(content);
        if (!parser.Parse(parsed)) {
            return -4;
        }

        ReadStringFromMap(parsed, { "app_name", "app.name", "name" }, out_cfg->app_name, sizeof(out_cfg->app_name));
        ReadStringFromMap(parsed, { "version", "app.version" }, out_cfg->version, sizeof(out_cfg->version));
        ReadStringFromMap(parsed, { "target_arch", "target.arch", "arch" }, out_cfg->target_arch, sizeof(out_cfg->target_arch));
        ReadRenderBackendFromMap(parsed, out_cfg->render_backend);
        ReadFlagFromMap(parsed, { "render.enable_gpu", "enable_gpu", "gpu" }, out_cfg->enable_gpu);
        ReadFlagFromMap(parsed, { "render.enable_cpu_fallback", "enable_cpu_fallback", "cpu_fallback" }, out_cfg->enable_cpu_fallback);
        ReadFlagFromMap(parsed, { "permissions.filesystem", "perm_filesystem", "filesystem" }, out_cfg->perm_filesystem);
        ReadFlagFromMap(parsed, { "permissions.network", "perm_network", "network" }, out_cfg->perm_network);
        ReadFlagFromMap(parsed, { "permissions.console", "perm_console", "console" }, out_cfg->perm_console);
        ReadFlagFromMap(parsed, { "render.win11_mica", "win11_mica", "mica" }, out_cfg->win11_mica);

        return 0;
    } catch (...) {
        return -99;
    }
}

BOOST_IDE_WORK_API int32_t boost_ide_save_manifest(
    const char* path_utf8,
    const BoostManifestConfig* cfg
) {
    try {
        if (path_utf8 == nullptr || path_utf8[0] == '\0' || cfg == nullptr) {
            return -1;
        }

        std::wstring widePath;
        if (!Utf8ToWide(path_utf8, widePath)) {
            return -2;
        }

        const std::filesystem::path targetPath(widePath);
        std::error_code ec;
        if (targetPath.has_parent_path()) {
            std::filesystem::create_directories(targetPath.parent_path(), ec);
        }

        const char* backendName = "auto";
        if (cfg->render_backend == 1) {
            backendName = "d3d11_gpu";
        } else if (cfg->render_backend == 2) {
            backendName = "cpu_software";
        }

        const std::string appName = (cfg->app_name[0] != '\0') ? std::string(cfg->app_name) : "BoostApp";
        const std::string version = (cfg->version[0] != '\0') ? std::string(cfg->version) : "1.0.0";
        const std::string targetArch = (cfg->target_arch[0] != '\0') ? std::string(cfg->target_arch) : "x64";

        std::ostringstream json;
        json << "{\n"
             << "  \"schema\": \"boost.manifest.v1\",\n"
             << "  \"app_name\": \"" << EscapeJsonString(appName) << "\",\n"
             << "  \"version\": \"" << EscapeJsonString(version) << "\",\n"
             << "  \"target_arch\": \"" << EscapeJsonString(targetArch) << "\",\n"
             << "  \"render\": {\n"
             << "    \"backend\": \"" << backendName << "\",\n"
             << "    \"backend_id\": " << cfg->render_backend << ",\n"
             << "    \"enable_gpu\": " << (cfg->enable_gpu != 0 ? "true" : "false") << ",\n"
             << "    \"enable_cpu_fallback\": " << (cfg->enable_cpu_fallback != 0 ? "true" : "false") << ",\n"
             << "    \"win11_mica\": " << (cfg->win11_mica != 0 ? "true" : "false") << "\n"
             << "  },\n"
             << "  \"permissions\": {\n"
             << "    \"filesystem\": " << (cfg->perm_filesystem != 0 ? "true" : "false") << ",\n"
             << "    \"network\": " << (cfg->perm_network != 0 ? "true" : "false") << ",\n"
             << "    \"console\": " << (cfg->perm_console != 0 ? "true" : "false") << "\n"
             << "  }\n"
             << "}\n";

        const std::string serialized = json.str();
        if (boost_utf8_validate(serialized.data(), serialized.size()) == 0) {
            return -2;
        }

        std::ofstream ofs(targetPath, std::ios::binary | std::ios::trunc);
        if (!ofs.is_open()) {
            return -3;
        }
        ofs.write(serialized.data(), static_cast<std::streamsize>(serialized.size()));
        ofs.flush();
        if (!ofs.good()) {
            return -3;
        }

        return 0;
    } catch (...) {
        return -99;
    }
}

BOOST_IDE_WORK_API int32_t boost_ide_build_target(
    const char* input_path_utf8,
    int32_t build_kind,
    const char* cmp_exe_path_utf8,
    char* out_log,
    size_t log_cap
) {
    if (out_log != nullptr && log_cap > 0u) {
        out_log[0] = '\0';
    }

    try {
        if (input_path_utf8 == nullptr || input_path_utf8[0] == '\0') {
            CopyUtf8Bounded(out_log, log_cap, "[Boost Hata] Derlenecek dosya yolu boş olamaz.\n");
            return -1;
        }

        if (build_kind < BOOST_IDE_BUILD_EXE || build_kind > kBuildKindMacosMacho64) {
            CopyUtf8Bounded(out_log, log_cap, "[Boost Hata] Desteklenmeyen derleme hedef türü.\n");
            return -7;
        }

        std::wstring inputWide;
        if (!Utf8ToWide(input_path_utf8, inputWide)) {
            CopyUtf8Bounded(out_log, log_cap, "[Boost Hata] Girdi dosya yolu geçerli UTF-8 değil.\n");
            return -1;
        }

        std::error_code ec;
        const std::filesystem::path inputPath(inputWide);
        if (!std::filesystem::is_regular_file(inputPath, ec)) {
            CopyUtf8Bounded(out_log, log_cap, std::string("[Boost Hata] Girdi dosyası bulunamadı: ") + input_path_utf8 + "\n");
            return -2;
        }

        std::filesystem::path cmpPath;
        if (!ResolveCmpExecutable(cmp_exe_path_utf8, cmpPath)) {
            CopyUtf8Bounded(out_log, log_cap, "[Boost Hata] Derleyici yürütülebiliri (cmp.exe) bulunamadı.\n");
            return -3;
        }

        std::string extUtf8;
        if (!WideToUtf8(inputPath.extension().wstring(), extUtf8)) {
            extUtf8 = ".bst";
        }
        const std::string extLower = ToLowerAscii(extUtf8);

        std::string fullLog;
        std::string cmpUtf8;
        WideToUtf8(cmpPath.wstring(), cmpUtf8);

        // Aktif dosya .bst değilse (.bscx / .bsd / .bsa), proje klasöründeki ana .bst
        // giriş dosyası (main.bst > yeni.bst > app.bst > ilk .bst) otomatik hedef alınır.
        std::filesystem::path effectiveInputPath = inputPath;
        std::string effectiveInputUtf8(input_path_utf8);
        if (extLower != ".bst") {
            std::filesystem::path resolvedBst;
            if (!ResolveProjectEntryBst(inputPath, resolvedBst)) {
                fullLog.append("[Boost Hata] Aktif dosya (");
                fullLog.append(extLower);
                fullLog.append(") doğrudan derlenemez ve aynı klasörde ana .bst dosyası bulunamadı.\n");
                fullLog.append("[Boost Hata] Çözüm: Proje klasörüne 'main.bst' ekleyin veya bir .bst dosyasını açın.\n");
                CopyUtf8Bounded(out_log, log_cap, fullLog);
                return -2;
            }
            effectiveInputPath = std::move(resolvedBst);
            WideToUtf8(effectiveInputPath.wstring(), effectiveInputUtf8);
            fullLog.append("[Boost IDE] Aktif dosya (");
            fullLog.append(extLower);
            fullLog.append(") yerine proje giriş noktası hedeflendi: ");
            fullLog.append(effectiveInputUtf8);
            fullLog.push_back('\n');
        }

        // Hedef .bst dosyası `use "...bsd"` içeriyorsa EXE/Start çağrısı otomatik GUI EXE
        // (--gui) hedefi olarak yükseltilir ve üretilen .exe gerçek pencereli açılır.
        int32_t effectiveBuildKind = build_kind;
        const bool usesBsd = FileUsesBsdScreen(effectiveInputPath);
        if (effectiveBuildKind == BOOST_IDE_BUILD_EXE && usesBsd) {
            effectiveBuildKind = BOOST_IDE_BUILD_GUI_EXE;
            fullLog.append("[Boost IDE] .bsd arayüz bağlantısı (use \"...bsd\") algılandı -> GUI EXE (--gui) moduna geçildi.\n");
        }

        const std::wstring workDir = effectiveInputPath.parent_path().wstring();
        const std::filesystem::path outDir = ResolveBuildOutputDirectory(effectiveInputPath);

        fullLog.append("[Boost IDE] Hedef: ");
        fullLog.append(BuildKindLabel(effectiveBuildKind));
        fullLog.append(" [BCFMLZU Native v5.5 | PE64 / ELF64 / Mach-O64]");
        fullLog.append("\n[Boost IDE] Derleyici: ");
        fullLog.append(cmpUtf8);
        fullLog.append("\n[Boost IDE] Kaynak: ");
        fullLog.append(effectiveInputUtf8);
        fullLog.append("\n");

        // Seçilen hedef türüne göre çıktı dosya yolu ve sıfır-cl.exe cmp.exe bayrakları hazırlanır.
        std::filesystem::path artifactPath;
        std::wstring compileCmd;
        if (effectiveBuildKind == BOOST_IDE_BUILD_EXE) {
            artifactPath = outDir / (effectiveInputPath.stem().wstring() + L".exe");
            compileCmd =
                QuoteWindowsArg(cmpPath.wstring()) + L" " +
                QuoteWindowsArg(effectiveInputPath.wstring()) + L" -o " +
                QuoteWindowsArg(artifactPath.wstring());
        } else if (effectiveBuildKind == BOOST_IDE_BUILD_GUI_EXE) {
            artifactPath = outDir / (effectiveInputPath.stem().wstring() + L"_gui.exe");
            // Eşleşen .bsd tasarım dosyası mevcutsa kullanıcıya bilgi verilir ve açıkça aktarılır.
            const std::filesystem::path siblingBsd =
                effectiveInputPath.parent_path() / (effectiveInputPath.stem().wstring() + L".bsd");
            ec.clear();
            const bool hasSiblingBsd = std::filesystem::is_regular_file(siblingBsd, ec);
            if (hasSiblingBsd) {
                std::string bsdUtf8;
                WideToUtf8(siblingBsd.wstring(), bsdUtf8);
                fullLog.append("[Boost IDE] Eşleşen .bsd arayüz dosyası bulundu: ");
                fullLog.append(bsdUtf8);
                fullLog.push_back('\n');
            }
            compileCmd =
                QuoteWindowsArg(cmpPath.wstring()) + L" " +
                QuoteWindowsArg(effectiveInputPath.wstring()) + L" --gui";
            if (!usesBsd && hasSiblingBsd) {
                compileCmd += L" --bsd " + QuoteWindowsArg(siblingBsd.wstring());
            }
            compileCmd += L" -o " + QuoteWindowsArg(artifactPath.wstring());
        } else if (effectiveBuildKind == BOOST_IDE_BUILD_DLL) {
            artifactPath = outDir / (effectiveInputPath.stem().wstring() + L".dll");
            compileCmd =
                QuoteWindowsArg(cmpPath.wstring()) + L" " +
                QuoteWindowsArg(effectiveInputPath.wstring()) + L" --dll -o " +
                QuoteWindowsArg(artifactPath.wstring());
        } else if (effectiveBuildKind == BOOST_IDE_BUILD_BIB) {
            artifactPath = outDir / (effectiveInputPath.stem().wstring() + L".bib");
            compileCmd =
                QuoteWindowsArg(cmpPath.wstring()) + L" " +
                QuoteWindowsArg(effectiveInputPath.wstring()) + L" --bib -o " +
                QuoteWindowsArg(artifactPath.wstring());
        } else if (effectiveBuildKind == kBuildKindLinuxElf64 || effectiveBuildKind == kBuildKindMacosMacho64) {
            // Çapraz platform (Linux ELF64 / macOS Mach-O64) hedefleri cmp.exe üzerinden üretilir.
            const bool isLinux = (effectiveBuildKind == kBuildKindLinuxElf64);
            artifactPath = outDir / (effectiveInputPath.stem().wstring() + (isLinux ? L"_linux" : L"_macos"));
            compileCmd =
                QuoteWindowsArg(cmpPath.wstring()) + L" " +
                QuoteWindowsArg(effectiveInputPath.wstring()) +
                (isLinux ? L" --target-linux -o " : L" --target-macos -o ") +
                QuoteWindowsArg(artifactPath.wstring());
        } else {
            // BOOST_IDE_BUILD_BCFMLZU: sıfır-cl.exe yerel derleme ile .exe + boostcode.bib + _bin_/_hash_/w11 üretilir.
            artifactPath = outDir / (effectiveInputPath.stem().wstring() + L".exe");
            compileCmd =
                QuoteWindowsArg(cmpPath.wstring()) + L" " +
                QuoteWindowsArg(effectiveInputPath.wstring()) + L" -o " +
                QuoteWindowsArg(artifactPath.wstring());
        }

        // Eski kalıntıların raporlanmaması için hedef çıktı ve önceki boostcode.bib temizlenir.
        ec.clear();
        std::filesystem::remove(artifactPath, ec);
        if (effectiveBuildKind != BOOST_IDE_BUILD_BIB) {
            ec.clear();
            std::filesystem::remove(outDir / L"boostcode.bib", ec);
        }

        LARGE_INTEGER perfFreq{};
        LARGE_INTEGER perfStart{};
        QueryPerformanceFrequency(&perfFreq);
        QueryPerformanceCounter(&perfStart);

        std::string compileOutput;
        DWORD compileCode = 1u;
        std::string procErr;
        bool compileRan = RunProcessCaptured(
            cmpPath.wstring(),
            compileCmd,
            workDir,
            kCompileTimeoutMs,
            compileOutput,
            compileCode,
            procErr
        );

        LARGE_INTEGER perfEnd{};
        QueryPerformanceCounter(&perfEnd);
        const double buildMs = MeasureElapsedMs(perfStart, perfEnd, perfFreq);
        char msBuf[32]{};
        std::snprintf(msBuf, sizeof(msBuf), "%.2f", buildMs);

        AppendWithNewline(fullLog, compileOutput);

        // Çapraz platform hedeflerinde (Linux ELF64 / macOS Mach-O64) cmp.exe bayrağı başarısız olduysa
        // veya doğrudan BoostCrossTarget.dll ile ikili doğrulaması gerekiyorsa güvenli yedek yol devreye girer.
        if ((effectiveBuildKind == kBuildKindLinuxElf64 || effectiveBuildKind == kBuildKindMacosMacho64) &&
            (!compileRan || compileCode != 0u)) {
            const std::filesystem::path fallbackBib = outDir / (effectiveInputPath.stem().wstring() + L".bib");
            const std::wstring bibCmd =
                QuoteWindowsArg(cmpPath.wstring()) + L" " +
                QuoteWindowsArg(effectiveInputPath.wstring()) + L" --bib -o " +
                QuoteWindowsArg(fallbackBib.wstring());
            std::string bibOut;
            DWORD bibCode = 1u;
            std::string bibErr;
            if (RunProcessCaptured(cmpPath.wstring(), bibCmd, workDir, kCompileTimeoutMs, bibOut, bibCode, bibErr) &&
                bibCode == 0u) {
                std::ifstream bibStream(fallbackBib, std::ios::binary);
                std::vector<uint8_t> bibBytes((std::istreambuf_iterator<char>(bibStream)), std::istreambuf_iterator<char>());
                ScopedCrossTargetDll crossDll;
                std::string outArtUtf8;
                WideToUtf8(artifactPath.wstring(), outArtUtf8);
                char crossErr[512] = {};
                const auto emitFn = (effectiveBuildKind == kBuildKindLinuxElf64) ? crossDll.EmitLinux() : crossDll.EmitMacos();
                if (!bibBytes.empty() && emitFn != nullptr &&
                    emitFn(bibBytes.data(), bibBytes.size(), outArtUtf8.c_str(), crossErr, sizeof(crossErr)) == 0) {
                    compileRan = true;
                    compileCode = 0u;
                    AppendWithNewline(fullLog, bibOut);
                    fullLog.append("[Boost CrossTarget] BoostCrossTarget.dll ile çapraz platform ikilisi üretildi.\n");
                }
            }
        }

        if (!compileRan) {
            fullLog.append("[Boost Derleme Hatası] ");
            fullLog.append(procErr);
            fullLog.append(" | Exit Code: -4\n");
            CopyUtf8Bounded(out_log, log_cap, fullLog);
            return -4;
        }

        if (compileCode != 0u) {
            fullLog.append("[Boost Derleme Başarısız] cmp.exe (");
            fullLog.append(msBuf);
            fullLog.append(" ms) | Exit Code: ");
            fullLog.append(std::to_string(compileCode));
            fullLog.push_back('\n');
            CopyUtf8Bounded(out_log, log_cap, fullLog);
            return static_cast<int32_t>(compileCode);
        }

        std::string artifactUtf8;
        WideToUtf8(artifactPath.wstring(), artifactUtf8);
        ec.clear();
        const bool artifactExists = std::filesystem::is_regular_file(artifactPath, ec);
        if (!artifactExists) {
            fullLog.append("[Boost Hata] Derleme başarılı raporlandı ancak çıktı üretilmedi: ");
            fullLog.append(artifactUtf8);
            fullLog.append(" | Exit Code: -5\n");
            CopyUtf8Bounded(out_log, log_cap, fullLog);
            return -5;
        }

        fullLog.append("[Boost IDE] Yerel PE64 derleme (sıfır cl.exe) tamamlandı: ");
        fullLog.append(msBuf);
        fullLog.append(" ms\n");
        AppendArtifactSummary(fullLog, outDir, effectiveInputPath.parent_path(), artifactPath);

        // BIB hedefinde üretilen BOOSTBIB2 paketi `cmp.exe --inspect-bib` ile anında doğrulanır.
        if (effectiveBuildKind == BOOST_IDE_BUILD_BIB) {
            fullLog.append("--- BOOSTBIB2 (.bib) Paket Denetimi ---\n");
            const std::wstring inspectBibCmd =
                QuoteWindowsArg(cmpPath.wstring()) + L" --inspect-bib " +
                QuoteWindowsArg(artifactPath.wstring());
            std::string inspectBibOut;
            DWORD inspectBibCode = 1u;
            const bool inspectBibRan = RunProcessCaptured(
                cmpPath.wstring(),
                inspectBibCmd,
                outDir.wstring(),
                kCompileTimeoutMs,
                inspectBibOut,
                inspectBibCode,
                procErr
            );
            AppendWithNewline(fullLog, inspectBibOut);
            if (!inspectBibRan || inspectBibCode != 0u) {
                fullLog.append("[Boost BIB Denetim Hatası] ");
                fullLog.append(procErr.empty() ? ("Exit Code: " + std::to_string(inspectBibCode)) : procErr);
                fullLog.push_back('\n');
                CopyUtf8Bounded(out_log, log_cap, fullLog);
                return inspectBibCode != 0u ? static_cast<int32_t>(inspectBibCode) : -9;
            }
            fullLog.append("[Boost Tamamlandı] BOOSTBIB2 (.bib) ve BCFMLZU paketleri hazır | Exit Code: 0\n");
            CopyUtf8Bounded(out_log, log_cap, fullLog);
            return 0;
        }

        // Konsol EXE hedefinde üretilen program otomatik çalıştırılıp çıktısı Output paneline yazılır.
        if (effectiveBuildKind == BOOST_IDE_BUILD_EXE) {
            fullLog.append("--- Çalıştırma Çıktısı ---\n");
            std::string runOutput;
            DWORD runCode = 1u;
            const std::wstring runCmd = QuoteWindowsArg(artifactPath.wstring());
            const bool execRan = RunProcessCaptured(
                artifactPath.wstring(),
                runCmd,
                workDir,
                kRunTimeoutMs,
                runOutput,
                runCode,
                procErr
            );
            AppendWithNewline(fullLog, runOutput);
            if (!execRan) {
                fullLog.append("[Boost Çalıştırma Hatası] ");
                fullLog.append(procErr);
                fullLog.append(" | Exit Code: -6\n");
                CopyUtf8Bounded(out_log, log_cap, fullLog);
                return -6;
            }
            fullLog.append("[Boost Tamamlandı] Program çalıştırıldı | Exit Code: ");
            fullLog.append(std::to_string(runCode));
            fullLog.push_back('\n');
            CopyUtf8Bounded(out_log, log_cap, fullLog);
            return static_cast<int32_t>(runCode);
        }

        // GUI EXE hedefinde üretilen .exe gerçek pencereli oyun/uygulama olarak başlatılır.
        if (effectiveBuildKind == BOOST_IDE_BUILD_GUI_EXE) {
            DWORD guiPid = 0u;
            DWORD earlyExit = 0u;
            bool exitedEarly = false;
            const bool launched = LaunchGuiProcessDetached(
                artifactPath.wstring(),
                workDir,
                guiPid,
                earlyExit,
                exitedEarly,
                procErr
            );
            if (!launched) {
                fullLog.append("[Boost Çalıştırma Hatası] ");
                fullLog.append(procErr);
                fullLog.append(" | Exit Code: -6\n");
                CopyUtf8Bounded(out_log, log_cap, fullLog);
                return -6;
            }
            if (exitedEarly && earlyExit != 0u) {
                fullLog.append("[Boost Hata] GUI uygulaması başlatıldı ancak erken kapandı (PID: ");
                fullLog.append(std::to_string(guiPid));
                fullLog.append(") | Exit Code: ");
                fullLog.append(std::to_string(earlyExit));
                fullLog.push_back('\n');
                CopyUtf8Bounded(out_log, log_cap, fullLog);
                return static_cast<int32_t>(earlyExit);
            }
            fullLog.append("[Boost Çalıştırıldı] GUI uygulaması pencereli başlatıldı (PID: ");
            fullLog.append(std::to_string(guiPid));
            fullLog.append(") -> ");
            fullLog.append(artifactUtf8);
            fullLog.append("\n[Boost Tamamlandı] GUI EXE hazır | Exit Code: 0\n");
            CopyUtf8Bounded(out_log, log_cap, fullLog);
            return 0;
        }

        // BCFMLZU hedefinde üretilen `_bin_` dosyası `cmp.exe --inspect-bcfmlzu` ile tam denetlenir.
        if (effectiveBuildKind == BOOST_IDE_BUILD_BCFMLZU) {
            std::filesystem::path binPath = outDir / L"_bin_";
            ec.clear();
            if (!std::filesystem::is_regular_file(binPath, ec)) {
                binPath = effectiveInputPath.parent_path() / L"_bin_";
            }
            ec.clear();
            if (!std::filesystem::is_regular_file(binPath, ec)) {
                fullLog.append("[Boost Hata] BCFMLZU `_bin_` paketi bulunamadı | Exit Code: -8\n");
                CopyUtf8Bounded(out_log, log_cap, fullLog);
                return -8;
            }

            if (!VerifyBcfmlzuMagicHeader(binPath)) {
                fullLog.append("[Boost Hata] BCFMLZU `_bin_` başlık imzası (" BOOST_BCFMLZU_MAGIC ") doğrulanamadı | Exit Code: -8\n");
                CopyUtf8Bounded(out_log, log_cap, fullLog);
                return -8;
            }

            fullLog.append("--- BCFMLZU Native v5.0 Paket Denetimi (_bin_ / _hash_ / w11) ---\n");
            const std::wstring inspectCmd =
                QuoteWindowsArg(cmpPath.wstring()) + L" --inspect-bcfmlzu " +
                QuoteWindowsArg(binPath.wstring());
            std::string inspectOutput;
            DWORD inspectCode = 1u;
            const bool inspectRan = RunProcessCaptured(
                cmpPath.wstring(),
                inspectCmd,
                outDir.wstring(),
                kCompileTimeoutMs,
                inspectOutput,
                inspectCode,
                procErr
            );
            AppendWithNewline(fullLog, inspectOutput);
            if (!inspectRan || inspectCode != 0u) {
                fullLog.append("[Boost BCFMLZU Denetim Hatası] ");
                fullLog.append(procErr.empty() ? ("Exit Code: " + std::to_string(inspectCode)) : procErr);
                fullLog.push_back('\n');
                CopyUtf8Bounded(out_log, log_cap, fullLog);
                return inspectCode != 0u ? static_cast<int32_t>(inspectCode) : -9;
            }
            fullLog.append("[Boost Tamamlandı] BCFMLZU bütünlük denetimi geçti | Exit Code: 0\n");
            CopyUtf8Bounded(out_log, log_cap, fullLog);
            return 0;
        }

        // Çapraz platform çıktısı (Linux ELF64 / macOS Mach-O64) üretildiyse ikili başlığını doğrula.
        if (effectiveBuildKind == kBuildKindLinuxElf64 || effectiveBuildKind == kBuildKindMacosMacho64) {
            ScopedCrossTargetDll crossDll;
            if (crossDll.VerifyBinary() != nullptr) {
                char fmtBuf[64] = {};
                if (crossDll.VerifyBinary()(artifactUtf8.c_str(), fmtBuf, sizeof(fmtBuf)) == 0) {
                    fullLog.append("[Boost CrossTarget] İkili başlık doğrulandı: ");
                    fullLog.append(fmtBuf);
                    fullLog.push_back('\n');
                }
            }
            fullLog.append("[Boost Tamamlandı] Çapraz platform ikilisi hazır | Exit Code: 0\n");
            CopyUtf8Bounded(out_log, log_cap, fullLog);
            return 0;
        }

        // DLL ve BIB hedefleri için başarı özeti yazılır.
        fullLog.append("[Boost Tamamlandı] Hedef başarıyla derlendi | Exit Code: 0\n");
        CopyUtf8Bounded(out_log, log_cap, fullLog);
        return 0;
    } catch (const std::exception& ex) {
        CopyUtf8Bounded(out_log, log_cap, std::string("[Boost İç Hata] ") + ex.what() + "\n");
        return -99;
    } catch (...) {
        CopyUtf8Bounded(out_log, log_cap, "[Boost İç Hata] Beklenmeyen çalışma zamanı istisnası.\n");
        return -99;
    }
}

BOOST_IDE_WORK_API int32_t boost_ide_build_and_run_file(
    const char* input_path_utf8,
    const char* cmp_exe_path_utf8,
    char* out_log,
    size_t log_cap
) {
    return boost_ide_build_target(
        input_path_utf8,
        BOOST_IDE_BUILD_EXE,
        cmp_exe_path_utf8,
        out_log,
        log_cap
    );
}

BOOST_EXTERN_C_END
