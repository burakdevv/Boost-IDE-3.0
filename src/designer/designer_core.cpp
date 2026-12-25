/**
 * @file    designer_core.cpp
 * @module  Boost.Designer (Designer.dll)
 * @purpose Boost Kodsuz Görsel Tasarım Modu (Visual Designer) çekirdek belge motorunu
 *          gerçekleştirir: çift yönlü .bsd kaynak ayrıştırıcı/üretici, bileşen (widget)
 *          ekleme/silme/kopyalama/güncelleme, 4px/8px ızgaraya yapışma (snap-to-grid),
 *          8 tutamaçlı minimum 24x20 boyut korumalı boyutlandırma, z-sıralı isabet testi
 *          (hit-test) ve en fazla 64 anlık görüntülü geri al/yinele (undo/redo) yığını.
 *          Bağımlılıklar: boost_designer.h, boost_export.h, C++20 standart kütüphanesi
 *          (harici paket veya Win32/OS bağımlılığı yoktur; BOOST_STATIC ile monolitik
 *          bağlanmaya %100 uyumludur).
 */
#include "boost_designer.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <limits>
#include <memory>
#include <new>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {

// =============================================================================
// 1. Sabitler, Hata Kodları ve Varsayılan Geliştirici-Aracı Renk Token'ları
// =============================================================================

/// @brief C-ABI hata kodları (sıfır başarı, negatif değerler kesin hata durumlarıdır).
constexpr int32_t kOk = 0;
constexpr int32_t kErrInvalidArg = -1;
constexpr int32_t kErrNotFound = -2;
constexpr int32_t kErrParseSyntax = -3;
constexpr int32_t kErrBufferTooSmall = -4;
constexpr int32_t kErrInternal = -5;

/// @brief Geri al/yinele (undo/redo) yığını için üst anlık görüntü kapasitesi.
constexpr size_t kMaxUndoSnapshots = 64u;

/// @brief .bsd ayrıştırıcısında yığın taşmasını (stack overflow) önleyen maksimum iç içe derinlik.
constexpr size_t kMaxBsdNestingDepth = 64u;

/// @brief 8 tutamaçlı yeniden boyutlandırmada korunan en küçük bileşen boyutları (piksel).
constexpr int32_t kMinWidgetWidth = 24;
constexpr int32_t kMinWidgetHeight = 20;

/// @brief 6x6 piksel tutamaç isabet kutusunun merkezden yarıçapı (3 piksel).
constexpr int32_t kHandleHalfExtent = 3;

/// @brief Ctrl+D kopyalama (duplicate) işleminde uygulanan yatay/dikey kaydırma (piksel).
constexpr int32_t kDuplicateOffsetPx = 16;

/// @brief 32-bit tam sayı taşmasını önlemek için güvenli tuval koordinat ve boyut sınırları.
constexpr int64_t kMinCoord = -100000;
constexpr int64_t kMaxCoord = 100000;
constexpr int32_t kMaxDimension = 32768;

/// @brief Varsayılan ekran meta verileri ve modern developer-tool nötr yüzey renkleri (0xRRGGBB).
constexpr int32_t kDefaultScreenWidth = 1280;
constexpr int32_t kDefaultScreenHeight = 720;
constexpr uint32_t kDefaultScreenThemeRgb = 0x16181Du;
constexpr uint32_t kColorSurfaceRgb = 0x151A22u;
constexpr uint32_t kColorElevatedRgb = 0x1C222Du;
constexpr uint32_t kColorAccentRgb = 0x3B82F6u;
constexpr uint32_t kColorTextPrimaryRgb = 0xF1F5F9u;
constexpr uint32_t kColorTextSecondaryRgb = 0x94A3B8u;
constexpr uint32_t kColorTextOnAccentRgb = 0xFFFFFFu;
constexpr int32_t kDefaultFontSize = 14;

/**
 * @brief  Her bileşen türü için fabrika varsayılan görsel ve geometrik özellik kümesi.
 * @note   Cyberpunk/neon renkler kesinlikle kullanılmaz; Linear/Zed/VS Code çizgisinde
 *         katmanlı nötr yüzeyler (#151A22, #1C222D), tek vurgu rengi (#3B82F6) ve
 *         okunaklı birincil/ikincil metin token'ları (#F1F5F9, #94A3B8) seçilmiştir.
 */
struct WidgetDefaults {
    const char* name_prefix;
    const char* default_text;
    int32_t width;
    int32_t height;
    uint32_t fill_rgb;
    uint32_t text_rgb;
    int32_t radius;
    int32_t font_size;
};

/**
 * @brief  Verilen bileşen türü (BoostWidgetKind) için tutarlı varsayılan değerleri döndürür.
 * @param  kind BoostWidgetKind tamsayı değeri (0..4).
 * @return 4px/8px ızgaraya uyumlu boyut ve modern developer-tool renklerini taşıyan kayıt.
 */
WidgetDefaults GetWidgetDefaults(int32_t kind) noexcept {
    switch (kind) {
        case BOOST_WIDGET_PANEL:
            return {"panel_", "", 320, 200, kColorSurfaceRgb, kColorTextPrimaryRgb, 8, kDefaultFontSize};
        case BOOST_WIDGET_BUTTON:
            return {"btn_", "Buton", 144, 40, kColorAccentRgb, kColorTextOnAccentRgb, 6, kDefaultFontSize};
        case BOOST_WIDGET_LABEL:
            return {"lbl_", "Etiket", 184, 28, 0x000000u, kColorTextPrimaryRgb, 0, kDefaultFontSize};
        case BOOST_WIDGET_INPUT:
            return {"inp_", "Metin girin...", 240, 36, kColorElevatedRgb, kColorTextSecondaryRgb, 6, kDefaultFontSize};
        case BOOST_WIDGET_BOX:
        default:
            return {"box_", "", 160, 120, kColorElevatedRgb, kColorTextSecondaryRgb, 8, kDefaultFontSize};
    }
}

/// @brief Geçerli BoostWidgetKind aralığını denetler.
bool IsValidWidgetKind(int32_t kind) noexcept {
    return kind >= BOOST_WIDGET_PANEL && kind <= BOOST_WIDGET_BOX;
}

/// @brief Bileşen türünü özgün Boost .bsd anahtar sözcüğüne çevirir.
const char* WidgetKindToBsdKeyword(int32_t kind) noexcept {
    switch (kind) {
        case BOOST_WIDGET_PANEL:  return "panel";
        case BOOST_WIDGET_BUTTON: return "button";
        case BOOST_WIDGET_LABEL:  return "label";
        case BOOST_WIDGET_INPUT:  return "input";
        case BOOST_WIDGET_BOX:    return "box";
        default:                  return "box";
    }
}

// =============================================================================
// 2. Belge Anlık Görüntüsü (Snapshot) ve Opak Belge Yapısı
// =============================================================================

/**
 * @brief  Geri al / yinele (undo/redo) yığınında saklanan eksiksiz belge durum kopyası.
 * @note   Sahiplik (ownership): Değer semantiği (value semantics) ile kendi belleklerini
 *         yönetir; kopyalanması/taşınması standart konteynerlerle tamamen sızıntısızdır.
 */
struct DesignerSnapshot {
    std::string screen_name = "AnaPencere";
    std::string screen_header = "Boost Uygulaması";
    int32_t screen_w = kDefaultScreenWidth;
    int32_t screen_h = kDefaultScreenHeight;
    uint32_t screen_theme_rgb = kDefaultScreenThemeRgb;
    std::vector<BoostDesignerWidget> widgets;
    uint32_t next_widget_id = 1u;
    uint32_t active_widget_id = 0u;
};

} // namespace

/**
 * @brief  Opak C-ABI tasarımcı belge nesnesinin (BoostDesignerDoc) somut iç yapısı.
 * @note   Sahiplik (ownership): boost_designer_create() tarafından oluşturulur,
 *         boost_designer_destroy() tarafından deterministik yok edilir.
 *         İzlek güvenliği (thread-safety): Tek UI/tasarımcı izleği için tasarlanmıştır;
 *         çok izlekli erişim harici eşitleme (synchronization) gerektirir.
 */
struct BoostDesignerDoc {
    std::string screen_name = "AnaPencere";
    std::string screen_header = "Boost Uygulaması";
    int32_t screen_w = kDefaultScreenWidth;
    int32_t screen_h = kDefaultScreenHeight;
    uint32_t screen_theme_rgb = kDefaultScreenThemeRgb;
    std::vector<BoostDesignerWidget> widgets;
    uint32_t next_widget_id = 1u;
    uint32_t active_widget_id = 0u;
    std::deque<DesignerSnapshot> undo_stack;
    std::deque<DesignerSnapshot> redo_stack;
};

