/**
 * @file    boost_framework.h
 * @module  Boost.Framework (_frameworkboost.dll)
 * @purpose Derlenmiş Boost programlarının çalışma zamanında (runtime) kullandığı
 *          UTF-8 konsol yazdırma, dinamik string yönetimi, temel tip dönüşümleri,
 *          UI bileşen metin durumu (widget state) ve olay (event) köprüsünü C-ABI
 *          üzerinden dışa açar. Bağımlılıklar: <stddef.h>, <stdint.h>, boost_export.h.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>
#include "boost_export.h"

BOOST_EXTERN_C_BEGIN

/* ============================================================================
 * 1. Konsol ve Temel Çıktı (UTF-8 Güvenli)
 * ============================================================================ */

/**
 * @brief Windows konsol çıktı ve girdi kod sayfalarını UTF-8 (CP_UTF8) olarak ayarlar.
 */
BOOST_FRAMEWORK_API void boost_runtime_init_utf8(void);

/**
 * @brief UTF-8 metni satır sonu eklemeden standart çıktıya yazar.
 */
BOOST_FRAMEWORK_API void boost_print_str(const char* text);

/**
 * @brief UTF-8 metni satır sonu ('\n') ekleyerek standart çıktıya yazar.
 */
BOOST_FRAMEWORK_API void boost_println_str(const char* text);

/**
 * @brief 64-bit işaretli tam sayıyı satır sonu olmadan standart çıktıya yazar.
 */
BOOST_FRAMEWORK_API void boost_print_i64(int64_t value);

/**
 * @brief 64-bit işaretli tam sayıyı satır sonu ile standart çıktıya yazar.
 */
BOOST_FRAMEWORK_API void boost_println_i64(int64_t value);

/**
 * @brief 64-bit kayan noktalı sayıyı satır sonu olmadan standart çıktıya yazar.
 */
BOOST_FRAMEWORK_API void boost_print_f64(double value);

/**
 * @brief 64-bit kayan noktalı sayıyı satır sonu ile standart çıktıya yazar.
 */
BOOST_FRAMEWORK_API void boost_println_f64(double value);

/**
 * @brief Mantıksal değeri ("true"/"false") satır sonu olmadan standart çıktıya yazar.
 */
BOOST_FRAMEWORK_API void boost_print_bool(int32_t value);

/**
 * @brief Mantıksal değeri ("true"/"false") satır sonu ile standart çıktıya yazar.
 */
BOOST_FRAMEWORK_API void boost_println_bool(int32_t value);

/* ============================================================================
 * 2. Dinamik String Yönetimi ve Tip Dönüşümleri
 * ============================================================================ */

/**
 * @brief  Verilen C-string'in dinamik bir kopyasını üretir.
 * @note   Farklı CRT yığınları (heap) arasında bozulmayı önlemek için dönen işaretçi
 *         mutlaka boost_str_free() ile serbest bırakılmalıdır.
 */
BOOST_FRAMEWORK_API char* boost_str_copy(const char* src);

/**
 * @brief  İki C-string'i birleştirip yeni bir dinamik string döndürür.
 * @note   Dönen işaretçi mutlaka boost_str_free() ile serbest bırakılmalıdır.
 */
BOOST_FRAMEWORK_API char* boost_str_concat(const char* left, const char* right);

/**
 * @brief  Null-sonlandırmalı UTF-8 string'in bayt uzunluğunu güvenli biçimde döndürür.
 */
BOOST_FRAMEWORK_API size_t boost_str_len(const char* text);

/**
 * @brief  İki string'in içerik eşitliğini denetler (eşitse 1, değilse 0).
 */
BOOST_FRAMEWORK_API int32_t boost_str_eq(const char* left, const char* right);

/**
 * @brief  _frameworkboost.dll tarafından üretilmiş dinamik string belleğini serbest bırakır.
 */
BOOST_FRAMEWORK_API void boost_str_free(char* text);

/**
 * @brief  64-bit tam sayıyı dinamik UTF-8 string'e çevirir (boost_str_free ile kapatılır).
 */
BOOST_FRAMEWORK_API char* boost_i64_to_str(int64_t value);

/**
 * @brief  64-bit kayan noktalı sayıyı dinamik UTF-8 string'e çevirir (boost_str_free ile kapatılır).
 */
BOOST_FRAMEWORK_API char* boost_f64_to_str(double value);

/**
 * @brief  Mantıksal değeri ("true"/"false") dinamik string'e çevirir (boost_str_free ile kapatılır).
 */
BOOST_FRAMEWORK_API char* boost_bool_to_str(int32_t value);

/**
 * @brief  Henüz serbest bırakılmamış aktif framework string sayısını döndürür (sızıntı testi için).
 */
BOOST_FRAMEWORK_API uint64_t boost_framework_active_strings(void);

