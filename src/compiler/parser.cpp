/**
 * @file    parser.cpp
 * @module  Boost.Compiler.Parser
 * @purpose .bst (Boost v1.0 + geriye dönük v0.1), .bsd (tasarım), .bsa (düşük
 *          seviye çizim/donanım) ve .bscx (JSON/XML manifest) kaynaklarını
 *          _mym.dll arena belleği üzerinde sıfır sızıntılı AST yapılarına dönüştürür.
 */
#include "parser.hpp"

#include <cctype>
#include <sstream>
#include <vector>

namespace boost::compiler {

namespace {

/// @brief "#RGB", "#RRGGBB" veya "#AARRGGBB" hex rengini 24-bit 0xRRGGBB tamsayısına çözer.
bool ParseHexColor24(std::string_view text, uint32_t& out_rgb) noexcept {
    if (text.empty() || text.front() != '#') {
        return false;
    }
    const std::string_view hex = text.substr(1u);
    auto hex_digit = [](char c) noexcept -> int32_t {
        if (c >= '0' && c <= '9') return static_cast<int32_t>(c - '0');
        if (c >= 'a' && c <= 'f') return 10 + static_cast<int32_t>(c - 'a');
        if (c >= 'A' && c <= 'F') return 10 + static_cast<int32_t>(c - 'A');
        return -1;
    };
    if (hex.size() == 3u) {
        const int32_t r = hex_digit(hex[0]);
        const int32_t g = hex_digit(hex[1]);
        const int32_t b = hex_digit(hex[2]);
        if (r < 0 || g < 0 || b < 0) return false;
        out_rgb = (static_cast<uint32_t>(r * 17) << 16u) |
                  (static_cast<uint32_t>(g * 17) << 8u) |
                  static_cast<uint32_t>(b * 17);
        return true;
    }
    if (hex.size() == 6u || hex.size() == 8u) {
        uint32_t val = 0u;
        for (char c : hex) {
            const int32_t d = hex_digit(c);
            if (d < 0) return false;
            val = (val << 4u) | static_cast<uint32_t>(d);
        }
        out_rgb = val & 0x00FFFFFFu;
        return true;
    }
    return false;
}

/// @brief Çift tırnak içindeki string değişmezinden dış tırnakları soyar.
std::string_view UnquoteString(std::string_view raw) noexcept {
    if (raw.size() >= 2u && raw.front() == '"' && raw.back() == '"') {
        return raw.substr(1u, raw.size() - 2u);
    }
    return raw;
}

/**
 * @brief .bsd/.bsa özellik değer token'larını okunaklı biçimde birleştirir;
 *        "(32, 96)", "1280x720", "#2563EB", "1px solid #2A3241" ve "(-10, 20)"
 *        gibi değerlerde gereksiz boşluk üretmez.
 */
void AppendFormattedValueToken(
    std::string& accum,
    const Token& tok,
    TokenKind prev_kind,
    bool& first_part,
    bool& prev_was_unary_minus
) {
    const bool is_unary_minus =
        (tok.kind == TokenKind::Minus) &&
        (first_part || prev_kind == TokenKind::LParen || prev_kind == TokenKind::Comma);

    if (!first_part) {
        const bool suppress_space =
            prev_kind == TokenKind::LParen ||
            prev_was_unary_minus ||
            tok.kind == TokenKind::RParen ||
            tok.kind == TokenKind::Comma ||
            (tok.kind == TokenKind::LParen && prev_kind == TokenKind::Identifier);
        if (!suppress_space) {
            accum.push_back(' ');
        }
    }

    if (tok.kind == TokenKind::StringLiteral) {
        accum.append(UnquoteString(tok.lexeme));
    } else {
        accum.append(tok.lexeme);
    }

    first_part = false;
    prev_was_unary_minus = is_unary_minus;
}

// =============================================================================
// .bscx JSON & XML Sıfır-Bağımlılıklı Doğrulayıcı ve Arena Ayrıştırıcı
// =============================================================================

/// @brief .bscx metni üzerinde satır/sütun konumlu ham karakter tarayıcısı.
class BscxScanner {
public:
    BscxScanner(std::string_view source, ArenaBuilder& arena, std::string& out_error) noexcept
        : m_src(source), m_arena(arena), m_error(out_error) {}

    bool Parse(BscxDocumentAst& out_doc) {
        SkipWhitespace();
        if (IsAtEnd()) {
            Fail("Manifest (.bscx) içeriği boş olamaz.");
            return false;
        }

        const char first = Peek();
        if (first == '{' || first == '[') {
            out_doc.format = BscxFormat::Json;
            out_doc.root_name = m_arena.CopyString("manifest");
            std::vector<BscxEntry> entries;
            if (!ParseJsonValue("", entries, 0u)) {
                return false;
            }
            SkipWhitespace();
            if (!IsAtEnd()) {
                Fail("JSON kök nesnesinden sonra beklenmeyen karakter bulundu.");
                return false;
            }
            return FinalizeEntries(out_doc, entries);
        }

        if (first == '<') {
            out_doc.format = BscxFormat::Xml;
            std::vector<BscxEntry> entries;
            if (!ParseXmlDocument(out_doc, entries)) {
                return false;
            }
            return FinalizeEntries(out_doc, entries);
        }

        Fail(".bscx manifest geçerli bir JSON ('{'/'[') veya XML ('<') kök öğesi ile başlamalıdır.");
        return false;
    }

private:
    static constexpr size_t kMaxNestingDepth = 64u;

    bool IsAtEnd() const noexcept { return m_pos >= m_src.size(); }

    char Peek(size_t offset = 0u) const noexcept {
        return (m_pos + offset < m_src.size()) ? m_src[m_pos + offset] : '\0';
    }

    char Advance() noexcept {
        const char ch = m_src[m_pos++];
        if (ch == '\n') {
            ++m_line;
            m_col = 1u;
        } else {
            ++m_col;
        }
        return ch;
    }

    void SkipWhitespace() noexcept {
        while (!IsAtEnd()) {
            const char ch = Peek();
            if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') {
                Advance();
            } else {
                break;
            }
        }
    }

    void Fail(const std::string& msg) {
        if (!m_error.empty()) {
            return;
        }
        std::ostringstream oss;
        oss << "Parser hatası (" << m_line << ":" << m_col << "): " << msg;
        m_error = oss.str();
    }

    bool FinalizeEntries(BscxDocumentAst& out_doc, const std::vector<BscxEntry>& entries) {
        if (entries.empty()) {
            return true;
        }
        out_doc.entries = m_arena.AllocArray<BscxEntry>(entries.size());
        if (out_doc.entries == nullptr) {
            Fail("Arena bellek tahsisi başarısız (BscxEntry).");
            return false;
        }
        for (size_t i = 0u; i < entries.size(); ++i) {
            out_doc.entries[i] = entries[i];
        }
        out_doc.entry_count = entries.size();
        return true;
    }

    // --- JSON Ayrıştırma ---

    bool ParseJsonString(std::string& out_str) {
        if (Peek() != '"') {
            Fail("JSON metni için '\"' bekleniyordu.");
            return false;
        }
        Advance(); // '"'
        out_str.clear();
        while (!IsAtEnd()) {
            const char ch = Advance();
            if (ch == '"') {
                return true;
            }
            if (static_cast<unsigned char>(ch) < 0x20u) {
                Fail("JSON string içinde kaçırılmamış kontrol karakteri kullanılamaz.");
                return false;
            }
            if (ch == '\\') {
                if (IsAtEnd()) {
                    Fail("JSON string içinde eksik kaçış dizisi.");
                    return false;
                }
                const char esc = Advance();
                switch (esc) {
                    case '"':  out_str.push_back('"'); break;
                    case '\\': out_str.push_back('\\'); break;
                    case '/':  out_str.push_back('/'); break;
                    case 'b':  out_str.push_back('\b'); break;
                    case 'f':  out_str.push_back('\f'); break;
                    case 'n':  out_str.push_back('\n'); break;
                    case 'r':  out_str.push_back('\r'); break;
                    case 't':  out_str.push_back('\t'); break;
                    case 'u': {
                        // 4 hex hane RFC 8259 uyarınca doğrulanır.
                        uint32_t code = 0u;
                        for (int i = 0; i < 4; ++i) {
                            if (IsAtEnd() || std::isxdigit(static_cast<unsigned char>(Peek())) == 0) {
                                Fail("JSON \\u kaçış dizisi 4 onaltılık hane içermelidir.");
                                return false;
                            }
                            const char h = Advance();
                            code <<= 4u;
                            if (h >= '0' && h <= '9') code |= static_cast<uint32_t>(h - '0');
                            else if (h >= 'a' && h <= 'f') code |= static_cast<uint32_t>(10 + (h - 'a'));
                            else code |= static_cast<uint32_t>(10 + (h - 'A'));
                        }
                        if (code <= 0x7Fu) {
                            out_str.push_back(static_cast<char>(code));
                        } else if (code <= 0x7FFu) {
                            out_str.push_back(static_cast<char>(0xC0u | (code >> 6u)));
                            out_str.push_back(static_cast<char>(0x80u | (code & 0x3Fu)));
                        } else {
                            out_str.push_back(static_cast<char>(0xE0u | (code >> 12u)));
                            out_str.push_back(static_cast<char>(0x80u | ((code >> 6u) & 0x3Fu)));
                            out_str.push_back(static_cast<char>(0x80u | (code & 0x3Fu)));
                        }
                        break;
                    }
                    default:
                        Fail("Geçersiz JSON kaçış karakteri.");
                        return false;
                }
            } else {
                out_str.push_back(ch);
            }
        }
        Fail("Kapatılmamış JSON string değişmezi.");
        return false;
    }

    bool ParseJsonNumber(std::string& out_num) {
        const size_t start = m_pos;
        if (Peek() == '-') {
            Advance();
        }
        if (IsAtEnd() || std::isdigit(static_cast<unsigned char>(Peek())) == 0) {
            Fail("Geçersiz JSON sayı biçimi.");
            return false;
        }
        if (Peek() == '0') {
            Advance();
        } else {
            while (!IsAtEnd() && std::isdigit(static_cast<unsigned char>(Peek())) != 0) {
                Advance();
            }
        }
        if (Peek() == '.') {
            Advance();
            if (IsAtEnd() || std::isdigit(static_cast<unsigned char>(Peek())) == 0) {
                Fail("JSON ondalık noktasından sonra rakam bekleniyor.");
                return false;
            }
            while (!IsAtEnd() && std::isdigit(static_cast<unsigned char>(Peek())) != 0) {
                Advance();
            }
        }
        if (Peek() == 'e' || Peek() == 'E') {
            Advance();
            if (Peek() == '+' || Peek() == '-') {
                Advance();
            }
            if (IsAtEnd() || std::isdigit(static_cast<unsigned char>(Peek())) == 0) {
                Fail("JSON üs ifadesinde rakam bekleniyor.");
                return false;
            }
            while (!IsAtEnd() && std::isdigit(static_cast<unsigned char>(Peek())) != 0) {
                Advance();
            }
        }
        out_num.assign(m_src.substr(start, m_pos - start));
        return true;
    }

    bool MatchLiteral(std::string_view lit) {
        if (m_pos + lit.size() > m_src.size()) {
            return false;
        }
        if (m_src.substr(m_pos, lit.size()) != lit) {
            return false;
        }
        for (size_t i = 0u; i < lit.size(); ++i) {
            Advance();
        }
        return true;
    }

    bool ParseJsonValue(const std::string& path, std::vector<BscxEntry>& entries, size_t depth) {
        if (depth > kMaxNestingDepth) {
            Fail("JSON iç içe geçme derinliği sınırını (64) aştı.");
            return false;
        }
        SkipWhitespace();
        if (IsAtEnd()) {
            Fail("Beklenmeyen JSON dosya sonu.");
            return false;
        }

        const uint32_t val_line = m_line;
        const char ch = Peek();

        if (ch == '{') {
            Advance();
            if (!path.empty()) {
                entries.push_back(BscxEntry{
                    m_arena.CopyString(path),
                    m_arena.CopyString("{object}"),
                    BscxValueKind::Section,
                    val_line
                });
            }
            SkipWhitespace();
            if (Peek() == '}') {
                Advance();
                return true;
            }
            while (true) {
                SkipWhitespace();
                std::string key;
                if (!ParseJsonString(key)) {
                    return false;
                }
                SkipWhitespace();
                if (Peek() != ':') {
                    Fail("JSON nesne anahtarından sonra ':' bekleniyordu.");
                    return false;
                }
                Advance();
                const std::string child_path = path.empty() ? key : (path + "." + key);
                if (!ParseJsonValue(child_path, entries, depth + 1u)) {
                    return false;
                }
                SkipWhitespace();
                if (Peek() == ',') {
                    Advance();
                    continue;
                }
                if (Peek() == '}') {
                    Advance();
                    return true;
                }
                Fail("JSON nesnesinde ',' veya '}' bekleniyordu.");
                return false;
            }
        }

        if (ch == '[') {
            Advance();
            SkipWhitespace();
            if (Peek() == ']') {
                Advance();
                return true;
            }
            size_t index = 0u;
            while (true) {
                const std::string elem_path = path + "[" + std::to_string(index++) + "]";
                if (!ParseJsonValue(elem_path, entries, depth + 1u)) {
                    return false;
                }
                SkipWhitespace();
                if (Peek() == ',') {
                    Advance();
                    continue;
                }
                if (Peek() == ']') {
                    Advance();
                    return true;
                }
                Fail("JSON dizisinde ',' veya ']' bekleniyordu.");
                return false;
            }
        }

        if (ch == '"') {
            std::string val;
            if (!ParseJsonString(val)) {
                return false;
            }
            entries.push_back(BscxEntry{
                m_arena.CopyString(path.empty() ? "value" : path),
                m_arena.CopyString(val),
                BscxValueKind::String,
                val_line
            });
            return true;
        }

        if (ch == '-' || std::isdigit(static_cast<unsigned char>(ch)) != 0) {
            std::string num;
            if (!ParseJsonNumber(num)) {
                return false;
            }
            entries.push_back(BscxEntry{
                m_arena.CopyString(path.empty() ? "value" : path),
                m_arena.CopyString(num),
                BscxValueKind::Number,
                val_line
            });
            return true;
        }

        if (MatchLiteral("true")) {
            entries.push_back(BscxEntry{
                m_arena.CopyString(path.empty() ? "value" : path),
                m_arena.CopyString("true"),
                BscxValueKind::Bool,
                val_line
            });
            return true;
        }

        if (MatchLiteral("false")) {
            entries.push_back(BscxEntry{
                m_arena.CopyString(path.empty() ? "value" : path),
                m_arena.CopyString("false"),
                BscxValueKind::Bool,
                val_line
            });
            return true;
        }

        if (MatchLiteral("null")) {
            entries.push_back(BscxEntry{
                m_arena.CopyString(path.empty() ? "value" : path),
                m_arena.CopyString("null"),
                BscxValueKind::Null,
                val_line
            });
            return true;
        }

        Fail("Geçersiz JSON değeri.");
        return false;
    }