namespace {

// =============================================================================
// 3. Güvenli Metin, UTF-8, Koordinat ve Anlık Görüntü Yardımcıları
// =============================================================================

/**
 * @brief  UTF-8 bayt dizisini çok baytlı (multi-byte) karakter ortasından bölmeden
 *         hedef sabit tampona null-sonlandırmalı olarak kopyalar.
 * @param  dst Hedef karakter tamponu (nullptr olamaz).
 * @param  cap Hedef tampon toplam kapasitesi (bayt; '\0' dahil).
 * @param  src Kopyalanacak UTF-8 kaynak görünümü.
 */
void CopyUtf8Safe(char* dst, size_t cap, std::string_view src) noexcept {
    if (dst == nullptr || cap == 0u) {
        return;
    }
    size_t max_copy = cap - 1u;
    size_t copy_len = (src.size() < max_copy) ? src.size() : max_copy;

    // Kırpma gerçekleştiyse 10xxxxxx biçimindeki UTF-8 devam baytlarını geri sararak
    // Türkçe (ç, ğ, ı, İ, ö, ş, ü) gibi çok baytlı karakterlerin bozulmasını önler.
    if (copy_len < src.size()) {
        while (copy_len > 0u &&
               (static_cast<unsigned char>(src[copy_len]) & 0xC0u) == 0x80u) {
            --copy_len;
        }
    }

    if (copy_len > 0u) {
        std::memcpy(dst, src.data(), copy_len);
    }
    dst[copy_len] = '\0';
}

/// @brief Sabit boyutlu C karakter dizisi için UTF-8 güvenli kopyalama kolaylığı.
template <size_t N>
void CopyToFixedField(char (&dst)[N], std::string_view src) noexcept {
    CopyUtf8Safe(dst, N, src);
}

/**
 * @brief  Sabit boyutlu C alanından null sonlandırıcı garantisi olmasa bile güvenli görünüm okur.
 */
template <size_t N>
std::string_view ReadFixedField(const char (&src)[N]) noexcept {
    size_t len = 0u;
    while (len < N && src[len] != '\0') {
        ++len;
    }
    return std::string_view(src, len);
}

/// @brief ASCII karakterleri küçük harfe çevirir (yerel ayar / locale bağımsız).
std::string ToLowerAscii(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (char ch : text) {
        const auto u = static_cast<unsigned char>(ch);
        if (u >= static_cast<unsigned char>('A') && u <= static_cast<unsigned char>('Z')) {
            out.push_back(static_cast<char>(u - static_cast<unsigned char>('A') + static_cast<unsigned char>('a')));
        } else {
            out.push_back(ch);
        }
    }
    return out;
}

/// @brief Baştaki ve sondaki ASCII boşluk karakterlerini temizler.
std::string_view TrimAscii(std::string_view text) noexcept {
    size_t begin = 0u;
    size_t end = text.size();
    while (begin < end &&
           (text[begin] == ' ' || text[begin] == '\t' || text[begin] == '\r' || text[begin] == '\n')) {
        ++begin;
    }
    while (end > begin &&
           (text[end - 1u] == ' ' || text[end - 1u] == '\t' || text[end - 1u] == '\r' || text[end - 1u] == '\n')) {
        --end;
    }
    return text.substr(begin, end - begin);
}

/// @brief .bsd tanımlayıcı başlangıç karakteri denetimi (ASCII harf, '_' veya UTF-8 harf).
bool IsIdentStartChar(char ch) noexcept {
    const auto u = static_cast<unsigned char>(ch);
    return (std::isalpha(u) != 0) || ch == '_' || u >= 0x80u;
}

/// @brief .bsd tanımlayıcı devam karakteri denetimi (CSS/BSD anahtarları için '-' destekli).
bool IsIdentPartChar(char ch, bool allow_hyphen) noexcept {
    const auto u = static_cast<unsigned char>(ch);
    if ((std::isalnum(u) != 0) || ch == '_' || u >= 0x80u) {
        return true;
    }
    return allow_hyphen && ch == '-';
}

/**
 * @brief  Verilen metni geçerli bir .bsd tanımlayıcı adına dönüştürür.
 *         Boş veya geçersiz karakterler '_' ile değiştirilerek dışa aktarılan .bsd
 *         dosyasının Compiler.dll tarafından her koşulda hatasız ayrıştırılması sağlanır.
 */
std::string SanitizeIdentifier(std::string_view raw, std::string_view fallback) {
    const std::string_view trimmed = TrimAscii(raw);
    if (trimmed.empty()) {
        return std::string(fallback);
    }

    std::string result;
    result.reserve(trimmed.size() + 1u);
    for (size_t i = 0u; i < trimmed.size(); ++i) {
        const char ch = trimmed[i];
        const auto u = static_cast<unsigned char>(ch);
        if ((std::isalnum(u) != 0) || ch == '_' || u >= 0x80u) {
            result.push_back(ch);
        } else {
            result.push_back('_');
        }
    }

    if (result.empty()) {
        return std::string(fallback);
    }
    if (!IsIdentStartChar(result.front())) {
        result.insert(result.begin(), '_');
    }
    return result;
}

/// @brief Belgede verilen bileşen adının halihazırda kullanılıp kullanılmadığını kontrol eder.
bool WidgetNameExists(const std::vector<BoostDesignerWidget>& widgets, std::string_view candidate) noexcept {
    for (const BoostDesignerWidget& w : widgets) {
        if (ReadFixedField(w.name) == candidate) {
            return true;
        }
    }
    return false;
}

/**
 * @brief  Belge içinde çakışmayan benzersiz bileşen tanımlayıcısı üretir (ör. btn_1, btn_baslat_2).
 * @param  widgets     Mevcut bileşen listesi.
 * @param  base_prefix Önek (ör. "btn_" veya "btn_baslat_").
 * @param  start_index Başlangıç sayaç değeri.
 * @return 63 bayt UTF-8 sınırına sığan benzersiz tanımlayıcı adı.
 */
std::string GenerateUniqueWidgetName(
    const std::vector<BoostDesignerWidget>& widgets,
    std::string_view base_prefix,
    uint32_t start_index
) {
    // 64 baytlık sabit alan için sayı son ekine daima yer bırakılır.
    std::string prefix(base_prefix);
    if (prefix.size() > 48u) {
        char buf[49] = {};
        CopyUtf8Safe(buf, sizeof(buf), prefix);
        prefix.assign(buf);
    }

    uint32_t counter = (start_index == 0u) ? 1u : start_index;
    while (counter < std::numeric_limits<uint32_t>::max()) {
        const std::string candidate = prefix + std::to_string(counter);
        if (!WidgetNameExists(widgets, candidate)) {
            return candidate;
        }
        ++counter;
    }
    return prefix + "x";
}

/**
 * @brief  Mevcut bir bileşen adından kopya (duplicate) için temiz yeni benzersiz ad üretir.
 *         Örn: "btn_baslat" -> "btn_baslat_2", "btn_baslat_2" -> "btn_baslat_3".
 */
std::string DeriveDuplicateName(
    const std::vector<BoostDesignerWidget>& widgets,
    std::string_view original_name,
    int32_t kind
) {
    const std::string clean = SanitizeIdentifier(original_name, GetWidgetDefaults(kind).name_prefix);
    // Sonda "_<sayı>" kalıbı varsa kök adı ayırıp numarayı doğrudan artırır.
    size_t underscore_pos = clean.rfind('_');
    if (underscore_pos != std::string::npos && underscore_pos + 1u < clean.size()) {
        bool all_digits = true;
        uint64_t parsed_num = 0u;
        for (size_t i = underscore_pos + 1u; i < clean.size(); ++i) {
            const auto u = static_cast<unsigned char>(clean[i]);
            if (std::isdigit(u) == 0) {
                all_digits = false;
                break;
            }
            parsed_num = (parsed_num * 10u) + static_cast<uint64_t>(u - static_cast<unsigned char>('0'));
            if (parsed_num > 1000000u) {
                all_digits = false;
                break;
            }
        }
        if (all_digits && parsed_num > 0u) {
            const std::string stem = clean.substr(0u, underscore_pos + 1u);
            return GenerateUniqueWidgetName(widgets, stem, static_cast<uint32_t>(parsed_num + 1u));
        }
    }

    return GenerateUniqueWidgetName(widgets, clean + "_", 2u);
}

/**
 * @brief  Belge içinde sıfırdan büyük, benzersiz bir bileşen kimliği (ID) ayırır.
 */
uint32_t AllocateNextWidgetId(std::vector<BoostDesignerWidget>& widgets, uint32_t& next_id) noexcept {
    if (next_id == 0u) {
        next_id = 1u;
    }
    for (uint32_t attempt = 0u; attempt < 1024u; ++attempt) {
        const uint32_t candidate = next_id;
        next_id = (next_id == std::numeric_limits<uint32_t>::max()) ? 1u : (next_id + 1u);
        bool collision = false;
        for (const BoostDesignerWidget& w : widgets) {
            if (w.id == candidate) {
                collision = true;
                break;
            }
        }
        if (!collision && candidate != 0u) {
            return candidate;
        }
    }
    // Aşırı yoğun senaryolarda en büyük mevcut ID + 1 geri dönüşü kullanılır.
    uint32_t max_id = 0u;
    for (const BoostDesignerWidget& w : widgets) {
        if (w.id > max_id) {
            max_id = w.id;
        }
    }
    next_id = (max_id < std::numeric_limits<uint32_t>::max() - 1u) ? (max_id + 2u) : 1u;
    return max_id + 1u;
}

/// @brief Belgede kimliği eşleşen bileşenin vektör indeksini bulur; yoksa SIZE_MAX döner.
size_t FindWidgetIndexById(const std::vector<BoostDesignerWidget>& widgets, uint32_t id) noexcept {
    if (id == 0u) {
        return std::numeric_limits<size_t>::max();
    }
    for (size_t i = 0u; i < widgets.size(); ++i) {
        if (widgets[i].id == id) {
            return i;
        }
    }
    return std::numeric_limits<size_t>::max();
}

/// @brief 64-bit koordinatı güvenli tuval sınırları içinde int32_t'ye kırpar.
int32_t ClampCoord(int64_t value) noexcept {
    if (value < kMinCoord) {
        return static_cast<int32_t>(kMinCoord);
    }
    if (value > kMaxCoord) {
        return static_cast<int32_t>(kMaxCoord);
    }
    return static_cast<int32_t>(value);
}

/**
 * @brief  Aktif ekran boyutunu [24..kMaxDimension] x [20..kMaxDimension] aralığında güvenceye alır.
 */
int32_t SafeScreenWidth(int32_t screen_w) noexcept {
    return std::clamp(screen_w, kMinWidgetWidth, kMaxDimension);
}

int32_t SafeScreenHeight(int32_t screen_h) noexcept {
    return std::clamp(screen_h, kMinWidgetHeight, kMaxDimension);
}

/**
 * @brief  Bileşenin boyutunu en az 24x20 pikselde tutar ve konumunu aktif ekran sınırları
 *         (0 .. screen_w - w, 0 .. screen_h - h) içine temiz biçimde kırpar.
 * @note   Tuval dışına taşan bileşenlerin kullanıcı tarafından kaybedilmesini ve taşma
 *         kaynaklı çizim hatalarını önlemek için tüm mutasyon yollarında tek merkezden çağrılır.
 */
void ClampWidgetToScreen(BoostDesignerWidget& w, int32_t screen_w, int32_t screen_h) noexcept {
    const int32_t safe_sw = SafeScreenWidth(screen_w);
    const int32_t safe_sh = SafeScreenHeight(screen_h);

    w.w = std::clamp(w.w, kMinWidgetWidth, safe_sw);
    w.h = std::clamp(w.h, kMinWidgetHeight, safe_sh);

    const int32_t max_x = std::max(0, safe_sw - w.w);
    const int32_t max_y = std::max(0, safe_sh - w.h);
    w.x = std::clamp(w.x, 0, max_x);
    w.y = std::clamp(w.y, 0, max_y);
}

/**
 * @brief  .bsd dock değerini yalnızca geçerli kenetleme kiplerine (top/bottom/left/right/fill) indirger.
 * @note   "none" veya geçersiz değerler boş diziye çevrilerek dışa aktarılan .bsd geçerliliği korunur.
 */
void SanitizeDockField(char (&dst)[16], std::string_view raw) noexcept {
    const std::string_view trimmed = TrimAscii(raw);
    if (trimmed.empty()) {
        dst[0] = '\0';
        return;
    }

    char lower_buf[16] = {};
    const size_t len = std::min(trimmed.size(), sizeof(lower_buf) - 1u);
    for (size_t i = 0u; i < len; ++i) {
        const auto u = static_cast<unsigned char>(trimmed[i]);
        if (u >= static_cast<unsigned char>('A') && u <= static_cast<unsigned char>('Z')) {
            lower_buf[i] = static_cast<char>(u - static_cast<unsigned char>('A') + static_cast<unsigned char>('a'));
        } else {
            lower_buf[i] = trimmed[i];
        }
    }
    const std::string_view norm(lower_buf, len);
    if (norm == "top" || norm == "bottom" || norm == "left" || norm == "right" || norm == "fill") {
        CopyToFixedField(dst, norm);
    } else {
        dst[0] = '\0';
    }
}

/**
 * @brief  Koordinatı belirtilen ızgara adımına (snap-to-grid) simetrik olarak yuvarlar.
 * @param  value     Ham koordinat değeri (piksel).
 * @param  snap_grid Izgara adımı (piksel; <= 1 ise serbest hareket korunur).
 * @return Hizalanmış piksel koordinatı.
 */
int64_t SnapToGrid(int64_t value, int32_t snap_grid) noexcept {
    if (snap_grid <= 1) {
        return value;
    }
    const int64_t g = static_cast<int64_t>(snap_grid);
    // Pozitif ve negatif değerlerde sıfırdan uzağa (half-away-from-zero) simetrik yuvarlama.
    if (value >= 0) {
        return ((value + (g / 2)) / g) * g;
    }
    return -(((-value) + (g / 2)) / g) * g;
}

/// @brief Mevcut belge durumunun eksiksiz anlık görüntüsünü yakalar.
DesignerSnapshot CaptureSnapshot(const BoostDesignerDoc& doc) {
    DesignerSnapshot snap;
    snap.screen_name = doc.screen_name;
    snap.screen_header = doc.screen_header;
    snap.screen_w = doc.screen_w;
    snap.screen_h = doc.screen_h;
    snap.screen_theme_rgb = doc.screen_theme_rgb;
    snap.widgets = doc.widgets;
    snap.next_widget_id = doc.next_widget_id;
    snap.active_widget_id = doc.active_widget_id;
    return snap;
}

/// @brief Yakalanmış anlık görüntüyü istisna fırlatmadan (noexcept) belgeye geri yükler.
void RestoreSnapshot(BoostDesignerDoc& doc, DesignerSnapshot&& snap) noexcept {
    doc.screen_name = std::move(snap.screen_name);
    doc.screen_header = std::move(snap.screen_header);
    doc.screen_w = snap.screen_w;
    doc.screen_h = snap.screen_h;
    doc.screen_theme_rgb = snap.screen_theme_rgb;
    doc.widgets = std::move(snap.widgets);
    doc.next_widget_id = snap.next_widget_id;
    doc.active_widget_id = snap.active_widget_id;
}

/**
 * @brief  Önceden yakalanmış anlık görüntüyü geri alma (undo) yığınına işler ve 64 sınırını korur.
 * @note   Yeni bir kullanıcı işlemi yapıldığında önceki yineleme (redo) dalı temizlenir.
 */
void CommitUndoSnapshot(BoostDesignerDoc& doc, DesignerSnapshot&& snap) {
    doc.undo_stack.push_back(std::move(snap));
    while (doc.undo_stack.size() > kMaxUndoSnapshots) {
        doc.undo_stack.pop_front();
    }
    doc.redo_stack.clear();
}

/**
 * @brief  Değişiklik öncesi belgeyi geri alma (undo) yığınına iter ve 64 sınırını korur.
 */
void PushUndoSnapshot(BoostDesignerDoc& doc) {
    CommitUndoSnapshot(doc, CaptureSnapshot(doc));
}

/// @brief İki bileşenin tüm alanlarının özdeş olup olmadığını karşılaştırır.
bool WidgetsEqual(const BoostDesignerWidget& a, const BoostDesignerWidget& b) noexcept {
    return a.id == b.id &&
           a.kind == b.kind &&
           a.x == b.x &&
           a.y == b.y &&
           a.w == b.w &&
           a.h == b.h &&
           a.fill_rgb == b.fill_rgb &&
           a.text_rgb == b.text_rgb &&
           a.radius == b.radius &&
           a.font_size == b.font_size &&
           ReadFixedField(a.name) == ReadFixedField(b.name) &&
           ReadFixedField(a.text) == ReadFixedField(b.text) &&
           ReadFixedField(a.dock) == ReadFixedField(b.dock);
}

// =============================================================================
// 4. 8 Tutamaç Hesabı ve İsabet Testi (Hit-Test) Yardımcıları
// =============================================================================

/// @brief Bir bileşenin 8 boyutlandırma tutamacının (0..7) merkez (x, y) koordinatlarını hesaplar.
void ComputeWidgetHandleCenters(
    const BoostDesignerWidget& w,
    std::array<int64_t, 8u>& out_hx,
    std::array<int64_t, 8u>& out_hy
) noexcept {
    const int64_t left = static_cast<int64_t>(w.x);
    const int64_t top = static_cast<int64_t>(w.y);
    const int64_t right = left + static_cast<int64_t>(w.w);
    const int64_t bottom = top + static_cast<int64_t>(w.h);
    const int64_t mid_x = left + (static_cast<int64_t>(w.w) / 2);
    const int64_t mid_y = top + (static_cast<int64_t>(w.h) / 2);

    // 0:Sol-Üst, 1:Üst-Orta, 2:Sağ-Üst, 3:Sağ-Orta, 4:Sağ-Alt, 5:Alt-Orta, 6:Sol-Alt, 7:Sol-Orta
    out_hx = {left, mid_x, right, right, right, mid_x, left, left};
    out_hy = {top, top, top, mid_y, bottom, bottom, bottom, mid_y};
}

/**
 * @brief  Verilen (px, py) noktasının bileşenin 6x6 piksel boyutlandırma tutamaçlarından
 *         birine isabet edip etmediğini sınar.
 * @return İsabet eden tutamaç indeksi (0..7); isabet yoksa -1.
 */
int32_t HitTestWidgetHandles(const BoostDesignerWidget& w, int32_t px, int32_t py) noexcept {
    std::array<int64_t, 8u> hx{};
    std::array<int64_t, 8u> hy{};
    ComputeWidgetHandleCenters(w, hx, hy);

    const int64_t x64 = static_cast<int64_t>(px);
    const int64_t y64 = static_cast<int64_t>(py);
    for (size_t i = 0u; i < 8u; ++i) {
        const int64_t dist_x = (x64 >= hx[i]) ? (x64 - hx[i]) : (hx[i] - x64);
        const int64_t dist_y = (y64 >= hy[i]) ? (y64 - hy[i]) : (hy[i] - y64);
        if (dist_x <= kHandleHalfExtent && dist_y <= kHandleHalfExtent) {
            return static_cast<int32_t>(i);
        }
    }
    return -1;
}

/// @brief (px, py) noktasının bileşen gövde dikdörtgeni [x, x+w) x [y, y+h) içinde olup olmadığını sınar.
bool HitTestWidgetBody(const BoostDesignerWidget& w, int32_t px, int32_t py) noexcept {
    const int64_t x64 = static_cast<int64_t>(px);
    const int64_t y64 = static_cast<int64_t>(py);
    const int64_t left = static_cast<int64_t>(w.x);
    const int64_t top = static_cast<int64_t>(w.y);
    const int64_t right = left + static_cast<int64_t>(w.w);
    const int64_t bottom = top + static_cast<int64_t>(w.h);
    return x64 >= left && x64 < right && y64 >= top && y64 < bottom;
}

// =============================================================================
// 5. .bsd Değer Çözümleyicileri (Sayı, Boyut, Koordinat, Renk)
// =============================================================================

/// @brief Metin başındaki işaretli 32-bit tam sayıyı okur (opsiyonel "px" son ekini tolere eder).
bool ParseSignedInt32(std::string_view raw, int32_t& out_value, size_t* out_consumed = nullptr) noexcept {
    size_t pos = 0u;
    while (pos < raw.size() && (raw[pos] == ' ' || raw[pos] == '\t')) {
        ++pos;
    }
    if (pos >= raw.size()) {
        return false;
    }

    bool negative = false;
    if (raw[pos] == '-') {
        negative = true;
        ++pos;
    } else if (raw[pos] == '+') {
        ++pos;
    }

    if (pos >= raw.size() || std::isdigit(static_cast<unsigned char>(raw[pos])) == 0) {
        return false;
    }

    int64_t acc = 0;
    while (pos < raw.size() && std::isdigit(static_cast<unsigned char>(raw[pos])) != 0) {
        const int64_t digit = static_cast<int64_t>(raw[pos] - '0');
        if (acc <= (std::numeric_limits<int64_t>::max() - digit) / 10) {
            acc = (acc * 10) + digit;
        }
        ++pos;
    }

    // Opsiyonel "px" ölçü birimi tüketilir (ör. 1280px, 48px).
    if (pos + 1u < raw.size() &&
        (raw[pos] == 'p' || raw[pos] == 'P') &&
        (raw[pos + 1u] == 'x' || raw[pos + 1u] == 'X')) {
        pos += 2u;
    }

    const int64_t signed_val = negative ? -acc : acc;
    if (signed_val < static_cast<int64_t>(std::numeric_limits<int32_t>::min())) {
        out_value = std::numeric_limits<int32_t>::min();
    } else if (signed_val > static_cast<int64_t>(std::numeric_limits<int32_t>::max())) {
        out_value = std::numeric_limits<int32_t>::max();
    } else {
        out_value = static_cast<int32_t>(signed_val);
    }

    if (out_consumed != nullptr) {
        *out_consumed = pos;
    }
    return true;
}

/**
 * @brief  "1280x720", "140X40", "1280px x 720px" biçimindeki boyut çiftini ayrıştırır.
 */
bool ParseDimensionPair(std::string_view raw, int32_t& out_w, int32_t& out_h) noexcept {
    const std::string_view s = TrimAscii(raw);
    int32_t w = 0;
    size_t pos = 0u;
    if (!ParseSignedInt32(s, w, &pos)) {
        return false;
    }
    while (pos < s.size() && (s[pos] == ' ' || s[pos] == '\t')) {
        ++pos;
    }
    if (pos >= s.size() || (s[pos] != 'x' && s[pos] != 'X')) {
        return false;
    }
    ++pos;
    int32_t h = 0;
    if (!ParseSignedInt32(s.substr(pos), h)) {
        return false;
    }
    out_w = w;
    out_h = h;
    return true;
}

/**
 * @brief  "(32, 96)", "(-10, 20)" veya "32, 96" biçimindeki koordinat çiftini ayrıştırır.
 */
bool ParseCoordTuple(std::string_view raw, int32_t& out_x, int32_t& out_y) noexcept {
    std::string_view s = TrimAscii(raw);
    if (!s.empty() && s.front() == '(') {
        s.remove_prefix(1u);
    }
    if (!s.empty() && s.back() == ')') {
        s.remove_suffix(1u);
    }
    s = TrimAscii(s);

    int32_t x = 0;
    size_t pos = 0u;
    if (!ParseSignedInt32(s, x, &pos)) {
        return false;
    }
    while (pos < s.size() && (s[pos] == ' ' || s[pos] == '\t')) {
        ++pos;
    }
    if (pos < s.size() && s[pos] == ',') {
        ++pos;
    }
    int32_t y = 0;
    if (!ParseSignedInt32(s.substr(pos), y)) {
        return false;
    }
    out_x = x;
    out_y = y;
    return true;
}

/**
 * @brief  "#RGB", "#RRGGBB", "#AARRGGBB" veya "0xRRGGBB" renk dizgesini 0xRRGGBB değerine çözer.
 */
bool ParseHexColor(std::string_view raw, uint32_t& out_rgb) noexcept {
    std::string_view s = TrimAscii(raw);
    if (s.empty()) {
        return false;
    }
    if (s.front() == '#') {
        s.remove_prefix(1u);
    } else if (s.size() >= 2u && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        s.remove_prefix(2u);
    } else {
        return false;
    }

    if (s.size() != 3u && s.size() != 6u && s.size() != 8u) {
        return false;
    }

    uint32_t value = 0u;
    for (char ch : s) {
        uint32_t nibble = 0u;
        if (ch >= '0' && ch <= '9') {
            nibble = static_cast<uint32_t>(ch - '0');
        } else if (ch >= 'a' && ch <= 'f') {
            nibble = static_cast<uint32_t>(10 + (ch - 'a'));
        } else if (ch >= 'A' && ch <= 'F') {
            nibble = static_cast<uint32_t>(10 + (ch - 'A'));
        } else {
            return false;
        }
        value = (value << 4u) | nibble;
    }

    if (s.size() == 3u) {
        // #RGB kısa yazımını #RRGGBB biçimine genişletir (ör. #38F -> #3388FF).
        const uint32_t r = (value >> 8u) & 0xFu;
        const uint32_t g = (value >> 4u) & 0xFu;
        const uint32_t b = value & 0xFu;
        out_rgb = ((r * 17u) << 16u) | ((g * 17u) << 8u) | (b * 17u);
        return true;
    }

    // #AARRGGBB biçiminde alfa kanalı düşülerek 24-bit RGB renk korunur.
    out_rgb = value & 0x00FFFFFFu;
    return true;
}

/// @brief 24-bit RGB değerini büyük harfli "#RRGGBB" metnine biçimlendirir.
std::string FormatHexRgb(uint32_t rgb) {
    char buf[8] = {};
    const unsigned int masked = static_cast<unsigned int>(rgb & 0x00FFFFFFu);
    std::snprintf(buf, sizeof(buf), "#%06X", masked);
    return std::string(buf);
}

/// @brief .bsd metin değişmezleri için kaçış karakterlerini (\", \\, \n, \r, \t) uygular.
std::string EscapeBsdString(std::string_view text) {
    std::string out;
    out.reserve(text.size() + 4u);
    for (char ch : text) {
        switch (ch) {
            case '\\': out.append("\\\\"); break;
            case '"':  out.append("\\\""); break;
            case '\n': out.append("\\n");  break;
            case '\r': out.append("\\r");  break;
            case '\t': out.append("\\t");  break;
            default:   out.push_back(ch);  break;
        }
    }
    return out;
}

// =============================================================================
// 6. Çift Yönlü .bsd Sözcüksel Çözümleyici (Tokenizer) ve Özyinelemeli Ayrıştırıcı
// =============================================================================

enum class BsdTokKind : uint8_t {
    EndOfFile = 0,
    Newline,
    Word,       // Tanımlayıcı, anahtar, boyut (1280x720), renk (#16181D) veya sayı
    String,     // "..." tırnak içi çözümlenmiş metin
    LBrace,     // {
    RBrace,     // }
    LParen,     // (
    RParen,     // )
    Colon,      // :
    Comma,      // ,
    Semicolon   // ;
};

struct BsdToken {
    BsdTokKind kind = BsdTokKind::EndOfFile;
    std::string text;
};

/**
 * @brief  UTF-8 .bsd kaynak metnini tek geçişte (single-pass) token dizisine dönüştürür.
 * @note   // satır yorumları ve /* blok yorumları desteklenir; '#' sembolü hex renk
 *         değerlerinin (#16181D) başlangıcı olduğu için yorum olarak ele alınmaz.
 */
bool TokenizeBsd(std::string_view source, std::vector<BsdToken>& out_tokens) {
    out_tokens.clear();

    // Windows düzenleyicilerinin ekleyebildiği UTF-8 BOM baytları güvenle atlanır.
    if (source.size() >= 3u &&
        static_cast<unsigned char>(source[0]) == 0xEFu &&
        static_cast<unsigned char>(source[1]) == 0xBBu &&
        static_cast<unsigned char>(source[2]) == 0xBFu) {
        source.remove_prefix(3u);
    }

    size_t pos = 0u;
    const size_t n = source.size();

    while (pos < n) {
        const char ch = source[pos];

        if (ch == ' ' || ch == '\t' || ch == '\r') {
            ++pos;
            continue;
        }

        if (ch == '\n') {
            if (!out_tokens.empty() && out_tokens.back().kind != BsdTokKind::Newline) {
                out_tokens.push_back(BsdToken{BsdTokKind::Newline, "\n"});
            }
            ++pos;
            continue;
        }

        // Satır yorumu: //...
        if (ch == '/' && pos + 1u < n && source[pos + 1u] == '/') {
            pos += 2u;
            while (pos < n && source[pos] != '\n') {
                ++pos;
            }
            continue;
        }

        // Blok yorumu: /* ... */
        if (ch == '/' && pos + 1u < n && source[pos + 1u] == '*') {
            pos += 2u;
            bool closed = false;
            while (pos + 1u < n) {
                if (source[pos] == '*' && source[pos + 1u] == '/') {
                    pos += 2u;
                    closed = true;
                    break;
                }
                ++pos;
            }
            if (!closed) {
                return false;
            }
            continue;
        }

        // Tek karakterli yapısal ayraçlar
        switch (ch) {
            case '{': out_tokens.push_back(BsdToken{BsdTokKind::LBrace, "{"}); ++pos; continue;
            case '}': out_tokens.push_back(BsdToken{BsdTokKind::RBrace, "}"}); ++pos; continue;
            case '(': out_tokens.push_back(BsdToken{BsdTokKind::LParen, "("}); ++pos; continue;
            case ')': out_tokens.push_back(BsdToken{BsdTokKind::RParen, ")"}); ++pos; continue;
            case ':': out_tokens.push_back(BsdToken{BsdTokKind::Colon, ":"}); ++pos; continue;
            case ',': out_tokens.push_back(BsdToken{BsdTokKind::Comma, ","}); ++pos; continue;
            case ';': out_tokens.push_back(BsdToken{BsdTokKind::Semicolon, ";"}); ++pos; continue;
            default: break;
        }

        // Çift tırnak içi metin değişmezi ("...")
        if (ch == '"') {
            ++pos;
            std::string value;
            bool closed = false;
            while (pos < n) {
                const char c = source[pos++];
                if (c == '"') {
                    closed = true;
                    break;
                }
                if (c == '\n') {
                    // Kapanmamış satır içi dize sözdizimi hatasıdır.
                    return false;
                }
                if (c == '\\') {
                    if (pos >= n) {
                        return false;
                    }
                    const char esc = source[pos++];
                    switch (esc) {
                        case '"':  value.push_back('"');  break;
                        case '\\': value.push_back('\\'); break;
                        case 'n':  value.push_back('\n'); break;
                        case 'r':  value.push_back('\r'); break;
                        case 't':  value.push_back('\t'); break;
                        default:   value.push_back(esc);  break;
                    }
                } else {
                    value.push_back(c);
                }
            }
            if (!closed) {
                return false;
            }
            out_tokens.push_back(BsdToken{BsdTokKind::String, std::move(value)});
            continue;
        }

        // Tanımlayıcı, hex renk (#RRGGBB), boyut (1280x720) veya sayısal atom
        const size_t start = pos;
        while (pos < n) {
            const char c = source[pos];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n' ||
                c == '{' || c == '}' || c == '(' || c == ')' ||
                c == ':' || c == ',' || c == ';' || c == '"') {
                break;
            }
            if (c == '/' && pos + 1u < n && (source[pos + 1u] == '/' || source[pos + 1u] == '*')) {
                break;
            }
            ++pos;
        }
        if (pos == start) {
            return false;
        }
        out_tokens.push_back(BsdToken{BsdTokKind::Word, std::string(source.substr(start, pos - start))});
    }

