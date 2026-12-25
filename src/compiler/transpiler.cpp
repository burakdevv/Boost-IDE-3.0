/**
 * @file    transpiler.cpp
 * @module  Boost.Compiler.Transpiler
 * @purpose .bst (Boost v1.0 + v0.1), .bsd (boost::ui_schema), .bsa (boost::bsa_ops)
 *          ve .bscx (boost::manifest) AST ağaçlarını derlenebilir, uyarı-sıfır C++20
 *          koduna ve BCFMLZU ara temsiline (Boost IR) dönüştürür.
 */
#include "transpiler.hpp"

#include <cctype>
#include <cstdint>
#include <cstdio>
#include <sstream>
#include <string_view>
#include <vector>

namespace boost::compiler {

namespace {

// =============================================================================
// Ortak Metin, Sayı ve Renk Ayrıştırma Yardımcıları
// =============================================================================

/// @brief C++20 metin değişmezi içine yazılacak özel karakterleri güvenli biçimde kaçar.
std::string EscapeCppString(std::string_view text) {
    std::string out;
    out.reserve(text.size() + 8u);
    for (char ch : text) {
        switch (ch) {
            case '\\': out += "\\\\"; break;
            case '"':  out += "\\\""; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:   out.push_back(ch); break;
        }
    }
    return out;
}

/// @brief ASCII metni küçük harfe kopyalar (tür/özellik karşılaştırmaları için).
std::string ToLowerAscii(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (char ch : text) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    }
    return out;
}

/// @brief Başındaki/sonundaki işaretli tam sayıyı birim sonekinden (px, ms vb.) arındırarak okur.
bool ParseLeadingInt32(std::string_view text, int32_t& out_val) noexcept {
    size_t i = 0u;
    while (i < text.size() && (text[i] == ' ' || text[i] == '\t')) {
        ++i;
    }
    if (i >= text.size()) {
        return false;
    }
    bool neg = false;
    if (text[i] == '-') {
        neg = true;
        ++i;
    } else if (text[i] == '+') {
        ++i;
    }
    if (i >= text.size() || std::isdigit(static_cast<unsigned char>(text[i])) == 0) {
        return false;
    }
    int64_t accum = 0;
    while (i < text.size() && std::isdigit(static_cast<unsigned char>(text[i])) != 0) {
        accum = accum * 10 + static_cast<int64_t>(text[i] - '0');
        if (accum > 2147483647LL) {
            accum = 2147483647LL;
        }
        ++i;
    }
    out_val = static_cast<int32_t>(neg ? -accum : accum);
    return true;
}

/// @brief "1280x720" veya "160x44" boyut metnini (width, height) çiftine çözer.
bool ParseDimensionPair(std::string_view text, int32_t& out_w, int32_t& out_h) noexcept {
    const size_t x_pos = text.find_first_of("xX");
    if (x_pos == std::string_view::npos || x_pos == 0u || x_pos + 1u >= text.size()) {
        return false;
    }
    int32_t w = 0;
    int32_t h = 0;
    if (!ParseLeadingInt32(text.substr(0u, x_pos), w)) {
        return false;
    }
    if (!ParseLeadingInt32(text.substr(x_pos + 1u), h)) {
        return false;
    }
    out_w = w;
    out_h = h;
    return true;
}

/// @brief "(32, 96)" koordinat çiftini (x, y) tam sayılarına çözer.
bool ParseCoordTuple(std::string_view text, int32_t& out_x, int32_t& out_y) noexcept {
    size_t start = 0u;
    if (!text.empty() && text.front() == '(') {
        start = 1u;
    }
    size_t end = text.size();
    if (end > start && text[end - 1u] == ')') {
        --end;
    }
    const std::string_view inner = text.substr(start, end - start);
    const size_t comma = inner.find(',');
    if (comma == std::string_view::npos) {
        return false;
    }
    int32_t x = 0;
    int32_t y = 0;
    if (!ParseLeadingInt32(inner.substr(0u, comma), x)) {
        return false;
    }
    if (!ParseLeadingInt32(inner.substr(comma + 1u), y)) {
        return false;
    }
    out_x = x;
    out_y = y;
    return true;
}

/// @brief "#RGB", "#RRGGBB" veya "#AARRGGBB" hex rengini 24-bit 0xRRGGBB (veya 32-bit ARGB) sayıya çevirir.
bool ParseHexColor(std::string_view text, uint32_t& out_rgb, bool include_alpha) noexcept {
    if (text.empty() || text.front() != '#') {
        return false;
    }
    const std::string_view hex = text.substr(1u);
    auto hex_digit = [](char c) noexcept -> uint32_t {
        if (c >= '0' && c <= '9') return static_cast<uint32_t>(c - '0');
        if (c >= 'a' && c <= 'f') return static_cast<uint32_t>(10 + (c - 'a'));
        if (c >= 'A' && c <= 'F') return static_cast<uint32_t>(10 + (c - 'A'));
        return 0u;
    };

    if (hex.size() == 3u) {
        const uint32_t r = hex_digit(hex[0]) * 17u;
        const uint32_t g = hex_digit(hex[1]) * 17u;
        const uint32_t b = hex_digit(hex[2]) * 17u;
        out_rgb = (include_alpha ? 0xFF000000u : 0u) | (r << 16u) | (g << 8u) | b;
        return true;
    }
    if (hex.size() == 6u) {
        uint32_t val = 0u;
        for (char c : hex) {
            val = (val << 4u) | hex_digit(c);
        }
        out_rgb = (include_alpha ? 0xFF000000u : 0u) | val;
        return true;
    }
    if (hex.size() == 8u) {
        uint32_t val = 0u;
        for (char c : hex) {
            val = (val << 4u) | hex_digit(c);
        }
        out_rgb = include_alpha ? val : (val & 0x00FFFFFFu);
        return true;
    }
    return false;
}

std::string FormatHex32(uint32_t value) {
    char buf[16]{};
    std::snprintf(buf, sizeof(buf), "0x%08Xu", value);
    return std::string(buf);
}

std::string FormatHex24(uint32_t value) {
    char buf[16]{};
    std::snprintf(buf, sizeof(buf), "0x%06Xu", value & 0x00FFFFFFu);
    return std::string(buf);
}

// =============================================================================
// 1. .bst -> C++20 Yardımcıları
// =============================================================================

const char* BstTypeToCpp(BstTypeKind kind) noexcept {
    switch (kind) {
        case BstTypeKind::Int:      return "int64_t";
        case BstTypeKind::Float:    return "double";
        case BstTypeKind::Bool:     return "bool";
        case BstTypeKind::String:   return "boost_rt::Str";
        case BstTypeKind::Void:     return "void";
        case BstTypeKind::Inferred: return "auto";
        default:                    return "auto";
    }
}

const char* BstTypeToIrName(BstTypeKind kind) noexcept {
    switch (kind) {
        case BstTypeKind::Int:      return "int";
        case BstTypeKind::Float:    return "float";
        case BstTypeKind::Bool:     return "bool";
        case BstTypeKind::String:   return "string";
        case BstTypeKind::Void:     return "void";
        case BstTypeKind::Inferred: return "auto";
        default:                    return "auto";
    }
}

const char* OperatorToCpp(TokenKind op) noexcept {
    switch (op) {
        case TokenKind::Plus:         return "+";
        case TokenKind::Minus:        return "-";
        case TokenKind::Star:         return "*";
        case TokenKind::Slash:        return "/";
        case TokenKind::Percent:      return "%";
        case TokenKind::PlusPlus:     return "++";
        case TokenKind::MinusMinus:   return "--";
        case TokenKind::Assign:       return "=";
        case TokenKind::PlusAssign:   return "+=";
        case TokenKind::MinusAssign:  return "-=";
        case TokenKind::StarAssign:   return "*=";
        case TokenKind::SlashAssign:  return "/=";
        case TokenKind::Equal:        return "==";
        case TokenKind::NotEqual:     return "!=";
        case TokenKind::Less:         return "<";
        case TokenKind::LessEqual:    return "<=";
        case TokenKind::Greater:      return ">";
        case TokenKind::GreaterEqual: return ">=";
        case TokenKind::AndAnd:       return "&&";
        case TokenKind::OrOr:         return "||";
        case TokenKind::Bang:         return "!";
        default:                      return "";
    }
}

void WriteIndent(std::ostringstream& os, int depth) {
    for (int i = 0; i < depth; ++i) {
        os << "    ";
    }
}

/// @brief Üye erişimi zincirini (ör. lbl_durum.text -> "lbl_durum", btn_hedef.text -> "btn_hedef")
///        _frameworkboost.dll UI durum anahtarına dönüştürür.
///        Yalnızca lbl_* değil, buton/girdi/panel dahil tüm bileşenlerin .text/.metin/.label/.caption
///        atamaları doğrudan bileşen kimliği üzerinden canlı senkronize edilir.
std::string ResolveUiWidgetKey(const ExprNode& member_expr) {
    std::string base;
    if (member_expr.left != nullptr) {
        if (member_expr.left->kind == ExprKind::Identifier) {
            base.assign(member_expr.left->text);
        } else if (member_expr.left->kind == ExprKind::MemberAccess) {
            base = ResolveUiWidgetKey(*member_expr.left);
        }
    }
    if (member_expr.text == "text" ||
        member_expr.text == "metin" ||
        member_expr.text == "label" ||
        member_expr.text == "caption") {
        return base;
    }
    if (base.empty()) {
        return std::string(member_expr.text);
    }
    return base + "." + std::string(member_expr.text);
}

/// @brief AST içindeki tüm `on widget.event` bloklarını deterministik sırayla toplar.
void CollectOnEventsStmt(const StmtNode* stmt, std::vector<const StmtNode*>& out_events) {
    if (stmt == nullptr) {
        return;
    }
    switch (stmt->kind) {
        case StmtKind::OnEvent:
            out_events.push_back(stmt);
            CollectOnEventsStmt(stmt->loop_body, out_events);
            break;
        case StmtKind::Block:
            for (size_t i = 0u; i < stmt->statement_count; ++i) {
                CollectOnEventsStmt(stmt->statements[i], out_events);
            }
            break;
        case StmtKind::If:
            CollectOnEventsStmt(stmt->then_branch, out_events);
            CollectOnEventsStmt(stmt->else_branch, out_events);
            break;
        case StmtKind::While:
        case StmtKind::For:
        case StmtKind::RepeatRange:
            CollectOnEventsStmt(stmt->loop_body, out_events);
            break;
        default:
            break;
    }
}

size_t FindEventIndex(const std::vector<const StmtNode*>& events, const StmtNode* target) noexcept {
    for (size_t i = 0u; i < events.size(); ++i) {
        if (events[i] == target) {
            return i;
        }
    }
    return 0u;
}

bool FunctionNeedsTemplateSyntax(const FunctionDecl& fn) noexcept {
    if (fn.return_type == BstTypeKind::Inferred) {
        return true;
    }
    for (size_t i = 0u; i < fn.param_count; ++i) {
        if (fn.params[i].type == BstTypeKind::Inferred) {
            return true;
        }
    }
    return false;
}

void EmitExpr(const ExprNode& expr, std::ostringstream& os) {
    switch (expr.kind) {
        case ExprKind::IntLiteral:
            os << "int64_t{" << expr.text << "}";
            break;
        case ExprKind::FloatLiteral:
            os << "double{" << expr.text << "}";
            break;
        case ExprKind::StringLiteral:
            os << "boost_rt::Str(" << expr.text << ")";
            break;
        case ExprKind::BoolLiteral:
            os << (expr.bool_value ? "true" : "false");
            break;
        case ExprKind::Identifier:
            os << expr.text;
            break;
        case ExprKind::MemberAccess: {
            // Sözlük/string `.boyut` özelliği çalışma zamanı yardımcı şablonuna yönlendirilir.
            if (expr.text == "boyut" && expr.left != nullptr) {
                os << "boost_rt::prop_boyut(";
                EmitExpr(*expr.left, os);
                os << ")";
                break;
            }
            const std::string key = ResolveUiWidgetKey(expr);
            os << "boost_rt::get_ui_text(\"" << EscapeCppString(key) << "\")";
            break;
        }
        case ExprKind::IndexAccess:
            os << "(";
            if (expr.left != nullptr) {
                EmitExpr(*expr.left, os);
            }
            os << ").get(";
            if (expr.right != nullptr) {
                EmitExpr(*expr.right, os);
            }
            os << ")";
            break;
        case ExprKind::MethodCall:
            os << "(";
            if (expr.left != nullptr) {
                EmitExpr(*expr.left, os);
            }
            os << ")." << expr.text << "(";
            for (size_t i = 0u; i < expr.arg_count; ++i) {
                if (i > 0u) os << ", ";
                EmitExpr(*expr.args[i], os);
            }
            os << ")";
            break;
        case ExprKind::DictLiteral:
            os << "boost_rt::Dict::make()";
            for (size_t i = 0u; i < expr.dict_entry_count; ++i) {
                os << ".set(";
                if (expr.dict_entries[i].key != nullptr) {
                    EmitExpr(*expr.dict_entries[i].key, os);
                }
                os << ", ";
                if (expr.dict_entries[i].value != nullptr) {
                    EmitExpr(*expr.dict_entries[i].value, os);
                }
                os << ")";
            }
            break;
        case ExprKind::Unary:
            os << "(" << OperatorToCpp(expr.op);
            if (expr.left != nullptr) {
                EmitExpr(*expr.left, os);
            }
            os << ")";
            break;
        case ExprKind::Postfix:
            os << "(";
            if (expr.left != nullptr) {
                EmitExpr(*expr.left, os);
            }
            os << OperatorToCpp(expr.op) << ")";
            break;
        case ExprKind::Binary:
            os << "(";
            if (expr.left != nullptr) {
                EmitExpr(*expr.left, os);
            }
            os << " " << OperatorToCpp(expr.op) << " ";
            if (expr.right != nullptr) {
                EmitExpr(*expr.right, os);
            }
            os << ")";
            break;
        case ExprKind::Assign:
            // Sözlük indeks ataması (ör. ayar["dil"] = "tr") doğrudan Dict::set() çağrısına derlenir.
            if (expr.left != nullptr && expr.left->kind == ExprKind::IndexAccess) {
                os << "(";
                if (expr.left->left != nullptr) {
                    EmitExpr(*expr.left->left, os);
                }
                os << ").set(";
                if (expr.left->right != nullptr) {
                    EmitExpr(*expr.left->right, os);
                }
                os << ", ";
                if (expr.op == TokenKind::PlusAssign) {
                    os << "((";
                    if (expr.left->left != nullptr) EmitExpr(*expr.left->left, os);
                    os << ").get(";
                    if (expr.left->right != nullptr) EmitExpr(*expr.left->right, os);
                    os << ") + ";
                    if (expr.right != nullptr) EmitExpr(*expr.right, os);
                    os << ")";
                } else {
                    if (expr.right != nullptr) {
                        EmitExpr(*expr.right, os);
                    }
                }
                os << ")";
                break;
            }
            // UI üye ataması (ör. lbl_durum.text = "Sistem çalışıyor...") doğrudan
            // _frameworkboost.dll içindeki boost_runtime_set_ui_text() çağrısına derlenir.
            if (expr.left != nullptr && expr.left->kind == ExprKind::MemberAccess) {
                const std::string key = ResolveUiWidgetKey(*expr.left);
                os << "boost_runtime_set_ui_text(\"" << EscapeCppString(key) << "\", ";
                if (expr.op == TokenKind::PlusAssign) {
                    os << "(boost_rt::get_ui_text(\"" << EscapeCppString(key) << "\") + ";
                    if (expr.right != nullptr) {
                        EmitExpr(*expr.right, os);
                    }
                    os << ").c_str())";
                } else {
                    os << "boost_rt::to_str(";
                    if (expr.right != nullptr) {
                        EmitExpr(*expr.right, os);
                    }
                    os << ").c_str())";
                }
                break;
            }
            if (expr.left != nullptr) {
                EmitExpr(*expr.left, os);
            }
            os << " " << OperatorToCpp(expr.op) << " ";
            if (expr.right != nullptr) {
                EmitExpr(*expr.right, os);
            }
            break;
        case ExprKind::Call: {
            // Doğrudan _frameworkboost.dll C-ABI metin fonksiyonlarına yapılan çağrılarda
            // boost_rt::Str argümanları güvenli biçimde const char*'a çevrilir.
            const bool is_c_str_runtime_call =
                expr.text == "boost_runtime_trigger_event" ||
                expr.text == "boost_runtime_set_ui_text" ||
                expr.text == "boost_print_str" ||
                expr.text == "boost_println_str" ||
                expr.text == "boost_str_len" ||
                expr.text == "boost_str_eq";
            // boost_stdlib.h ve boost_c_core.h C-ABI fonksiyonlarında (boost_* / bc_*)
            // boost_rt::Str veya std::string argümanları otomatik olarak const char*'a indirgenir;
            // sayısal ve işaretçi argümanlar ise tür kaybı olmadan aynen iletilir.
            const bool is_c_abi_stdlib_call =
                !is_c_str_runtime_call &&
                (expr.text.starts_with("boost_") || expr.text.starts_with("bc_"));
            os << expr.text << "(";
            for (size_t i = 0u; i < expr.arg_count; ++i) {
                if (i > 0u) os << ", ";
                if (is_c_str_runtime_call) {
                    os << "boost_rt::to_str(";
                    EmitExpr(*expr.args[i], os);
                    os << ").c_str()";
                } else if (is_c_abi_stdlib_call) {
                    os << "boost_rt::c_arg(";
                    EmitExpr(*expr.args[i], os);
                    os << ")";
                } else {
                    EmitExpr(*expr.args[i], os);
                }
            }
            os << ")";
            break;
        }
    }
}

void EmitVarDeclInline(const StmtNode& stmt, std::ostringstream& os) {
    if (stmt.is_const) {
        os << "const ";
    }
    os << BstTypeToCpp(stmt.var_type) << " " << stmt.var_name;
    if (stmt.init_expr != nullptr) {
        os << " = ";
        EmitExpr(*stmt.init_expr, os);
    } else {
        os << "{}";
    }
}

void EmitStmt(
    const StmtNode& stmt,
    const std::vector<const StmtNode*>& all_events,
    std::ostringstream& os,
    int depth
) {
    switch (stmt.kind) {
        case StmtKind::Block:
            WriteIndent(os, depth);
            os << "{\n";
            for (size_t i = 0u; i < stmt.statement_count; ++i) {
                EmitStmt(*stmt.statements[i], all_events, os, depth + 1);
            }
            WriteIndent(os, depth);
            os << "}\n";
            break;

        case StmtKind::VarDecl:
            WriteIndent(os, depth);
            EmitVarDeclInline(stmt, os);
            os << ";\n";
            break;

        case StmtKind::ExprStmt:
            WriteIndent(os, depth);
            if (stmt.expr != nullptr) {
                EmitExpr(*stmt.expr, os);
            }
            os << ";\n";
            break;

        case StmtKind::If:
            WriteIndent(os, depth);
            os << "if (";
            if (stmt.expr != nullptr) {
                EmitExpr(*stmt.expr, os);
            }
            os << ")\n";
            if (stmt.then_branch != nullptr) {
                EmitStmt(*stmt.then_branch, all_events, os, depth);
            }
            if (stmt.else_branch != nullptr) {
                WriteIndent(os, depth);
                os << "else\n";
                EmitStmt(*stmt.else_branch, all_events, os, depth);
            }
            break;

        case StmtKind::While:
            WriteIndent(os, depth);
            os << "while (";
            if (stmt.expr != nullptr) {
                EmitExpr(*stmt.expr, os);
            }
            os << ")\n";
            if (stmt.loop_body != nullptr) {
                EmitStmt(*stmt.loop_body, all_events, os, depth);
            }
            break;

        case StmtKind::For:
            WriteIndent(os, depth);
            os << "for (";
            if (stmt.for_init != nullptr) {
                if (stmt.for_init->kind == StmtKind::VarDecl) {
                    EmitVarDeclInline(*stmt.for_init, os);
                } else if (stmt.for_init->expr != nullptr) {
                    EmitExpr(*stmt.for_init->expr, os);
                }
            }
            os << "; ";
            if (stmt.for_cond != nullptr) {
                EmitExpr(*stmt.for_cond, os);
            }
            os << "; ";
            if (stmt.for_step != nullptr) {
                EmitExpr(*stmt.for_step, os);
            }
            os << ")\n";
            if (stmt.loop_body != nullptr) {
                EmitStmt(*stmt.loop_body, all_events, os, depth);
            }
            break;

        case StmtKind::RepeatRange:
            WriteIndent(os, depth);
            os << "for (int64_t " << stmt.var_name << " = static_cast<int64_t>(";
            if (stmt.expr != nullptr) {
                EmitExpr(*stmt.expr, os);
            } else {
                os << "int64_t{0}";
            }
            os << "); " << stmt.var_name << " <= static_cast<int64_t>(";
            if (stmt.for_cond != nullptr) {
                EmitExpr(*stmt.for_cond, os);
            } else {
                os << "int64_t{0}";
            }
            os << "); ++" << stmt.var_name << ")\n";
            WriteIndent(os, depth);
            os << "{\n";
            // Döngü değişkeni gövde içinde okunmasa dahi /W4 uyarı-sıfır derleme korunur.
            WriteIndent(os, depth + 1);
            os << "(void)" << stmt.var_name << ";\n";
            if (stmt.loop_body != nullptr) {
                if (stmt.loop_body->kind == StmtKind::Block) {
                    for (size_t i = 0u; i < stmt.loop_body->statement_count; ++i) {
                        EmitStmt(*stmt.loop_body->statements[i], all_events, os, depth + 1);
                    }
                } else {
                    EmitStmt(*stmt.loop_body, all_events, os, depth + 1);
                }
            }
            WriteIndent(os, depth);
            os << "}\n";
            break;

        case StmtKind::Return:
            WriteIndent(os, depth);
            os << "return";
            if (stmt.expr != nullptr) {
                os << " ";
                EmitExpr(*stmt.expr, os);
            }
            os << ";\n";
            break;

        case StmtKind::Break:
            WriteIndent(os, depth);
            os << "break;\n";
            break;

        case StmtKind::Continue:
            WriteIndent(os, depth);
            os << "continue;\n";
            break;

        case StmtKind::Print:
            WriteIndent(os, depth);
            os << "boost_rt::print_line(";
            for (size_t i = 0u; i < stmt.print_arg_count; ++i) {
                if (i > 0u) os << ", ";
                EmitExpr(*stmt.print_args[i], os);
            }
            os << ");\n";
            break;

        case StmtKind::OnEvent: {
            const size_t event_id = FindEventIndex(all_events, &stmt);
            WriteIndent(os, depth);
            os << "boost_runtime_register_event(\""
               << EscapeCppString(stmt.event_widget) << "\", \""
               << EscapeCppString(stmt.event_name) << "\", &__boost_event_"
               << event_id << ");\n";
            break;
        }

        case StmtKind::Wait:
            WriteIndent(os, depth);
            os << "boost_runtime_sleep_ms(static_cast<int64_t>(";
            if (stmt.expr != nullptr) {
                EmitExpr(*stmt.expr, os);
            } else {
                os << "int64_t{0}";
            }
            os << "));\n";
            break;

        case StmtKind::Use:
            WriteIndent(os, depth);
            os << "// use \"" << EscapeCppString(stmt.use_path) << "\"\n";
            break;

        case StmtKind::ImportPkg:
            WriteIndent(os, depth);
            os << "// import_pkg " << EscapeCppString(stmt.import_pkg_name) << "\n";
            break;

        case StmtKind::Animate:
            WriteIndent(os, depth);
            if (stmt.anim_prop == AnimatePropKind::Pos) {
                os << "boost_gui_animate_pos(\"" << EscapeCppString(stmt.anim_widget)
                   << "\", static_cast<int32_t>(";
                if (stmt.anim_x != nullptr) EmitExpr(*stmt.anim_x, os); else os << "0";
                os << "), static_cast<int32_t>(";
                if (stmt.anim_y != nullptr) EmitExpr(*stmt.anim_y, os); else os << "0";
                os << "), static_cast<int64_t>(";
                if (stmt.anim_duration_ms != nullptr) EmitExpr(*stmt.anim_duration_ms, os); else os << "200";
                os << "));\n";
            } else if (stmt.anim_prop == AnimatePropKind::Size) {
                os << "boost_gui_animate_size(\"" << EscapeCppString(stmt.anim_widget)
                   << "\", static_cast<int32_t>(";
                if (stmt.anim_x != nullptr) EmitExpr(*stmt.anim_x, os); else os << "0";
                os << "), static_cast<int32_t>(";
                if (stmt.anim_y != nullptr) EmitExpr(*stmt.anim_y, os); else os << "0";
                os << "), static_cast<int64_t>(";
                if (stmt.anim_duration_ms != nullptr) EmitExpr(*stmt.anim_duration_ms, os); else os << "200";
                os << "));\n";
            } else {
                os << "boost_gui_animate_fill(\"" << EscapeCppString(stmt.anim_widget)
                   << "\", " << FormatHex24(stmt.anim_color_rgb)
                   << ", static_cast<int64_t>(";
                if (stmt.anim_duration_ms != nullptr) EmitExpr(*stmt.anim_duration_ms, os); else os << "200";
                os << "));\n";
            }
            break;
    }
}

// =============================================================================
// 2. .bsd Düzleştirme ve Metrik Çıkarımı
// =============================================================================

struct FlatUiNode {
    uint32_t id = 0u;
    int32_t parent_id = -1;
    const BsdUiNode* ast = nullptr;
    uint32_t first_child = 0u;
    uint32_t child_count = 0u;
};

struct ParsedUiMetrics {
    int32_t x = 0;
    int32_t y = 0;
    int32_t width = 0;
    int32_t height = 0;
    uint32_t fill_rgb = 0u;
    uint32_t color_rgb = 0xE5E7EBu;
    int32_t radius = 0;
    int32_t font_size = 14;
};

ParsedUiMetrics ExtractUiMetrics(const BsdUiNode& node) {
    ParsedUiMetrics m{};
    for (size_t i = 0u; i < node.property_count; ++i) {
        const std::string key = ToLowerAscii(node.properties[i].key);
        const std::string_view val = node.properties[i].value;
        if (key == "size") {
            ParseDimensionPair(val, m.width, m.height);
        } else if (key == "width") {
            ParseLeadingInt32(val, m.width);
        } else if (key == "height") {
            ParseLeadingInt32(val, m.height);
        } else if (key == "at" || key == "pos" || key == "position") {
            ParseCoordTuple(val, m.x, m.y);
        } else if (key == "x") {
            ParseLeadingInt32(val, m.x);
        } else if (key == "y") {
            ParseLeadingInt32(val, m.y);
        } else if (key == "fill" || key == "theme" || key == "background") {
            ParseHexColor(val, m.fill_rgb, false);
        } else if (key == "color" || key == "text-color" || key == "text_color") {
            ParseHexColor(val, m.color_rgb, false);
        } else if (key == "radius" || key == "border-radius" || key == "border_radius") {
            ParseLeadingInt32(val, m.radius);
        } else if (key == "font_size" || key == "font-size") {
            ParseLeadingInt32(val, m.font_size);
        }
    }
    return m;
}

/// @brief .bsd bileşen ağacını genişlik-öncelikli (BFS) düzleştirir; böylece her düğümün
///        tüm çocukları bitişik [first_child .. first_child + child_count) aralığında durur.
void FlattenBsdForest(const BsdDocumentAst& doc, std::vector<FlatUiNode>& out_nodes) {
    out_nodes.clear();
    for (size_t i = 0u; i < doc.component_count; ++i) {
        FlatUiNode root{};
        root.id = static_cast<uint32_t>(out_nodes.size());
        root.parent_id = -1;
        root.ast = doc.components[i];
        out_nodes.push_back(root);
    }

    for (size_t cursor = 0u; cursor < out_nodes.size(); ++cursor) {
        const BsdUiNode* parent_ast = out_nodes[cursor].ast;
        if (parent_ast == nullptr || parent_ast->child_count == 0u) {
            continue;
        }
        out_nodes[cursor].first_child = static_cast<uint32_t>(out_nodes.size());
        out_nodes[cursor].child_count = static_cast<uint32_t>(parent_ast->child_count);
        for (size_t c = 0u; c < parent_ast->child_count; ++c) {
            FlatUiNode child{};
            child.id = static_cast<uint32_t>(out_nodes.size());
            child.parent_id = static_cast<int32_t>(cursor);
            child.ast = parent_ast->children[c];
            out_nodes.push_back(child);
        }
    }
}

// =============================================================================
// 3. .bsa Metrik Çıkarımı
// =============================================================================

struct ParsedBsaMetrics {
    int32_t x = 0;
    int32_t y = 0;
    int32_t width = 0;
    int32_t height = 0;
    uint32_t color_argb = 0xFF000000u;
};

ParsedBsaMetrics ExtractBsaMetrics(const BsaCommand& cmd) {
    ParsedBsaMetrics m{};
    for (size_t i = 0u; i < cmd.param_count; ++i) {
        const std::string key = ToLowerAscii(cmd.params[i].key);
        const std::string_view val = cmd.params[i].value;
        if (key == "size") {
            ParseDimensionPair(val, m.width, m.height);
        } else if (key == "x") {
            ParseLeadingInt32(val, m.x);
        } else if (key == "y") {
            ParseLeadingInt32(val, m.y);
        } else if (key == "w" || key == "width") {
            ParseLeadingInt32(val, m.width);
        } else if (key == "h" || key == "height") {
            ParseLeadingInt32(val, m.height);
        } else if (key == "at" || key == "pos") {
            ParseCoordTuple(val, m.x, m.y);
        } else if (key == "color" || key == "fill") {
            ParseHexColor(val, m.color_argb, true);
        }
    }
    return m;
}

const char* BsaKindEnumLiteral(std::string_view op_kind) {
    const std::string lower = ToLowerAscii(op_kind);
    if (lower == "buffer") return "OpKind::Buffer";
    if (lower == "shader") return "OpKind::Shader";
    if (lower == "draw")   return "OpKind::Draw";
    return "OpKind::Custom";
}

const char* BscxKindEnumLiteral(BscxValueKind k) noexcept {
    switch (k) {
        case BscxValueKind::String:  return "ValueKind::String";
        case BscxValueKind::Number:  return "ValueKind::Number";
        case BscxValueKind::Bool:    return "ValueKind::Bool";
        case BscxValueKind::Null:    return "ValueKind::Null";
        case BscxValueKind::Section: return "ValueKind::Section";
        default:                     return "ValueKind::String";
    }
}

// =============================================================================
// 4. Boost IR Üretimi Yardımcıları (.bst için)
// =============================================================================

void EmitIrExpr(const ExprNode& expr, std::ostringstream& os, int indent) {
    auto pad = [&]() {
        for (int i = 0; i < indent; ++i) os << "  ";
    };

    switch (expr.kind) {
        case ExprKind::IntLiteral:
            pad(); os << "CONST i64 " << expr.text << "\n";
            break;
        case ExprKind::FloatLiteral:
            pad(); os << "CONST f64 " << expr.text << "\n";
            break;
        case ExprKind::StringLiteral:
            pad(); os << "CONST str " << expr.text << "\n";
            break;
        case ExprKind::BoolLiteral:
            pad(); os << "CONST bool " << (expr.bool_value ? "true" : "false") << "\n";
            break;
        case ExprKind::Identifier:
            pad(); os << "LOAD " << expr.text << "\n";
            break;
        case ExprKind::MemberAccess: {
            if (expr.text == "boyut" && expr.left != nullptr) {
                EmitIrExpr(*expr.left, os, indent);
                pad(); os << "DICT_COUNT\n";
                break;
            }
            const std::string key = ResolveUiWidgetKey(expr);
            pad(); os << "UI_GET " << key << "\n";
            break;
        }
        case ExprKind::IndexAccess:
            if (expr.left != nullptr) EmitIrExpr(*expr.left, os, indent);
            if (expr.right != nullptr) EmitIrExpr(*expr.right, os, indent);
            pad(); os << "DICT_GET\n";
            break;
        case ExprKind::MethodCall:
            if (expr.left != nullptr) EmitIrExpr(*expr.left, os, indent);
            for (size_t i = 0u; i < expr.arg_count; ++i) {
                EmitIrExpr(*expr.args[i], os, indent);
            }
            pad(); os << "METHOD_CALL " << expr.text << " " << expr.arg_count << "\n";
            break;
        case ExprKind::DictLiteral:
            pad(); os << "DICT_NEW " << expr.dict_entry_count << "\n";
            for (size_t i = 0u; i < expr.dict_entry_count; ++i) {
                if (expr.dict_entries[i].key != nullptr) EmitIrExpr(*expr.dict_entries[i].key, os, indent + 1);
                if (expr.dict_entries[i].value != nullptr) EmitIrExpr(*expr.dict_entries[i].value, os, indent + 1);
                pad(); os << "  DICT_SET\n";
            }
            break;
        case ExprKind::Unary:
            if (expr.left != nullptr) EmitIrExpr(*expr.left, os, indent);
            pad(); os << "UNARY " << OperatorToCpp(expr.op) << "\n";
            break;
        case ExprKind::Postfix:
            if (expr.left != nullptr) EmitIrExpr(*expr.left, os, indent);
            pad(); os << (expr.op == TokenKind::PlusPlus ? "ADD 1" : "SUB 1") << "\n";
            break;
        case ExprKind::Binary:
            if (expr.left != nullptr) EmitIrExpr(*expr.left, os, indent);
            if (expr.right != nullptr) EmitIrExpr(*expr.right, os, indent);
            pad();
            switch (expr.op) {
                case TokenKind::Plus:         os << "ADD\n"; break;
                case TokenKind::Minus:        os << "SUB\n"; break;
                case TokenKind::Star:         os << "MUL\n"; break;
                case TokenKind::Slash:        os << "DIV\n"; break;
                case TokenKind::Percent:      os << "MOD\n"; break;
                case TokenKind::Equal:        os << "CMP ==\n"; break;
                case TokenKind::NotEqual:     os << "CMP !=\n"; break;
                case TokenKind::Less:         os << "CMP <\n"; break;
                case TokenKind::LessEqual:    os << "CMP <=\n"; break;
                case TokenKind::Greater:      os << "CMP >\n"; break;
                case TokenKind::GreaterEqual: os << "CMP >=\n"; break;
                case TokenKind::AndAnd:       os << "CMP &&\n"; break;
                case TokenKind::OrOr:         os << "CMP ||\n"; break;
                default:                      os << "OP " << OperatorToCpp(expr.op) << "\n"; break;
            }
            break;
        case ExprKind::Assign:
            if (expr.right != nullptr) EmitIrExpr(*expr.right, os, indent);
            if (expr.left != nullptr && expr.left->kind == ExprKind::IndexAccess) {
                if (expr.left->left != nullptr) EmitIrExpr(*expr.left->left, os, indent);
                if (expr.left->right != nullptr) EmitIrExpr(*expr.left->right, os, indent);
                pad(); os << "DICT_SET\n";
            } else if (expr.left != nullptr && expr.left->kind == ExprKind::MemberAccess) {
                const std::string key = ResolveUiWidgetKey(*expr.left);
                pad(); os << "UI_NODE SET " << key << "\n";
            } else if (expr.left != nullptr) {
                if (expr.op == TokenKind::PlusAssign) { pad(); os << "ADD\n"; }
                else if (expr.op == TokenKind::MinusAssign) { pad(); os << "SUB\n"; }
                else if (expr.op == TokenKind::StarAssign) { pad(); os << "MUL\n"; }
                pad(); os << "VAR STORE " << expr.left->text << "\n";
            }
            break;
        case ExprKind::Call:
            for (size_t i = 0u; i < expr.arg_count; ++i) {
                EmitIrExpr(*expr.args[i], os, indent);
            }
            pad(); os << "CALL " << expr.text << " " << expr.arg_count << "\n";
            break;
    }
}

void EmitIrStmt(const StmtNode& stmt, std::ostringstream& os, int indent, uint32_t& label_counter) {
    auto pad = [&]() {
        for (int i = 0; i < indent; ++i) os << "  ";
    };

    switch (stmt.kind) {
        case StmtKind::Block:
            for (size_t i = 0u; i < stmt.statement_count; ++i) {
                EmitIrStmt(*stmt.statements[i], os, indent, label_counter);
            }
            break;

        case StmtKind::VarDecl:
            if (stmt.init_expr != nullptr) {
                EmitIrExpr(*stmt.init_expr, os, indent);
            }
            pad();
            os << (stmt.is_const ? "CONST " : "VAR ")
               << stmt.var_name << " " << BstTypeToIrName(stmt.var_type) << "\n";
            break;

        case StmtKind::ExprStmt:
            if (stmt.expr != nullptr) {
                EmitIrExpr(*stmt.expr, os, indent);
            }
            break;

        case StmtKind::If: {
            const uint32_t lbl = label_counter++;
            if (stmt.expr != nullptr) {
                EmitIrExpr(*stmt.expr, os, indent);
            }
            pad(); os << "JMP_FALSE L_ELSE_" << lbl << "\n";
            if (stmt.then_branch != nullptr) {
                EmitIrStmt(*stmt.then_branch, os, indent + 1, label_counter);
            }
            pad(); os << "JMP L_ENDIF_" << lbl << "\n";
            pad(); os << "LABEL L_ELSE_" << lbl << "\n";
            if (stmt.else_branch != nullptr) {
                EmitIrStmt(*stmt.else_branch, os, indent + 1, label_counter);
            }
            pad(); os << "LABEL L_ENDIF_" << lbl << "\n";
            break;
        }

        case StmtKind::While: {
            const uint32_t lbl = label_counter++;
            pad(); os << "LABEL L_LOOP_" << lbl << "\n";
            if (stmt.expr != nullptr) {
                EmitIrExpr(*stmt.expr, os, indent);
            }
            pad(); os << "JMP_FALSE L_ENDLOOP_" << lbl << "\n";
            if (stmt.loop_body != nullptr) {
                EmitIrStmt(*stmt.loop_body, os, indent + 1, label_counter);
            }
            pad(); os << "JMP L_LOOP_" << lbl << "\n";
            pad(); os << "LABEL L_ENDLOOP_" << lbl << "\n";
            break;
        }

        case StmtKind::For: {
            const uint32_t lbl = label_counter++;
            if (stmt.for_init != nullptr) {
                EmitIrStmt(*stmt.for_init, os, indent, label_counter);
            }
            pad(); os << "LABEL L_FOR_" << lbl << "\n";
            if (stmt.for_cond != nullptr) {
                EmitIrExpr(*stmt.for_cond, os, indent);
                pad(); os << "JMP_FALSE L_ENDFOR_" << lbl << "\n";
            }
            if (stmt.loop_body != nullptr) {
                EmitIrStmt(*stmt.loop_body, os, indent + 1, label_counter);
            }
            if (stmt.for_step != nullptr) {
                EmitIrExpr(*stmt.for_step, os, indent + 1);
            }
            pad(); os << "JMP L_FOR_" << lbl << "\n";
            pad(); os << "LABEL L_ENDFOR_" << lbl << "\n";
            break;
        }

        case StmtKind::RepeatRange: {
            const uint32_t lbl = label_counter++;
            if (stmt.expr != nullptr) {
                EmitIrExpr(*stmt.expr, os, indent);
            }
            pad(); os << "VAR " << stmt.var_name << " int\n";
            pad(); os << "LABEL L_REP_" << lbl << "\n";
            if (stmt.for_cond != nullptr) {
                EmitIrExpr(*stmt.for_cond, os, indent);
            }
            pad(); os << "CMP <=\n";
            pad(); os << "JMP_FALSE L_ENDREP_" << lbl << "\n";
            if (stmt.loop_body != nullptr) {
                EmitIrStmt(*stmt.loop_body, os, indent + 1, label_counter);
            }
            pad(); os << "ADD 1\n";
            pad(); os << "JMP L_REP_" << lbl << "\n";
            pad(); os << "LABEL L_ENDREP_" << lbl << "\n";
            break;
        }

        case StmtKind::Return:
            if (stmt.expr != nullptr) {
                EmitIrExpr(*stmt.expr, os, indent);
            }
            pad(); os << "RET\n";
            break;

        case StmtKind::Break:
            pad(); os << "JMP BREAK\n";
            break;

        case StmtKind::Continue:
            pad(); os << "JMP CONTINUE\n";
            break;

        case StmtKind::Print:
            for (size_t i = 0u; i < stmt.print_arg_count; ++i) {
                EmitIrExpr(*stmt.print_args[i], os, indent);
            }
            pad(); os << "PRINT " << stmt.print_arg_count << "\n";
            break;

        case StmtKind::OnEvent:
            pad(); os << "EVENT " << stmt.event_widget << " " << stmt.event_name << "\n";
            if (stmt.loop_body != nullptr) {
                EmitIrStmt(*stmt.loop_body, os, indent + 1, label_counter);
            }
            pad(); os << "RET\n";
            pad(); os << "END_EVENT " << stmt.event_widget << " " << stmt.event_name << "\n";
            break;

        case StmtKind::Wait:
            if (stmt.expr != nullptr) {
                EmitIrExpr(*stmt.expr, os, indent);
            }
            pad(); os << "WAIT\n";
            break;

        case StmtKind::Use:
            pad(); os << "USE \"" << stmt.use_path << "\"\n";
            break;

        case StmtKind::ImportPkg:
            pad(); os << "IMPORT_PKG " << stmt.import_pkg_name << "\n";
            break;

        case StmtKind::Animate:
            if (stmt.anim_prop == AnimatePropKind::Pos) {
                if (stmt.anim_x != nullptr) EmitIrExpr(*stmt.anim_x, os, indent);
                if (stmt.anim_y != nullptr) EmitIrExpr(*stmt.anim_y, os, indent);
                if (stmt.anim_duration_ms != nullptr) EmitIrExpr(*stmt.anim_duration_ms, os, indent);
                pad(); os << "ANIMATE " << stmt.anim_widget << " at\n";
            } else if (stmt.anim_prop == AnimatePropKind::Size) {
                if (stmt.anim_x != nullptr) EmitIrExpr(*stmt.anim_x, os, indent);
                if (stmt.anim_y != nullptr) EmitIrExpr(*stmt.anim_y, os, indent);
                if (stmt.anim_duration_ms != nullptr) EmitIrExpr(*stmt.anim_duration_ms, os, indent);
                pad(); os << "ANIMATE " << stmt.anim_widget << " size\n";
            } else {
                if (stmt.anim_duration_ms != nullptr) EmitIrExpr(*stmt.anim_duration_ms, os, indent);
                pad(); os << "ANIMATE " << stmt.anim_widget << " fill " << FormatHex24(stmt.anim_color_rgb) << "\n";
            }
            break;
    }
}

} // namespace

