/**
 * @file    boost_utf.h
 * @module  Boost.UTF (UTF.dll)
 * @purpose Sıfır dış bağımlılıkla UTF-8 doğrulama, kod noktası (code point) sayımı ve
 *          UTF-8 <-> UTF-16 dönüşümleri sağlayan C-ABI başlık dosyasıdır.
 *          Bağımlılıklar: <stddef.h>, <stdint.h>, boost_export.h.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>
#include "boost_export.h"

BOOST_EXTERN_C_BEGIN

/**
 * @brief UTF dönüşüm ve doğrulama işlemlerinin sabit boyutlu durum kodları.
 * @note  DLL sınırında istisna (exception) yerine deterministik int32_t dönüşü kullanılır.
 */
typedef enum BoostUtfStatus {
    BOOST_UTF_OK = 0,
    BOOST_UTF_ERR_NULL_ARG = -1,
    BOOST_UTF_ERR_INVALID_UTF = -2,
    BOOST_UTF_ERR_BUFFER_TOO_SMALL = -3
} BoostUtfStatus;

/**
 * @brief  Verilen UTF-8 bayt dizisinin RFC 3629 standartlarına göre geçerliliğini denetler.
 * @param  utf8     Denetlenecek UTF-8 veri adresi (salt-okunur, sahiplik devredilmez).
 * @param  byte_len Dizinin bayt uzunluğu (0 ise geçerli kabul edilir).
 * @return Geçerliyse 1, geçersiz veya utf8 nullptr ise 0 döner.
 * @note   İş parçacığı güvenliği (thread-safety): Tamamen durumsuz (stateless) ve güvenlidir.
 */
BOOST_UTF_API int32_t boost_utf8_validate(const char* utf8, size_t byte_len);

/**
 * @brief  Geçerli bir UTF-8 bayt dizisindeki Unicode kod noktası (code point) sayısını hesaplar.
 * @param  utf8      UTF-8 kaynak tamponu.
 * @param  byte_len  Kaynak uzunluğu (bayt).
 * @param  out_count Hesaplanan karakter sayısının yazılacağı çıkış adresi (nullptr olamaz).
 * @return BOOST_UTF_OK veya negatif BoostUtfStatus hata kodu.
 */
BOOST_UTF_API int32_t boost_utf8_char_count(const char* utf8, size_t byte_len, size_t* out_count);

/**
 * @brief  UTF-8 bayt dizisini UTF-16 (LE) kod birimlerine dönüştürür; sonuna 0 (null terminator) yazar.
 * @param  utf8        Kaynak UTF-8 tamponu.
 * @param  utf8_len    Kaynak bayt uzunluğu.
 * @param  out_utf16   Hedef UTF-16 tamponu (nullptr geçilirse yalnızca gereken uzunluk hesaplanır).
 * @param  out_cap     Hedef tampon kapasitesi (uint16_t adedi; null terminator dahil).
 * @param  out_written Yazılan veya gereken UTF-16 birim sayısı (null terminator hariç).
 * @return BOOST_UTF_OK veya negatif BoostUtfStatus hata kodu.
 */
/* Windows wchar_t yerine sabit genişlikli uint16_t kullanılması C/C++ ve ABI taşınabilirliğini korur. */
BOOST_UTF_API int32_t boost_utf8_to_utf16(
    const char* utf8,
    size_t utf8_len,
    uint16_t* out_utf16,
    size_t out_cap,
    size_t* out_written
);

/**
 * @brief  UTF-16 kod birimlerini UTF-8 bayt dizisine dönüştürür; sonuna '\0' yazar.
 * @param  utf16       Kaynak UTF-16 tamponu.
 * @param  utf16_len   Kaynak birim uzunluğu (uint16_t adedi).
 * @param  out_utf8    Hedef UTF-8 tamponu (nullptr geçilirse yalnızca gereken uzunluk hesaplanır).
 * @param  out_cap     Hedef tampon kapasitesi (bayt; '\0' dahil).
 * @param  out_written Yazılan veya gereken UTF-8 bayt sayısı ('\0' hariç).
 * @return BOOST_UTF_OK veya negatif BoostUtfStatus hata kodu.
 */
BOOST_UTF_API int32_t boost_utf16_to_utf8(
    const uint16_t* utf16,
    size_t utf16_len,
    char* out_utf8,
    size_t out_cap,
    size_t* out_written
);

BOOST_EXTERN_C_END