    // --- XML Ayrıştırma ---

    static bool IsXmlNameStart(char ch) noexcept {
        const auto u = static_cast<unsigned char>(ch);
        return (std::isalpha(u) != 0) || ch == '_' || ch == ':' || u >= 0x80u;
    }

    static bool IsXmlNameChar(char ch) noexcept {
        const auto u = static_cast<unsigned char>(ch);
        return (std::isalnum(u) != 0) || ch == '_' || ch == '-' || ch == '.' || ch == ':' || u >= 0x80u;
    }

    static std::string DecodeXmlEntities(std::string_view raw) {
        std::string out;
        out.reserve(raw.size());
        for (size_t i = 0u; i < raw.size(); ++i) {
            if (raw[i] == '&') {
                if (raw.substr(i, 4u) == "&lt;") { out.push_back('<'); i += 3u; continue; }
                if (raw.substr(i, 4u) == "&gt;") { out.push_back('>'); i += 3u; continue; }
                if (raw.substr(i, 5u) == "&amp;") { out.push_back('&'); i += 4u; continue; }
                if (raw.substr(i, 6u) == "&quot;") { out.push_back('"'); i += 5u; continue; }
                if (raw.substr(i, 6u) == "&apos;") { out.push_back('\''); i += 5u; continue; }
            }
            out.push_back(raw[i]);
        }
        return out;
    }

    static std::string TrimAscii(std::string_view raw) {
        size_t start = 0u;
        while (start < raw.size() &&
               (raw[start] == ' ' || raw[start] == '\t' || raw[start] == '\r' || raw[start] == '\n')) {
            ++start;
        }
        size_t end = raw.size();
        while (end > start &&
               (raw[end - 1u] == ' ' || raw[end - 1u] == '\t' || raw[end - 1u] == '\r' || raw[end - 1u] == '\n')) {
            --end;
        }
        return std::string(raw.substr(start, end - start));
    }

    static BscxValueKind ClassifyScalarText(std::string_view text) noexcept {
        if (text == "true" || text == "false") {
            return BscxValueKind::Bool;
        }
        if (text == "null") {
            return BscxValueKind::Null;
        }
        if (!text.empty()) {
            size_t i = (text[0] == '-') ? 1u : 0u;
            bool has_digit = false;
            bool has_dot = false;
            bool all_num = (i < text.size());
            for (; i < text.size() && all_num; ++i) {
                if (std::isdigit(static_cast<unsigned char>(text[i])) != 0) {
                    has_digit = true;
                } else if (text[i] == '.' && !has_dot) {
                    has_dot = true;
                } else {
                    all_num = false;
                }
            }
            if (all_num && has_digit) {
                return BscxValueKind::Number;
            }
        }
        return BscxValueKind::String;
    }

    bool SkipXmlPrologAndComments() {
        while (!IsAtEnd()) {
            SkipWhitespace();
            if (Peek() == '<' && Peek(1u) == '?') {
                Advance();
                Advance();
                bool closed = false;
                while (!IsAtEnd()) {
                    if (Peek() == '?' && Peek(1u) == '>') {
                        Advance();
                        Advance();
                        closed = true;
                        break;
                    }
                    Advance();
                }
                if (!closed) {
                    Fail("Kapatılmamış XML işleme yönergesi ('<? ... ?>').");
                    return false;
                }
                continue;
            }
            if (Peek() == '<' && Peek(1u) == '!' && Peek(2u) == '-' && Peek(3u) == '-') {
                for (int i = 0; i < 4; ++i) Advance();
                bool closed = false;
                while (!IsAtEnd()) {
                    if (Peek() == '-' && Peek(1u) == '-' && Peek(2u) == '>') {
                        Advance();
                        Advance();
                        Advance();
                        closed = true;
                        break;
                    }
                    Advance();
                }
                if (!closed) {
                    Fail("Kapatılmamış XML yorumu ('<!-- ... -->').");
                    return false;
                }
                continue;
            }
            break;
        }
        return true;
    }

    bool ParseXmlName(std::string& out_name) {
        if (IsAtEnd() || !IsXmlNameStart(Peek())) {
            Fail("Geçerli bir XML etiket veya öznitelik adı bekleniyordu.");
            return false;
        }
        const size_t start = m_pos;
        Advance();
        while (!IsAtEnd() && IsXmlNameChar(Peek())) {
            Advance();
        }
        out_name.assign(m_src.substr(start, m_pos - start));
        return true;
    }

    bool ParseXmlDocument(BscxDocumentAst& out_doc, std::vector<BscxEntry>& entries) {
        if (!SkipXmlPrologAndComments()) {
            return false;
        }
        if (IsAtEnd() || Peek() != '<') {
            Fail("XML belgesi bir kök etiket ('<...>') içermelidir.");
            return false;
        }
        std::string root_tag;
        if (!ParseXmlElement("", entries, root_tag, 0u)) {
            return false;
        }
        out_doc.root_name = m_arena.CopyString(root_tag);
        if (!SkipXmlPrologAndComments()) {
            return false;
        }
        if (!IsAtEnd()) {
            Fail("XML kök etiketinden sonra beklenmeyen içerik bulundu.");
            return false;
        }
        return true;
    }

    bool ParseXmlElement(
        const std::string& parent_path,
        std::vector<BscxEntry>& entries,
        std::string& out_tag_name,
        size_t depth
    ) {
        if (depth > kMaxNestingDepth) {
            Fail("XML iç içe geçme derinliği sınırını (64) aştı.");
            return false;
        }
        if (Peek() != '<') {
            Fail("XML etiketi için '<' bekleniyordu.");
            return false;
        }
        const uint32_t tag_line = m_line;
        Advance(); // '<'
        if (!ParseXmlName(out_tag_name)) {
            return false;
        }

        const std::string elem_path = parent_path.empty()
                                          ? out_tag_name
                                          : (parent_path + "." + out_tag_name);

        // Öznitelikleri (attributes) topla
        struct RawAttr {
            std::string key;
            std::string val;
            uint32_t line;
        };
        std::vector<RawAttr> attrs;
        bool self_closing = false;

        while (true) {
            SkipWhitespace();
            if (IsAtEnd()) {
                Fail("Kapatılmamış XML başlangıç etiketi '<" + out_tag_name + ">'.");
                return false;
            }
            if (Peek() == '/' && Peek(1u) == '>') {
                Advance();
                Advance();
                self_closing = true;
                break;
            }
            if (Peek() == '>') {
                Advance();
                break;
            }

            const uint32_t attr_line = m_line;
            std::string attr_name;
            if (!ParseXmlName(attr_name)) {
                return false;
            }
            SkipWhitespace();
            if (Peek() != '=') {
                Fail("XML öznitelik adından sonra '=' bekleniyordu.");
                return false;
            }
            Advance();
            SkipWhitespace();
            const char quote = Peek();
            if (quote != '"' && quote != '\'') {
                Fail("XML öznitelik değeri tek veya çift tırnak içinde olmalıdır.");
                return false;
            }
            Advance();
            const size_t val_start = m_pos;
            while (!IsAtEnd() && Peek() != quote) {
                Advance();
            }
            if (IsAtEnd()) {
                Fail("Kapatılmamış XML öznitelik değeri.");
                return false;
            }
            const std::string decoded = DecodeXmlEntities(m_src.substr(val_start, m_pos - val_start));
            Advance(); // kapanış tırnağı
            attrs.push_back(RawAttr{std::move(attr_name), decoded, attr_line});
        }

        const size_t section_idx = entries.size();
        entries.push_back(BscxEntry{
            m_arena.CopyString(elem_path),
            m_arena.CopyString("<element>"),
            BscxValueKind::Section,
            tag_line
        });

        for (const auto& a : attrs) {
            const std::string attr_path = elem_path + "." + a.key;
            entries.push_back(BscxEntry{
                m_arena.CopyString(attr_path),
                m_arena.CopyString(a.val),
                ClassifyScalarText(a.val),
                a.line
            });
        }

        if (self_closing) {
            return true;
        }

        std::string text_accum;
        bool has_child_elements = false;
        while (true) {
            if (IsAtEnd()) {
                Fail("Kapanış etiketi '</" + out_tag_name + ">' bulunamadı.");
                return false;
            }
            if (Peek() == '<') {
                if (Peek(1u) == '/') {
                    Advance();
                    Advance();
                    std::string close_name;
                    if (!ParseXmlName(close_name)) {
                        return false;
                    }
                    SkipWhitespace();
                    if (Peek() != '>') {
                        Fail("XML kapanış etiketinde '>' bekleniyordu.");
                        return false;
                    }
                    Advance();
                    if (close_name != out_tag_name) {
                        Fail("XML etiket uyuşmazlığı: '<" + out_tag_name + ">' yerine '</" + close_name + ">' ile kapatıldı.");
                        return false;
                    }
                    break;
                }
                if (Peek(1u) == '!' && Peek(2u) == '-' && Peek(3u) == '-') {
                    if (!SkipXmlPrologAndComments()) {
                        return false;
                    }
                    continue;
                }
                has_child_elements = true;
                std::string child_tag;
                if (!ParseXmlElement(elem_path, entries, child_tag, depth + 1u)) {
                    return false;
                }
            } else {
                text_accum.push_back(Advance());
            }
        }

        const std::string trimmed = TrimAscii(DecodeXmlEntities(text_accum));
        if (!trimmed.empty()) {
            if (!has_child_elements && attrs.empty()) {
                // Saf yaprak metin öğesi (<filesystem>true</filesystem>) doğrudan kendi değerini taşır.
                entries[section_idx].value = m_arena.CopyString(trimmed);
                entries[section_idx].value_kind = ClassifyScalarText(trimmed);
            } else {
                entries.push_back(BscxEntry{
                    m_arena.CopyString(elem_path + "._text"),
                    m_arena.CopyString(trimmed),
                    ClassifyScalarText(trimmed),
                    tag_line
                });
            }
        }
        return true;
    }

    std::string_view m_src;
    ArenaBuilder& m_arena;
    std::string& m_error;
    size_t m_pos = 0u;
    uint32_t m_line = 1u;
    uint32_t m_col = 1u;
};

} // namespace

// =============================================================================
// Parser Çekirdek Yardımcıları
// =============================================================================

Parser::Parser(std::span<const Token> tokens, BoostArenaHandle arena) noexcept
    : m_tokens(tokens), m_arena(arena) {}

const Token& Parser::Current() const noexcept {
    if (m_tokens.empty()) {
        static constexpr Token kEof{TokenKind::EndOfFile, {}, 1u, 1u};
        return kEof;
    }
    if (m_pos >= m_tokens.size()) {
        return m_tokens.back();
    }
    return m_tokens[m_pos];
}

const Token& Parser::Peek(size_t offset) const noexcept {
    if (m_tokens.empty()) {
        static constexpr Token kEof{TokenKind::EndOfFile, {}, 1u, 1u};
        return kEof;
    }
    if (m_pos + offset >= m_tokens.size()) {
        return m_tokens.back();
    }
    return m_tokens[m_pos + offset];
}

const Token& Parser::Advance() noexcept {
    const Token& tok = Current();
    if (m_pos + 1u < m_tokens.size()) {
        ++m_pos;
    }
    return tok;
}

bool Parser::Check(TokenKind kind) const noexcept {
    return Current().kind == kind;
}

bool Parser::Match(TokenKind kind) noexcept {
    if (!Check(kind)) {
        return false;
    }
    Advance();
    return true;
}

bool Parser::Expect(TokenKind kind, const char* expected_desc, std::string& out_error) {
    if (Check(kind)) {
        Advance();
        return true;
    }
    std::ostringstream oss;
    const std::string_view found =
        (Current().kind == TokenKind::Newline) ? std::string_view("<satır sonu>")
        : (Current().lexeme.empty() ? std::string_view("EOF") : Current().lexeme);
    oss << "'" << expected_desc << "' bekleniyordu, ancak '" << found << "' bulundu.";
    SetError(Current(), oss.str(), out_error);
    return false;
}

void Parser::SkipNewlines() noexcept {
    while (Check(TokenKind::Newline)) {
        Advance();
    }
}

void Parser::SkipNewlinesAndSemicolons() noexcept {
    while (Check(TokenKind::Newline) || Check(TokenKind::Semicolon)) {
        Advance();
    }
}

bool Parser::IsBstStmtBoundary() const noexcept {
    const TokenKind k = Current().kind;
    return k == TokenKind::Newline ||
           k == TokenKind::Semicolon ||
           k == TokenKind::EndOfFile ||
           k == TokenKind::KwEnd ||
           k == TokenKind::KwOtherwise ||
           k == TokenKind::KwElse ||
           k == TokenKind::RBrace;
}

bool Parser::ConsumeBstTerminator(std::string& out_error) {
    if (Check(TokenKind::Semicolon)) {
        Advance();
        SkipNewlines();
        return true;
    }
    if (Check(TokenKind::Newline)) {
        SkipNewlines();
        return true;
    }
    if (Check(TokenKind::EndOfFile) || Check(TokenKind::KwEnd) ||
        Check(TokenKind::KwOtherwise) || Check(TokenKind::KwElse) ||
        Check(TokenKind::RBrace)) {
        return true;
    }

    std::ostringstream oss;
    oss << "Deyim sonu (satır sonu veya ';') bekleniyordu, ancak '"
        << (Current().lexeme.empty() ? "EOF" : Current().lexeme) << "' bulundu.";
    SetError(Current(), oss.str(), out_error);
    return false;
}

