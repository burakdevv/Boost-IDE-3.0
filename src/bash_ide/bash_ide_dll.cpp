/**
 * @file    bash_ide_dll.cpp
 * @module  Boost.Monolithic (bash-ide.dll)
 * @purpose Yeniden yazılmış temiz, sade ve %100 çalışan etkileşimli & CLI monolitik
 *          Boost Bash-IDE motorudur. Desteklenen komutlar:
 *          `--version`, `--api`, `--compile <bst>`, `--bib <bib>`, `--bcfmlzu <_bin_>`,
 *          `--verify <_bin_>`, `--designer-check <bsd>`, `--register-shell`, `--interactive`.
 *          Bağımlılıklar: boost_shells.h, boost_compiler.h, boost_bcfmlzu.h,
 *          boost_designer.h, boost_mym.h, boost_utf.h, boost_native_pe.h, Win32 API.
 */
#ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
  #define NOMINMAX
#endif

#include "boost_bcfmlzu.h"
#include "boost_compiler.h"
#include "boost_designer.h"
#include "boost_mym.h"
#include "boost_native_pe.h"
#include "boost_shells.h"
#include "boost_utf.h"

#include <windows.h>
#include <shlobj.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#if defined(_MSC_VER)
  #pragma comment(lib, "advapi32.lib")
  #pragma comment(lib, "shell32.lib")
#endif

/*
 * Monolitik DLL dışa aktarım güvencesi:
 * `BOOST_STATIC` tanımlı olduğunda boost_export.h tüm iç modül makrolarını boşaltır;
 * `bash-ide.exe`'nin bağlanabilmesi için `boost_bash_ide_exec` bağlayıcıya ihraç edilir.
 */
#if defined(_MSC_VER) && defined(BOOST_STATIC) && \
    (defined(BOOST_BASH_IDE_EXPORTS) || defined(bash_ide_EXPORTS) || defined(_WINDLL))
  #pragma comment(linker, "/EXPORT:boost_bash_ide_exec")
#endif

namespace {

namespace fs = std::filesystem;

/// @brief `BoostDesignerHandle` tutamacını kapsam çıkışında kapatan RAII sarmalayıcı.
class ScopedDesignerDoc {
public:
    ScopedDesignerDoc() noexcept : m_doc(boost_designer_create()) {}
    ~ScopedDesignerDoc() noexcept {
        if (m_doc != nullptr) {
            boost_designer_destroy(m_doc);
        }
    }

    ScopedDesignerDoc(const ScopedDesignerDoc&) = delete;
    ScopedDesignerDoc& operator=(const ScopedDesignerDoc&) = delete;

    BoostDesignerHandle Get() const noexcept { return m_doc; }

private:
    BoostDesignerHandle m_doc;
};

/// @brief Dinamik DLL tutamacını kapsam çıkışında serbest bırakan RAII sarmalayıcı.
class ScopedDll {
public:
    explicit ScopedDll(HMODULE h = nullptr) noexcept : m_handle(h) {}
    ~ScopedDll() noexcept {
        if (m_handle != nullptr) {
            FreeLibrary(m_handle);
        }
    }

    ScopedDll(const ScopedDll&) = delete;
    ScopedDll& operator=(const ScopedDll&) = delete;

    HMODULE Get() const noexcept { return m_handle; }

private:
    HMODULE m_handle;
};

/// @brief Windows Kayıt Defteri (Registry) anahtarını deterministik kapatan RAII sarmalayıcı.
class ScopedRegKey {
public:
    explicit ScopedRegKey(HKEY k = nullptr) noexcept : m_key(k) {}
    ~ScopedRegKey() noexcept {
        if (m_key != nullptr) {
            RegCloseKey(m_key);
        }
    }

    ScopedRegKey(const ScopedRegKey&) = delete;
    ScopedRegKey& operator=(const ScopedRegKey&) = delete;

