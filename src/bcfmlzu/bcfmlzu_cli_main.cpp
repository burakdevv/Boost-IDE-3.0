/**
 * @file    bcfmlzu_cli_main.cpp
 * @module  Boost.Packaging.CLI (BCFMLZU.exe)
 * @purpose Tam bağımsız BCFMLZU paket yönetim, denetim, kriptografik özetleme,
 *          mimari yama, `_bin_` -> `.bib` dönüşüm ve yürütme komut satırı aracıdır.
 *          Alt komutlar: inspect, bin, verify, hash, patch, convert, run, config.
 *          Bağımlılıklar: boost_bcfmlzu.h, boost_hash_bcfmlzu.h, boost_native_pe.h,
 *          boost_bib_engine.h, Win32 API (<windows.h>).
 */
#ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
  #define NOMINMAX
#endif

#include "boost_bcfmlzu.h"
#include "boost_bib_engine.h"
#include "boost_hash_bcfmlzu.h"
#include "boost_native_pe.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace {

namespace fs = std::filesystem;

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

/// @brief ASCII metnini küçük harfe çevirir.
std::string ToLowerAscii(std::string_view sv) {
    std::string out(sv);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return out;
}

/// @brief UTF-8 veya CP_ACP yolunu Windows `std::filesystem::path` biçimine çevirir.
fs::path ToFsPath(std::string_view text) {
    if (text.empty()) {
        return {};
    }
    const int n = MultiByteToWideChar(
        CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()), nullptr, 0
    );
    if (n > 0) {
        std::wstring w(static_cast<size_t>(n), L'\0');
        if (MultiByteToWideChar(
                CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()), w.data(), n) == n) {
            return fs::path(w);
        }
    }
    const int acp = MultiByteToWideChar(
        CP_ACP, 0u, text.data(), static_cast<int>(text.size()), nullptr, 0
    );
    if (acp > 0) {
        std::wstring w(static_cast<size_t>(acp), L'\0');
        if (MultiByteToWideChar(
                CP_ACP, 0u, text.data(), static_cast<int>(text.size()), w.data(), acp) == acp) {
            return fs::path(w);
        }
    }
    return fs::path(std::string(text));
}

