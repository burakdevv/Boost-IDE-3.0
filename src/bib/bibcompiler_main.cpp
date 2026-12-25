/**
 * @file    bibcompiler_main.cpp
 * @module  Boost.BibCompiler (bibcompiler.exe)
 * @purpose Birleşik `bibcompiler.exe` komut satırı aracının giriş noktasıdır:
 *          `bibcompiler.exe <girdi.bst> [-o <cikti>] [--exe|--dll|--bib|--bcfmlzu]
 *          [--gui] [--bsd <tasarim.bsd>] [--inspect <bib>] [--verify <bib>] [--run <bib>]`.
 *          Bağımlılıklar: boost_bib_engine.h, boost_native_pe.h, Win32 API (<windows.h>).
 */
#ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
  #define NOMINMAX
#endif

#include "boost_bib_engine.h"
#include "boost_native_pe.h"

#include <windows.h>

#include <array>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

namespace {

namespace fs = std::filesystem;

/// @brief Çalışan `bibcompiler.exe` dizinini UTF-8 olarak döndürür.
std::string GetExeDirUtf8() {
    std::wstring buf(32768u, L'\0');
    const DWORD len = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
    if (len == 0u || len >= buf.size()) {
        return {};
    }
    buf.resize(static_cast<size_t>(len));
    const std::wstring dir = fs::path(buf).parent_path().wstring();
    const int n = WideCharToMultiByte(
        CP_UTF8, 0u, dir.data(), static_cast<int>(dir.size()), nullptr, 0, nullptr, nullptr
    );
    if (n <= 0) {
        return {};
    }
    std::string out(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(
        CP_UTF8, 0u, dir.data(), static_cast<int>(dir.size()), out.data(), n, nullptr, nullptr
    );
    return out;
}

/// @brief 64-bit CRC değerini 16 haneli onaltılık biçime çevirir.
std::string FormatHex64(uint64_t val) {
    char buf[24]{};
    std::snprintf(buf, sizeof(buf), "0x%016llx", static_cast<unsigned long long>(val));
    return std::string(buf);
}

/// @brief Yardım metnini yazdırır.
void PrintUsage(std::ostream& os) {
    os << "Boost Birleşik BIB/PE64 Derleyicisi (bibcompiler.exe) v5.0\n"
       << "Kullanım:\n"
       << "  bibcompiler.exe <girdi.bst> [-o <cikti>] [--exe|--dll|--bib|--bcfmlzu] [--gui] [--bsd <dosya.bsd>]\n"
       << "  bibcompiler.exe --inspect <dosya.bib>\n"
       << "  bibcompiler.exe --verify  <dosya.bib>\n"
       << "  bibcompiler.exe --run     <dosya.bib> [--self-test]\n"
       << "  bibcompiler.exe --version\n"
       << "  bibcompiler.exe --help\n";
}

} // namespace

int main(int argc, char** argv) {
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);

    if (argc <= 1 || argv == nullptr) {
        PrintUsage(std::cerr);
        return 1;
    }

    std::string input_path;
    std::string output_path;
    std::string bsd_path;
    std::string inspect_path;
    std::string verify_path;
    std::string run_path;
    int32_t emit_mode = 1; // Varsayılan: EXE (0=BIB, 1=EXE, 2=DLL, 3=BCFMLZU)
    bool mode_selected = false;
    int32_t is_gui = 0;
    int32_t self_test = 0;

    for (int i = 1; i < argc; ++i) {
        if (argv[i] == nullptr) {
            continue;
        }
        const std::string_view arg = argv[i];
        if (arg == "-h" || arg == "--help") {
            PrintUsage(std::cout);
            return 0;
        }
        if (arg == "-v" || arg == "--version") {
            std::cout << "bibcompiler.exe : " << boost_bibcomp_version() << "\n";
            std::cout << "bib.dll         : " << boost_bib_engine_version() << "\n";
            std::cout << "boostmainbib0   : " << boost_bib0_version() << "\n";
            return 0;
        }
        if (arg == "-o" || arg == "--output") {
            if (i + 1 >= argc || argv[i + 1] == nullptr) {
                std::cerr << "[bibcompiler Hata] '-o' için çıktı yolu bekleniyor.\n";
                return 1;
            }
            output_path = argv[++i];
            continue;
        }
        if (arg == "--bsd") {
            if (i + 1 >= argc || argv[i + 1] == nullptr) {
                std::cerr << "[bibcompiler Hata] '--bsd' için tasarım dosyası yolu bekleniyor.\n";
                return 1;
            }
            bsd_path = argv[++i];
            continue;
        }
        if (arg == "--inspect") {
            if (i + 1 >= argc || argv[i + 1] == nullptr) {
                std::cerr << "[bibcompiler Hata] '--inspect' için .bib dosya yolu bekleniyor.\n";
                return 1;
            }
            inspect_path = argv[++i];
            continue;
        }
        if (arg == "--verify") {
            if (i + 1 >= argc || argv[i + 1] == nullptr) {
                std::cerr << "[bibcompiler Hata] '--verify' için .bib dosya yolu bekleniyor.\n";
                return 1;
            }
            verify_path = argv[++i];
            continue;
        }
        if (arg == "--run") {
            if (i + 1 >= argc || argv[i + 1] == nullptr) {
                std::cerr << "[bibcompiler Hata] '--run' için .bib dosya yolu bekleniyor.\n";
                return 1;
            }
            run_path = argv[++i];
            continue;
        }
        if (arg == "--bib") {
            if (mode_selected) {
                std::cerr << "[bibcompiler Hata] Yalnızca tek bir çıktı kipi (--exe/--dll/--bib/--bcfmlzu) seçilebilir.\n";
                return 1;
            }
            emit_mode = 0;
            mode_selected = true;
            continue;
        }
        if (arg == "--exe") {
            if (mode_selected) {
                std::cerr << "[bibcompiler Hata] Yalnızca tek bir çıktı kipi (--exe/--dll/--bib/--bcfmlzu) seçilebilir.\n";
                return 1;
            }
            emit_mode = 1;
            mode_selected = true;
            continue;
        }
        if (arg == "--dll") {
            if (mode_selected) {
                std::cerr << "[bibcompiler Hata] Yalnızca tek bir çıktı kipi (--exe/--dll/--bib/--bcfmlzu) seçilebilir.\n";
                return 1;
            }
            emit_mode = 2;
            mode_selected = true;
            continue;
        }
        if (arg == "--bcfmlzu") {
            if (mode_selected) {
                std::cerr << "[bibcompiler Hata] Yalnızca tek bir çıktı kipi (--exe/--dll/--bib/--bcfmlzu) seçilebilir.\n";
                return 1;
            }
            emit_mode = 3;
            mode_selected = true;
            continue;
        }
        if (arg == "--gui") {
            is_gui = 1;
            continue;
        }
        if (arg == "--self-test") {
            self_test = 1;
            continue;
        }
        if (!arg.empty() && arg[0] == '-') {
            std::cerr << "[bibcompiler Hata] Bilinmeyen seçenek: " << arg << "\n";
            return 1;
        }
        if (!input_path.empty()) {
            std::cerr << "[bibcompiler Hata] Birden fazla girdi dosyası verilemez: " << arg << "\n";
            return 1;
        }
        input_path = std::string(arg);
    }

