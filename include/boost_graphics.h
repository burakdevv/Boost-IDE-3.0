/**
 * @file    boost_graphics.h
 * @module  Boost.Graphics (WindowsBoost.dll, LowWindows10.dll, LowWindows11.dll,
 *          shader.dll, _d3dcompiler-gpu-cpu-boost-native32.dll, 64.dll, 32.dll, 86.dll)
 * @purpose Donanım hızlandırmalı Direct3D 11 GPU ve AVX2/CPU yazılım geri dönüşlü
 *          (fallback) 2B çizim yüzeyi, Windows 10/11 DPI/pencere çerçevesi, HLSL shader
 *          derleme ve işlemci/mimari sorgulama C-ABI arayüzlerini tanımlar.
 *          Not: Başlık dosyasında <windows.h> dahil edilmez; HWND/HDC işaretçileri
 *          ABI yalıtımı için void* olarak taşınır.
 *          Bağımlılıklar: <stddef.h>, <stdint.h>, boost_export.h.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>
#include "boost_export.h"

BOOST_EXTERN_C_BEGIN

/**
 * @brief Opak (opaque) 2B/GPU çizim yüzeyi tutamacı.
 * @note  Sahiplik (ownership): boost_surface_create() ile oluşturulur,
 *        boost_surface_destroy() ile GPU/CPU kaynakları deterministik kapatılır.
 */
typedef struct BoostSurface BoostSurface;
typedef BoostSurface* BoostSurfaceHandle;

/**
 * @brief 8-bit kanal başına RGBA renk değeri (0..255).
 */
typedef struct BoostColor {
    uint8_t r;
    uint8_t g;
    uint8_t b;
    uint8_t a;
} BoostColor;

/**
 * @brief Piksel koordinatlı eksen hizalı dikdörtgen (x, y sol-üst; w, h boyut).
 */
typedef struct BoostRect {
    int32_t x;
    int32_t y;
    int32_t w;
    int32_t h;
} BoostRect;

/**
 * @brief Çizim arka ucu (render backend) seçim ve raporlama kimlikleri.
 * @note  AMD Radeon RX 580 üzerinde CUDA bağımlılığı olmadan D3D11 veya CPU yazılım
 *        arka ucu arasında otomatik geçiş yapılır.
 */
typedef enum BoostRenderBackend {
    BOOST_BACKEND_AUTO = 0,
    BOOST_BACKEND_D3D11_GPU = 1,
    BOOST_BACKEND_CPU_SOFTWARE = 2
} BoostRenderBackend;

/* ============================================================================
 * 1. WindowsBoost.dll — 2B Çizim Yüzeyi (D3D11 GPU + CPU Yazılım Geri Dönüşü)
 * ============================================================================ */

/**
 * @brief  Verilen pencere (HWND) veya başsız (headless) bağlam için çizim yüzeyi oluşturur.
 * @param  hwnd              Hedef Win32 HWND (başsız/offscreen testlerde nullptr olabilir).
 * @param  width             Başlangıç genişliği (piksel, > 0).
 * @param  height            Başlangıç yüksekliği (piksel, > 0).
 * @param  preferred_backend İstenen arka uç (BoostRenderBackend değerlerinden biri).
 * @return Geçerli yüzey tutamacı; tahsis veya geçersiz boyut hatasında nullptr.
 */
BOOST_WINDOWS_API BoostSurfaceHandle boost_surface_create(
    void* hwnd,
    int32_t width,
    int32_t height,
    int32_t preferred_backend
);

/**
 * @brief  Yüzeyi ve bağlı D3D11/GDI/piksel tampon kaynaklarını deterministik yok eder.
 * @param  surface Yok edilecek yüzey (nullptr güvenle yok sayılır).
 */
BOOST_WINDOWS_API void boost_surface_destroy(BoostSurfaceHandle surface);

/**
 * @brief  Yüzey piksel tamponunu ve varsa D3D11 takas zincirini (swap chain) yeniden boyutlandırır.
 * @param  surface Hedef yüzey.
 * @param  width   Yeni genişlik (piksel, > 0).
 * @param  height  Yeni yüksekliği (piksel, > 0).
 * @return Başarıda 0, geçersiz yüzey/boyut veya bellek hatasında negatif hata kodu.
 */
