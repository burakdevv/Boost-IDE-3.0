/**
 * @file    boost_compiler.h
 * @module  Boost.Compiler (Compiler.dll)
 * @purpose .bst (mantık), .bsd (arayüz tasarımı), .bsa (uygulama/bağlama) ve .bscx
 *          (bileşik ekran/betik) kaynak kodlarını C++20 veya Boost IR biçimine derleyen,
 *          ayrıca IDE gezgini için sembol çıkarımı sağlayan C-ABI başlık dosyasıdır.
 *          Bağımlılıklar: <stddef.h>, <stdint.h>, boost_export.h.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>
#include "boost_export.h"

BOOST_EXTERN_C_BEGIN

/**
 * @brief Derleme, IR üretimi ve sembol çıkarımı işlemlerinin sabit boyutlu hata kodları.
 * @note  Mevcut sayısal değerler ABI geriye dönük uyumluluğu için korunur.
 */
typedef enum BoostCompileResult {
    BOOST_COMPILE_OK = 0,
    BOOST_COMPILE_ERR_NULL_ARG = -1,
    BOOST_COMPILE_ERR_UNSUPPORTED_TYPE = -2,
    BOOST_COMPILE_ERR_INVALID_UTF8 = -3,
    BOOST_COMPILE_ERR_LEXER = -4,
    BOOST_COMPILE_ERR_PARSER = -5,
    BOOST_COMPILE_ERR_TRANSPILER = -6,
    BOOST_COMPILE_ERR_BUFFER_TOO_SMALL = -7,
    BOOST_COMPILE_ERR_INTERNAL = -8
} BoostCompileResult;

/**
 * @brief IDE anahat (outline) paneli ve hızlı gezinme için çıkarılan sabit boyutlu sembol kaydı.
 * @note  DLL sınırında heap tahsisini önlemek için sabit uzunluklu C karakter dizileri kullanılır;
 *        tüm metin alanları daima '\0' ile sonlandırılır.
 */
typedef struct BoostSymbolInfo {
    char kind[32];
    char name[64];
    uint32_t line;
} BoostSymbolInfo;

/**
 * @brief  Boost (.bst, .bsd, .bsa veya .bscx) kaynak kodunu Lexer -> Arena AST Parser ->
 *         C++20 Transpiler hattından geçirerek derlenebilir C++20 koduna çevirir.
 * @param  source      Null-sonlandırmalı UTF-8 kaynak metin.
 * @param  file_type   Dosya türü ("bst", "bsd", "bsa", "bscx" veya noktalı biçimleri).
 * @param  out_buffer  Üretilen C++20 kodunun yazılacağı çıktı tamponu.
 * @param  buffer_size Çıktı tamponu boyutu (bayt; '\0' dahil).
 * @param  err_buffer  Hata durumunda açıklayıcı mesajın yazılacağı tampon (nullptr olabilir).
 * @param  err_size    Hata tamponu boyutu (bayt).
 * @return BOOST_COMPILE_OK (0) veya negatif BoostCompileResult hata kodu.
 */
BOOST_COMPILER_API int32_t boost_compile_to_cpp(
    const char* source,
    const char* file_type,
    char* out_buffer,
    size_t buffer_size,
    char* err_buffer,
    size_t err_size
);

/**
 * @brief  Derleyici çekirdeğinin statik sürüm metnini döndürür (serbest bırakılmaz).
 */
BOOST_COMPILER_API const char* boost_compiler_version(void);

/**
 * @brief  Verilen Boost kaynağından fonksiyon, sınıf, bileşen (widget) ve olay sembollerini çıkarır.
 * @param  source      Null-sonlandırmalı UTF-8 kaynak metin.
 * @param  file_type   Dosya türü ("bst", "bsd", "bsa", "bscx" veya noktalı biçimleri).
 * @param  out_symbols Çıkarılan sembollerin yazılacağı dizi (nullptr geçilirse yalnızca sayım yapılır).
 * @param  max_symbols out_symbols dizisinin eleman kapasitesi.
 * @param  out_count   Yazılan (veya bulunan toplam) sembol sayısının döndürüleceği adres.
 * @return BOOST_COMPILE_OK (0) veya negatif BoostCompileResult hata kodu.
 */
BOOST_COMPILER_API int32_t boost_extract_symbols(
    const char* source,
    const char* file_type,
    BoostSymbolInfo* out_symbols,
    size_t max_symbols,
    size_t* out_count
);

/**
 * @brief  Boost kaynağını BCFMLZU paketleyicisi ve analiz araçları tarafından tüketilen
 *         ara gösterim (Intermediate Representation — IR) metnine derler.
 * @param  source     Null-sonlandırmalı UTF-8 kaynak metin.
 * @param  file_type  Dosya türü ("bst", "bsd", "bsa", "bscx" veya noktalı biçimleri).
 * @param  out_ir     Üretilen IR metninin yazılacağı çıkış tamponu.
 * @param  ir_size    Çıkış tamponu boyutu (bayt; '\0' dahil).
 * @param  err_buffer Hata durumunda açıklayıcı mesajın yazılacağı tampon (nullptr olabilir).
 * @param  err_size   Hata tamponu boyutu (bayt).
 * @return BOOST_COMPILE_OK (0) veya negatif BoostCompileResult hata kodu.
 */
BOOST_COMPILER_API int32_t boost_compile_to_ir(
    const char* source,
    const char* file_type,
    char* out_ir,
    size_t ir_size,
    char* err_buffer,
    size_t err_size
);

BOOST_EXTERN_C_END