    // 1) --inspect <bib>
    if (!inspect_path.empty()) {
        BoostBibInspectInfo info{};
        std::array<char, 2048u> err_buf{};
        const int32_t rc = boost_native_inspect_bib(inspect_path.c_str(), &info, err_buf.data(), err_buf.size());
        if (rc != 0) {
            std::cerr << "[bibcompiler Denetim Hatası] "
                      << (err_buf[0] != '\0' ? err_buf.data() : ".bib okunamadı.") << "\n";
            return 1;
        }
        const bool ok = (info.valid == 1) && (info.crc64_stored == info.crc64_computed);
        std::cout << "=== BIB v2 (BOOSTBIB2) Denetim Raporu ===\n"
                  << "Dosya           : " << inspect_path << "\n"
                  << "Magic / Sürüm   : " << info.magic << " v" << info.version << "\n"
                  << "Alt Sistem      : " << (info.is_gui != 0u ? "GUI" : "CUI") << "\n"
                  << "Zero-Unit       : " << info.zero_unit_bits << " bit (" << info.zero_unit_preview << ")\n"
                  << "Makine Kodu     : " << info.machine_code_bytes << " bayt (" << info.machine_hex_preview << ")\n"
                  << "Kaynak / Tasarım: " << info.source_bytes << " / " << info.bsd_bytes << " bayt\n"
                  << "CRC-64 Saklanan : " << FormatHex64(info.crc64_stored) << "\n"
                  << "CRC-64 Hesap    : " << FormatHex64(info.crc64_computed) << "\n"
                  << "SHA-256         : " << info.sha256_hex << "\n"
                  << "Durum           : " << (ok ? "GEÇERLİ" : "GEÇERSİZ") << "\n";
        return ok ? 0 : 1;
    }

    // 2) --verify <bib>
    if (!verify_path.empty()) {
        std::array<char, 2048u> summary{};
        const int32_t rc = boost_bib_verify_file(verify_path.c_str(), summary.data(), summary.size());
        if (summary[0] != '\0') {
            std::cout << summary.data() << "\n";
        }
        return (rc == 0) ? 0 : 1;
    }

    // 3) --run <bib> [--self-test]
    if (!run_path.empty()) {
        const int32_t rc = boost_bib0_bootstrap_file(run_path.c_str(), self_test);
        if (rc != 0) {
            std::cerr << "[bibcompiler Yürütme Hatası] .bib yürütme başarısız (kod: " << rc << ").\n";
            return 1;
        }
        return 0;
    }

    // 4) Derleme akışı
    if (input_path.empty()) {
        std::cerr << "[bibcompiler Hata] Girdi .bst dosyası belirtilmedi.\n";
        PrintUsage(std::cerr);
        return 1;
    }

    const std::string rt_dir = GetExeDirUtf8();
    std::vector<char> log_buf(8192u, '\0');
    std::array<char, 4096u> err_buf{};

    const int32_t rc = boost_bibcomp_compile_source(
        input_path.c_str(),
        bsd_path.empty() ? nullptr : bsd_path.c_str(),
        output_path.empty() ? nullptr : output_path.c_str(),
        emit_mode,
        is_gui,
        rt_dir.empty() ? nullptr : rt_dir.c_str(),
        log_buf.data(),
        log_buf.size(),
        err_buf.data(),
        err_buf.size()
    );
    if (rc != 0) {
        std::cerr << "[bibcompiler Hata] "
                  << (err_buf[0] != '\0' ? err_buf.data() : "Derleme başarısız.")
                  << " (kod: " << rc << ")\n";
        return 1;
    }

    if (log_buf[0] != '\0') {
        std::cout << log_buf.data();
    }
    return 0;
}