void Parser::SetError(const Token& tok, const std::string& message, std::string& out_error) const {
    if (!out_error.empty()) {
        return;
    }
    std::ostringstream oss;
    oss << "Parser hatası (" << tok.line << ":" << tok.column << "): " << message;
    out_error = oss.str();
}

bool Parser::IsTypeKeyword(TokenKind kind) noexcept {
    return kind == TokenKind::KwInt || kind == TokenKind::KwFloat ||
           kind == TokenKind::KwBool || kind == TokenKind::KwString ||
           kind == TokenKind::KwVoid;
}

BstTypeKind Parser::ToTypeKind(TokenKind kind) noexcept {
    switch (kind) {
        case TokenKind::KwInt: return BstTypeKind::Int;
        case TokenKind::KwFloat: return BstTypeKind::Float;
        case TokenKind::KwBool: return BstTypeKind::Bool;
        case TokenKind::KwString: return BstTypeKind::String;
        case TokenKind::KwVoid: return BstTypeKind::Void;
        default: return BstTypeKind::Inferred;
    }
}

// =============================================================================
// 1. .bst (Özgün Boost v1.0 + Geriye Dönük v0.1) Ayrıştırma
// =============================================================================

BstProgramAst* Parser::ParseBstProgram(std::string& out_error) {
    BstProgramAst* program = m_arena.Make<BstProgramAst>();
    if (program == nullptr) {
        SetError(Current(), "Arena bellek tahsisi başarısız (BstProgramAst).", out_error);
        return nullptr;
    }

    std::vector<StmtNode*> import_directives;
    std::vector<StmtNode*> use_directives;
    std::vector<StmtNode*> globals;
    std::vector<FunctionDecl*> functions;
    std::vector<StmtNode*> post_globals;
    std::vector<StmtNode*> top_statements;
    bool seen_function = false;
    bool seen_top_exec = false;

    while (!Check(TokenKind::EndOfFile)) {
        SkipNewlinesAndSemicolons();
        if (Check(TokenKind::EndOfFile)) {
            break;
        }

        // Üst düzey paket içe aktarma direktifi (`!paket_adi` veya `$pack_paketadi`)
        if (Check(TokenKind::PackageImport) || IsBangPackageImportAhead()) {
            StmtNode* pkg_stmt = ParseImportPkgStmt(out_error);
            if (pkg_stmt == nullptr) {
                return nullptr;
            }
            import_directives.push_back(pkg_stmt);
            continue;
        }

        // Üst düzey tasarım referansı (`use "app.bsd"`): global değişken ayrımını bozmaz.
        if (Check(TokenKind::KwUse)) {
            StmtNode* use_stmt = ParseUseStmt(out_error);
            if (use_stmt == nullptr) {
                return nullptr;
            }
            use_directives.push_back(use_stmt);
            continue;
        }

        // Özgün Boost v1.0 görev (fonksiyon) bildirimi: task ad(...) ... end / -> ...
        if (Check(TokenKind::KwTask)) {
            FunctionDecl* fn = ParseTaskFunction(out_error);
            if (fn == nullptr) {
                return nullptr;
            }
            functions.push_back(fn);
            seen_function = true;
            continue;
        }

        // Geriye dönük uyumlu C-tarzı fonksiyon bildirimi: int ad(int a) { ... }
        if (IsTypeKeyword(Current().kind) &&
            Peek(1u).kind == TokenKind::Identifier &&
            Peek(2u).kind == TokenKind::LParen) {
            const BstTypeKind ret_type = ToTypeKind(Advance().kind);
            const Token name_tok = Advance();
            FunctionDecl* fn = ParseLegacyFunction(ret_type, name_tok, out_error);
            if (fn == nullptr) {
                return nullptr;
            }
            functions.push_back(fn);
            seen_function = true;
            continue;
        }

        // Üst düzey değişken/sabit bildirimi: make / lock / let / tip
        if (Check(TokenKind::KwMake) || Check(TokenKind::KwLock) ||
            Check(TokenKind::KwLet) || IsTypeKeyword(Current().kind)) {
            StmtNode* decl = ParseVarDecl(true, out_error);
            if (decl == nullptr) {
                return nullptr;
            }
            // Yürütülebilir deyimlerden önce tanımlananlar global alana alınır ki task ve on
            // olay geri çağırımları (captureless C callbacks) bunlara doğrudan erişebilsin.
            if (!seen_top_exec) {
                if (!seen_function) {
                    globals.push_back(decl);
                } else {
                    post_globals.push_back(decl);
                }
            } else {
                top_statements.push_back(decl);
            }
            continue;
        }

        // Betik tarzı üst düzey çalıştırılabilir deyimler (show, when, repeat, keep, on, çağrı vb.)
        StmtNode* stmt = ParseStatement(out_error);
        if (stmt == nullptr) {
            return nullptr;
        }
        seen_top_exec = true;
        top_statements.push_back(stmt);
    }

    if (!import_directives.empty()) {
        program->import_directives = m_arena.AllocArray<StmtNode*>(import_directives.size());
        if (program->import_directives == nullptr) {
            SetError(Current(), "Arena bellek tahsisi başarısız (import_directives).", out_error);
            return nullptr;
        }
        for (size_t i = 0u; i < import_directives.size(); ++i) {
            program->import_directives[i] = import_directives[i];
        }
        program->import_directive_count = import_directives.size();
    }

    if (!use_directives.empty()) {
        program->use_directives = m_arena.AllocArray<StmtNode*>(use_directives.size());
        if (program->use_directives == nullptr) {
            SetError(Current(), "Arena bellek tahsisi başarısız (use_directives).", out_error);
            return nullptr;
        }
        for (size_t i = 0u; i < use_directives.size(); ++i) {
            program->use_directives[i] = use_directives[i];
        }
        program->use_directive_count = use_directives.size();
    }

    if (!globals.empty()) {
        program->globals = m_arena.AllocArray<StmtNode*>(globals.size());
        if (program->globals == nullptr) {
            SetError(Current(), "Arena bellek tahsisi başarısız (globals).", out_error);
            return nullptr;
        }
        for (size_t i = 0u; i < globals.size(); ++i) {
            program->globals[i] = globals[i];
        }
        program->global_count = globals.size();
    }

    if (!functions.empty()) {
        program->functions = m_arena.AllocArray<FunctionDecl*>(functions.size());
        if (program->functions == nullptr) {
            SetError(Current(), "Arena bellek tahsisi başarısız (functions).", out_error);
            return nullptr;
        }
        for (size_t i = 0u; i < functions.size(); ++i) {
            program->functions[i] = functions[i];
        }
        program->function_count = functions.size();
    }

    if (!post_globals.empty()) {
        program->post_globals = m_arena.AllocArray<StmtNode*>(post_globals.size());
        if (program->post_globals == nullptr) {
            SetError(Current(), "Arena bellek tahsisi başarısız (post_globals).", out_error);
            return nullptr;
        }
        for (size_t i = 0u; i < post_globals.size(); ++i) {
            program->post_globals[i] = post_globals[i];
        }
        program->post_global_count = post_globals.size();
    }

    if (!top_statements.empty()) {
        program->top_statements = m_arena.AllocArray<StmtNode*>(top_statements.size());
        if (program->top_statements == nullptr) {
            SetError(Current(), "Arena bellek tahsisi başarısız (top_statements).", out_error);
            return nullptr;
        }
        for (size_t i = 0u; i < top_statements.size(); ++i) {
            program->top_statements[i] = top_statements[i];
        }
        program->top_statement_count = top_statements.size();
    }

    return program;
}

FunctionDecl* Parser::ParseTaskFunction(std::string& out_error) {
    const Token task_tok = Advance(); // 'task'
    if (!Check(TokenKind::Identifier)) {
        SetError(Current(), "'task' sonrasında görev (fonksiyon) adı bekleniyor.", out_error);
        return nullptr;
    }
    const Token name_tok = Advance();

    // Parametre listesi opsiyoneldir: task main() veya task main
    std::vector<ParamDecl> params;
    if (Match(TokenKind::LParen)) {
        SkipNewlines();
        if (!Check(TokenKind::RParen)) {
            do {
                SkipNewlines();
                BstTypeKind param_type = BstTypeKind::Inferred;
                Token param_name{};
                if (IsTypeKeyword(Current().kind)) {
                    if (Check(TokenKind::KwVoid)) {
                        SetError(Current(), "Parametre tipi 'void' olamaz.", out_error);
                        return nullptr;
                    }
                    param_type = ToTypeKind(Advance().kind);
                    if (!Check(TokenKind::Identifier)) {
                        SetError(Current(), "Parametre adı bekleniyor.", out_error);
                        return nullptr;
                    }
                    param_name = Advance();
                } else if (Check(TokenKind::Identifier)) {
                    param_name = Advance();
                    // İsteğe bağlı tip belirtimi: param: int
                    if (Match(TokenKind::Colon)) {
                        if (!IsTypeKeyword(Current().kind) || Check(TokenKind::KwVoid)) {
                            SetError(Current(), "Geçerli parametre tipi bekleniyor (int, float, bool, string).", out_error);
                            return nullptr;
                        }
                        param_type = ToTypeKind(Advance().kind);
                    }
                } else {
                    SetError(Current(), "Parametre adı bekleniyor.", out_error);
                    return nullptr;
                }
                params.push_back(ParamDecl{param_type, m_arena.CopyString(param_name.lexeme)});
                SkipNewlines();
            } while (Match(TokenKind::Comma));
        }
        if (!Expect(TokenKind::RParen, ")", out_error)) {
            return nullptr;
        }
    }

    // İsteğe bağlı dönüş tipi: task topla(a, b): int
    BstTypeKind ret_type = BstTypeKind::Inferred;
    if (Match(TokenKind::Colon)) {
        if (!IsTypeKeyword(Current().kind)) {
            SetError(Current(), "Geçerli dönüş tipi bekleniyor.", out_error);
            return nullptr;
        }
        ret_type = ToTypeKind(Advance().kind);
    }

    StmtNode* body = nullptr;
    bool is_arrow_task = false;

    if (Match(TokenKind::Arrow)) {
        // Tek satırlık görev: task selamla(kisi) -> show "Merhaba, " + kisi
        // veya ifade dönüşlü: task kare(x) -> x * x
        is_arrow_task = true;
        const Token body_tok = Current();
        StmtNode* single_stmt = nullptr;

        if (Check(TokenKind::KwShow) || Check(TokenKind::KwGive) ||
            Check(TokenKind::KwReturn) || Check(TokenKind::KwPrint) ||
            Check(TokenKind::KwPrintln) || Check(TokenKind::KwMake) ||
            Check(TokenKind::KwLock) || Check(TokenKind::KwLet) ||
            Check(TokenKind::KwWhen) || Check(TokenKind::KwIf) ||
            Check(TokenKind::KwRepeat) || Check(TokenKind::KwKeep) ||
            Check(TokenKind::KwWhile) || Check(TokenKind::KwFor) ||
            Check(TokenKind::KwOn) || Check(TokenKind::KwWait) ||
            Check(TokenKind::KwUse) || Check(TokenKind::KwAnimate)) {
            single_stmt = ParseStatement(out_error);
            if (single_stmt == nullptr) {
                return nullptr;
            }
        } else {
            ExprNode* expr = ParseExpression(out_error);
            if (expr == nullptr) {
                return nullptr;
            }
            if (!ConsumeBstTerminator(out_error)) {
                return nullptr;
            }
            single_stmt = m_arena.Make<StmtNode>();
            if (single_stmt == nullptr) {
                SetError(body_tok, "Arena bellek tahsisi başarısız (arrow return).", out_error);
                return nullptr;
            }
            // C++20 auto dönüş tipinde `return void_call();` de geçerli olduğundan
            // ok gövdeli ifadeler doğrudan return ile sarılarak hem değer hem void görevlerini destekler.
            single_stmt->kind = StmtKind::Return;
            single_stmt->expr = expr;
            single_stmt->line = body_tok.line;
            single_stmt->column = body_tok.column;
        }

        body = m_arena.Make<StmtNode>();
        if (body == nullptr) {
            SetError(body_tok, "Arena bellek tahsisi başarısız (arrow block).", out_error);
            return nullptr;
        }
        body->kind = StmtKind::Block;
        body->line = body_tok.line;
        body->column = body_tok.column;
        body->statements = m_arena.AllocArray<StmtNode*>(1u);
        if (body->statements == nullptr) {
            SetError(body_tok, "Arena bellek tahsisi başarısız (arrow stmts).", out_error);
            return nullptr;
        }
        body->statements[0] = single_stmt;
        body->statement_count = 1u;
    } else if (Check(TokenKind::LBrace)) {
        body = ParseBraceBlock(out_error);
        if (body == nullptr) {
            return nullptr;
        }
    } else {
        SkipNewlines();
        body = ParseEndBlock(false, task_tok, out_error);
        if (body == nullptr) {
            return nullptr;
        }
        if (!Expect(TokenKind::KwEnd, "end", out_error)) {
            return nullptr;
        }
        SkipNewlines();
    }

    FunctionDecl* fn = m_arena.Make<FunctionDecl>();
    if (fn == nullptr) {
        SetError(name_tok, "Arena bellek tahsisi başarısız (FunctionDecl).", out_error);
        return nullptr;
    }
    fn->return_type = ret_type;
    fn->name = m_arena.CopyString(name_tok.lexeme);
    fn->body = body;
    fn->is_arrow_task = is_arrow_task;
    fn->line = task_tok.line;
    fn->column = task_tok.column;

    if (!params.empty()) {
        fn->params = m_arena.AllocArray<ParamDecl>(params.size());
        if (fn->params == nullptr) {
            SetError(name_tok, "Arena bellek tahsisi başarısız (params).", out_error);
            return nullptr;
        }
        for (size_t i = 0u; i < params.size(); ++i) {
            fn->params[i] = params[i];
        }
        fn->param_count = params.size();
    }

    return fn;
}