    out_tokens.push_back(BsdToken{BsdTokKind::EndOfFile, {}});
    return true;
}

/// @brief Ayrıştırılan geçici .bsd özellik çifti.
struct ParsedProperty {
    std::string key;
    std::string value;
};

/// @brief Ayrıştırılan geçici .bsd bileşen bloğu (ağaç düzleştirme öncesi).
struct ParsedBsdBlock {
    std::string kind;
    std::string name;
    std::vector<ParsedProperty> properties;
    std::vector<ParsedBsdBlock> children;
};

/// @brief Ayrıştırılmış geçici .bsd belge modeli.
struct ParsedBsdAst {
    std::unordered_map<std::string, std::vector<ParsedProperty>> styles;
    std::vector<ParsedBsdBlock> root_blocks;
};

/**
 * @brief  Token akışı üzerinde özyinelemeli iniş (recursive-descent) .bsd ayrıştırıcısı.
 * @note   Hem çok satırlı Boost v1.0 (.bsd), hem virgül/noktalı-virgül ayraçlı satır içi
 *         yazım hem de geriye dönük v0.1 (`style` / `component`) bloklarını destekler.
 */
class BsdParser {
public:
    explicit BsdParser(const std::vector<BsdToken>& tokens) noexcept
        : m_tokens(tokens) {}

