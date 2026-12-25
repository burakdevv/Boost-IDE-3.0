/**
 * @file    boost_main45.h
 * @module  Boost.Runtime (boostmain.dll & boost45.dll)
 * @purpose Boost 4.5 standart yerleşik kütüphane çekirdeği (boost45.dll) ile yerel .bib
 *          paketlerini bellekten, dosyadan veya PE64 .exe giriş noktasından yürüten ana
 *          çalışma zamanı (boostmain.dll) için saf C-ABI (extern "C") sözleşmesini tanımlar.
 *          Bağımlılıklar: <stddef.h>, <stdint.h>, "boost_export.h".
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "boost_export.h"

BOOST_EXTERN_C_BEGIN

/* ============================================================================
 * boost45.dll — Standart Kütüphane ve Yerleşik Fonksiyon (Builtin) Çekirdeği
 * ============================================================================ */

/**
 * @brief  boost45.dll iç durumunu ve yerleşik fonksiyon tablolarını başlatır.
 *         Yeniden çağrılabilir (idempotent) olmalıdır; çoklu çağrılarda dahili sayaç/durum korunur.
 * @return Başarıda 0; başlatma hatasında sıfırdan farklı hata kodu.
 */
BOOST_45_API int32_t boost45_init(void);

/**
 * @brief  boost45.dll tarafından ayrılan iç kaynakları deterministik biçimde serbest bırakır.
 *         Yan etki: Başlatılmamış durumda çağrılması güvenlidir (no-op).
 */
BOOST_45_API void boost45_shutdown(void);

/**
 * @brief  boost45.dll sürüm dizesini döndürür.
 * @return Süreç boyunca geçerli, salt okunur UTF-8 sürüm dizesi (serbest bırakılmaz).
 */
BOOST_45_API const char* boost45_version(void);

/**
 * @brief  boost45.dll içinde kayıtlı standart kütüphane yerleşik fonksiyon sayısını döndürür.
 * @return Kayıtlı fonksiyon sayısı (>= 0).
 */
BOOST_45_API int32_t boost45_stdlib_function_count(void);

/**
 * @brief  Adı verilen Boost 4.5 yerleşik (builtin) fonksiyonunu sayısal ve/veya metin
 *         argümanlarıyla değerlendirir; STL tipi geçirmeden sonucu çağıran tamponlarına yazar.
 * @param  func_name    Çağrılacak yerleşik fonksiyonun UTF-8 adı (NULL olamaz).
 * @param  num_args     Sayısal argüman dizisi (arg_count > 0 ise geçerli veya NULL).
 * @param  str_args     UTF-8 metin argümanları işaretçi dizisi (arg_count > 0 ise geçerli veya NULL).
 * @param  arg_count    İletilen argüman sayısı.
 * @param  out_num      Sayısal dönüş değerinin yazılacağı adres (opsiyonel, NULL olabilir).
 * @param  out_str      Metin dönüş değerinin yazılacağı UTF-8 tamponu (opsiyonel, NULL olabilir).
 * @param  out_str_cap  out_str tampon kapasitesi (bayt cinsinden).
 * @param  out_is_str   Dönüş tipi bayrağı: 1 = metin (out_str), 0 = sayısal (out_num) (opsiyonel).
 * @return Başarıda 0; bilinmeyen fonksiyon veya değerlendirme hatasında sıfırdan farklı kod.
 */
BOOST_45_API int32_t boost45_eval_builtin(
    const char*        func_name,
    const double*      num_args,
    const char* const* str_args,
    size_t             arg_count,
    double*            out_num,
    char*              out_str,
    size_t             out_str_cap,
    int32_t*           out_is_str);

/* ============================================================================
 * boostmain.dll — Yerel PE64 / .bib Yürütücü Ana Çalışma Zamanı
 * ============================================================================ */

/**
 * @brief  Üretilen yerel PE64 .exe stub'ının doğrudan çağırdığı ana giriş noktasıdır.
 *         Gömülü .bib yükünü doğrular, gerekirse boost45/GUI katmanlarını başlatır ve yürütür.
 * @param  bib_data  Gömülü .bib ikili verisinin başlangıç adresi (NULL olamaz).
 * @param  bib_size  bib_data uzunluğu (bayt cinsinden, > 0).
 * @param  flags     Çalıştırma bayrakları (bit maskesi; 0 = standart yürütme).
 * @return Süreç çıkış kodu (0 = başarı, sıfırdan farklı = hata/çıkış kodu).
 */
BOOST_MAIN_API int32_t boostmain_entry_exe(
    const uint8_t* bib_data,
    uint32_t       bib_size,
    uint32_t       flags);

/**
 * @brief  Bellekteki bir .bib ikili tamponunu disk I/O yapmadan doğrudan yürütür.
 * @param  bib_data        .bib ikili verisi (NULL olamaz).
 * @param  bib_size        bib_data boyutu (bayt cinsinden, > 0).
 * @param  self_test_mode  0 = normal çalışma, 1 = otomatik doğrulama / etkileşimsiz kapanış modu.
 * @return Başarıda 0; doğrulama veya yürütme hatasında sıfırdan farklı kod.
 */
BOOST_MAIN_API int32_t boostmain_run_bib_memory(
    const uint8_t* bib_data,
    size_t         bib_size,
    int32_t        self_test_mode);

/**
 * @brief  Diskteki bir .bib dosyasını UTF-8 yol üzerinden okuyup yürütür.
 * @param  bib_path_utf8   Yürütülecek .bib dosyasının UTF-8 yolu (NULL olamaz).
 * @param  self_test_mode  0 = normal çalışma, 1 = otomatik doğrulama / etkileşimsiz kapanış modu.
 * @return Başarıda 0; dosya okuma, doğrulama veya yürütme hatasında sıfırdan farklı kod.
 */
BOOST_MAIN_API int32_t boostmain_run_bib_file(
    const char* bib_path_utf8,
    int32_t     self_test_mode);

/**
 * @brief  boostmain.dll sürüm dizesini döndürür.
 * @return Süreç boyunca geçerli, salt okunur UTF-8 sürüm dizesi (serbest bırakılmaz).
 */
BOOST_MAIN_API const char* boostmain_version(void);

BOOST_EXTERN_C_END