FunctionDecl* Parser::ParseLegacyFunction(
    BstTypeKind ret_type,
    const Token& name_tok,
    std::string& out_error
) {
    if (!Expect(TokenKind::LParen, "(", out_error)) {
        return nullptr;
    }

    std::vector<ParamDecl> params;
    SkipNewlines();
    if (!Check(TokenKind::RParen)) {
        do {
            SkipNewlines();
            if (!IsTypeKeyword(Current().kind) || Check(TokenKind::KwVoid)) {
                SetError(Current(), "Geçerli bir parametre tipi bekleniyor (int, float, bool, string).", out_error);
                return nullptr;
            }
            const BstTypeKind param_type = ToTypeKind(Advance().kind);
            if (!Check(TokenKind::Identifier)) {
                SetError(Current(), "Parametre adı bekleniyor.", out_error);
                return nullptr;
            }
            const Token param_name = Advance();
            params.push_back(ParamDecl{param_type, m_arena.CopyString(param_name.lexeme)});
            SkipNewlines();
        } while (Match(TokenKind::Comma));
    }

    if (!Expect(TokenKind::RParen, ")", out_error)) {
        return nullptr;
    }
    SkipNewlines();

    StmtNode* body = ParseBraceBlock(out_error);
    if (body == nullptr) {
        return nullptr;
    }

    FunctionDecl* fn = m_arena.Make<FunctionDecl>();
    if (fn == nullptr) {
        SetError(name_tok, "Arena bellek tahsisi başarısız (FunctionDecl).", out_error);
        return nullptr;
    }

    fn->return_type = ret_type;
    fn->name = m_arena.CopyString(name_tok.lexeme);
    fn->body = body;
    fn->line = name_tok.line;
    fn->column = name_tok.column;

    if (!params.empty()) {
        fn->params = m_arena.AllocArray<ParamDecl>(params.size());
        if (fn->params == nullptr) {
            SetError(name_tok, "Arena bellek tahsisi başarısız (params).", out_error);
            return nullptr;
        }
        for (size_t i = 0u; i < params.size(); ++i) {
            fn->params[i] = params[i];
        }
        fn->param_count = params.size();
    }

    return fn;
}

StmtNode* Parser::ParseBraceBlock(std::string& out_error) {
    const Token brace_tok = Current();
    if (!Expect(TokenKind::LBrace, "{", out_error)) {
        return nullptr;
    }

    std::vector<StmtNode*> stmts;
    while (!Check(TokenKind::RBrace) && !Check(TokenKind::EndOfFile)) {
        SkipNewlinesAndSemicolons();
        if (Check(TokenKind::RBrace) || Check(TokenKind::EndOfFile)) {
            break;
        }
        StmtNode* st = ParseStatement(out_error);
        if (st == nullptr) {
            return nullptr;
        }
        stmts.push_back(st);
    }

    if (!Expect(TokenKind::RBrace, "}", out_error)) {
        return nullptr;
    }

    StmtNode* block = m_arena.Make<StmtNode>();
    if (block == nullptr) {
        SetError(brace_tok, "Arena bellek tahsisi başarısız (Block).", out_error);
        return nullptr;
    }
    block->kind = StmtKind::Block;
    block->line = brace_tok.line;
    block->column = brace_tok.column;

    if (!stmts.empty()) {
        block->statements = m_arena.AllocArray<StmtNode*>(stmts.size());
        if (block->statements == nullptr) {
            SetError(brace_tok, "Arena bellek tahsisi başarısız (statements).", out_error);
            return nullptr;
        }
        for (size_t i = 0u; i < stmts.size(); ++i) {
            block->statements[i] = stmts[i];
        }
        block->statement_count = stmts.size();
    }
    return block;
}

StmtNode* Parser::ParseEndBlock(bool stop_on_otherwise, const Token& start_tok, std::string& out_error) {
    std::vector<StmtNode*> stmts;
    while (!Check(TokenKind::EndOfFile) && !Check(TokenKind::KwEnd)) {
        SkipNewlinesAndSemicolons();
        if (Check(TokenKind::EndOfFile) || Check(TokenKind::KwEnd)) {
            break;
        }
        if (stop_on_otherwise && (Check(TokenKind::KwOtherwise) || Check(TokenKind::KwElse))) {
            break;
        }
        StmtNode* st = ParseStatement(out_error);
        if (st == nullptr) {
            return nullptr;
        }
        stmts.push_back(st);
    }

    StmtNode* block = m_arena.Make<StmtNode>();
    if (block == nullptr) {
        SetError(start_tok, "Arena bellek tahsisi başarısız (EndBlock).", out_error);
        return nullptr;
    }
    block->kind = StmtKind::Block;
    block->line = start_tok.line;
    block->column = start_tok.column;

    if (!stmts.empty()) {
        block->statements = m_arena.AllocArray<StmtNode*>(stmts.size());
        if (block->statements == nullptr) {
            SetError(start_tok, "Arena bellek tahsisi başarısız (end block stmts).", out_error);
            return nullptr;
        }
        for (size_t i = 0u; i < stmts.size(); ++i) {
            block->statements[i] = stmts[i];
        }
        block->statement_count = stmts.size();
    }
    return block;
}

StmtNode* Parser::ParseStatement(std::string& out_error) {
    SkipNewlines();

    if (Check(TokenKind::LBrace)) {
        return ParseBraceBlock(out_error);
    }
    if (Check(TokenKind::KwMake) || Check(TokenKind::KwLock) ||
        Check(TokenKind::KwLet) || IsTypeKeyword(Current().kind)) {
        return ParseVarDecl(true, out_error);
    }
    if (Check(TokenKind::KwWhen)) {
        return ParseWhenStmt(out_error);
    }
    if (Check(TokenKind::KwIf)) {
        return ParseIfStmt(out_error);
    }
    if (Check(TokenKind::KwRepeat)) {
        return ParseRepeatStmt(out_error);
    }
    if (Check(TokenKind::KwKeep)) {
        return ParseKeepStmt(out_error);
    }
    if (Check(TokenKind::KwWhile)) {
        return ParseWhileStmt(out_error);
    }
    if (Check(TokenKind::KwFor)) {
        return ParseForStmt(out_error);
    }
    if (Check(TokenKind::KwGive) || Check(TokenKind::KwReturn)) {
        return ParseReturnStmt(out_error);
    }
    if (Check(TokenKind::KwShow)) {
        return ParseShowStmt(out_error);
    }
    if (Check(TokenKind::KwPrint) || Check(TokenKind::KwPrintln)) {
        return ParsePrintStmt(true, out_error);
    }
    if (Check(TokenKind::KwOn)) {
        return ParseOnEventStmt(out_error);
    }
    if (Check(TokenKind::KwWait)) {
        return ParseWaitStmt(out_error);
    }
    if (Check(TokenKind::KwUse)) {
        return ParseUseStmt(out_error);
    }
    if (Check(TokenKind::PackageImport) || IsBangPackageImportAhead()) {
        return ParseImportPkgStmt(out_error);
    }
    if (Check(TokenKind::KwAnimate)) {
        return ParseAnimateStmt(out_error);
    }
    if (Check(TokenKind::KwBreak)) {
        const Token tok = Advance();
        if (!ConsumeBstTerminator(out_error)) return nullptr;
        StmtNode* node = m_arena.Make<StmtNode>();
        if (node == nullptr) {
            SetError(tok, "Arena bellek tahsisi başarısız (Break).", out_error);
            return nullptr;
        }
        node->kind = StmtKind::Break;
        node->line = tok.line;
        node->column = tok.column;
        return node;
    }
    if (Check(TokenKind::KwContinue)) {
        const Token tok = Advance();
        if (!ConsumeBstTerminator(out_error)) return nullptr;
        StmtNode* node = m_arena.Make<StmtNode>();
        if (node == nullptr) {
            SetError(tok, "Arena bellek tahsisi başarısız (Continue).", out_error);
            return nullptr;
        }
        node->kind = StmtKind::Continue;
        node->line = tok.line;
        node->column = tok.column;
        return node;
    }

    const Token start_tok = Current();
    ExprNode* expr = ParseExpression(out_error);
    if (expr == nullptr) {
        return nullptr;
    }
    if (!ConsumeBstTerminator(out_error)) {
        return nullptr;
    }

    StmtNode* stmt = m_arena.Make<StmtNode>();
    if (stmt == nullptr) {
        SetError(start_tok, "Arena bellek tahsisi başarısız (ExprStmt).", out_error);
        return nullptr;
    }
    stmt->kind = StmtKind::ExprStmt;
    stmt->expr = expr;
    stmt->line = start_tok.line;
    stmt->column = start_tok.column;
    return stmt;
}

StmtNode* Parser::ParseVarDecl(bool allow_terminator, std::string& out_error) {
    const Token type_tok = Advance();
    const bool is_const = (type_tok.kind == TokenKind::KwLock);
    BstTypeKind var_type = BstTypeKind::Inferred;
    if (type_tok.kind != TokenKind::KwMake &&
        type_tok.kind != TokenKind::KwLock &&
        type_tok.kind != TokenKind::KwLet) {
        var_type = ToTypeKind(type_tok.kind);
    }

    if (var_type == BstTypeKind::Void) {
        SetError(type_tok, "'void' tipinde değişken tanımlanamaz.", out_error);
        return nullptr;
    }

    if (!Check(TokenKind::Identifier)) {
        SetError(Current(), "Değişken adı bekleniyor.", out_error);
        return nullptr;
    }
    const Token name_tok = Advance();

    // Opsiyonel açık tip belirtimi: make x: int = 5
    if (var_type == BstTypeKind::Inferred && Match(TokenKind::Colon)) {
        if (!IsTypeKeyword(Current().kind) || Check(TokenKind::KwVoid)) {
            SetError(Current(), "Geçerli bir değişken tipi bekleniyor (int, float, bool, string).", out_error);
            return nullptr;
        }
        var_type = ToTypeKind(Advance().kind);
    }

    ExprNode* init_expr = nullptr;
    if (Match(TokenKind::Assign)) {
        SkipNewlines();
        init_expr = ParseExpression(out_error);
        if (init_expr == nullptr) {
            return nullptr;
        }
    } else if (var_type == BstTypeKind::Inferred || is_const) {
        SetError(name_tok, "'make'/'lock'/'let' bildirimi için başlangıç değeri ('=') zorunludur.", out_error);
        return nullptr;
    }

    if (allow_terminator && !ConsumeBstTerminator(out_error)) {
        return nullptr;
    }

    StmtNode* node = m_arena.Make<StmtNode>();
    if (node == nullptr) {
        SetError(name_tok, "Arena bellek tahsisi başarısız (VarDecl).", out_error);
        return nullptr;
    }
    node->kind = StmtKind::VarDecl;
    node->var_type = var_type;
    node->is_const = is_const;
    node->var_name = m_arena.CopyString(name_tok.lexeme);
    node->init_expr = init_expr;
    node->line = type_tok.line;
    node->column = type_tok.column;
    return node;
}

StmtNode* Parser::ParseWhenStmt(std::string& out_error) {
    const Token when_tok = Advance(); // 'when'
    ExprNode* cond = ParseExpression(out_error);
    if (cond == nullptr) {
        return nullptr;
    }

    StmtNode* then_branch = nullptr;
    StmtNode* else_branch = nullptr;

    if (Match(TokenKind::Arrow)) {
        // Tek satırlık kısa koşul: when x > 0 -> show x
        then_branch = ParseStatement(out_error);
        if (then_branch == nullptr) {
            return nullptr;
        }
    } else if (Check(TokenKind::LBrace)) {
        then_branch = ParseBraceBlock(out_error);
        if (then_branch == nullptr) {
            return nullptr;
        }
        SkipNewlines();
        if (Match(TokenKind::KwOtherwise) || Match(TokenKind::KwElse)) {
            if (Check(TokenKind::KwWhen)) {
                else_branch = ParseWhenStmt(out_error);
            } else {
                SkipNewlines();
                else_branch = ParseStatement(out_error);
            }
            if (else_branch == nullptr) {
                return nullptr;
            }
        }
    } else {
        SkipNewlines();
        then_branch = ParseEndBlock(true, when_tok, out_error);
        if (then_branch == nullptr) {
            return nullptr;
        }

        if (Match(TokenKind::KwOtherwise) || Match(TokenKind::KwElse)) {
            // 'otherwise when <koşul>' zinciri tek ortak 'end' ile kapanır.
            if (Check(TokenKind::KwWhen)) {
                else_branch = ParseWhenStmt(out_error);
                if (else_branch == nullptr) {
                    return nullptr;
                }
            } else {
                const Token else_tok = Current();
                SkipNewlines();
                else_branch = ParseEndBlock(false, else_tok, out_error);
                if (else_branch == nullptr) {
                    return nullptr;
                }
                if (!Expect(TokenKind::KwEnd, "end", out_error)) {
                    return nullptr;
                }
                SkipNewlines();
            }
        } else {
            if (!Expect(TokenKind::KwEnd, "end", out_error)) {
                return nullptr;
            }
            SkipNewlines();
        }
    }

    StmtNode* node = m_arena.Make<StmtNode>();
    if (node == nullptr) {
        SetError(when_tok, "Arena bellek tahsisi başarısız (When).", out_error);
        return nullptr;
    }
    node->kind = StmtKind::If;
    node->expr = cond;
    node->then_branch = then_branch;
    node->else_branch = else_branch;
    node->line = when_tok.line;
    node->column = when_tok.column;
    return node;
}

