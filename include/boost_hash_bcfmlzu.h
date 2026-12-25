/**
 * @file    boost_hash_bcfmlzu.h
 * @module  Boost.Security (hash-bcfmlzu.dll)
 * @purpose BCFMLZU paketleri ve Boost ekosistemi için kriptografik özetleme (SHA-256,
 *          SHA-512), CRC64-ECMA bütünlük denetimi, HMAC-SHA256, PBKDF2-SHA256 anahtar
 *          türetme, ChaCha20 akış şifreleme, CSPRNG rastgele bayt üretimi, sabit zamanlı
 *          (constant-time) karşılaştırma ve `_hash_` manifest yazma/doğrulama C-ABI
 *          sözleşmesini tanımlar.
 *          Bağımlılıklar: <stddef.h>, <stdint.h>, boost_export.h.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>
#include "boost_export.h"

BOOST_EXTERN_C_BEGIN

/* ============================================================================
 * 1. Kriptografik Özetleme ve Bütünlük (SHA-256, SHA-512, CRC64)
 * ============================================================================
 * Neden sabit boyutlu çıkış dizisi (char out_hex[65] / [129]): DLL sınırında
 * heap sahipliği çakışmasını önlemek ve her çağrıda kesin null-sonlandırmalı
 * küçük harfli hex çıktısı garanti etmek için.
 */

/**
 * @brief  Verilen bayt bloğunun SHA-256 özetini 64 karakterlik hex metnine yazar.
 * @param  data    Özetlenecek veri başlangıcı (len == 0 ise nullptr olabilir).
 * @param  len     Veri uzunluğu (bayt).
 * @param  out_hex En az 65 baytlık çıkış tamponu (64 hex karakter + '\0').
 * @return Başarıda 0, geçersiz argümanda negatif hata kodu.
 */
BOOST_HASH_BCFMLZU_API int32_t boost_hb_sha256_hex(
    const uint8_t* data,
    size_t len,
    char out_hex[65]
);

/**
 * @brief  Verilen bayt bloğunun SHA-512 özetini 128 karakterlik hex metnine yazar.
 * @param  data    Özetlenecek veri başlangıcı (len == 0 ise nullptr olabilir).
 * @param  len     Veri uzunluğu (bayt).
 * @param  out_hex En az 129 baytlık çıkış tamponu (128 hex karakter + '\0').
 * @return Başarıda 0, geçersiz argümanda negatif hata kodu.
 */
BOOST_HASH_BCFMLZU_API int32_t boost_hb_sha512_hex(
    const uint8_t* data,
    size_t len,
    char out_hex[129]
);

/**
 * @brief  Verilen bayt bloğu için deterministik 64-bit CRC64-ECMA özet değeri hesaplar.
 * @param  data Hesaplanacak veri başlangıcı (nullptr ise 0 döner).
 * @param  len  Veri uzunluğu (bayt).
 * @return 64-bit CRC64 bütünlük değeri.
 */
BOOST_HASH_BCFMLZU_API uint64_t boost_hb_crc64(const uint8_t* data, size_t len);

/* ============================================================================
 * 2. Anahtarlı Doğrulama, Anahtar Türetme ve Akış Şifreleme
 * ============================================================================
 */

/**
 * @brief  RFC 2104 uyumlu HMAC-SHA256 mesaj doğrulama kodunu 64 karakterlik hex olarak üretir.
 * @param  key      Gizli anahtar baytları.
 * @param  key_len  Anahtar uzunluğu (bayt).
 * @param  data     Doğrulanacak mesaj baytları.
 * @param  data_len Mesaj uzunluğu (bayt).
 * @param  out_hex  En az 65 baytlık çıkış tamponu (64 hex + '\0').
 * @return Başarıda 0, geçersiz argümanda negatif hata kodu.
 */
BOOST_HASH_BCFMLZU_API int32_t boost_hb_hmac_sha256_hex(
    const uint8_t* key,
    size_t key_len,
    const uint8_t* data,
    size_t data_len,
    char out_hex[65]
);

/**
 * @brief  RFC 2898 uyumlu PBKDF2-HMAC-SHA256 ile paroladan 256-bit (64 hex) anahtar türetir.
 * @param  password   Null-sonlandırmalı UTF-8 parola metni.
 * @param  salt       Tuz (salt) bayt dizisi.
 * @param  salt_len   Tuz uzunluğu (bayt).
 * @param  iterations Yineleme sayısı (>= 1).
 * @param  out_hex    En az 65 baytlık çıkış tamponu (64 hex + '\0').
 * @return Başarıda 0, geçersiz argümanda negatif hata kodu.
 */
