/**
 * @file    boost_win_hybrid.h
 * @module  Boost.WinHybrid (boostwindowshybrid.dll)
 * @purpose Boost .bsd arayüz tanımlarını Windows üzerinde yerel hibrit pencere/widget
 *          motoruyla çalıştıran, olay geri çağrıları (event callback) ile animasyon ve
 *          metin güncelleme komutlarını saf C-ABI (extern "C") üzerinden sunan başlık.
 *          Bağımlılıklar: <stddef.h>, <stdint.h>, "boost_export.h".
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "boost_export.h"

BOOST_EXTERN_C_BEGIN

/**
 * @typedef BoostHybridEventDispatchFn
 * @brief   Arayüz widget olaylarını (ör. tıklama, değer değişimi) çağıran tarafa ileten
 *          C-ABI geri çağrı (callback) fonksiyon işaretçisi.
 * @param   widget_id   Olayı tetikleyen bileşenin UTF-8 kimliği.
 * @param   event_name  Tetiklenen olayın UTF-8 adı (ör. "click", "change").
 * @param   user_ctx    boost_hybrid_run_gui çağrısında iletilen opak kullanıcı bağlamı.
 */
typedef void (*BoostHybridEventDispatchFn)(
    const char* widget_id,
    const char* event_name,
    void*       user_ctx);

/**
 * @struct  BoostHybridAnimCmd
 * @brief   Bir widget üzerinde kuyruklanacak konum veya renk animasyon komutunu temsil eden
 *          sabit boyutlu POD veri yapısı.
 *          Sahiplik (ownership): Tamamen değer tipidir; kuyruğa kopyalanarak aktarılır.
 *          İş parçacığı güvenliği (thread-safety): Paylaşılan işaretçi içermez, kopyalaması güvenlidir.
 */
typedef struct BoostHybridAnimCmd {
  char     widget_id[64]; /* Hedef widget'ın UTF-8 kimliği (NUL sonlandırmalı) */
  int32_t  prop_kind;     /* Animasyon özellik türü (konum, renk vb. motor sabitleri) */
  int32_t  target_x;      /* Hedef X koordinatı (piksel) */
  int32_t  target_y;      /* Hedef Y koordinatı (piksel) */
  uint32_t target_rgb;    /* Hedef renk değeri (0x00RRGGBB) */
  int32_t  duration_ms;   /* Animasyon süresi (milisaniye; >= 0) */
} BoostHybridAnimCmd;

/**
 * @brief  Verilen .bsd kaynak tanımını ayrıştırıp Windows hibrit GUI penceresini oluşturur
 *         ve pencere kapanana kadar mesaj döngüsünü çalıştırır.
 * @param  bsd_source      UTF-8 .bsd arayüz tanım metni (NULL olamaz).
 * @param  on_event        Widget olayları için opsiyonel C-ABI geri çağrı (NULL olabilir).
 * @param  user_ctx        on_event çağrısına aynen iletilecek opak bağlam işaretçisi (NULL olabilir).
 * @param  self_test_mode  0 = etkileşimli GUI döngüsü, 1 = tek kare/kısa doğrulama sonrası temiz kapanış.
 * @return Başarıda 0; pencere oluşturma veya .bsd ayrıştırma hatasında sıfırdan farklı kod.
 */
BOOST_HYBRID_API int32_t boost_hybrid_run_gui(
    const char*                bsd_source,
    BoostHybridEventDispatchFn on_event,
    void*                      user_ctx,
    int32_t                    self_test_mode);

/**
 * @brief  Aktif hibrit GUI oturumundaki belirli bir widget için animasyon komutu kuyruğuna
 *         yeni bir geçiş ekler (UI thread dışından da güvenle çağrılabilir şekilde tasarlanır).
 * @param  widget_id    Hedef widget'ın UTF-8 kimliği (NULL ise işlem yapılmaz).
 * @param  prop_kind    Animasyon özellik türü kodu.
 * @param  target_x     Hedef X konumu (piksel).
 * @param  target_y     Hedef Y konumu (piksel).
 * @param  target_rgb   Hedef renk (0x00RRGGBB).
 * @param  duration_ms  Geçiş süresi (milisaniye; 0 anlık uygulama).
 */
BOOST_HYBRID_API void boost_hybrid_queue_anim(
    const char* widget_id,
    int32_t     prop_kind,
    int32_t     target_x,
    int32_t     target_y,
    uint32_t    target_rgb,
    int32_t     duration_ms);

/**
 * @brief  Aktif hibrit GUI oturumundaki belirli bir widget'ın görünen metnini günceller.
 * @param  widget_id  Hedef widget'ın UTF-8 kimliği (NULL ise işlem yapılmaz).
 * @param  text_utf8  Yeni UTF-8 metin içeriği (NULL ise boş metin kabul edilir).
 */
BOOST_HYBRID_API void boost_hybrid_set_widget_text(
    const char* widget_id,
    const char* text_utf8);

/**
 * @brief  boostwindowshybrid.dll sürüm dizesini döndürür.
 * @return Süreç boyunca geçerli, salt okunur UTF-8 sürüm dizesi (serbest bırakılmaz).
 */
BOOST_HYBRID_API const char* boost_hybrid_version(void);

BOOST_EXTERN_C_END
