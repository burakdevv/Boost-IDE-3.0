/**
 * @file    installer_4_main.cpp
 * @module  Boost.Installer4 (BoostInstaller-4.0.exe)
 * @purpose Boost 4.0 ekosistemi icin bagimsiz Win32 + BCrypt SHA-256 kurulum araci
 *          ve etkilesimli Turkce sihirbaz (VS Code Dark Modern, 4px/8px izgara):
 *          - Bilesenler: BoostIDE-4.0.exe, BIB SDK (bibcompiler_sdk.exe + bcs.dll),
 *            CMD/Bash betikleri (boost-build.cmd, boost-build.sh), Guvenlik DLL'leri
 *            (security32.dll, security64.dll, windows32-cw2-boost.dll),
 *            config\supabase_config.json ve tum calisma zamani (runtime) DLL'leri.
 *          - CLI kipleri: --install <dir>, --source <dir>, --self-test, --help.
 *          - Harici vcpkg DLL bagimliligi YOKTUR; saf Win32/COM/BCrypt + C++20 STL.
 */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <windowsx.h>
#include <bcrypt.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shobjidl.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace fs = std::filesystem;

namespace {

// ============================================================================
// Sabitler ve VS Code Dark Modern Renk Paleti (4px/8px izgara, sifir neon/glow)
// ============================================================================

constexpr UINT kMsgProgress = WM_APP + 401u;
constexpr UINT kMsgFinished = WM_APP + 402u;

constexpr int32_t kWindowW = 760;
constexpr int32_t kWindowH = 580;
constexpr wchar_t kWindowClassName[] = L"BoostInstaller40WindowClass";
constexpr wchar_t kDefaultInstallDir[] = L"C:\\BoostApp\\4.0";
constexpr wchar_t kManifestFileName[] = L"boost_4_0_manifest.json";

constexpr DWORD kControlBrowseBtn = 1001;
constexpr DWORD kControlTargetEdit = 1002;
constexpr DWORD kControlInstallBtn = 1003;
constexpr DWORD kControlCloseBtn = 1004;

// Modern developer-tool koyu tema renkleri (COLORREF: 0x00BBGGRR)
constexpr COLORREF RgbHex(uint32_t rrggbb) noexcept {
    const uint32_t r = (rrggbb >> 16u) & 0xFFu;
    const uint32_t g = (rrggbb >> 8u) & 0xFFu;
    const uint32_t b = rrggbb & 0xFFu;
    return RGB(r, g, b);
}

struct Theme {
    static constexpr COLORREF kBgHeader     = RgbHex(0x181818u);
    static constexpr COLORREF kBgBody       = RgbHex(0x1F1F1Fu);
    static constexpr COLORREF kBgCard       = RgbHex(0x252526u);
    static constexpr COLORREF kBgCardHover  = RgbHex(0x2B2B2Du);
    static constexpr COLORREF kBgInput      = RgbHex(0x1B1B1Cu);
    static constexpr COLORREF kBorder       = RgbHex(0x2D2D30u);
    static constexpr COLORREF kBorderStrong = RgbHex(0x3E3E42u);
    static constexpr COLORREF kAccent       = RgbHex(0x0078D4u);
    static constexpr COLORREF kAccentHover  = RgbHex(0x1084DDu);
    static constexpr COLORREF kAccentPress  = RgbHex(0x0066B5u);
    static constexpr COLORREF kTextPrimary  = RgbHex(0xF3F3F3u);
    static constexpr COLORREF kTextBody     = RgbHex(0xCCCCCCu);
    static constexpr COLORREF kTextMuted    = RgbHex(0x8B949Eu);
    static constexpr COLORREF kSuccess      = RgbHex(0x22C55Eu);
    static constexpr COLORREF kWarning      = RgbHex(0xEAB308u);
    static constexpr COLORREF kError        = RgbHex(0xEF4444u);
    static constexpr COLORREF kTrackBg      = RgbHex(0x2D2D30u);
};

// ============================================================================
// RAII Kaynak Sarmalayicilari (GDI, COM, BCrypt — sifir sizinti)
// ============================================================================

/// @brief GDI nesnelerini kapsam cikisinda deterministik serbest birakir.
template <typename HandleT>
class ScopedGdi {
public:
    ScopedGdi() noexcept = default;
    explicit ScopedGdi(HandleT h) noexcept : m_handle(h) {}
    ~ScopedGdi() noexcept { Reset(); }

    ScopedGdi(const ScopedGdi&) = delete;
    ScopedGdi& operator=(const ScopedGdi&) = delete;

    ScopedGdi(ScopedGdi&& other) noexcept : m_handle(other.m_handle) {
        other.m_handle = nullptr;
    }
    ScopedGdi& operator=(ScopedGdi&& other) noexcept {
        if (this != &other) {
            Reset(other.m_handle);
            other.m_handle = nullptr;
        }
        return *this;
    }

    void Reset(HandleT next = nullptr) noexcept {
        if (m_handle != nullptr) {
            ::DeleteObject(m_handle);
        }
        m_handle = next;
    }

    HandleT Get() const noexcept { return m_handle; }

private:
    HandleT m_handle = nullptr;
};

/// @brief COM arayuz isaretcisi icin hafif RAII tutamaci.
template <typename ComT>
class ScopedCom {
public:
    ScopedCom() noexcept = default;
    ~ScopedCom() noexcept { Reset(); }

    ScopedCom(const ScopedCom&) = delete;
    ScopedCom& operator=(const ScopedCom&) = delete;

    void Reset(ComT* next = nullptr) noexcept {
        if (m_ptr != nullptr) {
            m_ptr->Release();
        }
        m_ptr = next;
    }

    ComT** Put() noexcept {
        Reset();
        return &m_ptr;
    }

    ComT* Get() const noexcept { return m_ptr; }
    ComT* operator->() const noexcept { return m_ptr; }
    explicit operator bool() const noexcept { return m_ptr != nullptr; }

private:
    ComT* m_ptr = nullptr;
};

/// @brief BCrypt algoritma tutamaci icin RAII sarmalayici.
class ScopedBCryptAlg {
public:
    ScopedBCryptAlg() noexcept = default;
    ~ScopedBCryptAlg() noexcept {
        if (m_handle != nullptr) {
            ::BCryptCloseAlgorithmProvider(m_handle, 0);
        }
    }
    ScopedBCryptAlg(const ScopedBCryptAlg&) = delete;
    ScopedBCryptAlg& operator=(const ScopedBCryptAlg&) = delete;

    BCRYPT_ALG_HANDLE* Put() noexcept { return &m_handle; }
    BCRYPT_ALG_HANDLE Get() const noexcept { return m_handle; }

private:
    BCRYPT_ALG_HANDLE m_handle = nullptr;
};

/// @brief BCrypt ozet (hash) tutamaci icin RAII sarmalayici.
class ScopedBCryptHash {
public:
    ScopedBCryptHash() noexcept = default;
    ~ScopedBCryptHash() noexcept {
        if (m_handle != nullptr) {
            ::BCryptDestroyHash(m_handle);
        }
    }
    ScopedBCryptHash(const ScopedBCryptHash&) = delete;
    ScopedBCryptHash& operator=(const ScopedBCryptHash&) = delete;

    BCRYPT_HASH_HANDLE* Put() noexcept { return &m_handle; }
    BCRYPT_HASH_HANDLE Get() const noexcept { return m_handle; }

private:
    BCRYPT_HASH_HANDLE m_handle = nullptr;
};

// ============================================================================
// UTF-8 / UTF-16 Donusum ve Konsol Yardimcilari
// ============================================================================

std::string WideToUtf8(std::wstring_view w) {
    if (w.empty()) {
        return {};
    }
    const int needed = ::WideCharToMultiByte(
        CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) {
        return {};
    }
    std::string out(static_cast<size_t>(needed), '\0');
    ::WideCharToMultiByte(
        CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), needed, nullptr, nullptr);
    return out;
}

