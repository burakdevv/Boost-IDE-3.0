/**
 * @file    boost_bib_engine.h
 * @module  Boost.BibEngine (bib.dll, boostmainbib0.dll, bibcompiler.dll)
 * @purpose Boost Ara İkili (BIB v2) paketleme/doğrulama/yürütme motoru, Zero-Unit
 *          akış doğrulamalı önyükleyici (boostmainbib0.dll) ve tek giriş noktalı
 *          kaynak derleyici (bibcompiler.dll) için C-ABI sözleşmelerini tanımlar.
 *          Bağımlılıklar: <stddef.h>, <stdint.h>, boost_export.h.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>
#include "boost_export.h"

BOOST_EXTERN_C_BEGIN

/* ============================================================================
 * 1. bib.dll — BIB v2 Paketleme, Bütünlük Doğrulama ve Yürütme Motoru
 * ============================================================================
 */

/**
 * @brief  .bst kaynak kodu, isteğe bağlı .bsd tasarım verisi ve derlenmiş IR metnini
 *         CRC64 + SHA-256 bütünlük korumalı BIB v2 paketine yazar.
 * @param  bst_src      UTF-8 Boost kaynak kodu (.bst).
 * @param  bsd_src      İsteğe bağlı UTF-8 tasarım belgesi (.bsd; nullptr olabilir).
 * @param  ir_text      Derlenmiş UTF-8 IR metni.
 * @param  is_gui       1 ise GUI alt sistemi bayrağı, 0 ise konsol alt sistemi.
 * @param  out_bib_path Çıkış .bib dosya yolu (UTF-8).
 * @param  err_buf      Hata mesajı tamponu (nullptr olabilir).
 * @param  err_cap      Hata tamponu kapasitesi (bayt).
 * @return Başarıda 0, geçersiz parametre veya yazma hatasında negatif hata kodu.
 */
BOOST_BIB_API int32_t boost_bib_pack_v2(
    const char* bst_src,
    const char* bsd_src,
    const char* ir_text,
    int32_t is_gui,
    const char* out_bib_path,
    char* err_buf,
    size_t err_cap
);

/**
 * @brief  Bir .bib paketinin sihirli başlığını, sürümünü ve kriptografik bütünlüğünü
 *         doğrular ve insan-okunur özet metni üretir.
 * @param  bib_path    Doğrulanacak .bib dosya yolu (UTF-8).
 * @param  out_summary Doğrulama özetinin yazılacağı tampon (nullptr olabilir).
 * @param  summary_cap Özet tamponu kapasitesi (bayt).
 * @return Paket geçerliyse 0, bozuk veya okunamazsa negatif hata kodu.
 */
BOOST_BIB_API int32_t boost_bib_verify_file(
    const char* bib_path,
    char* out_summary,
    size_t summary_cap
);

/**
 * @brief  Doğrulanmış bir .bib paketini Boost çalışma zamanında yürütür.
 * @param  bib_path       Yürütülecek .bib dosya yolu (UTF-8).
 * @param  self_test_mode 1 ise pencere/etkileşim blokajı olmadan hızlı öz-test çalıştırır.
 * @return Başarıda 0, yürütme veya doğrulama hatasında negatif hata kodu.
 */
BOOST_BIB_API int32_t boost_bib_execute_file(
    const char* bib_path,
    int32_t self_test_mode
);

/**
 * @brief  bib.dll sürüm bilgisini döndürür (statik bellek, serbest bırakılmaz).
 */
BOOST_BIB_API const char* boost_bib_engine_version(void);

/* ============================================================================
 * 2. boostmainbib0.dll — Zero-Unit Doğrulama ve BIB Önyükleyici (Bootstrap)
 * ============================================================================
 */

