/**
 * @file    compiler_api.cpp
 * @module  Boost.Compiler (Compiler.dll)
 * @purpose boost_compile_to_cpp, boost_compile_to_ir, boost_extract_symbols ve
 *          boost_compiler_version C-ABI giriş noktalarını uygular. Tüm 4 dosya
 *          türünü (.bst, .bsd, .bsa, .bscx) UTF.dll doğrulaması, _mym.dll RAII
 *          arena yaşam döngüsü ve istisna kalkanı (exception shield) ile korur.
 */
#include "boost_compiler.h"
#include "boost_mym.h"
#include "boost_utf.h"

#include "lexer.hpp"
#include "parser.hpp"
#include "transpiler.hpp"

#include <cctype>
#include <cstring>
#include <exception>
#include <string>
#include <string_view>
#include <vector>

namespace {

/**
 * @brief  _mym.dll arenasının erken dönüş veya istisna durumunda kesin yok edilmesini
 *         sağlayan RAII sarmalayıcı (sıfır bellek sızıntısı garantisi).
 * @note   Sahiplik: Tekil sahiplik; kopyalama yasaktır.
 */
class ScopedArena {
public:
    explicit ScopedArena(size_t initial_bytes) noexcept
        : m_handle(boost_arena_create(initial_bytes)) {}

    ~ScopedArena() noexcept {
        if (m_handle != nullptr) {
            boost_arena_destroy(m_handle);
        }
    }

    ScopedArena(const ScopedArena&) = delete;
    ScopedArena& operator=(const ScopedArena&) = delete;

    BoostArenaHandle Get() const noexcept { return m_handle; }

private:
    BoostArenaHandle m_handle;
};

/// @brief Hata mesajını çıkış tamponuna taşma olmadan ve null-sonlandırmalı yazar.
void WriteErrorBuffer(char* err_buffer, size_t err_size, std::string_view message) noexcept {
    if (err_buffer == nullptr || err_size == 0u) {
        return;
    }
    const size_t copy_len = (message.size() < err_size - 1u) ? message.size() : (err_size - 1u);
    if (copy_len > 0u) {
        std::memcpy(err_buffer, message.data(), copy_len);
    }
    err_buffer[copy_len] = '\0';
}

/// @brief UTF-8 devam baytı (10xxxxxx) kesilmeden sabit boyutlu C dizisine güvenli kopyalama yapar.
void CopyUtf8Bounded(char* dst, size_t dst_cap, std::string_view src) noexcept {
    if (dst == nullptr || dst_cap == 0u) {
        return;
    }
    size_t len = (src.size() < dst_cap - 1u) ? src.size() : (dst_cap - 1u);
    // Çok baytlı UTF-8 karakterinin ortasından kesilmesini engeller.
    while (len > 0u && len < src.size() &&
           (static_cast<unsigned char>(src[len]) & 0xC0u) == 0x80u) {
        --len;
    }
    if (len > 0u) {
        std::memcpy(dst, src.data(), len);
    }
    dst[len] = '\0';
}

/// @brief Metni ASCII küçük harfe dönüştürür.
std::string ToLowerAscii(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (char ch : text) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    }
    return out;
}

/// @brief Kaynak metnin başındaki UTF-8 BOM (EF BB BF) varsa temizlenmiş görünüm döndürür.
std::string_view StripUtf8Bom(std::string_view src) noexcept {
    if (src.size() >= 3u &&
        static_cast<unsigned char>(src[0]) == 0xEFu &&
        static_cast<unsigned char>(src[1]) == 0xBBu &&
        static_cast<unsigned char>(src[2]) == 0xBFu) {
        return src.substr(3u);
    }
    return src;
}