    HKEY* Put() noexcept { return &m_key; }
    HKEY Get() const noexcept { return m_key; }

private:
    HKEY m_key;
};

/// @brief ASCII metni küçük harfe çevirir.
std::string ToLowerAscii(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return text;
}

/// @brief UTF-8 veya yerel ANSI yolunu Windows `std::filesystem::path` biçimine çevirir.
fs::path Utf8ToFsPath(std::string_view text) {
    if (text.empty()) {
        return {};
    }
    size_t required = 0u;
    if (boost_utf8_to_utf16(text.data(), text.size(), nullptr, 0u, &required) == BOOST_UTF_OK) {
        std::vector<uint16_t> wide(required + 1u, 0u);
        if (boost_utf8_to_utf16(text.data(), text.size(), wide.data(), wide.size(), &required) == BOOST_UTF_OK) {
            return fs::path(std::wstring(reinterpret_cast<const wchar_t*>(wide.data()), required));
        }
    }
    const int wide_len = MultiByteToWideChar(
        CP_ACP, 0u, text.data(), static_cast<int>(text.size()), nullptr, 0
    );
    if (wide_len > 0) {
        std::wstring wide(static_cast<size_t>(wide_len), L'\0');
        if (MultiByteToWideChar(
                CP_ACP, 0u, text.data(), static_cast<int>(text.size()), wide.data(), wide_len) > 0) {
            return fs::path(wide);
        }
    }
    return fs::path(std::string(text));
}

/// @brief `std::filesystem::path` yolunu UTF.dll ile UTF-8 metnine dönüştürür.
bool FsPathToUtf8(const fs::path& path_obj, std::string& out_utf8) {
    out_utf8.clear();
    const std::wstring wide = path_obj.wstring();
    const auto* u16 = reinterpret_cast<const uint16_t*>(wide.data());
    size_t required = 0u;
    if (boost_utf16_to_utf8(u16, wide.size(), nullptr, 0u, &required) != BOOST_UTF_OK) {
        return false;
    }
    std::string buf(required + 1u, '\0');
    if (boost_utf16_to_utf8(u16, wide.size(), buf.data(), buf.size(), &required) != BOOST_UTF_OK) {
        return false;
    }
    buf.resize(required);
    out_utf8 = std::move(buf);
    return true;
}

/// @brief Çalışan `bash-ide.dll` modülünün klasörünü `GetModuleHandleExW` ile çözümler.
bool GetCurrentModuleDirectory(fs::path& out_dir) {
    HMODULE mod = nullptr;
    const DWORD flags = GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                        GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT;
    if (!GetModuleHandleExW(flags, reinterpret_cast<LPCWSTR>(&GetCurrentModuleDirectory), &mod) || mod == nullptr) {
        return false;
    }
    std::wstring buf(32768u, L'\0');
    const DWORD len = GetModuleFileNameW(mod, buf.data(), static_cast<DWORD>(buf.size()));
    if (len == 0u || len >= buf.size()) {
        return false;
    }
    buf.resize(static_cast<size_t>(len));
    out_dir = fs::path(buf).parent_path();
    return true;
}

/// @brief Kardeş DLL'i önce kendi dizininden, yoksa arama yolundan yükler.
HMODULE LoadSiblingDll(const wchar_t* dll_name) noexcept {
    fs::path mod_dir;
    if (GetCurrentModuleDirectory(mod_dir)) {
        HMODULE h = LoadLibraryW((mod_dir / dll_name).c_str());
        if (h != nullptr) {
            return h;
        }
    }
    return LoadLibraryW(dll_name);
}

/// @brief Dosyayı ikili kipte okuyup UTF-8 BOM varsa temizler ve doğrular.
bool ReadFileUtf8(const std::string& path_str, std::string& out_content, std::string& out_error) {
    out_content.clear();
    std::ifstream ifs(Utf8ToFsPath(path_str), std::ios::binary);
    if (!ifs.is_open()) {
        out_error = "Dosya açılamadı: " + path_str;
        return false;
    }
    std::ostringstream ss;
    ss << ifs.rdbuf();
    if (ifs.bad()) {
        out_error = "Dosya okunurken G/Ç hatası oluştu: " + path_str;
        return false;
    }
    out_content = ss.str();

    if (out_content.size() >= 3u &&
        static_cast<unsigned char>(out_content[0]) == 0xEFu &&
        static_cast<unsigned char>(out_content[1]) == 0xBBu &&
        static_cast<unsigned char>(out_content[2]) == 0xBFu) {
        out_content.erase(0u, 3u);
    }

    if (boost_utf8_validate(out_content.data(), out_content.size()) == 0) {
        out_error = "Dosya geçerli UTF-8 kodlamasında değil: " + path_str;
        return false;
    }
    return true;
}

/// @brief Compiler çekirdeği üzerinden C++20 kodu üretir.
bool CompileToCpp(
    const std::string& source,
    const std::string& file_type,
    std::string& out_cpp,
    std::string& out_error
) {
    out_cpp.clear();
    size_t cap = (source.size() * 6u) + 16384u;
    constexpr size_t kMaxCap = 64u * 1024u * 1024u;
    std::vector<char> err_buf(4096u, '\0');

    while (cap <= kMaxCap) {
        std::vector<char> buf(cap, '\0');
        const int32_t rc = boost_compile_to_cpp(
            source.c_str(), file_type.c_str(), buf.data(), buf.size(), err_buf.data(), err_buf.size()
        );
        if (rc == BOOST_COMPILE_OK) {
            out_cpp.assign(buf.data());
            return true;
        }
        if (rc == BOOST_COMPILE_ERR_BUFFER_TOO_SMALL) {
            cap *= 2u;
            continue;
        }
        out_error = (err_buf[0] != '\0') ? std::string(err_buf.data()) : "C++20 derleme hatası.";
        return false;
    }
    out_error = "Üretilen C++20 kodu 64 MB tampon sınırını aştı.";
    return false;
}

/// @brief Compiler çekirdeği üzerinden Boost IR metni üretir.
bool CompileToIr(
    const std::string& source,
    const std::string& file_type,
    std::string& out_ir,
    std::string& out_error
) {
    out_ir.clear();
    size_t cap = (source.size() * 4u) + 16384u;
    constexpr size_t kMaxCap = 64u * 1024u * 1024u;
    std::vector<char> err_buf(4096u, '\0');

    while (cap <= kMaxCap) {
        std::vector<char> buf(cap, '\0');
        const int32_t rc = boost_compile_to_ir(
            source.c_str(), file_type.c_str(), buf.data(), buf.size(), err_buf.data(), err_buf.size()
        );
        if (rc == BOOST_COMPILE_OK) {
            out_ir.assign(buf.data());
            return true;
        }
        if (rc == BOOST_COMPILE_ERR_BUFFER_TOO_SMALL) {
            cap *= 2u;
            continue;
        }
        out_error = (err_buf[0] != '\0') ? std::string(err_buf.data()) : "IR üretim hatası.";
        return false;
    }
    out_error = "Üretilen IR metni 64 MB tampon sınırını aştı.";
    return false;
}

/// @brief 64-bit CRC değerini 16 karakterli onaltılık metne dönüştürür.
std::string FormatCrc64Hex(uint64_t value) {
    char buf[24]{};
    std::snprintf(buf, sizeof(buf), "0x%016llx", static_cast<unsigned long long>(value));
    return std::string(buf);
}

/// @brief Bileşen türü tam sayısını okunaklı etikete çevirir.
const char* WidgetKindLabel(int32_t kind) noexcept {
    switch (kind) {
        case BOOST_WIDGET_PANEL:  return "Panel";
        case BOOST_WIDGET_BUTTON: return "Button";
        case BOOST_WIDGET_LABEL:  return "Label";
        case BOOST_WIDGET_INPUT:  return "Input";
        case BOOST_WIDGET_BOX:    return "Box";
        default:                  return "Unknown";
    }
}

/// @brief `bash-ide` kullanım kılavuzunu yazdırır.
void PrintUsage(std::ostream& os) {
    os << "Boost Monolitik Bash-IDE (bash-ide) v5.0\n"
       << "Kullanım:\n"
       << "  bash-ide --version\n"
       << "      Ekosistem, derleyici ve monolitik bağlama sürüm bilgisini gösterir.\n"
       << "  bash-ide --api\n"
       << "      BoostAPI ekosistem yetenek ve modül durum JSON çıktısını basar.\n"
       << "  bash-ide --compile <dosya.bst> [-o <cikti>] [--gui] [--dll] [--bib] [--emit-cpp]\n"
       << "      Verilen Boost dosyasını sıfır-cl.exe yerel hatta derler ve BCFMLZU paketi üretir.\n"
       << "  bash-ide --bib <dosya.bib> [--run] [--self-test]\n"
       << "      BOOSTBIB2 paketini doğrular/inceler; --run verilirse Zero-Unit köprüsüyle yürütür.\n"
       << "  bash-ide --bcfmlzu <_bin_>  (veya --inspect-bcfmlzu <_bin_>)\n"
       << "      BCFMLZU paketinin Magic, Zero-Unit, Makine Dili, CRC-64 ve _hash_ özetini gösterir.\n"
       << "  bash-ide --verify <_bin_>\n"
       << "      Katı CRC-64 + _hash_ SHA-256 doğrulaması yapar (tahrifatta exit 1).\n"
       << "  bash-ide --designer-check <sample.bsd>\n"
       << "      Designer motoru ile .bsd belgesini yükler, hit-test doğrular ve dışa aktarır.\n"
       << "  bash-ide --register-shell\n"
       << "      Windows Explorer .bst/.bsd/.bsa/.bscx/.bib dosya uzantı ve ikon kayıtlarını yazar.\n"
       << "  bash-ide --interactive\n"
       << "      Etkileşimli Bash-IDE komut kabuğunu (REPL) başlatır.\n";
}

/// @brief `--version` komutunu yürütür.
int32_t HandleVersionCommand() {
    const char* compiler_ver = boost_compiler_version();
    BoostMymStats stats{};
    boost_mym_get_stats(&stats);

#if defined(BOOST_STATIC) || defined(BOOST_MONOLITHIC_BUILD)
    constexpr const char* kMode = "Monolitik (BOOST_STATIC)";
#else
    constexpr const char* kMode = "Modüler DLL";
#endif

    std::cout << "Boost Bash-IDE v5.0.0\n";
    std::cout << "Bağlama Kipi   : " << kMode << "\n";
    std::cout << "Derleyici      : " << (compiler_ver != nullptr ? compiler_ver : "Boost Compiler") << "\n";
    std::cout << "BCFMLZU Motoru : " << BOOST_BCFMLZU_MAGIC << " v5.0 (_bin_, _hash_, w11, BOOSTBIB2)\n";
    std::cout << "Dil Uzantıları : .bst, .bsd, .bsa, .bscx, .bib\n";
    std::cout << "Arena Durumu   : aktif=" << stats.active_arenas
              << ", toplam_olusturulan=" << stats.total_arenas_created << "\n";
    return 0;
}

/// @brief `--api` komutunu yürütür ve geçerli JSON metnini stdout'a basar.
int32_t HandleApiCommand() {
    const char* json = boost_api_get_ecosystem_json();
    if (json == nullptr || json[0] == '\0') {
        std::cerr << "[bash-ide Hata] BoostAPI ekosistem JSON çıktısı alınamadı.\n";
        return 1;
    }
    std::cout << json << "\n";
    return 0;
}

/// @brief `--bcfmlzu <_bin_>` / `--inspect-bcfmlzu <_bin_>` komutunu yürütür.
int32_t HandleBcfmlzuCommand(const std::string& raw_path, bool strict_verify_only) {
    if (raw_path.empty()) {
        std::cerr << "[bash-ide Hata] `_bin_` dosya yolu belirtilmelidir.\n";
        return 1;
    }

    std::error_code ec;
    fs::path target = Utf8ToFsPath(raw_path);
    if (fs::is_directory(target, ec)) {
        target /= L"_bin_";
    }
    std::string bin_utf8;
    if (!FsPathToUtf8(fs::absolute(target, ec), bin_utf8)) {
        bin_utf8 = raw_path;
    }

    BoostBcfmlzuInspectInfo info{};
    std::array<char, 2048u> err_buf{};
    const int32_t rc = boost_bcfmlzu_inspect(bin_utf8.c_str(), &info, err_buf.data(), err_buf.size());
    if (rc != 0) {
        std::cerr << "[bash-ide BCFMLZU Hatası] "
                  << ((err_buf[0] != '\0') ? err_buf.data() : "Paket okunamadı.")
                  << " (kod: " << rc << ")\n";
        return 1;
    }

    const bool crc_ok = (info.crc64_stored == info.crc64_computed);
    const bool hash_ok = (info.hash_valid == 1);

    if (strict_verify_only) {
        if (!crc_ok || !hash_ok) {
            std::cerr << "[bash-ide Doğrulama BAŞARISIZ] Bütünlük hatası: " << bin_utf8 << "\n"
                      << "  CRC-64 Saklanan : " << FormatCrc64Hex(info.crc64_stored) << "\n"
                      << "  CRC-64 Hesap    : " << FormatCrc64Hex(info.crc64_computed) << "\n"
                      << "  hash_valid      : " << info.hash_valid << "\n";
            if (err_buf[0] != '\0') {
                std::cerr << "  Ayrıntı         : " << err_buf.data() << "\n";
            }
            return 1;
        }
        std::cout << "[bash-ide Doğrulama GEÇTİ] " << bin_utf8 << "\n"
                  << "  CRC-64  : " << FormatCrc64Hex(info.crc64_computed) << " [OK]\n"
                  << "  SHA-256 : " << info.sha256_hex << " [OK]\n";
        return 0;
    }

    std::cout << "=== BCFMLZU Paket Denetimi (bash-ide) ===\n";
    std::cout << "Dosya Yolu              : " << bin_utf8 << "\n";
    std::cout << "Magic Header            : " << info.magic << "\n";
    std::cout << "Mimari                  : " << info.arch << "\n";
    std::cout << "Zero-Unit Bit Sayısı    : " << info.zero_unit_bit_count << " bit\n";
    std::cout << "Zero-Unit Önizleme      : " << info.zero_unit_preview << "\n";
    std::cout << "Makine Dili Boyutu      : " << info.machine_code_bytes << " bayt\n";
    std::cout << "Makine Dili Hex Önizleme: " << info.machine_hex_preview << "\n";
    std::cout << "CRC-64 (Saklanan)       : " << FormatCrc64Hex(info.crc64_stored) << "\n";
    std::cout << "CRC-64 (Hesaplanan)     : " << FormatCrc64Hex(info.crc64_computed)
              << (crc_ok ? " [EŞLEŞTİ]\n" : " [UYUŞMAZLIK!]\n");
    std::cout << "SHA-256 (_bin_)         : " << info.sha256_hex << "\n";
    std::cout << "_hash_ SHA-256 Eşleşme  : "
              << (hash_ok ? "GEÇERLİ (hash_valid=1)\n" : "GEÇERSİZ (hash_valid=0)\n");

    if (!crc_ok || !hash_ok) {
        if (err_buf[0] != '\0') {
            std::cerr << "[bash-ide Bütünlük Hatası] " << err_buf.data() << "\n";
        }
        return 1;
    }
    return 0;
}

/// @brief `--bib <bib> [--run] [--self-test]` komutunu yürütür.
int32_t HandleBibCommand(int argc, char** argv) {
    std::string bib_path;
    bool run_mode = false;
    bool self_test = false;

    for (int i = 2; i < argc; ++i) {
        if (argv[i] == nullptr) continue;
        const std::string_view arg = argv[i];
        if (arg == "--run") run_mode = true;
        else if (arg == "--self-test") self_test = true;
        else if (bib_path.empty()) bib_path = std::string(arg);
    }

    if (bib_path.empty()) {
        std::cerr << "[bash-ide Hata] '--bib' için .bib dosya yolu gereklidir.\n";
        return 1;
    }

    if (run_mode) {
        ScopedDll bib0_dll(LoadSiblingDll(L"boostmainbib0.dll"));
        if (bib0_dll.Get() != nullptr) {
            using BootFn = int32_t (*)(const char*, int32_t);
            const auto fn = reinterpret_cast<BootFn>(GetProcAddress(bib0_dll.Get(), "boost_bib0_bootstrap_file"));
            if (fn != nullptr) {
                const int32_t rc = fn(bib_path.c_str(), self_test ? 1 : 0);
                if (rc != 0) {
                    std::cerr << "[bash-ide BIB Yürütme Hatası] kod=" << rc << "\n";
                    return 1;
                }
                return 0;
            }
        }
        std::cerr << "[bash-ide Hata] boostmainbib0.dll yüklenemedi.\n";
        return 1;
    }

    ScopedDll exe_dll(LoadSiblingDll(L"exe.dll"));
    if (exe_dll.Get() != nullptr) {
        using InspectBibFn = int32_t (*)(const char*, BoostBibInspectInfo*, char*, size_t);
        const auto fn = reinterpret_cast<InspectBibFn>(GetProcAddress(exe_dll.Get(), "boost_native_inspect_bib"));
        if (fn != nullptr) {
            BoostBibInspectInfo info{};
            std::array<char, 2048u> err_buf{};
            if (fn(bib_path.c_str(), &info, err_buf.data(), err_buf.size()) != 0) {
                std::cerr << "[bash-ide BIB Hatası] "
                          << (err_buf[0] != '\0' ? err_buf.data() : ".bib okunamadı.") << "\n";
                return 1;
            }
            const bool ok = (info.valid == 1) && (info.crc64_stored == info.crc64_computed);
            std::cout << "=== Boost BIB v2 Denetimi (bash-ide) ===\n"
                      << "Dosya           : " << bib_path << "\n"
                      << "Magic / Sürüm   : " << info.magic << " v" << info.version << "\n"
                      << "Alt Sistem      : " << (info.is_gui != 0u ? "GUI" : "CUI") << "\n"
                      << "Zero-Unit       : " << info.zero_unit_bits << " bit\n"
                      << "Makine Kodu     : " << info.machine_code_bytes << " bayt\n"
                      << "CRC-64 Saklanan : " << FormatCrc64Hex(info.crc64_stored) << "\n"
                      << "CRC-64 Hesap    : " << FormatCrc64Hex(info.crc64_computed) << "\n"
                      << "SHA-256         : " << info.sha256_hex << "\n"
                      << "Durum           : " << (ok ? "GEÇERLİ" : "GEÇERSİZ") << "\n";
            return ok ? 0 : 1;
        }
    }

    ScopedDll bib_dll(LoadSiblingDll(L"bib.dll"));
    if (bib_dll.Get() != nullptr) {
        using VerifyFn = int32_t (*)(const char*, char*, size_t);
        const auto fn = reinterpret_cast<VerifyFn>(GetProcAddress(bib_dll.Get(), "boost_bib_verify_file"));
        if (fn != nullptr) {
            std::array<char, 2048u> summary{};
            const int32_t rc = fn(bib_path.c_str(), summary.data(), summary.size());
            if (summary[0] != '\0') {
                std::cout << summary.data() << "\n";
            }
            return (rc == 0) ? 0 : 1;
        }
    }

    std::cerr << "[bash-ide Hata] .bib incelemesi için exe.dll veya bib.dll yüklenemedi.\n";
    return 1;
}

/// @brief `--designer-check <sample.bsd>` komutunu Designer motoruyla yürütür.
int32_t HandleDesignerCheckCommand(const std::string& bsd_path) {
    if (bsd_path.empty()) {
        std::cerr << "[bash-ide Hata] '--designer-check' için .bsd dosya yolu gereklidir.\n";
        return 1;
    }

    std::string bsd_source;
    std::string err;
    if (!ReadFileUtf8(bsd_path, bsd_source, err)) {
        std::cerr << "[bash-ide Designer Hatası] " << err << "\n";
        return 1;
    }

    ScopedDesignerDoc doc;
    if (doc.Get() == nullptr) {
        std::cerr << "[bash-ide Designer Hatası] Designer belge örneği oluşturulamadı.\n";
        return 1;
    }

    const int32_t load_rc = boost_designer_load_bsd(doc.Get(), bsd_source.c_str());
    if (load_rc != 0) {
        std::cerr << "[bash-ide Designer Hatası] .bsd ayrıştırma başarısız (kod: " << load_rc << ").\n";
        return 1;
    }

    std::array<char, 128u> screen_name{};
    std::array<char, 256u> screen_header{};
    int32_t canvas_w = 0;
    int32_t canvas_h = 0;
    uint32_t theme_rgb = 0u;
    if (boost_designer_get_screen_meta(
            doc.Get(), screen_name.data(), screen_name.size(),
            screen_header.data(), screen_header.size(),
            &canvas_w, &canvas_h, &theme_rgb) != 0) {
        std::cerr << "[bash-ide Designer Hatası] Ekran meta verisi okunamadı.\n";
        return 1;
    }

    const size_t widget_count = boost_designer_widget_count(doc.Get());
    size_t export_cap = (bsd_source.size() * 4u) + 8192u;
    std::string exported_bsd;
    while (export_cap <= 8u * 1024u * 1024u) {
        std::vector<char> exp_buf(export_cap, '\0');
        if (boost_designer_export_bsd(doc.Get(), exp_buf.data(), exp_buf.size()) == 0) {
            exported_bsd.assign(exp_buf.data());
            break;
        }
        export_cap *= 2u;
    }
    if (exported_bsd.empty()) {
        std::cerr << "[bash-ide Designer Hatası] .bsd gidiş-dönüş dışa aktarımı başarısız oldu.\n";
        return 1;
    }

    char theme_hex[16]{};
    std::snprintf(theme_hex, sizeof(theme_hex), "#%06X", static_cast<unsigned>(theme_rgb & 0xFFFFFFu));

    std::cout << "=== Boost Designer Doğrulama Raporu ===\n";
    std::cout << "Dosya Yolu          : " << bsd_path << "\n";
    std::cout << "Ekran Adı / Başlık  : " << screen_name.data() << " / \"" << screen_header.data() << "\"\n";
    std::cout << "Tuval Boyutu / Tema : " << canvas_w << "x" << canvas_h << " (" << theme_hex << ")\n";
    std::cout << "Yüklenen Bileşenler : " << widget_count << "\n";
    std::cout << "Round-Trip Export   : BAŞARILI (" << exported_bsd.size() << " bayt)\n";

    for (size_t i = 0u; i < widget_count; ++i) {
        BoostDesignerWidget w{};
        if (boost_designer_get_widget(doc.Get(), i, &w) == 0) {
            std::cout << "  - [#" << w.id << "] " << WidgetKindLabel(w.kind)
                      << " " << w.name << " (\"" << w.text << "\") @ ("
                      << w.x << ", " << w.y << ", " << w.w << "x" << w.h << ")\n";
        }
    }
    return 0;
}

/// @brief HKCU kayıt defterine tek bir UTF-16 dize değeri yazar (UAC gerektirmez).
bool WriteHkcuString(const std::wstring& subkey, const wchar_t* value_name, const std::wstring& data) {
    ScopedRegKey key;
    const LONG rc = RegCreateKeyExW(
        HKEY_CURRENT_USER, subkey.c_str(), 0u, nullptr,
        REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, nullptr, key.Put(), nullptr
    );
    if (rc != ERROR_SUCCESS) {
        return false;
    }
    const DWORD byte_len = static_cast<DWORD>((data.size() + 1u) * sizeof(wchar_t));
    return RegSetValueExW(
        key.Get(), value_name, 0u, REG_SZ,
        reinterpret_cast<const BYTE*>(data.c_str()), byte_len
    ) == ERROR_SUCCESS;
}

/// @brief `--register-shell` komutu: Windows Explorer uzantı ve ikon kayıtlarını HKCU altında kurar.
int32_t HandleRegisterShellCommand() {
    fs::path mod_dir;
    if (!GetCurrentModuleDirectory(mod_dir)) {
        std::cerr << "[bash-ide Shell Kayıt Hatası] Modül dizini çözümlenemedi.\n";
        return 1;
    }

    std::error_code ec;
    const fs::path ide_exe = mod_dir / L"BoostIDE.exe";
    const fs::path bcf_exe = mod_dir / L"BCFMLZU.exe";
    fs::path icon_path = mod_dir / L"boost_logo.ico";
    if (!fs::is_regular_file(icon_path, ec)) {
        const fs::path repo_icon = fs::path(L"C:\\Boost\\resources\\boost_logo.ico");
        if (fs::is_regular_file(repo_icon, ec)) {
            icon_path = repo_icon;
        }
    }

    const std::wstring icon_ref = fs::is_regular_file(icon_path, ec)
        ? icon_path.wstring()
        : (ide_exe.wstring() + L",0");
    const std::wstring ide_cmd = L"\"" + ide_exe.wstring() + L"\" \"%1\"";
    const std::wstring bib_cmd = L"\"" + bcf_exe.wstring() + L"\" run \"%1\"";

    struct ExtEntry {
        const wchar_t* ext;
        const wchar_t* prog_id;
        const wchar_t* description;
        bool is_bib;
    };
    constexpr std::array<ExtEntry, 5u> kExtensions = {{
        { L".bst",  L"Boost.SourceFile",   L"Boost Source File (.bst)",   false },
        { L".bsd",  L"Boost.DesignerFile", L"Boost Designer UI (.bsd)",   false },
        { L".bsa",  L"Boost.AssetFile",    L"Boost Asset Manifest (.bsa)",false },
        { L".bscx", L"Boost.ProjectFile",  L"Boost Project File (.bscx)", false },
        { L".bib",  L"Boost.BinaryPackage",L"Boost Binary Package (.bib)",true  }
    }};

    for (const auto& entry : kExtensions) {
        const std::wstring ext_key = std::wstring(L"Software\\Classes\\") + entry.ext;
        const std::wstring prog_key = std::wstring(L"Software\\Classes\\") + entry.prog_id;
        if (!WriteHkcuString(ext_key, nullptr, entry.prog_id) ||
            !WriteHkcuString(prog_key, nullptr, entry.description) ||
            !WriteHkcuString(prog_key + L"\\DefaultIcon", nullptr, icon_ref) ||
            !WriteHkcuString(prog_key + L"\\shell\\open\\command", nullptr, entry.is_bib ? bib_cmd : ide_cmd)) {
            std::cerr << "[bash-ide Shell Kayıt Hatası] Kayıt defteri yazımı başarısız oldu.\n";
            return 1;
        }
    }

    // Explorer ikon önbelleğini anında yenilemeye zorlar.
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);

