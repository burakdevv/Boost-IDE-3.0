/**
 * @file    boost_designer.h
 * @module  Boost.Designer (Designer.dll)
 * @purpose .bsd görsel arayüz dosyaları için etkileşimli belge modeli (DOM),
 *          8 tutamaçlı boyutlandırma, 4px/8px ızgaraya yapışma (snap-to-grid),
 *          isabet testi (hit-test), geri al/yinele (undo/redo) geçmişi ve .bsd
 *          içe/dışa aktarım C-ABI arayüzünü tanımlar.
 *          Bağımlılıklar: <stddef.h>, <stdint.h>, boost_export.h.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>
#include "boost_export.h"

BOOST_EXTERN_C_BEGIN

/**
 * @brief Opak (opaque) görsel tasarımcı belge tutamacı.
 * @note  Sahiplik (ownership): boost_designer_create() ile üretilir,
 *        boost_designer_destroy() ile tüm bileşen ve geri alma geçmişi kapatılır.
 */
typedef struct BoostDesignerDoc BoostDesignerDoc;
typedef BoostDesignerDoc* BoostDesignerHandle;

/**
 * @brief Görsel tasarımcıda eklenebilir temel .bsd arayüz bileşeni türleri.
 */
typedef enum BoostWidgetKind {
    BOOST_WIDGET_PANEL = 0,
    BOOST_WIDGET_BUTTON = 1,
    BOOST_WIDGET_LABEL = 2,
    BOOST_WIDGET_INPUT = 3,
    BOOST_WIDGET_BOX = 4
} BoostWidgetKind;

/**
 * @brief Tek bir tasarımcı bileşeninin (widget) DLL sınırından aktarılan düz (POD) veri kaydı.
 * @note  fill_rgb ve text_rgb 0xRRGGBB biçimindedir; name, text ve dock daima '\0' ile biter.
 */
typedef struct BoostDesignerWidget {
    uint32_t id;
    int32_t kind;
    char name[64];
    char text[128];
    int32_t x;
    int32_t y;
    int32_t w;
    int32_t h;
    uint32_t fill_rgb;
    uint32_t text_rgb;
    int32_t radius;
    int32_t font_size;
    char dock[16];
} BoostDesignerWidget;

/**
 * @brief  Varsayılan ekran meta verisiyle boş bir tasarımcı belgesi oluşturur.
 * @return Geçerli belge tutamacı; bellek yetersizliğinde nullptr.
 */
BOOST_DESIGNER_API BoostDesignerHandle boost_designer_create(void);

/**
 * @brief  Tasarımcı belgesini ve tüm undo/redo yığınlarını deterministik yok eder.
 * @param  doc Yok edilecek belge tutamacı (nullptr güvenle yok sayılır).
 */
BOOST_DESIGNER_API void boost_designer_destroy(BoostDesignerHandle doc);

/**
 * @brief  Verilen UTF-8 .bsd kaynak metnini ayrıştırıp tasarımcı belgesine yükler.
 * @param  doc        Hedef tasarımcı belgesi.
 * @param  bsd_source Null-sonlandırmalı .bsd kaynak metni.
 * @return Başarıda 0, geçersiz argüman veya sözdizimi hatasında negatif hata kodu.
 */
BOOST_DESIGNER_API int32_t boost_designer_load_bsd(
    BoostDesignerHandle doc,
    const char* bsd_source
);

/**
 * @brief  Tasarımcı belgesindeki mevcut bileşen ağacını temiz .bsd kaynak metnine dönüştürür.
 * @param  doc     Kaynak belge tutamacı.
 * @param  out_buf Üretilen .bsd kodunun yazılacağı tampon.
 * @param  cap     Çıkış tamponu kapasitesi (bayt; '\0' dahil).
 * @return Başarıda 0, tampon yetersiz veya argüman hatasında negatif hata kodu.
 */
BOOST_DESIGNER_API int32_t boost_designer_export_bsd(
    BoostDesignerHandle doc,
    char* out_buf,
    size_t cap
);

/**
 * @brief  Belgeye yeni bir bileşen ekler ve benzersiz kimliğini döndürür.
 * @param  doc  Hedef belge.
 * @param  kind Bileşen türü (BoostWidgetKind değerlerinden biri).
 * @param  name Bileşen tanımlayıcı adı (nullptr ise otomatik ad üretilir).
 * @param  x    Sol üst X konumu (piksel).
 * @param  y    Sol üst Y konumu (piksel).
 * @param  w    Genişlik (piksel, > 0).
 * @param  h    Yükseklik (piksel, > 0).
 * @return Yeni bileşenin sıfırdan büyük benzersiz kimliği (id); hatada 0 döner.
 */
BOOST_DESIGNER_API uint32_t boost_designer_add_widget(
    BoostDesignerHandle doc,
    int32_t kind,
    const char* name,
    int32_t x,
    int32_t y,
    int32_t w,
    int32_t h
);

/**
 * @brief  Kimliği verilen bileşeni belgeden kaldırır ve geri alma (undo) kaydı ekler.
 * @return Başarıda 0, bileşen bulunamazsa veya argüman geçersizse negatif hata kodu.
 */
BOOST_DESIGNER_API int32_t boost_designer_remove_widget(
    BoostDesignerHandle doc,
    uint32_t id
);

/**
 * @brief  Kimliği verilen bileşeni hafif kaydırılmış konumda kopyalar (duplicate).
 * @return Yeni kopya bileşenin kimliği (> 0); kaynak bulunamazsa veya hatada 0.
 */
BOOST_DESIGNER_API uint32_t boost_designer_duplicate_widget(
    BoostDesignerHandle doc,
    uint32_t id
);