/// @brief Dosya türü metnini (".bst"/"bst", ".bsd"/"bsd", ".bsa"/"bsa", ".bscx"/"bscx") normalize eder.
bool ResolveSourceKind(const char* file_type, boost::compiler::SourceKind& out_kind) noexcept {
    if (file_type == nullptr) {
        return false;
    }
    std::string normalized;
    for (const char* p = file_type; *p != '\0'; ++p) {
        if (*p == '.' && normalized.empty()) {
            continue;
        }
        normalized.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(*p))));
    }

    if (normalized == "bst") {
        out_kind = boost::compiler::SourceKind::Bst;
        return true;
    }
    if (normalized == "bsd") {
        out_kind = boost::compiler::SourceKind::Bsd;
        return true;
    }
    if (normalized == "bsa") {
        out_kind = boost::compiler::SourceKind::Bsa;
        return true;
    }
    if (normalized == "bscx") {
        out_kind = boost::compiler::SourceKind::Bscx;
        return true;
    }
    return false;
}

/// @brief IDE sembol/outline paneli için geçici kayıt.
struct SymbolRecord {
    std::string kind;
    std::string name;
    uint32_t line = 1u;
};

/// @brief Kısa ifade önizlemesi üretir (ör. `when puan >= 50` sembolü için "puan >= 50").
std::string FormatExprPreview(const boost::compiler::ExprNode* expr) {
    using boost::compiler::ExprKind;
    using boost::compiler::TokenKind;
    if (expr == nullptr) {
        return {};
    }
    switch (expr->kind) {
        case ExprKind::IntLiteral:
        case ExprKind::FloatLiteral:
        case ExprKind::StringLiteral:
        case ExprKind::Identifier:
            return std::string(expr->text);
        case ExprKind::BoolLiteral:
            return expr->bool_value ? "true" : "false";
        case ExprKind::MemberAccess:
            return FormatExprPreview(expr->left) + "." + std::string(expr->text);
        case ExprKind::IndexAccess:
            return FormatExprPreview(expr->left) + "[" + FormatExprPreview(expr->right) + "]";
        case ExprKind::MethodCall:
            return FormatExprPreview(expr->left) + "." + std::string(expr->text) + "(...)";
        case ExprKind::DictLiteral:
            return "{...}";
        case ExprKind::Call:
            return std::string(expr->text) + "(...)";
        case ExprKind::Unary:
            return "!" + FormatExprPreview(expr->left);
        case ExprKind::Binary: {
            const char* op = "?";
            switch (expr->op) {
                case TokenKind::Equal: op = "=="; break;
                case TokenKind::NotEqual: op = "!="; break;
                case TokenKind::Less: op = "<"; break;
                case TokenKind::LessEqual: op = "<="; break;
                case TokenKind::Greater: op = ">"; break;
                case TokenKind::GreaterEqual: op = ">="; break;
                case TokenKind::AndAnd: op = "and"; break;
                case TokenKind::OrOr: op = "or"; break;
                case TokenKind::Plus: op = "+"; break;
                case TokenKind::Minus: op = "-"; break;
                case TokenKind::Star: op = "*"; break;
                case TokenKind::Slash: op = "/"; break;
                default: break;
            }
            return FormatExprPreview(expr->left) + " " + op + " " + FormatExprPreview(expr->right);
        }
        default:
            return {};
    }
}