BOOST_WINDOWS_API int32_t boost_surface_resize(
    BoostSurfaceHandle surface,
    int32_t width,
    int32_t height
);

/**
 * @brief  Yüzeyin fiilen kullandığı aktif arka ucu (BOOST_BACKEND_D3D11_GPU / CPU_SOFTWARE) döndürür.
 */
BOOST_WINDOWS_API int32_t boost_surface_active_backend(BoostSurfaceHandle surface);

/**
 * @brief  Tüm yüzeyi belirtilen RGBA rengiyle doldurarak temizler.
 */
BOOST_WINDOWS_API void boost_surface_clear(BoostSurfaceHandle surface, BoostColor color);

/**
 * @brief  Belirtilen dikdörtgen alanı alfa karıştırmalı (alpha blending) olarak doldurur.
 */
BOOST_WINDOWS_API void boost_surface_fill_rect(
    BoostSurfaceHandle surface,
    BoostRect rect,
    BoostColor color
);

/**
 * @brief  Yuvarlatılmış köşeli (rounded) dikdörtgeni yumuşatılmış kenarlarla doldurur.
 * @param  surface Hedef yüzey.
 * @param  rect    Dikdörtgen sınırları (piksel).
 * @param  radius  Köşe yarıçapı (piksel, >= 0).
 * @param  color   Dolgu rengi (RGBA).
 */
BOOST_WINDOWS_API void boost_surface_fill_round_rect(
    BoostSurfaceHandle surface,
    BoostRect rect,
    int32_t radius,
    BoostColor color
);

/**
 * @brief  Dikdörtgen çevresine belirtilen piksel kalınlığında kenarlık (stroke) çizer.
 */
BOOST_WINDOWS_API void boost_surface_draw_rect_outline(
    BoostSurfaceHandle surface,
    BoostRect rect,
    int32_t thickness,
    BoostColor color
);

/**
 * @brief  İki piksel noktası arasında (x1, y1) -> (x2, y2) doğrudan çizgi çizer.
 */
BOOST_WINDOWS_API void boost_surface_draw_line(
    BoostSurfaceHandle surface,
    int32_t x1,
    int32_t y1,
    int32_t x2,
    int32_t y2,
    BoostColor color
);

/**
 * @brief  IDE renk seçicisi için HSV renk çarkını (color wheel) belirtilen merkez ve yarıçapta çizer.
 * @param  surface Hedef yüzey.
 * @param  cx      Merkez X koordinatı (piksel).
 * @param  cy      Merkez Y koordinatı (piksel).
 * @param  radius  Çark yarıçapı (piksel, > 0).
 * @param  value_v HSV parlaklık (Value) bileşeni (0.0f .. 1.0f).
 */
BOOST_WINDOWS_API void boost_surface_draw_color_wheel(
    BoostSurfaceHandle surface,
    int32_t cx,
    int32_t cy,
    int32_t radius,
    float value_v
);

/**
 * @brief  Yüzeydeki çizilmiş kareyi ekrana sunar (D3D11 Present veya GDI BitBlt/StretchDIBits).
 * @param  surface      Hedef yüzey.
 * @param  hdc_optional WM_PAINT sırasında hazır Win32 HDC (nullptr ise pencere DC'si veya swap chain kullanılır).
 */
BOOST_WINDOWS_API void boost_surface_present(BoostSurfaceHandle surface, void* hdc_optional);

/**
 * @brief  CPU geri okuma (readback) ve piksel doğrulama testleri için salt-okunur 32-bit piksel
 *         tamponu adresini döndürür.
 * @param  surface Hedef yüzey.
 * @param  out_w   Tampon genişliğinin yazılacağı adres (nullptr olabilir).
 * @param  out_h   Tampon yüksekliğinin yazılacağı adres (nullptr olabilir).
 * @return Yüzey geçerliyse piksel dizisi başlangıcı (yüzey sahibidir, serbest bırakılmaz); değilse nullptr.
 */
BOOST_WINDOWS_API const uint32_t* boost_surface_pixels(
    BoostSurfaceHandle surface,
    int32_t* out_w,
    int32_t* out_h
);

