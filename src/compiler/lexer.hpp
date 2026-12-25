/**
 * @file    lexer.hpp
 * @module  Boost.Compiler.Lexer
 * @purpose .bst (Boost v1.0 + v0.1), .bsd (tasarım) ve .bsa (düşük seviye çizim)
 *          kaynak kodlarını tek geçişte (single-pass) satır-sonu duyarlı token
 *          dizisine dönüştüren sözcüksel çözümleyici arayüzünü tanımlar.
 *          Bağımlılıklar: token.hpp, <string>, <string_view>, <vector>.
 */
#pragma once

#include "token.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace boost::compiler {

/**
 * @brief  Kaynak kodunu sıfır kopyalı token dizisine ayıran tek geçişli çözümleyici.
 * @note   Sahiplik (ownership): Yalnızca salt-okunur string_view üzerinde gezinir;
 *         kendi içinde dinamik bellek sahipliği tutmaz. Tek izlek kullanımı içindir.
 */
class Lexer {
public:
    Lexer(std::string_view source, SourceKind kind) noexcept;

    /**
     * @brief  Kaynak metni baştan sona tarayarak token listesini üretir.
     * @param  out_tokens Üretilen token'ların yazılacağı vektör (son eleman daima EndOfFile).
     * @param  out_error  Sözcüksel hata durumunda satır/sütun konumlu Türkçe hata metni.
     * @return Başarılıysa true, sözcüksel hata varsa false.
     */
    bool Tokenize(std::vector<Token>& out_tokens, std::string& out_error);

private:
    bool IsAtEnd() const noexcept;
    char Peek(size_t offset = 0u) const noexcept;
    char Advance() noexcept;
    bool Match(char expected) noexcept;

    void SkipHorizontalWhitespaceAndComments(std::string& out_error, bool& has_error, bool& crossed_newline);
    Token ScanString(std::string& out_error, bool& has_error);
    Token ScanNumber();
    Token ScanIdentifierOrKeyword();
    Token ScanColorLiteral(std::string& out_error, bool& has_error);

    std::string_view m_source;
    SourceKind m_kind;
    size_t m_pos = 0u;
    uint32_t m_line = 1u;
    uint32_t m_column = 1u;
};

} // namespace boost::compiler
