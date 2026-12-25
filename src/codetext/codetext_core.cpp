/**
 * @file    codetext_core.cpp
 * @module  Boost.CodeText (CodeText.dll)
 * @purpose Boost IDE kod düzenleyicisi için atomik/kilit-serbest (lock-free) canlı
 *          sözdizimi renk tablosunu, sıfır heap tahsisli (zero-allocation) satır bazlı
 *          .bst/.bsd/.bsa/.bscx sözdizimi renklendiricisini (syntax highlighter),
 *          blok katlama (code folding) analizcisini, bağlam duyarlı akıllı tamamlama
 *          (autocomplete) motorunu ve durum çubuğu seçim biçimlendiricisini C-ABI
 *          üzerinden gerçekleştirir.
 *          Bağımlılıklar: boost_codetext.h, <array>, <atomic>, <cstddef>, <cstdint>,
 *          <cstdio>, <cstring>, <string_view>.
 */
#include "boost_codetext.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string_view>

namespace {

/* ============================================================================
 * 1. Canlı Güncellenebilir Atomik Sözdizimi Renk Tablosu
 * ============================================================================ */

/**
 * @brief  Tüm sözdizimi kategorileri için 24-bit 0xRRGGBB aktif renk deposu.
 * @note   İş parçacığı güvenliği (thread-safety): std::atomic<uint32_t> ile
 *         tamamen kilit-serbest (lock-free) çalışır; renk seçici UI thread'i
 *         rengi güncellerken çizim (render) döngüsü sıfır bekleme ile okuyabilir.
 *         Sahiplik (ownership): Modül yaşam süresi boyunca statik depolama.
 */
std::atomic<uint32_t> g_category_colors[BOOST_SYN_COUNT] = {
    0xE6EDF3u, // BOOST_SYN_DEFAULT     — Varsayılan metin (Açık Nötr Gri, koyu yüzeyde WCAG AAA)
    0x3B82F6u, // BOOST_SYN_COMMAND     — Command (Mavi)
    0x8B7CF6u, // BOOST_SYN_FUNCTION    — Function (Mor-Lila)
    0x7C6FF6u, // BOOST_SYN_SPECIAL     — Special (Mor)
    0x2EC492u, // BOOST_SYN_ENVIRONMENT — Environment (Zümrüt-Yeşil)
    0xE5533Du, // BOOST_SYN_STRING      — String (Mercan-Kırmızı)
    0xDC3296u, // BOOST_SYN_NUMBER      — Number (Pembe-Fuzya)
    0x7A869Au, // BOOST_SYN_COMMENT     — Comment (Sakin Gri)
    0xE5A93Cu  // BOOST_SYN_UI_NODE     — UI Node (Kehribar)
};

/**
 * @brief  Sözdizimi kategorilerinin IDE renk seçici panelinde görünen sabit adları.
 * @note   Salt-okunur statik dizidir; çağıran taraf dönen işaretçiyi serbest bırakmaz.
 */
constexpr std::array<const char*, BOOST_SYN_COUNT> kCategoryNames = {
    "Default",
    "Command",
    "Function",
    "Special",
    "Environment",
    "String",
    "Number",
    "Comment",
    "UI Node"
};

/* ============================================================================
 * 2. Desteklenen Kaynak Dosya Türleri ve ASCII Karakter Yardımcıları
 * ============================================================================ */

/// @brief Kod düzenleyicisinin renklendirme ve öneri bağlamını belirleyen dosya türü.
enum class EditorFileKind : uint8_t {
    Bst = 0,  // Boost mantık ve olay betiği (.bst)
    Bsd = 1,  // Görsel arayüz tasarımı ve stil şeması (.bsd)
    Bsa = 2,  // Düşük seviye donanım/bellek/GPU çizim komutları (.bsa)
    Bscx = 3  // JSON/XML tabanlı manifest ve yapılandırma (.bscx)
};

/**
 * @brief  Yerel ayar (locale) yükü ve negatif char tanımsız davranışı (UB) olmadan
 *         ASCII küçük harfe dönüştürür.
 */
constexpr char ToAsciiLower(char ch) noexcept {
    const auto u = static_cast<unsigned char>(ch);
    if (u >= static_cast<unsigned char>('A') && u <= static_cast<unsigned char>('Z')) {
        return static_cast<char>(u + 32u);
    }
    return ch;
}

/// @brief ASCII harf kontrolü (A-Z, a-z).
constexpr bool IsAsciiAlpha(char ch) noexcept {
    const auto u = static_cast<unsigned char>(ch);
    return (u >= static_cast<unsigned char>('A') && u <= static_cast<unsigned char>('Z')) ||
           (u >= static_cast<unsigned char>('a') && u <= static_cast<unsigned char>('z'));
}

/// @brief ASCII onluk rakam kontrolü (0-9).
constexpr bool IsAsciiDigit(char ch) noexcept {
    const auto u = static_cast<unsigned char>(ch);
    return u >= static_cast<unsigned char>('0') && u <= static_cast<unsigned char>('9');
}

/// @brief ASCII onaltılık rakam kontrolü (0-9, a-f, A-F).
constexpr bool IsAsciiHex(char ch) noexcept {
    const auto u = static_cast<unsigned char>(ch);
    return IsAsciiDigit(ch) ||
           (u >= static_cast<unsigned char>('a') && u <= static_cast<unsigned char>('f')) ||
           (u >= static_cast<unsigned char>('A') && u <= static_cast<unsigned char>('F'));
}

/// @brief ASCII ikilik rakam kontrolü (0-1).
constexpr bool IsAsciiBinary(char ch) noexcept {
    return ch == '0' || ch == '1';
}

/// @brief Yatay boşluk veya satır sonu kontrolü.
constexpr bool IsWhitespace(char ch) noexcept {
    return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
}

/**
 * @brief  Tanımlayıcı başlangıç karakterini denetler (ASCII harf, '_' veya UTF-8 çok baytlı harf).
 * @note   0x80 ve üzeri baytlara izin verilerek Türkçe değişken/görev adları (ör. sayaç, ürün)
 *         tek kesintisiz tanımlayıcı aralığı olarak renklendirilir.
 */
constexpr bool IsIdentStart(char ch) noexcept {
    const auto u = static_cast<unsigned char>(ch);
    return IsAsciiAlpha(ch) || ch == '_' || u >= 0x80u;
}

/**
 * @brief  Tanımlayıcı devam karakterini dosya türüne göre denetler.
 * @note   .bsd, .bsa ve .bscx içinde 'font-size', 'ease-out', 'surface-elevated' gibi
 *         tireli özellik adlarının bütünlüğü korunur.
 */
constexpr bool IsIdentPart(char ch, EditorFileKind kind) noexcept {
    const auto u = static_cast<unsigned char>(ch);
    if (IsAsciiAlpha(ch) || IsAsciiDigit(ch) || ch == '_' || u >= 0x80u) {
        return true;
    }
    if ((kind == EditorFileKind::Bsd || kind == EditorFileKind::Bsa || kind == EditorFileKind::Bscx) &&
        ch == '-') {
        return true;
    }
    return false;
}

/// @brief İki ASCII metni büyük/küçük harf duyarsız karşılaştırır (sıfır heap tahsisli).
bool EqualsIgnoreCaseAscii(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    for (size_t i = 0u; i < a.size(); ++i) {
        if (ToAsciiLower(a[i]) != ToAsciiLower(b[i])) {
            return false;
        }
    }
    return true;
}

/// @brief Metnin verilen ön ek ile büyük/küçük harf duyarsız başlayıp başlamadığını denetler.
bool StartsWithIgnoreCaseAscii(std::string_view text, std::string_view prefix) noexcept {
    if (prefix.size() > text.size()) {
        return false;
    }
    for (size_t i = 0u; i < prefix.size(); ++i) {
        if (ToAsciiLower(text[i]) != ToAsciiLower(prefix[i])) {
            return false;
        }
    }
    return true;
}

/**
 * @brief  Verilen dosya türü veya dosya yolu metninden aktif EditorFileKind değerini çıkarır.
 * @param  file_type Uzantı ("bst", ".bsd", "main.bsa", "boost.bscx" vb.) veya nullptr.
 * @return Eşleşen dosya türü; bilinmeyen veya boş girdide güvenli varsayılan EditorFileKind::Bst.
 */
EditorFileKind DetectFileKind(const char* file_type) noexcept {
    if (file_type == nullptr || file_type[0] == '\0') {
        return EditorFileKind::Bst;
    }
    std::string_view ext(file_type);
    // Tam dosya yolu geçildiyse son noktadan sonraki uzantı parçası alınır.
    const size_t dot_pos = ext.rfind('.');
    if (dot_pos != std::string_view::npos && dot_pos + 1u < ext.size()) {
        ext = ext.substr(dot_pos + 1u);
    }

    if (EqualsIgnoreCaseAscii(ext, "bsd")) {
        return EditorFileKind::Bsd;
    }
    if (EqualsIgnoreCaseAscii(ext, "bsa")) {
        return EditorFileKind::Bsa;
    }
    if (EqualsIgnoreCaseAscii(ext, "bscx") ||
        EqualsIgnoreCaseAscii(ext, "json") ||
        EqualsIgnoreCaseAscii(ext, "xml") ||
        EqualsIgnoreCaseAscii(ext, "manifest")) {
        return EditorFileKind::Bscx;
    }
    return EditorFileKind::Bst;
}

/// @brief Belirtilen listede tam eşleşen sözcük olup olmadığını kontrol eder.
template <size_t N>
bool ContainsExact(const std::array<std::string_view, N>& list, std::string_view word) noexcept {
    for (const std::string_view item : list) {
        if (item == word) {
            return true;
        }
    }
    return false;
}

/// @brief Belirtilen listede ASCII büyük/küçük harf duyarsız eşleşme arar.
template <size_t N>
bool ContainsIgnoreCase(const std::array<std::string_view, N>& list, std::string_view word) noexcept {
    for (const std::string_view item : list) {
        if (EqualsIgnoreCaseAscii(item, word)) {
            return true;
        }
    }
    return false;
}

/* ============================================================================
 * 3. Boost Dil Sözlüğü Tabloları (.bst / .bsd / .bsa / .bscx)
 * ============================================================================ */

/// @brief Command kategorisine (0x3B82F6 Mavi) ait kontrol, bildirim ve mantıksal sabitler.
constexpr std::array<std::string_view, 37u> kCommandKeywords = {
    "make", "lock", "when", "otherwise", "repeat", "in", "keep", "show", "give", "on", "end",
    "true", "false", "null", "none", "import", "export", "use", "as", "break", "continue",
    "let", "const", "if", "else", "while", "for", "return", "int", "float", "double",
    "bool", "string", "void", "print", "println", "struct"
};

/// @brief Special kategorisine (0x7C6FF6 Mor) ait metin tabanlı mantıksal operatörler.
constexpr std::array<std::string_view, 3u> kSpecialWordOperators = {
    "and", "or", "not"
};

/// @brief Environment kategorisine (0x2EC492 Zümrüt-Yeşil) ait UI kapsayıcı ve donanım düğümleri.
constexpr std::array<std::string_view, 27u> kEnvironmentKeywords = {
    "screen", "panel", "button", "label", "input", "box", "style", "component",
    "buffer", "shader", "draw", "window", "canvas", "grid", "row", "column",
    "stack", "image", "icon", "list", "tabs", "menu", "toolbar",
    "texture", "mesh", "pipeline", "compute"
};

/// @brief UI Node kategorisine (0xE5A93C Kehribar) ait yerleşim, stil ve donanım özellik adları.
constexpr std::array<std::string_view, 42u> kUiNodeProperties = {
    "size", "theme", "header", "dock", "fill", "at", "radius", "color", "font_size",
    "font-size", "font-family", "font-weight", "text", "text-color", "background",
    "surface", "surface-elevated", "border", "accent", "padding", "margin", "gap",
    "layout", "width", "height", "title", "flex", "transition", "opacity", "align",
    "justify", "placeholder", "visible", "enabled", "value", "format", "usage",
    "entry", "stage", "topology", "count", "stride"
};

/// @brief Sayısal değerlere bitişik birim sonekleri (16px, 180ms, 60fps, 64kb vb.).
constexpr std::array<std::string_view, 14u> kNumericUnits = {
    "px", "ms", "s", "em", "rem", "vh", "vw", "pt", "deg", "kb", "mb", "gb", "hz", "fps"
};

/* ============================================================================
 * 4. Sıfır-Tahsisli Satır Sözdizimi Çözümleyici (Line Tokenizer)
 * ============================================================================ */

/**
 * @brief  Hedef span dizisine sınır güvenliği ve taşma korumasıyla tek bir aralık ekler.
 * @note   out_spans nullptr ise yalnızca total_count artırılır (ön boyut sorgusu modu).
 */
void EmitSpan(
    BoostSyntaxSpan* out_spans,
    size_t max_spans,
    size_t& total_count,
    size_t& written_count,
    size_t start_col,
    size_t length,
    BoostSyntaxCategory category
) noexcept {
    if (length == 0u) {
        return;
    }
    ++total_count;
    if (out_spans == nullptr || written_count >= max_spans) {
        return;
    }
    const uint32_t safe_start = (start_col > UINT32_MAX) ? UINT32_MAX : static_cast<uint32_t>(start_col);
    const uint32_t safe_len = (length > UINT32_MAX) ? UINT32_MAX : static_cast<uint32_t>(length);
    out_spans[written_count] = BoostSyntaxSpan{
        safe_start,
        safe_len,
        static_cast<uint8_t>(category)
    };
    ++written_count;
}

/// @brief Verilen indeksten sonraki ilk yatay boşluk-dışı karakteri döndürür (yoksa '\0').
char PeekNextNonSpace(std::string_view line, size_t from_pos) noexcept {
    size_t p = from_pos;
    while (p < line.size() && (line[p] == ' ' || line[p] == '\t')) {
        ++p;
    }
    return (p < line.size()) ? line[p] : '\0';
}

/**
 * @brief  Taranan tanımlayıcı sözcüğün aktif dosya türü ve komşu bağlama göre
 *         hangi BoostSyntaxCategory rengini alacağını belirler.
 */
BoostSyntaxCategory ClassifyWord(
    std::string_view word,
    EditorFileKind kind,
    char next_non_space,
    bool expect_func_name,
    bool in_xml_tag_name,
    bool in_xml_tag
) noexcept {
    // 1. XML etiketi bağlamı (.bscx): <manifest name="Boost"> -> manifest=Environment, name=UI Node.
    if (kind == EditorFileKind::Bscx) {
        if (in_xml_tag_name) {
            return BOOST_SYN_ENVIRONMENT;
        }
        if (in_xml_tag && next_non_space == '=') {
            return BOOST_SYN_UI_NODE;
        }
        if (word == "true" || word == "false" || word == "null") {
            return BOOST_SYN_COMMAND;
        }
        if (next_non_space == ':') {
            return BOOST_SYN_UI_NODE;
        }
    }

    // 2. 'task' anahtar sözcüğü ve hemen ardından gelen görev adı daima Function (Mor-Lila) olur.
    if (word == "task") {
        return BOOST_SYN_FUNCTION;
    }
    if (expect_func_name) {
        return BOOST_SYN_FUNCTION;
    }

    // 3. 'label' bağlam duyarlıdır: "label: ..." veya "label \"...\"" -> UI Node; "label baslik {" -> Environment.
    if (EqualsIgnoreCaseAscii(word, "label")) {
        if (next_non_space == ':' || next_non_space == '"') {
            return BOOST_SYN_UI_NODE;
        }
        return BOOST_SYN_ENVIRONMENT;
    }

    // 4. 'and', 'or', 'not' mantıksal operatörleri Special kategorisindedir.
    if (ContainsExact(kSpecialWordOperators, word)) {
        return BOOST_SYN_SPECIAL;
    }

    // 5. Kontrol ve bildirim komutları (make, lock, when, otherwise, repeat, keep, show, give, end, on vb.).
    if (ContainsExact(kCommandKeywords, word)) {
        return BOOST_SYN_COMMAND;
    }

    // 6. UI Node özellik anahtarları (size, theme, header, dock, fill, at, radius, color, font_size vb.).
    //    'at (32, 96)' ifadesinin fonksiyon çağrısıyla karışmaması için '(' kontrolünden önce değerlendirilir.
    if (ContainsIgnoreCase(kUiNodeProperties, word)) {
        return BOOST_SYN_UI_NODE;
    }

    // 7. Ortam ve donanım düğümleri (screen, panel, button, input, box, style, buffer, shader, draw vb.).
    //    .bsd/.bsa dosyalarında büyük harfli bileşen adları (Panel, Button, Label) da tanınır.
    if (kind == EditorFileKind::Bsd || kind == EditorFileKind::Bsa) {
        if (ContainsIgnoreCase(kEnvironmentKeywords, word)) {
            return BOOST_SYN_ENVIRONMENT;
        }
        // Özellik anahtarı (anahtar: değer) biçimindeki özel .bsd/.bsa nitelikleri UI Node olur.
        if (next_non_space == ':') {
            return BOOST_SYN_UI_NODE;
        }
    } else if (ContainsExact(kEnvironmentKeywords, word)) {
        return BOOST_SYN_ENVIRONMENT;
    }

    // 8. Anahtar sözcük olmayan ve hemen ardından '(' gelen tanımlayıcılar fonksiyon adı sayılır.
    if (next_non_space == '(') {
        return BOOST_SYN_FUNCTION;
    }

    return BOOST_SYN_DEFAULT;
}

/* ============================================================================
 * 5. Akıllı Tamamlama (Autocomplete) Statik Sözlük Tabloları
 * ============================================================================ */

constexpr std::array<std::string_view, 34u> kSuggestBst = {
    "make", "lock", "task", "end", "when", "otherwise", "repeat", "in", "keep",
    "show", "give", "on", "and", "or", "not", "true", "false", "break", "continue",
    "import", "export", "int", "float", "bool", "string", "void", "let", "if",
    "else", "while", "for", "return", "print", "println"
};

constexpr std::array<std::string_view, 43u> kSuggestBsd = {
    "screen", "panel", "button", "label", "input", "box", "style", "component",
    "size", "theme", "header", "dock", "fill", "at", "radius", "color", "font_size",
    "font-size", "font-family", "font-weight", "text", "text-color", "background",
    "surface", "surface-elevated", "border", "accent", "padding", "margin", "gap",
    "layout", "width", "height", "title", "flex", "transition", "opacity", "align",
    "justify", "placeholder", "visible", "true", "false"
};

constexpr std::array<std::string_view, 32u> kSuggestBsa = {
    "buffer", "shader", "draw", "compute", "pipeline", "texture", "mesh", "uniform",
    "pass", "target", "clear", "present", "dispatch", "vertex", "fragment", "size",
    "color", "at", "fill", "radius", "format", "usage", "entry", "stage", "topology",
    "count", "stride", "offset", "binding", "device", "true", "false"
};

constexpr std::array<std::string_view, 27u> kSuggestBscx = {
    "app_name", "version", "target_arch", "render_backend", "enable_gpu",
    "enable_cpu_fallback", "perm_filesystem", "perm_network", "perm_console",
    "win11_mica", "manifest", "permissions", "graphics", "hardware", "entry",
    "window", "theme", "language", "x64", "x86", "w11", "d3d11", "cpu", "auto",
    "true", "false", "null"
};

/**
 * @brief  Verilen aday listesinden ön ekle eşleşenleri taşma olmadan CSV tamponuna yazar.
 * @return Tampona başarıyla yazılan öneri sayısı (>= 0).
 */
template <size_t N>
int32_t FillSuggestionsFromList(
    const std::array<std::string_view, N>& candidates,
    std::string_view prefix,
    char* out_csv,
    size_t cap
) noexcept {
    size_t write_pos = 0u;
    int32_t match_count = 0;

    for (const std::string_view item : candidates) {
        if (!StartsWithIgnoreCaseAscii(item, prefix)) {
            continue;
        }

        const size_t sep_len = (match_count > 0) ? 1u : 0u;
        // Null-sonlandırıcı ('\0') dahil kalan kapasite kontrolü tampon taşmasını önler.
        if (item.size() > (cap - 1u) || (write_pos + sep_len) > (cap - 1u - item.size())) {
            break;
        }

        if (sep_len > 0u) {
            out_csv[write_pos++] = ',';
        }
        std::memcpy(out_csv + write_pos, item.data(), item.size());
        write_pos += item.size();
        ++match_count;
    }

    out_csv[write_pos] = '\0';
    return match_count;
}

} // namespace