StmtNode* Parser::ParseIfStmt(std::string& out_error) {
    const Token if_tok = Advance();
    ExprNode* cond = nullptr;
    if (Match(TokenKind::LParen)) {
        SkipNewlines();
        cond = ParseExpression(out_error);
        if (cond == nullptr) return nullptr;
        SkipNewlines();
        if (!Expect(TokenKind::RParen, ")", out_error)) return nullptr;
    } else {
        cond = ParseExpression(out_error);
        if (cond == nullptr) return nullptr;
    }

    SkipNewlines();
    StmtNode* then_branch = ParseStatement(out_error);
    if (then_branch == nullptr) return nullptr;

    StmtNode* else_branch = nullptr;
    SkipNewlines();
    if (Match(TokenKind::KwElse)) {
        SkipNewlines();
        else_branch = ParseStatement(out_error);
        if (else_branch == nullptr) return nullptr;
    }

    StmtNode* node = m_arena.Make<StmtNode>();
    if (node == nullptr) {
        SetError(if_tok, "Arena bellek tahsisi başarısız (If).", out_error);
        return nullptr;
    }
    node->kind = StmtKind::If;
    node->expr = cond;
    node->then_branch = then_branch;
    node->else_branch = else_branch;
    node->line = if_tok.line;
    node->column = if_tok.column;
    return node;
}

StmtNode* Parser::ParseRepeatStmt(std::string& out_error) {
    const Token rep_tok = Advance(); // 'repeat'
    if (!Check(TokenKind::Identifier)) {
        SetError(Current(), "'repeat' sonrasında döngü değişken adı bekleniyor (ör. repeat i in 1..10).", out_error);
        return nullptr;
    }
    const Token var_tok = Advance();
    if (!Expect(TokenKind::KwIn, "in", out_error)) {
        return nullptr;
    }

    ExprNode* range_start = ParseExpression(out_error);
    if (range_start == nullptr) {
        return nullptr;
    }
    if (!Expect(TokenKind::DotDot, "..", out_error)) {
        return nullptr;
    }
    ExprNode* range_end = ParseExpression(out_error);
    if (range_end == nullptr) {
        return nullptr;
    }

    StmtNode* body = nullptr;
    if (Match(TokenKind::Arrow)) {
        body = ParseStatement(out_error);
        if (body == nullptr) return nullptr;
    } else if (Check(TokenKind::LBrace)) {
        body = ParseBraceBlock(out_error);
        if (body == nullptr) return nullptr;
    } else {
        SkipNewlines();
        body = ParseEndBlock(false, rep_tok, out_error);
        if (body == nullptr) return nullptr;
        if (!Expect(TokenKind::KwEnd, "end", out_error)) return nullptr;
        SkipNewlines();
    }

    StmtNode* node = m_arena.Make<StmtNode>();
    if (node == nullptr) {
        SetError(rep_tok, "Arena bellek tahsisi başarısız (RepeatRange).", out_error);
        return nullptr;
    }
    node->kind = StmtKind::RepeatRange;
    node->var_name = m_arena.CopyString(var_tok.lexeme);
    node->expr = range_start;
    node->for_cond = range_end;
    node->loop_body = body;
    node->line = rep_tok.line;
    node->column = rep_tok.column;
    return node;
}

StmtNode* Parser::ParseKeepStmt(std::string& out_error) {
    const Token keep_tok = Advance(); // 'keep'
    ExprNode* cond = ParseExpression(out_error);
    if (cond == nullptr) {
        return nullptr;
    }

    StmtNode* body = nullptr;
    if (Match(TokenKind::Arrow)) {
        body = ParseStatement(out_error);
        if (body == nullptr) return nullptr;
    } else if (Check(TokenKind::LBrace)) {
        body = ParseBraceBlock(out_error);
        if (body == nullptr) return nullptr;
    } else {
        SkipNewlines();
        body = ParseEndBlock(false, keep_tok, out_error);
        if (body == nullptr) return nullptr;
        if (!Expect(TokenKind::KwEnd, "end", out_error)) return nullptr;
        SkipNewlines();
    }

    StmtNode* node = m_arena.Make<StmtNode>();
    if (node == nullptr) {
        SetError(keep_tok, "Arena bellek tahsisi başarısız (Keep).", out_error);
        return nullptr;
    }
    node->kind = StmtKind::While;
    node->expr = cond;
    node->loop_body = body;
    node->line = keep_tok.line;
    node->column = keep_tok.column;
    return node;
}

StmtNode* Parser::ParseWhileStmt(std::string& out_error) {
    const Token tok = Advance();
    ExprNode* cond = nullptr;
    if (Match(TokenKind::LParen)) {
        SkipNewlines();
        cond = ParseExpression(out_error);
        if (cond == nullptr) return nullptr;
        SkipNewlines();
        if (!Expect(TokenKind::RParen, ")", out_error)) return nullptr;
    } else {
        cond = ParseExpression(out_error);
        if (cond == nullptr) return nullptr;
    }

    SkipNewlines();
    StmtNode* body = ParseStatement(out_error);
    if (body == nullptr) return nullptr;

    StmtNode* node = m_arena.Make<StmtNode>();
    if (node == nullptr) {
        SetError(tok, "Arena bellek tahsisi başarısız (While).", out_error);
        return nullptr;
    }
    node->kind = StmtKind::While;
    node->expr = cond;
    node->loop_body = body;
    node->line = tok.line;
    node->column = tok.column;
    return node;
}

StmtNode* Parser::ParseForStmt(std::string& out_error) {
    const Token tok = Advance();
    if (!Expect(TokenKind::LParen, "(", out_error)) return nullptr;

    StmtNode* init_stmt = nullptr;
    if (!Check(TokenKind::Semicolon)) {
        if (IsTypeKeyword(Current().kind) || Check(TokenKind::KwLet) || Check(TokenKind::KwMake)) {
            init_stmt = ParseVarDecl(false, out_error);
            if (init_stmt == nullptr) return nullptr;
        } else {
            ExprNode* init_expr = ParseExpression(out_error);
            if (init_expr == nullptr) return nullptr;
            init_stmt = m_arena.Make<StmtNode>();
            if (init_stmt == nullptr) {
                SetError(tok, "Arena bellek tahsisi başarısız (for init).", out_error);
                return nullptr;
            }
            init_stmt->kind = StmtKind::ExprStmt;
            init_stmt->expr = init_expr;
            init_stmt->line = init_expr->line;
            init_stmt->column = init_expr->column;
        }
    }
    if (!Expect(TokenKind::Semicolon, ";", out_error)) return nullptr;

    ExprNode* cond_expr = nullptr;
    if (!Check(TokenKind::Semicolon)) {
        cond_expr = ParseExpression(out_error);
        if (cond_expr == nullptr) return nullptr;
    }
    if (!Expect(TokenKind::Semicolon, ";", out_error)) return nullptr;

    ExprNode* step_expr = nullptr;
    if (!Check(TokenKind::RParen)) {
        step_expr = ParseExpression(out_error);
        if (step_expr == nullptr) return nullptr;
    }
    if (!Expect(TokenKind::RParen, ")", out_error)) return nullptr;

    SkipNewlines();
    StmtNode* body = ParseStatement(out_error);
    if (body == nullptr) return nullptr;

    StmtNode* node = m_arena.Make<StmtNode>();
    if (node == nullptr) {
        SetError(tok, "Arena bellek tahsisi başarısız (For).", out_error);
        return nullptr;
    }
    node->kind = StmtKind::For;
    node->for_init = init_stmt;
    node->for_cond = cond_expr;
    node->for_step = step_expr;
    node->loop_body = body;
    node->line = tok.line;
    node->column = tok.column;
    return node;
}

StmtNode* Parser::ParseReturnStmt(std::string& out_error) {
    const Token tok = Advance(); // 'give' veya 'return'
    ExprNode* value = nullptr;
    if (!IsBstStmtBoundary()) {
        value = ParseExpression(out_error);
        if (value == nullptr) return nullptr;
    }
    if (!ConsumeBstTerminator(out_error)) return nullptr;

    StmtNode* node = m_arena.Make<StmtNode>();
    if (node == nullptr) {
        SetError(tok, "Arena bellek tahsisi başarısız (Return).", out_error);
        return nullptr;
    }
    node->kind = StmtKind::Return;
    node->expr = value;
    node->line = tok.line;
    node->column = tok.column;
    return node;
}

StmtNode* Parser::ParseShowStmt(std::string& out_error) {
    const Token tok = Advance(); // 'show'
    std::vector<ExprNode*> args;

    // Boş show satırı -> boş satır yazdırır.
    if (!IsBstStmtBoundary()) {
        bool parsed_as_parens = false;
        if (Check(TokenKind::LParen)) {
            // show("a", "b") ile show (1 + 2) * 3 arasındaki ayrımı kesin yapmak için
            // parantezli çağrı biçimi denenir; ')' sonrası deyim sınırı değilse geri sarılır.
            const size_t saved_pos = m_pos;
            std::string probe_err;
            Advance(); // '('
            SkipNewlines();
            std::vector<ExprNode*> paren_args;
            bool ok = true;
            if (!Check(TokenKind::RParen)) {
                do {
                    SkipNewlines();
                    ExprNode* arg = ParseExpression(probe_err);
                    if (arg == nullptr) {
                        ok = false;
                        break;
                    }
                    paren_args.push_back(arg);
                    SkipNewlines();
                } while (Match(TokenKind::Comma));
            }
            if (ok && Match(TokenKind::RParen) && (paren_args.size() != 1u || IsBstStmtBoundary())) {
                args = std::move(paren_args);
                parsed_as_parens = true;
            } else {
                m_pos = saved_pos;
            }
        }

        if (!parsed_as_parens) {
            do {
                ExprNode* arg = ParseExpression(out_error);
                if (arg == nullptr) return nullptr;
                args.push_back(arg);
            } while (Match(TokenKind::Comma));
        }
    }

    if (!ConsumeBstTerminator(out_error)) {
        return nullptr;
    }

    StmtNode* node = m_arena.Make<StmtNode>();
    if (node == nullptr) {
        SetError(tok, "Arena bellek tahsisi başarısız (Show).", out_error);
        return nullptr;
    }
    node->kind = StmtKind::Print;
    node->print_newline = true;
    node->line = tok.line;
    node->column = tok.column;

    if (!args.empty()) {
        node->print_args = m_arena.AllocArray<ExprNode*>(args.size());
        if (node->print_args == nullptr) {
            SetError(tok, "Arena bellek tahsisi başarısız (show_args).", out_error);
            return nullptr;
        }
        for (size_t i = 0u; i < args.size(); ++i) {
            node->print_args[i] = args[i];
        }
        node->print_arg_count = args.size();
    }
    return node;
}

StmtNode* Parser::ParsePrintStmt(bool newline, std::string& out_error) {
    const Token tok = Advance();
    std::vector<ExprNode*> args;

    if (Match(TokenKind::LParen)) {
        SkipNewlines();
        if (!Check(TokenKind::RParen)) {
            do {
                SkipNewlines();
                ExprNode* arg = ParseExpression(out_error);
                if (arg == nullptr) return nullptr;
                args.push_back(arg);
                SkipNewlines();
            } while (Match(TokenKind::Comma));
        }
        if (!Expect(TokenKind::RParen, ")", out_error)) return nullptr;
    } else if (!IsBstStmtBoundary()) {
        do {
            ExprNode* arg = ParseExpression(out_error);
            if (arg == nullptr) return nullptr;
            args.push_back(arg);
        } while (Match(TokenKind::Comma));
    }

    if (!ConsumeBstTerminator(out_error)) return nullptr;

    StmtNode* node = m_arena.Make<StmtNode>();
    if (node == nullptr) {
        SetError(tok, "Arena bellek tahsisi başarısız (Print).", out_error);
        return nullptr;
    }
    node->kind = StmtKind::Print;
    node->print_newline = newline;
    node->line = tok.line;
    node->column = tok.column;

    if (!args.empty()) {
        node->print_args = m_arena.AllocArray<ExprNode*>(args.size());
        if (node->print_args == nullptr) {
            SetError(tok, "Arena bellek tahsisi başarısız (print_args).", out_error);
            return nullptr;
        }
        for (size_t i = 0u; i < args.size(); ++i) {
            node->print_args[i] = args[i];
        }
        node->print_arg_count = args.size();
    }
    return node;
}

StmtNode* Parser::ParseOnEventStmt(std::string& out_error) {
    const Token on_tok = Advance(); // 'on'
    if (!Check(TokenKind::Identifier)) {
        SetError(Current(), "'on' sonrasında hedef UI bileşen kimliği bekleniyor (ör. on btn_baslat.press).", out_error);
        return nullptr;
    }
    const Token widget_tok = Advance();
    if (!Expect(TokenKind::Dot, ".", out_error)) {
        return nullptr;
    }
    if (!Check(TokenKind::Identifier)) {
        SetError(Current(), "'.' sonrasında olay adı bekleniyor (ör. press, click, change).", out_error);
        return nullptr;
    }
    const Token event_tok = Advance();

    StmtNode* body = nullptr;
    if (Match(TokenKind::Arrow)) {
        StmtNode* single = ParseStatement(out_error);
        if (single == nullptr) return nullptr;
        body = m_arena.Make<StmtNode>();
        if (body == nullptr) {
            SetError(on_tok, "Arena bellek tahsisi başarısız (on arrow block).", out_error);
            return nullptr;
        }
        body->kind = StmtKind::Block;
        body->line = single->line;
        body->column = single->column;
        body->statements = m_arena.AllocArray<StmtNode*>(1u);
        if (body->statements == nullptr) {
            SetError(on_tok, "Arena bellek tahsisi başarısız (on arrow stmts).", out_error);
            return nullptr;
        }
        body->statements[0] = single;
        body->statement_count = 1u;
    } else if (Check(TokenKind::LBrace)) {
        body = ParseBraceBlock(out_error);
        if (body == nullptr) return nullptr;
    } else {
        SkipNewlines();
        body = ParseEndBlock(false, on_tok, out_error);
        if (body == nullptr) return nullptr;
        if (!Expect(TokenKind::KwEnd, "end", out_error)) return nullptr;
        SkipNewlines();
    }

    StmtNode* node = m_arena.Make<StmtNode>();
    if (node == nullptr) {
        SetError(on_tok, "Arena bellek tahsisi başarısız (OnEvent).", out_error);
        return nullptr;
    }
    node->kind = StmtKind::OnEvent;
    node->event_widget = m_arena.CopyString(widget_tok.lexeme);
    node->event_name = m_arena.CopyString(event_tok.lexeme);
    node->loop_body = body;
    node->line = on_tok.line;
    node->column = on_tok.column;
    return node;
}

