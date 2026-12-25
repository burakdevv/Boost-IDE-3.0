/**
 * @file    boost_cross.h
 * @module  Boost.CrossTarget (BoostCrossTarget.dll)
 * @purpose Doğrulanmış `BOOSTBIB2` (`boostcode.bib`) ikili paketini gerçek 64-bit
 *          Linux ELF64 (`\x7FELF`, `ET_EXEC`, `EM_X86_64`) ve gerçek 64-bit macOS
 *          Mach-O64 (`0xFEEDFACF`, `CPU_TYPE_X86_64`, `MH_EXECUTE`) çalıştırılabilir
 *          ikililerine dönüştüren ve PE64/ELF64/MACH-O64 biçimlerini doğrulayan
 *          saf C-ABI arayüzünü tanımlar.
 *          Bağımlılıklar: <stddef.h>, <stdint.h>, boost_export.h.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>
#include "boost_export.h"

BOOST_EXTERN_C_BEGIN

/**
 * @brief  Verilen `boostcode.bib` ikili yükünü gömülü olarak taşıyan gerçek 64-bit
 *         Linux x86-64 ELF (`ET_EXEC`, `EM_X86_64`, 2 PT_LOAD program header,
 *         `.text` sys_exit(0) stub + gömülü `boostcode.bib` segmenti) üretir.
 * @param  bib_data     Gömülecek `boostcode.bib` verisi (nullptr olamaz).
 * @param  bib_size     `bib_data` boyutu (bayt, > 0).
 * @param  out_elf_path Yazılacak ELF64 dosya yolu (UTF-8).
 * @param  err_buf      Hata mesajı tamponu (opsiyonel).
 * @param  err_cap      `err_buf` kapasitesi (bayt).
 * @return Başarıda 0; geçersiz argüman veya G/Ç hatasında negatif hata kodu.
 */
BOOST_CROSS_API int32_t boost_cross_emit_linux_elf64(
    const uint8_t* bib_data,
    size_t bib_size,
    const char* out_elf_path,
    char* err_buf,
    size_t err_cap
);

/**
 * @brief  Verilen `boostcode.bib` ikili yükünü gömülü olarak taşıyan gerçek 64-bit
 *         macOS x86-64 Mach-O (`0xFEEDFACF`, `CPU_TYPE_X86_64`, `MH_EXECUTE`,
 *         `LC_SEGMENT_64` `__TEXT` + `__BOOST` gömülü `boostcode.bib`) üretir.
 * @param  bib_data       Gömülecek `boostcode.bib` verisi (nullptr olamaz).
 * @param  bib_size       `bib_data` boyutu (bayt, > 0).
 * @param  out_macho_path Yazılacak Mach-O64 dosya yolu (UTF-8).
 * @param  err_buf        Hata mesajı tamponu (opsiyonel).
 * @param  err_cap        `err_buf` kapasitesi (bayt).
 * @return Başarıda 0; geçersiz argüman veya G/Ç hatasında negatif hata kodu.
 */
BOOST_CROSS_API int32_t boost_cross_emit_macos_macho64(
    const uint8_t* bib_data,
    size_t bib_size,
    const char* out_macho_path,
    char* err_buf,
    size_t err_cap
);

/**
 * @brief  Diskteki bir çalıştırılabilir ikilinin sihirli başlıklarını ve temel
 *         yapısal alanlarını doğrulayarak biçimini ("PE64", "ELF64" veya "MACH-O64")
 *         `out_format` tamponuna yazar.
 * @param  path_utf8  Doğrulanacak ikili dosya yolu (UTF-8).
 * @param  out_format Tespit edilen biçim metninin yazılacağı tampon ("PE64", "ELF64", "MACH-O64").
 * @param  fmt_cap    `out_format` tampon kapasitesi (bayt).
 * @return Geçerli desteklenen ikiliyse 0; tanınmayan/bozuk dosya veya G/Ç hatasında negatif kod.
 */
BOOST_CROSS_API int32_t boost_cross_verify_binary(
    const char* path_utf8,
    char* out_format,
    size_t fmt_cap
);

BOOST_EXTERN_C_END