// =============================================================================
// Cpp20Transpiler Gerçekleştirimi
// =============================================================================

bool Cpp20Transpiler::EmitBst(
    const BstProgramAst& program,
    std::string& out_cpp,
    std::string& out_error
) const {
    out_error.clear();

    // 1. Ön geçiş: Dosyadaki tüm `on widget.event` bloklarını deterministik sırayla indeksle.
    std::vector<const StmtNode*> all_events;
    for (size_t i = 0u; i < program.top_statement_count; ++i) {
        CollectOnEventsStmt(program.top_statements[i], all_events);
    }
    for (size_t i = 0u; i < program.function_count; ++i) {
        if (program.functions[i] != nullptr) {
            CollectOnEventsStmt(program.functions[i]->body, all_events);
        }
    }

    std::ostringstream os;
    os << "// Boost v1.0 Transpiler (.bst -> C++20) tarafından otomatik üretilmiştir.\n";
    for (size_t i = 0u; i < program.import_directive_count; ++i) {
        if (program.import_directives[i] != nullptr) {
            os << "// import_pkg " << EscapeCppString(program.import_directives[i]->import_pkg_name) << "\n";
        }
    }
    for (size_t i = 0u; i < program.use_directive_count; ++i) {
        if (program.use_directives[i] != nullptr) {
            os << "// use \"" << EscapeCppString(program.use_directives[i]->use_path) << "\"\n";
        }
    }
    os << "#include <cstddef>\n";
    os << "#include <cstdint>\n";
    os << "#include <string>\n";
    os << "#include <type_traits>\n";
    os << "#include <utility>\n";
    os << "#include \"boost_framework.h\"\n";
    os << "#include \"boost_stdlib.h\"\n\n";

    // _frameworkboost.dll C-ABI fonksiyonlarını RAII ile sarmalayan çalışma zamanı köprüsü.
    os << "namespace boost_rt {\n\n";
    os << "class Str {\n";
    os << "public:\n";
    os << "    Str() noexcept : m_data(boost_str_copy(\"\")) {}\n";
    os << "    Str(const char* text) noexcept : m_data(boost_str_copy(text)) {}\n";
    os << "    Str(const std::string& text) noexcept : m_data(boost_str_copy(text.c_str())) {}\n";
    os << "    Str(const Str& other) noexcept : m_data(boost_str_copy(other.c_str())) {}\n";
    os << "    Str(Str&& other) noexcept : m_data(other.m_data) { other.m_data = nullptr; }\n";
    os << "    ~Str() noexcept { boost_str_free(m_data); }\n";
    os << "    Str& operator=(const Str& other) noexcept {\n";
    os << "        if (this != &other) { boost_str_free(m_data); m_data = boost_str_copy(other.c_str()); }\n";
    os << "        return *this;\n";
    os << "    }\n";
    os << "    Str& operator=(Str&& other) noexcept {\n";
    os << "        if (this != &other) { boost_str_free(m_data); m_data = other.m_data; other.m_data = nullptr; }\n";
    os << "        return *this;\n";
    os << "    }\n";
    os << "    const char* c_str() const noexcept { return m_data != nullptr ? m_data : \"\"; }\n";
    os << "    operator std::string() const { return std::string(c_str()); }\n";
    os << "    size_t length() const noexcept { return boost_str_len(c_str()); }\n";
    os << "    static Str FromInt(int64_t v) noexcept { return Adopt(boost_i64_to_str(v)); }\n";
    os << "    static Str FromFloat(double v) noexcept { return Adopt(boost_f64_to_str(v)); }\n";
    os << "    static Str FromBool(bool v) noexcept { return Adopt(boost_bool_to_str(v ? 1 : 0)); }\n";
    os << "    Str operator+(const Str& rhs) const noexcept { return Adopt(boost_str_concat(c_str(), rhs.c_str())); }\n";
    os << "    Str operator+(const char* rhs) const noexcept { return Adopt(boost_str_concat(c_str(), rhs)); }\n";
    os << "    Str operator+(const std::string& rhs) const noexcept { return Adopt(boost_str_concat(c_str(), rhs.c_str())); }\n";
    os << "    Str operator+(bool rhs) const noexcept { char* t = boost_bool_to_str(rhs ? 1 : 0); Str r = Adopt(boost_str_concat(c_str(), t)); boost_str_free(t); return r; }\n";
    os << "    template <typename T, std::enable_if_t<std::is_integral_v<T> && !std::is_same_v<T, bool>, int> = 0>\n";
    os << "    Str operator+(T rhs) const noexcept { char* t = boost_i64_to_str(static_cast<int64_t>(rhs)); Str r = Adopt(boost_str_concat(c_str(), t)); boost_str_free(t); return r; }\n";
    os << "    Str operator+(double rhs) const noexcept { char* t = boost_f64_to_str(rhs); Str r = Adopt(boost_str_concat(c_str(), t)); boost_str_free(t); return r; }\n";
    os << "    template <typename T> Str& operator+=(const T& rhs) noexcept { *this = (*this + rhs); return *this; }\n";
    os << "    bool operator==(const Str& rhs) const noexcept { return boost_str_eq(c_str(), rhs.c_str()) != 0; }\n";
    os << "    bool operator!=(const Str& rhs) const noexcept { return boost_str_eq(c_str(), rhs.c_str()) == 0; }\n";
    os << "    bool operator==(const char* rhs) const noexcept { return boost_str_eq(c_str(), rhs) != 0; }\n";
    os << "    bool operator!=(const char* rhs) const noexcept { return boost_str_eq(c_str(), rhs) == 0; }\n";
    os << "    bool operator==(const std::string& rhs) const noexcept { return boost_str_eq(c_str(), rhs.c_str()) != 0; }\n";
    os << "    bool operator!=(const std::string& rhs) const noexcept { return boost_str_eq(c_str(), rhs.c_str()) == 0; }\n";
    os << "private:\n";
    os << "    static Str Adopt(char* owned) noexcept { Str s(nullptr, true); s.m_data = owned; return s; }\n";
    os << "    Str(std::nullptr_t, bool) noexcept : m_data(nullptr) {}\n";
    os << "    char* m_data;\n";
    os << "};\n\n";

    // Sol tarafta sabit/sayı bulunan birleştirmeler (ör. 5 + Str(" adet"), "Merhaba " + Str(ad))
    os << "inline Str operator+(const char* lhs, const Str& rhs) noexcept { return Str(lhs) + rhs; }\n";
    os << "inline Str operator+(const std::string& lhs, const Str& rhs) noexcept { return Str(lhs) + rhs; }\n";
    os << "template <typename T, std::enable_if_t<std::is_integral_v<T> && !std::is_same_v<T, bool>, int> = 0>\n";
    os << "inline Str operator+(T lhs, const Str& rhs) noexcept { return Str::FromInt(static_cast<int64_t>(lhs)) + rhs; }\n";
    os << "inline Str operator+(double lhs, const Str& rhs) noexcept { return Str::FromFloat(lhs) + rhs; }\n";
    os << "inline Str operator+(bool lhs, const Str& rhs) noexcept { return Str::FromBool(lhs) + rhs; }\n";
    os << "inline bool operator==(const char* lhs, const Str& rhs) noexcept { return boost_str_eq(lhs, rhs.c_str()) != 0; }\n";
    os << "inline bool operator!=(const char* lhs, const Str& rhs) noexcept { return boost_str_eq(lhs, rhs.c_str()) == 0; }\n\n";

    // C-ABI boost_stdlib / boost_c_core çağrıları için Str/std::string -> const char* geçit yardımcıları
    // Not: SFINAE kısıtı, lvalue/rvalue Str ve std::string nesnelerinin genel T&& şablonuna düşmesini engeller.
    os << "inline const char* c_arg(const Str& value) noexcept { return value.c_str(); }\n";
    os << "inline const char* c_arg(const std::string& value) noexcept { return value.c_str(); }\n";
    os << "template <typename T, std::enable_if_t<!std::is_same_v<std::remove_cvref_t<T>, Str> && !std::is_same_v<std::remove_cvref_t<T>, std::string>, int> = 0>\n";
    os << "inline decltype(auto) c_arg(T&& value) noexcept { return std::forward<T>(value); }\n\n";

    os << "template <typename T>\n";
    os << "inline Str to_str(const T& value) noexcept {\n";
    os << "    using CleanT = std::remove_cvref_t<T>;\n";
    os << "    if constexpr (std::is_same_v<CleanT, Str>) {\n";
    os << "        return value;\n";
    os << "    } else if constexpr (std::is_same_v<CleanT, std::string>) {\n";
    os << "        return Str(value.c_str());\n";
    os << "    } else if constexpr (std::is_same_v<CleanT, const char*> || std::is_same_v<CleanT, char*>) {\n";
    os << "        return Str(value);\n";
    os << "    } else if constexpr (std::is_same_v<CleanT, bool>) {\n";
    os << "        return Str::FromBool(value);\n";
    os << "    } else if constexpr (std::is_integral_v<CleanT>) {\n";
    os << "        return Str::FromInt(static_cast<int64_t>(value));\n";
    os << "    } else if constexpr (std::is_floating_point_v<CleanT>) {\n";
    os << "        return Str::FromFloat(static_cast<double>(value));\n";
    os << "    } else {\n";
    os << "        return Str(\"\");\n";
    os << "    }\n";
    os << "}\n\n";

    os << "inline Str get_ui_text(const char* widget_id) noexcept {\n";
    os << "    char buf[1024]{};\n";
    os << "    if (boost_runtime_get_ui_text(widget_id, buf, sizeof(buf)) == 0) {\n";
    os << "        return Str(buf);\n";
    os << "    }\n";
    os << "    return Str(\"\");\n";
    os << "}\n\n";

    // _frameworkboost.dll C-ABI sözlük (Dictionary / Map) API'sini sıfır sızıntılı RAII ile sarar.
    os << "class Dict {\n";
    os << "public:\n";
    os << "    Dict() noexcept : m_handle(boost_dict_create()) {}\n";
    os << "    Dict(const Dict& other) noexcept : m_handle(boost_dict_create()) {\n";
    os << "        if (m_handle != nullptr && other.m_handle != nullptr) {\n";
    os << "            const size_t n = boost_dict_count(other.m_handle);\n";
    os << "            for (size_t i = 0u; i < n; ++i) {\n";
    os << "                const char* k = boost_dict_key_at(other.m_handle, i);\n";
    os << "                const char* v = (k != nullptr) ? boost_dict_get(other.m_handle, k) : nullptr;\n";
    os << "                if (k != nullptr) { boost_dict_set(m_handle, k, v != nullptr ? v : \"\"); }\n";
    os << "            }\n";
    os << "        }\n";
    os << "    }\n";
    os << "    Dict(Dict&& other) noexcept : m_handle(other.m_handle) { other.m_handle = nullptr; }\n";
    os << "    ~Dict() noexcept { if (m_handle != nullptr) { boost_dict_destroy(m_handle); m_handle = nullptr; } }\n";
    os << "    Dict& operator=(const Dict& other) noexcept {\n";
    os << "        if (this != &other) {\n";
    os << "            if (m_handle != nullptr) { boost_dict_destroy(m_handle); }\n";
    os << "            m_handle = boost_dict_create();\n";
    os << "            if (m_handle != nullptr && other.m_handle != nullptr) {\n";
    os << "                const size_t n = boost_dict_count(other.m_handle);\n";
    os << "                for (size_t i = 0u; i < n; ++i) {\n";
    os << "                    const char* k = boost_dict_key_at(other.m_handle, i);\n";
    os << "                    const char* v = (k != nullptr) ? boost_dict_get(other.m_handle, k) : nullptr;\n";
    os << "                    if (k != nullptr) { boost_dict_set(m_handle, k, v != nullptr ? v : \"\"); }\n";
    os << "                }\n";
    os << "            }\n";
    os << "        }\n";
    os << "        return *this;\n";
    os << "    }\n";
    os << "    Dict& operator=(Dict&& other) noexcept {\n";
    os << "        if (this != &other) {\n";
    os << "            if (m_handle != nullptr) { boost_dict_destroy(m_handle); }\n";
    os << "            m_handle = other.m_handle;\n";
    os << "            other.m_handle = nullptr;\n";
    os << "        }\n";
    os << "        return *this;\n";
    os << "    }\n";
    os << "    static Dict make() noexcept { return Dict(); }\n";
    os << "    template <typename K, typename V>\n";
    os << "    Dict& set(const K& key, const V& val) & noexcept {\n";
    os << "        if (m_handle != nullptr) {\n";
    os << "            const Str ks = to_str(key);\n";
    os << "            const Str vs = to_str(val);\n";
    os << "            boost_dict_set(m_handle, ks.c_str(), vs.c_str());\n";
    os << "        }\n";
    os << "        return *this;\n";
    os << "    }\n";
    os << "    template <typename K, typename V>\n";
    os << "    Dict&& set(const K& key, const V& val) && noexcept {\n";
    os << "        set(key, val);\n";
    os << "        return static_cast<Dict&&>(*this);\n";
    os << "    }\n";
    os << "    template <typename K>\n";
    os << "    Str get(const K& key) const noexcept {\n";
    os << "        if (m_handle == nullptr) { return Str(\"\"); }\n";
    os << "        const Str ks = to_str(key);\n";
    os << "        const char* val = boost_dict_get(m_handle, ks.c_str());\n";
    os << "        return val != nullptr ? Str(val) : Str(\"\");\n";
    os << "    }\n";
    os << "    template <typename K>\n";
    os << "    bool var_mi(const K& key) const noexcept {\n";
    os << "        if (m_handle == nullptr) { return false; }\n";
    os << "        const Str ks = to_str(key);\n";
    os << "        return boost_dict_has(m_handle, ks.c_str()) != 0;\n";
    os << "    }\n";
    os << "    template <typename K>\n";
    os << "    bool sil(const K& key) noexcept {\n";
    os << "        if (m_handle == nullptr) { return false; }\n";
    os << "        const Str ks = to_str(key);\n";
    os << "        return boost_dict_remove(m_handle, ks.c_str()) > 0;\n";
    os << "    }\n";
    os << "    int64_t boyut() const noexcept {\n";
    os << "        return m_handle != nullptr ? static_cast<int64_t>(boost_dict_count(m_handle)) : int64_t{0};\n";
    os << "    }\n";
    os << "    BoostDictHandle raw() const noexcept { return m_handle; }\n";
    os << "private:\n";
    os << "    BoostDictHandle m_handle;\n";
    os << "};\n\n";

    os << "template <typename T>\n";
    os << "inline int64_t prop_boyut(const T& obj) noexcept {\n";
    os << "    using CleanT = std::remove_cvref_t<T>;\n";
    os << "    if constexpr (std::is_same_v<CleanT, Dict>) {\n";
    os << "        return obj.boyut();\n";
    os << "    } else if constexpr (std::is_same_v<CleanT, Str>) {\n";
    os << "        return static_cast<int64_t>(obj.length());\n";
    os << "    } else {\n";
    os << "        return int64_t{0};\n";
    os << "    }\n";
    os << "}\n\n";

    os << "template <typename T>\n";
    os << "inline void print_one(const T& value) noexcept {\n";
    os << "    using CleanT = std::remove_cvref_t<T>;\n";
    os << "    if constexpr (std::is_same_v<CleanT, Str>) {\n";
    os << "        boost_print_str(value.c_str());\n";
    os << "    } else if constexpr (std::is_same_v<CleanT, std::string>) {\n";
    os << "        boost_print_str(value.c_str());\n";
    os << "    } else if constexpr (std::is_same_v<CleanT, Dict>) {\n";
    os << "        boost_print_str(\"{\");\n";
    os << "        const BoostDictHandle h = value.raw();\n";
    os << "        const size_t n = (h != nullptr) ? boost_dict_count(h) : 0u;\n";
    os << "        for (size_t i = 0u; i < n; ++i) {\n";
    os << "            if (i > 0u) { boost_print_str(\", \"); }\n";
    os << "            const char* k = boost_dict_key_at(h, i);\n";
    os << "            const char* v = (k != nullptr) ? boost_dict_get(h, k) : \"\";\n";
    os << "            boost_print_str(\"\\\"\");\n";
    os << "            boost_print_str(k != nullptr ? k : \"\");\n";
    os << "            boost_print_str(\"\\\": \\\"\");\n";
    os << "            boost_print_str(v != nullptr ? v : \"\");\n";
    os << "            boost_print_str(\"\\\"\");\n";
    os << "        }\n";
    os << "        boost_print_str(\"}\");\n";
    os << "    } else if constexpr (std::is_same_v<CleanT, const char*> || std::is_same_v<CleanT, char*>) {\n";
    os << "        boost_print_str(value);\n";
    os << "    } else if constexpr (std::is_same_v<CleanT, bool>) {\n";
    os << "        boost_print_bool(value ? 1 : 0);\n";
    os << "    } else if constexpr (std::is_integral_v<CleanT>) {\n";
    os << "        boost_print_i64(static_cast<int64_t>(value));\n";
    os << "    } else if constexpr (std::is_floating_point_v<CleanT>) {\n";
    os << "        boost_print_f64(static_cast<double>(value));\n";
    os << "    }\n";
    os << "}\n\n";

    os << "inline void print_line() noexcept { boost_println_str(\"\"); }\n\n";
    os << "template <typename First, typename... Rest>\n";
    os << "inline void print_line(const First& first, const Rest&... rest) noexcept {\n";
    os << "    print_one(first);\n";
    os << "    ((boost_print_str(\" \"), print_one(rest)), ...);\n";
    os << "    boost_println_str(\"\");\n";
    os << "}\n\n";
    os << "} // namespace boost_rt\n\n";

    // Konsol derlemelerinde `animate` deyimlerinin kırılmaması için zarif no-op stub'lar;
    // WGUI derlemesinde BOOST_WGUI_RUNTIME tanımlanarak gerçek 60 FPS ease-out motoru bağlanır.
    os << "#ifndef BOOST_WGUI_RUNTIME\n";
    os << "inline void boost_gui_animate_pos(const char*, int32_t, int32_t, int64_t) noexcept {}\n";
    os << "inline void boost_gui_animate_size(const char*, int32_t, int32_t, int64_t) noexcept {}\n";
    os << "inline void boost_gui_animate_fill(const char*, uint32_t, int64_t) noexcept {}\n";
    os << "#endif\n\n";

    // 2. Görevlerden önceki üst düzey global bildirimler
    for (size_t i = 0u; i < program.global_count; ++i) {
        EmitStmt(*program.globals[i], all_events, os, 0);
    }
    if (program.global_count > 0u) {
        os << "\n";
    }

    // 3. Yalnızca açık tipli (şablon olmayan) yardımcı fonksiyonlar için ileri bildirimler
    bool emitted_forward = false;
    for (size_t i = 0u; i < program.function_count; ++i) {
        const FunctionDecl& fn = *program.functions[i];
        if (fn.name == "main" || FunctionNeedsTemplateSyntax(fn)) {
            continue;
        }
        os << BstTypeToCpp(fn.return_type) << " " << fn.name << "(";
        for (size_t p = 0u; p < fn.param_count; ++p) {
            if (p > 0u) os << ", ";
            os << BstTypeToCpp(fn.params[p].type) << " " << fn.params[p].name;
        }
        os << ");\n";
        emitted_forward = true;
    }
    if (emitted_forward) {
        os << "\n";
    }

    // 4. Yardımcı görev / fonksiyon gövdeleri (`main` hariç; C++20 auto parametre desteğiyle)
    const FunctionDecl* explicit_main = nullptr;
    for (size_t i = 0u; i < program.function_count; ++i) {
        const FunctionDecl& fn = *program.functions[i];
        if (fn.name == "main") {
            explicit_main = &fn;
            continue;
        }
        os << BstTypeToCpp(fn.return_type) << " " << fn.name << "(";
        for (size_t p = 0u; p < fn.param_count; ++p) {
            if (p > 0u) os << ", ";
            os << BstTypeToCpp(fn.params[p].type) << " " << fn.params[p].name;
        }
        os << ")\n{\n";
        for (size_t p = 0u; p < fn.param_count; ++p) {
            os << "    (void)" << fn.params[p].name << ";\n";
        }
        if (fn.body != nullptr) {
            if (fn.body->kind == StmtKind::Block) {
                for (size_t s = 0u; s < fn.body->statement_count; ++s) {
                    EmitStmt(*fn.body->statements[s], all_events, os, 1);
                }
            } else {
                EmitStmt(*fn.body, all_events, os, 1);
            }
        }
        os << "}\n\n";
    }

    // 5. Görevlerden sonra tanımlanmış üst düzey global değişkenler (görev çağrılı başlatmalar dahil)
    for (size_t i = 0u; i < program.post_global_count; ++i) {
        EmitStmt(*program.post_globals[i], all_events, os, 0);
    }
    if (program.post_global_count > 0u) {
        os << "\n";
    }

    // 6. GUI olay geri çağırım (callback) fonksiyonları — C-ABI BoostEventCallback uyumlu
    if (!all_events.empty()) {
        os << "extern \"C\" {\n\n";
        for (size_t i = 0u; i < all_events.size(); ++i) {
            const StmtNode& ev = *all_events[i];
            os << "static void __boost_event_" << i << "(void)\n{\n";
            if (ev.loop_body != nullptr) {
                if (ev.loop_body->kind == StmtKind::Block) {
                    for (size_t s = 0u; s < ev.loop_body->statement_count; ++s) {
                        EmitStmt(*ev.loop_body->statements[s], all_events, os, 1);
                    }
                } else {
                    EmitStmt(*ev.loop_body, all_events, os, 1);
                }
            }
            os << "}\n\n";
        }
        os << "} // extern \"C\"\n\n";
    }

    // 7. Giriş noktası: açık `main` veya otomatik betik sarmalayıcı `int main()`
    if (explicit_main != nullptr || program.top_statement_count > 0u ||
        program.global_count > 0u || program.post_global_count > 0u) {
        os << "int main()\n{\n";
        os << "    boost_runtime_init_utf8();\n";

        bool last_was_return = false;

        // Üst düzey çalıştırılabilir deyimler (ve üst düzey `on` olay kayıtları)
        for (size_t i = 0u; i < program.top_statement_count; ++i) {
            EmitStmt(*program.top_statements[i], all_events, os, 1);
            last_was_return = (program.top_statements[i]->kind == StmtKind::Return);
        }

        // Açık `task main()` veya `int main()` gövdesi
        if (explicit_main != nullptr && explicit_main->body != nullptr) {
            if (explicit_main->body->kind == StmtKind::Block) {
                for (size_t s = 0u; s < explicit_main->body->statement_count; ++s) {
                    EmitStmt(*explicit_main->body->statements[s], all_events, os, 1);
                    last_was_return = (explicit_main->body->statements[s]->kind == StmtKind::Return);
                }
            } else {
                EmitStmt(*explicit_main->body, all_events, os, 1);
                last_was_return = (explicit_main->body->kind == StmtKind::Return);
            }
        }

        if (!last_was_return) {
            os << "    return 0;\n";
        }
        os << "}\n";
    }

    out_cpp = os.str();
    return true;
}