StmtNode* Parser::ParseWaitStmt(std::string& out_error) {
    const Token wait_tok = Advance(); // 'wait'
    ExprNode* ms_expr = ParseExpression(out_error);
    if (ms_expr == nullptr) {
        return nullptr;
    }
    // İsteğe bağlı birim soneki (ör. `wait 250ms` -> `250` + `ms`) desteklenir.
    if (Check(TokenKind::Identifier) && Current().lexeme == "ms") {
        Advance();
    }
    if (!ConsumeBstTerminator(out_error)) {
        return nullptr;
    }

    StmtNode* node = m_arena.Make<StmtNode>();
    if (node == nullptr) {
        SetError(wait_tok, "Arena bellek tahsisi başarısız (Wait).", out_error);
        return nullptr;
    }
    node->kind = StmtKind::Wait;
    node->expr = ms_expr;
    node->line = wait_tok.line;
    node->column = wait_tok.column;
    return node;
}

StmtNode* Parser::ParseUseStmt(std::string& out_error) {
    const Token use_tok = Advance(); // 'use'
    if (!Check(TokenKind::StringLiteral)) {
        SetError(Current(), "'use' sonrasında tırnak içinde tasarım dosyası yolu bekleniyor (ör. use \"app.bsd\").", out_error);
        return nullptr;
    }
    const Token path_tok = Advance();
    if (!ConsumeBstTerminator(out_error)) {
        return nullptr;
    }

    StmtNode* node = m_arena.Make<StmtNode>();
    if (node == nullptr) {
        SetError(use_tok, "Arena bellek tahsisi başarısız (Use).", out_error);
        return nullptr;
    }
    node->kind = StmtKind::Use;
    node->use_path = m_arena.CopyString(UnquoteString(path_tok.lexeme));
    node->line = use_tok.line;
    node->column = use_tok.column;
    return node;
}

bool Parser::IsBangPackageImportAhead() const noexcept {
    if (!Check(TokenKind::Bang) || Peek(1u).kind != TokenKind::Identifier) {
        return false;
    }
    // '!paket_adi' veya '!boost-rules-ai' gibi satır sonu/EOF/; ile biten paket direktifi kontrolü;
    // '!' ardından fonksiyon çağrısı ('!f()') veya ifade devamı varsa mantıksal NOT olarak bırakılır.
    size_t idx = 2u;
    while (Peek(idx).kind == TokenKind::Minus && Peek(idx + 1u).kind == TokenKind::Identifier) {
        idx += 2u;
    }
    const TokenKind after = Peek(idx).kind;
    return after == TokenKind::Newline ||
           after == TokenKind::Semicolon ||
           after == TokenKind::EndOfFile ||
           after == TokenKind::KwEnd ||
           after == TokenKind::RBrace;
}

StmtNode* Parser::ParseImportPkgStmt(std::string& out_error) {
    const Token start_tok = Current();
    std::string pkg_name;

    if (Check(TokenKind::PackageImport)) {
        pkg_name.assign(Advance().lexeme);
    } else if (Check(TokenKind::Bang)) {
        Advance(); // '!'
        if (!Check(TokenKind::Identifier)) {
            SetError(Current(), "'!' sonrasında geçerli paket adı bekleniyor (ör. !ui_kit).", out_error);
            return nullptr;
        }
        pkg_name.assign(Advance().lexeme);
        // Tireli paket kimliklerini (ör. !boost-rules-ai) tek bir paket adına birleştir.
        while (Check(TokenKind::Minus) && Peek(1u).kind == TokenKind::Identifier) {
            Advance(); // '-'
            pkg_name.push_back('-');
            pkg_name.append(Advance().lexeme);
        }
    } else {
        SetError(start_tok, "Paket içe aktarma direktifi (!paket_adi veya $pack_paketadi) bekleniyordu.", out_error);
        return nullptr;
    }

    if (!ConsumeBstTerminator(out_error)) {
        return nullptr;
    }

    StmtNode* node = m_arena.Make<StmtNode>();
    if (node == nullptr) {
        SetError(start_tok, "Arena bellek tahsisi başarısız (ImportPkg).", out_error);
        return nullptr;
    }
    node->kind = StmtKind::ImportPkg;
    node->import_pkg_name = m_arena.CopyString(pkg_name);
    node->line = start_tok.line;
    node->column = start_tok.column;
    return node;
}

StmtNode* Parser::ParseAnimateStmt(std::string& out_error) {
    const Token anim_tok = Advance(); // 'animate'
    if (!Check(TokenKind::Identifier)) {
        SetError(Current(), "'animate' sonrasında hedef bileşen adı bekleniyor (ör. animate btn_1.at -> (100, 50) in 200).", out_error);
        return nullptr;
    }
    const Token widget_tok = Advance();
    if (!Expect(TokenKind::Dot, ".", out_error)) {
        return nullptr;
    }
    if (!Check(TokenKind::Identifier)) {
        SetError(Current(), "'.' sonrasında animasyon özelliği bekleniyor ('at', 'size' veya 'fill').", out_error);
        return nullptr;
    }
    const Token prop_tok = Advance();

    AnimatePropKind prop_kind = AnimatePropKind::Pos;
    if (prop_tok.lexeme == "at" || prop_tok.lexeme == "pos") {
        prop_kind = AnimatePropKind::Pos;
    } else if (prop_tok.lexeme == "size") {
        prop_kind = AnimatePropKind::Size;
    } else if (prop_tok.lexeme == "fill" || prop_tok.lexeme == "color") {
        prop_kind = AnimatePropKind::Fill;
    } else {
        SetError(prop_tok, "Desteklenmeyen animasyon özelliği (yalnızca 'at', 'size' veya 'fill' desteklenir).", out_error);
        return nullptr;
    }

    if (!Expect(TokenKind::Arrow, "->", out_error)) {
        return nullptr;
    }

    ExprNode* anim_x = nullptr;
    ExprNode* anim_y = nullptr;
    uint32_t anim_color = 0u;

    if (prop_kind == AnimatePropKind::Pos || prop_kind == AnimatePropKind::Size) {
        if (!Expect(TokenKind::LParen, "(", out_error)) return nullptr;
        SkipNewlines();
        anim_x = ParseExpression(out_error);
        if (anim_x == nullptr) return nullptr;
        SkipNewlines();
        if (!Expect(TokenKind::Comma, ",", out_error)) return nullptr;
        SkipNewlines();
        anim_y = ParseExpression(out_error);
        if (anim_y == nullptr) return nullptr;
        SkipNewlines();
        if (!Expect(TokenKind::RParen, ")", out_error)) return nullptr;
    } else {
        if (Check(TokenKind::ColorLiteral)) {
            const Token col_tok = Advance();
            if (!ParseHexColor24(col_tok.lexeme, anim_color)) {
                SetError(col_tok, "Geçersiz hex renk değişmezi (ör. #2563EB).", out_error);
                return nullptr;
            }
        } else if (Check(TokenKind::StringLiteral)) {
            const Token col_tok = Advance();
            if (!ParseHexColor24(UnquoteString(col_tok.lexeme), anim_color)) {
                SetError(col_tok, "Geçersiz hex renk metni (ör. \"#2563EB\").", out_error);
                return nullptr;
            }
        } else {
            SetError(Current(), "'fill' animasyonu için hex renk değişmezi bekleniyor (ör. #2563EB).", out_error);
            return nullptr;
        }
    }

    if (!Expect(TokenKind::KwIn, "in", out_error)) {
        return nullptr;
    }
    ExprNode* duration_expr = ParseExpression(out_error);
    if (duration_expr == nullptr) {
        return nullptr;
    }
    // İsteğe bağlı birim soneki (`in 200ms`) desteklenir.
    if (Check(TokenKind::Identifier) && Current().lexeme == "ms") {
        Advance();
    }
    if (!ConsumeBstTerminator(out_error)) {
        return nullptr;
    }

    StmtNode* node = m_arena.Make<StmtNode>();
    if (node == nullptr) {
        SetError(anim_tok, "Arena bellek tahsisi başarısız (Animate).", out_error);
        return nullptr;
    }
    node->kind = StmtKind::Animate;
    node->anim_prop = prop_kind;
    node->anim_widget = m_arena.CopyString(widget_tok.lexeme);
    node->anim_x = anim_x;
    node->anim_y = anim_y;
    node->anim_color_rgb = anim_color;
    node->anim_duration_ms = duration_expr;
    node->line = anim_tok.line;
    node->column = anim_tok.column;
    return node;
}

// --- İfade Ayrıştırma (Precedence Climbing / Recursive Descent) ---

ExprNode* Parser::ParseExpression(std::string& out_error) {
    return ParseAssignment(out_error);
}

ExprNode* Parser::ParseAssignment(std::string& out_error) {
    ExprNode* lhs = ParseLogicalOr(out_error);
    if (lhs == nullptr) return nullptr;

    if (Check(TokenKind::Assign) || Check(TokenKind::PlusAssign) ||
        Check(TokenKind::MinusAssign) || Check(TokenKind::StarAssign) ||
        Check(TokenKind::SlashAssign)) {
        const Token op_tok = Advance();
        if (lhs->kind != ExprKind::Identifier &&
            lhs->kind != ExprKind::MemberAccess &&
            lhs->kind != ExprKind::IndexAccess) {
            SetError(op_tok, "Atama sol tarafı geçerli bir değişken adı, üye erişimi (ör. lbl.text) veya sözlük indeksi (ör. ayar[\"dil\"]) olmalıdır.", out_error);
            return nullptr;
        }
        SkipNewlines();
        ExprNode* rhs = ParseAssignment(out_error);
        if (rhs == nullptr) return nullptr;

        ExprNode* node = m_arena.Make<ExprNode>();
        if (node == nullptr) {
            SetError(op_tok, "Arena bellek tahsisi başarısız (Assign).", out_error);
            return nullptr;
        }
        node->kind = ExprKind::Assign;
        node->op = op_tok.kind;
        node->left = lhs;
        node->right = rhs;
        node->line = op_tok.line;
        node->column = op_tok.column;
        return node;
    }

    return lhs;
}

ExprNode* Parser::ParseLogicalOr(std::string& out_error) {
    ExprNode* expr = ParseLogicalAnd(out_error);
    if (expr == nullptr) return nullptr;

    while (Check(TokenKind::OrOr)) {
        const Token op = Advance();
        SkipNewlines();
        ExprNode* rhs = ParseLogicalAnd(out_error);
        if (rhs == nullptr) return nullptr;
        ExprNode* bin = m_arena.Make<ExprNode>();
        if (bin == nullptr) {
            SetError(op, "Arena bellek tahsisi başarısız (OrOr).", out_error);
            return nullptr;
        }
        bin->kind = ExprKind::Binary;
        bin->op = op.kind;
        bin->left = expr;
        bin->right = rhs;
        bin->line = op.line;
        bin->column = op.column;
        expr = bin;
    }
    return expr;
}

ExprNode* Parser::ParseLogicalAnd(std::string& out_error) {
    ExprNode* expr = ParseEquality(out_error);
    if (expr == nullptr) return nullptr;

    while (Check(TokenKind::AndAnd)) {
        const Token op = Advance();
        SkipNewlines();
        ExprNode* rhs = ParseEquality(out_error);
        if (rhs == nullptr) return nullptr;
        ExprNode* bin = m_arena.Make<ExprNode>();
        if (bin == nullptr) {
            SetError(op, "Arena bellek tahsisi başarısız (AndAnd).", out_error);
            return nullptr;
        }
        bin->kind = ExprKind::Binary;
        bin->op = op.kind;
        bin->left = expr;
        bin->right = rhs;
        bin->line = op.line;
        bin->column = op.column;
        expr = bin;
    }
    return expr;
}

ExprNode* Parser::ParseEquality(std::string& out_error) {
    ExprNode* expr = ParseComparison(out_error);
    if (expr == nullptr) return nullptr;

    while (Check(TokenKind::Equal) || Check(TokenKind::NotEqual)) {
        const Token op = Advance();
        SkipNewlines();
        ExprNode* rhs = ParseComparison(out_error);
        if (rhs == nullptr) return nullptr;
        ExprNode* bin = m_arena.Make<ExprNode>();
        if (bin == nullptr) {
            SetError(op, "Arena bellek tahsisi başarısız (Equality).", out_error);
            return nullptr;
        }
        bin->kind = ExprKind::Binary;
        bin->op = op.kind;
        bin->left = expr;
        bin->right = rhs;
        bin->line = op.line;
        bin->column = op.column;
        expr = bin;
    }
    return expr;
}

ExprNode* Parser::ParseComparison(std::string& out_error) {
    ExprNode* expr = ParseTerm(out_error);
    if (expr == nullptr) return nullptr;

    while (Check(TokenKind::Less) || Check(TokenKind::LessEqual) ||
           Check(TokenKind::Greater) || Check(TokenKind::GreaterEqual)) {
        const Token op = Advance();
        SkipNewlines();
        ExprNode* rhs = ParseTerm(out_error);
        if (rhs == nullptr) return nullptr;
        ExprNode* bin = m_arena.Make<ExprNode>();
        if (bin == nullptr) {
            SetError(op, "Arena bellek tahsisi başarısız (Comparison).", out_error);
            return nullptr;
        }
        bin->kind = ExprKind::Binary;
        bin->op = op.kind;
        bin->left = expr;
        bin->right = rhs;
        bin->line = op.line;
        bin->column = op.column;
        expr = bin;
    }
    return expr;
}

ExprNode* Parser::ParseTerm(std::string& out_error) {
    ExprNode* expr = ParseFactor(out_error);
    if (expr == nullptr) return nullptr;

    while (Check(TokenKind::Plus) || Check(TokenKind::Minus)) {
        const Token op = Advance();
        SkipNewlines();
        ExprNode* rhs = ParseFactor(out_error);
        if (rhs == nullptr) return nullptr;
        ExprNode* bin = m_arena.Make<ExprNode>();
        if (bin == nullptr) {
            SetError(op, "Arena bellek tahsisi başarısız (Term).", out_error);
            return nullptr;
        }
        bin->kind = ExprKind::Binary;
        bin->op = op.kind;
        bin->left = expr;
        bin->right = rhs;
        bin->line = op.line;
        bin->column = op.column;
        expr = bin;
    }
    return expr;
}

