/**
 * @file    boost_native_pe.h
 * @module  Boost.NativePE (exe.dll)
 * @purpose Boost kaynak kodunu (.bst), opsiyonel görsel tasarım tanımını (.bsd) ve ara temsil (IR)
 *          metnini yerel ikili paket (.bib), doğrudan çalıştırılabilir Windows PE64 (.exe) veya
 *          dinamik kütüphane (.dll) çıktılarına dönüştüren ve üretilen .bib paketlerini doğrulayan
 *          saf C-ABI (extern "C") sözleşmesini tanımlar.
 *          Bağımlılıklar: <stddef.h>, <stdint.h>, "boost_export.h".
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "boost_export.h"

BOOST_EXTERN_C_BEGIN

/**
 * @struct  BoostBibInspectInfo
 * @brief   Bir .bib paketinin üstbilgi, bütünlük özeti (CRC64 / SHA-256) ve önizleme
 *          alanlarını DLL sınırından güvenli biçimde taşımak için sabit boyutlu POD yapısı.
 *          Sahiplik (ownership): Yapı belleği tamamen çağıran (caller) tarafından tahsis edilir;
 *          DLL yalnızca alanları doldurur ve dışarıya heap işaretçisi sızdırmaz.
 *          İş parçacığı güvenliği (thread-safety): Paylaşılan durum tutmaz, salt değer (value) tipidir.
 */
typedef struct BoostBibInspectInfo {
  char     magic[16];                /* Paket sihirli imzası (NUL sonlandırmalı) */
  uint32_t version;                  /* .bib ikili biçim sürüm numarası */
  uint32_t is_gui;                   /* 0 = konsol uygulaması, 1 = GUI alt sistemi */
  uint32_t zero_unit_bits;           /* Zero-unit sıkıştırılmış bit akışı uzunluğu (bit) */
  uint32_t machine_code_bytes;       /* Gömülü yerel makine kodu boyutu (bayt) */
  uint32_t source_bytes;             /* Gömülü .bst kaynak metni boyutu (bayt) */
  uint32_t bsd_bytes;                /* Gömülü .bsd tasarım metni boyutu (bayt; yoksa 0) */
  uint64_t crc64_stored;             /* Paket başlığında saklanan CRC-64 değeri */
  uint64_t crc64_computed;           /* Yük üzerinden yeniden hesaplanan CRC-64 değeri */
  int32_t  valid;                    /* 1 = imza ve bütünlük geçerli, 0 = bozuk/uyumsuz */
  char     sha256_hex[65];           /* 64 karakterlik küçük/büyük hex SHA-256 özeti + '\0' */
  char     zero_unit_preview[129];   /* Zero-unit bit akışının ilk 128 karakterlik önizlemesi + '\0' */
  char     machine_hex_preview[129]; /* Makine kodunun ilk 128 karakterlik hex önizlemesi + '\0' */
} BoostBibInspectInfo;

/**
 * @brief  Boost kaynak (.bst), opsiyonel tasarım (.bsd) ve IR metninden bütünlük korumalı
 *         bir .bib ikili paketi üretir ve hedef dosya yoluna yazar.
 * @param  bst_source      UTF-8 .bst kaynak kodu (NULL olamaz).
 * @param  bsd_source_opt  Opsiyonel UTF-8 .bsd arayüz tanımı (GUI yoksa NULL veya boş olabilir).
 * @param  ir_text         Derleyici ara temsil (IR) metni (NULL veya boş olabilir).
 * @param  is_gui          0 = konsol hedefi, sıfırdan farklı = GUI hedefi.
 * @param  out_bib_path    Üretilecek .bib dosyasının UTF-8 hedef yolu (NULL olamaz).
 * @param  err_buf         Hata durumunda UTF-8 açıklama yazılacak tampon (opsiyonel, NULL olabilir).
 * @param  err_cap         err_buf kapasitesi (bayt cinsinden; err_buf NULL ise 0).
 * @return Başarıda 0; hata durumunda sıfırdan farklı hata kodu (DLL sınırından C++ exception geçmez).
 */
BOOST_EXE_API int32_t boost_native_emit_bib(
    const char* bst_source,
    const char* bsd_source_opt,
    const char* ir_text,
    int32_t     is_gui,
    const char* out_bib_path,
    char*       err_buf,
    size_t      err_cap);