BOOST_HASH_BCFMLZU_API int32_t boost_hb_pbkdf2_sha256_hex(
    const char* password,
    const uint8_t* salt,
    size_t salt_len,
    uint32_t iterations,
    char out_hex[65]
);

/**
 * @brief  RFC 8439 ChaCha20 akış şifrelemesi/çözmesi uygular (in_data ve out_data örtüşebilir).
 * @param  key      32 baytlık (256-bit) gizli anahtar.
 * @param  nonce    12 baytlık (96-bit) tek kullanımlık sayı (nonce).
 * @param  counter  32-bit başlangıç blok sayacı.
 * @param  in_data  Giriş verisi (len == 0 ise nullptr olabilir).
 * @param  out_data Çıkış tamponu (en az len bayt).
 * @param  len      İşlenecek veri uzunluğu (bayt).
 * @return Başarıda 0, geçersiz argümanda negatif hata kodu.
 */
BOOST_HASH_BCFMLZU_API int32_t boost_hb_chacha20_xor(
    const uint8_t key[32],
    const uint8_t nonce[12],
    uint32_t counter,
    const uint8_t* in_data,
    uint8_t* out_data,
    size_t len
);

/* ============================================================================
 * 3. Kriptografik Rastgelelik, Zamanlama Koruması ve `_hash_` Manifest Yönetimi
 * ============================================================================
 */

/**
 * @brief  İşletim sistemi CSPRNG (Windows BCryptGenRandom) üzerinden kriptografik
 *         kalitede rastgele baytlar üretir.
 * @param  out_buf Hedef tampon (len == 0 ise nullptr olabilir).
 * @param  len     Üretilecek bayt sayısı.
 * @return Başarıda 0, CSPRNG veya argüman hatasında negatif hata kodu.
 */
BOOST_HASH_BCFMLZU_API int32_t boost_hb_random_bytes(uint8_t* out_buf, size_t len);

/**
 * @brief  Zamanlama yan kanal saldırılarını (timing side-channel) önlemek için
 *         iki bayt dizisini sabit zamanda karşılaştırır.
 * @param  a   Birinci bayt tamponu.
 * @param  b   İkinci bayt tamponu.
 * @param  len Karşılaştırılacak uzunluk (bayt).
 * @return Tamponlar birebir eşitse 1, farklıysa veya geçersizse 0.
 */
BOOST_HASH_BCFMLZU_API int32_t boost_hb_constant_time_eq(
    const uint8_t* a,
    const uint8_t* b,
    size_t len
);

/**
 * @brief  `_bin_` ve isteğe bağlı derleme çıktısının SHA-256, SHA-512 ve CRC64
 *         imzalarını içeren BCFMLZU `_hash_` manifest dosyasını yazar.
 * @param  hash_file_path Yazılacak `_hash_` manifest dosya yolu (UTF-8).
 * @param  bin_path       Özetlenecek `_bin_` dosya yolu (UTF-8).
 * @param  artifact_path  İsteğe bağlı ana çıktı (.exe/.dll/.bib) yolu (nullptr olabilir).
 * @param  err_buf        Hata mesajı tamponu (nullptr olabilir).
 * @param  err_cap        Hata tamponu kapasitesi (bayt).
 * @return Başarıda 0, G/Ç veya argüman hatasında negatif hata kodu.
 */
BOOST_HASH_BCFMLZU_API int32_t boost_hb_write_hash_manifest(
    const char* hash_file_path,
    const char* bin_path,
    const char* artifact_path,
    char* err_buf,
    size_t err_cap
);

/**
 * @brief  `_hash_` manifest dosyasındaki SHA-256, SHA-512 ve CRC64 değerlerini
 *         hedef `_bin_` dosyasına karşı sabit zamanlı olarak doğrular.
 * @param  hash_file_path Okunacak `_hash_` manifest dosya yolu (UTF-8).
 * @param  bin_path       Doğrulanacak `_bin_` dosya yolu (UTF-8).
 * @param  out_report     Doğrulama özet raporunun yazılacağı tampon (nullptr olabilir).
 * @param  report_cap     Rapor tamponu kapasitesi (bayt).
 * @return Tüm özetler eşleşirse 0, uyuşmazlık veya G/Ç hatasında negatif hata kodu.
 */
BOOST_HASH_BCFMLZU_API int32_t boost_hb_verify_hash_manifest(
    const char* hash_file_path,
    const char* bin_path,
    char* out_report,
    size_t report_cap
);

/**
 * @brief  hash-bcfmlzu.dll sürüm bilgisini döndürür (statik bellek, serbest bırakılmaz).
 */
BOOST_HASH_BCFMLZU_API const char* boost_hb_version(void);

BOOST_EXTERN_C_END