/* ============================================================================
 * 6. CodeText.dll — C-ABI Dışa Aktarılan Fonksiyonlar
 * ============================================================================ */

BOOST_EXTERN_C_BEGIN

/**
 * @brief  Belirtilen sözdizimi kategorisinin aktif 0xRRGGBB rengini atomik olarak okur.
 */
BOOST_CODETEXT_API uint32_t boost_codetext_get_category_color(int32_t category) {
    try {
        if (category < 0 || category >= BOOST_SYN_COUNT) {
            return g_category_colors[BOOST_SYN_DEFAULT].load(std::memory_order_relaxed) & 0x00FFFFFFu;
        }
        return g_category_colors[category].load(std::memory_order_relaxed) & 0x00FFFFFFu;
    } catch (...) {
        return 0xE6EDF3u;
    }
}

/**
 * @brief  Belirtilen sözdizimi kategorisinin aktif 0xRRGGBB rengini canlı günceller.
 */
BOOST_CODETEXT_API void boost_codetext_set_category_color(int32_t category, uint32_t rgb_hex) {
    try {
        if (category < 0 || category >= BOOST_SYN_COUNT) {
            return;
        }
        // Üst 8 bit maskelenerek yalnızca saf 24-bit RGB kanalının saklanması garanti edilir.
        g_category_colors[category].store(rgb_hex & 0x00FFFFFFu, std::memory_order_relaxed);
    } catch (...) {
        // C-ABI sınırında istisna yutulur.
    }
}