/// @brief .bst deyim ağacını özyinelemeli tarayarak when, on, repeat, keep sembollerini çıkarır.
void CollectBstStmtSymbols(const boost::compiler::StmtNode* stmt, std::vector<SymbolRecord>& out) {
    using boost::compiler::StmtKind;
    if (stmt == nullptr) {
        return;
    }
    switch (stmt->kind) {
        case StmtKind::Block:
            for (size_t i = 0u; i < stmt->statement_count; ++i) {
                CollectBstStmtSymbols(stmt->statements[i], out);
            }
            break;

        case StmtKind::If: {
            std::string preview = FormatExprPreview(stmt->expr);
            if (preview.empty()) {
                preview = "when";
            }
            out.push_back(SymbolRecord{"when", std::move(preview), stmt->line});
            CollectBstStmtSymbols(stmt->then_branch, out);
            CollectBstStmtSymbols(stmt->else_branch, out);
            break;
        }

        case StmtKind::OnEvent: {
            std::string full_name;
            full_name.append(stmt->event_widget);
            full_name.push_back('.');
            full_name.append(stmt->event_name);
            out.push_back(SymbolRecord{"on", std::move(full_name), stmt->line});
            CollectBstStmtSymbols(stmt->loop_body, out);
            break;
        }

        case StmtKind::RepeatRange:
            out.push_back(SymbolRecord{"repeat", std::string(stmt->var_name), stmt->line});
            CollectBstStmtSymbols(stmt->loop_body, out);
            break;

        case StmtKind::While: {
            std::string preview = FormatExprPreview(stmt->expr);
            if (preview.empty()) {
                preview = "keep";
            }
            out.push_back(SymbolRecord{"keep", std::move(preview), stmt->line});
            CollectBstStmtSymbols(stmt->loop_body, out);
            break;
        }

        case StmtKind::For:
            CollectBstStmtSymbols(stmt->loop_body, out);
            break;

        case StmtKind::Use:
            out.push_back(SymbolRecord{"use", std::string(stmt->use_path), stmt->line});
            break;

        case StmtKind::Animate:
            out.push_back(SymbolRecord{"animate", std::string(stmt->anim_widget), stmt->line});
            break;

        default:
            break;
    }
}

/// @brief .bsd UI düğüm ağacını pre-order tarayarak screen, panel, button, label vb. sembollerini çıkarır.
void CollectBsdNodeSymbols(const boost::compiler::BsdUiNode* node, std::vector<SymbolRecord>& out) {
    if (node == nullptr) {
        return;
    }
    out.push_back(SymbolRecord{ToLowerAscii(node->kind), std::string(node->name), node->line});
    for (size_t i = 0u; i < node->child_count; ++i) {
        CollectBsdNodeSymbols(node->children[i], out);
    }
}

} // namespace

BOOST_EXTERN_C_BEGIN