bool Cpp20Transpiler::EmitBsd(
    const BsdDocumentAst& doc,
    std::string& out_cpp,
    std::string& out_error
) const {
    out_error.clear();
    std::vector<FlatUiNode> flat_nodes;
    FlattenBsdForest(doc, flat_nodes);

    std::ostringstream os;
    os << "// Boost v1.0 Transpiler (.bsd -> C++20 constexpr UI Şeması) tarafından otomatik üretilmiştir.\n";
    os << "#pragma once\n\n";
    os << "#include <array>\n";
    os << "#include <cstddef>\n";
    os << "#include <cstdint>\n";
    os << "#include <span>\n";
    os << "#include <string_view>\n\n";

    os << "namespace boost::ui_schema {\n\n";
    os << "struct Property {\n";
    os << "    std::string_view key;\n";
    os << "    std::string_view value;\n";
    os << "};\n\n";

    os << "struct StyleRule {\n";
    os << "    std::string_view name;\n";
    os << "    std::span<const Property> properties;\n";
    os << "};\n\n";

    os << "struct LayoutMetrics {\n";
    os << "    int32_t x;\n";
    os << "    int32_t y;\n";
    os << "    int32_t width;\n";
    os << "    int32_t height;\n";
    os << "    uint32_t fill_rgb;\n";
    os << "    uint32_t color_rgb;\n";
    os << "    int32_t radius;\n";
    os << "    int32_t font_size;\n";
    os << "};\n\n";

    os << "struct UiNode {\n";
    os << "    uint32_t id;\n";
    os << "    int32_t parent_id;\n";
    os << "    std::string_view kind;\n";
    os << "    std::string_view name;\n";
    os << "    std::span<const Property> properties;\n";
    os << "    uint32_t first_child;\n";
    os << "    uint32_t child_count;\n";
    os << "    LayoutMetrics metrics;\n";
    os << "};\n\n";

    for (size_t s = 0u; s < doc.style_count; ++s) {
        const BsdStyleBlock& st = *doc.styles[s];
        if (st.property_count == 0u) continue;
        os << "inline constexpr std::array<Property, " << st.property_count << "> kStyleProps_" << s << " = {{\n";
        for (size_t p = 0u; p < st.property_count; ++p) {
            os << "    {\"" << EscapeCppString(st.properties[p].key) << "\", \""
               << EscapeCppString(st.properties[p].value) << "\"}";
            if (p + 1u < st.property_count) os << ",";
            os << "\n";
        }
        os << "}};\n\n";
    }

    for (size_t n = 0u; n < flat_nodes.size(); ++n) {
        const BsdUiNode& node = *flat_nodes[n].ast;
        if (node.property_count == 0u) continue;
        os << "inline constexpr std::array<Property, " << node.property_count << "> kNodeProps_" << n << " = {{\n";
        for (size_t p = 0u; p < node.property_count; ++p) {
            os << "    {\"" << EscapeCppString(node.properties[p].key) << "\", \""
               << EscapeCppString(node.properties[p].value) << "\"}";
            if (p + 1u < node.property_count) os << ",";
            os << "\n";
        }
        os << "}};\n\n";
    }

    if (doc.style_count > 0u) {
        os << "inline constexpr std::array<StyleRule, " << doc.style_count << "> kStyles = {{\n";
        for (size_t s = 0u; s < doc.style_count; ++s) {
            const BsdStyleBlock& st = *doc.styles[s];
            os << "    {\"" << EscapeCppString(st.name) << "\", ";
            if (st.property_count > 0u) {
                os << "std::span<const Property>{kStyleProps_" << s << "}";
            } else {
                os << "std::span<const Property>{}";
            }
            os << "}";
            if (s + 1u < doc.style_count) os << ",";
            os << "\n";
        }
        os << "}};\n\n";
    } else {
        os << "inline constexpr std::array<StyleRule, 0> kStyles{};\n\n";
    }

    if (!flat_nodes.empty()) {
        os << "inline constexpr std::array<UiNode, " << flat_nodes.size() << "> kNodes = {{\n";
        for (size_t n = 0u; n < flat_nodes.size(); ++n) {
            const FlatUiNode& fn = flat_nodes[n];
            const BsdUiNode& ast = *fn.ast;
            const ParsedUiMetrics m = ExtractUiMetrics(ast);
            os << "    {" << fn.id << "u, " << fn.parent_id << ", \""
               << EscapeCppString(ast.kind) << "\", \""
               << EscapeCppString(ast.name) << "\", ";
            if (ast.property_count > 0u) {
                os << "std::span<const Property>{kNodeProps_" << n << "}";
            } else {
                os << "std::span<const Property>{}";
            }
            os << ", " << fn.first_child << "u, " << fn.child_count << "u, "
               << "LayoutMetrics{" << m.x << ", " << m.y << ", " << m.width << ", " << m.height
               << ", " << FormatHex24(m.fill_rgb) << ", " << FormatHex24(m.color_rgb)
               << ", " << m.radius << ", " << m.font_size << "}}";
            if (n + 1u < flat_nodes.size()) os << ",";
            os << "\n";
        }
        os << "}};\n\n";
    } else {
        os << "inline constexpr std::array<UiNode, 0> kNodes{};\n\n";
    }

    os << "struct NodeTree {\n";
    os << "    static constexpr std::span<const StyleRule> Styles() noexcept { return kStyles; }\n";
    os << "    static constexpr std::span<const UiNode> Nodes() noexcept { return kNodes; }\n\n";
    os << "    static constexpr const StyleRule* FindStyle(std::string_view name) noexcept {\n";
    os << "        for (const auto& s : kStyles) {\n";
    os << "            if (s.name == name) return &s;\n";
    os << "        }\n";
    os << "        return nullptr;\n";
    os << "    }\n\n";
    os << "    static constexpr const UiNode* FindNode(std::string_view name) noexcept {\n";
    os << "        for (const auto& n : kNodes) {\n";
    os << "            if (n.name == name) return &n;\n";
    os << "        }\n";
    os << "        return nullptr;\n";
    os << "    }\n\n";
    os << "    static constexpr std::string_view FindProperty(const UiNode& node, std::string_view key) noexcept {\n";
    os << "        for (const auto& p : node.properties) {\n";
    os << "            if (p.key == key) return p.value;\n";
    os << "        }\n";
    os << "        return {};\n";
    os << "    }\n\n";
    os << "    static constexpr std::span<const UiNode> ChildrenOf(const UiNode& node) noexcept {\n";
    os << "        if (node.child_count == 0u || node.first_child + node.child_count > kNodes.size()) {\n";
    os << "            return {};\n";
    os << "        }\n";
    os << "        return std::span<const UiNode>{kNodes}.subspan(node.first_child, node.child_count);\n";
    os << "    }\n";
    os << "};\n\n";
    os << "} // namespace boost::ui_schema\n";

    out_cpp = os.str();
    return true;
}

