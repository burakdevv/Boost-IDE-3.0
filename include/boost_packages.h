/**
 * @file    boost_packages.h
 * @module  Boost.Packages (BoostPackages.dll)
 * @purpose Boost v5.5.0 paket ekosistemi, 45 yerleşik paket kataloğu,
 *          `boost-rules-ai` ("Boost Rules (AI Release)") `rules.txt` üreticisi,
 *          yerel `.bpack` / `.bpackext` / `.b7zip` üçlü paket oluşturma ve
 *          doğrulamalı yerel kurulum için saf C-ABI arayüzünü tanımlar.
 *          Bağımlılıklar: <stddef.h>, <stdint.h>, boost_export.h.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>
#include "boost_export.h"

BOOST_EXTERN_C_BEGIN

/**
 * @brief  Tek bir Boost paketinin IDE, CLI ve çalışma zamanına aktarılan C-ABI meta verisi.
 * @note   Tüm metin alanları UTF-8 kodlamalı ve null-sonlandırmalı sabit boyutlu dizilerdir;
 *         DLL sınırından STL nesnesi veya dinamik bellek sahipliği geçmez.
 */
typedef struct BoostPackageInfo {
    char id[64];
    char display_name[96];
    char publisher[48];
    char category[32];
    char version[24];
    char description[192];
    uint32_t badge_rgb;
    int32_t installed;
    int32_t is_local;
    int32_t has_rules_txt;
} BoostPackageInfo;

/**
 * @brief  Katalogda kayıtlı toplam Boost paket sayısını (yerleşik 45 + kurulu yerel paketler) döndürür.
 * @return Katalogdaki toplam paket sayısı (>= 45).
 */
BOOST_PACKAGES_API size_t boost_pkg_count(void);

/**
 * @brief  Belirtilen dizindeki paketin meta verilerini `out_info` yapısına kopyalar.
 * @param  index    Sıfır tabanlı paket dizini (0 .. boost_pkg_count() - 1).
 * @param  out_info Doldurulacak hedef bilgi yapısı (nullptr olamaz).
 * @return Başarıda 0; geçersiz dizin veya nullptr durumunda negatif hata kodu.
 */
BOOST_PACKAGES_API int32_t boost_pkg_get(size_t index, BoostPackageInfo* out_info);

/**
 * @brief  Paket kimliği, görünen ad, kategori veya açıklama üzerinde büyük/küçük harf
 *         duyarsız UTF-8 arama yapar ve eşleşen paket dizinlerini döndürür.
 * @param  query_utf8  Arama metni (nullptr veya boşsa tüm paketler eşleşir).
 * @param  out_indices Eşleşen dizinlerin yazılacağı tampon (nullptr geçilirse yalnızca sayım yapılır).
 * @param  max_indices Hedef dizinin eleman kapasitesi.
 * @return Eşleşen toplam paket sayısı (out_indices doluysa en fazla max_indices kadarı yazılır).
 */
BOOST_PACKAGES_API size_t boost_pkg_search(
    const char* query_utf8,
    size_t* out_indices,
    size_t max_indices
);

/**
 * @brief  Belirtilen kimlikteki paketi kurulu (`installed = 1`) olarak işaretler.
 *         `boost-rules-ai` kurulduğunda `workspace_dir_opt` verilmişse o klasöre
 *         `rules.txt` AI dil kılavuzunu eksiksiz yazar.
 * @param  pkg_id            Kurulacak paket kimliği (ör. "boost-rules-ai", "ui_kit").
 * @param  workspace_dir_opt Çalışma alanı dizin yolu (opsiyonel; nullptr geçilebilir).
 * @param  out_msg           Sonuç veya hata mesajının yazılacağı UTF-8 tampon (opsiyonel).
 * @param  msg_cap           `out_msg` tampon kapasitesi (bayt).
 * @return Başarıda 0; paket bulunamazsa veya G/Ç hatasında negatif hata kodu.
 */
BOOST_PACKAGES_API int32_t boost_pkg_install(
    const char* pkg_id,
    const char* workspace_dir_opt,
    char* out_msg,
    size_t msg_cap
);

/**
 * @brief  Belirtilen kimlikteki paketin kurulumunu kaldırır (`installed = 0`).
 * @param  pkg_id  Kaldırılacak paket kimliği.
 * @param  out_msg Sonuç veya hata mesajı tamponu (opsiyonel).
 * @param  msg_cap `out_msg` tampon kapasitesi (bayt).
 * @return Başarıda 0; paket bulunamazsa negatif hata kodu.
 */