int32_t boost_compile_to_cpp(
    const char* source,
    const char* file_type,
    char* out_buffer,
    size_t buffer_size,
    char* err_buffer,
    size_t err_size
) {
    if (err_buffer != nullptr && err_size > 0u) {
        err_buffer[0] = '\0';
    }
    if (out_buffer != nullptr && buffer_size > 0u) {
        out_buffer[0] = '\0';
    }

    if (source == nullptr || file_type == nullptr || out_buffer == nullptr || buffer_size == 0u) {
        WriteErrorBuffer(err_buffer, err_size, "Geçersiz argüman: source, file_type veya out_buffer boş olamaz.");
        return BOOST_COMPILE_ERR_NULL_ARG;
    }

    try {
        boost::compiler::SourceKind kind = boost::compiler::SourceKind::Bst;
        if (!ResolveSourceKind(file_type, kind)) {
            WriteErrorBuffer(err_buffer, err_size, "Desteklenmeyen dosya türü (yalnızca 'bst', 'bsd', 'bsa' veya 'bscx' desteklenir).");
            return BOOST_COMPILE_ERR_UNSUPPORTED_TYPE;
        }

        const size_t source_len = std::strlen(source);
        if (boost_utf8_validate(source, source_len) == 0) {
            WriteErrorBuffer(err_buffer, err_size, "Kaynak metin geçerli UTF-8 kodlamasında değil.");
            return BOOST_COMPILE_ERR_INVALID_UTF8;
        }

        const std::string_view clean_source = StripUtf8Bom(std::string_view(source, source_len));
        std::string stage_error;
        std::vector<boost::compiler::Token> tokens;

        // 1. Aşama: Lexer (.bscx kendi doğrudan JSON/XML tarayıcısını kullanır)
        if (kind != boost::compiler::SourceKind::Bscx) {
            boost::compiler::Lexer lexer(clean_source, kind);
            if (!lexer.Tokenize(tokens, stage_error)) {
                WriteErrorBuffer(err_buffer, err_size, stage_error);
                return BOOST_COMPILE_ERR_LEXER;
            }
        }

        // 2. Aşama: _mym.dll Arena Allocator üzerinde AST Parser + C++20 Transpiler
        ScopedArena arena(64u * 1024u);
        if (arena.Get() == nullptr) {
            WriteErrorBuffer(err_buffer, err_size, "_mym.dll arena belleği oluşturulamadı.");
            return BOOST_COMPILE_ERR_INTERNAL;
        }

        boost::compiler::Parser parser(tokens, arena.Get());
        boost::compiler::Cpp20Transpiler transpiler;
        std::string generated_cpp;

        switch (kind) {
            case boost::compiler::SourceKind::Bst: {
                boost::compiler::BstProgramAst* ast = parser.ParseBstProgram(stage_error);
                if (ast == nullptr) {
                    WriteErrorBuffer(err_buffer, err_size, stage_error);
                    return BOOST_COMPILE_ERR_PARSER;
                }
                if (!transpiler.EmitBst(*ast, generated_cpp, stage_error)) {
                    WriteErrorBuffer(err_buffer, err_size, stage_error);
                    return BOOST_COMPILE_ERR_TRANSPILER;
                }
                break;
            }
            case boost::compiler::SourceKind::Bsd: {
                boost::compiler::BsdDocumentAst* ast = parser.ParseBsdDocument(stage_error);
                if (ast == nullptr) {
                    WriteErrorBuffer(err_buffer, err_size, stage_error);
                    return BOOST_COMPILE_ERR_PARSER;
                }
                if (!transpiler.EmitBsd(*ast, generated_cpp, stage_error)) {
                    WriteErrorBuffer(err_buffer, err_size, stage_error);
                    return BOOST_COMPILE_ERR_TRANSPILER;
                }
                break;
            }
            case boost::compiler::SourceKind::Bsa: {
                boost::compiler::BsaProgramAst* ast = parser.ParseBsaProgram(stage_error);
                if (ast == nullptr) {
                    WriteErrorBuffer(err_buffer, err_size, stage_error);
                    return BOOST_COMPILE_ERR_PARSER;
                }
                if (!transpiler.EmitBsa(*ast, generated_cpp, stage_error)) {
                    WriteErrorBuffer(err_buffer, err_size, stage_error);
                    return BOOST_COMPILE_ERR_TRANSPILER;
                }
                break;
            }
            case boost::compiler::SourceKind::Bscx: {
                boost::compiler::BscxDocumentAst* ast = parser.ParseBscxDocument(clean_source, stage_error);
                if (ast == nullptr) {
                    WriteErrorBuffer(err_buffer, err_size, stage_error);
                    return BOOST_COMPILE_ERR_PARSER;
                }
                if (!transpiler.EmitBscx(*ast, generated_cpp, stage_error)) {
                    WriteErrorBuffer(err_buffer, err_size, stage_error);
                    return BOOST_COMPILE_ERR_TRANSPILER;
                }
                break;
            }
        }

        // 3. Aşama: Çıkış tamponu kapasite denetimi ve kopyalama
        if (generated_cpp.size() + 1u > buffer_size) {
            WriteErrorBuffer(err_buffer, err_size, "Çıktı tamponu (out_buffer) üretilen C++20 kodu için yetersiz.");
            return BOOST_COMPILE_ERR_BUFFER_TOO_SMALL;
        }

        std::memcpy(out_buffer, generated_cpp.data(), generated_cpp.size());
        out_buffer[generated_cpp.size()] = '\0';
        return BOOST_COMPILE_OK;
    } catch (const std::exception& ex) {
        WriteErrorBuffer(err_buffer, err_size, ex.what());
        return BOOST_COMPILE_ERR_INTERNAL;
    } catch (...) {
        WriteErrorBuffer(err_buffer, err_size, "Compiler.dll içinde beklenmeyen iç hata oluştu.");
        return BOOST_COMPILE_ERR_INTERNAL;
    }
}