bool Cpp20Transpiler::EmitBsa(
    const BsaProgramAst& prog,
    std::string& out_cpp,
    std::string& out_error
) const {
    out_error.clear();
    std::ostringstream os;

    os << "// Boost v1.0 Transpiler (.bsa -> C++20 constexpr Düşük Seviye Komut Tablosu) tarafından otomatik üretilmiştir.\n";
    os << "#pragma once\n\n";
    os << "#include <array>\n";
    os << "#include <cstddef>\n";
    os << "#include <cstdint>\n";
    os << "#include <span>\n";
    os << "#include <string_view>\n\n";

    os << "namespace boost::bsa_ops {\n\n";
    os << "enum class OpKind : uint8_t {\n";
    os << "    Buffer = 0,\n";
    os << "    Shader = 1,\n";
    os << "    Draw = 2,\n";
    os << "    Custom = 3\n";
    os << "};\n\n";

    os << "struct Param {\n";
    os << "    std::string_view key;\n";
    os << "    std::string_view value;\n";
    os << "};\n\n";

    os << "struct DrawMetrics {\n";
    os << "    int32_t x;\n";
    os << "    int32_t y;\n";
    os << "    int32_t width;\n";
    os << "    int32_t height;\n";
    os << "    uint32_t color_argb;\n";
    os << "};\n\n";

    os << "struct Command {\n";
    os << "    uint32_t index;\n";
    os << "    OpKind kind;\n";
    os << "    std::string_view op_name;\n";
    os << "    std::string_view name;\n";
    os << "    std::span<const Param> params;\n";
    os << "    DrawMetrics metrics;\n";
    os << "};\n\n";

    for (size_t i = 0u; i < prog.command_count; ++i) {
        const BsaCommand& cmd = *prog.commands[i];
        if (cmd.param_count == 0u) continue;
        os << "inline constexpr std::array<Param, " << cmd.param_count << "> kCmdParams_" << i << " = {{\n";
        for (size_t p = 0u; p < cmd.param_count; ++p) {
            os << "    {\"" << EscapeCppString(cmd.params[p].key) << "\", \""
               << EscapeCppString(cmd.params[p].value) << "\"}";
            if (p + 1u < cmd.param_count) os << ",";
            os << "\n";
        }
        os << "}};\n\n";
    }

    if (prog.command_count > 0u) {
        os << "inline constexpr std::array<Command, " << prog.command_count << "> kCommands = {{\n";
        for (size_t i = 0u; i < prog.command_count; ++i) {
            const BsaCommand& cmd = *prog.commands[i];
            const ParsedBsaMetrics m = ExtractBsaMetrics(cmd);
            os << "    {" << static_cast<uint32_t>(i) << "u, "
               << BsaKindEnumLiteral(cmd.op_kind) << ", \""
               << EscapeCppString(cmd.op_kind) << "\", \""
               << EscapeCppString(cmd.name) << "\", ";
            if (cmd.param_count > 0u) {
                os << "std::span<const Param>{kCmdParams_" << i << "}";
            } else {
                os << "std::span<const Param>{}";
            }
            os << ", DrawMetrics{" << m.x << ", " << m.y << ", " << m.width << ", " << m.height
               << ", " << FormatHex32(m.color_argb) << "}}";
            if (i + 1u < prog.command_count) os << ",";
            os << "\n";
        }
        os << "}};\n\n";
    } else {
        os << "inline constexpr std::array<Command, 0> kCommands{};\n\n";
    }

    os << "struct CommandTable {\n";
    os << "    static constexpr std::span<const Command> Commands() noexcept { return kCommands; }\n\n";
    os << "    static constexpr const Command* FindByName(std::string_view name) noexcept {\n";
    os << "        for (const auto& c : kCommands) {\n";
    os << "            if (c.name == name) return &c;\n";
    os << "        }\n";
    os << "        return nullptr;\n";
    os << "    }\n\n";
    os << "    static constexpr std::string_view FindParam(const Command& cmd, std::string_view key) noexcept {\n";
    os << "        for (const auto& p : cmd.params) {\n";
    os << "            if (p.key == key) return p.value;\n";
    os << "        }\n";
    os << "        return {};\n";
    os << "    }\n\n";
    os << "    static constexpr size_t CountByKind(OpKind kind) noexcept {\n";
    os << "        size_t n = 0u;\n";
    os << "        for (const auto& c : kCommands) {\n";
    os << "            if (c.kind == kind) ++n;\n";
    os << "        }\n";
    os << "        return n;\n";
    os << "    }\n";
    os << "};\n\n";
    os << "} // namespace boost::bsa_ops\n";

    out_cpp = os.str();
    return true;
}