    bool ParseDocument(ParsedBsdAst& out_ast) {
        while (!Check(BsdTokKind::EndOfFile)) {
            SkipSeparators();
            if (Check(BsdTokKind::EndOfFile)) {
                break;
            }

            if (!Check(BsdTokKind::Word)) {
                return false;
            }

            const std::string lower_kw = ToLowerAscii(Current().text);
            if (lower_kw == "style") {
                if (!ParseStyleBlock(out_ast)) {
                    return false;
                }
                continue;
            }

            ParsedBsdBlock block;
            if (!ParseUiBlock(block, 0u)) {
                return false;
            }
            out_ast.root_blocks.push_back(std::move(block));
        }
        return true;
    }

private:
    const std::vector<BsdToken>& m_tokens;
    size_t m_pos = 0u;

    const BsdToken& Current() const noexcept {
        return (m_pos < m_tokens.size()) ? m_tokens[m_pos] : m_tokens.back();
    }

    const BsdToken& Peek(size_t offset) const noexcept {
        const size_t idx = m_pos + offset;
        return (idx < m_tokens.size()) ? m_tokens[idx] : m_tokens.back();
    }

    bool Check(BsdTokKind kind) const noexcept {
        return Current().kind == kind;
    }

    const BsdToken& Advance() noexcept {
        const BsdToken& tok = Current();
        if (m_pos + 1u < m_tokens.size()) {
            ++m_pos;
        }
        return tok;
    }

    void SkipNewlines() noexcept {
        while (Check(BsdTokKind::Newline)) {
            Advance();
        }
    }

    void SkipSeparators() noexcept {
        while (Check(BsdTokKind::Newline) ||
               Check(BsdTokKind::Semicolon) ||
               Check(BsdTokKind::Comma)) {
            Advance();
        }
    }

    static bool IsValidWordIdentifier(std::string_view text) noexcept {
        if (text.empty() || !IsIdentStartChar(text.front())) {
            return false;
        }
        for (char ch : text) {
            if (!IsIdentPartChar(ch, true)) {
                return false;
            }
        }
        return true;
    }

    bool ParseStyleBlock(ParsedBsdAst& out_ast) {
        Advance(); // 'style'
        if (!Check(BsdTokKind::Word) || !IsValidWordIdentifier(Current().text)) {
            return false;
        }
        const std::string style_name = Advance().text;
        SkipNewlines();
        if (!Check(BsdTokKind::LBrace)) {
            return false;
        }
        Advance(); // '{'

        std::vector<ParsedProperty> props;
        while (!Check(BsdTokKind::RBrace) && !Check(BsdTokKind::EndOfFile)) {
            SkipSeparators();
            if (Check(BsdTokKind::RBrace) || Check(BsdTokKind::EndOfFile)) {
                break;
            }
            ParsedProperty prop;
            if (!ParseProperty(prop)) {
                return false;
            }
            props.push_back(std::move(prop));
        }

        if (!Check(BsdTokKind::RBrace)) {
            return false;
        }
        Advance(); // '}'
        out_ast.styles[style_name] = std::move(props);
        return true;
    }