/**
 * @brief  Doğrudan çalıştırılabilir yerel Windows PE64 (.exe) dosyası üretir ve gömülü
 *         .bib yükünü çalışma zamanı yürütücüsüyle bağlar.
 * @param  bst_source      UTF-8 .bst kaynak kodu (NULL olamaz).
 * @param  bsd_source_opt  Opsiyonel UTF-8 .bsd arayüz tanımı (NULL olabilir).
 * @param  ir_text         Derleyici ara temsil (IR) metni (NULL veya boş olabilir).
 * @param  is_gui          0 = IMAGE_SUBSYSTEM_WINDOWS_CUI, 1 = IMAGE_SUBSYSTEM_WINDOWS_GUI.
 * @param  out_exe_path    Üretilecek .exe dosyasının UTF-8 hedef yolu (NULL olamaz).
 * @param  runtime_bin_dir Bağımlı çalışma zamanı DLL'lerinin (boostmain.dll vb.) bulunduğu UTF-8 dizin (opsiyonel).
 * @param  err_buf         Hata açıklaması tamponu (opsiyonel, NULL olabilir).
 * @param  err_cap         err_buf kapasitesi (bayt cinsinden).
 * @return Başarıda 0; hata durumunda sıfırdan farklı hata kodu.
 */
BOOST_EXE_API int32_t boost_native_emit_exe(
    const char* bst_source,
    const char* bsd_source_opt,
    const char* ir_text,
    int32_t     is_gui,
    const char* out_exe_path,
    const char* runtime_bin_dir,
    char*       err_buf,
    size_t      err_cap);

/**
 * @brief  Doğrudan yüklenebilir yerel Windows PE64 dinamik kütüphanesi (.dll) üretir.
 * @param  bst_source      UTF-8 .bst kaynak kodu (NULL olamaz).
 * @param  bsd_source_opt  Opsiyonel UTF-8 .bsd arayüz tanımı (NULL olabilir).
 * @param  ir_text         Derleyici ara temsil (IR) metni (NULL veya boş olabilir).
 * @param  out_dll_path    Üretilecek .dll dosyasının UTF-8 hedef yolu (NULL olamaz).
 * @param  runtime_bin_dir Bağımlı çalışma zamanı DLL'lerinin bulunduğu UTF-8 dizin (opsiyonel).
 * @param  err_buf         Hata açıklaması tamponu (opsiyonel, NULL olabilir).
 * @param  err_cap         err_buf kapasitesi (bayt cinsinden).
 * @return Başarıda 0; hata durumunda sıfırdan farklı hata kodu.
 */
BOOST_EXE_API int32_t boost_native_emit_dll(
    const char* bst_source,
    const char* bsd_source_opt,
    const char* ir_text,
    const char* out_dll_path,
    const char* runtime_bin_dir,
    char*       err_buf,
    size_t      err_cap);

/**
 * @brief  Diskteki bir .bib paketini okuyup üstbilgi, CRC-64 ve SHA-256 doğrulamasını yapar.
 * @param  bib_path  İncelenecek .bib dosyasının UTF-8 yolu (NULL olamaz).
 * @param  out_info  Doldurulacak BoostBibInspectInfo yapı işaretçisi (NULL olamaz).
 * @param  err_buf   Hata açıklaması tamponu (opsiyonel, NULL olabilir).
 * @param  err_cap   err_buf kapasitesi (bayt cinsinden).
 * @return Başarıda 0 (paket okundu; geçerlilik out_info->valid içindedir); I/O veya parametre hatasında sıfırdan farklı kod.
 */
BOOST_EXE_API int32_t boost_native_inspect_bib(
    const char*          bib_path,
    BoostBibInspectInfo* out_info,
    char*                err_buf,
    size_t               err_cap);

/**
 * @brief  exe.dll (Boost.NativePE) modülünün statik sürüm dizesini döndürür.
 * @return Süreç boyunca geçerli, salt okunur UTF-8 sürüm dizesi (çağıran serbest bırakmaz).
 */
BOOST_EXE_API const char* boost_native_pe_version(void);

BOOST_EXTERN_C_END