bool Cpp20Transpiler::EmitBscx(
    const BscxDocumentAst& doc,
    std::string& out_cpp,
    std::string& out_error
) const {
    out_error.clear();
    std::ostringstream os;

    os << "// Boost v1.0 Transpiler (.bscx -> C++20 constexpr Manifest) tarafından otomatik üretilmiştir.\n";
    os << "#pragma once\n\n";
    os << "#include <array>\n";
    os << "#include <cstddef>\n";
    os << "#include <cstdint>\n";
    os << "#include <span>\n";
    os << "#include <string_view>\n\n";

    os << "namespace boost::manifest {\n\n";
    os << "enum class ValueKind : uint8_t {\n";
    os << "    String = 0,\n";
    os << "    Number = 1,\n";
    os << "    Bool = 2,\n";
    os << "    Null = 3,\n";
    os << "    Section = 4\n";
    os << "};\n\n";

    os << "struct Entry {\n";
    os << "    std::string_view key;\n";
    os << "    std::string_view value;\n";
    os << "    ValueKind kind;\n";
    os << "};\n\n";

    os << "inline constexpr std::string_view kFormat = \""
       << (doc.format == BscxFormat::Json ? "json" : "xml") << "\";\n";
    os << "inline constexpr std::string_view kRootName = \""
       << EscapeCppString(doc.root_name) << "\";\n\n";

    if (doc.entry_count > 0u) {
        os << "inline constexpr std::array<Entry, " << doc.entry_count << "> kEntries = {{\n";
        for (size_t i = 0u; i < doc.entry_count; ++i) {
            const BscxEntry& e = doc.entries[i];
            os << "    {\"" << EscapeCppString(e.key) << "\", \""
               << EscapeCppString(e.value) << "\", "
               << BscxKindEnumLiteral(e.value_kind) << "}";
            if (i + 1u < doc.entry_count) os << ",";
            os << "\n";
        }
        os << "}};\n\n";
    } else {
        os << "inline constexpr std::array<Entry, 0> kEntries{};\n\n";
    }

    os << "struct ManifestTable {\n";
    os << "    static constexpr std::span<const Entry> Entries() noexcept { return kEntries; }\n\n";
    os << "    static constexpr const Entry* Find(std::string_view key) noexcept {\n";
    os << "        for (const auto& e : kEntries) {\n";
    os << "            if (e.key == key) return &e;\n";
    os << "        }\n";
    os << "        return nullptr;\n";
    os << "    }\n\n";
    os << "    static constexpr std::string_view GetOr(std::string_view key, std::string_view fallback) noexcept {\n";
    os << "        const Entry* e = Find(key);\n";
    os << "        return (e != nullptr) ? e->value : fallback;\n";
    os << "    }\n\n";
    os << "    static constexpr bool GetBool(std::string_view key, bool fallback) noexcept {\n";
    os << "        const Entry* e = Find(key);\n";
    os << "        if (e == nullptr) return fallback;\n";
    os << "        if (e->value == \"true\" || e->value == \"1\") return true;\n";
    os << "        if (e->value == \"false\" || e->value == \"0\") return false;\n";
    os << "        return fallback;\n";
    os << "    }\n";
    os << "};\n\n";
    os << "} // namespace boost::manifest\n";

    out_cpp = os.str();
    return true;
}