int32_t boost_compile_to_ir(
    const char* source,
    const char* file_type,
    char* out_ir,
    size_t ir_size,
    char* err_buffer,
    size_t err_size
) {
    if (err_buffer != nullptr && err_size > 0u) {
        err_buffer[0] = '\0';
    }
    if (out_ir != nullptr && ir_size > 0u) {
        out_ir[0] = '\0';
    }

    if (source == nullptr || file_type == nullptr || out_ir == nullptr || ir_size == 0u) {
        WriteErrorBuffer(err_buffer, err_size, "Geçersiz argüman: source, file_type veya out_ir boş olamaz.");
        return BOOST_COMPILE_ERR_NULL_ARG;
    }

    try {
        boost::compiler::SourceKind kind = boost::compiler::SourceKind::Bst;
        if (!ResolveSourceKind(file_type, kind)) {
            WriteErrorBuffer(err_buffer, err_size, "Desteklenmeyen dosya türü (yalnızca 'bst', 'bsd', 'bsa' veya 'bscx' desteklenir).");
            return BOOST_COMPILE_ERR_UNSUPPORTED_TYPE;
        }

        const size_t source_len = std::strlen(source);
        if (boost_utf8_validate(source, source_len) == 0) {
            WriteErrorBuffer(err_buffer, err_size, "Kaynak metin geçerli UTF-8 kodlamasında değil.");
            return BOOST_COMPILE_ERR_INVALID_UTF8;
        }

        const std::string_view clean_source = StripUtf8Bom(std::string_view(source, source_len));
        std::string stage_error;
        std::vector<boost::compiler::Token> tokens;

        if (kind != boost::compiler::SourceKind::Bscx) {
            boost::compiler::Lexer lexer(clean_source, kind);
            if (!lexer.Tokenize(tokens, stage_error)) {
                WriteErrorBuffer(err_buffer, err_size, stage_error);
                return BOOST_COMPILE_ERR_LEXER;
            }
        }

        ScopedArena arena(64u * 1024u);
        if (arena.Get() == nullptr) {
            WriteErrorBuffer(err_buffer, err_size, "_mym.dll arena belleği oluşturulamadı.");
            return BOOST_COMPILE_ERR_INTERNAL;
        }

        boost::compiler::Parser parser(tokens, arena.Get());
        boost::compiler::IrEmitter emitter;
        std::string generated_ir;

        switch (kind) {
            case boost::compiler::SourceKind::Bst: {
                boost::compiler::BstProgramAst* ast = parser.ParseBstProgram(stage_error);
                if (ast == nullptr) {
                    WriteErrorBuffer(err_buffer, err_size, stage_error);
                    return BOOST_COMPILE_ERR_PARSER;
                }
                if (!emitter.EmitBstIr(*ast, generated_ir, stage_error)) {
                    WriteErrorBuffer(err_buffer, err_size, stage_error);
                    return BOOST_COMPILE_ERR_TRANSPILER;
                }
                break;
            }
            case boost::compiler::SourceKind::Bsd: {
                boost::compiler::BsdDocumentAst* ast = parser.ParseBsdDocument(stage_error);
                if (ast == nullptr) {
                    WriteErrorBuffer(err_buffer, err_size, stage_error);
                    return BOOST_COMPILE_ERR_PARSER;
                }
                if (!emitter.EmitBsdIr(*ast, generated_ir, stage_error)) {
                    WriteErrorBuffer(err_buffer, err_size, stage_error);
                    return BOOST_COMPILE_ERR_TRANSPILER;
                }
                break;
            }
            case boost::compiler::SourceKind::Bsa: {
                boost::compiler::BsaProgramAst* ast = parser.ParseBsaProgram(stage_error);
                if (ast == nullptr) {
                    WriteErrorBuffer(err_buffer, err_size, stage_error);
                    return BOOST_COMPILE_ERR_PARSER;
                }
                if (!emitter.EmitBsaIr(*ast, generated_ir, stage_error)) {
                    WriteErrorBuffer(err_buffer, err_size, stage_error);
                    return BOOST_COMPILE_ERR_TRANSPILER;
                }
                break;
            }
            case boost::compiler::SourceKind::Bscx: {
                boost::compiler::BscxDocumentAst* ast = parser.ParseBscxDocument(clean_source, stage_error);
                if (ast == nullptr) {
                    WriteErrorBuffer(err_buffer, err_size, stage_error);
                    return BOOST_COMPILE_ERR_PARSER;
                }
                if (!emitter.EmitBscxIr(*ast, generated_ir, stage_error)) {
                    WriteErrorBuffer(err_buffer, err_size, stage_error);
                    return BOOST_COMPILE_ERR_TRANSPILER;
                }
                break;
            }
        }

        if (generated_ir.size() + 1u > ir_size) {
            WriteErrorBuffer(err_buffer, err_size, "Çıktı tamponu (out_ir) üretilen Boost IR için yetersiz.");
            return BOOST_COMPILE_ERR_BUFFER_TOO_SMALL;
        }

        std::memcpy(out_ir, generated_ir.data(), generated_ir.size());
        out_ir[generated_ir.size()] = '\0';
        return BOOST_COMPILE_OK;
    } catch (const std::exception& ex) {
        WriteErrorBuffer(err_buffer, err_size, ex.what());
        return BOOST_COMPILE_ERR_INTERNAL;
    } catch (...) {
        WriteErrorBuffer(err_buffer, err_size, "Compiler.dll IR üretiminde beklenmeyen iç hata oluştu.");
        return BOOST_COMPILE_ERR_INTERNAL;
    }
}