BOOST_PACKAGES_API int32_t boost_pkg_uninstall(
    const char* pkg_id,
    char* out_msg,
    size_t msg_cap
);

/**
 * @brief  Belirtilen paket kimliğinin kurulu olup olmadığını sorgular.
 * @param  pkg_id Sorgulanacak paket kimliği.
 * @return Kuruluysa 1, kurulu değilse veya bulunamazsa 0.
 */
BOOST_PACKAGES_API int32_t boost_pkg_is_installed(const char* pkg_id);

/**
 * @brief  Geliştiricinin kendi yerel Boost eklentisini gerçek üçlü paket biçiminde
 *         (`.bpack` manifest, `.bpackext` CRC-64 doğrulamalı kaynak/IR bloğu ve
 *         `.b7zip` B7ZIP RLE+SHA-256 arşivi) diske üretir.
 * @param  pkg_id       Paket kimliği (ör. "my_custom_ui").
 * @param  display_name Görünen paket adı.
 * @param  category     Kategori adı (ör. "UI & Design", "Tools").
 * @param  boost_source Paketin `.bst` / eklenti kaynak kodu.
 * @param  out_dir      Üç dosyanın yazılacağı hedef klasör yolu (UTF-8).
 * @param  out_bpack    Üretilen `.bpack` tam yolunun yazılacağı tampon.
 * @param  cap1         `out_bpack` kapasitesi (bayt).
 * @param  out_bpackext Üretilen `.bpackext` tam yolunun yazılacağı tampon.
 * @param  cap2         `out_bpackext` kapasitesi (bayt).
 * @param  out_b7zip    Üretilen `.b7zip` tam yolunun yazılacağı tampon.
 * @param  cap3         `out_b7zip` kapasitesi (bayt).
 * @param  err_buf      Hata mesajı tamponu (opsiyonel).
 * @param  err_cap      `err_buf` kapasitesi (bayt).
 * @return Başarıda 0; geçersiz argüman veya G/Ç hatasında negatif hata kodu.
 */
BOOST_PACKAGES_API int32_t boost_pkg_build_local_triplet(
    const char* pkg_id,
    const char* display_name,
    const char* category,
    const char* boost_source,
    const char* out_dir,
    char* out_bpack,
    size_t cap1,
    char* out_bpackext,
    size_t cap2,
    char* out_b7zip,
    size_t cap3,
    char* err_buf,
    size_t err_cap
);

/**
 * @brief  Üçlü yerel paket dosyalarını (`.bpack`, `.bpackext`, `.b7zip`) imzaları,
 *         CRC-64 ve SHA-256 bütünlüğüyle doğrular; geçerliyse yerel kataloğa
 *         `installed = 1`, `is_local = 1` olarak ekler.
 * @param  bpack_path    `.bpack` manifest dosya yolu (UTF-8).
 * @param  bpackext_path `.bpackext` eklenti kaynak/IR dosya yolu (UTF-8).
 * @param  b7zip_path    `.b7zip` sıkıştırılmış arşiv dosya yolu (UTF-8).
 * @param  out_msg       Durum veya hata mesajı tamponu (opsiyonel).
 * @param  msg_cap       `out_msg` kapasitesi (bayt).
 * @return Başarıda 0; dosya eksikliği, imza/CRC-64/SHA-256 uyuşmazlığında negatif kod.
 */
BOOST_PACKAGES_API int32_t boost_pkg_install_local_triplet(
    const char* bpack_path,
    const char* bpackext_path,
    const char* b7zip_path,
    char* out_msg,
    size_t msg_cap
);

/**
 * @brief  Boost Rules (AI Release) tam dil referansını (`rules.txt`) belirtilen hedef
 *         dosya yoluna UTF-8 olarak eksiksiz yazar.
 * @param  dest_path_utf8 Hedef `rules.txt` dosya yolu (UTF-8).
 * @param  err_buf        Hata mesajı tamponu (opsiyonel).
 * @param  err_cap        `err_buf` kapasitesi (bayt).
 * @return Başarıda 0; geçersiz yol veya yazma hatasında negatif hata kodu.
 */
BOOST_PACKAGES_API int32_t boost_pkg_write_ai_rules_txt(
    const char* dest_path_utf8,
    char* err_buf,
    size_t err_cap
);

/**
 * @brief  BoostPackages motorunun statik sürüm metnini döndürür (serbest bırakılmaz).
 */
BOOST_PACKAGES_API const char* boost_pkg_version(void);

BOOST_EXTERN_C_END