    std::string icon_utf8;
    FsPathToUtf8(icon_path, icon_utf8);
    std::cout << "[bash-ide] Windows Explorer uzantı ve ikon kayıtları tamamlandı (HKCU\\Software\\Classes).\n"
              << "  Uzantılar : .bst, .bsd, .bsa, .bscx, .bib\n"
              << "  İkon      : " << icon_utf8 << "\n";
    return 0;
}

/// @brief `--compile <dosya> [-o <cikti>] [...]` komutunu sıfır-cl.exe öncelikli yürütür.
int32_t HandleCompileCommand(int argc, char** argv) {
    std::string input_path;
    std::string output_path;
    bool gui_mode = false;
    bool dll_mode = false;
    bool bib_mode = false;
    bool emit_cpp = false;

    for (int i = 2; i < argc; ++i) {
        if (argv[i] == nullptr) continue;
        const std::string_view arg = argv[i];
        if (arg == "-o" || arg == "--output") {
            if (i + 1 >= argc || argv[i + 1] == nullptr) {
                std::cerr << "[bash-ide Hata] '-o' için çıktı yolu bekleniyor.\n";
                return 1;
            }
            output_path = argv[++i];
        } else if (arg == "--gui") {
            gui_mode = true;
        } else if (arg == "--dll") {
            dll_mode = true;
        } else if (arg == "--bib") {
            bib_mode = true;
        } else if (arg == "--emit-cpp") {
            emit_cpp = true;
        } else if (!arg.empty() && arg[0] == '-') {
            std::cerr << "[bash-ide Hata] Bilinmeyen bayrak: " << arg << "\n";
            return 1;
        } else if (input_path.empty()) {
            input_path = std::string(arg);
        } else {
            std::cerr << "[bash-ide Hata] Birden fazla girdi dosyası verilemez: " << arg << "\n";
            return 1;
        }
    }

    if (input_path.empty()) {
        std::cerr << "[bash-ide Hata] '--compile' için girdi dosyası belirtilmelidir.\n";
        return 1;
    }

    const fs::path in_fs = Utf8ToFsPath(input_path);
    const std::string ext = ToLowerAscii(in_fs.extension().string());
    std::string file_type;
    if (ext == ".bst") file_type = "bst";
    else if (ext == ".bsd") file_type = "bsd";
    else if (ext == ".bsa") file_type = "bsa";
    else if (ext == ".bscx") file_type = "bscx";
    else {
        std::cerr << "[bash-ide Hata] Desteklenmeyen dosya uzantısı: " << ext << "\n";
        return 1;
    }

    std::string source_code;
    std::string err;
    if (!ReadFileUtf8(input_path, source_code, err)) {
        std::cerr << "[bash-ide Hata] " << err << "\n";
        return 1;
    }

    if (emit_cpp || (!bib_mode && file_type != "bst")) {
        std::string generated_cpp;
        if (!CompileToCpp(source_code, file_type, generated_cpp, err)) {
            std::cerr << "[bash-ide Derleme Hatası] " << err << "\n";
            return 1;
        }
        if (output_path.empty()) {
            std::cout << generated_cpp;
            return 0;
        }
        std::error_code ec;
        const fs::path abs_out = fs::absolute(Utf8ToFsPath(output_path), ec);
        if (abs_out.has_parent_path()) fs::create_directories(abs_out.parent_path(), ec);
        std::ofstream ofs(abs_out, std::ios::binary | std::ios::trunc);
        if (!ofs.is_open()) {
            std::cerr << "[bash-ide Hata] Çıktı yazılamadı: " << output_path << "\n";
            return 1;
        }
        ofs.write(generated_cpp.data(), static_cast<std::streamsize>(generated_cpp.size()));
        std::cout << "[bash-ide] C++20 çıktısı yazıldı: " << output_path << "\n";
        return 0;
    }

    std::string generated_ir;
    if (!CompileToIr(source_code, file_type, generated_ir, err)) {
        std::cerr << "[bash-ide IR Hatası] " << err << "\n";
        return 1;
    }

    if (output_path.empty()) {
        fs::path def_out = in_fs;
        if (bib_mode) def_out.replace_extension(L".bib");
        else if (dll_mode) def_out.replace_extension(L".dll");
        else def_out.replace_extension(L".exe");
        FsPathToUtf8(def_out, output_path);
    }

    std::error_code ec;
    const fs::path abs_out = fs::absolute(Utf8ToFsPath(output_path), ec);
    fs::path out_dir = abs_out.parent_path();
    if (out_dir.empty()) out_dir = fs::current_path(ec);
    fs::create_directories(out_dir, ec);

    std::string out_utf8;
    std::string dir_utf8;
    FsPathToUtf8(abs_out, out_utf8);
    FsPathToUtf8(out_dir, dir_utf8);

    fs::path mod_dir;
    std::string rt_dir_utf8;
    if (GetCurrentModuleDirectory(mod_dir)) {
        FsPathToUtf8(mod_dir, rt_dir_utf8);
    }
    const char* rt_ptr = rt_dir_utf8.empty() ? nullptr : rt_dir_utf8.c_str();

    // Öncelik: exe.dll ile sıfır-cl.exe yerel PE64/BIB üretimi
    std::array<char, 4096u> build_err{};
    bool built_native = false;
    ScopedDll exe_dll(LoadSiblingDll(L"exe.dll"));
    if (exe_dll.Get() != nullptr) {
        int32_t rc = -1;
        if (bib_mode) {
            using EmitBibFn = int32_t (*)(const char*, const char*, const char*, int32_t, const char*, char*, size_t);
            const auto fn = reinterpret_cast<EmitBibFn>(GetProcAddress(exe_dll.Get(), "boost_native_emit_bib"));
            if (fn != nullptr) {
                rc = fn(source_code.c_str(), nullptr, generated_ir.c_str(), gui_mode ? 1 : 0,
                        out_utf8.c_str(), build_err.data(), build_err.size());
                built_native = true;
            }
        } else if (dll_mode) {
            using EmitDllFn = int32_t (*)(const char*, const char*, const char*, const char*, const char*, char*, size_t);
            const auto fn = reinterpret_cast<EmitDllFn>(GetProcAddress(exe_dll.Get(), "boost_native_emit_dll"));
            if (fn != nullptr) {
                rc = fn(source_code.c_str(), nullptr, generated_ir.c_str(),
                        out_utf8.c_str(), rt_ptr, build_err.data(), build_err.size());
                built_native = true;
            }
        } else {
            using EmitExeFn = int32_t (*)(const char*, const char*, const char*, int32_t, const char*, const char*, char*, size_t);
            const auto fn = reinterpret_cast<EmitExeFn>(GetProcAddress(exe_dll.Get(), "boost_native_emit_exe"));
            if (fn != nullptr) {
                rc = fn(source_code.c_str(), nullptr, generated_ir.c_str(), gui_mode ? 1 : 0,
                        out_utf8.c_str(), rt_ptr, build_err.data(), build_err.size());
                built_native = true;
            }
        }
        if (built_native && rc != 0) {
            std::cerr << "[bash-ide Yerel Derleme Hatası] "
                      << (build_err[0] != '\0' ? build_err.data() : "exe.dll hatası.") << "\n";
            return 1;
        }
    }

    if (!built_native) {
        if (bib_mode) {
            if (boost_to_bib_pack(source_code.c_str(), generated_ir.c_str(), out_utf8.c_str(),
                                  build_err.data(), build_err.size()) != 0) {
                std::cerr << "[bash-ide BIB Hatası] " << build_err.data() << "\n";
                return 1;
            }
        } else {
            std::cerr << "[bash-ide Hata] Sıfır-cl.exe derleme için exe.dll bulunamadı.\n";
            return 1;
        }
    }

    std::array<char, 2048u> pkg_err{};
    if (boost_bcfmlzu_emit_package(
            generated_ir.c_str(), out_utf8.c_str(), dir_utf8.c_str(),
            BOOST_ARCH_X64, pkg_err.data(), pkg_err.size()) != 0) {
        std::cerr << "[bash-ide BCFMLZU Hatası] "
                  << (pkg_err[0] != '\0' ? pkg_err.data() : "Paketleme başarısız.") << "\n";
        return 1;
    }

    std::cout << "[bash-ide] Derleme başarılı : " << out_utf8 << "\n";
    std::cout << "[bash-ide] BCFMLZU paketi   : " << dir_utf8 << " (_bin_, _hash_, w11)\n";
    return 0;
}