/**
 * @brief  Sözdizimi kategorisinin sabit insan okunur adını döndürür (serbest bırakılmaz).
 */
BOOST_CODETEXT_API const char* boost_codetext_category_name(int32_t category) {
    try {
        if (category < 0 || category >= BOOST_SYN_COUNT) {
            return kCategoryNames[BOOST_SYN_DEFAULT];
        }
        return kCategoryNames[static_cast<size_t>(category)];
    } catch (...) {
        return "Default";
    }
}

/**
 * @brief  Tek bir UTF-8 kaynak kod satırını sıfır heap tahsisi ile renklendirme
 *         aralıklarına (BoostSyntaxSpan) ayırır.
 */
BOOST_CODETEXT_API int32_t boost_codetext_tokenize_line(
    const char* line_utf8,
    const char* file_type,
    BoostSyntaxSpan* out_spans,
    size_t max_spans,
    size_t* out_count
) {
    try {
        if (out_count != nullptr) {
            *out_count = 0u;
        }
        if (line_utf8 == nullptr) {
            return -1;
        }
        if (out_spans == nullptr && out_count == nullptr) {
            return -2;
        }

        const std::string_view line(line_utf8);
        const EditorFileKind kind = DetectFileKind(file_type);

        size_t pos = 0u;
        size_t total_spans = 0u;
        size_t written_spans = 0u;
        bool expect_func_name = false;
        bool in_xml_tag = false;
        bool in_xml_tag_name = false;

        while (pos < line.size()) {
            const char ch = line[pos];

            // Boşluk ve satır sonu karakterleri atlanır; aralıklar yalnızca görünür jetonları kapsar.
            if (IsWhitespace(ch)) {
                ++pos;
                continue;
            }

            // Tek satırlık yorum ('// ...'): satır sonuna kadar tek BOOST_SYN_COMMENT aralığı.
            if (ch == '/' && (pos + 1u) < line.size() && line[pos + 1u] == '/') {
                size_t end = line.size();
                while (end > pos && (line[end - 1u] == '\r' || line[end - 1u] == '\n')) {
                    --end;
                }
                EmitSpan(out_spans, max_spans, total_spans, written_spans, pos, end - pos, BOOST_SYN_COMMENT);
                break;
            }

            // Satır içi veya çok satırlı blok yorum ('/* ... */').
            if (ch == '/' && (pos + 1u) < line.size() && line[pos + 1u] == '*') {
                const size_t start = pos;
                pos += 2u;
                while (pos < line.size()) {
                    if (line[pos] == '*' && (pos + 1u) < line.size() && line[pos + 1u] == '/') {
                        pos += 2u;
                        break;
                    }
                    ++pos;
                }
                EmitSpan(out_spans, max_spans, total_spans, written_spans, start, pos - start, BOOST_SYN_COMMENT);
                continue;
            }

            // XML yorumu ('<!-- ... -->') desteği (.bscx).
            if (kind == EditorFileKind::Bscx &&
                ch == '<' && (pos + 3u) < line.size() &&
                line[pos + 1u] == '!' && line[pos + 2u] == '-' && line[pos + 3u] == '-') {
                const size_t start = pos;
                pos += 4u;
                while (pos < line.size()) {
                    if (line[pos] == '-' && (pos + 2u) < line.size() &&
                        line[pos + 1u] == '-' && line[pos + 2u] == '>') {
                        pos += 3u;
                        break;
                    }
                    ++pos;
                }
                EmitSpan(out_spans, max_spans, total_spans, written_spans, start, pos - start, BOOST_SYN_COMMENT);
                continue;
            }

            // Metin değişmezleri ("..." veya '...'): kaçış dizileri (\") korunarak taranır.
            if (ch == '"' || ch == '\'') {
                const char quote = ch;
                const size_t start = pos++;
                while (pos < line.size()) {
                    if (line[pos] == '\\' && (pos + 1u) < line.size()) {
                        pos += 2u;
                        continue;
                    }
                    if (line[pos] == quote) {
                        ++pos;
                        break;
                    }
                    ++pos;
                }
                BoostSyntaxCategory str_cat = BOOST_SYN_STRING;
                // .bscx JSON nesne anahtarları ("app_name": ...) değerlerden ayrışması için UI Node olur.
                if (kind == EditorFileKind::Bscx && quote == '"' && !in_xml_tag &&
                    PeekNextNonSpace(line, pos) == ':') {
                    str_cat = BOOST_SYN_UI_NODE;
                }
                EmitSpan(out_spans, max_spans, total_spans, written_spans, start, pos - start, str_cat);
                expect_func_name = false;
                continue;
            }

            // Hex renk değişmezleri (#RGB, #RGBA, #RRGGBB, #RRGGBBAA; ör. #16181D).
            if (ch == '#' && (pos + 1u) < line.size() && IsAsciiHex(line[pos + 1u])) {
                const size_t start = pos++;
                while (pos < line.size() && IsAsciiHex(line[pos])) {
                    ++pos;
                }
                EmitSpan(out_spans, max_spans, total_spans, written_spans, start, pos - start, BOOST_SYN_NUMBER);
                expect_func_name = false;
                continue;
            }

            // Sayısal değişmezler: tam sayı, ondalık, 0x/0b, boyut (1280x720) ve birimler (16px, 180ms, 100%).
            if (IsAsciiDigit(ch)) {
                const size_t start = pos;
                bool is_float = false;

                if (ch == '0' && (pos + 1u) < line.size() &&
                    (line[pos + 1u] == 'x' || line[pos + 1u] == 'X') &&
                    (pos + 2u) < line.size() && IsAsciiHex(line[pos + 2u])) {
                    pos += 2u;
                    while (pos < line.size() && (IsAsciiHex(line[pos]) || line[pos] == '_')) {
                        ++pos;
                    }
                } else if (ch == '0' && (pos + 1u) < line.size() &&
                           (line[pos + 1u] == 'b' || line[pos + 1u] == 'B') &&
                           (pos + 2u) < line.size() && IsAsciiBinary(line[pos + 2u])) {
                    pos += 2u;
                    while (pos < line.size() && (IsAsciiBinary(line[pos]) || line[pos] == '_')) {
                        ++pos;
                    }
                } else {
                    while (pos < line.size() && IsAsciiDigit(line[pos])) {
                        ++pos;
                    }
                    // '1..10' aralık operatörünü bölmemek için '.' yalnızca hemen ardından rakam gelirse ondalıktır.
                    if (pos < line.size() && line[pos] == '.' &&
                        (pos + 1u) < line.size() && IsAsciiDigit(line[pos + 1u])) {
                        is_float = true;
                        ++pos;
                        while (pos < line.size() && IsAsciiDigit(line[pos])) {
                            ++pos;
                        }
                    }

                    // Boyut değişmezi (1280x720, 160x44) tek BOOST_SYN_NUMBER aralığı olarak taranır.
                    if (!is_float && pos < line.size() &&
                        (line[pos] == 'x' || line[pos] == 'X') &&
                        (pos + 1u) < line.size() && IsAsciiDigit(line[pos + 1u])) {
                        ++pos;
                        while (pos < line.size() && IsAsciiDigit(line[pos])) {
                            ++pos;
                        }
                    } else if (pos < line.size() && line[pos] == '%') {
                        ++pos;
                    } else if (pos < line.size() && IsAsciiAlpha(line[pos])) {
                        const size_t unit_start = pos;
                        size_t unit_end = pos;
                        while (unit_end < line.size() && IsAsciiAlpha(line[unit_end])) {
                            ++unit_end;
                        }
                        const std::string_view unit = line.substr(unit_start, unit_end - unit_start);
                        if (ContainsIgnoreCase(kNumericUnits, unit)) {
                            pos = unit_end;
                        }
                    }
                }

                EmitSpan(out_spans, max_spans, total_spans, written_spans, start, pos - start, BOOST_SYN_NUMBER);
                expect_func_name = false;
                continue;
            }

            // Tanımlayıcı ve anahtar sözcükler (UTF-8 Türkçe harfler dahil).
            if (IsIdentStart(ch)) {
                const size_t start = pos++;
                while (pos < line.size() && IsIdentPart(line[pos], kind)) {
                    // .bsd/.bsa içinde '->' ok operatörü gelirse tire tanımlayıcıya yutulmaz.
                    if (line[pos] == '-' && (pos + 1u) < line.size() && line[pos + 1u] == '>') {
                        break;
                    }
                    ++pos;
                }
                const std::string_view word = line.substr(start, pos - start);
                const char next_ns = PeekNextNonSpace(line, pos);
                const BoostSyntaxCategory cat = ClassifyWord(
                    word, kind, next_ns, expect_func_name, in_xml_tag_name, in_xml_tag
                );
                EmitSpan(out_spans, max_spans, total_spans, written_spans, start, pos - start, cat);
                expect_func_name = (word == "task");
                in_xml_tag_name = false;
                continue;
            }

            // Çok karakterli özel (Special) operatörler: ->, .., >=, <=, ==, !=, &&, ||, +=, -=, *=, /=, ++, --, ::, </, />
            if ((pos + 1u) < line.size()) {
                const char next = line[pos + 1u];
                const bool is_two_char_special =
                    (ch == '-' && next == '>') ||
                    (ch == '.' && next == '.') ||
                    (ch == '>' && next == '=') ||
                    (ch == '<' && next == '=') ||
                    (ch == '=' && next == '=') ||
                    (ch == '!' && next == '=') ||
                    (ch == '&' && next == '&') ||
                    (ch == '|' && next == '|') ||
                    (ch == '+' && (next == '=' || next == '+')) ||
                    (ch == '-' && (next == '=' || next == '-')) ||
                    (ch == '*' && next == '=') ||
                    (ch == '/' && next == '=') ||
                    (ch == ':' && next == ':') ||
                    (kind == EditorFileKind::Bscx && ((ch == '<' && next == '/') ||
                                                      (ch == '/' && next == '>') ||
                                                      (ch == '<' && next == '?') ||
                                                      (ch == '?' && next == '>')));
                if (is_two_char_special) {
                    if (kind == EditorFileKind::Bscx) {
                        if (ch == '<' && next == '/') {
                            in_xml_tag = true;
                            in_xml_tag_name = true;
                        } else if ((ch == '/' || ch == '?') && next == '>') {
                            in_xml_tag = false;
                            in_xml_tag_name = false;
                        }
                    }
                    EmitSpan(out_spans, max_spans, total_spans, written_spans, pos, 2u, BOOST_SYN_SPECIAL);
                    pos += 2u;
                    expect_func_name = false;
                    continue;
                }
            }

            // Tek karakterli operatörler ve noktalama işaretleri.
            const bool is_single_special =
                ch == '=' || ch == '+' || ch == '-' || ch == '*' || ch == '/' ||
                ch == '%' || ch == '<' || ch == '>' || ch == '!' || ch == ':' ||
                ch == '?' || ch == '&' || ch == '|' || ch == '^' || ch == '~';

            if (kind == EditorFileKind::Bscx) {
                if (ch == '<') {
                    in_xml_tag = true;
                    in_xml_tag_name = true;
                } else if (ch == '>') {
                    in_xml_tag = false;
                    in_xml_tag_name = false;
                }
            }

            EmitSpan(
                out_spans,
                max_spans,
                total_spans,
                written_spans,
                pos,
                1u,
                is_single_special ? BOOST_SYN_SPECIAL : BOOST_SYN_DEFAULT
            );
            ++pos;
            expect_func_name = false;
        }

        if (out_count != nullptr) {
            *out_count = (out_spans == nullptr) ? total_spans : written_spans;
        }
        return 0;
    } catch (...) {
        if (out_count != nullptr) {
            *out_count = 0u;
        }
        return -99;
    }
}