    bool ParseUiBlock(ParsedBsdBlock& out_block, size_t depth) {
        if (depth >= kMaxBsdNestingDepth) {
            return false;
        }
        if (!Check(BsdTokKind::Word) || !IsValidWordIdentifier(Current().text)) {
            return false;
        }

        const std::string first = Advance().text;
        const std::string first_lower = ToLowerAscii(first);
        std::string second;

        if (Check(BsdTokKind::Word)) {
            if (!IsValidWordIdentifier(Current().text)) {
                return false;
            }
            second = Advance().text;
            SkipNewlines();
            if (!Check(BsdTokKind::LBrace)) {
                return false;
            }
            out_block.kind = first;
            out_block.name = second;
        } else {
            // `screen` mutlaka bir ekran adı taşımalıdır (Compiler.dll kuralıyla uyumlu).
            if (first_lower == "screen" || first_lower == "component") {
                return false;
            }
            SkipNewlines();
            if (!Check(BsdTokKind::LBrace)) {
                return false;
            }
            out_block.kind = first;
            out_block.name.clear();
        }

        Advance(); // '{'

        while (!Check(BsdTokKind::RBrace) && !Check(BsdTokKind::EndOfFile)) {
            SkipSeparators();
            if (Check(BsdTokKind::RBrace) || Check(BsdTokKind::EndOfFile)) {
                break;
            }

            // Özellik satırı: anahtar: değer
            if (Check(BsdTokKind::Word) && Peek(1u).kind == BsdTokKind::Colon) {
                ParsedProperty prop;
                if (!ParseProperty(prop)) {
                    return false;
                }
                out_block.properties.push_back(std::move(prop));
                continue;
            }

            // İç içe çocuk bileşen bloğu: panel/button/label/input/box ... { ... }
            if (Check(BsdTokKind::Word)) {
                ParsedBsdBlock child;
                if (!ParseUiBlock(child, depth + 1u)) {
                    return false;
                }
                out_block.children.push_back(std::move(child));
                continue;
            }

            return false;
        }

        if (!Check(BsdTokKind::RBrace)) {
            return false;
        }
        Advance(); // '}'
        return true;
    }

    bool ParseProperty(ParsedProperty& out_prop) {
        if (!Check(BsdTokKind::Word) || !IsValidWordIdentifier(Current().text)) {
            return false;
        }
        out_prop.key = Advance().text;
        if (!Check(BsdTokKind::Colon)) {
            return false;
        }
        Advance(); // ':'

        std::string value;
        bool has_any_token = false;
        int32_t paren_depth = 0;
        BsdTokKind prev_kind = BsdTokKind::EndOfFile;

        while (!Check(BsdTokKind::EndOfFile) &&
               !Check(BsdTokKind::Newline) &&
               !Check(BsdTokKind::Semicolon) &&
               !Check(BsdTokKind::RBrace)) {
            // Parantez dışındaki virgül satır içi özellik ayıracıdır; (32, 96) içindeki virgül korunur.
            if (Check(BsdTokKind::Comma) && paren_depth == 0) {
                break;
            }
            if (Check(BsdTokKind::LBrace)) {
                return false;
            }

            const BsdToken& tok = Advance();
            if (tok.kind == BsdTokKind::LParen) {
                ++paren_depth;
            } else if (tok.kind == BsdTokKind::RParen) {
                --paren_depth;
                if (paren_depth < 0) {
                    return false;
                }
            }

            if (has_any_token) {
                const bool suppress_space =
                    prev_kind == BsdTokKind::LParen ||
                    tok.kind == BsdTokKind::RParen ||
                    tok.kind == BsdTokKind::Comma;
                if (!suppress_space) {
                    value.push_back(' ');
                }
            }
            value.append(tok.text);
            has_any_token = true;
            prev_kind = tok.kind;
        }

        // Açık kalmış parantez veya boş özellik değeri sözdizimi hatası olarak reddedilir.
        if (!has_any_token || paren_depth != 0) {
            return false;
        }

        out_prop.value = std::move(value);
        if (Check(BsdTokKind::Semicolon) || Check(BsdTokKind::Comma)) {
            Advance();
        }
        return true;
    }
};

// =============================================================================
// 7. Ayrıştırılan .bsd AST -> BoostDesignerWidget Düzleştirme ve Yerleşim Çözümü
// =============================================================================

/// @brief Bilinen .bsd bileşen türünü BoostWidgetKind değerine eşler; bilinmiyorsa -1 döner.
int32_t MapBsdKindToWidgetKind(std::string_view kind_text) noexcept {
    const std::string lower = ToLowerAscii(kind_text);
    if (lower == "panel" || lower == "component") return BOOST_WIDGET_PANEL;
    if (lower == "button")                        return BOOST_WIDGET_BUTTON;
    if (lower == "label")                         return BOOST_WIDGET_LABEL;
    if (lower == "input")                         return BOOST_WIDGET_INPUT;
    if (lower == "box")                           return BOOST_WIDGET_BOX;
    return -1;
}

/// @brief Ebeveyn bileşenin otomatik yerleştirme (auto-flow) bağlamı (konumsuz v0.1 düğümler için).
struct LayoutContext {
    int32_t origin_x = 0;
    int32_t origin_y = 0;
    int32_t avail_w = kDefaultScreenWidth;
    int32_t avail_h = kDefaultScreenHeight;
    int32_t cursor_x = 16;
    int32_t cursor_y = 16;
    int32_t gap = 8;
    bool is_row = false;
};

/**
 * @brief  Tek bir özellik listesini ekran meta verilerine uygular.
 */
void ApplyScreenProperties(
    const std::vector<ParsedProperty>& props,
    const std::unordered_map<std::string, std::vector<ParsedProperty>>& styles,
    DesignerSnapshot& out_snap,
    bool allow_style_lookup
) {
    // Önce varsa referans verilen style bloğu varsayılan olarak uygulanır.
    if (allow_style_lookup) {
        for (const ParsedProperty& p : props) {
            if (ToLowerAscii(p.key) == "style") {
                const auto it = styles.find(p.value);
                if (it != styles.end()) {
                    ApplyScreenProperties(it->second, styles, out_snap, false);
                }
            }
        }
    }

    for (const ParsedProperty& p : props) {
        const std::string key = ToLowerAscii(p.key);
        if (key == "size") {
            int32_t w = 0;
            int32_t h = 0;
            if (ParseDimensionPair(p.value, w, h)) {
                if (w > 0) out_snap.screen_w = SafeScreenWidth(w);
                if (h > 0) out_snap.screen_h = SafeScreenHeight(h);
            }
        } else if (key == "width") {
            int32_t w = 0;
            if (ParseSignedInt32(p.value, w) && w > 0) {
                out_snap.screen_w = SafeScreenWidth(w);
            }
        } else if (key == "height") {
            int32_t h = 0;
            if (ParseSignedInt32(p.value, h) && h > 0) {
                out_snap.screen_h = SafeScreenHeight(h);
            }
        } else if (key == "theme" || key == "fill" || key == "background") {
            uint32_t rgb = 0u;
            if (ParseHexColor(p.value, rgb)) {
                out_snap.screen_theme_rgb = rgb;
            }
        } else if (key == "header" || key == "title") {
            out_snap.screen_header = p.value;
        }
    }
}

/// @brief Ayrıştırılan bileşen özelliklerinin hangi alanları açıkça belirttiğini izler.
struct WidgetParseFlags {
    bool has_x = false;
    bool has_y = false;
    bool has_w = false;
    bool has_h = false;
    bool has_radius = false;
    bool has_layout_row = false;
    int32_t gap = 8;
    int32_t pad_x = 16;
    int32_t pad_y = 8;
};

/**
 * @brief  Özellik listesini hedef BoostDesignerWidget kaydına işler.
 */
void ApplyWidgetProperties(
    const std::vector<ParsedProperty>& props,
    const std::unordered_map<std::string, std::vector<ParsedProperty>>& styles,
    BoostDesignerWidget& w,
    WidgetParseFlags& flags,
    bool allow_style_lookup
) {
    if (allow_style_lookup) {
        for (const ParsedProperty& p : props) {
            if (ToLowerAscii(p.key) == "style") {
                const auto it = styles.find(p.value);
                if (it != styles.end()) {
                    ApplyWidgetProperties(it->second, styles, w, flags, false);
                }
            }
        }
    }

    for (const ParsedProperty& p : props) {
        const std::string key = ToLowerAscii(p.key);
        if (key == "at" || key == "pos" || key == "position") {
            int32_t x = 0;
            int32_t y = 0;
            if (ParseCoordTuple(p.value, x, y)) {
                w.x = ClampCoord(x);
                w.y = ClampCoord(y);
                flags.has_x = true;
                flags.has_y = true;
            }
        } else if (key == "x") {
            int32_t x = 0;
            if (ParseSignedInt32(p.value, x)) {
                w.x = ClampCoord(x);
                flags.has_x = true;
            }
        } else if (key == "y") {
            int32_t y = 0;
            if (ParseSignedInt32(p.value, y)) {
                w.y = ClampCoord(y);
                flags.has_y = true;
            }
        } else if (key == "size") {
            int32_t bw = 0;
            int32_t bh = 0;
            if (ParseDimensionPair(p.value, bw, bh)) {
                if (bw > 0 && bw <= kMaxDimension) {
                    w.w = bw;
                    flags.has_w = true;
                }
                if (bh > 0 && bh <= kMaxDimension) {
                    w.h = bh;
                    flags.has_h = true;
                }
            }
        } else if (key == "width") {
            int32_t bw = 0;
            if (ParseSignedInt32(p.value, bw) && bw > 0 && bw <= kMaxDimension) {
                w.w = bw;
                flags.has_w = true;
            }
        } else if (key == "height") {
            int32_t bh = 0;
            if (ParseSignedInt32(p.value, bh) && bh > 0 && bh <= kMaxDimension) {
                w.h = bh;
                flags.has_h = true;
            }
        } else if (key == "fill" || key == "background" || key == "theme") {
            uint32_t rgb = 0u;
            if (ParseHexColor(p.value, rgb)) {
                w.fill_rgb = rgb;
            }
        } else if (key == "color" || key == "text_color" || key == "text-color") {
            uint32_t rgb = 0u;
            if (ParseHexColor(p.value, rgb)) {
                w.text_rgb = rgb;
            }
        } else if (key == "radius" || key == "border_radius" || key == "border-radius") {
            int32_t r = 0;
            if (ParseSignedInt32(p.value, r)) {
                w.radius = std::max(0, r);
                flags.has_radius = true;
            }
        } else if (key == "font_size" || key == "font-size") {
            int32_t fs = kDefaultFontSize;
            if (ParseSignedInt32(p.value, fs)) {
                w.font_size = std::clamp(fs, 6, 144);
            }
        } else if (key == "label" || key == "text" || key == "title" || key == "placeholder") {
            CopyToFixedField(w.text, p.value);
        } else if (key == "dock") {
            SanitizeDockField(w.dock, p.value);
        } else if (key == "layout") {
            flags.has_layout_row = (ToLowerAscii(TrimAscii(p.value)) == "row");
        } else if (key == "gap") {
            int32_t g = 8;
            if (ParseSignedInt32(p.value, g) && g >= 0 && g <= 256) {
                flags.gap = g;
            }
        } else if (key == "padding") {
            int32_t first_pad = 0;
            size_t consumed = 0u;
            if (ParseSignedInt32(p.value, first_pad, &consumed) && first_pad >= 0 && first_pad <= 256) {
                flags.pad_y = first_pad;
                int32_t second_pad = 0;
                if (consumed < p.value.size() && ParseSignedInt32(p.value.substr(consumed), second_pad) &&
                    second_pad >= 0 && second_pad <= 256) {
                    flags.pad_x = second_pad;
                } else {
                    flags.pad_x = first_pad;
                }
            }
        }
    }
}