/* ============================================================================
 * 3. Çalışma Zamanı UI Metin Durumu ve Olay (Event) Kayıt Köprüsü
 * ============================================================================ */

/**
 * @brief UI olay (event) geri çağırım (callback) fonksiyon işaretçisi.
 * @note  C-ABI sınırından std::function veya yakalamalı lambda geçirilmediği için
 *        parametresiz saf fonksiyon işaretçisi kullanılır.
 */
typedef void (*BoostEventCallback)(void);

/**
 * @brief  Belirtilen UI bileşen kimliğine (widget_id) UTF-8 metin değeri atar veya günceller.
 * @param  widget_id Bileşenin benzersiz UTF-8 kimliği (nullptr/boş olamaz).
 * @param  text      Atanacak UTF-8 metin (nullptr ise boş string "" olarak kaydedilir).
 * @return Başarıda 0, geçersiz argüman veya bellek hatasında negatif hata kodu.
 */
BOOST_FRAMEWORK_API int32_t boost_runtime_set_ui_text(const char* widget_id, const char* text);

/**
 * @brief  Belirtilen UI bileşeninin kayıtlı UTF-8 metin değerini çıkış tamponuna kopyalar.
 * @param  widget_id Sorgulanacak bileşen kimliği.
 * @param  out_buf   Null-sonlandırmalı UTF-8 sonucun yazılacağı hedef tampon.
 * @param  out_cap   Hedef tampon kapasitesi (bayt; '\0' dahil).
 * @return Başarıda 0; geçersiz argümanda -1, bileşen bulunamazsa -2, tampon küçükse -3 döner.
 */
BOOST_FRAMEWORK_API int32_t boost_runtime_get_ui_text(
    const char* widget_id,
    char* out_buf,
    size_t out_cap
);

/**
 * @brief  Bir UI bileşeni ve olay adı ("click", "change" vb.) için geri çağırım kaydeder.
 * @param  widget_id  Hedef bileşen kimliği.
 * @param  event_name Olay adı (UTF-8, null-sonlandırmalı).
 * @param  cb         Olay tetiklendiğinde çağrılacak fonksiyon işaretçisi (nullptr olamaz).
 * @return Başarıda 0, geçersiz argüman veya kayıt hatasında negatif hata kodu.
 */
BOOST_FRAMEWORK_API int32_t boost_runtime_register_event(
    const char* widget_id,
    const char* event_name,
    BoostEventCallback cb
);

/**
 * @brief  Belirtilen bileşen ve olay adına kayıtlı geri çağırımları sırayla tetikler.
 * @param  widget_id  Hedef bileşen kimliği.
 * @param  event_name Tetiklenecek olay adı.
 * @return Tetiklenen geri çağırım sayısı (>= 1 kayıt çalıştıysa, kayıt yoksa 0);
 *         geçersiz argümanda negatif hata kodu döner.
 */
BOOST_FRAMEWORK_API int32_t boost_runtime_trigger_event(
    const char* widget_id,
    const char* event_name
);

/**
 * @brief  Çalışma zamanındaki tüm kayıtlı olay dinleyicilerini ve UI metin durumlarını temizler.
 * @note   Süreç kapanışında veya yeni .bsd/.bscx sahne yüklenmeden önce hayalet olay (stale event)
 *         kalmasını engellemek için çağrılır.
 */
BOOST_FRAMEWORK_API void boost_runtime_clear_events(void);

/* ============================================================================
 * 4. Zaman Ölçümü ve Animasyon Yardımcıları
 * ============================================================================ */

/**
 * @brief  Çağıran iş parçacığını (thread) belirtilen milisaniye kadar uyutur.
 * @param  ms Bekleme süresi (milisaniye). Sıfır veya negatif değerlerde beklemeden döner.
 * @note   UI ana iş parçacığında (main thread) uzun süreler için çağrılmamalıdır;
 *         animasyon zamanlaması ve arka plan işleri içindir.
 */
BOOST_FRAMEWORK_API void boost_runtime_sleep_ms(int64_t ms);

/**
 * @brief  Monotonik yüksek çözünürlüklü saatten milisaniye cinsinden zaman damgası döndürür.
 * @return Sistem saati geri alınsa dahi azalmayan (monotonic) milisaniye değeri.
 * @note   Kare süresi (frame delta) ve animasyon zaman çizelgesi hesabı için
 *         QueryPerformanceCounter / steady_clock tabanlıdır.
 */
BOOST_FRAMEWORK_API int64_t boost_runtime_time_ms(void);

/* ============================================================================
 * 5. Sözlük (Dictionary / Map) C-ABI Arayüzü
 * ============================================================================ */