/**
 * @brief  Satırın kod katlama (code folding) değişimini (+1 açılış, -1 kapanış, 0 nötr)
 *         metin değişmezleri ve yorumları yok sayarak deterministik hesaplar.
 */
BOOST_CODETEXT_API int32_t boost_codetext_line_fold_level(const char* line_utf8) {
    try {
        if (line_utf8 == nullptr || line_utf8[0] == '\0') {
            return 0;
        }

        const std::string_view line(line_utf8);
        size_t pos = 0u;
        int32_t brace_delta = 0;
        int32_t bracket_delta = 0;
        int32_t keyword_delta = 0;
        int32_t xml_delta = 0;
        bool has_arrow = false;
        bool saw_first_word = false;
        bool first_word_was_otherwise = false;
        bool saw_task = false;

        while (pos < line.size()) {
            const char ch = line[pos];

            if (IsWhitespace(ch)) {
                ++pos;
                continue;
            }

            // Tek satırlık yorum ('// ...') satırın geri kalanını katlama hesabından çıkarır.
            if (ch == '/' && (pos + 1u) < line.size() && line[pos + 1u] == '/') {
                break;
            }

            // Satır içi blok yorum ('/* ... */') atlanır.
            if (ch == '/' && (pos + 1u) < line.size() && line[pos + 1u] == '*') {
                pos += 2u;
                while (pos < line.size()) {
                    if (line[pos] == '*' && (pos + 1u) < line.size() && line[pos + 1u] == '/') {
                        pos += 2u;
                        break;
                    }
                    ++pos;
                }
                continue;
            }

            // XML yorumu ('<!-- ... -->') atlanır.
            if (ch == '<' && (pos + 3u) < line.size() &&
                line[pos + 1u] == '!' && line[pos + 2u] == '-' && line[pos + 3u] == '-') {
                pos += 4u;
                while (pos < line.size()) {
                    if (line[pos] == '-' && (pos + 2u) < line.size() &&
                        line[pos + 1u] == '-' && line[pos + 2u] == '>') {
                        pos += 3u;
                        break;
                    }
                    ++pos;
                }
                continue;
            }

            // Metin değişmezleri ("..." / '...') içindeki 'end', '{', '}' karakterleri yok sayılır.
            if (ch == '"' || ch == '\'') {
                const char quote = ch;
                ++pos;
                while (pos < line.size()) {
                    if (line[pos] == '\\' && (pos + 1u) < line.size()) {
                        pos += 2u;
                        continue;
                    }
                    if (line[pos] == quote) {
                        ++pos;
                        break;
                    }
                    ++pos;
                }
                continue;
            }

            // Tek satırlık görev oku ('->'): "task kare(x) -> x * x" blok açmaz.
            if (ch == '-' && (pos + 1u) < line.size() && line[pos + 1u] == '>') {
                has_arrow = true;
                pos += 2u;
                continue;
            }

            if (ch == '{') {
                ++brace_delta;
                ++pos;
                continue;
            }
            if (ch == '}') {
                --brace_delta;
                ++pos;
                continue;
            }
            if (ch == '[') {
                ++bracket_delta;
                ++pos;
                continue;
            }
            if (ch == ']') {
                --bracket_delta;
                ++pos;
                continue;
            }

            // XML etiket katlaması (.bscx): <tag> (+1), </tag> (-1), <tag /> (0), <?xml ?> (0).
            if (ch == '<' && (pos + 1u) < line.size()) {
                const char next = line[pos + 1u];
                if (next == '/') {
                    --xml_delta;
                    pos += 2u;
                    while (pos < line.size() && line[pos] != '>') {
                        ++pos;
                    }
                    if (pos < line.size()) {
                        ++pos;
                    }
                    continue;
                }
                if (IsIdentStart(next)) {
                    size_t scan = pos + 1u;
                    bool self_closing = false;
                    bool closed_tag = false;
                    while (scan < line.size()) {
                        if (line[scan] == '"' || line[scan] == '\'') {
                            const char q = line[scan++];
                            while (scan < line.size() && line[scan] != q) {
                                if (line[scan] == '\\' && (scan + 1u) < line.size()) {
                                    scan += 2u;
                                    continue;
                                }
                                ++scan;
                            }
                            if (scan < line.size()) {
                                ++scan;
                            }
                            continue;
                        }
                        if (line[scan] == '/' && (scan + 1u) < line.size() && line[scan + 1u] == '>') {
                            self_closing = true;
                            closed_tag = true;
                            scan += 2u;
                            break;
                        }
                        if (line[scan] == '>') {
                            closed_tag = true;
                            ++scan;
                            break;
                        }
                        ++scan;
                    }
                    if (closed_tag) {
                        if (!self_closing) {
                            ++xml_delta;
                        }
                        pos = scan;
                        continue;
                    }
                }
            }

            // Boost v1.0 blok anahtar sözcükleri: task, when, repeat, keep, on (+1) ve end (-1).
            if (IsIdentStart(ch)) {
                const size_t start = pos++;
                while (pos < line.size() && IsIdentPart(line[pos], EditorFileKind::Bst)) {
                    ++pos;
                }
                const std::string_view word = line.substr(start, pos - start);
                if (!saw_first_word) {
                    saw_first_word = true;
                    if (word == "otherwise") {
                        first_word_was_otherwise = true;
                    }
                }

                if (word == "task") {
                    saw_task = true;
                    ++keyword_delta;
                } else if (word == "when") {
                    // "otherwise when ..." mevcut dalı sürdürdüğü için ek katlama açmaz.
                    if (!first_word_was_otherwise) {
                        ++keyword_delta;
                    }
                } else if (word == "repeat" || word == "keep" || word == "on") {
                    ++keyword_delta;
                } else if (word == "end") {
                    --keyword_delta;
                }
                continue;
            }

            ++pos;
        }

        // Tek satırlık 'task ad(x) -> ifade' tanımı blok açmadığı için task artışı geri alınır.
        if (saw_task && has_arrow && keyword_delta > 0) {
            --keyword_delta;
        }

        // Süslü parantez ve blok anahtar sözcüğü öncelikli birleştirilir; sonuç daima {-1, 0, +1} olur.
        if (brace_delta != 0) {
            return (brace_delta > 0) ? 1 : -1;
        }
        if (keyword_delta != 0) {
            return (keyword_delta > 0) ? 1 : -1;
        }
        if (xml_delta != 0) {
            return (xml_delta > 0) ? 1 : -1;
        }
        if (bracket_delta != 0) {
            return (bracket_delta > 0) ? 1 : -1;
        }
        return 0;
    } catch (...) {
        return 0;
    }
}

