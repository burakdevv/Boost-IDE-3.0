/**
 * @file    lexer.cpp
 * @module  Boost.Compiler.Lexer
 * @purpose .bst (Boost v1.0 + geriye dönük v0.1), .bsd (tasarım) ve .bsa (düşük
 *          seviye çizim) kaynakları için satır-sonu (newline), renk (#RRGGBB),
 *          boyut (1280x720), aralık (..) ve ok (->) destekli tek geçişli sözcüksel
 *          çözümleyici (lexer) gerçekleştirimidir.
 */
#include "lexer.hpp"

#include <cctype>
#include <sstream>

namespace boost::compiler {

namespace {

/**
 * @brief Tanımlayıcı başlangıç karakterini denetler (ASCII harf, '_' veya UTF-8 çok baytlı harf).
 */
bool IsIdentStart(char ch) noexcept {
    const auto u = static_cast<unsigned char>(ch);
    // 0x80 ve üzeri baytlar UTF-8 Türkçe harf tanımlayıcılarına (ör. sayaç, ürün) izin verir.
    return (std::isalpha(u) != 0) || ch == '_' || u >= 0x80u;
}

/**
 * @brief Tanımlayıcı devam karakterini kaynak dosya türüne göre denetler.
 */
bool IsIdentPart(char ch, SourceKind kind) noexcept {
    const auto u = static_cast<unsigned char>(ch);
    if ((std::isalnum(u) != 0) || ch == '_' || u >= 0x80u) {
        return true;
    }
    // CSS/BSD ve BSA özellik adlarında (ör. font-size, ease-out, text-color) tire kabul edilir.
    if ((kind == SourceKind::Bsd || kind == SourceKind::Bsa) && ch == '-') {
        return true;
    }
    return false;
}

/**
 * @brief Onaltılık (hexadecimal) rakam kontrolü yapar.
 */
bool IsHexDigit(char ch) noexcept {
    const auto u = static_cast<unsigned char>(ch);
    return std::isxdigit(u) != 0;
}

/**
 * @brief Taranan tanımlayıcı metnini aktif dosya türüne göre anahtar sözcüğe sınıflandırır.
 */
TokenKind ClassifyKeyword(std::string_view text, SourceKind kind) noexcept {
    if (kind == SourceKind::Bsd) {
        if (text == "screen") return TokenKind::KwScreen;
        if (text == "style") return TokenKind::KwStyle;
        if (text == "component") return TokenKind::KwComponent;
        if (text == "panel") return TokenKind::KwPanel;
        if (text == "button") return TokenKind::KwButton;
        if (text == "label") return TokenKind::KwLabel;
        if (text == "input") return TokenKind::KwInput;
        if (text == "box") return TokenKind::KwBox;
        if (text == "true") return TokenKind::KwTrue;
        if (text == "false") return TokenKind::KwFalse;
        return TokenKind::Identifier;
    }

    if (kind == SourceKind::Bsa) {
        if (text == "buffer") return TokenKind::KwBuffer;
        if (text == "shader") return TokenKind::KwShader;
        if (text == "draw") return TokenKind::KwDraw;
        if (text == "true") return TokenKind::KwTrue;
        if (text == "false") return TokenKind::KwFalse;
        return TokenKind::Identifier;
    }

    // Özgün Boost v1.0 (.bst) anahtar sözcükleri
    if (text == "make") return TokenKind::KwMake;
    if (text == "lock") return TokenKind::KwLock;
    if (text == "task") return TokenKind::KwTask;
    if (text == "end") return TokenKind::KwEnd;
    if (text == "when") return TokenKind::KwWhen;
    if (text == "otherwise") return TokenKind::KwOtherwise;
    if (text == "repeat") return TokenKind::KwRepeat;
    if (text == "in") return TokenKind::KwIn;
    if (text == "keep") return TokenKind::KwKeep;
    if (text == "show") return TokenKind::KwShow;
    if (text == "give") return TokenKind::KwGive;
    if (text == "on") return TokenKind::KwOn;
    if (text == "wait") return TokenKind::KwWait;
    if (text == "use") return TokenKind::KwUse;
    if (text == "animate") return TokenKind::KwAnimate;
    if (text == "and") return TokenKind::AndAnd;
    if (text == "or") return TokenKind::OrOr;
    if (text == "not") return TokenKind::Bang;

    // Geriye dönük uyumlu C-tarzı (.bst v0.1) anahtar sözcükleri
    if (text == "int") return TokenKind::KwInt;
    if (text == "float") return TokenKind::KwFloat;
    if (text == "bool") return TokenKind::KwBool;
    if (text == "string") return TokenKind::KwString;
    if (text == "void") return TokenKind::KwVoid;
    if (text == "let") return TokenKind::KwLet;
    if (text == "if") return TokenKind::KwIf;
    if (text == "else") return TokenKind::KwElse;
    if (text == "while") return TokenKind::KwWhile;
    if (text == "for") return TokenKind::KwFor;
    if (text == "return") return TokenKind::KwReturn;
    if (text == "break") return TokenKind::KwBreak;
    if (text == "continue") return TokenKind::KwContinue;
    if (text == "true") return TokenKind::KwTrue;
    if (text == "false") return TokenKind::KwFalse;
    if (text == "print") return TokenKind::KwPrint;
    if (text == "println") return TokenKind::KwPrintln;
    return TokenKind::Identifier;
}

/// @brief Ardışık satır sonlarını tek Newline token'ında birleştirerek token akışını sadeleştirir.
void PushNewlineIfNeeded(std::vector<Token>& out_tokens, uint32_t line, uint32_t col) {
    if (!out_tokens.empty() && out_tokens.back().kind != TokenKind::Newline) {
        out_tokens.push_back(Token{TokenKind::Newline, "\n", line, col});
    }
}

} // namespace

Lexer::Lexer(std::string_view source, SourceKind kind) noexcept
    : m_source(source), m_kind(kind) {}

bool Lexer::IsAtEnd() const noexcept {
    return m_pos >= m_source.size();
}

char Lexer::Peek(size_t offset) const noexcept {
    if (m_pos + offset >= m_source.size()) {
        return '\0';
    }
    return m_source[m_pos + offset];
}

char Lexer::Advance() noexcept {
    const char ch = m_source[m_pos++];
    if (ch == '\n') {
        ++m_line;
        m_column = 1u;
    } else {
        ++m_column;
    }
    return ch;
}

bool Lexer::Match(char expected) noexcept {
    if (IsAtEnd() || m_source[m_pos] != expected) {
        return false;
    }
    Advance();
    return true;
}

void Lexer::SkipHorizontalWhitespaceAndComments(
    std::string& out_error,
    bool& has_error,
    bool& crossed_newline
) {
    crossed_newline = false;
    while (!IsAtEnd()) {
        const char ch = Peek();
        if (ch == ' ' || ch == '\t') {
            Advance();
            continue;
        }
        // Tek satırlık yorum ('// ...'): '\n' tüketilmez, böylece ana döngü Newline token'ı üretir.
        if (ch == '/' && Peek(1u) == '/') {
            while (!IsAtEnd() && Peek() != '\n' && Peek() != '\r') {
                Advance();
            }
            continue;
        }
        // Çok satırlı yorum ('/* ... */'): satır atlanırsa üst döngüye bildirilir.
        if (ch == '/' && Peek(1u) == '*') {
            const uint32_t start_line = m_line;
            const uint32_t start_col = m_column;
            Advance();
            Advance();
            bool closed = false;
            while (!IsAtEnd()) {
                if (Peek() == '*' && Peek(1u) == '/') {
                    Advance();
                    Advance();
                    closed = true;
                    break;
                }
                if (Peek() == '\n') {
                    crossed_newline = true;
                }
                Advance();
            }
            if (!closed) {
                std::ostringstream oss;
                oss << "Lexer hatası (" << start_line << ":" << start_col
                    << "): Kapatılmamış çok satırlı yorum bloğu.";
                out_error = oss.str();
                has_error = true;
                return;
            }
            continue;
        }
        break;
    }
}

Token Lexer::ScanString(std::string& out_error, bool& has_error) {
    const uint32_t start_line = m_line;
    const uint32_t start_col = m_column;
    const size_t start_pos = m_pos;
    Advance(); // Açılış '"' tüketilir.

    while (!IsAtEnd() && Peek() != '"') {
        if (Peek() == '\n') {
            std::ostringstream oss;
            oss << "Lexer hatası (" << start_line << ":" << start_col
                << "): Kapatılmamış metin (string) değişmezi.";
            out_error = oss.str();
            has_error = true;
            return Token{TokenKind::Invalid, {}, start_line, start_col};
        }
        if (Peek() == '\\') {
            Advance(); // Kaçış karakteri '\' atlanır.
            if (!IsAtEnd()) {
                Advance();
            }
            continue;
        }
        Advance();
    }

    if (IsAtEnd()) {
        std::ostringstream oss;
        oss << "Lexer hatası (" << start_line << ":" << start_col
            << "): Dosya sonuna kadar kapatılmamış metin değişmezi.";
        out_error = oss.str();
        has_error = true;
        return Token{TokenKind::Invalid, {}, start_line, start_col};
    }

    Advance(); // Kapanış '"' tüketilir.
    return Token{
        TokenKind::StringLiteral,
        m_source.substr(start_pos, m_pos - start_pos),
        start_line,
        start_col
    };
}

Token Lexer::ScanNumber() {
    const uint32_t start_line = m_line;
    const uint32_t start_col = m_column;
    const size_t start_pos = m_pos;
    bool is_float = false;

    while (!IsAtEnd() && std::isdigit(static_cast<unsigned char>(Peek())) != 0) {
        Advance();
    }

    // '1..10' aralık operatörünü bozmamak için '.' sonrasında mutlaka rakam aranır.
    if (Peek() == '.' && std::isdigit(static_cast<unsigned char>(Peek(1u))) != 0) {
        is_float = true;
        Advance();
        while (!IsAtEnd() && std::isdigit(static_cast<unsigned char>(Peek())) != 0) {
            Advance();
        }
    }

    // .bsd ve .bsa modlarında '1280x720' boyut değişmezleri ile '16px'/'180ms'/'100%' birimleri taranır.
    if (m_kind == SourceKind::Bsd || m_kind == SourceKind::Bsa) {
        if (!is_float &&
            (Peek() == 'x' || Peek() == 'X') &&
            std::isdigit(static_cast<unsigned char>(Peek(1u))) != 0) {
            Advance(); // 'x' / 'X'
            while (!IsAtEnd() && std::isdigit(static_cast<unsigned char>(Peek())) != 0) {
                Advance();
            }
            return Token{
                TokenKind::DimensionLiteral,
                m_source.substr(start_pos, m_pos - start_pos),
                start_line,
                start_col
            };
        }

        if (Peek() == '%') {
            Advance();
        } else {
            while (!IsAtEnd() && std::isalpha(static_cast<unsigned char>(Peek())) != 0) {
                Advance();
            }
        }
    }

    return Token{
        is_float ? TokenKind::FloatLiteral : TokenKind::IntLiteral,
        m_source.substr(start_pos, m_pos - start_pos),
        start_line,
        start_col
    };
}

Token Lexer::ScanIdentifierOrKeyword() {
    const uint32_t start_line = m_line;
    const uint32_t start_col = m_column;
    const size_t start_pos = m_pos;

    while (!IsAtEnd() && IsIdentPart(Peek(), m_kind)) {
        Advance();
    }

    const std::string_view text = m_source.substr(start_pos, m_pos - start_pos);
    return Token{ClassifyKeyword(text, m_kind), text, start_line, start_col};
}

Token Lexer::ScanColorLiteral(std::string& out_error, bool& has_error) {
    const uint32_t start_line = m_line;
    const uint32_t start_col = m_column;
    const size_t start_pos = m_pos;
    Advance(); // '#'

    size_t hex_count = 0u;
    while (!IsAtEnd() && IsHexDigit(Peek())) {
        Advance();
        ++hex_count;
    }

    if (hex_count != 3u && hex_count != 4u && hex_count != 6u && hex_count != 8u) {
        std::ostringstream oss;
        oss << "Lexer hatası (" << start_line << ":" << start_col
            << "): Geçersiz hex renk değişmezi (3, 4, 6 veya 8 hex hane beklenir).";
        out_error = oss.str();
        has_error = true;
        return Token{TokenKind::Invalid, {}, start_line, start_col};
    }

    return Token{
        TokenKind::ColorLiteral,
        m_source.substr(start_pos, m_pos - start_pos),
        start_line,
        start_col
    };
}

bool Lexer::Tokenize(std::vector<Token>& out_tokens, std::string& out_error) {
    out_tokens.clear();
    out_error.clear();
    // Kaynak uzunluğuna göre ön bellek ayırarak vektör büyüme maliyetini azaltır.
    out_tokens.reserve(m_source.size() / 4u + 32u);

    bool has_error = false;
    while (!IsAtEnd()) {
        bool crossed_newline = false;
        SkipHorizontalWhitespaceAndComments(out_error, has_error, crossed_newline);
        if (has_error) {
            return false;
        }
        if (crossed_newline) {
            PushNewlineIfNeeded(out_tokens, m_line, m_column);
        }
        if (IsAtEnd()) {
            break;
        }

        const uint32_t tok_line = m_line;
        const uint32_t tok_col = m_column;
        const size_t tok_pos = m_pos;
        const char ch = Peek();

        // Satır sonu (\r\n, \n veya tekil \r) ayırıcısı üretilir.
        if (ch == '\r' || ch == '\n') {
            if (ch == '\r') {
                Advance();
                if (!IsAtEnd() && Peek() == '\n') {
                    Advance();
                } else {
                    // Tekil '\r' (eski Mac satır sonu) için satır sayacı elle artırılır.
                    ++m_line;
                    m_column = 1u;
                }
            } else {
                Advance();
            }
            PushNewlineIfNeeded(out_tokens, tok_line, tok_col);
            continue;
        }

        if (ch == '"') {
            Token tok = ScanString(out_error, has_error);
            if (has_error) return false;
            out_tokens.push_back(tok);
            continue;
        }

        // .bst (animate fill -> #RRGGBB), .bsd ve .bsa modlarında hex renk değişmezleri taranır.
        if (ch == '#' && (m_kind == SourceKind::Bst || m_kind == SourceKind::Bsd || m_kind == SourceKind::Bsa)) {
            Token tok = ScanColorLiteral(out_error, has_error);
            if (has_error) return false;
            out_tokens.push_back(tok);
            continue;
        }

        if (std::isdigit(static_cast<unsigned char>(ch)) != 0) {
            out_tokens.push_back(ScanNumber());
            continue;
        }

        if (IsIdentStart(ch)) {
            out_tokens.push_back(ScanIdentifierOrKeyword());
            continue;
        }

        // $pack_<paketadi> paket içe aktarma direktifi (.bst dosyalarında)
        if (ch == '$' && m_kind == SourceKind::Bst) {
            constexpr std::string_view kPackPrefix = "$pack_";
            if (m_pos + kPackPrefix.size() < m_source.size() &&
                m_source.substr(m_pos, kPackPrefix.size()) == kPackPrefix) {
                for (size_t k = 0u; k < kPackPrefix.size(); ++k) {
                    Advance();
                }
                const size_t name_start = m_pos;
                while (!IsAtEnd()) {
                    const char nc = Peek();
                    const auto nu = static_cast<unsigned char>(nc);
                    if ((std::isalnum(nu) != 0) || nc == '_' || nc == '-' || nu >= 0x80u) {
                        Advance();
                    } else {
                        break;
                    }
                }
                if (m_pos > name_start) {
                    out_tokens.push_back(Token{
                        TokenKind::PackageImport,
                        m_source.substr(name_start, m_pos - name_start),
                        tok_line,
                        tok_col
                    });
                    continue;
                }
            }
        }

        Advance();
        TokenKind kind = TokenKind::Invalid;
        switch (ch) {
            case '(': kind = TokenKind::LParen; break;
            case ')': kind = TokenKind::RParen; break;
            case '{': kind = TokenKind::LBrace; break;
            case '}': kind = TokenKind::RBrace; break;
            case '[': kind = TokenKind::LBracket; break;
            case ']': kind = TokenKind::RBracket; break;
            case ',': kind = TokenKind::Comma; break;
            case ';': kind = TokenKind::Semicolon; break;
            case ':': kind = TokenKind::Colon; break;
            case '.':
                kind = Match('.') ? TokenKind::DotDot : TokenKind::Dot;
                break;
            case '%': kind = TokenKind::Percent; break;
            case '+':
                if (Match('+')) kind = TokenKind::PlusPlus;
                else if (Match('=')) kind = TokenKind::PlusAssign;
                else kind = TokenKind::Plus;
                break;
            case '-':
                if (Match('-')) kind = TokenKind::MinusMinus;
                else if (Match('=')) kind = TokenKind::MinusAssign;
                else if (Match('>')) kind = TokenKind::Arrow;
                else kind = TokenKind::Minus;
                break;
            case '*':
                kind = Match('=') ? TokenKind::StarAssign : TokenKind::Star;
                break;
            case '/':
                kind = Match('=') ? TokenKind::SlashAssign : TokenKind::Slash;
                break;
            case '=':
                kind = Match('=') ? TokenKind::Equal : TokenKind::Assign;
                break;
            case '!':
                kind = Match('=') ? TokenKind::NotEqual : TokenKind::Bang;
                break;
            case '<':
                kind = Match('=') ? TokenKind::LessEqual : TokenKind::Less;
                break;
            case '>':
                kind = Match('=') ? TokenKind::GreaterEqual : TokenKind::Greater;
                break;
            case '&':
                if (Match('&')) {
                    kind = TokenKind::AndAnd;
                }
                break;
            case '|':
                if (Match('|')) {
                    kind = TokenKind::OrOr;
                }
                break;
            default:
                break;
        }

        if (kind == TokenKind::Invalid) {
            std::ostringstream oss;
            oss << "Lexer hatası (" << tok_line << ":" << tok_col
                << "): Beklenmeyen karakter '" << ch << "'.";
            out_error = oss.str();
            return false;
        }

        out_tokens.push_back(Token{kind, m_source.substr(tok_pos, m_pos - tok_pos), tok_line, tok_col});
    }

    out_tokens.push_back(Token{TokenKind::EndOfFile, {}, m_line, m_column});
    return true;
}

} // namespace boost::compiler