/**
 * @brief  Bileşeni (dx, dy) kadar taşır; snap_grid > 1 ise ızgaraya (ör. 4px/8px) hizalar.
 * @param  doc       Hedef belge.
 * @param  id        Taşınacak bileşen kimliği.
 * @param  dx        Yatay yer değiştirme (piksel).
 * @param  dy        Dikey yer değiştirme (piksel).
 * @param  snap_grid Izgara adımı (piksel; 0 veya 1 ise serbest taşıma).
 * @return Başarıda 0, hata durumunda negatif kod.
 */
BOOST_DESIGNER_API int32_t boost_designer_move_widget(
    BoostDesignerHandle doc,
    uint32_t id,
    int32_t dx,
    int32_t dy,
    int32_t snap_grid
);

/**
 * @brief  Bileşeni 8 köşe/kenar tutamacından biri üzerinden yeniden boyutlandırır.
 * @param  doc          Hedef belge.
 * @param  id           Hedef bileşen kimliği.
 * @param  handle_index 0..7 arası tutamaç indeksi (0:Sol-Üst, 1:Üst, 2:Sağ-Üst, 3:Sağ,
 *                      4:Sağ-Alt, 5:Alt, 6:Sol-Alt, 7:Sol).
 * @param  dx           Yatay fare farkı (piksel).
 * @param  dy           Dikey fare farkı (piksel).
 * @param  snap_grid    Izgara adımı (piksel; 0 veya 1 ise serbest boyutlandırma).
 * @return Başarıda 0, geçersiz indeks/kimlik durumunda negatif kod.
 */
BOOST_DESIGNER_API int32_t boost_designer_resize_widget(
    BoostDesignerHandle doc,
    uint32_t id,
    int32_t handle_index,
    int32_t dx,
    int32_t dy,
    int32_t snap_grid
);

/**
 * @brief  Özellik denetçisinden (inspector) gelen güncel bileşen özelliklerini belgeye işler.
 * @param  doc    Hedef belge.
 * @param  widget Güncellenecek bileşenin yeni değerlerini taşıyan yapı (widget->id eşleştirilir).
 * @return Başarıda 0, bulunamazsa veya geçersiz argümanda negatif kod.
 */
BOOST_DESIGNER_API int32_t boost_designer_update_widget(
    BoostDesignerHandle doc,
    const BoostDesignerWidget* widget
);

/**
 * @brief  Tuval üzerindeki (px, py) noktasına denk gelen en üstteki bileşeni ve tutamacı bulur.
 * @param  doc              Hedef belge.
 * @param  px               Tuval X koordinatı (piksel).
 * @param  py               Tuval Y koordinatı (piksel).
 * @param  out_widget_id    İsabet eden bileşen kimliği (isabet yoksa 0 yazılır).
 * @param  out_handle_index Tutamaç isabet ettiyse 0..7, gövde isabetiyse -1 yazılır.
 * @return Bir bileşen veya tutamaç isabet ettiyse 1, boş alansa 0, geçersiz belgede negatif kod.
 */
BOOST_DESIGNER_API int32_t boost_designer_hit_test(
    BoostDesignerHandle doc,
    int32_t px,
    int32_t py,
    uint32_t* out_widget_id,
    int32_t* out_handle_index
);

/**
 * @brief  Belgedeki toplam bileşen sayısını döndürür (geçersiz tutamaçta 0).
 */
BOOST_DESIGNER_API size_t boost_designer_widget_count(BoostDesignerHandle doc);

/**
 * @brief  Sıra indeksine (0 .. widget_count - 1) göre bileşen kopyasını döndürür.
 * @param  doc        Hedef belge.
 * @param  index      Sıfır tabanlı bileşen indeksi.
 * @param  out_widget Çıktının yazılacağı yapı (nullptr olamaz).
 * @return Başarıda 0, aralık dışı veya geçersiz argümanda negatif kod.
 */
BOOST_DESIGNER_API int32_t boost_designer_get_widget(
    BoostDesignerHandle doc,
    size_t index,
    BoostDesignerWidget* out_widget
);

/**
 * @brief  Son düzenleme işlemini geri alır (undo).
 * @return Geri alma uygulandıysa 1, geçmiş boşsa 0, geçersiz belgede negatif kod.
 */
BOOST_DESIGNER_API int32_t boost_designer_undo(BoostDesignerHandle doc);

/**
 * @brief  Geri alınmış son işlemi yeniden uygular (redo).
 * @return Yineleme uygulandıysa 1, yığın boşsa 0, geçersiz belgede negatif kod.
 */
BOOST_DESIGNER_API int32_t boost_designer_redo(BoostDesignerHandle doc);

/**
 * @brief  Tasarımcı ekranının üst meta verilerini (ad, başlık, tuval boyutu ve tema rengi) okur.
 * @param  doc           Hedef belge.
 * @param  out_name      Ekran adının yazılacağı tampon (nullptr olabilir).
 * @param  name_cap      out_name kapasitesi (bayt).
 * @param  out_header    Pencere başlığı metninin yazılacağı tampon (nullptr olabilir).
 * @param  header_cap    out_header kapasitesi (bayt).
 * @param  out_w         Tuval genişliği (piksel; nullptr olabilir).
 * @param  out_h         Tuval yüksekliği (piksel; nullptr olabilir).
 * @param  out_theme_rgb Ekran arka plan tema rengi (0xRRGGBB; nullptr olabilir).
 * @return Başarıda 0, geçersiz belge durumunda negatif kod.
 */
BOOST_DESIGNER_API int32_t boost_designer_get_screen_meta(
    BoostDesignerHandle doc,
    char* out_name,
    size_t name_cap,
    char* out_header,
    size_t header_cap,
    int32_t* out_w,
    int32_t* out_h,
    uint32_t* out_theme_rgb
);

BOOST_EXTERN_C_END