/**
 * @brief  Opak Boost sözlük (anahtar-değer eşleme) tutamacı (opaque handle).
 * @note   Sahiplik: boost_dict_create() ile oluşturulan her tutamaç mutlaka
 *         boost_dict_destroy() ile serbest bırakılmalıdır. Harici eşzamanlama
 *         (thread-safety) aksi belirtilmedikçe çağıranın sorumluluğundadır.
 */
typedef struct BoostDict BoostDict;
typedef BoostDict* BoostDictHandle;

/**
 * @brief  Yeni ve boş bir UTF-8 anahtar-değer sözlüğü oluşturur.
 * @return Geçerli BoostDictHandle; bellek yetersizliğinde nullptr döner.
 */
BOOST_FRAMEWORK_API BoostDictHandle boost_dict_create(void);

/**
 * @brief  Sözlüğü ve barındırdığı tüm anahtar/değer kopyalarını deterministik olarak serbest bırakır.
 * @param  dict Serbest bırakılacak sözlük tutamacı (nullptr geçilirse güvenli biçimde yoksayılır).
 */
BOOST_FRAMEWORK_API void boost_dict_destroy(BoostDictHandle dict);

/**
 * @brief  Sözlüğe UTF-8 anahtar-değer çifti ekler veya mevcut anahtarın değerini günceller.
 * @param  dict  Hedef sözlük tutamacı (nullptr olamaz).
 * @param  key   Null-sonlandırmalı UTF-8 anahtar (nullptr olamaz).
 * @param  value Null-sonlandırmalı UTF-8 değer (nullptr ise boş string "" olarak saklanır).
 * @return Başarıda 0, geçersiz argüman veya bellek hatasında negatif hata kodu.
 */
BOOST_FRAMEWORK_API int32_t boost_dict_set(
    BoostDictHandle dict,
    const char* key,
    const char* value
);

/**
 * @brief  Belirtilen anahtara karşılık gelen UTF-8 değerin salt-okunur adresini döndürür.
 * @param  dict Hedef sözlük tutamacı.
 * @param  key  Sorgulanacak UTF-8 anahtar.
 * @return Anahtar varsa sözlük içinde tutulan null-sonlandırmalı C-string; yoksa veya
 *         argüman geçersizse nullptr.
 * @note   Dönen işaretçinin ömrü sözlüğün bir sonraki değiştirme/silme/yok etme işlemine
 *         kadardır; çağıran tarafından serbest bırakılmaz.
 */
BOOST_FRAMEWORK_API const char* boost_dict_get(
    BoostDictHandle dict,
    const char* key
);

/**
 * @brief  Belirtilen anahtarın sözlükte bulunup bulunmadığını denetler.
 * @param  dict Hedef sözlük tutamacı.
 * @param  key  Sorgulanacak UTF-8 anahtar.
 * @return Anahtar mevcutsa 1, değilse veya argüman geçersizse 0.
 */
BOOST_FRAMEWORK_API int32_t boost_dict_has(
    BoostDictHandle dict,
    const char* key
);

/**
 * @brief  Belirtilen anahtarı ve ilişkili değerini sözlükten kaldırır.
 * @param  dict Hedef sözlük tutamacı.
 * @param  key  Silinecek UTF-8 anahtar.
 * @return Anahtar bulunup silindiyse 1, bulunamadıysa 0, geçersiz argümanda negatif hata kodu.
 */
BOOST_FRAMEWORK_API int32_t boost_dict_remove(
    BoostDictHandle dict,
    const char* key
);

/**
 * @brief  Sözlükteki toplam anahtar-değer çifti sayısını döndürür.
 * @param  dict Hedef sözlük tutamacı (nullptr ise 0 döner).
 * @return Kayıtlı öğe sayısı.
 */
BOOST_FRAMEWORK_API size_t boost_dict_count(BoostDictHandle dict);

/**
 * @brief  Sözlükteki anahtarlara indeks üzerinden (0 .. boost_dict_count(dict) - 1) erişir.
 * @param  dict  Hedef sözlük tutamacı.
 * @param  index Sıfır tabanlı anahtar indeksi.
 * @return Geçerli indekste salt-okunur UTF-8 anahtar işaretçisi; sınır dışı veya geçersiz
 *         tutamaçta nullptr.
 * @note   Dönen işaretçi sözlük değiştirilmedikçe geçerlidir ve serbest bırakılmaz.
 */
BOOST_FRAMEWORK_API const char* boost_dict_key_at(
    BoostDictHandle dict,
    size_t index
);

/**
 * @brief  Henüz boost_dict_destroy() ile kapatılmamış aktif sözlük sayısını döndürür.
 * @return Süreç genelindeki canlı BoostDict örneği sayısı (sızıntı doğrulama testleri için).
 */
BOOST_FRAMEWORK_API uint64_t boost_dict_active_count(void);

BOOST_EXTERN_C_END