// =============================================================================
// IrEmitter Gerçekleştirimi (BCFMLZU Ara Temsil Üreticisi)
// =============================================================================

bool IrEmitter::EmitBstIr(
    const BstProgramAst& program,
    std::string& out_ir,
    std::string& out_error
) const {
    out_error.clear();
    std::ostringstream os;
    uint32_t label_counter = 0u;

    os << "BOOST_IR 1.0\n";
    os << "SOURCE_TYPE bst\n";

    for (size_t i = 0u; i < program.import_directive_count; ++i) {
        if (program.import_directives[i] != nullptr) {
            EmitIrStmt(*program.import_directives[i], os, 0, label_counter);
        }
    }

    for (size_t i = 0u; i < program.use_directive_count; ++i) {
        if (program.use_directives[i] != nullptr) {
            EmitIrStmt(*program.use_directives[i], os, 0, label_counter);
        }
    }

    for (size_t i = 0u; i < program.global_count; ++i) {
        EmitIrStmt(*program.globals[i], os, 0, label_counter);
    }

    for (size_t i = 0u; i < program.function_count; ++i) {
        const FunctionDecl& fn = *program.functions[i];
        os << "FUNC " << fn.name << " " << fn.param_count << "\n";
        for (size_t p = 0u; p < fn.param_count; ++p) {
            os << "  VAR " << fn.params[p].name << " " << BstTypeToIrName(fn.params[p].type) << "\n";
        }
        if (fn.body != nullptr) {
            EmitIrStmt(*fn.body, os, 1, label_counter);
        }
        os << "  RET\n";
        os << "END_FUNC " << fn.name << "\n";
    }

    for (size_t i = 0u; i < program.post_global_count; ++i) {
        EmitIrStmt(*program.post_globals[i], os, 0, label_counter);
    }

    if (program.top_statement_count > 0u) {
        os << "FUNC __entry 0\n";
        for (size_t i = 0u; i < program.top_statement_count; ++i) {
            EmitIrStmt(*program.top_statements[i], os, 1, label_counter);
        }
        os << "  RET\n";
        os << "END_FUNC __entry\n";
    }

    out_ir = os.str();
    return true;
}