/* ============================================================================
 * 2. LowWindows10.dll & LowWindows11.dll — OS DPI ve Pencere Çerçevesi
 * ============================================================================ */

/**
 * @brief  Süreç için PerMonitorV2 DPI farkındalığını (awareness) etkinleştirir.
 * @return Başarıda 1 (veya zaten etkinse 1), desteklenmiyorsa/hatada 0.
 */
BOOST_LOWWIN10_API int32_t boost_win10_enable_dpi_awareness(void);

/**
 * @brief  Aktif Windows işletim sistemi derleme numarasını (build number; ör. 19045, 22631) döndürür.
 */
BOOST_LOWWIN10_API uint32_t boost_win10_get_build_number(void);

/**
 * @brief  Sistemde bağlı aktif ekran (monitör) sayısını döndürür (>= 1).
 */
BOOST_LOWWIN10_API int32_t boost_win10_get_monitor_count(void);

/**
 * @brief  Sistem pil yüzdesini (0..100) döndürür; pil yoksa (masaüstü PC) -1 döner.
 */
BOOST_LOWWIN10_API int32_t boost_win10_get_battery_percent(void);

/**
 * @brief  Verilen Win32 penceresinin katmanlı opaklık (opacity) değerini ayarlar.
 * @param  hwnd  Hedef Win32 HWND.
 * @param  alpha Opaklık seviyesi (0 = tam saydam, 255 = tam opak).
 * @return Başarıda 0, geçersiz HWND veya Win32 hatasında negatif hata kodu.
 */
BOOST_LOWWIN10_API int32_t boost_win10_set_window_opacity(void* hwnd, uint8_t alpha);

/**
 * @brief  HKEY_CURRENT_USER altındaki belirtilen kayıt defteri metin değerini okur.
 * @param  subkey     HKCU alt anahtar yolu (UTF-8).
 * @param  value_name Okunacak değer adı (varsayılan değer için "" veya nullptr).
 * @param  out_buf    Çıkış UTF-8 tamponu.
 * @param  cap        Tampon kapasitesi (bayt).
 * @return Başarıda yazılan bayt uzunluğu (>= 0), anahtar/değer yoksa veya hatada negatif kod.
 */
BOOST_LOWWIN10_API int32_t boost_win10_reg_read_hkcu_str(
    const char* subkey,
    const char* value_name,
    char* out_buf,
    size_t cap
);

/**
 * @brief  Windows 11 DWM özniteliklerini (koyu başlık çubuğu, yuvarlatılmış köşe, Mica arka plan)
 *         verilen pencereye uygular.
 * @param  hwnd            Hedef Win32 HWND.
 * @param  dark_mode       1 ise koyu pencere çerçevesi (DWMWA_USE_IMMERSIVE_DARK_MODE).
 * @param  rounded_corners 1 ise Windows 11 köşe yuvarlatma.
 * @param  mica_backdrop   1 ise Mica/Mica Alt sistem arka plan malzemesi.
 * @return Başarıda 0, geçersiz HWND veya desteklenmeyen OS durumunda negatif hata kodu.
 */
BOOST_LOWWIN11_API int32_t boost_win11_apply_window_chrome(
    void* hwnd,
    int32_t dark_mode,
    int32_t rounded_corners,
    int32_t mica_backdrop
);

/**
 * @brief  Çalışan işletim sisteminin Windows 11 (build >= 22000) olup olmadığını döndürür (1/0).
 */
BOOST_LOWWIN11_API int32_t boost_win11_is_supported(void);

/**
 * @brief  Boost dosya uzantılarını (.bst, .bsd, .bib, .bsu) Windows Explorer ShellNew
 *         ve açma komutlarıyla HKCU altında yönetici izni gerektirmeden kaydeder.
 * @param  dist_bin_dir Boost yürütülebilirlerinin bulunduğu dizin (UTF-8).
 * @param  icon_path    Dosya simgesi (.ico) yolu (nullptr veya boş olabilir).
 * @param  out_log      Kayıt işlemi günlüğünün yazılacağı tampon (nullptr olabilir).
 * @param  log_cap      Günlük tamponu kapasitesi (bayt).
 * @return Başarıda 0, geçersiz argüman veya kayıt defteri hatasında negatif hata kodu.
 */
