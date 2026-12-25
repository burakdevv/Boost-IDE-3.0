/**
 * @file    bib_codec.hpp
 * @module  Boost.NativePE (exe.dll)
 * @purpose boostcode.bib (BOOSTBIB2) ikili konteyner biçiminin sabit başlık yapısını,
 *          çözümlenmiş bellek temsilini ve tam bütünlük doğrulamalı kodlama/çözümleme
 *          (EncodeBib / DecodeAndVerifyBib / FillBibInspectInfo) arayüzlerini tanımlar.
 *          Bağımlılıklar: <cstdint>, <string>, <string_view>, <vector>, "boost_native_pe.h".
 */
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "boost_native_pe.h"

namespace boost::native_pe {

/// @brief BOOSTBIB2 konteyner dosyasının sabit 10 baytlık sihirli imzası ("BOOSTBIB2\0").
inline constexpr char kBibMagic[10] = {
    'B', 'O', 'O', 'S', 'T', 'B', 'I', 'B', '2', '\0'
};

/// @brief Desteklenen güncel boostcode.bib ikili biçim sürümü.
inline constexpr uint32_t kBibFormatVersion = 2u;

#pragma pack(push, 1)
/**
 * @struct  BibHeader
 * @brief   boostcode.bib ikili dosyasının paketlenmiş (packed, 1-bayt hizalı) sabit 38 baytlık üstbilgisi.
 *          Sahiplik (ownership): Salt değer (POD) yapıdır; ham bayt akışına doğrudan serileştirilir.
 *          İş parçacığı güvenliği (thread-safety): Paylaşılan durum içermez, salt okunur/değer kopyalamalıdır.
 */
struct BibHeader {
    char     magic[10];           ///< "BOOSTBIB2\0" sihirli imzası (10 bayt)
    uint32_t version;             ///< Biçim sürüm numarası (2)
    uint32_t is_gui;              ///< Alt sistem bayrağı: 0 = Konsol, 1 = GUI
    uint32_t zero_unit_bit_count; ///< Gerçek '0'/'1' ASCII Zero-Unit bit akışı uzunluğu (bayt/bit)
    uint32_t machine_code_size;   ///< Gerçek x86-64 makine kodu bölümü uzunluğu (bayt)
    uint32_t bst_source_size;     ///< Gömülü UTF-8 .bst kaynak kodu uzunluğu (bayt)
    uint32_t bsd_source_size;     ///< Gömülü UTF-8 .bsd tasarım metni uzunluğu (bayt)
    uint32_t reserved;            ///< Gelecek genişlemeler için ayrılmış alan (her zaman 0)
};
#pragma pack(pop)

static_assert(sizeof(BibHeader) == 38u,
              "BibHeader boyutu tam olarak 38 bayt olmalidir (pack=1).");

/**
 * @struct  DecodedBib
 * @brief   Çözümlenmiş ve bütünlük kontrolünden geçirilmiş boostcode.bib paketinin bellek içi temsili.
 *          Sahiplik (ownership): Tüm metin ve makine kodu tamponlarının sahibidir (RAII).
 *          İş parçacığı güvenliği (thread-safety): Örnek bazında izoledir; eşzamanlı yazım gerektirmez.
 */
struct DecodedBib {
    BibHeader            header{};             ///< Çözümlenmiş 38 baytlık sabit üstbilgi
    std::string          zero_unit_bits;       ///< Gerçek '0' ve '1' karakterlerinden oluşan bit akışı
    std::vector<uint8_t> machine_code;         ///< Deterministik x86-64 makine kodu baytları
    std::string          bst_source;           ///< Gömülü UTF-8 .bst kaynak gövdesi
    std::string          bsd_source;           ///< Gömülü UTF-8 .bsd tasarım gövdesi
    uint64_t             crc64_stored = 0ull;  ///< Dosya sonunda saklanan CRC-64 değeri
    uint64_t             crc64_computed = 0ull;///< Gövde üzerinden yeniden hesaplanan CRC-64 değeri
    std::string          sha256_hex;           ///< Tüm .bib dosyasının 64 karakterlik SHA-256 hex özeti
    bool                 valid = false;        ///< İmza, sürüm, uzunluk, bit ve CRC-64 geçerlilik sonucu
};

/**
 * @brief  Verilen .bst kaynağı, opsiyonel .bsd tasarımı ve IR metninden bütünlük korumalı
 *         BOOSTBIB2 ikili konteynerini bellekte üretir.
 * @param  bst_source     UTF-8 .bst kaynak kodu (boş olabilir ancak nullptr geçilmemelidir).
 * @param  bsd_source_opt Opsiyonel UTF-8 .bsd arayüz tanımı.
 * @param  ir_text        Derleyici ara temsil (IR) metni (boş ise kaynak kodundan sentezlenir).
 * @param  is_gui         true ise GUI alt sistemi (1), false ise Konsol alt sistemi (0).
 * @param  out_bib_bytes  Üretilen tam boostcode.bib ikili bayt akışı (başarıda doldurulur).
 * @param  out_error      Hata durumunda UTF-8 hata açıklaması.
 * @return Başarıda true; boyut taşması veya doğrulama hatasında false.
 */
bool EncodeBib(
    std::string_view      bst_source,
    std::string_view      bsd_source_opt,
    std::string_view      ir_text,
    bool                  is_gui,
    std::vector<uint8_t>& out_bib_bytes,
    std::string&          out_error);

/**
 * @brief  Ham boostcode.bib ikili bayt bloğunu ayrıştırır; sihirli imza, sürüm, uzunluklar,
 *         Zero-Unit '0'/'1' alfabesi, CRC-64 bütünlüğü ve SHA-256 özetini eksiksiz doğrular.
 * @param  bib_bytes   İncelenecek ham .bib bayt dizisinin başlangıç adresi.
 * @param  bib_size    Ham .bib bayt dizisinin uzunluğu (bayt).
 * @param  out_decoded Çözümlenen alanların yazılacağı hedef DecodedBib yapısı.
 * @param  out_error   Yapısal veya bütünlük hatası varsa açıklama metni.
 * @return Yapı başarıyla ayrıştırılıp CRC-64 dahil %100 geçerliyse true; aksi halde false
 *         (kısmen okunabilen üstbilgi/CRC alanları yine de out_decoded içine yansıtılır).
 */
bool DecodeAndVerifyBib(
    const uint8_t* bib_bytes,
    size_t         bib_size,
    DecodedBib&    out_decoded,
    std::string&   out_error);

/**
 * @brief  DecodedBib yapısındaki özet, bütünlük ve önizleme bilgilerini C-ABI uyumlu
 *         sabit boyutlu BoostBibInspectInfo yapısına taşma olmadan kopyalar.
 * @param  decoded  Kaynak DecodedBib örneği.
 * @param  out_info Doldurulacak C-ABI BoostBibInspectInfo hedefi.
 */
void FillBibInspectInfo(const DecodedBib& decoded, BoostBibInspectInfo& out_info) noexcept;

} // namespace boost::native_pe