std::wstring Utf8ToWide(std::string_view s) {
    if (s.empty()) {
        return {};
    }
    const int needed = ::MultiByteToWideChar(
        CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (needed <= 0) {
        return {};
    }
    std::wstring out(static_cast<size_t>(needed), L'\0');
    ::MultiByteToWideChar(
        CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), needed);
    return out;
}

std::wstring ToLowerWide(std::wstring_view in) {
    std::wstring out(in);
    std::transform(out.begin(), out.end(), out.begin(), [](wchar_t ch) {
        return static_cast<wchar_t>(std::towlower(ch));
    });
    return out;
}

std::wstring GetExecutableDir() {
    std::wstring buf(MAX_PATH, L'\0');
    for (;;) {
        const DWORD len = ::GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
        if (len == 0) {
            return L".";
        }
        if (len < buf.size() - 1) {
            buf.resize(len);
            break;
        }
        buf.resize(buf.size() * 2);
    }
    return fs::path(buf).parent_path().wstring();
}

/**
 * @brief WIN32 alt sistemi ikilisinde CLI ciktisinin kaybolmamasini saglar.
 *        Borulanmis (pipe/disk) stdout varsa ona dokunulmaz; yoksa ust konsola baglanilir.
 */
void AttachCliConsoleIfNeeded() noexcept {
    ::SetConsoleOutputCP(CP_UTF8);
    const HANDLE hOut = ::GetStdHandle(STD_OUTPUT_HANDLE);
    const DWORD outType = (hOut != nullptr && hOut != INVALID_HANDLE_VALUE)
        ? ::GetFileType(hOut)
        : FILE_TYPE_UNKNOWN;
    if (outType == FILE_TYPE_PIPE || outType == FILE_TYPE_DISK || outType == FILE_TYPE_CHAR) {
        return;
    }
    if (::AttachConsole(ATTACH_PARENT_PROCESS)) {
        FILE* fOut = nullptr;
        FILE* fErr = nullptr;
        freopen_s(&fOut, "CONOUT$", "w", stdout);
        freopen_s(&fErr, "CONOUT$", "w", stderr);
        std::ios::sync_with_stdio(true);
    }
}

void PrintUtf8Line(std::string_view line) {
    const HANDLE hOut = ::GetStdHandle(STD_OUTPUT_HANDLE);
    if (hOut != nullptr && hOut != INVALID_HANDLE_VALUE) {
        const DWORD type = ::GetFileType(hOut);
        if (type == FILE_TYPE_PIPE || type == FILE_TYPE_DISK) {
            std::string full(line);
            full.push_back('\n');
            DWORD written = 0;
            ::WriteFile(hOut, full.data(), static_cast<DWORD>(full.size()), &written, nullptr);
            return;
        }
    }
    std::cout << line << '\n' << std::flush;
}

void PrintErrLine(std::string_view line) {
    const HANDLE hErr = ::GetStdHandle(STD_ERROR_HANDLE);
    if (hErr != nullptr && hErr != INVALID_HANDLE_VALUE) {
        const DWORD type = ::GetFileType(hErr);
        if (type == FILE_TYPE_PIPE || type == FILE_TYPE_DISK) {
            std::string full(line);
            full.push_back('\n');
            DWORD written = 0;
            ::WriteFile(hErr, full.data(), static_cast<DWORD>(full.size()), &written, nullptr);
            return;
        }
    }
    std::cerr << line << '\n' << std::flush;
}

// ============================================================================
// JSON Kacis ve Ayristirma (Harici Paket Olmadan Minimal Guvenli Yardimcilar)
// ============================================================================

std::string JsonEscape(std::string_view input) {
    std::string out;
    out.reserve(input.size() + 8);
    for (const char c : input) {
        switch (c) {
            case '\\': out += "\\\\"; break;
            case '"':  out += "\\\""; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (static_cast<unsigned char>(c) < 0x20u) {
                    char hex[8]{};
                    std::snprintf(hex, sizeof(hex), "\\u%04x", static_cast<unsigned int>(static_cast<unsigned char>(c)));
                    out += hex;
                } else {
                    out.push_back(c);
                }
                break;
        }
    }
    return out;
}