BOOST_LOWWIN11_API int32_t boost_win11_register_boost_shell_extensions(
    const char* dist_bin_dir,
    const char* icon_path,
    char* out_log,
    size_t log_cap
);

/* ============================================================================
 * 3. shader.dll & _d3dcompiler-gpu-cpu-boost-native32.dll — HLSL ve GPU Sorgusu
 * ============================================================================ */

/**
 * @brief  Yerleşik 2B arayüz çizimi için standart HLSL shader kaynak kodunu çıkış tamponuna kopyalar.
 * @param  out_buf Çıkış tamponu (nullptr geçilirse yalnızca gereken boyut pozitif/sıfır kontrolüyle yönetilir).
 * @param  cap     Çıkış tamponu kapasitesi (bayt; '\0' dahil).
 * @return Başarıda yazılan bayt uzunluğu (>= 0), tampon yetersiz veya hata durumunda negatif kod.
 */
BOOST_SHADER_API int32_t boost_shader_get_builtin_2d_hlsl(char* out_buf, size_t cap);

/**
 * @brief  HLSL kaynak kodunu belirtilen giriş noktası ve profile (ör. "vs_5_0", "ps_5_0") göre
 *         DXBC bayt koduna (bytecode) derler.
 * @param  hlsl_src     Null-sonlandırmalı HLSL kaynak metni.
 * @param  entry_point  Shader giriş fonksiyonu adı (ör. "VSMain", "PSMain").
 * @param  profile      Hedef shader profili (ör. "vs_5_0", "ps_5_0").
 * @param  out_bytecode Derlenmiş bayt kodunun yazılacağı tampon (nullptr ise yalnızca boyut döner).
 * @param  cap          out_bytecode tampon kapasitesi (bayt).
 * @param  out_size     Üretilen bayt kodu uzunluğunun yazılacağı adres.
 * @param  err_buf      Derleyici hata mesajı tamponu (nullptr olabilir).
 * @param  err_size     Hata tamponu boyutu (bayt).
 * @return Başarıda 0, derleme veya argüman hatasında negatif hata kodu.
 */
BOOST_D3DCOMP_API int32_t boost_d3d_compile_hlsl(
    const char* hlsl_src,
    const char* entry_point,
    const char* profile,
    uint8_t* out_bytecode,
    size_t cap,
    size_t* out_size,
    char* err_buf,
    size_t err_size
);

/**
 * @brief  Sistemdeki birincil DXGI donanım grafik bağdaştırıcısını (ör. AMD Radeon RX 580)
 *         ve adanmış VRAM boyutunu sorgular.
 * @param  out_adapter_name Bağdaştırıcı adının yazılacağı UTF-8 tampon (nullptr olabilir).
 * @param  name_cap         Ad tamponu kapasitesi (bayt).
 * @param  out_vram_bytes   Adanmış video belleği miktarı (bayt; nullptr olabilir).
 * @return Donanım bağdaştırıcısı bulunduysa 1, bulunamadıysa 0, hata durumunda negatif kod.
 */
BOOST_D3DCOMP_API int32_t boost_d3d_probe_hardware_adapter(
    char* out_adapter_name,
    size_t name_cap,
    uint64_t* out_vram_bytes
);

/* ============================================================================
 * 4. 64.dll, 32.dll, 86.dll — Mimari Kimlik ve SIMD Yetenekleri
 * ============================================================================ */

/**
 * @brief  64-bit (x86_64) çalışma zamanı mimari tanım metnini döndürür (statik, serbest bırakılmaz).
 */
BOOST_ARCH64_API const char* boost_arch64_info(void);

/**
 * @brief  İşlemcinin AVX2 vektör komut kümesini destekleyip desteklemediğini döndürür (1/0).
 */
BOOST_ARCH64_API int32_t boost_arch64_has_avx2(void);

/**
 * @brief  32-bit uyumluluk katmanı mimari tanım metnini döndürür (statik, serbest bırakılmaz).
 */
BOOST_ARCH32_API const char* boost_arch32_info(void);

/**
 * @brief  x86 hedef profili mimari tanım metnini döndürür (statik, serbest bırakılmaz).
 */
BOOST_ARCH86_API const char* boost_arch86_info(void);

BOOST_EXTERN_C_END
