/**
 * @file    boost_bcfmlzu.h
 * @module  Boost.Packaging (bcfmlzu.dll, to-exe.dll, to-dll.dll, to-bib.dll)
 * @purpose BCFMLZU ikili paketleme (uzantısız _bin_, _hash_, w11 üretimi ve denetimi),
 *          kriptografik SHA-256 / CRC64 bütünlük doğrulaması ve hedef üreticileri
 *          (EXE, DLL, BIB) için C-ABI sözleşmelerini tanımlar.
 *          Bağımlılıklar: <stddef.h>, <stdint.h>, boost_export.h.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>
#include "boost_export.h"

/*
 * BCFMLZU paket başlığı sihirli imzası (magic header).
 * Hem C hem C++20 çeviri birimlerinde derleme zamanı sabiti olarak kullanılabilmesi için
 * makro biçiminde tanımlanmıştır.
 */
#define BOOST_BCFMLZU_MAGIC "BCFMLZU"

BOOST_EXTERN_C_BEGIN

/**
 * @brief BCFMLZU ikili paketi için desteklenen hedef mimari tanımlayıcıları.
 */
typedef enum BoostTargetArch {
    BOOST_ARCH_X64 = 1,
    BOOST_ARCH_X86 = 2,
    BOOST_ARCH_W11 = 3
} BoostTargetArch;

/**
 * @brief Bir BCFMLZU `_bin_` dosyasının çözümlenmiş denetim ve doğrulama özeti.
 * @note  Tüm metin dizileri null-sonlandırmalıdır (sha256_hex: 64 hex + '\0',
 *        önizleme alanları: en fazla 128 karakter + '\0').
 */
typedef struct BoostBcfmlzuInspectInfo {
    char magic[16];
    char arch[16];
    uint32_t zero_unit_bit_count;
    uint32_t machine_code_bytes;
    uint64_t crc64_stored;
    uint64_t crc64_computed;
    int32_t hash_valid;
    char sha256_hex[65];
    char zero_unit_preview[129];
    char machine_hex_preview[129];
} BoostBcfmlzuInspectInfo;

/**
 * @brief `BCFMLZU.ini` dosyasından yüklenen paketleme ve doğrulama yapılandırması.
 * @note  Sabit boyutlu POD yapısıdır; C11/C++20 DLL sınırında güvenle taşınır.
 */
typedef struct BoostBcfmlzuConfig {
    char arch[16];
    int32_t zero_unit_verify;
    int32_t strict_hash;
    int32_t win11_mica;
    int32_t emit_bib;
    int32_t optimize_level;
} BoostBcfmlzuConfig;

/* ============================================================================
 * 1. BCFMLZU Paketleme, Denetim ve Bütünlük Özetleme (bcfmlzu.dll)
 * ============================================================================ */

/**
 * @brief  Boost IR metninden ve ana derleme çıktısından hedef dizine uzantısız
 *         `_bin_`, `_hash_` ve `w11` paket dosyalarını üretir.
 * @param  ir_text               Compiler.dll tarafından üretilen UTF-8 IR metni.
 * @param  primary_artifact_path Özetlenecek ana ikili (.exe/.dll/.bib) dosya yolu (nullptr olabilir).
 * @param  output_dir            Uzantısız `_bin_`, `_hash_`, `w11` dosyalarının yazılacağı dizin.
 * @param  target_arch           Hedef mimari (BoostTargetArch değerlerinden biri).
 * @param  err_buf               Hata mesajı tamponu (nullptr olabilir).
 * @param  err_size              Hata tamponu boyutu (bayt).
 * @return Başarıda 0, geçersiz parametre veya G/Ç hatasında negatif hata kodu.
 */
BOOST_BCFMLZU_API int32_t boost_bcfmlzu_emit_package(
    const char* ir_text,
    const char* primary_artifact_path,
    const char* output_dir,
    int32_t target_arch,
    char* err_buf,
    size_t err_size
);

/**
 * @brief  Üretilmiş bir `_bin_` BCFMLZU dosyasını okuyup CRC64/SHA-256 bütünlüğünü
 *         ve Zero-Unit/makine kodu önizlemelerini çözümler.
 * @param  bin_file_path Denetlenecek `_bin_` dosyasının UTF-8 yolu.
 * @param  out_info      Çözümlenen verilerin yazılacağı hedef yapı (nullptr olamaz).
 * @param  err_buf       Hata mesajı tamponu (nullptr olabilir).
 * @param  err_size      Hata tamponu boyutu (bayt).
 * @return Başarıda 0, dosya okunamazsa veya biçim bozuksa negatif hata kodu.
 */