ExprNode* Parser::ParseFactor(std::string& out_error) {
    ExprNode* expr = ParseUnary(out_error);
    if (expr == nullptr) return nullptr;

    while (Check(TokenKind::Star) || Check(TokenKind::Slash) || Check(TokenKind::Percent)) {
        const Token op = Advance();
        SkipNewlines();
        ExprNode* rhs = ParseUnary(out_error);
        if (rhs == nullptr) return nullptr;
        ExprNode* bin = m_arena.Make<ExprNode>();
        if (bin == nullptr) {
            SetError(op, "Arena bellek tahsisi başarısız (Factor).", out_error);
            return nullptr;
        }
        bin->kind = ExprKind::Binary;
        bin->op = op.kind;
        bin->left = expr;
        bin->right = rhs;
        bin->line = op.line;
        bin->column = op.column;
        expr = bin;
    }
    return expr;
}

ExprNode* Parser::ParseUnary(std::string& out_error) {
    if (Check(TokenKind::Bang) || Check(TokenKind::Minus) || Check(TokenKind::Plus) ||
        Check(TokenKind::PlusPlus) || Check(TokenKind::MinusMinus)) {
        const Token op = Advance();
        ExprNode* operand = ParseUnary(out_error);
        if (operand == nullptr) return nullptr;
        ExprNode* node = m_arena.Make<ExprNode>();
        if (node == nullptr) {
            SetError(op, "Arena bellek tahsisi başarısız (Unary).", out_error);
            return nullptr;
        }
        node->kind = ExprKind::Unary;
        node->op = op.kind;
        node->left = operand;
        node->line = op.line;
        node->column = op.column;
        return node;
    }
    return ParsePostfix(out_error);
}

ExprNode* Parser::ParsePostfix(std::string& out_error) {
    ExprNode* expr = ParsePrimary(out_error);
    if (expr == nullptr) return nullptr;

    while (true) {
        if (Match(TokenKind::Dot)) {
            if (!Check(TokenKind::Identifier)) {
                SetError(Current(), "'.' sonrasında üye veya metod adı bekleniyor (ör. lbl_durum.text, ayar.var_mi).", out_error);
                return nullptr;
            }
            const Token member_tok = Advance();

            // Metod çağrısı: nesne.metod(arg1, ...) — ör. ayar.var_mi("tema"), ayar.sil("tema")
            if (Match(TokenKind::LParen)) {
                std::vector<ExprNode*> args;
                SkipNewlines();
                if (!Check(TokenKind::RParen)) {
                    do {
                        SkipNewlines();
                        ExprNode* arg = ParseExpression(out_error);
                        if (arg == nullptr) return nullptr;
                        args.push_back(arg);
                        SkipNewlines();
                    } while (Match(TokenKind::Comma));
                }
                if (!Expect(TokenKind::RParen, ")", out_error)) return nullptr;

                ExprNode* node = m_arena.Make<ExprNode>();
                if (node == nullptr) {
                    SetError(member_tok, "Arena bellek tahsisi başarısız (MethodCall).", out_error);
                    return nullptr;
                }
                node->kind = ExprKind::MethodCall;
                node->left = expr;
                node->text = m_arena.CopyString(member_tok.lexeme);
                node->line = member_tok.line;
                node->column = member_tok.column;
                if (!args.empty()) {
                    node->args = m_arena.AllocArray<ExprNode*>(args.size());
                    if (node->args == nullptr) {
                        SetError(member_tok, "Arena bellek tahsisi başarısız (method args).", out_error);
                        return nullptr;
                    }
                    for (size_t i = 0u; i < args.size(); ++i) {
                        node->args[i] = args[i];
                    }
                    node->arg_count = args.size();
                }
                expr = node;
                continue;
            }

            ExprNode* node = m_arena.Make<ExprNode>();
            if (node == nullptr) {
                SetError(member_tok, "Arena bellek tahsisi başarısız (MemberAccess).", out_error);
                return nullptr;
            }
            node->kind = ExprKind::MemberAccess;
            node->left = expr;
            node->text = m_arena.CopyString(member_tok.lexeme);
            node->line = member_tok.line;
            node->column = member_tok.column;
            expr = node;
            continue;
        }

        // Sözlük indeks erişimi: ayar["tema"]
        if (Match(TokenKind::LBracket)) {
            const Token bracket_tok = Current();
            SkipNewlines();
            ExprNode* key_expr = ParseExpression(out_error);
            if (key_expr == nullptr) return nullptr;
            SkipNewlines();
            if (!Expect(TokenKind::RBracket, "]", out_error)) return nullptr;

            ExprNode* node = m_arena.Make<ExprNode>();
            if (node == nullptr) {
                SetError(bracket_tok, "Arena bellek tahsisi başarısız (IndexAccess).", out_error);
                return nullptr;
            }
            node->kind = ExprKind::IndexAccess;
            node->left = expr;
            node->right = key_expr;
            node->line = bracket_tok.line;
            node->column = bracket_tok.column;
            expr = node;
            continue;
        }

        if (Check(TokenKind::PlusPlus) || Check(TokenKind::MinusMinus)) {
            const Token op = Advance();
            ExprNode* node = m_arena.Make<ExprNode>();
            if (node == nullptr) {
                SetError(op, "Arena bellek tahsisi başarısız (Postfix).", out_error);
                return nullptr;
            }
            node->kind = ExprKind::Postfix;
            node->op = op.kind;
            node->left = expr;
            node->line = op.line;
            node->column = op.column;
            expr = node;
            continue;
        }

        break;
    }
    return expr;
}

ExprNode* Parser::ParsePrimary(std::string& out_error) {
    const Token tok = Current();

    if (Match(TokenKind::IntLiteral)) {
        ExprNode* node = m_arena.Make<ExprNode>();
        if (node == nullptr) { SetError(tok, "Arena bellek tahsisi başarısız.", out_error); return nullptr; }
        node->kind = ExprKind::IntLiteral;
        node->text = m_arena.CopyString(tok.lexeme);
        node->line = tok.line;
        node->column = tok.column;
        return node;
    }

    if (Match(TokenKind::FloatLiteral)) {
        ExprNode* node = m_arena.Make<ExprNode>();
        if (node == nullptr) { SetError(tok, "Arena bellek tahsisi başarısız.", out_error); return nullptr; }
        node->kind = ExprKind::FloatLiteral;
        node->text = m_arena.CopyString(tok.lexeme);
        node->line = tok.line;
        node->column = tok.column;
        return node;
    }

    if (Match(TokenKind::StringLiteral)) {
        ExprNode* node = m_arena.Make<ExprNode>();
        if (node == nullptr) { SetError(tok, "Arena bellek tahsisi başarısız.", out_error); return nullptr; }
        node->kind = ExprKind::StringLiteral;
        node->text = m_arena.CopyString(tok.lexeme);
        node->line = tok.line;
        node->column = tok.column;
        return node;
    }

    if (Match(TokenKind::KwTrue) || Match(TokenKind::KwFalse)) {
        ExprNode* node = m_arena.Make<ExprNode>();
        if (node == nullptr) { SetError(tok, "Arena bellek tahsisi başarısız.", out_error); return nullptr; }
        node->kind = ExprKind::BoolLiteral;
        node->bool_value = (tok.kind == TokenKind::KwTrue);
        node->line = tok.line;
        node->column = tok.column;
        return node;
    }

    if (Match(TokenKind::Identifier)) {
        // Fonksiyon çağrısı: ident(arg1, arg2, ...)
        if (Match(TokenKind::LParen)) {
            std::vector<ExprNode*> args;
            SkipNewlines();
            if (!Check(TokenKind::RParen)) {
                do {
                    SkipNewlines();
                    ExprNode* arg = ParseExpression(out_error);
                    if (arg == nullptr) return nullptr;
                    args.push_back(arg);
                    SkipNewlines();
                } while (Match(TokenKind::Comma));
            }
            if (!Expect(TokenKind::RParen, ")", out_error)) return nullptr;

            ExprNode* call = m_arena.Make<ExprNode>();
            if (call == nullptr) { SetError(tok, "Arena bellek tahsisi başarısız (Call).", out_error); return nullptr; }
            call->kind = ExprKind::Call;
            call->text = m_arena.CopyString(tok.lexeme);
            call->line = tok.line;
            call->column = tok.column;
            if (!args.empty()) {
                call->args = m_arena.AllocArray<ExprNode*>(args.size());
                if (call->args == nullptr) { SetError(tok, "Arena bellek tahsisi başarısız (args).", out_error); return nullptr; }
                for (size_t i = 0u; i < args.size(); ++i) {
                    call->args[i] = args[i];
                }
                call->arg_count = args.size();
            }
            return call;
        }

        ExprNode* ident = m_arena.Make<ExprNode>();
        if (ident == nullptr) { SetError(tok, "Arena bellek tahsisi başarısız (Identifier).", out_error); return nullptr; }
        ident->kind = ExprKind::Identifier;
        ident->text = m_arena.CopyString(tok.lexeme);
        ident->line = tok.line;
        ident->column = tok.column;
        return ident;
    }

    // Sözlük (Dictionary / Map) değişmezi: {} veya {"tema": "koyu", "port": 8080}
    if (Match(TokenKind::LBrace)) {
        std::vector<DictEntryAst> entries;
        SkipNewlines();
        if (!Check(TokenKind::RBrace)) {
            do {
                SkipNewlines();
                if (Check(TokenKind::RBrace)) {
                    break;
                }
                ExprNode* key_expr = ParseExpression(out_error);
                if (key_expr == nullptr) return nullptr;
                SkipNewlines();
                if (!Expect(TokenKind::Colon, ":", out_error)) return nullptr;
                SkipNewlines();
                ExprNode* val_expr = ParseExpression(out_error);
                if (val_expr == nullptr) return nullptr;
                entries.push_back(DictEntryAst{key_expr, val_expr});
                SkipNewlines();
            } while (Match(TokenKind::Comma));
        }
        if (!Expect(TokenKind::RBrace, "}", out_error)) return nullptr;

        ExprNode* dict = m_arena.Make<ExprNode>();
        if (dict == nullptr) {
            SetError(tok, "Arena bellek tahsisi başarısız (DictLiteral).", out_error);
            return nullptr;
        }
        dict->kind = ExprKind::DictLiteral;
        dict->line = tok.line;
        dict->column = tok.column;
        if (!entries.empty()) {
            dict->dict_entries = m_arena.AllocArray<DictEntryAst>(entries.size());
            if (dict->dict_entries == nullptr) {
                SetError(tok, "Arena bellek tahsisi başarısız (dict_entries).", out_error);
                return nullptr;
            }
            for (size_t i = 0u; i < entries.size(); ++i) {
                dict->dict_entries[i] = entries[i];
            }
            dict->dict_entry_count = entries.size();
        }
        return dict;
    }

    if (Match(TokenKind::LParen)) {
        SkipNewlines();
        ExprNode* inner = ParseExpression(out_error);
        if (inner == nullptr) return nullptr;
        SkipNewlines();
        if (!Expect(TokenKind::RParen, ")", out_error)) return nullptr;
        return inner;
    }

    SetError(tok, "Geçerli bir ifade bekleniyor.", out_error);
    return nullptr;
}

// =============================================================================
// 2. .bsd (Boost Style & Design — Tasarım Modu Senkronlu UI Şeması) Ayrıştırma
// =============================================================================

bool Parser::IsBsdNameToken(TokenKind kind) noexcept {
    // label: "Başlat" ve style: ThemeDark gibi özellik anahtarları ile bileşen türleri
    // aynı sözcükleri paylaşabildiğinden tüm .bsd anahtar sözcükleri isim olarak kabul edilir.
    return kind == TokenKind::Identifier ||
           kind == TokenKind::KwScreen ||
           kind == TokenKind::KwStyle ||
           kind == TokenKind::KwComponent ||
           kind == TokenKind::KwPanel ||
           kind == TokenKind::KwButton ||
           kind == TokenKind::KwLabel ||
           kind == TokenKind::KwInput ||
           kind == TokenKind::KwBox;
}

BsdDocumentAst* Parser::ParseBsdDocument(std::string& out_error) {
    BsdDocumentAst* doc = m_arena.Make<BsdDocumentAst>();
    if (doc == nullptr) {
        SetError(Current(), "Arena bellek tahsisi başarısız (BsdDocumentAst).", out_error);
        return nullptr;
    }

    std::vector<BsdStyleBlock*> styles;
    std::vector<BsdUiNode*> components;

    while (!Check(TokenKind::EndOfFile)) {
        SkipNewlinesAndSemicolons();
        if (Check(TokenKind::EndOfFile)) {
            break;
        }

        if (Check(TokenKind::KwStyle)) {
            BsdStyleBlock* st = ParseBsdStyle(out_error);
            if (st == nullptr) return nullptr;
            styles.push_back(st);
            continue;
        }

        if (Check(TokenKind::KwScreen) || Check(TokenKind::KwComponent) ||
            Check(TokenKind::KwPanel) || Check(TokenKind::KwButton) ||
            Check(TokenKind::KwLabel) || Check(TokenKind::KwInput) ||
            Check(TokenKind::KwBox)) {
            const Token kind_tok = Advance();
            if (!IsBsdNameToken(Current().kind)) {
                SetError(Current(), "'" + std::string(kind_tok.lexeme) + "' sonrasında bileşen adı bekleniyor.", out_error);
                return nullptr;
            }
            const Token name_tok = Advance();
            SkipNewlines();
            BsdUiNode* node = ParseBsdNode(kind_tok.lexeme, name_tok.lexeme, kind_tok.line, out_error);
            if (node == nullptr) return nullptr;
            components.push_back(node);
            continue;
        }

        // Geriye dönük uyumlu "Panel Root { ... }" veya "Root { ... }" biçimi
        if (Check(TokenKind::Identifier)) {
            const Token first = Advance();
            if (IsBsdNameToken(Current().kind)) {
                const Token second = Advance();
                SkipNewlines();
                if (Check(TokenKind::LBrace)) {
                    BsdUiNode* node = ParseBsdNode(first.lexeme, second.lexeme, first.line, out_error);
                    if (node == nullptr) return nullptr;
                    components.push_back(node);
                    continue;
                }
            }
            SkipNewlines();
            if (Check(TokenKind::LBrace)) {
                BsdUiNode* node = ParseBsdNode("component", first.lexeme, first.line, out_error);
                if (node == nullptr) return nullptr;
                components.push_back(node);
                continue;
            }
        }

        SetError(Current(), ".bsd üst düzeyinde 'screen', 'style', 'component' veya UI bileşen bloğu bekleniyor.", out_error);
        return nullptr;
    }

    if (!styles.empty()) {
        doc->styles = m_arena.AllocArray<BsdStyleBlock*>(styles.size());
        if (doc->styles == nullptr) { SetError(Current(), "Arena bellek tahsisi başarısız (styles).", out_error); return nullptr; }
        for (size_t i = 0u; i < styles.size(); ++i) {
            doc->styles[i] = styles[i];
        }
        doc->style_count = styles.size();
    }

    if (!components.empty()) {
        doc->components = m_arena.AllocArray<BsdUiNode*>(components.size());
        if (doc->components == nullptr) { SetError(Current(), "Arena bellek tahsisi başarısız (components).", out_error); return nullptr; }
        for (size_t i = 0u; i < components.size(); ++i) {
            doc->components[i] = components[i];
        }
        doc->component_count = components.size();
    }

    return doc;
}