/**
 * @brief  Ayrıştırılan bileşen alt ağacını z-sırasını koruyarak düz widget listesine ekler.
 *         Dock yerleşimi (top/bottom/left/right/fill) ve açık konumu olmayan çocuklar için
 *         temiz 4px/8px ızgara tabanlı otomatik konumlandırma uygular.
 */
bool FlattenParsedBlock(
    const ParsedBsdBlock& block,
    const std::unordered_map<std::string, std::vector<ParsedProperty>>& styles,
    LayoutContext& parent_ctx,
    DesignerSnapshot& out_snap,
    size_t depth
) {
    if (depth >= kMaxBsdNestingDepth) {
        return false;
    }

    const int32_t kind = MapBsdKindToWidgetKind(block.kind);
    if (kind < 0) {
        return false;
    }

    const WidgetDefaults def = GetWidgetDefaults(kind);
    BoostDesignerWidget w{};
    w.id = AllocateNextWidgetId(out_snap.widgets, out_snap.next_widget_id);
    w.kind = kind;
    w.x = 0;
    w.y = 0;
    w.w = def.width;
    w.h = def.height;
    w.fill_rgb = def.fill_rgb;
    w.text_rgb = def.text_rgb;
    w.radius = def.radius;
    w.font_size = def.font_size;
    CopyToFixedField(w.text, def.default_text);

    if (block.name.empty()) {
        const std::string auto_name = GenerateUniqueWidgetName(out_snap.widgets, def.name_prefix, 1u);
        CopyToFixedField(w.name, auto_name);
    } else {
        const std::string sanitized = SanitizeIdentifier(block.name, def.name_prefix);
        if (WidgetNameExists(out_snap.widgets, sanitized)) {
            const std::string unique = DeriveDuplicateName(out_snap.widgets, sanitized, kind);
            CopyToFixedField(w.name, unique);
        } else {
            CopyToFixedField(w.name, sanitized);
        }
    }

    WidgetParseFlags flags{};
    ApplyWidgetProperties(block.properties, styles, w, flags, true);

    const std::string_view dock = ReadFixedField(w.dock);
    if (!dock.empty() && !flags.has_radius) {
        // Kenara kenetlenen (docked) paneller açık radius verilmediyse keskin köşeli (0px) başlar.
        w.radius = 0;
    }
    if (dock == "top") {
        if (!flags.has_x) w.x = parent_ctx.origin_x;
        if (!flags.has_y) w.y = parent_ctx.origin_y;
        if (!flags.has_w) w.w = std::max(kMinWidgetWidth, parent_ctx.avail_w);
        if (!flags.has_h) w.h = 48;
    } else if (dock == "bottom") {
        if (!flags.has_w) w.w = std::max(kMinWidgetWidth, parent_ctx.avail_w);
        if (!flags.has_h) w.h = 48;
        if (!flags.has_x) w.x = parent_ctx.origin_x;
        if (!flags.has_y) w.y = ClampCoord(static_cast<int64_t>(parent_ctx.origin_y) + parent_ctx.avail_h - w.h);
    } else if (dock == "left") {
        if (!flags.has_x) w.x = parent_ctx.origin_x;
        if (!flags.has_y) w.y = parent_ctx.origin_y;
        if (!flags.has_w) w.w = 240;
        if (!flags.has_h) w.h = std::max(kMinWidgetHeight, parent_ctx.avail_h);
    } else if (dock == "right") {
        if (!flags.has_w) w.w = 240;
        if (!flags.has_h) w.h = std::max(kMinWidgetHeight, parent_ctx.avail_h);
        if (!flags.has_x) w.x = ClampCoord(static_cast<int64_t>(parent_ctx.origin_x) + parent_ctx.avail_w - w.w);
        if (!flags.has_y) w.y = parent_ctx.origin_y;
    } else if (dock == "fill") {
        if (!flags.has_x) w.x = parent_ctx.origin_x;
        if (!flags.has_y) w.y = parent_ctx.origin_y;
        if (!flags.has_w) w.w = std::max(kMinWidgetWidth, parent_ctx.avail_w);
        if (!flags.has_h) w.h = std::max(kMinWidgetHeight, parent_ctx.avail_h);
    } else if (!flags.has_x && !flags.has_y) {
        // Açık `at:` veya `dock:` belirtilmeyen eski v0.1/esnek düğümler üst kap içine hizalanır.
        if (kind == BOOST_WIDGET_PANEL && !flags.has_w) {
            w.w = std::max(kMinWidgetWidth, parent_ctx.avail_w);
        }
        w.x = ClampCoord(parent_ctx.cursor_x);
        w.y = ClampCoord(parent_ctx.cursor_y);
        if (parent_ctx.is_row) {
            parent_ctx.cursor_x = ClampCoord(static_cast<int64_t>(parent_ctx.cursor_x) + w.w + parent_ctx.gap);
        } else {
            parent_ctx.cursor_y = ClampCoord(static_cast<int64_t>(parent_ctx.cursor_y) + w.h + parent_ctx.gap);
        }
    }

    // Minimum 24x20 boyut koruması ve aktif ekran sınırları içinde temiz kırpma uygulanır.
    ClampWidgetToScreen(w, out_snap.screen_w, out_snap.screen_h);

    // Ebeveyn bileşen çocuklardan önce listeye eklenir; böylece çocuklar üst z-katmanında çizilir.
    out_snap.widgets.push_back(w);

    if (!block.children.empty()) {
        LayoutContext child_ctx{};
        child_ctx.origin_x = w.x;
        child_ctx.origin_y = w.y;
        child_ctx.avail_w = w.w;
        child_ctx.avail_h = w.h;
        child_ctx.cursor_x = ClampCoord(static_cast<int64_t>(w.x) + flags.pad_x);
        child_ctx.cursor_y = ClampCoord(static_cast<int64_t>(w.y) + flags.pad_y);
        child_ctx.gap = flags.gap;
        child_ctx.is_row = flags.has_layout_row;

        for (const ParsedBsdBlock& child : block.children) {
            if (!FlattenParsedBlock(child, styles, child_ctx, out_snap, depth + 1u)) {
                return false;
            }
        }
    }

    return true;
}

// =============================================================================
// 8. .bsd Kod Üreticisi (Export)
// =============================================================================

/**
 * @brief  Tasarımcı belgesini temiz, 4 boşluk girintili, Compiler.dll ile %100 uyumlu
 *         özgün Boost .bsd kaynak koduna dönüştürür.
 */
std::string BuildExportedBsd(const BoostDesignerDoc& doc) {
    std::ostringstream oss;
    const std::string safe_screen = SanitizeIdentifier(doc.screen_name, "AnaPencere");
    const int32_t safe_sw = SafeScreenWidth(doc.screen_w);
    const int32_t safe_sh = SafeScreenHeight(doc.screen_h);

    oss << "screen " << safe_screen << " {\n";
    oss << "    size: " << safe_sw << "x" << safe_sh << "\n";
    oss << "    theme: " << FormatHexRgb(doc.screen_theme_rgb) << "\n";
    // Boş ekran başlığı dahi yeniden yüklemede varsayılana dönmesin diye açıkça yazılır.
    oss << "    header: \"" << EscapeBsdString(doc.screen_header) << "\"\n";

    for (const BoostDesignerWidget& w : doc.widgets) {
        const WidgetDefaults def = GetWidgetDefaults(w.kind);
        const char* kind_kw = WidgetKindToBsdKeyword(w.kind);
        const std::string fallback_name = std::string(def.name_prefix) + std::to_string(w.id);
        const std::string safe_name = SanitizeIdentifier(ReadFixedField(w.name), fallback_name);
        const std::string_view text = ReadFixedField(w.text);
        const std::string_view dock = ReadFixedField(w.dock);

        const bool has_textual_role =
            (w.kind == BOOST_WIDGET_BUTTON || w.kind == BOOST_WIDGET_LABEL || w.kind == BOOST_WIDGET_INPUT);

        oss << "\n";
        oss << "    " << kind_kw << " " << safe_name << " {\n";

        if (!text.empty() || has_textual_role) {
            // Butonlar için özgün Boost .bsd sözleşmesine uygun olarak `label:`, diğerlerinde `text:` yazılır.
            // Metin rollü bileşenlerde boş metin ("") dahi kayıpsız round-trip için korunur.
            const char* text_key = (w.kind == BOOST_WIDGET_BUTTON) ? "label" : "text";
            oss << "        " << text_key << ": \"" << EscapeBsdString(text) << "\"\n";
        }

        if (!dock.empty()) {
            oss << "        dock: " << dock << "\n";
        }

        // Kayıpsız gidiş-dönüş (lossless round-trip) ve sample.bsd uyumluluğu için
        // açık konum ve boyut her bileşende 4-boşluk girintiyle üretilir.
        oss << "        at: (" << w.x << ", " << w.y << ")\n";
        oss << "        size: " << w.w << "x" << w.h << "\n";

        if (w.kind != BOOST_WIDGET_LABEL || w.fill_rgb != 0u) {
            oss << "        fill: " << FormatHexRgb(w.fill_rgb) << "\n";
        }

        if (has_textual_role || !text.empty() || w.text_rgb != def.text_rgb) {
            oss << "        color: " << FormatHexRgb(w.text_rgb) << "\n";
        }

        if (w.kind != BOOST_WIDGET_LABEL || w.radius > 0) {
            oss << "        radius: " << w.radius << "\n";
        }

        if (has_textual_role || !text.empty() || w.font_size != def.font_size) {
            oss << "        font_size: " << w.font_size << "\n";
        }

        oss << "    }\n";
    }

    oss << "}\n";
    return oss.str();
}

} // namespace

// =============================================================================
// 9. C-ABI Dışa Aktarılan Fonksiyon Gerçekleştirmeleri (İstisna Kalkanlı)
// =============================================================================

BOOST_EXTERN_C_BEGIN

BOOST_DESIGNER_API BoostDesignerHandle boost_designer_create(void) {
    try {
        // Başlatma sırasında olası std::bad_alloc istisnasında bellek sızıntısını
        // önlemek için önce unique_ptr üzerinde kurulur, yalnızca dönüşte serbest bırakılır.
        auto doc = std::make_unique<BoostDesignerDoc>();
        doc->widgets.reserve(16u);
        return doc.release();
    } catch (...) {
        return nullptr;
    }
}