BOOST_BCFMLZU_API int32_t boost_bcfmlzu_inspect(
    const char* bin_file_path,
    BoostBcfmlzuInspectInfo* out_info,
    char* err_buf,
    size_t err_size
);

/**
 * @brief  Verilen bayt bloğunun SHA-256 özetini 64 karakterlik küçük harfli hex metnine yazar.
 * @param  data    Özetlenecek veri başlangıcı (len == 0 ise nullptr olabilir).
 * @param  len     Veri uzunluğu (bayt).
 * @param  out_hex En az 65 baytlık çıkış tamponu (64 hex karakter + '\0').
 * @return Başarıda 0, geçersiz argümanda negatif hata kodu.
 */
BOOST_BCFMLZU_API int32_t boost_sha256_hex(const uint8_t* data, size_t len, char out_hex[65]);

/**
 * @brief  Verilen bayt bloğu için deterministik 64-bit CRC64-ECMA bütünlük değeri hesaplar.
 * @param  data Hesaplanacak veri başlangıcı (nullptr ise 0 döner).
 * @param  len  Veri uzunluğu (bayt).
 * @return 64-bit CRC64 özet değeri.
 */
BOOST_BCFMLZU_API uint64_t boost_crc64(const uint8_t* data, size_t len);

/**
 * @brief  Belirtilen `BCFMLZU.ini` yapılandırma dosyasını ayrıştırıp out_cfg yapısını doldurur.
 * @param  ini_path Okunacak INI dosyasının UTF-8 yolu.
 * @param  out_cfg  Doldurulacak hedef yapılandırma yapısı (nullptr olamaz).
 * @return Başarıda 0, dosya okunamazsa veya parametre geçersizse negatif hata kodu.
 */
BOOST_BCFMLZU_API int32_t boost_bcfmlzu_load_ini(
    const char* ini_path,
    BoostBcfmlzuConfig* out_cfg
);

/**
 * @brief  Mevcut bir `_bin_` BCFMLZU paketinin hedef mimari başlığını günceller ve
 *         istenirse yanındaki `_hash_` manifestini yeniden hesaplar.
 * @param  bin_path     Yamalanacak `_bin_` dosya yolu (UTF-8).
 * @param  new_arch     Yeni hedef mimari (BoostTargetArch değerlerinden biri).
 * @param  refresh_hash 1 ise CRC64 ve `_hash_` manifesti yeniden üretilir.
 * @param  err_buf      Hata mesajı tamponu (nullptr olabilir).
 * @param  err_cap      Hata tamponu kapasitesi (bayt).
 * @return Başarıda 0, geçersiz biçim veya G/Ç hatasında negatif hata kodu.
 */
BOOST_BCFMLZU_API int32_t boost_bcfmlzu_patch_bin(
    const char* bin_path,
    uint32_t new_arch,
    int32_t refresh_hash,
    char* err_buf,
    size_t err_cap
);

/**
 * @brief  Bir BCFMLZU `_bin_` paketini doğrulanabilir `.bib` paket biçimine dönüştürür.
 * @param  bin_path     Kaynak `_bin_` dosya yolu (UTF-8).
 * @param  out_bib_path Hedef `.bib` dosya yolu (UTF-8).
 * @param  err_buf      Hata mesajı tamponu (nullptr olabilir).
 * @param  err_cap      Hata tamponu kapasitesi (bayt).
 * @return Başarıda 0, dönüşüm veya G/Ç hatasında negatif hata kodu.
 */
BOOST_BCFMLZU_API int32_t boost_bcfmlzu_convert_bin_to_bib(
    const char* bin_path,
    const char* out_bib_path,
    char* err_buf,
    size_t err_cap
);

/**
 * @brief  BCFMLZU `_bin_` dosyasının başlık, Zero-Unit ve makine kodu dökümünü
 *         okunabilir metin (disassembly/dump) olarak out_text tamponuna yazar.
 * @param  bin_path Kaynak `_bin_` dosya yolu (UTF-8).
 * @param  out_text Çıkış metin tamponu (nullptr olamaz).
 * @param  out_cap  Çıkış tamponu kapasitesi (bayt).
 * @param  err_buf  Hata mesajı tamponu (nullptr olabilir).
 * @param  err_cap  Hata tamponu kapasitesi (bayt).
 * @return Başarıda 0, okuma veya biçim hatasında negatif hata kodu.
 */
