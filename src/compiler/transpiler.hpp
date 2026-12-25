/**
 * @file    transpiler.hpp
 * @module  Boost.Compiler.Transpiler
 * @purpose Arena belleğindeki .bst, .bsd, .bsa ve .bscx AST ağaçlarını uyarı-sıfır
 *          C++20 kaynak koduna ve BCFMLZU motorunun tükettiği yapısal Boost IR
 *          ara temsiline dönüştüren üretici arayüzlerini tanımlar.
 *          Bağımlılıklar: ast.hpp, <string>.
 */
#pragma once

#include "ast.hpp"

#include <string>

namespace boost::compiler {

/**
 * @brief  .bst, .bsd, .bsa ve .bscx AST düğümlerinden standart C++20 kodu üreten dönüştürücü.
 * @note   Tamamen durumsuz (stateless) ve iş parçacığı güvenlidir (thread-safe).
 */
class Cpp20Transpiler {
public:
    /**
     * @brief  .bst program AST'sini _frameworkboost.dll bağlantılı tam C++20 programına çevirir.
     */
    bool EmitBst(const BstProgramAst& program, std::string& out_cpp, std::string& out_error) const;

    /**
     * @brief  .bsd belge AST'sini boost::ui_schema (constexpr struct + NodeTree) başlığına çevirir.
     */
    bool EmitBsd(const BsdDocumentAst& doc, std::string& out_cpp, std::string& out_error) const;

    /**
     * @brief  .bsa program AST'sini boost::bsa_ops (constexpr düşük seviye komut tablosu) başlığına çevirir.
     */
    bool EmitBsa(const BsaProgramAst& prog, std::string& out_cpp, std::string& out_error) const;

    /**
     * @brief  .bscx manifest AST'sini boost::manifest (constexpr sabit yapılandırma) başlığına çevirir.
     */
    bool EmitBscx(const BscxDocumentAst& doc, std::string& out_cpp, std::string& out_error) const;
};

/**
 * @brief  BCFMLZU paketleme ve analiz motorunun doğrudan tükettiği yapısal Boost IR
 *         (FUNC, VAR, CONST, PRINT, ADD, SUB, MUL, CMP, JMP, RET, EVENT, UI_NODE, DRAW_OP)
 *         metnini üreten ara temsil (Intermediate Representation) üreticisi.
 * @note   Tamamen durumsuz (stateless) ve iş parçacığı güvenlidir (thread-safe).
 */
class IrEmitter {
public:
    bool EmitBstIr(const BstProgramAst& program, std::string& out_ir, std::string& out_error) const;
    bool EmitBsdIr(const BsdDocumentAst& doc, std::string& out_ir, std::string& out_error) const;
    bool EmitBsaIr(const BsaProgramAst& prog, std::string& out_ir, std::string& out_error) const;
    bool EmitBscxIr(const BscxDocumentAst& doc, std::string& out_ir, std::string& out_error) const;
};

} // namespace boost::compiler