/**
 * @brief  Verilen ön ek ve dosya türü için virgülle ayrılmış (CSV) otomatik tamamlama
 *         önerilerini sıfır heap tahsisi ile çıkış tamponuna yazar.
 */
BOOST_CODETEXT_API int32_t boost_codetext_suggest(
    const char* prefix,
    const char* file_type,
    char* out_csv,
    size_t cap
) {
    try {
        if (out_csv == nullptr || cap == 0u) {
            return -1;
        }
        out_csv[0] = '\0';

        if (prefix == nullptr) {
            return -1;
        }

        const std::string_view prefix_view(prefix);
        const EditorFileKind kind = DetectFileKind(file_type);

        switch (kind) {
            case EditorFileKind::Bsd:
                return FillSuggestionsFromList(kSuggestBsd, prefix_view, out_csv, cap);
            case EditorFileKind::Bsa:
                return FillSuggestionsFromList(kSuggestBsa, prefix_view, out_csv, cap);
            case EditorFileKind::Bscx:
                return FillSuggestionsFromList(kSuggestBscx, prefix_view, out_csv, cap);
            case EditorFileKind::Bst:
            default:
                return FillSuggestionsFromList(kSuggestBst, prefix_view, out_csv, cap);
        }
    } catch (...) {
        if (out_csv != nullptr && cap > 0u) {
            out_csv[0] = '\0';
        }
        return -99;
    }
}

/**
 * @brief  Seçim aralığını durum çubuğu için `Start:(satır,sütun) End:(satır,sütun)`
 *         biçiminde güvenli ve null-sonlandırmalı olarak yazar.
 */
BOOST_CODETEXT_API void boost_codetext_format_selection(
    BoostSelectionRange range,
    char* out_buf,
    size_t cap
) {
    try {
        if (out_buf == nullptr || cap == 0u) {
            return;
        }
        const int written = std::snprintf(
            out_buf,
            cap,
            "Start:(%u,%u) End:(%u,%u)",
            range.start_line,
            range.start_col,
            range.end_line,
            range.end_col
        );
        if (written < 0) {
            out_buf[0] = '\0';
            return;
        }
        // Kapasite dolduğunda dahi son baytın null-sonlandırıcı olduğu garanti edilir.
        out_buf[cap - 1u] = '\0';
    } catch (...) {
        if (out_buf != nullptr && cap > 0u) {
            out_buf[0] = '\0';
        }
    }
}

BOOST_EXTERN_C_END