int32_t boost_extract_symbols(
    const char* source,
    const char* file_type,
    BoostSymbolInfo* out_symbols,
    size_t max_symbols,
    size_t* out_count
) {
    if (out_count != nullptr) {
        *out_count = 0u;
    }
    if (source == nullptr || file_type == nullptr || out_count == nullptr) {
        return BOOST_COMPILE_ERR_NULL_ARG;
    }

    try {
        boost::compiler::SourceKind kind = boost::compiler::SourceKind::Bst;
        if (!ResolveSourceKind(file_type, kind)) {
            return BOOST_COMPILE_ERR_UNSUPPORTED_TYPE;
        }

        const size_t source_len = std::strlen(source);
        if (boost_utf8_validate(source, source_len) == 0) {
            return BOOST_COMPILE_ERR_INVALID_UTF8;
        }

        const std::string_view clean_source = StripUtf8Bom(std::string_view(source, source_len));
        std::string stage_error;
        std::vector<boost::compiler::Token> tokens;

        if (kind != boost::compiler::SourceKind::Bscx) {
            boost::compiler::Lexer lexer(clean_source, kind);
            if (!lexer.Tokenize(tokens, stage_error)) {
                return BOOST_COMPILE_ERR_LEXER;
            }
        }

        ScopedArena arena(64u * 1024u);
        if (arena.Get() == nullptr) {
            return BOOST_COMPILE_ERR_INTERNAL;
        }

        boost::compiler::Parser parser(tokens, arena.Get());
        std::vector<SymbolRecord> symbols;

        switch (kind) {
            case boost::compiler::SourceKind::Bst: {
                boost::compiler::BstProgramAst* ast = parser.ParseBstProgram(stage_error);
                if (ast == nullptr) {
                    return BOOST_COMPILE_ERR_PARSER;
                }
                for (size_t i = 0u; i < ast->use_directive_count; ++i) {
                    const auto* u = ast->use_directives[i];
                    if (u != nullptr) {
                        symbols.push_back(SymbolRecord{"use", std::string(u->use_path), u->line});
                    }
                }
                for (size_t i = 0u; i < ast->global_count; ++i) {
                    const auto* g = ast->globals[i];
                    if (g != nullptr && g->kind == boost::compiler::StmtKind::VarDecl) {
                        symbols.push_back(SymbolRecord{
                            g->is_const ? "lock" : "make",
                            std::string(g->var_name),
                            g->line
                        });
                    }
                }
                for (size_t i = 0u; i < ast->function_count; ++i) {
                    const auto* fn = ast->functions[i];
                    if (fn != nullptr) {
                        symbols.push_back(SymbolRecord{"task", std::string(fn->name), fn->line});
                        CollectBstStmtSymbols(fn->body, symbols);
                    }
                }
                for (size_t i = 0u; i < ast->post_global_count; ++i) {
                    const auto* g = ast->post_globals[i];
                    if (g != nullptr && g->kind == boost::compiler::StmtKind::VarDecl) {
                        symbols.push_back(SymbolRecord{
                            g->is_const ? "lock" : "make",
                            std::string(g->var_name),
                            g->line
                        });
                    }
                }
                for (size_t i = 0u; i < ast->top_statement_count; ++i) {
                    CollectBstStmtSymbols(ast->top_statements[i], symbols);
                }
                break;
            }
            case boost::compiler::SourceKind::Bsd: {
                boost::compiler::BsdDocumentAst* ast = parser.ParseBsdDocument(stage_error);
                if (ast == nullptr) {
                    return BOOST_COMPILE_ERR_PARSER;
                }
                for (size_t i = 0u; i < ast->style_count; ++i) {
                    if (ast->styles[i] != nullptr) {
                        symbols.push_back(SymbolRecord{"style", std::string(ast->styles[i]->name), ast->styles[i]->line});
                    }
                }
                for (size_t i = 0u; i < ast->component_count; ++i) {
                    CollectBsdNodeSymbols(ast->components[i], symbols);
                }
                break;
            }
            case boost::compiler::SourceKind::Bsa: {
                boost::compiler::BsaProgramAst* ast = parser.ParseBsaProgram(stage_error);
                if (ast == nullptr) {
                    return BOOST_COMPILE_ERR_PARSER;
                }
                for (size_t i = 0u; i < ast->command_count; ++i) {
                    const auto* cmd = ast->commands[i];
                    if (cmd != nullptr) {
                        symbols.push_back(SymbolRecord{
                            ToLowerAscii(cmd->op_kind),
                            std::string(cmd->name),
                            cmd->line
                        });
                    }
                }
                break;
            }
            case boost::compiler::SourceKind::Bscx: {
                boost::compiler::BscxDocumentAst* ast = parser.ParseBscxDocument(clean_source, stage_error);
                if (ast == nullptr) {
                    return BOOST_COMPILE_ERR_PARSER;
                }
                symbols.push_back(SymbolRecord{"manifest", std::string(ast->root_name), 1u});
                for (size_t i = 0u; i < ast->entry_count; ++i) {
                    const auto& e = ast->entries[i];
                    symbols.push_back(SymbolRecord{
                        e.value_kind == boost::compiler::BscxValueKind::Section ? "section" : "config",
                        std::string(e.key),
                        e.line
                    });
                }
                break;
            }
        }

        if (out_symbols == nullptr) {
            *out_count = symbols.size();
            return BOOST_COMPILE_OK;
        }

        const size_t write_count = (symbols.size() < max_symbols) ? symbols.size() : max_symbols;
        for (size_t i = 0u; i < write_count; ++i) {
            std::memset(&out_symbols[i], 0, sizeof(BoostSymbolInfo));
            CopyUtf8Bounded(out_symbols[i].kind, sizeof(out_symbols[i].kind), symbols[i].kind);
            CopyUtf8Bounded(out_symbols[i].name, sizeof(out_symbols[i].name), symbols[i].name);
            out_symbols[i].line = symbols[i].line;
        }
        *out_count = write_count;
        return BOOST_COMPILE_OK;
    } catch (...) {
        return BOOST_COMPILE_ERR_INTERNAL;
    }
}

const char* boost_compiler_version(void) {
    return "Boost Compiler v1.0.0 (C++20 / C-ABI)";
}

BOOST_EXTERN_C_END