BOOST_DESIGNER_API void boost_designer_destroy(BoostDesignerHandle doc) {
    if (doc == nullptr) {
        return;
    }
    try {
        delete doc;
    } catch (...) {
        // Yıkım yolundan DLL sınırına asla C++ istisnası sızdırılmaz.
    }
}

BOOST_DESIGNER_API int32_t boost_designer_load_bsd(
    BoostDesignerHandle doc,
    const char* bsd_source
) {
    if (doc == nullptr || bsd_source == nullptr) {
        return kErrInvalidArg;
    }
    try {
        std::vector<BsdToken> tokens;
        if (!TokenizeBsd(std::string_view(bsd_source), tokens)) {
            return kErrParseSyntax;
        }

        ParsedBsdAst ast;
        BsdParser parser(tokens);
        if (!parser.ParseDocument(ast)) {
            return kErrParseSyntax;
        }

        // Atomik yükleme: Tüm ayrıştırma ve yerleşim hesabı geçici bir anlık görüntüde tamamlanır;
        // sözdizimi hatasında kullanıcının tuvaldeki mevcut belgesi asla bozulmaz.
        DesignerSnapshot parsed_snap{};
        parsed_snap.next_widget_id = 1u;
        parsed_snap.active_widget_id = 0u;

        bool screen_meta_loaded = false;
        LayoutContext root_ctx{};
        root_ctx.origin_x = 0;
        root_ctx.origin_y = 0;
        root_ctx.avail_w = parsed_snap.screen_w;
        root_ctx.avail_h = parsed_snap.screen_h;
        root_ctx.cursor_x = 0;
        root_ctx.cursor_y = 0;
        root_ctx.gap = 8;
        root_ctx.is_row = false;

        for (const ParsedBsdBlock& root : ast.root_blocks) {
            const std::string root_kind = ToLowerAscii(root.kind);
            if (!screen_meta_loaded && (root_kind == "screen" || root_kind == "component")) {
                screen_meta_loaded = true;
                parsed_snap.screen_name = SanitizeIdentifier(root.name, "AnaPencere");
                ApplyScreenProperties(root.properties, ast.styles, parsed_snap, true);

                root_ctx.origin_x = 0;
                root_ctx.origin_y = 0;
                root_ctx.avail_w = parsed_snap.screen_w;
                root_ctx.avail_h = parsed_snap.screen_h;
                root_ctx.cursor_x = 0;
                root_ctx.cursor_y = 0;

                for (const ParsedBsdBlock& child : root.children) {
                    if (!FlattenParsedBlock(child, ast.styles, root_ctx, parsed_snap, 1u)) {
                        return kErrParseSyntax;
                    }
                }
            } else {
                if (!FlattenParsedBlock(root, ast.styles, root_ctx, parsed_snap, 0u)) {
                    return kErrParseSyntax;
                }
            }
        }

        RestoreSnapshot(*doc, std::move(parsed_snap));
        doc->undo_stack.clear();
        doc->redo_stack.clear();
        return kOk;
    } catch (...) {
        return kErrInternal;
    }
}

BOOST_DESIGNER_API int32_t boost_designer_export_bsd(
    BoostDesignerHandle doc,
    char* out_buf,
    size_t cap
) {
    if (doc == nullptr || out_buf == nullptr || cap == 0u) {
        return kErrInvalidArg;
    }
    try {
        const std::string output = BuildExportedBsd(*doc);
        if (output.size() + 1u > cap) {
            out_buf[0] = '\0';
            return kErrBufferTooSmall;
        }
        if (!output.empty()) {
            std::memcpy(out_buf, output.data(), output.size());
        }
        out_buf[output.size()] = '\0';
        return kOk;
    } catch (...) {
        out_buf[0] = '\0';
        return kErrInternal;
    }
}

BOOST_DESIGNER_API uint32_t boost_designer_add_widget(
    BoostDesignerHandle doc,
    int32_t kind,
    const char* name,
    int32_t x,
    int32_t y,
    int32_t w,
    int32_t h
) {
    if (doc == nullptr || !IsValidWidgetKind(kind) || w < 0 || h < 0) {
        return 0u;
    }
    try {
        const WidgetDefaults def = GetWidgetDefaults(kind);

        BoostDesignerWidget widget{};
        widget.kind = kind;
        widget.x = ClampCoord(static_cast<int64_t>(x));
        widget.y = ClampCoord(static_cast<int64_t>(y));
        widget.w = (w == 0) ? def.width : std::min(w, kMaxDimension);
        widget.h = (h == 0) ? def.height : std::min(h, kMaxDimension);
        widget.fill_rgb = def.fill_rgb;
        widget.text_rgb = def.text_rgb;
        widget.radius = def.radius;
        widget.font_size = def.font_size;
        CopyToFixedField(widget.text, def.default_text);
        widget.dock[0] = '\0';

        // Minimum 24x20 boyut koruması ve aktif ekran sınırları (screen_w x screen_h) içinde kırpma.
        ClampWidgetToScreen(widget, doc->screen_w, doc->screen_h);

        std::string resolved_name;
        if (name != nullptr && name[0] != '\0') {
            const std::string sanitized = SanitizeIdentifier(std::string_view(name), def.name_prefix);
            if (WidgetNameExists(doc->widgets, sanitized)) {
                resolved_name = DeriveDuplicateName(doc->widgets, sanitized, kind);
            } else {
                resolved_name = sanitized;
            }
        } else {
            resolved_name = GenerateUniqueWidgetName(doc->widgets, def.name_prefix, 1u);
        }
        CopyToFixedField(widget.name, resolved_name);

        // Güçlü istisna güvenliği: Bellek ayırma ve anlık görüntü yakalama belge mutasyonundan önce yapılır.
        DesignerSnapshot undo_snap = CaptureSnapshot(*doc);
        doc->widgets.reserve(doc->widgets.size() + 1u);
        CommitUndoSnapshot(*doc, std::move(undo_snap));

        widget.id = AllocateNextWidgetId(doc->widgets, doc->next_widget_id);
        doc->widgets.push_back(widget);
        doc->active_widget_id = widget.id;
        return widget.id;
    } catch (...) {
        return 0u;
    }
}

BOOST_DESIGNER_API int32_t boost_designer_remove_widget(
    BoostDesignerHandle doc,
    uint32_t id
) {
    if (doc == nullptr || id == 0u) {
        return kErrInvalidArg;
    }
    try {
        const size_t idx = FindWidgetIndexById(doc->widgets, id);
        if (idx == std::numeric_limits<size_t>::max()) {
            return kErrNotFound;
        }

        PushUndoSnapshot(*doc);
        // Z-sırası kararlılığı: Yalnızca hedef öğe silinir, kalan tüm bileşenlerin sırası korunur.
        doc->widgets.erase(doc->widgets.begin() + static_cast<std::ptrdiff_t>(idx));
        if (doc->active_widget_id == id) {
            doc->active_widget_id = 0u;
        }
        return kOk;
    } catch (...) {
        return kErrInternal;
    }
}

BOOST_DESIGNER_API uint32_t boost_designer_duplicate_widget(
    BoostDesignerHandle doc,
    uint32_t id
) {
    if (doc == nullptr || id == 0u) {
        return 0u;
    }
    try {
        const size_t src_idx = FindWidgetIndexById(doc->widgets, id);
        if (src_idx == std::numeric_limits<size_t>::max()) {
            return 0u;
        }

        const BoostDesignerWidget src = doc->widgets[src_idx];
        BoostDesignerWidget copy = src;
        copy.x = ClampCoord(static_cast<int64_t>(src.x) + kDuplicateOffsetPx);
        copy.y = ClampCoord(static_cast<int64_t>(src.y) + kDuplicateOffsetPx);
        // Kopyalanan bileşen (+16, +16) ofsetinde serbestçe konumlanabilsin diye dock temizlenir.
        copy.dock[0] = '\0';
        // Ekran köşesine yakın kopyalamalarda bileşenin tuval dışına taşması engellenir.
        ClampWidgetToScreen(copy, doc->screen_w, doc->screen_h);

        const std::string dup_name = DeriveDuplicateName(doc->widgets, ReadFixedField(src.name), src.kind);
        CopyToFixedField(copy.name, dup_name);

        DesignerSnapshot undo_snap = CaptureSnapshot(*doc);
        doc->widgets.reserve(doc->widgets.size() + 1u);
        CommitUndoSnapshot(*doc, std::move(undo_snap));

        copy.id = AllocateNextWidgetId(doc->widgets, doc->next_widget_id);
        doc->widgets.push_back(copy);
        doc->active_widget_id = copy.id;
        return copy.id;
    } catch (...) {
        return 0u;
    }
}

BOOST_DESIGNER_API int32_t boost_designer_move_widget(
    BoostDesignerHandle doc,
    uint32_t id,
    int32_t dx,
    int32_t dy,
    int32_t snap_grid
) {
    if (doc == nullptr || id == 0u) {
        return kErrInvalidArg;
    }
    try {
        const size_t idx = FindWidgetIndexById(doc->widgets, id);
        if (idx == std::numeric_limits<size_t>::max()) {
            return kErrNotFound;
        }

        if (dx == 0 && dy == 0) {
            doc->active_widget_id = id;
            return kOk;
        }

        const BoostDesignerWidget& cur = doc->widgets[idx];
        const int32_t safe_sw = SafeScreenWidth(doc->screen_w);
        const int32_t safe_sh = SafeScreenHeight(doc->screen_h);
        const int32_t safe_w = std::clamp(cur.w, kMinWidgetWidth, safe_sw);
        const int32_t safe_h = std::clamp(cur.h, kMinWidgetHeight, safe_sh);
        const int64_t max_x = static_cast<int64_t>(std::max(0, safe_sw - safe_w));
        const int64_t max_y = static_cast<int64_t>(std::max(0, safe_sh - safe_h));

        const int64_t target_x = SnapToGrid(static_cast<int64_t>(cur.x) + static_cast<int64_t>(dx), snap_grid);
        const int64_t target_y = SnapToGrid(static_cast<int64_t>(cur.y) + static_cast<int64_t>(dy), snap_grid);
        const int32_t clamped_x = static_cast<int32_t>(std::clamp<int64_t>(target_x, 0, max_x));
        const int32_t clamped_y = static_cast<int32_t>(std::clamp<int64_t>(target_y, 0, max_y));

        if (clamped_x == cur.x && clamped_y == cur.y && safe_w == cur.w && safe_h == cur.h) {
            doc->active_widget_id = id;
            return kOk;
        }

        PushUndoSnapshot(*doc);
        doc->widgets[idx].x = clamped_x;
        doc->widgets[idx].y = clamped_y;
        doc->widgets[idx].w = safe_w;
        doc->widgets[idx].h = safe_h;
        doc->active_widget_id = id;
        return kOk;
    } catch (...) {
        return kErrInternal;
    }
}