BsdStyleBlock* Parser::ParseBsdStyle(std::string& out_error) {
    const Token kw = Advance(); // 'style'
    if (!IsBsdNameToken(Current().kind)) {
        SetError(Current(), "'style' sonrasında stil adı bekleniyor.", out_error);
        return nullptr;
    }
    const Token name = Advance();
    SkipNewlines();
    if (!Expect(TokenKind::LBrace, "{", out_error)) return nullptr;

    std::vector<BsdProperty> props;
    while (!Check(TokenKind::RBrace) && !Check(TokenKind::EndOfFile)) {
        SkipNewlinesAndSemicolons();
        if (Check(TokenKind::RBrace) || Check(TokenKind::EndOfFile)) {
            break;
        }
        BsdProperty prop{};
        if (!ParseBsdProperty(prop, out_error)) {
            return nullptr;
        }
        props.push_back(prop);
    }

    if (!Expect(TokenKind::RBrace, "}", out_error)) return nullptr;

    BsdStyleBlock* block = m_arena.Make<BsdStyleBlock>();
    if (block == nullptr) {
        SetError(kw, "Arena bellek tahsisi başarısız (BsdStyleBlock).", out_error);
        return nullptr;
    }
    block->name = m_arena.CopyString(name.lexeme);
    block->line = kw.line;
    if (!props.empty()) {
        block->properties = m_arena.AllocArray<BsdProperty>(props.size());
        if (block->properties == nullptr) { SetError(kw, "Arena bellek tahsisi başarısız (style props).", out_error); return nullptr; }
        for (size_t i = 0u; i < props.size(); ++i) {
            block->properties[i] = props[i];
        }
        block->property_count = props.size();
    }
    return block;
}

BsdUiNode* Parser::ParseBsdNode(
    std::string_view kind_text,
    std::string_view name_text,
    uint32_t line,
    std::string& out_error
) {
    if (!Expect(TokenKind::LBrace, "{", out_error)) return nullptr;

    std::vector<BsdProperty> props;
    std::vector<BsdUiNode*> children;

    while (!Check(TokenKind::RBrace) && !Check(TokenKind::EndOfFile)) {
        SkipNewlinesAndSemicolons();
        if (Check(TokenKind::RBrace) || Check(TokenKind::EndOfFile)) {
            break;
        }

        // Özellik satırı: key: value (satır sonu veya ';' ile biter)
        if (IsBsdNameToken(Current().kind) && Peek(1u).kind == TokenKind::Colon) {
            BsdProperty prop{};
            if (!ParseBsdProperty(prop, out_error)) return nullptr;
            props.push_back(prop);
            continue;
        }

        // İç içe çocuk düğüm: panel UstBar { ... }, button btn_baslat { ... }, label lbl_durum { ... }
        if (IsBsdNameToken(Current().kind)) {
            const Token first = Advance();
            if (IsBsdNameToken(Current().kind)) {
                const Token second = Advance();
                SkipNewlines();
                if (Check(TokenKind::LBrace)) {
                    BsdUiNode* child = ParseBsdNode(first.lexeme, second.lexeme, first.line, out_error);
                    if (child == nullptr) return nullptr;
                    children.push_back(child);
                    continue;
                }
                SetError(Current(), "Çocuk düğüm gövdesi için '{' bekleniyor.", out_error);
                return nullptr;
            }
            SkipNewlines();
            if (Check(TokenKind::LBrace)) {
                BsdUiNode* child = ParseBsdNode(first.lexeme, first.lexeme, first.line, out_error);
                if (child == nullptr) return nullptr;
                children.push_back(child);
                continue;
            }
            SetError(Current(), "Çocuk düğüm bloğu ('{') veya özellik (':') bekleniyor.", out_error);
            return nullptr;
        }

        SetError(Current(), ".bsd bloğu içinde geçersiz ifade.", out_error);
        return nullptr;
    }

    if (!Expect(TokenKind::RBrace, "}", out_error)) return nullptr;

    BsdUiNode* node = m_arena.Make<BsdUiNode>();
    if (node == nullptr) {
        SetError(Current(), "Arena bellek tahsisi başarısız (BsdUiNode).", out_error);
        return nullptr;
    }
    node->kind = m_arena.CopyString(kind_text);
    node->name = m_arena.CopyString(name_text);
    node->line = line;

    if (!props.empty()) {
        node->properties = m_arena.AllocArray<BsdProperty>(props.size());
        if (node->properties == nullptr) { SetError(Current(), "Arena bellek tahsisi başarısız (node props).", out_error); return nullptr; }
        for (size_t i = 0u; i < props.size(); ++i) {
            node->properties[i] = props[i];
        }
        node->property_count = props.size();
    }

    if (!children.empty()) {
        node->children = m_arena.AllocArray<BsdUiNode*>(children.size());
        if (node->children == nullptr) { SetError(Current(), "Arena bellek tahsisi başarısız (children).", out_error); return nullptr; }
        for (size_t i = 0u; i < children.size(); ++i) {
            node->children[i] = children[i];
        }
        node->child_count = children.size();
    }

    return node;
}

bool Parser::ParseBsdProperty(BsdProperty& out_prop, std::string& out_error) {
    if (!IsBsdNameToken(Current().kind)) {
        SetError(Current(), "Özellik adı bekleniyor.", out_error);
        return false;
    }
    const Token key_tok = Advance();
    if (!Expect(TokenKind::Colon, ":", out_error)) {
        return false;
    }

    // Satır sonu, ';' veya '}' gelene kadar çok parçalı özellik değerini (ör. (32, 96), 1px solid #2A3241) toplar.
    std::string value_accum;
    bool first_part = true;
    bool prev_unary_minus = false;
    TokenKind prev_kind = TokenKind::Invalid;

    while (!Check(TokenKind::Newline) &&
           !Check(TokenKind::Semicolon) &&
           !Check(TokenKind::RBrace) &&
           !Check(TokenKind::EndOfFile)) {
        const Token val_tok = Advance();
        AppendFormattedValueToken(value_accum, val_tok, prev_kind, first_part, prev_unary_minus);
        prev_kind = val_tok.kind;
    }

    if (value_accum.empty()) {
        SetError(key_tok, "Özellik değeri boş olamaz.", out_error);
        return false;
    }

    // Özellik sonunda ';' tamamen opsiyoneldir; satır sonu veya ';' her ikisi de özellik bitirir.
    if (Check(TokenKind::Semicolon)) {
        Advance();
    }
    SkipNewlines();

    out_prop.key = m_arena.CopyString(key_tok.lexeme);
    out_prop.value = m_arena.CopyString(value_accum);
    out_prop.line = key_tok.line;
    return true;
}

// =============================================================================
// 3. .bsa (Düşük Seviye Donanım / Bellek / GPU-CPU Çizim Komutları) Ayrıştırma
// =============================================================================

bool Parser::IsBsaNameToken(TokenKind kind) noexcept {
    return kind == TokenKind::Identifier ||
           kind == TokenKind::KwBuffer ||
           kind == TokenKind::KwShader ||
           kind == TokenKind::KwDraw;
}

BsaProgramAst* Parser::ParseBsaProgram(std::string& out_error) {
    BsaProgramAst* prog = m_arena.Make<BsaProgramAst>();
    if (prog == nullptr) {
        SetError(Current(), "Arena bellek tahsisi başarısız (BsaProgramAst).", out_error);
        return nullptr;
    }

    std::vector<BsaCommand*> commands;
    while (!Check(TokenKind::EndOfFile)) {
        SkipNewlinesAndSemicolons();
        if (Check(TokenKind::EndOfFile)) {
            break;
        }
        BsaCommand* cmd = ParseBsaCommand(out_error);
        if (cmd == nullptr) {
            return nullptr;
        }
        commands.push_back(cmd);
    }

    if (!commands.empty()) {
        prog->commands = m_arena.AllocArray<BsaCommand*>(commands.size());
        if (prog->commands == nullptr) {
            SetError(Current(), "Arena bellek tahsisi başarısız (BsaCommand[]).", out_error);
            return nullptr;
        }
        for (size_t i = 0u; i < commands.size(); ++i) {
            prog->commands[i] = commands[i];
        }
        prog->command_count = commands.size();
    }
    return prog;
}

BsaCommand* Parser::ParseBsaCommand(std::string& out_error) {
    if (!IsBsaNameToken(Current().kind)) {
        SetError(Current(), ".bsa komutu bekleniyor (ör. buffer, shader, draw).", out_error);
        return nullptr;
    }
    const Token op_tok = Advance();
    if (!IsBsaNameToken(Current().kind)) {
        SetError(Current(), "'" + std::string(op_tok.lexeme) + "' sonrasında komut/hedef adı bekleniyor.", out_error);
        return nullptr;
    }
    const Token name_tok = Advance();
    SkipNewlines();
    if (!Expect(TokenKind::LBrace, "{", out_error)) {
        return nullptr;
    }

    std::vector<BsaParam> params;
    while (!Check(TokenKind::RBrace) && !Check(TokenKind::EndOfFile)) {
        SkipNewlinesAndSemicolons();
        if (Match(TokenKind::Comma)) {
            continue;
        }
        if (Check(TokenKind::RBrace) || Check(TokenKind::EndOfFile)) {
            break;
        }
        BsaParam param{};
        if (!ParseBsaParam(param, out_error)) {
            return nullptr;
        }
        params.push_back(param);
    }

    if (!Expect(TokenKind::RBrace, "}", out_error)) {
        return nullptr;
    }

    BsaCommand* cmd = m_arena.Make<BsaCommand>();
    if (cmd == nullptr) {
        SetError(op_tok, "Arena bellek tahsisi başarısız (BsaCommand).", out_error);
        return nullptr;
    }
    cmd->op_kind = m_arena.CopyString(op_tok.lexeme);
    cmd->name = m_arena.CopyString(name_tok.lexeme);
    cmd->line = op_tok.line;

    if (!params.empty()) {
        cmd->params = m_arena.AllocArray<BsaParam>(params.size());
        if (cmd->params == nullptr) {
            SetError(op_tok, "Arena bellek tahsisi başarısız (BsaParam[]).", out_error);
            return nullptr;
        }
        for (size_t i = 0u; i < params.size(); ++i) {
            cmd->params[i] = params[i];
        }
        cmd->param_count = params.size();
    }
    return cmd;
}

bool Parser::ParseBsaParam(BsaParam& out_param, std::string& out_error) {
    if (!IsBsaNameToken(Current().kind)) {
        SetError(Current(), ".bsa parametre adı bekleniyor.", out_error);
        return false;
    }
    const Token key_tok = Advance();
    if (!Expect(TokenKind::Colon, ":", out_error)) {
        return false;
    }

    std::string value_accum;
    bool first_part = true;
    bool prev_unary_minus = false;
    TokenKind prev_kind = TokenKind::Invalid;
    int paren_depth = 0;

    // Parantez içindeki virgüller (ör. pos: (32, 96)) ayırıcı olarak yorumlanmaz.
    while (!Check(TokenKind::EndOfFile) && !Check(TokenKind::RBrace)) {
        if (paren_depth == 0 &&
            (Check(TokenKind::Comma) || Check(TokenKind::Semicolon) || Check(TokenKind::Newline))) {
            break;
        }
        const Token val_tok = Advance();
        if (val_tok.kind == TokenKind::LParen) {
            ++paren_depth;
        } else if (val_tok.kind == TokenKind::RParen && paren_depth > 0) {
            --paren_depth;
        }
        AppendFormattedValueToken(value_accum, val_tok, prev_kind, first_part, prev_unary_minus);
        prev_kind = val_tok.kind;
    }

    if (value_accum.empty()) {
        SetError(key_tok, ".bsa parametre değeri boş olamaz.", out_error);
        return false;
    }

    if (Check(TokenKind::Comma) || Check(TokenKind::Semicolon)) {
        Advance();
    }
    SkipNewlines();

    out_param.key = m_arena.CopyString(key_tok.lexeme);
    out_param.value = m_arena.CopyString(value_accum);
    out_param.line = key_tok.line;
    return true;
}

// =============================================================================
// 4. .bscx (JSON / XML Yapılandırma ve Manifest) Ayrıştırma
// =============================================================================

BscxDocumentAst* Parser::ParseBscxDocument(std::string_view source, std::string& out_error) {
    BscxDocumentAst* doc = m_arena.Make<BscxDocumentAst>();
    if (doc == nullptr) {
        out_error = "Parser hatası (1:1): Arena bellek tahsisi başarısız (BscxDocumentAst).";
        return nullptr;
    }

    BscxScanner scanner(source, m_arena, out_error);
    if (!scanner.Parse(*doc)) {
        return nullptr;
    }
    return doc;
}

} // namespace boost::compiler