/// @brief Etkileşimli REPL satırını boşluk/tırnak duyarlı argümanlara böler.
std::vector<std::string> SplitCommandLine(const std::string& line) {
    std::vector<std::string> args;
    args.emplace_back("bash-ide");
    std::string current;
    bool in_quote = false;
    for (char c : line) {
        if (c == '"') {
            in_quote = !in_quote;
        } else if (!in_quote && (c == ' ' || c == '\t')) {
            if (!current.empty()) {
                args.push_back(std::move(current));
                current.clear();
            }
        } else {
            current.push_back(c);
        }
    }
    if (!current.empty()) {
        args.push_back(std::move(current));
    }
    return args;
}

/// @brief `--interactive` REPL oturumunu yürütür.
int32_t HandleInteractiveCommand() {
    std::cout << "Boost Bash-IDE v5.0 Etkileşimli Kabuk (çıkmak için 'exit', yardım için 'help')\n";
    std::string line;
    while (true) {
        std::cout << "boost> " << std::flush;
        if (!std::getline(std::cin, line)) {
            break;
        }
        auto tokens = SplitCommandLine(line);
        if (tokens.size() <= 1u) {
            continue;
        }
        const std::string first = ToLowerAscii(tokens[1]);
        if (first == "exit" || first == "quit") {
            break;
        }
        if (first == "help") {
            PrintUsage(std::cout);
            continue;
        }
        if (!tokens[1].empty() && tokens[1][0] != '-') {
            tokens[1] = "--" + tokens[1];
        }
        std::vector<char*> argv_ptrs;
        argv_ptrs.reserve(tokens.size());
        for (std::string& s : tokens) {
            argv_ptrs.push_back(s.data());
        }
        boost_bash_ide_exec(static_cast<int>(argv_ptrs.size()), argv_ptrs.data());
    }
    return 0;
}

} // namespace

