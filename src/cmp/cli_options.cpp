/**
 * @file    cli_options.cpp
 * @module  Boost.CLI (cmp.exe)
 * @purpose cmp.exe komut satırı bayraklarını (<girdi>, -o <cikti>, --gui, --bsd <tasarim.bsd>,
 *          --debug-crt, --dll, --bib, --emit-cpp, --inspect-bcfmlzu, --inspect-bib, --help)
 *          ayrıştırır, çakışan kipleri reddeder ve hedefe uygun varsayılan çıktı yolunu hesaplar.
 *          Bağımlılıklar: cli_options.hpp, <algorithm>, <cctype>, <filesystem>, <string_view>.
 */
#include "cli_options.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <string_view>

namespace boost::cli {

namespace {

/// @brief ASCII karakter dizisini uzantı karşılaştırmaları için küçük harfe çevirir.
std::string ToLowerAscii(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return text;
}

/// @brief Kip adı metnini tanılayıcı hata mesajlarında göstermek için döndürür.
const char* ModeFlagLabel(TargetMode mode) noexcept {
    switch (mode) {
        case TargetMode::Executable:     return "EXE (varsayılan)";
        case TargetMode::SharedLibrary:  return "--dll";
        case TargetMode::BoostBinaryBib: return "--bib";
        case TargetMode::EmitCpp:        return "--emit-cpp";
        case TargetMode::InspectBcfmlzu: return "--inspect-bcfmlzu";
        case TargetMode::InspectBib:     return "--inspect-bib";
        case TargetMode::LinuxElf64:     return "--target-linux";
        case TargetMode::MacOsMachO64:   return "--target-macos";
    }
    return "bilinmeyen";
}

/// @brief Birden fazla birbiriyle çelişen çıktı kipinin aynı anda seçilmesini engeller.
bool SelectExclusiveMode(
    TargetMode requested,
    bool& has_explicit_mode,
    TargetMode& current_mode,
    std::string& out_error
) {
    if (has_explicit_mode && current_mode != requested) {
        out_error = std::string("Çakışan derleme kipleri birlikte kullanılamaz: '") +
                    ModeFlagLabel(current_mode) + "' ve '" + ModeFlagLabel(requested) + "'.";
        return false;
    }
    current_mode = requested;
    has_explicit_mode = true;
    return true;
}

} // namespace

std::string FormatUsageText() {
    return
        "Boost Native Compiler CLI (cmp.exe) v2.0 — Sıfır cl.exe Doğrudan PE64\n"
        "Kullanım:\n"
        "  cmp.exe <girdi.bst> [-o <cikti.exe>] [--gui] [--bsd <tasarim.bsd>]\n"
        "      C++'a çevirmeden ve cl.exe çağırmadan doğrudan exe.dll ile yerel PE64 .exe,\n"
        "      boostcode.bib, çalışma zamanı DLL'leri ve BCFMLZU (_bin_, _hash_, w11) üretir.\n"
        "      --gui, --bsd veya .bst içinde use \"...bsd\" varsa Windows GUI alt sistemi seçilir.\n"
        "  cmp.exe <girdi.bst> --dll [-o <cikti.dll>]\n"
        "      Doğrudan exe.dll ile sıfır cl.exe yerel PE64 .dll + boostcode.bib + BCFMLZU üretir.\n"
        "  cmp.exe <girdi.bst|.bsd|.bsa|.bscx> --bib [-o <cikti.bib>] [--gui] [--bsd <tasarim.bsd>]\n"
        "      Doğrudan exe.dll ile BOOSTBIB2 .bib paketi + BCFMLZU (_bin_, _hash_, w11) üretir.\n"
        "  cmp.exe <girdi.bst> --target-linux [-o <cikti_elf>]\n"
        "      BoostCrossTarget.dll ile gömülü boostcode.bib taşıyan gerçek 64-bit Linux ELF64 ikilisi üretir.\n"
        "  cmp.exe <girdi.bst> --target-macos [-o <cikti_macho>]\n"
        "      BoostCrossTarget.dll ile gömülü boostcode.bib taşıyan gerçek 64-bit macOS Mach-O64 ikilisi üretir.\n"
        "  cmp.exe --inspect-bib <dosya_yolu/boostcode.bib>\n"
        "      .bib paketinin BOOSTBIB2 üstbilgisini, Zero-Unit bitlerini, x64 makine kodunu,\n"
        "      CRC-64 ve SHA-256 bütünlüğünü doğrular.\n"
        "  cmp.exe --inspect-bcfmlzu <dosya_yolu/_bin_>\n"
        "      _bin_ paketinin Magic, Zero-Unit, makine kodu, CRC-64 ve _hash_ SHA-256 doğrulamasını yapar.\n"
        "  cmp.exe <girdi.bst|.bsd|.bsa|.bscx> --emit-cpp [--gui] [--bsd <tasarim.bsd>] [-o <cikti>]\n"
        "      Geriye dönük uyumluluk: üretilen C++20 kodunu standart çıktıya basar veya dosyaya yazar.\n"
        "  cmp.exe --help\n"
        "      Bu yardım metnini gösterir.\n";
}

bool ParseCliOptions(int argc, char** argv, CliOptions& out_opts, std::string& out_error) {
    out_opts = CliOptions{};
    out_error.clear();

    if (argc <= 1 || argv == nullptr) {
        out_error = "Girdi dosyası veya komut belirtilmedi.\n" + FormatUsageText();
        return false;
    }

    bool has_explicit_mode = false;
    bool explicit_debug_crt = false;

    for (int i = 1; i < argc; ++i) {
        if (argv[i] == nullptr) {
            continue;
        }
        const std::string_view arg = argv[i];

        if (arg == "-h" || arg == "--help") {
            out_opts.show_help = true;
            return true;
        }

        if (arg == "--gui") {
            out_opts.gui_subsystem = true;
            continue;
        }

        if (arg == "--bsd") {
            if (i + 1 >= argc || argv[i + 1] == nullptr || argv[i + 1][0] == '\0') {
                out_error = "'--bsd' seçeneği için .bsd tasarım dosya yolu bekleniyor.";
                return false;
            }
            const std::string bsd_arg = argv[++i];
            const std::string bsd_ext = ToLowerAscii(std::filesystem::path(bsd_arg).extension().string());
            if (bsd_ext != ".bsd") {
                out_error = "'--bsd' seçeneği yalnızca .bsd uzantılı tasarım dosyalarını kabul eder: " + bsd_arg;
                return false;
            }
            // Açık .bsd tasarımı verilmesi doğrudan Windows GUI alt sistemini etkinleştirir.
            out_opts.bsd_path = bsd_arg;
            out_opts.gui_subsystem = true;
            continue;
        }

        if (arg == "--debug-crt") {
            // Geriye dönük CLI uyumluluğu için kabul edilir; yerel PE64 hattı cl.exe kullanmaz.
            out_opts.debug_crt = true;
            explicit_debug_crt = true;
            continue;
        }

        if (arg == "--dll") {
            if (!SelectExclusiveMode(TargetMode::SharedLibrary, has_explicit_mode, out_opts.mode, out_error)) {
                return false;
            }
            continue;
        }

        if (arg == "--bib") {
            if (!SelectExclusiveMode(TargetMode::BoostBinaryBib, has_explicit_mode, out_opts.mode, out_error)) {
                return false;
            }
            continue;
        }

        if (arg == "--target-linux") {
            if (!SelectExclusiveMode(TargetMode::LinuxElf64, has_explicit_mode, out_opts.mode, out_error)) {
                return false;
            }
            continue;
        }

        if (arg == "--target-macos") {
            if (!SelectExclusiveMode(TargetMode::MacOsMachO64, has_explicit_mode, out_opts.mode, out_error)) {
                return false;
            }
            continue;
        }

        if (arg == "--emit-cpp") {
            if (!SelectExclusiveMode(TargetMode::EmitCpp, has_explicit_mode, out_opts.mode, out_error)) {
                return false;
            }
            continue;
        }

        if (arg == "--inspect-bcfmlzu") {
            if (!SelectExclusiveMode(TargetMode::InspectBcfmlzu, has_explicit_mode, out_opts.mode, out_error)) {
                return false;
            }
            // Değer doğrudan --inspect-bcfmlzu ardından verildiyse girdi yolu olarak alınır.
            if (i + 1 < argc && argv[i + 1] != nullptr) {
                const std::string_view next_arg = argv[i + 1];
                if (!next_arg.empty() && next_arg[0] != '-') {
                    if (!out_opts.input_path.empty()) {
                        out_error = "Birden fazla girdi yolu desteklenmiyor: " + std::string(next_arg);
                        return false;
                    }
                    out_opts.input_path = std::string(next_arg);
                    ++i;
                }
            }
            continue;
        }

        if (arg == "--inspect-bib") {
            if (!SelectExclusiveMode(TargetMode::InspectBib, has_explicit_mode, out_opts.mode, out_error)) {
                return false;
            }
            // Değer doğrudan --inspect-bib ardından verildiyse incelenecek .bib yolu olarak alınır.
            if (i + 1 < argc && argv[i + 1] != nullptr) {
                const std::string_view next_arg = argv[i + 1];
                if (!next_arg.empty() && next_arg[0] != '-') {
                    if (!out_opts.input_path.empty()) {
                        out_error = "Birden fazla girdi yolu desteklenmiyor: " + std::string(next_arg);
                        return false;
                    }
                    out_opts.input_path = std::string(next_arg);
                    ++i;
                }
            }
            continue;
        }

        if (arg == "-o" || arg == "--output") {
            if (i + 1 >= argc || argv[i + 1] == nullptr || argv[i + 1][0] == '\0') {
                out_error = "'-o' seçeneği için çıktı yolu bekleniyor.";
                return false;
            }
            out_opts.output_path = argv[++i];
            continue;
        }

        if (!arg.empty() && arg[0] == '-') {
            out_error = "Bilinmeyen seçenek: " + std::string(arg);
            return false;
        }

        if (!out_opts.input_path.empty()) {
            out_error = "Birden fazla girdi dosyası desteklenmiyor: " + std::string(arg);
            return false;
        }
        out_opts.input_path = std::string(arg);
    }

    // BCFMLZU denetim kipinde uzantısız `_bin_` dosyası kabul edilir; derleme bayrakları yasaktır.
    if (out_opts.mode == TargetMode::InspectBcfmlzu) {
        if (out_opts.input_path.empty()) {
            out_error = "'--inspect-bcfmlzu' için denetlenecek `_bin_` dosya yolu belirtilmelidir.";
            return false;
        }
        if (out_opts.gui_subsystem || !out_opts.bsd_path.empty() || explicit_debug_crt || !out_opts.output_path.empty()) {
            out_error = "'--inspect-bcfmlzu' kipi '--gui', '--bsd', '--debug-crt' veya '-o' ile birlikte kullanılamaz.";
            return false;
        }
        return true;
    }

    // BOOSTBIB2 (.bib) denetim kipinde .bib dosyası veya boostcode.bib içeren klasör kabul edilir.
    if (out_opts.mode == TargetMode::InspectBib) {
        if (out_opts.input_path.empty()) {
            out_error = "'--inspect-bib' için denetlenecek `.bib` dosya yolu belirtilmelidir.";
            return false;
        }
        if (out_opts.gui_subsystem || !out_opts.bsd_path.empty() || explicit_debug_crt || !out_opts.output_path.empty()) {
            out_error = "'--inspect-bib' kipi '--gui', '--bsd', '--debug-crt' veya '-o' ile birlikte kullanılamaz.";
            return false;
        }
        return true;
    }

    if (out_opts.input_path.empty()) {
        out_error = "Girdi dosyası belirtilmedi.";
        return false;
    }

    if ((out_opts.gui_subsystem || !out_opts.bsd_path.empty()) &&
        out_opts.mode != TargetMode::Executable &&
        out_opts.mode != TargetMode::BoostBinaryBib &&
        out_opts.mode != TargetMode::EmitCpp) {
        out_error = "'--gui' ve '--bsd' seçenekleri yalnızca yerel .exe, '--bib' veya '--emit-cpp' kipinde kullanılabilir.";
        return false;
    }

    // Dosya uzantısı çözümlenir; 4 resmi Boost kaynak türü (.bst, .bsd, .bsa, .bscx) tanınır.
    const std::filesystem::path in_path(out_opts.input_path);
    const std::string ext = ToLowerAscii(in_path.extension().string());
    if (ext == ".bst") {
        out_opts.file_type = "bst";
    } else if (ext == ".bsd") {
        out_opts.file_type = "bsd";
    } else if (ext == ".bsa") {
        out_opts.file_type = "bsa";
    } else if (ext == ".bscx") {
        out_opts.file_type = "bscx";
    } else {
        out_error = "Desteklenmeyen dosya uzantısı '" + ext + "' (.bst, .bsd, .bsa veya .bscx beklenir).";
        return false;
    }

    // Seçilen hedef kipe göre dosya türü uyumluluğu ve varsayılan çıktı yolu doğrulanır.
    switch (out_opts.mode) {
        case TargetMode::Executable:
            if (out_opts.file_type != "bst") {
                out_error = "Doğrudan .exe üretimi yalnızca .bst dosyaları içindir; ." +
                            out_opts.file_type + " dosyaları için '--emit-cpp' veya '--bib' kullanın.";
                return false;
            }
            if (out_opts.output_path.empty()) {
                std::filesystem::path default_out = in_path;
                default_out.replace_extension(".exe");
                out_opts.output_path = default_out.string();
            }
            break;

        case TargetMode::SharedLibrary:
            if (out_opts.file_type != "bst") {
                out_error = "'--dll' hedefi yalnızca .bst mantık dosyaları için desteklenir.";
                return false;
            }
            if (out_opts.output_path.empty()) {
                std::filesystem::path default_out = in_path;
                default_out.replace_extension(".dll");
                out_opts.output_path = default_out.string();
            }
            break;

        case TargetMode::BoostBinaryBib:
            if (out_opts.output_path.empty()) {
                std::filesystem::path default_out = in_path;
                default_out.replace_extension(".bib");
                out_opts.output_path = default_out.string();
            }
            break;

        case TargetMode::EmitCpp:
            // -o boş bırakılırsa üretilen C++20 kodu standart çıktıya (stdout) basılır.
            break;

        case TargetMode::LinuxElf64:
            if (out_opts.file_type != "bst") {
                out_error = "'--target-linux' hedefi yalnızca .bst dosyaları için desteklenir.";
                return false;
            }
            if (out_opts.output_path.empty()) {
                std::filesystem::path default_out = in_path;
                default_out.replace_extension(".elf");
                out_opts.output_path = default_out.string();
            }
            break;

        case TargetMode::MacOsMachO64:
            if (out_opts.file_type != "bst") {
                out_error = "'--target-macos' hedefi yalnızca .bst dosyaları için desteklenir.";
                return false;
            }
            if (out_opts.output_path.empty()) {
                std::filesystem::path default_out = in_path;
                default_out.replace_extension(".macho");
                out_opts.output_path = default_out.string();
            }
            break;

        case TargetMode::InspectBcfmlzu:
        case TargetMode::InspectBib:
            break;
    }

    return true;
}

} // namespace boost::cli
