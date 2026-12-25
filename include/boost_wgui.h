/**
 * @file    boost_wgui.h
 * @module  Boost.WGui (compiler-wgui.dll)
 * @purpose .bst (uygulama mantığı) ve .bsd (görsel arayüz tasarımı) kaynak dosyalarını
 *          tek bir yerel Windows GUI (Win32 / Direct2D / WGUI) C++20 uygulamasına
 *          birleştiren derleyici modülünün C-ABI sözleşmesini tanımlar.
 *          Bağımlılıklar: <stddef.h>, <stdint.h>, boost_export.h.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>
#include "boost_export.h"

BOOST_EXTERN_C_BEGIN

/**
 * @brief  Verilen .bst mantık ve .bsd arayüz kaynaklarını tek bir derlenebilir Windows GUI
 *         C++20 kaynak koduna dönüştürür.
 * @param  bst_source Null-sonlandırmalı UTF-8 .bst uygulama mantığı kaynağı (yalnızca arayüz
 *                    üretilecekse nullptr veya boş olabilir).
 * @param  bsd_source Null-sonlandırmalı UTF-8 .bsd görsel arayüz tanımı kaynağı (nullptr olamaz).
 * @param  out_cpp    Üretilen C++20 kaynak kodunun null-sonlandırmalı yazılacağı çıktı tamponu.
 * @param  cpp_cap    out_cpp tampon kapasitesi (bayt; '\0' dahil).
 * @param  err_buf    Hata durumunda açıklayıcı UTF-8 mesajın yazılacağı tampon (nullptr olabilir).
 * @param  err_cap    err_buf tampon kapasitesi (bayt; '\0' dahil).
 * @return Başarıda 0; geçersiz argüman, ayrıştırma, kod üretimi veya tampon yetersizliğinde
 *         negatif hata kodu.
 */
BOOST_WGUI_API int32_t boost_wgui_compile_app(
    const char* bst_source,
    const char* bsd_source,
    char* out_cpp,
    size_t cpp_cap,
    char* err_buf,
    size_t err_cap
);

/**
 * @brief  WGUI derleyici modülünün statik ömürlü sürüm metnini döndürür.
 * @return Null-sonlandırmalı sürüm dizesi (serbest bırakılmaz).
 */
BOOST_WGUI_API const char* boost_wgui_version(void);

BOOST_EXTERN_C_END