std::string CurrentUtcIso8601() {
    SYSTEMTIME st{};
    ::GetSystemTime(&st);
    char buf[32]{};
    std::snprintf(
        buf, sizeof(buf), "%04u-%02u-%02uT%02u:%02u:%02uZ",
        st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    return std::string(buf);
}

// ============================================================================
// BCrypt Akisli SHA-256 Hesaplama (64 KB blok, dusuk RAM tuketimi)
// ============================================================================

/**
 * @brief  Verilen dosyanin gercek SHA-256 ozetini Windows BCrypt ile hesaplar.
 * @param  filePath Ozetlenecek dosyanin tam yolu.
 * @param  outHex   64 karakterlik kucuk harf hex SHA-256 cikti dizgesi.
 * @param  outSize  Dosyanin okunan gercek bayt boyutu.
 * @param  outError Basarisizsa anlasilir hata mesaji.
 */
bool ComputeFileSha256(
    const fs::path& filePath,
    std::string& outHex,
    uint64_t& outSize,
    std::string& outError) {
    outHex.clear();
    outSize = 0;

    ScopedBCryptAlg alg;
    NTSTATUS status = ::BCryptOpenAlgorithmProvider(alg.Put(), BCRYPT_SHA256_ALGORITHM, nullptr, 0);
    if (status < 0) {
        outError = "BCryptOpenAlgorithmProvider basarisiz oldu.";
        return false;
    }

    DWORD hashObjSize = 0;
    DWORD dataLen = 0;
    status = ::BCryptGetProperty(
        alg.Get(), BCRYPT_OBJECT_LENGTH,
        reinterpret_cast<PUCHAR>(&hashObjSize), sizeof(hashObjSize), &dataLen, 0);
    if (status < 0 || hashObjSize == 0) {
        outError = "BCrypt SHA-256 nesne boyutu okunamadi.";
        return false;
    }

    DWORD hashLen = 0;
    status = ::BCryptGetProperty(
        alg.Get(), BCRYPT_HASH_LENGTH,
        reinterpret_cast<PUCHAR>(&hashLen), sizeof(hashLen), &dataLen, 0);
    if (status < 0 || hashLen != 32) {
        outError = "BCrypt SHA-256 cikti boyutu gecersiz.";
        return false;
    }

    std::vector<uint8_t> hashObj(hashObjSize);
    ScopedBCryptHash hash;
    status = ::BCryptCreateHash(
        alg.Get(), hash.Put(), hashObj.data(), hashObjSize, nullptr, 0, 0);
    if (status < 0) {
        outError = "BCryptCreateHash basarisiz oldu.";
        return false;
    }

    std::ifstream ifs(filePath, std::ios::binary);
    if (!ifs.is_open()) {
        outError = "Dosya SHA-256 icin acilamadi: " + WideToUtf8(filePath.wstring());
        return false;
    }

    // Buyuk ikililerde bellek sicramasini onlemek icin 64 KB akisli okuma kullanilir.
    std::array<char, 65536> buffer{};
    while (ifs.good()) {
        ifs.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        const std::streamsize got = ifs.gcount();
        if (got > 0) {
            status = ::BCryptHashData(
                hash.Get(),
                reinterpret_cast<PUCHAR>(buffer.data()),
                static_cast<ULONG>(got),
                0);
            if (status < 0) {
                outError = "BCryptHashData basarisiz oldu.";
                return false;
            }
            outSize += static_cast<uint64_t>(got);
        }
    }
    if (!ifs.eof() && ifs.fail()) {
        outError = "Dosya okuma hatasi: " + WideToUtf8(filePath.wstring());
        return false;
    }

    std::array<uint8_t, 32> digest{};
    status = ::BCryptFinishHash(hash.Get(), digest.data(), static_cast<ULONG>(digest.size()), 0);
    if (status < 0) {
        outError = "BCryptFinishHash basarisiz oldu.";
        return false;
    }

    static constexpr char kHexDigits[] = "0123456789abcdef";
    outHex.reserve(64);
    for (const uint8_t b : digest) {
        outHex.push_back(kHexDigits[(b >> 4u) & 0x0Fu]);
        outHex.push_back(kHexDigits[b & 0x0Fu]);
    }
    return true;
}

// ============================================================================
// Kurulum Plani, Manifest ve Dogrulama Motoru
// ============================================================================

enum class ComponentId : uint8_t {
    Ide = 0,
    Sdk = 1,
    Scripts = 2,
    SecurityAndRuntime = 3,
};

struct InstallOptions {
    bool includeIde = true;
    bool includeSdk = true;
    bool includeScripts = true;
    bool includeSecurityAndRuntime = true;
};

struct PayloadEntry {
    fs::path sourcePath;
    fs::path relativeDest;
    std::string category;
    bool required = false;
};

struct ManifestRecord {
    std::string relativePath;
    std::string category;
    uint64_t sizeBytes = 0;
    std::string sha256;
};

struct InstallResult {
    bool success = false;
    size_t filesInstalled = 0;
    uint64_t totalBytes = 0;
    fs::path manifestPath;
    std::string summary;
    std::string errorMessage;
    std::vector<std::string> warnings;
};

bool IsForbiddenArtifactExtension(const fs::path& p) {
    const std::wstring ext = ToLowerWide(p.extension().wstring());
    return ext == L".pdb" || ext == L".exp" || ext == L".lib";
}

bool IsSecurityDllName(const std::wstring& lowerName) {
    return lowerName == L"security32.dll" ||
           lowerName == L"security64.dll" ||
           lowerName == L"windows32-cw2-boost.dll";
}

/**
 * @brief Kaynak dizinde Boost 4.0 kurulum paketi icerigini kesfeder ve listeler.
 *        Hicbir .pdb/.exp/.lib dosyasi plana alinmaz.
 */
std::vector<PayloadEntry> BuildInstallPlan(
    const fs::path& sourceDir,
    const InstallOptions& options,
    std::vector<std::string>& outWarnings) {
    std::vector<PayloadEntry> plan;
    std::set<std::wstring> seenRelativeLower;

    auto addUnique = [&](const fs::path& src, const fs::path& rel, const std::string& cat, bool required) {
        const std::wstring key = ToLowerWide(rel.generic_wstring());
        if (seenRelativeLower.contains(key)) {
            return;
        }
        if (IsForbiddenArtifactExtension(rel)) {
            return;
        }
        std::error_code ec;
        if (!fs::is_regular_file(src, ec)) {
            if (required) {
                outWarnings.push_back("Gerekli dosya kaynakta bulunamadi: " + WideToUtf8(rel.generic_wstring()));
            }
            return;
        }
        seenRelativeLower.insert(key);
        plan.push_back({ src, rel, cat, required });
    };

    // 1. Boost IDE 4.0
    if (options.includeIde) {
        addUnique(sourceDir / L"BoostIDE-4.0.exe", L"BoostIDE-4.0.exe", "ide", true);
    }

    // 2. BIB SDK (bibcompiler_sdk.exe + bcs.dll)
    if (options.includeSdk) {
        addUnique(sourceDir / L"bibcompiler_sdk.exe", L"bibcompiler_sdk.exe", "sdk", true);
        addUnique(sourceDir / L"bcs.dll", L"bcs.dll", "sdk", true);
    }

    // 3. CMD / Bash derleme betikleri
    if (options.includeScripts) {
        addUnique(sourceDir / L"boost-build.cmd", L"boost-build.cmd", "script", true);
        addUnique(sourceDir / L"boost-build.sh", L"boost-build.sh", "script", true);
    }

    // 4. Guvenlik DLL'leri, yapilandirma ve calisma zamani (runtime) DLL'leri
    if (options.includeSecurityAndRuntime) {
        addUnique(sourceDir / L"security32.dll", L"security32.dll", "security", true);
        addUnique(sourceDir / L"security64.dll", L"security64.dll", "security", true);
        addUnique(sourceDir / L"windows32-cw2-boost.dll", L"windows32-cw2-boost.dll", "security", true);
        addUnique(sourceDir / L"config" / L"supabase_config.json", fs::path(L"config") / L"supabase_config.json", "config", true);

        // Kaynak dizindeki tum runtime DLL'leri dinamik olarak tara (vcpkg + bagimli DLL'ler).
        std::error_code ec;
        if (fs::is_directory(sourceDir, ec)) {
            std::vector<fs::path> discoveredDlls;
            for (const auto& entry : fs::directory_iterator(sourceDir, ec)) {
                if (ec) {
                    break;
                }
                std::error_code fileEc;
                if (!entry.is_regular_file(fileEc)) {
                    continue;
                }
                const fs::path p = entry.path();
                const std::wstring ext = ToLowerWide(p.extension().wstring());
                if (ext != L".dll") {
                    continue;
                }
                const std::wstring lowerName = ToLowerWide(p.filename().wstring());
                if (lowerName == L"bcs.dll" || IsSecurityDllName(lowerName)) {
                    continue;
                }
                discoveredDlls.push_back(p);
            }
            std::sort(discoveredDlls.begin(), discoveredDlls.end());
            for (const fs::path& dllPath : discoveredDlls) {
                addUnique(dllPath, dllPath.filename(), "runtime", false);
            }
        }
    }

    return plan;
}

bool WriteSha256Manifest(
    const fs::path& manifestPath,
    const fs::path& sourceDir,
    const fs::path& targetDir,
    const std::vector<ManifestRecord>& records,
    uint64_t totalBytes,
    std::string& outError) {
    std::ofstream ofs(manifestPath, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) {
        outError = "Manifest dosyasi yazilamadi: " + WideToUtf8(manifestPath.wstring());
        return false;
    }

    ofs << "{\n";
    ofs << "  \"product\": \"Boost 4.0\",\n";
    ofs << "  \"version\": \"4.0.0\",\n";
    ofs << "  \"installer\": \"BoostInstaller-4.0.exe\",\n";
    ofs << "  \"created_utc\": \"" << JsonEscape(CurrentUtcIso8601()) << "\",\n";
    ofs << "  \"source_dir\": \"" << JsonEscape(WideToUtf8(sourceDir.wstring())) << "\",\n";
    ofs << "  \"install_dir\": \"" << JsonEscape(WideToUtf8(targetDir.wstring())) << "\",\n";
    ofs << "  \"file_count\": " << records.size() << ",\n";
    ofs << "  \"total_bytes\": " << totalBytes << ",\n";
    ofs << "  \"files\": [\n";
    for (size_t i = 0; i < records.size(); ++i) {
        const ManifestRecord& r = records[i];
        ofs << "    {\n";
        ofs << "      \"path\": \"" << JsonEscape(r.relativePath) << "\",\n";
        ofs << "      \"category\": \"" << JsonEscape(r.category) << "\",\n";
        ofs << "      \"size\": " << r.sizeBytes << ",\n";
        ofs << "      \"sha256\": \"" << JsonEscape(r.sha256) << "\"\n";
        ofs << "    }" << (i + 1 < records.size() ? "," : "") << "\n";
    }
    ofs << "  ]\n";
    ofs << "}\n";

    ofs.flush();
    if (!ofs.good()) {
        outError = "Manifest dosyasi akis hatasi: " + WideToUtf8(manifestPath.wstring());
        return false;
    }
    return true;
}

/**
 * @brief  Hedef dizindeki manifesti yeniden okuyup her dosyanin SHA-256 ve boyutunu dogrular.
 */
bool VerifyInstalledManifest(
    const fs::path& targetDir,
    const std::vector<ManifestRecord>& expectedRecords,
    std::string& outError) {
    // 1. Yasakli derleme artiklarini (.pdb, .exp, .lib) kontrol et.
    std::error_code ec;
    for (const auto& entry : fs::recursive_directory_iterator(targetDir, ec)) {
        if (ec) {
            outError = "Kurulum dizini taranamadi: " + ec.message();
            return false;
        }
        std::error_code fEc;
        if (entry.is_regular_file(fEc) && IsForbiddenArtifactExtension(entry.path())) {
            outError = "Yasakli artifact kurulum dizininde bulundu: " + WideToUtf8(entry.path().wstring());
            return false;
        }
    }

    // 2. Manifest dosyasinin diskte mevcut ve okunabilir oldugunu dogrula.
    const fs::path manifestPath = targetDir / kManifestFileName;
    if (!fs::is_regular_file(manifestPath, ec)) {
        outError = "Manifest dosyasi bulunamadi: " + WideToUtf8(manifestPath.wstring());
        return false;
    }
    std::ifstream mfs(manifestPath, std::ios::binary);
    std::string manifestText((std::istreambuf_iterator<char>(mfs)), std::istreambuf_iterator<char>());
    if (manifestText.find("\"product\": \"Boost 4.0\"") == std::string::npos) {
        outError = "Manifest icerigi gecersiz (product alani eksik).";
        return false;
    }

    // 3. Her dosyanin gercek SHA-256 ozetini yeniden hesaplayip karsilastir.
    for (const ManifestRecord& rec : expectedRecords) {
        const fs::path installedPath = targetDir / Utf8ToWide(rec.relativePath);
        if (!fs::is_regular_file(installedPath, ec)) {
            outError = "Dogrulama sirasinda eksik dosya: " + rec.relativePath;
            return false;
        }
        std::string actualSha;
        uint64_t actualSize = 0;
        if (!ComputeFileSha256(installedPath, actualSha, actualSize, outError)) {
            return false;
        }
        if (actualSize != rec.sizeBytes || actualSha != rec.sha256) {
            outError = "SHA-256/boyut uyusmazligi: " + rec.relativePath;
            return false;
        }
        if (manifestText.find(rec.sha256) == std::string::npos) {
            outError = "SHA-256 manifest icinde bulunamadi: " + rec.relativePath;
            return false;
        }
    }
    return true;
}

using ProgressCallback = void (*)(int32_t percent, const std::string& status, void* userData);

/**
 * @brief  Kurulum planini hedef dizine kopyalar, SHA-256 manifesti uretir ve dogrular.
 * @param  dryRun True ise dosya kopyalamadan sadece plan ve kaynak kontrolu yapar.
 */
InstallResult ExecuteInstall(
    const fs::path& sourceDir,
    const fs::path& targetDir,
    const InstallOptions& options,
    bool dryRun,
    ProgressCallback progressCb,
    void* userData) {
    InstallResult result;

    if (progressCb != nullptr) {
        progressCb(5, "Kaynak dizin taraniyor...", userData);
    }

    std::error_code ec;
    if (!fs::is_directory(sourceDir, ec)) {
        result.errorMessage = "Kaynak dizin bulunamadi: " + WideToUtf8(sourceDir.wstring());
        return result;
    }

    const std::vector<PayloadEntry> plan = BuildInstallPlan(sourceDir, options, result.warnings);
    if (plan.empty()) {
        result.errorMessage = "Kurulacak gecerli Boost 4.0 dosyasi bulunamadi.";
        return result;
    }

    if (dryRun) {
        uint64_t plannedBytes = 0;
        for (const PayloadEntry& item : plan) {
            std::error_code fEc;
            const auto sz = fs::file_size(item.sourcePath, fEc);
            if (!fEc) {
                plannedBytes += sz;
            }
        }
        result.success = true;
        result.filesInstalled = plan.size();
        result.totalBytes = plannedBytes;
        result.summary = "Dry-run basarili: " + std::to_string(plan.size()) +
                         " dosya (" + std::to_string(plannedBytes) + " bayt) planlandi.";
        if (progressCb != nullptr) {
            progressCb(100, result.summary, userData);
        }
        return result;
    }

    fs::create_directories(targetDir, ec);
    if (ec) {
        result.errorMessage = "Hedef dizin olusturulamadi: " + WideToUtf8(targetDir.wstring()) + " (" + ec.message() + ")";
        return result;
    }

    std::vector<ManifestRecord> records;
    records.reserve(plan.size());
    uint64_t totalBytes = 0;

    for (size_t i = 0; i < plan.size(); ++i) {
        const PayloadEntry& item = plan[i];
        const int32_t pct = 10 + static_cast<int32_t>((i * 70u) / plan.size());
        if (progressCb != nullptr) {
            progressCb(pct, "Kopyalaniyor: " + WideToUtf8(item.relativeDest.generic_wstring()), userData);
        }

        const fs::path destPath = targetDir / item.relativeDest;
        if (destPath.has_parent_path()) {
            fs::create_directories(destPath.parent_path(), ec);
            if (ec) {
                result.errorMessage = "Alt dizin olusturulamadi: " + WideToUtf8(destPath.parent_path().wstring());
                return result;
            }
        }

        // Kaynak ve hedef ayni dosyaysa kopyalamayi atla, yalnizca dogrulama icin ozet al.
        std::error_code eqEc;
        const bool sameFile = fs::exists(destPath, eqEc) && fs::equivalent(item.sourcePath, destPath, eqEc);
        if (!sameFile) {
            fs::copy_file(item.sourcePath, destPath, fs::copy_options::overwrite_existing, ec);
            if (ec) {
                result.errorMessage = "Dosya kopyalanamadi: " + WideToUtf8(item.relativeDest.generic_wstring()) +
                                      " (" + ec.message() + ")";
                return result;
            }
        }

        std::string sha256;
        uint64_t bytes = 0;
        std::string hashErr;
        if (!ComputeFileSha256(destPath, sha256, bytes, hashErr)) {
            result.errorMessage = hashErr;
            return result;
        }

        records.push_back({ WideToUtf8(item.relativeDest.generic_wstring()), item.category, bytes, sha256 });
        totalBytes += bytes;
    }

    if (progressCb != nullptr) {
        progressCb(85, "SHA-256 manifest olusturuluyor...", userData);
    }

    const fs::path manifestPath = targetDir / kManifestFileName;
    if (!WriteSha256Manifest(manifestPath, sourceDir, targetDir, records, totalBytes, result.errorMessage)) {
        return result;
    }

    if (progressCb != nullptr) {
        progressCb(92, "Kurulum butunlugu (SHA-256) dogrulaniyor...", userData);
    }

    if (!VerifyInstalledManifest(targetDir, records, result.errorMessage)) {
        return result;
    }

    result.success = true;
    result.filesInstalled = records.size();
    result.totalBytes = totalBytes;
    result.manifestPath = manifestPath;
    result.summary = "Kurulum tamamlandi ve dogrulandi: " + std::to_string(records.size()) +
                     " dosya (" + std::to_string(totalBytes) + " bayt).";
    if (progressCb != nullptr) {
        progressCb(100, result.summary, userData);
    }
    return result;
}

// ============================================================================
// CLI Kip Isleyicileri (--help, --install, --self-test)
// ============================================================================

void PrintUsage() {
    PrintUtf8Line("BoostInstaller-4.0 — Boost 4.0 Kurulum Sihirbazi");
    PrintUtf8Line("Kullanim:");
    PrintUtf8Line("  BoostInstaller-4.0.exe                              (Etkilesimli Turkce sihirbaz)");
    PrintUtf8Line("  BoostInstaller-4.0.exe --install <hedef_dizin>      (Sessiz kurulum + SHA-256 manifest)");
    PrintUtf8Line("  BoostInstaller-4.0.exe --source <kaynak_dizin>      (Kaynak dizini belirt)");
    PrintUtf8Line("  BoostInstaller-4.0.exe --self-test                  (Dry-run + kopya + SHA-256 + dogrulama + temizlik)");
    PrintUtf8Line("  BoostInstaller-4.0.exe --help                       (Bu yardim metnini goster)");
}

void CliProgressPrinter(int32_t percent, const std::string& status, void* /*userData*/) {
    std::ostringstream oss;
    oss << "[" << std::setw(3) << percent << "%] " << status;
    PrintUtf8Line(oss.str());
}

int RunSelfTest(const fs::path& sourceDir) {
    PrintUtf8Line("=== BoostInstaller-4.0 --self-test ===");
    PrintUtf8Line("Kaynak dizin: " + WideToUtf8(sourceDir.wstring()));

    const InstallOptions opts{};

    // 1. Dry-run asama
    const InstallResult dryResult = ExecuteInstall(sourceDir, fs::path(), opts, /*dryRun=*/true, CliProgressPrinter, nullptr);
    if (!dryResult.success) {
        PrintErrLine("[FAIL] Dry-run basarisiz: " + dryResult.errorMessage);
        return 1;
    }
    for (const std::string& w : dryResult.warnings) {
        PrintUtf8Line("[WARN] " + w);
    }
    PrintUtf8Line("[PASS] " + dryResult.summary);

    // 2. Gecici dizin olustur (PID + timestamp ile cakismasiz)
    std::error_code ec;
    const fs::path tempBase = fs::temp_directory_path(ec);
    if (ec) {
        PrintErrLine("[FAIL] Temp dizini alinamadi: " + ec.message());
        return 2;
    }
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const fs::path tempDir = tempBase / (L"boost_4_0_installer_selftest_" + std::to_wstring(::GetCurrentProcessId()) + L"_" + std::to_wstring(stamp));

    // Kapsam cikisinda temizlik garantisi (RAII lambda benzeri struct)
    struct TempCleanup {
        fs::path path;
        ~TempCleanup() {
            std::error_code cleanEc;
            if (!path.empty() && fs::exists(path, cleanEc)) {
                fs::remove_all(path, cleanEc);
            }
        }
    } cleanup{ tempDir };

    // 3. Gercek kopyalama + SHA-256 manifest + dogrulama
    const InstallResult instResult = ExecuteInstall(sourceDir, tempDir, opts, /*dryRun=*/false, CliProgressPrinter, nullptr);
    if (!instResult.success) {
        PrintErrLine("[FAIL] Self-test kurulum/dogrulama basarisiz: " + instResult.errorMessage);
        return 3;
    }

    PrintUtf8Line("[PASS] Manifest: " + WideToUtf8(instResult.manifestPath.wstring()));
    PrintUtf8Line("[PASS] " + instResult.summary);

    // 4. Temizlik ve onay
    std::error_code rmEc;
    fs::remove_all(tempDir, rmEc);
    if (rmEc || fs::exists(tempDir, rmEc)) {
        PrintErrLine("[FAIL] Gecici dizin temizlenemedi: " + WideToUtf8(tempDir.wstring()));
        return 4;
    }
    cleanup.path.clear();
    PrintUtf8Line("[PASS] Gecici dizin temizlendi.");
    PrintUtf8Line("=== SELF-TEST SONUCU: BASARILI (exit 0) ===");
    return 0;
}

// ============================================================================
// Etkilesimli Turkce Kurulum Sihirbazi (Win32 + Double-Buffer GDI + std::jthread)
// ============================================================================

struct ComponentRow {
    ComponentId id;
    std::wstring title;
    std::wstring subtitle;
    RECT rect{};
    bool checked = true;
    bool hovered = false;
};

struct WizardState {
    HWND hwnd = nullptr;
    HWND editTarget = nullptr;
    HWND btnBrowse = nullptr;
    HWND btnInstall = nullptr;
    HWND btnClose = nullptr;

    ScopedGdi<HFONT> fontTitle;
    ScopedGdi<HFONT> fontSubtitle;
    ScopedGdi<HFONT> fontBody;
    ScopedGdi<HFONT> fontBodyBold;
    ScopedGdi<HFONT> fontSmall;
    ScopedGdi<HFONT> fontMono;
    ScopedGdi<HBRUSH> inputBrush;

    fs::path sourceDir;
    std::wstring targetDir = kDefaultInstallDir;
    std::array<ComponentRow, 4> components{};

    std::mutex statusMutex;
    int32_t progressPercent = 0;
    std::wstring statusText = L"Kurulum için hazır. Bileşenleri seçin ve 'Kurulumu Başlat' düğmesine tıklayın.";
    bool installing = false;
    bool finishedOk = false;
    bool finishedErr = false;
    std::jthread worker;
};

void WizardProgressBridge(int32_t percent, const std::string& status, void* userData) {
    auto* state = static_cast<WizardState*>(userData);
    if (state == nullptr || state->hwnd == nullptr) {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(state->statusMutex);
        state->progressPercent = std::clamp(percent, 0, 100);
        state->statusText = Utf8ToWide(status);
    }
    ::PostMessageW(state->hwnd, kMsgProgress, static_cast<WPARAM>(percent), 0);
}

void UpdateWizardFonts(WizardState& s, UINT dpi) {
    const auto scalePx = [dpi](int32_t px) noexcept -> int32_t {
        return -::MulDiv(px, static_cast<int32_t>(dpi), 96);
    };
    s.fontTitle.Reset(::CreateFontW(scalePx(20), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI"));
    s.fontSubtitle.Reset(::CreateFontW(scalePx(12), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI"));
    s.fontBody.Reset(::CreateFontW(scalePx(13), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI"));
    s.fontBodyBold.Reset(::CreateFontW(scalePx(13), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI"));
    s.fontSmall.Reset(::CreateFontW(scalePx(11), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI"));
    s.fontMono.Reset(::CreateFontW(scalePx(11), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, L"Cascadia Code"));
}

void FillRoundRect(HDC hdc, const RECT& rc, int32_t radius, COLORREF fillColor, COLORREF borderColor) {
    ScopedGdi<HBRUSH> brush(::CreateSolidBrush(fillColor));
    ScopedGdi<HPEN> pen(::CreatePen(PS_SOLID, 1, borderColor));
    HGDIOBJ oldBrush = ::SelectObject(hdc, brush.Get());
    HGDIOBJ oldPen = ::SelectObject(hdc, pen.Get());
    ::RoundRect(hdc, rc.left, rc.top, rc.right, rc.bottom, radius, radius);
    ::SelectObject(hdc, oldBrush);
    ::SelectObject(hdc, oldPen);
}

void DrawWizardSurface(HDC hdc, const RECT& client, WizardState& s) {
    // Arka plan
    ScopedGdi<HBRUSH> bgBrush(::CreateSolidBrush(Theme::kBgBody));
    ::FillRect(hdc, &client, bgBrush.Get());

    // Ust baslik seridi (header)
    RECT header{ 0, 0, client.right, 84 };
    ScopedGdi<HBRUSH> headerBrush(::CreateSolidBrush(Theme::kBgHeader));
    ::FillRect(hdc, &header, headerBrush.Get());

    // Alt sinir cizgisi
    RECT headerLine{ 0, 83, client.right, 84 };
    ScopedGdi<HBRUSH> borderBrush(::CreateSolidBrush(Theme::kBorder));
    ::FillRect(hdc, &headerLine, borderBrush.Get());

    // Vurgu cubugu (sol ustte temiz 4px cizgi)
    RECT accentMark{ 24, 22, 28, 62 };
    ScopedGdi<HBRUSH> accentBrush(::CreateSolidBrush(Theme::kAccent));
    ::FillRect(hdc, &accentMark, accentBrush.Get());

    ::SetBkMode(hdc, TRANSPARENT);

    // Baslik ve alt baslik
    ::SelectObject(hdc, s.fontTitle.Get());
    ::SetTextColor(hdc, Theme::kTextPrimary);
    RECT titleRc{ 40, 20, client.right - 24, 48 };
    ::DrawTextW(hdc, L"Boost 4.0 Kurulum Sihirbazı", -1, &titleRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    ::SelectObject(hdc, s.fontSubtitle.Get());
    ::SetTextColor(hdc, Theme::kTextMuted);
    RECT subRc{ 40, 46, client.right - 24, 68 };
    ::DrawTextW(hdc, L"Boost IDE 4.0, BIB SDK, Derleme Betikleri, Güvenlik ve Runtime DLL Paketleri", -1,
                &subRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    // Kaynak dizin bilgisi
    ::SelectObject(hdc, s.fontSmall.Get());
    ::SetTextColor(hdc, Theme::kTextMuted);
    RECT srcLabelRc{ 24, 98, client.right - 24, 116 };
    const std::wstring srcLine = L"Kaynak Paket Dizini: " + s.sourceDir.wstring();
    ::DrawTextW(hdc, srcLine.c_str(), -1, &srcLabelRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_PATH_ELLIPSIS);

    // Bilesen bolum basligi
    ::SelectObject(hdc, s.fontBodyBold.Get());
    ::SetTextColor(hdc, Theme::kTextPrimary);
    RECT compHdrRc{ 24, 128, client.right - 24, 150 };
    ::DrawTextW(hdc, L"Kurulacak Bileşenler", -1, &compHdrRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    // 4 bilesen karti (4px/8px izgara hizalamasi)
    for (size_t i = 0; i < s.components.size(); ++i) {
        auto& row = s.components[i];
        const int32_t top = 156 + static_cast<int32_t>(i) * 58;
        row.rect = RECT{ 24, top, client.right - 24, top + 50 };

        const COLORREF fill = row.hovered && !s.installing ? Theme::kBgCardHover : Theme::kBgCard;
        const COLORREF brd = row.checked ? Theme::kBorderStrong : Theme::kBorder;
        FillRoundRect(hdc, row.rect, 6, fill, brd);

        // Onay kutusu
        RECT chk{ row.rect.left + 14, row.rect.top + 16, row.rect.left + 32, row.rect.top + 34 };
        FillRoundRect(hdc, chk, 4, row.checked ? Theme::kAccent : Theme::kBgInput,
                      row.checked ? Theme::kAccent : Theme::kBorderStrong);
        if (row.checked) {
            ScopedGdi<HPEN> tickPen(::CreatePen(PS_SOLID, 2, Theme::kTextPrimary));
            HGDIOBJ oldPen = ::SelectObject(hdc, tickPen.Get());
            ::MoveToEx(hdc, chk.left + 4, chk.top + 9, nullptr);
            ::LineTo(hdc, chk.left + 7, chk.top + 12);
            ::LineTo(hdc, chk.left + 14, chk.top + 5);
            ::SelectObject(hdc, oldPen);
        }

        // Bilesen basligi ve alt aciklamasi
        ::SelectObject(hdc, s.fontBodyBold.Get());
        ::SetTextColor(hdc, Theme::kTextPrimary);
        RECT tRc{ row.rect.left + 46, row.rect.top + 7, row.rect.right - 16, row.rect.top + 27 };
        ::DrawTextW(hdc, row.title.c_str(), -1, &tRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        ::SelectObject(hdc, s.fontSmall.Get());
        ::SetTextColor(hdc, Theme::kTextMuted);
        RECT dRc{ row.rect.left + 46, row.rect.top + 26, row.rect.right - 16, row.rect.top + 44 };
        ::DrawTextW(hdc, row.subtitle.c_str(), -1, &dRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    }

    // Hedef dizin etiketi
    ::SelectObject(hdc, s.fontBodyBold.Get());
    ::SetTextColor(hdc, Theme::kTextPrimary);
    RECT dstHdrRc{ 24, 398, client.right - 24, 418 };
    ::DrawTextW(hdc, L"Hedef Kurulum Dizini", -1, &dstHdrRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    // Ilerleme cubugu ve durum metni
    int32_t pct = 0;
    std::wstring statusCopy;
    {
        std::lock_guard<std::mutex> lock(s.statusMutex);
        pct = s.progressPercent;
        statusCopy = s.statusText;
    }

    RECT barTrack{ 24, 466, client.right - 24, 478 };
    FillRoundRect(hdc, barTrack, 6, Theme::kTrackBg, Theme::kBorder);
    if (pct > 0) {
        const int32_t fillW = std::max<int32_t>(8, ((barTrack.right - barTrack.left) * pct) / 100);
        RECT barFill{ barTrack.left, barTrack.top, std::min<int32_t>(barTrack.right, barTrack.left + fillW), barTrack.bottom };
        const COLORREF barColor = s.finishedErr ? Theme::kError : (s.finishedOk ? Theme::kSuccess : Theme::kAccent);
        FillRoundRect(hdc, barFill, 6, barColor, barColor);
    }

    ::SelectObject(hdc, s.fontSmall.Get());
    ::SetTextColor(hdc, s.finishedErr ? Theme::kError : (s.finishedOk ? Theme::kSuccess : Theme::kTextBody));
    RECT stRc{ 24, 484, client.right - 24, 504 };
    ::DrawTextW(hdc, statusCopy.c_str(), -1, &stRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    // Alt bolum cizgisi
    RECT footerLine{ 0, 514, client.right, 515 };
    ::FillRect(hdc, &footerLine, borderBrush.Get());
}

void DrawOwnerButton(const DRAWITEMSTRUCT* dis, WizardState& s) {
    const bool isPrimary = (dis->CtlID == kControlInstallBtn);
    const bool disabled = (dis->itemState & ODS_DISABLED) != 0;
    const bool pressed = (dis->itemState & ODS_SELECTED) != 0;

    COLORREF bg = isPrimary ? Theme::kAccent : Theme::kBgCard;
    COLORREF brd = isPrimary ? Theme::kAccent : Theme::kBorderStrong;
    COLORREF fg = Theme::kTextPrimary;

    if (disabled) {
        bg = Theme::kBgCard;
        brd = Theme::kBorder;
        fg = Theme::kTextMuted;
    } else if (pressed) {
        bg = isPrimary ? Theme::kAccentPress : Theme::kBgCardHover;
    } else if (isPrimary) {
        bg = Theme::kAccentHover;
    }

    FillRoundRect(dis->hDC, dis->rcItem, 6, bg, brd);

    wchar_t text[128]{};
    ::GetWindowTextW(dis->hwndItem, text, 128);
    ::SetBkMode(dis->hDC, TRANSPARENT);
    ::SelectObject(dis->hDC, isPrimary ? s.fontBodyBold.Get() : s.fontBody.Get());
    ::SetTextColor(dis->hDC, fg);
    RECT rc = dis->rcItem;
    ::DrawTextW(dis->hDC, text, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

std::wstring BrowseForFolder(HWND owner, const std::wstring& initialDir) {
    std::wstring selected;
    const HRESULT initHr = ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    const bool needUninit = SUCCEEDED(initHr);

    ScopedCom<IFileOpenDialog> dlg;
    if (SUCCEEDED(::CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_ALL, IID_PPV_ARGS(dlg.Put())))) {
        DWORD opts = 0;
        if (SUCCEEDED(dlg->GetOptions(&opts))) {
            dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
        }
        dlg->SetTitle(L"Boost 4.0 Kurulum Klasörünü Seçin");
        if (!initialDir.empty()) {
            ScopedCom<IShellItem> folderItem;
            if (SUCCEEDED(::SHCreateItemFromParsingName(initialDir.c_str(), nullptr, IID_PPV_ARGS(folderItem.Put())))) {
                dlg->SetFolder(folderItem.Get());
            }
        }
        if (SUCCEEDED(dlg->Show(owner))) {
            ScopedCom<IShellItem> resultItem;
            if (SUCCEEDED(dlg->GetResult(resultItem.Put()))) {
                PWSTR pathPtr = nullptr;
                if (SUCCEEDED(resultItem->GetDisplayName(SIGDN_FILESYSPATH, &pathPtr)) && pathPtr != nullptr) {
                    selected = pathPtr;
                    ::CoTaskMemFree(pathPtr);
                }
            }
        }
    }

    if (needUninit) {
        ::CoUninitialize();
    }
    return selected;
}

void StartWizardInstall(WizardState& s) {
    if (s.installing) {
        return;
    }

    wchar_t pathBuf[1024]{};
    ::GetWindowTextW(s.editTarget, pathBuf, 1024);
    const std::wstring target = pathBuf;
    if (target.empty()) {
        ::MessageBoxW(s.hwnd, L"Lütfen geçerli bir hedef kurulum dizini girin.", L"Boost 4.0 Kurulum", MB_ICONWARNING | MB_OK);
        return;
    }

    InstallOptions opts{};
    opts.includeIde = s.components[0].checked;
    opts.includeSdk = s.components[1].checked;
    opts.includeScripts = s.components[2].checked;
    opts.includeSecurityAndRuntime = s.components[3].checked;
    if (!opts.includeIde && !opts.includeSdk && !opts.includeScripts && !opts.includeSecurityAndRuntime) {
        ::MessageBoxW(s.hwnd, L"En az bir bileşen seçmelisiniz.", L"Boost 4.0 Kurulum", MB_ICONWARNING | MB_OK);
        return;
    }

    s.installing = true;
    s.finishedOk = false;
    s.finishedErr = false;
    ::EnableWindow(s.btnInstall, FALSE);
    ::EnableWindow(s.btnBrowse, FALSE);
    ::EnableWindow(s.editTarget, FALSE);
    ::SetWindowTextW(s.btnInstall, L"Kuruluyor...");

    const fs::path srcDir = s.sourceDir;
    const fs::path dstDir(target);

    // Kurulum ve SHA-256 dogrulama ana UI thread'i dondurmadan std::jthread icinde yapilir.
    s.worker = std::jthread([&s, srcDir, dstDir, opts](std::stop_token /*st*/) {
        const InstallResult res = ExecuteInstall(srcDir, dstDir, opts, /*dryRun=*/false, WizardProgressBridge, &s);
        {
            std::lock_guard<std::mutex> lock(s.statusMutex);
            s.progressPercent = res.success ? 100 : s.progressPercent;
            s.statusText = Utf8ToWide(res.success ? res.summary : ("Hata: " + res.errorMessage));
        }
        ::PostMessageW(s.hwnd, kMsgFinished, res.success ? 1 : 0, 0);
    });
}

LRESULT CALLBACK WizardWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* state = reinterpret_cast<WizardState*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));

    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
            state = static_cast<WizardState*>(cs->lpCreateParams);
            state->hwnd = hwnd;
            ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));

            const UINT dpi = ::GetDpiForWindow(hwnd);
            UpdateWizardFonts(*state, dpi == 0 ? 96u : dpi);
            state->inputBrush.Reset(::CreateSolidBrush(Theme::kBgInput));

            state->components[0] = { ComponentId::Ide, L"Boost IDE 4.0", L"BoostIDE-4.0.exe — DirectX 12 + ImGui 1.93.0 geliştirme ortamı", {}, true, false };
            state->components[1] = { ComponentId::Sdk, L"BIB SDK ve Çekirdek Kütüphane", L"bibcompiler_sdk.exe + bcs.dll — Boost 4.0 derleyici ve C-ABI SDK", {}, true, false };
            state->components[2] = { ComponentId::Scripts, L"CMD ve Bash Betikleri", L"boost-build.cmd + boost-build.sh — Komut satırı derleme sarmalayıcıları", {}, true, false };
            state->components[3] = { ComponentId::SecurityAndRuntime, L"Güvenlik DLL'leri, Yapılandırma ve Runtime", L"security32/64.dll, windows32-cw2-boost.dll, supabase_config.json ve vcpkg DLL'leri", {}, true, false };

            state->editTarget = ::CreateWindowExW(
                WS_EX_CLIENTEDGE, L"EDIT", state->targetDir.c_str(),
                WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                24, 424, kWindowW - 156, 30, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kControlTargetEdit)),
                cs->hInstance, nullptr);
            ::SendMessageW(state->editTarget, WM_SETFONT, reinterpret_cast<WPARAM>(state->fontMono.Get()), TRUE);

            state->btnBrowse = ::CreateWindowExW(
                0, L"BUTTON", L"Gözat...",
                WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                kWindowW - 122, 424, 98, 30, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kControlBrowseBtn)),
                cs->hInstance, nullptr);

            state->btnInstall = ::CreateWindowExW(
                0, L"BUTTON", L"Kurulumu Başlat",
                WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                kWindowW - 294, 526, 162, 34, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kControlInstallBtn)),
                cs->hInstance, nullptr);

            state->btnClose = ::CreateWindowExW(
                0, L"BUTTON", L"Kapat",
                WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                kWindowW - 122, 526, 98, 34, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kControlCloseBtn)),
                cs->hInstance, nullptr);

            const BOOL dark = TRUE;
            ::DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
            return 0;
        }

        case WM_CTLCOLOREDIT: {
            if (state != nullptr) {
                HDC editDc = reinterpret_cast<HDC>(wParam);
                ::SetTextColor(editDc, Theme::kTextPrimary);
                ::SetBkColor(editDc, Theme::kBgInput);
                return reinterpret_cast<LRESULT>(state->inputBrush.Get());
            }
            break;
        }

        case WM_DRAWITEM: {
            if (state != nullptr) {
                auto* dis = reinterpret_cast<DRAWITEMSTRUCT*>(lParam);
                DrawOwnerButton(dis, *state);
                return TRUE;
            }
            break;
        }

        case WM_MOUSEMOVE: {
            if (state != nullptr) {
                const POINT pt{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
                bool changed = false;
                for (auto& row : state->components) {
                    const bool over = ::PtInRect(&row.rect, pt) != FALSE;
                    if (over != row.hovered) {
                        row.hovered = over;
                        changed = true;
                    }
                }
                if (changed) {
                    ::InvalidateRect(hwnd, nullptr, FALSE);
                }
            }
            break;
        }

        case WM_LBUTTONDOWN: {
            if (state != nullptr && !state->installing) {
                const POINT pt{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
                for (auto& row : state->components) {
                    if (::PtInRect(&row.rect, pt) != FALSE) {
                        row.checked = !row.checked;
                        ::InvalidateRect(hwnd, nullptr, FALSE);
                        break;
                    }
                }
            }
            break;
        }

        case WM_COMMAND: {
            if (state != nullptr) {
                const DWORD id = LOWORD(wParam);
                if (id == kControlBrowseBtn && !state->installing) {
                    wchar_t cur[1024]{};
                    ::GetWindowTextW(state->editTarget, cur, 1024);
                    const std::wstring picked = BrowseForFolder(hwnd, cur);
                    if (!picked.empty()) {
                        state->targetDir = picked;
                        ::SetWindowTextW(state->editTarget, picked.c_str());
                    }
                } else if (id == kControlInstallBtn && !state->installing) {
                    StartWizardInstall(*state);
                } else if (id == kControlCloseBtn) {
                    ::PostMessageW(hwnd, WM_CLOSE, 0, 0);
                }
            }
            return 0;
        }

        case kMsgProgress:
            ::InvalidateRect(hwnd, nullptr, FALSE);
            return 0;

        case kMsgFinished: {
            if (state != nullptr) {
                const bool ok = (wParam != 0);
                state->installing = false;
                state->finishedOk = ok;
                state->finishedErr = !ok;
                ::EnableWindow(state->btnInstall, TRUE);
                ::EnableWindow(state->btnBrowse, TRUE);
                ::EnableWindow(state->editTarget, TRUE);
                ::SetWindowTextW(state->btnInstall, ok ? L"Yeniden Kur" : L"Tekrar Dene");
                ::InvalidateRect(hwnd, nullptr, FALSE);
                if (state->worker.joinable()) {
                    state->worker.join();
                }
            }
            return 0;
        }

        case WM_PAINT: {
            if (state != nullptr) {
                PAINTSTRUCT ps{};
                HDC hdc = ::BeginPaint(hwnd, &ps);
                RECT client{};
                ::GetClientRect(hwnd, &client);
                const int32_t w = client.right - client.left;
                const int32_t h = client.bottom - client.top;

                // Titresimsiz (flicker-free) cizim icin cift tampon (double buffer) kullanilir.
                HDC memDc = ::CreateCompatibleDC(hdc);
                ScopedGdi<HBITMAP> backBmp(::CreateCompatibleBitmap(hdc, w, h));
                HGDIOBJ oldBmp = ::SelectObject(memDc, backBmp.Get());

                DrawWizardSurface(memDc, client, *state);
                ::BitBlt(hdc, 0, 0, w, h, memDc, 0, 0, SRCCOPY);

                ::SelectObject(memDc, oldBmp);
                ::DeleteDC(memDc);
                ::EndPaint(hwnd, &ps);
                return 0;
            }
            break;
        }

        case WM_ERASEBKGND:
            return 1;

        case WM_CLOSE:
            if (state != nullptr && state->installing) {
                ::MessageBoxW(hwnd, L"Kurulum devam ediyor. Lütfen tamamlanmasını bekleyin.", L"Boost 4.0 Kurulum", MB_ICONINFORMATION | MB_OK);
                return 0;
            }
            ::DestroyWindow(hwnd);
            return 0;

        case WM_DESTROY:
            if (state != nullptr && state->worker.joinable()) {
                state->worker.join();
            }
            ::PostQuitMessage(0);
            return 0;

        default:
            break;
    }

    return ::DefWindowProcW(hwnd, msg, wParam, lParam);
}

int RunInteractiveWizard(HINSTANCE hInstance, const fs::path& sourceDir) {
    ::SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WizardWndProc;
    wc.hInstance = hInstance;
    wc.hCursor = ::LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kWindowClassName;
    if (!::RegisterClassExW(&wc)) {
        return 10;
    }

    WizardState state;
    state.sourceDir = sourceDir;

    RECT wr{ 0, 0, kWindowW, kWindowH };
    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    ::AdjustWindowRect(&wr, style, FALSE);
    const int32_t winW = wr.right - wr.left;
    const int32_t winH = wr.bottom - wr.top;
    const int32_t posX = (::GetSystemMetrics(SM_CXSCREEN) - winW) / 2;
    const int32_t posY = (::GetSystemMetrics(SM_CYSCREEN) - winH) / 2;

    HWND hwnd = ::CreateWindowExW(
        0, kWindowClassName, L"Boost 4.0 — Kurulum Sihirbazı",
        style, posX, posY, winW, winH, nullptr, nullptr, hInstance, &state);
    if (hwnd == nullptr) {
        return 11;
    }

    ::ShowWindow(hwnd, SW_SHOW);
    ::UpdateWindow(hwnd);

    MSG msg{};
    while (::GetMessageW(&msg, nullptr, 0, 0) > 0) {
        ::TranslateMessage(&msg);
        ::DispatchMessageW(&msg);
    }
    return 0;
}

} // namespace

// ============================================================================
// Giris Noktasi (Thin Entry: CLI ayristirma ve yonlendirme)
// ============================================================================

int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE /*hPrevInstance*/, LPSTR /*lpCmdLine*/, int /*nCmdShow*/) {
    int argc = 0;
    LPWSTR* argv = ::CommandLineToArgvW(::GetCommandLineW(), &argc);

    bool modeHelp = false;
    bool modeSelfTest = false;
    bool modeInstall = false;
    fs::path sourceDir = GetExecutableDir();
    fs::path installDir;

    if (argv != nullptr) {
        for (int i = 1; i < argc; ++i) {
            const std::wstring_view arg(argv[i]);
            if (arg == L"--help" || arg == L"-h" || arg == L"/?") {
                modeHelp = true;
            } else if (arg == L"--self-test") {
                modeSelfTest = true;
            } else if (arg == L"--source" && i + 1 < argc) {
                sourceDir = argv[++i];
            } else if (arg == L"--install" && i + 1 < argc) {
                modeInstall = true;
                installDir = argv[++i];
            }
        }
        ::LocalFree(argv);
    }

    if (modeHelp || modeSelfTest || modeInstall) {
        AttachCliConsoleIfNeeded();
    }

    if (modeHelp) {
        PrintUsage();
        return 0;
    }

    if (modeSelfTest) {
        return RunSelfTest(sourceDir);
    }

    if (modeInstall) {
        if (installDir.empty()) {
            PrintErrLine("[HATA] --install icin hedef dizin belirtilmelidir.");
            return 1;
        }
        const InstallResult res = ExecuteInstall(
            sourceDir, installDir, InstallOptions{}, /*dryRun=*/false, CliProgressPrinter, nullptr);
        if (!res.success) {
            PrintErrLine("[HATA] Kurulum basarisiz: " + res.errorMessage);
            return 2;
        }
        for (const std::string& w : res.warnings) {
            PrintUtf8Line("[WARN] " + w);
        }
        PrintUtf8Line("[OK] " + res.summary);
        PrintUtf8Line("[OK] Manifest: " + WideToUtf8(res.manifestPath.wstring()));
        return 0;
    }

    return RunInteractiveWizard(hInstance, sourceDir);
}