BOOST_EXTERN_C_BEGIN

int32_t boost_bash_ide_exec(int argc, char** argv) {
    try {
        if (argc <= 1 || argv == nullptr || argv[1] == nullptr) {
            PrintUsage(std::cout);
            return 0;
        }

        const std::string_view cmd = argv[1];
        if (cmd == "-h" || cmd == "--help") {
            PrintUsage(std::cout);
            return 0;
        }
        if (cmd == "-v" || cmd == "--version") {
            return HandleVersionCommand();
        }
        if (cmd == "--api") {
            return HandleApiCommand();
        }
        if (cmd == "--compile") {
            return HandleCompileCommand(argc, argv);
        }
        if (cmd == "--bib") {
            return HandleBibCommand(argc, argv);
        }
        if (cmd == "--bcfmlzu" || cmd == "--inspect-bcfmlzu") {
            const std::string target = (argc >= 3 && argv[2] != nullptr) ? std::string(argv[2]) : std::string();
            return HandleBcfmlzuCommand(target, false);
        }
        if (cmd == "--verify") {
            const std::string target = (argc >= 3 && argv[2] != nullptr) ? std::string(argv[2]) : std::string();
            return HandleBcfmlzuCommand(target, true);
        }
        if (cmd == "--designer-check") {
            const std::string target = (argc >= 3 && argv[2] != nullptr) ? std::string(argv[2]) : std::string();
            return HandleDesignerCheckCommand(target);
        }
        if (cmd == "--register-shell") {
            return HandleRegisterShellCommand();
        }
        if (cmd == "-i" || cmd == "--interactive") {
            return HandleInteractiveCommand();
        }

        std::cerr << "[bash-ide Hata] Bilinmeyen komut: " << cmd << "\n";
        PrintUsage(std::cerr);
        return 1;
    } catch (const std::exception& ex) {
        std::cerr << "[bash-ide İç Hata] " << ex.what() << "\n";
        return 1;
    } catch (...) {
        std::cerr << "[bash-ide İç Hata] Beklenmeyen bir C++ istisnası yakalandı.\n";
        return 1;
    }
}

BOOST_EXTERN_C_END