bool IrEmitter::EmitBsdIr(
    const BsdDocumentAst& doc,
    std::string& out_ir,
    std::string& out_error
) const {
    out_error.clear();
    std::vector<FlatUiNode> flat_nodes;
    FlattenBsdForest(doc, flat_nodes);

    std::ostringstream os;
    os << "BOOST_IR 1.0\n";
    os << "SOURCE_TYPE bsd\n";

    for (size_t s = 0u; s < doc.style_count; ++s) {
        const BsdStyleBlock& st = *doc.styles[s];
        os << "CONST STYLE " << st.name << "\n";
        for (size_t p = 0u; p < st.property_count; ++p) {
            os << "  PROP " << st.properties[p].key << " " << st.properties[p].value << "\n";
        }
    }

    for (size_t n = 0u; n < flat_nodes.size(); ++n) {
        const FlatUiNode& fn = flat_nodes[n];
        const BsdUiNode& node = *fn.ast;
        os << "UI_NODE " << node.kind << " " << node.name << " " << fn.parent_id << "\n";
        for (size_t p = 0u; p < node.property_count; ++p) {
            os << "  PROP " << node.properties[p].key << " " << node.properties[p].value << "\n";
        }
    }

    out_ir = os.str();
    return true;
}

bool IrEmitter::EmitBsaIr(
    const BsaProgramAst& prog,
    std::string& out_ir,
    std::string& out_error
) const {
    out_error.clear();
    std::ostringstream os;
    os << "BOOST_IR 1.0\n";
    os << "SOURCE_TYPE bsa\n";

    for (size_t i = 0u; i < prog.command_count; ++i) {
        const BsaCommand& cmd = *prog.commands[i];
        os << "DRAW_OP " << cmd.op_kind << " " << cmd.name << "\n";
        for (size_t p = 0u; p < cmd.param_count; ++p) {
            os << "  CONST " << cmd.params[p].key << " " << cmd.params[p].value << "\n";
        }
    }

    out_ir = os.str();
    return true;
}

bool IrEmitter::EmitBscxIr(
    const BscxDocumentAst& doc,
    std::string& out_ir,
    std::string& out_error
) const {
    out_error.clear();
    std::ostringstream os;
    os << "BOOST_IR 1.0\n";
    os << "SOURCE_TYPE bscx\n";
    os << "CONST FORMAT " << (doc.format == BscxFormat::Json ? "json" : "xml") << "\n";
    os << "CONST ROOT " << doc.root_name << "\n";

    for (size_t i = 0u; i < doc.entry_count; ++i) {
        const BscxEntry& e = doc.entries[i];
        os << "CONST " << e.key << " " << e.value << "\n";
    }

    out_ir = os.str();
    return true;
}

} // namespace boost::compiler