BOOST_DESIGNER_API int32_t boost_designer_resize_widget(
    BoostDesignerHandle doc,
    uint32_t id,
    int32_t handle_index,
    int32_t dx,
    int32_t dy,
    int32_t snap_grid
) {
    if (doc == nullptr || id == 0u || handle_index < 0 || handle_index > 7) {
        return kErrInvalidArg;
    }
    try {
        const size_t idx = FindWidgetIndexById(doc->widgets, id);
        if (idx == std::numeric_limits<size_t>::max()) {
            return kErrNotFound;
        }

        if (dx == 0 && dy == 0) {
            doc->active_widget_id = id;
            return kOk;
        }

        const int64_t screen_w = static_cast<int64_t>(SafeScreenWidth(doc->screen_w));
        const int64_t screen_h = static_cast<int64_t>(SafeScreenHeight(doc->screen_h));

        const BoostDesignerWidget& cur = doc->widgets[idx];
        int64_t left = std::clamp<int64_t>(static_cast<int64_t>(cur.x), 0, screen_w - kMinWidgetWidth);
        int64_t top = std::clamp<int64_t>(static_cast<int64_t>(cur.y), 0, screen_h - kMinWidgetHeight);
        int64_t right = std::clamp<int64_t>(
            static_cast<int64_t>(cur.x) + static_cast<int64_t>(cur.w),
            left + kMinWidgetWidth,
            screen_w
        );
        int64_t bottom = std::clamp<int64_t>(
            static_cast<int64_t>(cur.y) + static_cast<int64_t>(cur.h),
            top + kMinWidgetHeight,
            screen_h
        );

        // Tutamaç indeksine göre yalnızca hareket eden kenarlar kaydırılır; karşı kenar sabit (anchored) kalır.
        const bool moves_left = (handle_index == 0 || handle_index == 6 || handle_index == 7);
        const bool moves_right = (handle_index == 2 || handle_index == 3 || handle_index == 4);
        const bool moves_top = (handle_index == 0 || handle_index == 1 || handle_index == 2);
        const bool moves_bottom = (handle_index == 4 || handle_index == 5 || handle_index == 6);

        if (moves_left) {
            const int64_t cand = SnapToGrid(left + static_cast<int64_t>(dx), snap_grid);
            left = std::clamp<int64_t>(cand, 0, right - static_cast<int64_t>(kMinWidgetWidth));
        }
        if (moves_right) {
            const int64_t cand = SnapToGrid(right + static_cast<int64_t>(dx), snap_grid);
            right = std::clamp<int64_t>(cand, left + static_cast<int64_t>(kMinWidgetWidth), screen_w);
        }
        if (moves_top) {
            const int64_t cand = SnapToGrid(top + static_cast<int64_t>(dy), snap_grid);
            top = std::clamp<int64_t>(cand, 0, bottom - static_cast<int64_t>(kMinWidgetHeight));
        }
        if (moves_bottom) {
            const int64_t cand = SnapToGrid(bottom + static_cast<int64_t>(dy), snap_grid);
            bottom = std::clamp<int64_t>(cand, top + static_cast<int64_t>(kMinWidgetHeight), screen_h);
        }

        const int32_t new_x = static_cast<int32_t>(left);
        const int32_t new_y = static_cast<int32_t>(top);
        const int32_t new_w = static_cast<int32_t>(std::max<int64_t>(kMinWidgetWidth, right - left));
        const int32_t new_h = static_cast<int32_t>(std::max<int64_t>(kMinWidgetHeight, bottom - top));

        if (new_x == cur.x && new_y == cur.y && new_w == cur.w && new_h == cur.h) {
            doc->active_widget_id = id;
            return kOk;
        }

        PushUndoSnapshot(*doc);
        doc->widgets[idx].x = new_x;
        doc->widgets[idx].y = new_y;
        doc->widgets[idx].w = new_w;
        doc->widgets[idx].h = new_h;
        doc->active_widget_id = id;
        return kOk;
    } catch (...) {
        return kErrInternal;
    }
}

BOOST_DESIGNER_API int32_t boost_designer_update_widget(
    BoostDesignerHandle doc,
    const BoostDesignerWidget* widget
) {
    if (doc == nullptr || widget == nullptr || widget->id == 0u ||
        !IsValidWidgetKind(widget->kind) || widget->w <= 0 || widget->h <= 0) {
        return kErrInvalidArg;
    }
    try {
        const size_t idx = FindWidgetIndexById(doc->widgets, widget->id);
        if (idx == std::numeric_limits<size_t>::max()) {
            return kErrNotFound;
        }

        const WidgetDefaults def = GetWidgetDefaults(widget->kind);
        BoostDesignerWidget sanitized{};
        sanitized.id = widget->id;
        sanitized.kind = widget->kind;
        sanitized.x = ClampCoord(static_cast<int64_t>(widget->x));
        sanitized.y = ClampCoord(static_cast<int64_t>(widget->y));
        sanitized.w = std::min(widget->w, kMaxDimension);
        sanitized.h = std::min(widget->h, kMaxDimension);
        sanitized.fill_rgb = widget->fill_rgb & 0x00FFFFFFu;
        sanitized.text_rgb = widget->text_rgb & 0x00FFFFFFu;
        sanitized.radius = std::clamp(widget->radius, 0, 512);
        sanitized.font_size = (widget->font_size > 0) ? std::clamp(widget->font_size, 6, 144) : def.font_size;

        ClampWidgetToScreen(sanitized, doc->screen_w, doc->screen_h);

        const std::string fallback_name = std::string(def.name_prefix) + std::to_string(widget->id);
        const std::string clean_name = SanitizeIdentifier(ReadFixedField(widget->name), fallback_name);
        CopyToFixedField(sanitized.name, clean_name);
        CopyToFixedField(sanitized.text, ReadFixedField(widget->text));
        SanitizeDockField(sanitized.dock, ReadFixedField(widget->dock));

        if (WidgetsEqual(doc->widgets[idx], sanitized)) {
            doc->active_widget_id = widget->id;
            return kOk;
        }

        PushUndoSnapshot(*doc);
        doc->widgets[idx] = sanitized;
        doc->active_widget_id = widget->id;
        return kOk;
    } catch (...) {
        return kErrInternal;
    }
}

BOOST_DESIGNER_API int32_t boost_designer_hit_test(
    BoostDesignerHandle doc,
    int32_t px,
    int32_t py,
    uint32_t* out_widget_id,
    int32_t* out_handle_index
) {
    if (out_widget_id != nullptr) {
        *out_widget_id = 0u;
    }
    if (out_handle_index != nullptr) {
        *out_handle_index = -1;
    }
    if (doc == nullptr) {
        return kErrInvalidArg;
    }
    try {
        // 1. Öncelik: Seçili/aktif bileşenin 6x6 boyutlandırma tutamaçları sınanır.
        //    Böylece komşu veya alt/üst katman bileşenleri seçili bileşenin tutamacını engellemez.
        const size_t active_idx = FindWidgetIndexById(doc->widgets, doc->active_widget_id);
        if (active_idx != std::numeric_limits<size_t>::max()) {
            const int32_t handle = HitTestWidgetHandles(doc->widgets[active_idx], px, py);
            if (handle >= 0) {
                if (out_widget_id != nullptr) {
                    *out_widget_id = doc->widgets[active_idx].id;
                }
                if (out_handle_index != nullptr) {
                    *out_handle_index = handle;
                }
                return 1;
            }
        }

        // 2. Öncelik: Z-sırasına göre en üstteki bileşenden en alttakine doğru önce 8 tutamaç,
        //    ardından bileşen gövdesi sınanır (salt-okunur sorgudur, seçimi bozmaz).
        for (size_t rev = doc->widgets.size(); rev > 0u; --rev) {
            const size_t idx = rev - 1u;
            const BoostDesignerWidget& w = doc->widgets[idx];

            if (idx != active_idx) {
                const int32_t handle = HitTestWidgetHandles(w, px, py);
                if (handle >= 0) {
                    if (out_widget_id != nullptr) {
                        *out_widget_id = w.id;
                    }
                    if (out_handle_index != nullptr) {
                        *out_handle_index = handle;
                    }
                    return 1;
                }
            }

            if (HitTestWidgetBody(w, px, py)) {
                if (out_widget_id != nullptr) {
                    *out_widget_id = w.id;
                }
                if (out_handle_index != nullptr) {
                    *out_handle_index = -1;
                }
                return 1;
            }
        }

        return 0;
    } catch (...) {
        return kErrInternal;
    }
}

BOOST_DESIGNER_API size_t boost_designer_widget_count(BoostDesignerHandle doc) {
    if (doc == nullptr) {
        return 0u;
    }
    try {
        return doc->widgets.size();
    } catch (...) {
        return 0u;
    }
}

BOOST_DESIGNER_API int32_t boost_designer_get_widget(
    BoostDesignerHandle doc,
    size_t index,
    BoostDesignerWidget* out_widget
) {
    if (doc == nullptr || out_widget == nullptr) {
        return kErrInvalidArg;
    }
    try {
        if (index >= doc->widgets.size()) {
            return kErrNotFound;
        }
        *out_widget = doc->widgets[index];
        return kOk;
    } catch (...) {
        return kErrInternal;
    }
}

BOOST_DESIGNER_API int32_t boost_designer_undo(BoostDesignerHandle doc) {
    if (doc == nullptr) {
        return kErrInvalidArg;
    }
    try {
        if (doc->undo_stack.empty()) {
            return 0;
        }
        doc->redo_stack.push_back(CaptureSnapshot(*doc));
        while (doc->redo_stack.size() > kMaxUndoSnapshots) {
            doc->redo_stack.pop_front();
        }
        DesignerSnapshot prev = std::move(doc->undo_stack.back());
        doc->undo_stack.pop_back();
        RestoreSnapshot(*doc, std::move(prev));
        return 1;
    } catch (...) {
        return kErrInternal;
    }
}

BOOST_DESIGNER_API int32_t boost_designer_redo(BoostDesignerHandle doc) {
    if (doc == nullptr) {
        return kErrInvalidArg;
    }
    try {
        if (doc->redo_stack.empty()) {
            return 0;
        }
        doc->undo_stack.push_back(CaptureSnapshot(*doc));
        while (doc->undo_stack.size() > kMaxUndoSnapshots) {
            doc->undo_stack.pop_front();
        }
        DesignerSnapshot next = std::move(doc->redo_stack.back());
        doc->redo_stack.pop_back();
        RestoreSnapshot(*doc, std::move(next));
        return 1;
    } catch (...) {
        return kErrInternal;
    }
}

BOOST_DESIGNER_API int32_t boost_designer_get_screen_meta(
    BoostDesignerHandle doc,
    char* out_name,
    size_t name_cap,
    char* out_header,
    size_t header_cap,
    int32_t* out_w,
    int32_t* out_h,
    uint32_t* out_theme_rgb
) {
    if (doc == nullptr) {
        return kErrInvalidArg;
    }
    try {
        if (out_name != nullptr && name_cap > 0u) {
            CopyUtf8Safe(out_name, name_cap, doc->screen_name);
        }
        if (out_header != nullptr && header_cap > 0u) {
            CopyUtf8Safe(out_header, header_cap, doc->screen_header);
        }
        if (out_w != nullptr) {
            *out_w = doc->screen_w;
        }
        if (out_h != nullptr) {
            *out_h = doc->screen_h;
        }
        if (out_theme_rgb != nullptr) {
            *out_theme_rgb = doc->screen_theme_rgb;
        }
        return kOk;
    } catch (...) {
        return kErrInternal;
    }
}

BOOST_EXTERN_C_END