BOOST_BCFMLZU_API int32_t boost_bcfmlzu_disasm_bin(
    const char* bin_path,
    char* out_text,
    size_t out_cap,
    char* err_buf,
    size_t err_cap
);

/* ============================================================================
 * 2. Hedef Paketleyiciler (to-exe.dll, to-dll.dll, to-bib.dll)
 * ============================================================================ */

/**
 * @brief  Üretilmiş C++20 kaynak kodunu yerel MSVC aracıyla bağımsız Windows .exe dosyasına derler.
 * @param  cpp_source       Null-sonlandırmalı UTF-8 C++20 kaynak kodu.
 * @param  output_exe_path  Hedef .exe dosya yolu (UTF-8).
 * @param  include_dir      Boost ortak başlık (include) dizini yolu.
 * @param  lib_dir          Bağlanacak .lib dosyalarının bulunduğu dizin yolu.
 * @param  is_gui_subsystem 1 ise Windows GUI (/SUBSYSTEM:WINDOWS), 0 ise Konsol alt sistemi.
 * @param  is_debug_crt     1 ise Debug CRT (/MDd), 0 ise Release CRT (/MD).
 * @param  out_log          Derleyici çıktısının yazılacağı günlük tamponu (nullptr olabilir).
 * @param  log_size         Günlük tamponu boyutu (bayt).
 * @param  err_buf          Hata özeti tamponu (nullptr olabilir).
 * @param  err_size         Hata tamponu boyutu (bayt).
 * @return Başarıda 0, derleme veya bağlama hatasında negatif hata kodu.
 */
BOOST_TO_EXE_API int32_t boost_to_exe_build(
    const char* cpp_source,
    const char* output_exe_path,
    const char* include_dir,
    const char* lib_dir,
    int32_t is_gui_subsystem,
    int32_t is_debug_crt,
    char* out_log,
    size_t log_size,
    char* err_buf,
    size_t err_size
);

/**
 * @brief  Üretilmiş C++20 kaynak kodunu yerel Windows paylaşımlı kütüphane (.dll) olarak derler.
 * @param  cpp_source      Null-sonlandırmalı UTF-8 C++20 kaynak kodu.
 * @param  output_dll_path Hedef .dll dosya yolu (UTF-8).
 * @param  include_dir     Boost ortak başlık (include) dizini yolu.
 * @param  lib_dir         Bağlanacak .lib dosyalarının bulunduğu dizin yolu.
 * @param  is_debug_crt    1 ise Debug CRT (/MDd), 0 ise Release CRT (/MD).
 * @param  out_log         Derleyici çıktısının yazılacağı günlük tamponu (nullptr olabilir).
 * @param  log_size        Günlük tamponu boyutu (bayt).
 * @param  err_buf         Hata özeti tamponu (nullptr olabilir).
 * @param  err_size        Hata tamponu boyutu (bayt).
 * @return Başarıda 0, derleme veya bağlama hatasında negatif hata kodu.
 */
BOOST_TO_DLL_API int32_t boost_to_dll_build(
    const char* cpp_source,
    const char* output_dll_path,
    const char* include_dir,
    const char* lib_dir,
    int32_t is_debug_crt,
    char* out_log,
    size_t log_size,
    char* err_buf,
    size_t err_size
);

/**
 * @brief  Kaynak kod ve IR çıktısını bütünlük doğrulamalı Boost ara ikili paketine (.bib) paketler.
 * @param  source_code     Orijinal UTF-8 Boost kaynak kodu.
 * @param  ir_code         Derlenmiş UTF-8 IR metni.
 * @param  output_bib_path Hedef .bib dosya yolu (UTF-8).
 * @param  err_buf         Hata mesajı tamponu (nullptr olabilir).
 * @param  err_size        Hata tamponu boyutu (bayt).
 * @return Başarıda 0, geçersiz parametre veya yazma hatasında negatif hata kodu.
 */
BOOST_TO_BIB_API int32_t boost_to_bib_pack(
    const char* source_code,
    const char* ir_code,
    const char* output_bib_path,
    char* err_buf,
    size_t err_size
);

BOOST_EXTERN_C_END
