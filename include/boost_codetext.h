/**
 * @file    boost_codetext.h
 * @module  Boost.CodeText (CodeText.dll, TR-tr.dll, EN-en.dll)
 * @purpose IDE kod düzenleyicisi için satır bazlı sözdizimi renklendirme (syntax
 *          highlighting), kod katlama (folding), otomatik tamamlama (autocomplete),
 *          seçim aralığı biçimlendirme ve Türkçe/İngilizce yerelleştirme (i18n)
 *          C-ABI arayüzlerini tanımlar.
 *          Bağımlılıklar: <stddef.h>, <stdint.h>, boost_export.h.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>
#include "boost_export.h"

BOOST_EXTERN_C_BEGIN

/**
 * @brief Kod düzenleyicisinde renklendirilen sözdizimi kategorileri.
 * @note  BOOST_SYN_COUNT her zaman son eleman olup renk tablosu dizilerinin boyutunu belirler.
 */
typedef enum BoostSyntaxCategory {
    BOOST_SYN_DEFAULT = 0,
    BOOST_SYN_COMMAND = 1,
    BOOST_SYN_FUNCTION = 2,
    BOOST_SYN_SPECIAL = 3,
    BOOST_SYN_ENVIRONMENT = 4,
    BOOST_SYN_STRING = 5,
    BOOST_SYN_NUMBER = 6,
    BOOST_SYN_COMMENT = 7,
    BOOST_SYN_UI_NODE = 8,
    BOOST_SYN_COUNT = 9
} BoostSyntaxCategory;

/**
 * @brief Bir kaynak kod satırındaki tek bir renklendirme aralığını (span) temsil eder.
 * @note  Sütun ofsetleri (start_col, length) UTF-8 bayt indeksindedir; sıcak çizim döngüsünde
 *        sıfır heap tahsisi ile dizi halinde doldurulur.
 */
typedef struct BoostSyntaxSpan {
    uint32_t start_col;
    uint32_t length;
    uint8_t category;
} BoostSyntaxSpan;

/**
 * @brief Kod düzenleyicisindeki metin seçim aralığı (satır ve sütun koordinatları).
 */
typedef struct BoostSelectionRange {
    uint32_t start_line;
    uint32_t start_col;
    uint32_t end_line;
    uint32_t end_col;
} BoostSelectionRange;

/* ============================================================================
 * 1. CodeText.dll — Sözdizimi Renklendirme, Katlama ve Tamamlama
 * ============================================================================ */

/**
 * @brief  Belirtilen sözdizimi kategorisinin aktif 0xRRGGBB tema rengini döndürür.
 * @param  category BoostSyntaxCategory değerlerinden biri (0 .. BOOST_SYN_COUNT - 1).
 * @return 24-bit paketli 0xRRGGBB renk değeri (geçersiz kategoride varsayılan metin rengi).
 */
BOOST_CODETEXT_API uint32_t boost_codetext_get_category_color(int32_t category);

/**
 * @brief  Belirtilen sözdizimi kategorisinin aktif 0xRRGGBB rengini günceller.
 * @param  category BoostSyntaxCategory değerlerinden biri.
 * @param  rgb_hex  Yeni 0xRRGGBB renk kodu (üst 8 bit maskelenir).
 */
BOOST_CODETEXT_API void boost_codetext_set_category_color(int32_t category, uint32_t rgb_hex);

/**
 * @brief  Sözdizimi kategorisinin insan okunur statik adını döndürür (serbest bırakılmaz).
 */
BOOST_CODETEXT_API const char* boost_codetext_category_name(int32_t category);

/**
 * @brief  Tek bir UTF-8 kaynak kod satırını dosya türüne göre renklendirme aralıklarına ayırır.
 * @param  line_utf8 Null-sonlandırmalı satır metni.
 * @param  file_type Dosya uzantısı/türü ("bst", "bsd", "bsa", "bscx" vb.).
 * @param  out_spans Aralıkların yazılacağı hedef dizi (nullptr geçilirse yalnızca sayım yapılır).
 * @param  max_spans Hedef dizinin eleman kapasitesi.
 * @param  out_count Yazılan (veya gereken) aralık sayısının döndürüleceği adres.
 * @return Başarıda 0, geçersiz argüman durumunda negatif hata kodu.
 */
BOOST_CODETEXT_API int32_t boost_codetext_tokenize_line(
    const char* line_utf8,
    const char* file_type,
    BoostSyntaxSpan* out_spans,
    size_t max_spans,
    size_t* out_count
);

/**
 * @brief  Satırın blok katlama (code folding) değişim yönünü hesaplar.
 * @param  line_utf8 İncelenecek UTF-8 kaynak satırı.
 * @return Blok açılışı için +1, blok kapanışı için -1, nötr satır için 0 döner.
 */