/**
 * @brief  BCFMLZU/BIB Zero-Unit bit akışının (yalnızca geçerli 0/1 veya hizalı birim
 *         baytları) biçimsel bütünlüğünü doğrular.
 * @param  bits    Doğrulanacak Zero-Unit akış tamponu.
 * @param  bit_len Akış uzunluğu (bayt/birim sayısı).
 * @return Akış geçerliyse 1, geçersiz veya boşsa 0, argüman hatasında negatif kod.
 */
BOOST_MAINBIB0_API int32_t boost_bib0_verify_zero_unit_stream(
    const uint8_t* bits,
    size_t bit_len
);

/**
 * @brief  Disk üzerindeki .bib paketini Zero-Unit katmanından önyükleyip çalıştırır.
 * @param  bib_path       Önyüklenecek .bib dosya yolu (UTF-8).
 * @param  self_test_mode 1 ise etkileşimsiz öz-test kipinde çalıştırır.
 * @return Başarıda 0, önyükleme veya yürütme hatasında negatif hata kodu.
 */
BOOST_MAINBIB0_API int32_t boost_bib0_bootstrap_file(
    const char* bib_path,
    int32_t self_test_mode
);

/**
 * @brief  Bellekteki ham .bib paket tamponunu diske yazmadan doğrudan önyükler.
 * @param  bib_data       Bellekteki .bib paketi başlangıç adresi.
 * @param  bib_size       Paket boyutu (bayt).
 * @param  self_test_mode 1 ise etkileşimsiz öz-test kipinde çalıştırır.
 * @return Başarıda 0, geçersiz paket veya yürütme hatasında negatif hata kodu.
 */
BOOST_MAINBIB0_API int32_t boost_bib0_bootstrap_memory(
    const uint8_t* bib_data,
    size_t bib_size,
    int32_t self_test_mode
);

/**
 * @brief  boostmainbib0.dll sürüm bilgisini döndürür (statik bellek, serbest bırakılmaz).
 */
BOOST_MAINBIB0_API const char* boost_bib0_version(void);

/* ============================================================================
 * 3. bibcompiler.dll — Birleşik Kaynak Derleyici (BIB / EXE / DLL / BCFMLZU)
 * ============================================================================
 */

/**
 * @brief  .bst kaynak dosyasını (ve isteğe bağlı .bsd tasarımını) seçilen hedef kipte
 *         derleyip paketler.
 * @param  input_path      Giriş .bst kaynak dosya yolu (UTF-8).
 * @param  bsd_path_opt    İsteğe bağlı .bsd tasarım dosya yolu (nullptr olabilir).
 * @param  out_path        Hedef çıktı dosya veya dizin yolu (UTF-8).
 * @param  emit_mode       Çıktı kipi: 0 = BIB, 1 = EXE, 2 = DLL, 3 = BCFMLZU.
 * @param  is_gui          1 ise GUI alt sistemi, 0 ise konsol alt sistemi.
 * @param  runtime_bin_dir Boost çalışma zamanı DLL/LIB dizini (nullptr olabilir).
 * @param  out_log         Derleme günlüğünün yazılacağı tampon (nullptr olabilir).
 * @param  log_cap         Günlük tamponu kapasitesi (bayt).
 * @param  err_buf         Hata mesajı tamponu (nullptr olabilir).
 * @param  err_cap         Hata tamponu kapasitesi (bayt).
 * @return Başarıda 0, sözdizimi/derleme/paketleme hatasında negatif hata kodu.
 */
BOOST_BIBCOMP_API int32_t boost_bibcomp_compile_source(
    const char* input_path,
    const char* bsd_path_opt,
    const char* out_path,
    int32_t emit_mode,
    int32_t is_gui,
    const char* runtime_bin_dir,
    char* out_log,
    size_t log_cap,
    char* err_buf,
    size_t err_cap
);

/**
 * @brief  bibcompiler.dll sürüm bilgisini döndürür (statik bellek, serbest bırakılmaz).
 */
BOOST_BIBCOMP_API const char* boost_bibcomp_version(void);

BOOST_EXTERN_C_END