/// @brief `std::filesystem::path` yolunu UTF-8 metnine çevirir.
std::string FsPathToUtf8(const fs::path& p) {
    const std::wstring w = p.wstring();
    if (w.empty()) {
        return {};
    }
    const int n = WideCharToMultiByte(
        CP_UTF8, 0u, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr
    );
    if (n <= 0) {
        return p.string();
    }
    std::string out(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(
        CP_UTF8, 0u, w.data(), static_cast<int>(w.size()), out.data(), n, nullptr, nullptr
    );
    return out;
}

/// @brief `BCFMLZU.exe` dizinini çözümler.
fs::path GetExeDir() {
    std::wstring buf(32768u, L'\0');
    const DWORD len = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
    if (len == 0u || len >= buf.size()) {
        return {};
    }
    buf.resize(static_cast<size_t>(len));
    return fs::path(buf).parent_path();
}

/// @brief Kardeş DLL'i önce `BCFMLZU.exe` klasöründen, yoksa arama yolundan yükler.
HMODULE LoadSiblingDll(const wchar_t* dll_name) noexcept {
    try {
        const fs::path exe_dir = GetExeDir();
        if (!exe_dir.empty()) {
            const fs::path local = exe_dir / dll_name;
            HMODULE h = LoadLibraryW(local.c_str());
            if (h != nullptr) {
                return h;
            }
        }
    } catch (...) {
        // Standart DLL arama yoluna düşülür.
    }
    return LoadLibraryW(dll_name);
}

/// @brief 64-bit tam sayıyı `0x%016llx` biçimine çevirir.
std::string FormatHex64(uint64_t val) {
    char buf[24]{};
    std::snprintf(buf, sizeof(buf), "0x%016llx", static_cast<unsigned long long>(val));
    return std::string(buf);
}

/// @brief Yardım kılavuzunu yazdırır.
void PrintUsage(std::ostream& os) {
    os << "BCFMLZU Bağımsız Paket Aracı (BCFMLZU.exe) v5.0\n"
       << "Kullanım:\n"
       << "  BCFMLZU.exe inspect <_bin_ | boostcode.bib>\n"
       << "      BCFMLZU _bin_ veya BOOSTBIB2 .bib paketini ayrıntılı inceler.\n"
       << "  BCFMLZU.exe bin <_bin_>\n"
       << "      Ham Zero-Unit ('0'/'1') bit akışını ve x64/x86 makine kodu dökümünü gösterir.\n"
       << "  BCFMLZU.exe verify <_bin_>\n"
       << "      Katı CRC-64 + _hash_ SHA-256/SHA-512 bütünlük doğrulaması yapar (tahrifatta exit 1).\n"
       << "  BCFMLZU.exe hash <dosya> [--write <_hash_>]\n"
       << "      hash-bcfmlzu.dll ile SHA-256, SHA-512 ve CRC-64 hesaplar (isteğe bağlı _hash_ yazar).\n"
       << "  BCFMLZU.exe patch <_bin_> --arch <x64|x86|w11> [--refresh-hash]\n"
       << "      _bin_ hedef mimarisini yamar, makine kodunu günceller ve CRC-64/_hash_ yeniler.\n"
       << "  BCFMLZU.exe convert <_bin_> -o <cikti.bib>\n"
       << "      BCFMLZU _bin_ paketini doğrulanabilir BOOSTBIB2 (.bib) biçimine dönüştürür.\n"
       << "  BCFMLZU.exe run <boostcode.bib> [--self-test]\n"
       << "      BOOSTBIB2 paketini Zero-Unit önyükleyicisi (boostmainbib0.dll) üzerinden yürütür.\n"
       << "  BCFMLZU.exe config [BCFMLZU.ini]\n"
       << "      BCFMLZU.ini yapılandırmasını okur ve etkin ayarları listeler.\n";
}

/// @brief Hedef dosya `.bib` mi yoksa `_bin_` mi olduğunu uzantı ve sihirli başlıkla tespit eder.
bool IsBibFile(const fs::path& p) {
    if (ToLowerAscii(p.extension().string()) == ".bib") {
        return true;
    }
    std::ifstream ifs(p, std::ios::binary);
    if (!ifs.is_open()) {
        return false;
    }
    char hdr[10]{};
    ifs.read(hdr, 9);
    return ifs.gcount() == 9 && std::string_view(hdr, 9u) == "BOOSTBIB2";
}

/// @brief `inspect` alt komutu (`_bin_` veya `.bib`).
int CmdInspect(const std::string& raw_target) {
    if (raw_target.empty()) {
        std::cerr << "[BCFMLZU Hata] 'inspect' için `_bin_` veya `.bib` yolu gereklidir.\n";
        return 1;
    }

    std::error_code ec;
    fs::path target = ToFsPath(raw_target);
    if (fs::is_directory(target, ec)) {
        if (fs::is_regular_file(target / L"_bin_", ec)) {
            target /= L"_bin_";
        } else if (fs::is_regular_file(target / L"boostcode.bib", ec)) {
            target /= L"boostcode.bib";
        }
    }
    const std::string utf8_path = FsPathToUtf8(fs::absolute(target, ec));

    if (IsBibFile(target)) {
        ScopedDll exe_dll(LoadSiblingDll(L"exe.dll"));
        if (exe_dll.Get() == nullptr) {
            std::cerr << "[BCFMLZU Hata] .bib incelemesi için exe.dll yüklenemedi.\n";
            return 1;
        }
        using InspectBibFn = int32_t (*)(const char*, BoostBibInspectInfo*, char*, size_t);
        const auto fn = reinterpret_cast<InspectBibFn>(GetProcAddress(exe_dll.Get(), "boost_native_inspect_bib"));
        if (fn == nullptr) {
            std::cerr << "[BCFMLZU Hata] exe.dll içinde boost_native_inspect_bib bulunamadı.\n";
            return 1;
        }
        BoostBibInspectInfo info{};
        std::array<char, 2048u> err_buf{};
        if (fn(utf8_path.c_str(), &info, err_buf.data(), err_buf.size()) != 0) {
            std::cerr << "[BCFMLZU Hata] " << (err_buf[0] != '\0' ? err_buf.data() : ".bib okunamadı.") << "\n";
            return 1;
        }
        const bool ok = (info.valid == 1) && (info.crc64_stored == info.crc64_computed);
        std::cout << "=== BCFMLZU BIB (BOOSTBIB2) Denetim Raporu ===\n"
                  << "Dosya           : " << utf8_path << "\n"
                  << "Magic / Sürüm   : " << info.magic << " v" << info.version << "\n"
                  << "Alt Sistem      : " << (info.is_gui != 0u ? "GUI" : "CUI") << "\n"
                  << "Zero-Unit       : " << info.zero_unit_bits << " bit\n"
                  << "Zero-Unit Önizl : " << info.zero_unit_preview << "\n"
                  << "Makine Kodu     : " << info.machine_code_bytes << " bayt\n"
                  << "Makine Hex      : " << info.machine_hex_preview << "\n"
                  << "CRC-64 Saklanan : " << FormatHex64(info.crc64_stored) << "\n"
                  << "CRC-64 Hesap    : " << FormatHex64(info.crc64_computed) << "\n"
                  << "SHA-256         : " << info.sha256_hex << "\n"
                  << "Durum           : " << (ok ? "GEÇERLİ" : "GEÇERSİZ") << "\n";
        return ok ? 0 : 1;
    }

    BoostBcfmlzuInspectInfo info{};
    std::array<char, 2048u> err_buf{};
    if (boost_bcfmlzu_inspect(utf8_path.c_str(), &info, err_buf.data(), err_buf.size()) != 0) {
        std::cerr << "[BCFMLZU Hata] " << (err_buf[0] != '\0' ? err_buf.data() : "_bin_ okunamadı.") << "\n";
        return 1;
    }

    const bool crc_ok = (info.crc64_stored == info.crc64_computed);
    const bool hash_ok = (info.hash_valid == 1);
    std::cout << "=== BCFMLZU _bin_ Denetim Raporu ===\n"
              << "Dosya           : " << utf8_path << "\n"
              << "Magic Header    : " << info.magic << "\n"
              << "Mimari          : " << info.arch << "\n"
              << "Zero-Unit       : " << info.zero_unit_bit_count << " bit\n"
              << "Zero-Unit Önizl : " << info.zero_unit_preview << "\n"
              << "Makine Kodu     : " << info.machine_code_bytes << " bayt\n"
              << "Makine Hex      : " << info.machine_hex_preview << "\n"
              << "CRC-64 Saklanan : " << FormatHex64(info.crc64_stored) << "\n"
              << "CRC-64 Hesap    : " << FormatHex64(info.crc64_computed)
              << (crc_ok ? " [EŞLEŞTİ]\n" : " [UYUŞMAZLIK!]\n")
              << "SHA-256 (_bin_) : " << info.sha256_hex << "\n"
              << "_hash_ Durumu   : " << (hash_ok ? "GEÇERLİ (hash_valid=1)\n" : "GEÇERSİZ (hash_valid=0)\n");
    return (crc_ok && hash_ok) ? 0 : 1;
}

/// @brief `bin <_bin_>` alt komutu: ham Zero-Unit bit akışı ve makine kodu disasm dökümü.
int CmdBinDisasm(const std::string& raw_target) {
    if (raw_target.empty()) {
        std::cerr << "[BCFMLZU Hata] 'bin' için `_bin_` dosya yolu gereklidir.\n";
        return 1;
    }
    std::error_code ec;
    fs::path target = ToFsPath(raw_target);
    if (fs::is_directory(target, ec)) {
        target /= L"_bin_";
    }
    const std::string utf8_path = FsPathToUtf8(fs::absolute(target, ec));

    std::vector<char> out_text(131072u, '\0');
    std::array<char, 2048u> err_buf{};
    const int32_t rc = boost_bcfmlzu_disasm_bin(
        utf8_path.c_str(), out_text.data(), out_text.size(), err_buf.data(), err_buf.size()
    );
    if (rc != 0) {
        std::cerr << "[BCFMLZU Disasm Hatası] "
                  << (err_buf[0] != '\0' ? err_buf.data() : "_bin_ dökümü alınamadı.") << "\n";
        return 1;
    }
    std::cout << out_text.data();
    return 0;
}

/// @brief `verify <_bin_>` alt komutu: katı CRC-64 + `_hash_` SHA-256 doğrulaması.
int CmdVerify(const std::string& raw_target) {
    if (raw_target.empty()) {
        std::cerr << "[BCFMLZU Hata] 'verify' için `_bin_` dosya yolu gereklidir.\n";
        return 1;
    }
    std::error_code ec;
    fs::path target = ToFsPath(raw_target);
    if (fs::is_directory(target, ec)) {
        target /= L"_bin_";
    }
    const fs::path abs_bin = fs::absolute(target, ec);
    const std::string bin_utf8 = FsPathToUtf8(abs_bin);

    BoostBcfmlzuInspectInfo info{};
    std::array<char, 2048u> err_buf{};
    const int32_t rc = boost_bcfmlzu_inspect(bin_utf8.c_str(), &info, err_buf.data(), err_buf.size());
    if (rc != 0) {
        std::cerr << "[BCFMLZU Doğrulama BAŞARISIZ] "
                  << (err_buf[0] != '\0' ? err_buf.data() : "_bin_ okunamadı veya bozuk.") << "\n";
        return 1;
    }

    const bool crc_ok = (info.crc64_stored == info.crc64_computed);
    const bool hash_ok = (info.hash_valid == 1);

    // hash-bcfmlzu.dll mevcutsa ek sabit-zamanlı manifest doğrulaması da yürütülür.
    bool hb_ok = true;
    const fs::path hash_path = abs_bin.parent_path() / L"_hash_";
    if (fs::is_regular_file(hash_path, ec)) {
        ScopedDll hb_dll(LoadSiblingDll(L"hash-bcfmlzu.dll"));
        if (hb_dll.Get() != nullptr) {
            using VerifyManifestFn = int32_t (*)(const char*, const char*, char*, size_t);
            const auto fn = reinterpret_cast<VerifyManifestFn>(
                GetProcAddress(hb_dll.Get(), "boost_hb_verify_hash_manifest")
            );
            if (fn != nullptr) {
                std::array<char, 1024u> rep{};
                const std::string hash_utf8 = FsPathToUtf8(hash_path);
                if (fn(hash_utf8.c_str(), bin_utf8.c_str(), rep.data(), rep.size()) != 0) {
                    hb_ok = false;
                    if (rep[0] != '\0') {
                        std::cerr << "[hash-bcfmlzu.dll] " << rep.data() << "\n";
                    }
                }
            }
        }
    }

    if (!crc_ok || !hash_ok || !hb_ok) {
        std::cerr << "[BCFMLZU Doğrulama BAŞARISIZ] Bütünlük ihlali tespit edildi!\n"
                  << "  CRC-64 Saklanan : " << FormatHex64(info.crc64_stored) << "\n"
                  << "  CRC-64 Hesap    : " << FormatHex64(info.crc64_computed) << "\n"
                  << "  hash_valid      : " << info.hash_valid << "\n";
        if (err_buf[0] != '\0') {
            std::cerr << "  Ayrıntı         : " << err_buf.data() << "\n";
        }
        return 1;
    }

    std::cout << "[BCFMLZU Doğrulama GEÇTİ] " << bin_utf8 << "\n"
              << "  CRC-64  : " << FormatHex64(info.crc64_computed) << " [OK]\n"
              << "  SHA-256 : " << info.sha256_hex << " [OK]\n";
    return 0;
}

/// @brief `hash <dosya> [--write <_hash_>]` alt komutu: SHA-256 + SHA-512 + CRC-64 hesaplar.
int CmdHash(const std::string& file_arg, const std::string& write_hash_path) {
    if (file_arg.empty()) {
        std::cerr << "[BCFMLZU Hata] 'hash' için dosya yolu gereklidir.\n";
        return 1;
    }
    const fs::path file_fs = ToFsPath(file_arg);
    std::ifstream ifs(file_fs, std::ios::binary);
    if (!ifs.is_open()) {
        std::cerr << "[BCFMLZU Hata] Dosya açılamadı: " << file_arg << "\n";
        return 1;
    }
    std::vector<uint8_t> data(
        (std::istreambuf_iterator<char>(ifs)),
        std::istreambuf_iterator<char>()
    );

    char sha256[65]{};
    char sha512[129]{};
    uint64_t crc64 = 0ull;
    bool has_sha512 = false;

    ScopedDll hb_dll(LoadSiblingDll(L"hash-bcfmlzu.dll"));
    if (hb_dll.Get() != nullptr) {
        using Sha256Fn = int32_t (*)(const uint8_t*, size_t, char[65]);
        using Sha512Fn = int32_t (*)(const uint8_t*, size_t, char[129]);
        using Crc64Fn = uint64_t (*)(const uint8_t*, size_t);
        const auto f256 = reinterpret_cast<Sha256Fn>(GetProcAddress(hb_dll.Get(), "boost_hb_sha256_hex"));
        const auto f512 = reinterpret_cast<Sha512Fn>(GetProcAddress(hb_dll.Get(), "boost_hb_sha512_hex"));
        const auto fcrc = reinterpret_cast<Crc64Fn>(GetProcAddress(hb_dll.Get(), "boost_hb_crc64"));
        if (f256 != nullptr) {
            f256(data.data(), data.size(), sha256);
        }
        if (f512 != nullptr && f512(data.data(), data.size(), sha512) == 0) {
            has_sha512 = true;
        }
        if (fcrc != nullptr) {
            crc64 = fcrc(data.data(), data.size());
        }
    }

    if (sha256[0] == '\0') {
        boost_sha256_hex(data.data(), data.size(), sha256);
    }
    if (crc64 == 0ull && !data.empty()) {
        crc64 = boost_crc64(data.data(), data.size());
    }

    std::cout << "Dosya   : " << file_arg << " (" << data.size() << " bayt)\n"
              << "SHA-256 : " << sha256 << "\n"
              << "SHA-512 : " << (has_sha512 ? sha512 : "(hash-bcfmlzu.dll yüklü değil)") << "\n"
              << "CRC-64  : " << FormatHex64(crc64) << "\n";

    if (!write_hash_path.empty()) {
        bool written = false;
        if (hb_dll.Get() != nullptr) {
            using WriteManifestFn = int32_t (*)(const char*, const char*, const char*, char*, size_t);
            const auto fwr = reinterpret_cast<WriteManifestFn>(
                GetProcAddress(hb_dll.Get(), "boost_hb_write_hash_manifest")
            );
            if (fwr != nullptr) {
                std::array<char, 1024u> err_buf{};
                if (fwr(write_hash_path.c_str(), file_arg.c_str(), nullptr, err_buf.data(), err_buf.size()) == 0) {
                    written = true;
                } else {
                    std::cerr << "[BCFMLZU Hata] Manifest yazılamadı: " << err_buf.data() << "\n";
                    return 1;
                }
            }
        }
        if (!written) {
            std::ofstream ofs(ToFsPath(write_hash_path), std::ios::binary | std::ios::trunc);
            if (!ofs.is_open()) {
                std::cerr << "[BCFMLZU Hata] _hash_ dosyası yazılamadı: " << write_hash_path << "\n";
                return 1;
            }
            ofs << "FORMAT=BCFMLZU-HASH-v1\n"
                << "SIGNER=Boost-BCFMLZU-v5.0\n"
                << "BIN_SHA256=" << sha256 << "\n";
            if (has_sha512) {
                ofs << "BIN_SHA512=" << sha512 << "\n";
            }
            ofs << "BIN_CRC64=" << FormatHex64(crc64).substr(2u) << "\n";
        }
        std::cout << "[BCFMLZU] Manifest yazıldı: " << write_hash_path << "\n";
    }
    return 0;
}

/// @brief `patch <_bin_> --arch <x64|x86|w11> [--refresh-hash]` alt komutu.
int CmdPatch(const std::string& bin_arg, const std::string& arch_arg, bool refresh_hash) {
    if (bin_arg.empty() || arch_arg.empty()) {
        std::cerr << "[BCFMLZU Hata] Kullanım: BCFMLZU.exe patch <_bin_> --arch <x64|x86|w11> [--refresh-hash]\n";
        return 1;
    }
    const std::string al = ToLowerAscii(arch_arg);
    uint32_t arch_id = 0u;
    if (al == "x64") arch_id = BOOST_ARCH_X64;
    else if (al == "x86") arch_id = BOOST_ARCH_X86;
    else if (al == "w11") arch_id = BOOST_ARCH_W11;
    else {
        std::cerr << "[BCFMLZU Hata] Geçersiz mimari: " << arch_arg << " (x64, x86 veya w11 beklenir).\n";
        return 1;
    }

    std::error_code ec;
    fs::path target = ToFsPath(bin_arg);
    if (fs::is_directory(target, ec)) {
        target /= L"_bin_";
    }
    const std::string bin_utf8 = FsPathToUtf8(fs::absolute(target, ec));

    std::array<char, 2048u> err_buf{};
    const int32_t rc = boost_bcfmlzu_patch_bin(
        bin_utf8.c_str(), arch_id, refresh_hash ? 1 : 0, err_buf.data(), err_buf.size()
    );
    if (rc != 0) {
        std::cerr << "[BCFMLZU Yama Hatası] "
                  << (err_buf[0] != '\0' ? err_buf.data() : "Yama başarısız.") << "\n";
        return 1;
    }
    std::cout << "[BCFMLZU] _bin_ yamalandı -> mimari=" << al
              << (refresh_hash ? ", _hash_ ve CRC-64 yenilendi.\n" : ", CRC-64 yenilendi.\n");
    return 0;
}

/// @brief `convert <_bin_> -o <cikti.bib>` alt komutu.
int CmdConvert(const std::string& bin_arg, const std::string& out_bib) {
    if (bin_arg.empty() || out_bib.empty()) {
        std::cerr << "[BCFMLZU Hata] Kullanım: BCFMLZU.exe convert <_bin_> -o <cikti.bib>\n";
        return 1;
    }
    std::error_code ec;
    fs::path target = ToFsPath(bin_arg);
    if (fs::is_directory(target, ec)) {
        target /= L"_bin_";
    }
    const std::string bin_utf8 = FsPathToUtf8(fs::absolute(target, ec));

    std::array<char, 2048u> err_buf{};
    const int32_t rc = boost_bcfmlzu_convert_bin_to_bib(
        bin_utf8.c_str(), out_bib.c_str(), err_buf.data(), err_buf.size()
    );
    if (rc != 0) {
        std::cerr << "[BCFMLZU Dönüşüm Hatası] "
                  << (err_buf[0] != '\0' ? err_buf.data() : "Dönüşüm başarısız.") << "\n";
        return 1;
    }
    std::cout << "[BCFMLZU] Dönüştürüldü: " << bin_utf8 << " -> " << out_bib << "\n";
    return 0;
}

/// @brief `run <boostcode.bib> [--self-test]` alt komutu.
int CmdRun(const std::string& bib_arg, bool self_test) {
    if (bib_arg.empty()) {
        std::cerr << "[BCFMLZU Hata] Kullanım: BCFMLZU.exe run <boostcode.bib> [--self-test]\n";
        return 1;
    }

    ScopedDll bib0_dll(LoadSiblingDll(L"boostmainbib0.dll"));
    if (bib0_dll.Get() != nullptr) {
        using BootFileFn = int32_t (*)(const char*, int32_t);
        const auto fn = reinterpret_cast<BootFileFn>(GetProcAddress(bib0_dll.Get(), "boost_bib0_bootstrap_file"));
        if (fn != nullptr) {
            const int32_t rc = fn(bib_arg.c_str(), self_test ? 1 : 0);
            if (rc != 0) {
                std::cerr << "[BCFMLZU Yürütme Hatası] boostmainbib0.dll kod=" << rc << "\n";
                return 1;
            }
            return 0;
        }
    }

    ScopedDll bib_dll(LoadSiblingDll(L"bib.dll"));
    if (bib_dll.Get() != nullptr) {
        using ExecFn = int32_t (*)(const char*, int32_t);
        const auto fn = reinterpret_cast<ExecFn>(GetProcAddress(bib_dll.Get(), "boost_bib_execute_file"));
        if (fn != nullptr) {
            const int32_t rc = fn(bib_arg.c_str(), self_test ? 1 : 0);
            if (rc != 0) {
                std::cerr << "[BCFMLZU Yürütme Hatası] bib.dll kod=" << rc << "\n";
                return 1;
            }
            return 0;
        }
    }

    std::cerr << "[BCFMLZU Hata] Yürütücü DLL (boostmainbib0.dll / bib.dll) yüklenemedi.\n";
    return 1;
}

/// @brief `config [BCFMLZU.ini]` alt komutu.
int CmdConfig(const std::string& ini_arg) {
    std::error_code ec;
    fs::path ini_path;
    if (!ini_arg.empty()) {
        ini_path = ToFsPath(ini_arg);
    } else {
        const std::array<fs::path, 4u> candidates = {
            fs::current_path(ec) / L"BCFMLZU.ini",
            GetExeDir() / L"BCFMLZU.ini",
            GetExeDir().parent_path() / L"BCFMLZU.ini",
            fs::path(L"C:\\Boost\\BCFMLZU.ini")
        };
        for (const fs::path& c : candidates) {
            if (!c.empty() && fs::is_regular_file(c, ec)) {
                ini_path = c;
                break;
            }
        }
    }

    if (ini_path.empty()) {
        std::cerr << "[BCFMLZU Hata] BCFMLZU.ini bulunamadı.\n";
        return 1;
    }

    const std::string ini_utf8 = FsPathToUtf8(fs::absolute(ini_path, ec));
    BoostBcfmlzuConfig cfg{};
    if (boost_bcfmlzu_load_ini(ini_utf8.c_str(), &cfg) != 0) {
        std::cerr << "[BCFMLZU Hata] Yapılandırma dosyası okunamadı: " << ini_utf8 << "\n";
        return 1;
    }

    std::cout << "=== BCFMLZU Yapılandırma Özeti ===\n"
              << "Dosya            : " << ini_utf8 << "\n"
              << "arch             : " << cfg.arch << "\n"
              << "zero_unit_verify : " << (cfg.zero_unit_verify != 0 ? "true" : "false") << "\n"
              << "strict_hash      : " << (cfg.strict_hash != 0 ? "true" : "false") << "\n"
              << "win11_mica       : " << (cfg.win11_mica != 0 ? "true" : "false") << "\n"
              << "emit_bib         : " << (cfg.emit_bib != 0 ? "true" : "false") << "\n"
              << "optimize_level   : " << cfg.optimize_level << "\n";
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);

    if (argc <= 1 || argv == nullptr || argv[1] == nullptr) {
        PrintUsage(std::cerr);
        return 1;
    }

    const std::string cmd = ToLowerAscii(argv[1]);
    if (cmd == "-h" || cmd == "--help" || cmd == "help") {
        PrintUsage(std::cout);
        return 0;
    }
    if (cmd == "inspect") {
        const std::string target = (argc >= 3 && argv[2] != nullptr) ? argv[2] : "";
        return CmdInspect(target);
    }
    if (cmd == "bin") {
        const std::string target = (argc >= 3 && argv[2] != nullptr) ? argv[2] : "";
        return CmdBinDisasm(target);
    }
    if (cmd == "verify") {
        const std::string target = (argc >= 3 && argv[2] != nullptr) ? argv[2] : "";
        return CmdVerify(target);
    }
    if (cmd == "hash") {
        std::string file_arg;
        std::string write_path;
        for (int i = 2; i < argc; ++i) {
            const std::string_view a = argv[i];
            if (a == "--write" && i + 1 < argc) {
                write_path = argv[++i];
            } else if (file_arg.empty()) {
                file_arg = std::string(a);
            }
        }
        return CmdHash(file_arg, write_path);
    }
    if (cmd == "patch") {
        std::string bin_arg;
        std::string arch_arg;
        bool refresh = false;
        for (int i = 2; i < argc; ++i) {
            const std::string_view a = argv[i];
            if (a == "--arch" && i + 1 < argc) {
                arch_arg = argv[++i];
            } else if (a == "--refresh-hash") {
                refresh = true;
            } else if (bin_arg.empty()) {
                bin_arg = std::string(a);
            }
        }
        return CmdPatch(bin_arg, arch_arg, refresh);
    }
    if (cmd == "convert") {
        std::string bin_arg;
        std::string out_bib;
        for (int i = 2; i < argc; ++i) {
            const std::string_view a = argv[i];
            if ((a == "-o" || a == "--output") && i + 1 < argc) {
                out_bib = argv[++i];
            } else if (bin_arg.empty()) {
                bin_arg = std::string(a);
            }
        }
        return CmdConvert(bin_arg, out_bib);
    }
    if (cmd == "run") {
        std::string bib_arg;
        bool self_test = false;
        for (int i = 2; i < argc; ++i) {
            const std::string_view a = argv[i];
            if (a == "--self-test") {
                self_test = true;
            } else if (bib_arg.empty()) {
                bib_arg = std::string(a);
            }
        }
        return CmdRun(bib_arg, self_test);
    }
    if (cmd == "config") {
        const std::string ini_arg = (argc >= 3 && argv[2] != nullptr) ? argv[2] : "";
        return CmdConfig(ini_arg);
    }

    std::cerr << "[BCFMLZU Hata] Bilinmeyen alt komut: " << argv[1] << "\n";
    PrintUsage(std::cerr);
    return 1;
}