BOOST_CODETEXT_API int32_t boost_codetext_line_fold_level(const char* line_utf8);

/**
 * @brief  Verilen ön ek (prefix) ve dosya türü için virgülle ayrılmış (CSV) otomatik
 *         tamamlama önerileri üretir.
 * @param  prefix    Kullanıcının yazdığı sözcük ön eki (UTF-8).
 * @param  file_type Aktif dosya türü ("bst", "bsd", "bsa", "bscx").
 * @param  out_csv   Virgülle ayrılmış önerilerin yazılacağı tampon.
 * @param  cap       Tampon kapasitesi (bayt; '\0' dahil).
 * @return Bulunan öneri sayısı (>= 0); geçersiz argümanda negatif hata kodu.
 */
BOOST_CODETEXT_API int32_t boost_codetext_suggest(
    const char* prefix,
    const char* file_type,
    char* out_csv,
    size_t cap
);

/**
 * @brief  Seçim aralığını durum çubuğu için `Start:(r,c) End:(r,c)` biçiminde yazar.
 * @param  range   Biçimlendirilecek seçim koordinatları.
 * @param  out_buf Hedef UTF-8 metin tamponu.
 * @param  cap     Hedef tampon kapasitesi (bayt; '\0' dahil).
 */
BOOST_CODETEXT_API void boost_codetext_format_selection(
    BoostSelectionRange range,
    char* out_buf,
    size_t cap
);

/* ============================================================================
 * 2. TR-tr.dll & EN-en.dll — Türkçe ve İngilizce Yerelleştirme (i18n)
 * ============================================================================ */

/**
 * @brief  Verilen sözlük anahtarının Türkçe (TR-tr) karşılığını döndürür.
 * @param  key Anahtar adı (ör. "menu.file", "status.ready").
 * @return Statik UTF-8 çeviri metni (anahtar bulunamazsa anahtarın kendisi veya güvenli metin;
 *         serbest bırakılmaz).
 */
BOOST_I18N_TR_API const char* boost_i18n_tr_get(const char* key);

/**
 * @brief  Verilen sözlük anahtarının İngilizce (EN-en) karşılığını döndürür.
 * @param  key Anahtar adı (ör. "menu.file", "status.ready").
 * @return Statik UTF-8 çeviri metni (serbest bırakılmaz).
 */
BOOST_I18N_EN_API const char* boost_i18n_en_get(const char* key);

/* ============================================================================
 * 3. Çoklu Dil (6 Dil: TR, EN, ES, RU, DE, AF) Birleşik Yerelleştirme API'si
 * ============================================================================ */

/**
 * @brief Boost IDE ve BoostInstaller tarafından desteklenen 6 arayüz dili.
 */
typedef enum BoostUiLang {
    BOOST_LANG_TR = 0,
    BOOST_LANG_EN = 1,
    BOOST_LANG_ES = 2,
    BOOST_LANG_RU = 3,
    BOOST_LANG_DE = 4,
    BOOST_LANG_AF = 5,
    BOOST_LANG_COUNT = 6
} BoostUiLang;

/**
 * @brief  Aktif arayüz dilini atomik olarak değiştirir (geçersiz kimlikte değişmez).
 * @param  lang_id BoostUiLang değerlerinden biri (0 .. BOOST_LANG_COUNT - 1).
 */
BOOST_CODETEXT_API void boost_i18n_set_lang(int32_t lang_id);

/**
 * @brief  Aktif arayüz dil kimliğini döndürür.
 * @return Aktif BoostUiLang tamsayı değeri (varsayılan: BOOST_LANG_TR).
 */
BOOST_CODETEXT_API int32_t boost_i18n_get_lang(void);

/**
 * @brief  Belirtilen dil kimliğinin 2 harfli ISO kısa kodunu döndürür ("TR", "EN", "ES", "RU", "DE", "AF").
 */
BOOST_CODETEXT_API const char* boost_i18n_lang_code(int32_t lang_id);

/**
 * @brief  Belirtilen dil kimliğinin kendi dilindeki adını döndürür
 *         ("Türkçe", "English", "Español", "Русский", "Deutsch", "Afrikaans").
 */
BOOST_CODETEXT_API const char* boost_i18n_lang_label(int32_t lang_id);

/**
 * @brief  Verilen anahtarın aktif dildeki UTF-8 çevirisini döndürür.
 * @param  key Sözlük anahtarı (ör. "menu.file", "ext.title", "welcome.start").
 * @return Statik UTF-8 çeviri metni (anahtar bulunamazsa anahtarın kendisi; serbest bırakılmaz).
 */
BOOST_CODETEXT_API const char* boost_i18n_tr(const char* key);

BOOST_EXTERN_C_END
