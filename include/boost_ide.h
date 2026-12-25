/**
 * @file    boost_ide.h
 * @module  Boost.IDE (ide-work.dll, gui-ide.dll)
 * @purpose Proje manifest yapılandırması (yükleme/kaydetme), IDE içinden tek tuşla
 *          derle-çalıştır akışı ve grafik masaüstü IDE ana döngüsü için C-ABI
 *          arayüzlerini tanımlar.
 *          Bağımlılıklar: <stddef.h>, <stdint.h>, boost_export.h.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>
#include "boost_export.h"

BOOST_EXTERN_C_BEGIN

/**
 * @brief Boost projesi manifest yapılandırma kaydı (boost.manifest / proje ayarları).
 * @note  Tüm mantıksal bayraklar C/C++ ABI kararlılığı için int32_t (0 = kapalı, 1 = açık)
 *        olarak tanımlanmıştır; metin dizileri daima '\0' ile sonlandırılır.
 */
typedef struct BoostManifestConfig {
    char app_name[64];
    char version[32];
    char target_arch[16];
    int32_t render_backend;
    int32_t enable_gpu;
    int32_t enable_cpu_fallback;
    int32_t perm_filesystem;
    int32_t perm_network;
    int32_t perm_console;
    int32_t win11_mica;
} BoostManifestConfig;

/**
 * @brief  Belirtilen UTF-8 manifest dosyasını diskten okuyup BoostManifestConfig yapısına doldurur.
 * @param  path_utf8 Okunacak manifest dosya yolu (UTF-8).
 * @param  out_cfg   Doldurulacak yapılandırma adresi (nullptr olamaz).
 * @return Başarıda 0, dosya bulunamazsa veya ayrıştırma hatasında negatif hata kodu.
 */
BOOST_IDE_WORK_API int32_t boost_ide_load_manifest(
    const char* path_utf8,
    BoostManifestConfig* out_cfg
);

/**
 * @brief  Verilen BoostManifestConfig yapısını okunaklı biçimde diskteki manifest dosyasına kaydeder.
 * @param  path_utf8 Hedef manifest dosya yolu (UTF-8).
 * @param  cfg       Kaydedilecek yapılandırma adresi (nullptr olamaz).
 * @return Başarıda 0, yazma veya geçersiz argüman hatasında negatif hata kodu.
 */
BOOST_IDE_WORK_API int32_t boost_ide_save_manifest(
    const char* path_utf8,
    const BoostManifestConfig* cfg
);

/**
 * @brief  Verilen Boost kaynak dosyasını (.bst/.bsd/.bsa/.bscx) `cmp.exe` üzerinden
 *         derleyip çalıştırır ve birleşik standart çıktı/hata günlüğünü döndürür.
 * @param  input_path_utf8   Derlenecek kaynak dosya yolu (UTF-8).
 * @param  cmp_exe_path_utf8 `cmp.exe` yürütülebilir dosya yolu (nullptr ise aynı dizinde aranır).
 * @param  out_log           Derleme ve çalıştırma günlüğünün yazılacağı tampon (nullptr olabilir).
 * @param  log_cap           Günlük tamponu boyutu (bayt; '\0' dahil).
 * @return Başarıda 0, derleme veya süreç başlatma hatasında negatif/sıfır-dışı kod.
 */
BOOST_IDE_WORK_API int32_t boost_ide_build_and_run_file(
    const char* input_path_utf8,
    const char* cmp_exe_path_utf8,
    char* out_log,
    size_t log_cap
);

/**
 * @brief  Boost grafik masaüstü IDE penceresini ve ana mesaj döngüsünü başlatır.
 * @param  workspace_dir_utf8 Açılacak çalışma alanı dizini (nullptr ise aktif dizin kullanılır).
 * @param  self_test_mode     1 ise başsız/kısa doğrulama turu çalıştırıp deterministik 0 ile çıkar;
 *                            0 ise etkileşimli kullanıcı oturumunu açar.
 * @return Başarılı kapanışta 0, başlatma veya doğrulama hatasında sıfır-dışı çıkış kodu.
 */
BOOST_GUI_IDE_API int32_t boost_gui_ide_run(
    const char* workspace_dir_utf8,
    int32_t self_test_mode
);

/**
 * @brief IDE içinden tetiklenebilen derleme çıktı hedef türleri.
 * @note  C-ABI geriye dönük uyumluluğu için sayısal sabit değerler sabitlenmiştir.
 */
typedef enum BoostIdeBuildKind {
    BOOST_IDE_BUILD_EXE = 0,
    BOOST_IDE_BUILD_GUI_EXE = 1,
    BOOST_IDE_BUILD_DLL = 2,
    BOOST_IDE_BUILD_BIB = 3,
    BOOST_IDE_BUILD_BCFMLZU = 4
} BoostIdeBuildKind;

/**
 * @brief  Verilen Boost kaynak dosyasını seçilen hedef biçimine (EXE, GUI EXE, DLL, BIB veya BCFMLZU)
 *         `cmp.exe` üzerinden derler ve derleme günlüğünü döndürür.
 * @param  input_path_utf8   Derlenecek kaynak dosya yolu (UTF-8).
 * @param  build_kind        Hedef çıktı türü (BoostIdeBuildKind değerlerinden biri).
 * @param  cmp_exe_path_utf8 `cmp.exe` yürütülebilir dosya yolu (nullptr ise aynı dizinde aranır).
 * @param  out_log           Derleme günlüğünün null-sonlandırmalı yazılacağı tampon (nullptr olabilir).
 * @param  log_cap           out_log tampon kapasitesi (bayt; '\0' dahil).
 * @return Başarıda 0; geçersiz argüman, desteklenmeyen hedef türü veya derleme hatasında
 *         negatif/sıfır-dışı hata kodu.
 */
BOOST_IDE_WORK_API int32_t boost_ide_build_target(
    const char* input_path_utf8,
    int32_t build_kind,
    const char* cmp_exe_path_utf8,
    char* out_log,
    size_t log_cap
);

/**
 * @brief  IDE açılışında belirtilen MP4 açılış videosunu (splash video) çerçevesiz pencerede oynatır.
 * @param  mp4_path_utf8   Oynatılacak MP4 video dosyasının UTF-8 yolu.
 * @param  max_duration_ms Videonun en fazla oynatılacağı süre (milisaniye; <= 0 ise varsayılan sınır).
 * @param  self_test_mode  1 ise kısa/başsız doğrulama turu çalıştırıp deterministik döner;
 *                         0 ise normal kullanıcı oynatımı yapar.
 * @return Başarıda 0; dosya bulunamazsa veya medya oynatıcı başlatılamazsa negatif hata kodu.
 */
BOOST_GUI_IDE_API int32_t boost_ide_play_splash_video(
    const char* mp4_path_utf8,
    int32_t max_duration_ms,
    int32_t self_test_mode
);

BOOST_EXTERN_C_END
