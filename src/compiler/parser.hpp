/**
 * @file    parser.hpp
 * @module  Boost.Compiler.Parser
 * @purpose Token akışını (ve .bscx için ham UTF-8 kaynağı) _mym.dll arena belleği
 *          üzerinde .bst, .bsd, .bsa ve .bscx AST yapılarına ayrıştıran
 *          recursive-descent ayrıştırıcı arayüzünü tanımlar.
 *          Bağımlılıklar: ast.hpp, token.hpp, <span>, <string>, <string_view>.
 */
#pragma once

#include "ast.hpp"
#include "token.hpp"

#include <span>
#include <string>
#include <string_view>

namespace boost::compiler {

/**
 * @brief  Boost v1.0 (.bst, .bsd, .bsa, .bscx) için arena destekli sözdizimi ayrıştırıcısı.
 * @note   Sahiplik (ownership): Üretilen tüm AST düğümleri verilen BoostArenaHandle
 *         içinde yaşar; parser nesnesi düğüm belleğinin sahibi değildir.
 *         İş parçacığı güvenliği: Tek izlek (single-thread) kullanımı içindir.
 */
class Parser {
public:
    Parser(std::span<const Token> tokens, BoostArenaHandle arena) noexcept;

    /**
     * @brief  .bst token dizisini (Boost v1.0 + geriye dönük v0.1) BstProgramAst yapısına ayrıştırır.
     * @param  out_error Ayrıştırma hatası oluşursa satır/sütun konumlu Türkçe mesaj.
     * @return Başarılıysa arena içindeki program düğümü, hata varsa nullptr.
     */
    BstProgramAst* ParseBstProgram(std::string& out_error);

    /**
     * @brief  .bsd token dizisini (screen/style/component/panel/button/label/input/box) BsdDocumentAst'ye ayrıştırır.
     * @param  out_error Ayrıştırma hatası oluşursa Türkçe hata mesajı.
     * @return Başarılıysa arena içindeki belge düğümü, hata varsa nullptr.
     */
    BsdDocumentAst* ParseBsdDocument(std::string& out_error);

    /**
     * @brief  .bsa token dizisini (buffer/shader/draw vb.) BsaProgramAst yapısına ayrıştırır.
     * @param  out_error Ayrıştırma hatası oluşursa Türkçe hata mesajı.
     * @return Başarılıysa arena içindeki komut tablosu AST'si, hata varsa nullptr.
     */
    BsaProgramAst* ParseBsaProgram(std::string& out_error);

    /**
     * @brief  .bscx (JSON veya XML tabanlı) manifest metnini doğrulayıp BscxDocumentAst'ye ayrıştırır.
     * @param  source    Null-sonlandırmalı geçerli UTF-8 manifest metni.
     * @param  out_error Biçim veya doğrulama hatasında satır/sütun konumlu Türkçe mesaj.
     * @return Başarılıysa arena içindeki manifest AST düğümü, hata varsa nullptr.
     */
    BscxDocumentAst* ParseBscxDocument(std::string_view source, std::string& out_error);

private:
    const Token& Current() const noexcept;
    const Token& Peek(size_t offset = 1u) const noexcept;
    const Token& Advance() noexcept;
    bool Check(TokenKind kind) const noexcept;
    bool Match(TokenKind kind) noexcept;
    bool Expect(TokenKind kind, const char* expected_desc, std::string& out_error);
    void SkipNewlines() noexcept;
    void SkipNewlinesAndSemicolons() noexcept;
    bool IsBstStmtBoundary() const noexcept;
    bool ConsumeBstTerminator(std::string& out_error);
    void SetError(const Token& tok, const std::string& message, std::string& out_error) const;

    // .bst ayrıştırma yardımcıları
    static bool IsTypeKeyword(TokenKind kind) noexcept;
    static BstTypeKind ToTypeKind(TokenKind kind) noexcept;
    FunctionDecl* ParseTaskFunction(std::string& out_error);
    FunctionDecl* ParseLegacyFunction(BstTypeKind ret_type, const Token& name_tok, std::string& out_error);
    StmtNode* ParseStatement(std::string& out_error);
    StmtNode* ParseBraceBlock(std::string& out_error);
    StmtNode* ParseEndBlock(bool stop_on_otherwise, const Token& start_tok, std::string& out_error);
    StmtNode* ParseVarDecl(bool allow_terminator, std::string& out_error);
    StmtNode* ParseWhenStmt(std::string& out_error);
    StmtNode* ParseIfStmt(std::string& out_error);
    StmtNode* ParseRepeatStmt(std::string& out_error);
    StmtNode* ParseKeepStmt(std::string& out_error);
    StmtNode* ParseWhileStmt(std::string& out_error);
    StmtNode* ParseForStmt(std::string& out_error);
    StmtNode* ParseReturnStmt(std::string& out_error);
    StmtNode* ParseShowStmt(std::string& out_error);
    StmtNode* ParsePrintStmt(bool newline, std::string& out_error);
    StmtNode* ParseOnEventStmt(std::string& out_error);
    StmtNode* ParseWaitStmt(std::string& out_error);
    StmtNode* ParseUseStmt(std::string& out_error);
    StmtNode* ParseImportPkgStmt(std::string& out_error);
    StmtNode* ParseAnimateStmt(std::string& out_error);
    bool IsBangPackageImportAhead() const noexcept;

    ExprNode* ParseExpression(std::string& out_error);
    ExprNode* ParseAssignment(std::string& out_error);
    ExprNode* ParseLogicalOr(std::string& out_error);
    ExprNode* ParseLogicalAnd(std::string& out_error);
    ExprNode* ParseEquality(std::string& out_error);
    ExprNode* ParseComparison(std::string& out_error);
    ExprNode* ParseTerm(std::string& out_error);
    ExprNode* ParseFactor(std::string& out_error);
    ExprNode* ParseUnary(std::string& out_error);
    ExprNode* ParsePostfix(std::string& out_error);
    ExprNode* ParsePrimary(std::string& out_error);

    // .bsd ayrıştırma yardımcıları
    static bool IsBsdNameToken(TokenKind kind) noexcept;
    BsdStyleBlock* ParseBsdStyle(std::string& out_error);
    BsdUiNode* ParseBsdNode(std::string_view kind_text, std::string_view name_text, uint32_t line, std::string& out_error);
    bool ParseBsdProperty(BsdProperty& out_prop, std::string& out_error);

    // .bsa ayrıştırma yardımcıları
    static bool IsBsaNameToken(TokenKind kind) noexcept;
    BsaCommand* ParseBsaCommand(std::string& out_error);
    bool ParseBsaParam(BsaParam& out_param, std::string& out_error);

    std::span<const Token> m_tokens;
    ArenaBuilder m_arena;
    size_t m_pos = 0u;
};

} // namespace boost::compiler
