/**
 * @file    cli_options.hpp
 * @module  Boost.CLI (cmp.exe)
 * @purpose cmp.exe komut satırı hedef kiplerini (sıfır cl.exe yerel PE64 EXE/DLL,
 *          BOOSTBIB2 .bib, geriye dönük C++20 üretimi, BCFMLZU paket denetimi ve
 *          .bib paket denetimi), CRT eşleme bayraklarını ve ayrıştırıcı arayüzünü
 *          tanımlar.
 *          Bağımlılıklar: <string>.
 */
#pragma once

#include <string>

namespace boost::cli {

/**
 * @brief cmp.exe yürütme kipleri (her çalıştırmada tam olarak bir kip etkindir).
 */
enum class TargetMode {
    Executable,     ///< .bst -> exe.dll ile sıfır cl.exe PE64 .exe + boostcode.bib + BCFMLZU (_bin_, _hash_, w11)
    SharedLibrary,  ///< .bst -> exe.dll ile sıfır cl.exe PE64 .dll + boostcode.bib + BCFMLZU (_bin_, _hash_, w11)
    BoostBinaryBib, ///< .bst/.bsd/.bsa/.bscx -> exe.dll ile BOOSTBIB2 .bib + BCFMLZU (_bin_, _hash_, w11)
    EmitCpp,        ///< .bst/.bsd/.bsa/.bscx -> geriye dönük C++20 kodu (stdout veya -o)
    InspectBcfmlzu, ///< _bin_ -> BCFMLZU yapısal, CRC-64 ve _hash_ SHA-256 doğrulaması
    InspectBib,     ///< boostcode.bib -> BOOSTBIB2 üstbilgi, Zero-Unit, x64 makine kodu, CRC-64 ve SHA-256 doğrulaması
    LinuxElf64,     ///< .bst -> BoostCrossTarget.dll ile gerçek 64-bit x86-64 Linux ELF64 ikilisi
    MacOsMachO64    ///< .bst -> BoostCrossTarget.dll ile gerçek 64-bit x86-64 macOS Mach-O64 ikilisi
};

/**
 * @brief  cmp.exe komut satırı seçeneklerini taşıyan değer yapısı.
 * @note   Sahiplik: Tüm metin alanları kendi belleğine sahiptir; salt-okunur tüketim
 *         için iş parçacığı güvenlidir (thread-safe). `debug_crt` varsayılanı
 *         geriye dönük uyumluluk için derleme konfigürasyonuyla (`_DEBUG`) eşleşir.
 */
struct CliOptions {
    TargetMode mode = TargetMode::Executable;
    std::string input_path;
    std::string output_path;
    std::string bsd_path;  // Opsiyonel --bsd <tasarim.bsd> görsel arayüz dosya yolu
    std::string file_type; // "bst", "bsd", "bsa", "bscx" (Inspect* kiplerinde boş)
    bool gui_subsystem = false;
#if defined(_DEBUG)
    bool debug_crt = true;
#else
    bool debug_crt = false;
#endif
    bool show_help = false;
};

/**
 * @brief  Komut satırı argümanlarını ayrıştırır, kip çakışmalarını ve uzantıları doğrular.
 * @param  argc      Komut satırı argüman sayısı.
 * @param  argv      Komut satırı argüman dizisi.
 * @param  out_opts  Başarılı ayrıştırmada doldurulacak seçenek yapısı.
 * @param  out_error Geçersiz kullanım durumunda açıklayıcı UTF-8 hata mesajı.
 * @return Argümanlar geçerliyse true, aksi halde false.
 */
bool ParseCliOptions(int argc, char** argv, CliOptions& out_opts, std::string& out_error);

/**
 * @brief  cmp.exe için güncel komut satırı kullanım yardım metnini döndürür.
 * @return UTF-8 biçimli çok satırlı yardım metni.
 */
std::string FormatUsageText();

} // namespace boost::cli
