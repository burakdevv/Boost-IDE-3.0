/**
 * @file    lang_vm.cpp
 * @module  Boost.Core.LangVM
 * @purpose Lua mantığında (local, function..end, if..then..end, while..do..end,
 *          for i = a, b do..end, print, .., require) + Boost 6.0 (make/lock,
 *          task..{}, show, assert, "{expr}", **, ?:) betik motorunu uygular.
 *          Yerleşik WinHTTP (http_get/http_post), dosya G/Ç ve kendi kendini
 *          derleme (boost_compile/boost_verify) kancalarını içerir.
 */

#include "core/lang_vm.hpp"
#include "core/crypto.hpp"
#include "core/emitters.hpp"
#include "core/http_client.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <unordered_map>
#include <variant>
#include <vector>

namespace boost_core {

namespace {

struct Value;
using ListPtr = std::shared_ptr<std::vector<Value>>;

struct Value {
  enum class Kind { Nil, Bool, Int, Float, Str, List };
  Kind kind = Kind::Nil;
  bool bval = false;
  int64_t ival = 0;
  double fval = 0.0;
  std::string sval;
  ListPtr lval;

  static Value Nil() { return Value{}; }
  static Value Bool(bool b) { Value v; v.kind = Kind::Bool; v.bval = b; return v; }
  static Value Int(int64_t i) { Value v; v.kind = Kind::Int; v.ival = i; return v; }
  static Value Float(double f) { Value v; v.kind = Kind::Float; v.fval = f; return v; }
  static Value Str(std::string s) { Value v; v.kind = Kind::Str; v.sval = std::move(s); return v; }
  static Value List(std::vector<Value> items = {}) {
    Value v;
    v.kind = Kind::List;
    v.lval = std::make_shared<std::vector<Value>>(std::move(items));
    return v;
  }

  bool AsBool() const {
    switch (kind) {
      case Kind::Nil:   return false;
      case Kind::Bool:  return bval;
      case Kind::Int:   return ival != 0;
      case Kind::Float: return fval != 0.0;
      case Kind::Str:   return !sval.empty();
      case Kind::List:  return lval && !lval->empty();
    }
    return false;
  }

  int64_t AsInt() const {
    if (kind == Kind::Int) { return ival; }
    if (kind == Kind::Float) { return static_cast<int64_t>(fval); }
    if (kind == Kind::Bool) { return bval ? 1 : 0; }
    if (kind == Kind::Str) { return std::strtoll(sval.c_str(), nullptr, 10); }
    return 0;
  }

  double AsDouble() const {
    if (kind == Kind::Float) { return fval; }
    if (kind == Kind::Int) { return static_cast<double>(ival); }
    if (kind == Kind::Bool) { return bval ? 1.0 : 0.0; }
    if (kind == Kind::Str) { return std::strtod(sval.c_str(), nullptr); }
    return 0.0;
  }

  std::string ToString() const {
    switch (kind) {
      case Kind::Nil:   return "nil";
      case Kind::Bool:  return bval ? "true" : "false";
      case Kind::Int:   return std::to_string(ival);
      case Kind::Float: {
        std::ostringstream oss;
        oss << fval;
        return oss.str();
      }
      case Kind::Str:   return sval;
      case Kind::List: {
        std::ostringstream oss;
        oss << "[";
        if (lval) {
          for (size_t i = 0; i < lval->size(); ++i) {
            if (i > 0) { oss << ", "; }
            oss << (*lval)[i].ToString();
          }
        }
        oss << "]";
        return oss.str();
      }
    }
    return {};
  }
};

enum class TokKind {
  End, Eol, Ident, Int, Float, Str,
  Plus, Minus, Star, Slash, Percent, Pow, Concat,
  Assign, PlusEq, MinusEq, StarEq, SlashEq,
  Eq, Neq, Lt, Le, Gt, Ge,
  Question, Colon, Comma, Semicolon, Dot, Range,
  LParen, RParen, LBrace, RBrace, LBracket, RBracket, Bang
};

struct Token {
  TokKind kind = TokKind::End;
  std::string text;
  int line = 1;
};

/// @brief Lua (`--`) ve Boost (`//`) yorumlarını destekleyen sözcük çözümleyici (lexer).
std::vector<Token> Tokenize(const std::string& src) {
  std::vector<Token> out;
  size_t i = 0;
  int line = 1;
  while (i < src.size()) {
    const char c = src[i];
    if (c == '\r') { ++i; continue; }
    if (c == '\n') { out.push_back({TokKind::Eol, "\n", line++}); ++i; continue; }
    if (std::isspace(static_cast<unsigned char>(c))) { ++i; continue; }

    // Tek satır yorumlar: // (Boost) veya -- (Lua)
    if ((c == '/' && i + 1 < src.size() && src[i + 1] == '/') ||
        (c == '-' && i + 1 < src.size() && src[i + 1] == '-')) {
      while (i < src.size() && src[i] != '\n') { ++i; }
      continue;
    }

    // Metin sabiti ("..." veya '...')
    if (c == '"' || c == '\'') {
      const char quote = c;
      ++i;
      std::string s;
      while (i < src.size() && src[i] != quote) {
        if (src[i] == '\\' && i + 1 < src.size()) {
          ++i;
          switch (src[i]) {
            case 'n':  s.push_back('\n'); break;
            case 'r':  s.push_back('\r'); break;
            case 't':  s.push_back('\t'); break;
            case '\\': s.push_back('\\'); break;
            case '"':  s.push_back('"');  break;
            case '\'': s.push_back('\''); break;
            default:   s.push_back(src[i]); break;
          }
        } else {
          if (src[i] == '\n') { ++line; }
          s.push_back(src[i]);
        }
        ++i;
      }
      if (i < src.size()) { ++i; }
      out.push_back({TokKind::Str, std::move(s), line});
      continue;
    }

    // Sayılar (tam sayı veya ondalık)
    if (std::isdigit(static_cast<unsigned char>(c))) {
      size_t start = i;
      bool is_float = false;
      while (i < src.size() && std::isdigit(static_cast<unsigned char>(src[i]))) { ++i; }
      if (i + 1 < src.size() && src[i] == '.' && std::isdigit(static_cast<unsigned char>(src[i + 1]))) {
        is_float = true;
        ++i;
        while (i < src.size() && std::isdigit(static_cast<unsigned char>(src[i]))) { ++i; }
      }
      out.push_back({is_float ? TokKind::Float : TokKind::Int, src.substr(start, i - start), line});
      continue;
    }

    // Tanımlayıcılar ve anahtar kelimeler
    if (std::isalpha(static_cast<unsigned char>(c)) || c == '_') {
      size_t start = i;
      while (i < src.size() && (std::isalnum(static_cast<unsigned char>(src[i])) || src[i] == '_')) { ++i; }
      out.push_back({TokKind::Ident, src.substr(start, i - start), line});
      continue;
    }

    // İki karakterli operatörler
    if (i + 1 < src.size()) {
      const char n = src[i + 1];
      if (c == '*' && n == '*') { out.push_back({TokKind::Pow, "**", line}); i += 2; continue; }
      if (c == '.' && n == '.') { out.push_back({TokKind::Concat, "..", line}); i += 2; continue; }
      if (c == '=' && n == '=') { out.push_back({TokKind::Eq, "==", line}); i += 2; continue; }
      if ((c == '!' || c == '~') && n == '=') { out.push_back({TokKind::Neq, "!=", line}); i += 2; continue; }
      if (c == '<' && n == '=') { out.push_back({TokKind::Le, "<=", line}); i += 2; continue; }
      if (c == '>' && n == '=') { out.push_back({TokKind::Ge, ">=", line}); i += 2; continue; }
      if (c == '+' && n == '=') { out.push_back({TokKind::PlusEq, "+=", line}); i += 2; continue; }
      if (c == '-' && n == '=') { out.push_back({TokKind::MinusEq, "-=", line}); i += 2; continue; }
      if (c == '*' && n == '=') { out.push_back({TokKind::StarEq, "*=", line}); i += 2; continue; }
      if (c == '/' && n == '=') { out.push_back({TokKind::SlashEq, "/=", line}); i += 2; continue; }
    }

    switch (c) {
      case '+': out.push_back({TokKind::Plus, "+", line}); break;
      case '-': out.push_back({TokKind::Minus, "-", line}); break;
      case '*': out.push_back({TokKind::Star, "*", line}); break;
      case '/': out.push_back({TokKind::Slash, "/", line}); break;
      case '%': out.push_back({TokKind::Percent, "%", line}); break;
      case '=': out.push_back({TokKind::Assign, "=", line}); break;
      case '<': out.push_back({TokKind::Lt, "<", line}); break;
      case '>': out.push_back({TokKind::Gt, ">", line}); break;
      case '?': out.push_back({TokKind::Question, "?", line}); break;
      case ':': out.push_back({TokKind::Colon, ":", line}); break;
      case ',': out.push_back({TokKind::Comma, ",", line}); break;
      case ';': out.push_back({TokKind::Semicolon, ";", line}); break;
      case '.': out.push_back({TokKind::Dot, ".", line}); break;
      case '(': out.push_back({TokKind::LParen, "(", line}); break;
      case ')': out.push_back({TokKind::RParen, ")", line}); break;
      case '{': out.push_back({TokKind::LBrace, "{", line}); break;
      case '}': out.push_back({TokKind::RBrace, "}", line}); break;
      case '[': out.push_back({TokKind::LBracket, "[", line}); break;
      case ']': out.push_back({TokKind::RBracket, "]", line}); break;
      case '!': out.push_back({TokKind::Bang, "!", line}); break;
      default:  break;
    }
    ++i;
  }
  out.push_back({TokKind::End, "", line});
  return out;
}

struct FunctionDef {
  std::vector<std::string> params;
  std::shared_ptr<const std::vector<Token>> tokens;
  size_t body_start = 0;
  size_t body_end   = 0;
};

struct ReturnSignal { Value val; };

class Interpreter {
public:
  Interpreter(std::shared_ptr<const std::vector<Token>> tokens, std::string packages_dir, std::string base_dir)
      : m_toks(std::move(tokens)), m_packages_dir(std::move(packages_dir)), m_base_dir(std::move(base_dir)) {
    m_scopes.emplace_back();
  }

  void RunRange(size_t start, size_t end) {
    size_t saved_pos = m_pos;
    size_t saved_end = m_end;
    m_pos = start;
    m_end = end;
    try {
      while (m_pos < m_end && Peek().kind != TokKind::End) {
        SkipSeparators();
        if (m_pos >= m_end || Peek().kind == TokKind::End) { break; }
        ExecStatement();
      }
    } catch (...) {
      m_pos = saved_pos;
      m_end = saved_end;
      throw;
    }
    m_pos = saved_pos;
    m_end = saved_end;
  }

  std::string Output() const { return m_out.str(); }

private:
  std::shared_ptr<const std::vector<Token>> m_toks;
  size_t m_pos = 0;
  size_t m_end = 0;
  std::string m_packages_dir;
  std::string m_base_dir;
  std::vector<std::unordered_map<std::string, Value>> m_scopes;
  std::unordered_map<std::string, FunctionDef> m_funcs;
  std::ostringstream m_out;
  int32_t m_last_http_status = 0;
  uint32_t m_steps = 0;

  const Token& Peek(size_t offset = 0) const {
    const size_t idx = m_pos + offset;
    if (idx >= m_end || idx >= m_toks->size()) { return m_toks->back(); }
    return (*m_toks)[idx];
  }

  const Token& Advance() {
    const Token& t = Peek();
    if (m_pos < m_end && m_pos < m_toks->size()) { ++m_pos; }
    return t;
  }

  bool Match(TokKind k) {
    if (Peek().kind == k) { Advance(); return true; }
    return false;
  }

  bool MatchKw(const char* kw) {
    if (Peek().kind == TokKind::Ident && Peek().text == kw) { Advance(); return true; }
    return false;
  }

  bool CheckKw(const char* kw, size_t off = 0) const {
    return Peek(off).kind == TokKind::Ident && Peek(off).text == kw;
  }

  void SkipSeparators() {
    while (Peek().kind == TokKind::Eol || Peek().kind == TokKind::Semicolon) { Advance(); }
  }

  void Expect(TokKind k, const char* msg) {
    if (!Match(k)) {
      throw std::runtime_error(std::string("Satir ") + std::to_string(Peek().line) + ": " + msg);
    }
  }

  Value GetVar(const std::string& name) const {
    for (auto it = m_scopes.rbegin(); it != m_scopes.rend(); ++it) {
      auto f = it->find(name);
      if (f != it->end()) { return f->second; }
    }
    return Value::Nil();
  }

  void SetVar(const std::string& name, Value v, bool force_local) {
    if (force_local) {
      m_scopes.back()[name] = std::move(v);
      return;
    }
    for (auto it = m_scopes.rbegin(); it != m_scopes.rend(); ++it) {
      auto f = it->find(name);
      if (f != it->end()) { f->second = std::move(v); return; }
    }
    m_scopes.back()[name] = std::move(v);
  }

  /// @brief Lua (`... end`) veya Boost (`{ ... }`) bloğunun sınırlarını bulur.
  std::pair<size_t, size_t> ParseBlockBounds(bool brace_mode) {
    if (brace_mode) {
      Expect(TokKind::LBrace, "'{' bekleniyordu");
      const size_t body_start = m_pos;
      int depth = 1;
      while (m_pos < m_end && Peek().kind != TokKind::End && depth > 0) {
        if (Peek().kind == TokKind::LBrace) { ++depth; }
        else if (Peek().kind == TokKind::RBrace) { --depth; if (depth == 0) { break; } }
        Advance();
      }
      const size_t body_end = m_pos;
      Expect(TokKind::RBrace, "'}' bekleniyordu");
      return {body_start, body_end};
    }

    const size_t body_start = m_pos;
    int depth = 1;
    while (m_pos < m_end && Peek().kind != TokKind::End && depth > 0) {
      if (CheckKw("if") || CheckKw("while") || CheckKw("for") || CheckKw("function")) {
        ++depth;
      } else if (CheckKw("end")) {
        --depth;
        if (depth == 0) { break; }
      }
      Advance();
    }
    const size_t body_end = m_pos;
    if (!MatchKw("end")) {
      throw std::runtime_error("Blok kapanisi ('end') eksik.");
    }
    return {body_start, body_end};
  }

  std::string InterpolateString(const std::string& raw) {
    std::string out;
    out.reserve(raw.size());
    for (size_t i = 0; i < raw.size(); ++i) {
      if (raw[i] == '{') {
        const size_t close = raw.find('}', i + 1);
        if (close != std::string::npos) {
          const std::string expr_src = raw.substr(i + 1, close - i - 1);
          bool simple_ident = !expr_src.empty();
          for (char ch : expr_src) {
            if (!(std::isalnum(static_cast<unsigned char>(ch)) || ch == '_')) { simple_ident = false; break; }
          }
          if (simple_ident) {
            out += GetVar(expr_src).ToString();
            i = close;
            continue;
          }
        }
      }
      out.push_back(raw[i]);
    }
    return out;
  }

  void LoadPackageOrFile(const std::string& target) {
    std::vector<std::filesystem::path> candidates;
    if (!m_base_dir.empty()) {
      candidates.push_back(std::filesystem::path(Utf8ToWide(m_base_dir)) / Utf8ToWide(target));
    }
    if (!m_packages_dir.empty()) {
      const auto pkg = std::filesystem::path(Utf8ToWide(m_packages_dir)) / Utf8ToWide(target);
      candidates.push_back(pkg / L"main.bsm");
      candidates.push_back(pkg / L"main.bst");
      candidates.push_back(pkg / L"main.bs");
      candidates.push_back(std::filesystem::path(Utf8ToWide(m_packages_dir)) / Utf8ToWide(target + ".bsm"));
      candidates.push_back(std::filesystem::path(Utf8ToWide(m_packages_dir)) / Utf8ToWide(target + ".bs"));
    }
    candidates.push_back(std::filesystem::path(Utf8ToWide(target)));

    for (const auto& c : candidates) {
      std::string text;
      if (ReadFileText(WideToUtf8(c.wstring()), text)) {
        const BsmSections bsm = SplitBsmSource(text);
        const std::string& logic = bsm.has_logic ? bsm.logic : text;
        auto sub_toks = std::make_shared<std::vector<Token>>(Tokenize(logic));
        Interpreter sub(sub_toks, m_packages_dir, WideToUtf8(c.parent_path().wstring()));
        sub.m_scopes = m_scopes;
        sub.m_funcs  = m_funcs;
        sub.RunRange(0, sub_toks->size());
        m_scopes = std::move(sub.m_scopes);
        m_funcs  = std::move(sub.m_funcs);
        m_out << sub.Output();
        return;
      }
    }
    // std/core.bst yerleşik olduğu için sessiz geçilir; bilinmeyen modülde hata verilir.
    if (target == "std/core.bst") { return; }
    throw std::runtime_error("Modul/paket bulunamadi: " + target);
  }

  void ExecStatement() {
    if (++m_steps > 2000000u) {
      throw std::runtime_error("Maksimum calisma adimi (2M) asildi — sonsuz dongu korumasi.");
    }

    // `!paket_adi` kısa paket içe aktarma sözdizimi
    if (Match(TokKind::Bang)) {
      std::string pkg = Advance().text;
      while (Match(TokKind::Dot)) { pkg += "." + Advance().text; }
      LoadPackageOrFile(pkg);
      return;
    }

    // `import "dosya_veya_paket"`
    if (MatchKw("import")) {
      const Value target = ParseExpr();
      LoadPackageOrFile(target.ToString());
      return;
    }

    // `local` / `make` / `lock` değişken tanımı (isteğe bağlı `: tip`)
    if (MatchKw("local") || MatchKw("make") || MatchKw("lock")) {
      const std::string name = Advance().text;
      if (Match(TokKind::Colon)) { Advance(); } // : int / : str / : bool / : float
      Value val = Value::Nil();
      if (Match(TokKind::Assign)) { val = ParseExpr(); }
      SetVar(name, std::move(val), true);
      return;
    }

    // `show a, b, c` (Boost çıktı komutu)
    if (MatchKw("show")) {
      bool first = true;
      while (Peek().kind != TokKind::Eol && Peek().kind != TokKind::Semicolon &&
             Peek().kind != TokKind::End && Peek().kind != TokKind::RBrace) {
        if (!first) { m_out << " "; }
        first = false;
        m_out << ParseExpr().ToString();
        if (!Match(TokKind::Comma)) { break; }
      }
      m_out << "\n";
      return;
    }

    // `return` veya `give`
    if (MatchKw("return") || MatchKw("give")) {
      Value v = Value::Nil();
      if (Peek().kind != TokKind::Eol && Peek().kind != TokKind::Semicolon &&
          Peek().kind != TokKind::End && Peek().kind != TokKind::RBrace && !CheckKw("end")) {
        v = ParseExpr();
      }
      throw ReturnSignal{std::move(v)};
    }

    // `function name(p1, p2) ... end` veya `task name(p1, p2) { ... }`
    if (MatchKw("function") || MatchKw("task")) {
      const std::string fname = Advance().text;
      Expect(TokKind::LParen, "'(' bekleniyordu");
      std::vector<std::string> params;
      while (Peek().kind != TokKind::RParen && Peek().kind != TokKind::End) {
        params.push_back(Advance().text);
        if (Match(TokKind::Colon)) { Advance(); } // isteğe bağlı parametre tipi
        if (!Match(TokKind::Comma)) { break; }
      }
      Expect(TokKind::RParen, "')' bekleniyordu");
      if (Match(TokKind::Colon)) { Advance(); }
      SkipSeparators();
      const bool brace_mode = (Peek().kind == TokKind::LBrace);
      const auto [bstart, bend] = ParseBlockBounds(brace_mode);
      m_funcs[fname] = FunctionDef{std::move(params), m_toks, bstart, bend};
      return;
    }

    // `if cond then ... else ... end` veya `if cond { ... } else { ... }`
    if (MatchKw("if") || MatchKw("when")) {
      const bool cond = ParseExpr().AsBool();
      const bool has_then = MatchKw("then");
      SkipSeparators();
      const bool brace_mode = (!has_then && Peek().kind == TokKind::LBrace);
      if (brace_mode) {
        const auto [tstart, tend] = ParseBlockBounds(true);
        SkipSeparators();
        size_t estart = 0, eend = 0;
        bool has_else = false;
        if (MatchKw("else") || MatchKw("otherwise")) {
          SkipSeparators();
          auto eb = ParseBlockBounds(true);
          estart = eb.first; eend = eb.second;
          has_else = true;
        }
        if (cond) { RunRange(tstart, tend); }
        else if (has_else) { RunRange(estart, eend); }
      } else {
        // Lua stili: if ... then ... [else ...] end
        size_t tstart = m_pos;
        size_t tend = m_pos;
        size_t estart = 0, eend = 0;
        bool has_else = false;
        int depth = 1;
        while (m_pos < m_end && Peek().kind != TokKind::End && depth > 0) {
          if (CheckKw("if") || CheckKw("while") || CheckKw("for") || CheckKw("function")) { ++depth; }
          else if (CheckKw("else") && depth == 1 && !has_else) {
            tend = m_pos;
            Advance();
            estart = m_pos;
            has_else = true;
            continue;
          } else if (CheckKw("end")) {
            --depth;
            if (depth == 0) { break; }
          }
          Advance();
        }
        if (!has_else) { tend = m_pos; } else { eend = m_pos; }
        if (!MatchKw("end")) { throw std::runtime_error("if blogu 'end' ile kapanmadi."); }
        if (cond) { RunRange(tstart, tend); }
        else if (has_else) { RunRange(estart, eend); }
      }
      return;
    }

    // `while cond do ... end` veya `while cond { ... }`
    if (MatchKw("while")) {
      const size_t cond_pos = m_pos;
      (void)ParseExpr();
      const bool has_do = MatchKw("do");
      SkipSeparators();
      const bool brace_mode = (!has_do && Peek().kind == TokKind::LBrace);
      const auto [bstart, bend] = ParseBlockBounds(brace_mode);
      const size_t after_loop = m_pos;

      while (true) {
        m_pos = cond_pos;
        if (!ParseExpr().AsBool()) { break; }
        RunRange(bstart, bend);
      }
      m_pos = after_loop;
      return;
    }

    // `for i = a, b do ... end` veya `repeat i in a..b { ... }`
    if (MatchKw("for") || MatchKw("repeat")) {
      const std::string var = Advance().text;
      int64_t start_v = 0, end_v = 0;
      bool brace_mode = false;
      if (Match(TokKind::Assign)) {
        start_v = ParseExpr().AsInt();
        Expect(TokKind::Comma, "for dongusunde ',' bekleniyordu");
        end_v = ParseExpr().AsInt();
        const bool has_do = MatchKw("do");
        SkipSeparators();
        brace_mode = (!has_do && Peek().kind == TokKind::LBrace);
      } else if (MatchKw("in")) {
        start_v = ParseExpr().AsInt();
        Expect(TokKind::Concat, "repeat araliginda '..' bekleniyordu");
        end_v = ParseExpr().AsInt();
        SkipSeparators();
        brace_mode = (Peek().kind == TokKind::LBrace);
      }
      const auto [bstart, bend] = ParseBlockBounds(brace_mode);
      const size_t after_loop = m_pos;
      for (int64_t i = start_v; i <= end_v; ++i) {
        SetVar(var, Value::Int(i), false);
        RunRange(bstart, bend);
      }
      m_pos = after_loop;
      return;
    }

    // Değişken ataması (`x = ...`, `x += ...`)
    if (Peek().kind == TokKind::Ident &&
        (Peek(1).kind == TokKind::Assign || Peek(1).kind == TokKind::PlusEq ||
         Peek(1).kind == TokKind::MinusEq || Peek(1).kind == TokKind::StarEq ||
         Peek(1).kind == TokKind::SlashEq)) {
      const std::string name = Advance().text;
      const TokKind op = Advance().kind;
      Value rhs = ParseExpr();
      if (op == TokKind::Assign) {
        SetVar(name, std::move(rhs), false);
      } else {
        Value cur = GetVar(name);
        if (op == TokKind::PlusEq)  { SetVar(name, Value::Int(cur.AsInt() + rhs.AsInt()), false); }
        if (op == TokKind::MinusEq) { SetVar(name, Value::Int(cur.AsInt() - rhs.AsInt()), false); }
        if (op == TokKind::StarEq)  { SetVar(name, Value::Int(cur.AsInt() * rhs.AsInt()), false); }
        if (op == TokKind::SlashEq) {
          const int64_t d = rhs.AsInt();
          if (d == 0) { throw std::runtime_error("Sifira bolme hatasi."); }
          SetVar(name, Value::Int(cur.AsInt() / d), false);
        }
      }
      return;
    }

    (void)ParseExpr();
  }

  Value ParseExpr() { return ParseTernary(); }

  Value ParseTernary() {
    Value v = ParseOr();
    if (Match(TokKind::Question)) {
      Value tval = ParseExpr();
      Expect(TokKind::Colon, "Ternary ifadede ':' bekleniyordu");
      Value fval = ParseExpr();
      return v.AsBool() ? tval : fval;
    }
    return v;
  }

  Value ParseOr() {
    Value left = ParseAnd();
    while (MatchKw("or")) {
      Value right = ParseAnd();
      left = Value::Bool(left.AsBool() || right.AsBool());
    }
    return left;
  }

  Value ParseAnd() {
    Value left = ParseEquality();
    while (MatchKw("and")) {
      Value right = ParseEquality();
      left = Value::Bool(left.AsBool() && right.AsBool());
    }
    return left;
  }

  Value ParseEquality() {
    Value left = ParseComparison();
    while (Peek().kind == TokKind::Eq || Peek().kind == TokKind::Neq) {
      const TokKind op = Advance().kind;
      Value right = ParseComparison();
      bool eq = false;
      if (left.kind == Value::Kind::Str || right.kind == Value::Kind::Str) {
        eq = (left.ToString() == right.ToString());
      } else if (left.kind == Value::Kind::Float || right.kind == Value::Kind::Float) {
        eq = (left.AsDouble() == right.AsDouble());
      } else {
        eq = (left.AsInt() == right.AsInt());
      }
      left = Value::Bool(op == TokKind::Eq ? eq : !eq);
    }
    return left;
  }

  Value ParseComparison() {
    Value left = ParseConcat();
    while (Peek().kind == TokKind::Lt || Peek().kind == TokKind::Le ||
           Peek().kind == TokKind::Gt || Peek().kind == TokKind::Ge) {
      const TokKind op = Advance().kind;
      Value right = ParseConcat();
      const double a = left.AsDouble();
      const double b = right.AsDouble();
      if (op == TokKind::Lt) { left = Value::Bool(a < b); }
      else if (op == TokKind::Le) { left = Value::Bool(a <= b); }
      else if (op == TokKind::Gt) { left = Value::Bool(a > b); }
      else { left = Value::Bool(a >= b); }
    }
    return left;
  }

  Value ParseConcat() {
    Value left = ParseAdditive();
    while (Match(TokKind::Concat)) {
      Value right = ParseAdditive();
      left = Value::Str(left.ToString() + right.ToString());
    }
    return left;
  }

  Value ParseAdditive() {
    Value left = ParseMultiplicative();
    while (Peek().kind == TokKind::Plus || Peek().kind == TokKind::Minus) {
      const TokKind op = Advance().kind;
      Value right = ParseMultiplicative();
      if (op == TokKind::Plus && (left.kind == Value::Kind::Str || right.kind == Value::Kind::Str)) {
        left = Value::Str(left.ToString() + right.ToString());
      } else if (left.kind == Value::Kind::Float || right.kind == Value::Kind::Float) {
        left = Value::Float(op == TokKind::Plus ? left.AsDouble() + right.AsDouble()
                                                : left.AsDouble() - right.AsDouble());
      } else {
        left = Value::Int(op == TokKind::Plus ? left.AsInt() + right.AsInt()
                                              : left.AsInt() - right.AsInt());
      }
    }
    return left;
  }

  Value ParseMultiplicative() {
    Value left = ParsePower();
    while (Peek().kind == TokKind::Star || Peek().kind == TokKind::Slash || Peek().kind == TokKind::Percent) {
      const TokKind op = Advance().kind;
      Value right = ParsePower();
      if (op == TokKind::Star) {
        left = (left.kind == Value::Kind::Float || right.kind == Value::Kind::Float)
                   ? Value::Float(left.AsDouble() * right.AsDouble())
                   : Value::Int(left.AsInt() * right.AsInt());
      } else if (op == TokKind::Slash) {
        const double d = right.AsDouble();
        if (d == 0.0) { throw std::runtime_error("Sifira bolme hatasi."); }
        left = (left.kind == Value::Kind::Float || right.kind == Value::Kind::Float)
                   ? Value::Float(left.AsDouble() / d)
                   : Value::Int(left.AsInt() / right.AsInt());
      } else {
        const int64_t d = right.AsInt();
        if (d == 0) { throw std::runtime_error("Sifira mod hatasi."); }
        left = Value::Int(left.AsInt() % d);
      }
    }
    return left;
  }

  Value ParsePower() {
    Value base = ParseUnary();
    if (Match(TokKind::Pow)) {
      Value exp = ParsePower();
      if (base.kind == Value::Kind::Int && exp.kind == Value::Kind::Int && exp.ival >= 0) {
        int64_t r = 1;
        for (int64_t i = 0; i < exp.ival; ++i) { r *= base.ival; }
        return Value::Int(r);
      }
      return Value::Float(std::pow(base.AsDouble(), exp.AsDouble()));
    }
    return base;
  }

  Value ParseUnary() {
    if (Match(TokKind::Minus)) {
      Value v = ParseUnary();
      return (v.kind == Value::Kind::Float) ? Value::Float(-v.fval) : Value::Int(-v.AsInt());
    }
    if (MatchKw("not") || Match(TokKind::Bang)) {
      return Value::Bool(!ParseUnary().AsBool());
    }
    return ParsePostfix();
  }

  Value ParsePostfix() {
    Value v = ParsePrimary();
    while (true) {
      if (Match(TokKind::LBracket)) {
        const int64_t idx = ParseExpr().AsInt();
        Expect(TokKind::RBracket, "']' bekleniyordu");
        if (v.kind == Value::Kind::List && v.lval && idx >= 0 && static_cast<size_t>(idx) < v.lval->size()) {
          v = (*v.lval)[static_cast<size_t>(idx)];
        } else if (v.kind == Value::Kind::Str && idx >= 0 && static_cast<size_t>(idx) < v.sval.size()) {
          v = Value::Str(std::string(1, v.sval[static_cast<size_t>(idx)]));
        } else {
          v = Value::Nil();
        }
      } else if (MatchKw("as")) {
        const std::string target_t = Advance().text;
        if (target_t == "str") { v = Value::Str(v.ToString()); }
        else if (target_t == "int") { v = Value::Int(v.AsInt()); }
        else if (target_t == "float") { v = Value::Float(v.AsDouble()); }
        else if (target_t == "bool") { v = Value::Bool(v.AsBool()); }
      } else {
        break;
      }
    }
    return v;
  }

  Value ParsePrimary() {
    const Token& t = Peek();
    if (t.kind == TokKind::Int)   { Advance(); return Value::Int(std::strtoll(t.text.c_str(), nullptr, 10)); }
    if (t.kind == TokKind::Float) { Advance(); return Value::Float(std::strtod(t.text.c_str(), nullptr)); }
    if (t.kind == TokKind::Str)   { Advance(); return Value::Str(InterpolateString(t.text)); }
    if (MatchKw("true"))          { return Value::Bool(true); }
    if (MatchKw("false"))         { return Value::Bool(false); }
    if (MatchKw("nil") || MatchKw("null")) { return Value::Nil(); }

    if (Match(TokKind::LParen)) {
      Value inner = ParseExpr();
      Expect(TokKind::RParen, "')' bekleniyordu");
      return inner;
    }

    if (Match(TokKind::LBracket)) {
      std::vector<Value> items;
      while (Peek().kind != TokKind::RBracket && Peek().kind != TokKind::End) {
        items.push_back(ParseExpr());
        if (!Match(TokKind::Comma)) { break; }
      }
      Expect(TokKind::RBracket, "']' bekleniyordu");
      return Value::List(std::move(items));
    }

    if (t.kind == TokKind::Ident) {
      const std::string name = Advance().text;
      if (Match(TokKind::LParen)) {
        std::vector<Value> args;
        while (Peek().kind != TokKind::RParen && Peek().kind != TokKind::End) {
          args.push_back(ParseExpr());
          if (!Match(TokKind::Comma)) { break; }
        }
        Expect(TokKind::RParen, "')' bekleniyordu");
        return CallFunction(name, args);
      }
      return GetVar(name);
    }

    throw std::runtime_error("Satir " + std::to_string(t.line) + ": beklenmeyen ifade '" + t.text + "'");
  }

  Value CallFunction(const std::string& name, const std::vector<Value>& args) {
    // 1. Kullanıcı tanımlı Lua/Boost fonksiyonu (paket içi fonksiyonlarda kendi token havuzuyla çalışır)
    auto fit = m_funcs.find(name);
    if (fit != m_funcs.end()) {
      const FunctionDef def = fit->second;
      m_scopes.emplace_back();
      for (size_t i = 0; i < def.params.size(); ++i) {
        m_scopes.back()[def.params[i]] = (i < args.size()) ? args[i] : Value::Nil();
      }
      auto saved_toks = m_toks;
      m_toks = def.tokens;
      Value ret = Value::Nil();
      try {
        RunRange(def.body_start, def.body_end);
      } catch (ReturnSignal& sig) {
        ret = std::move(sig.val);
      } catch (...) {
        m_toks = std::move(saved_toks);
        m_scopes.pop_back();
        throw;
      }
      m_toks = std::move(saved_toks);
      m_scopes.pop_back();
      return ret;
    }

    // 2. Lua çıktı & modül fonksiyonları
    if (name == "print") {
      for (size_t i = 0; i < args.size(); ++i) {
        if (i > 0) { m_out << " "; }
        m_out << args[i].ToString();
      }
      m_out << "\n";
      return Value::Nil();
    }
    if (name == "require" && !args.empty()) {
      LoadPackageOrFile(args[0].ToString());
      return Value::Bool(true);
    }
    if (name == "assert") {
      if (args.empty() || !args[0].AsBool()) {
        const std::string msg = (args.size() > 1) ? args[1].ToString() : "assert basarisiz";
        throw std::runtime_error("Assert hatasi: " + msg);
      }
      return Value::Bool(true);
    }

    // 3. Yerleşik WinHTTP istek fonksiyonları (HTTPS dahil)
    if (name == "http_get" && !args.empty()) {
      const uint32_t timeout = (args.size() > 1) ? static_cast<uint32_t>(args[1].AsInt()) : 15000u;
      const HttpResult res = ExecuteHttpRequest("GET", args[0].ToString(), "", "", timeout);
      m_last_http_status = res.status_code;
      return res.ok ? Value::Str(res.body) : Value::Str("");
    }
    if (name == "http_post" && args.size() >= 2) {
      const std::string ctype = (args.size() >= 3) ? args[2].ToString() : "application/json";
      const HttpResult res = ExecuteHttpRequest("POST", args[0].ToString(), args[1].ToString(), ctype, 15000u);
      m_last_http_status = res.status_code;
      return res.ok ? Value::Str(res.body) : Value::Str("");
    }
    if (name == "http_status") {
      return Value::Int(m_last_http_status);
    }

    // 4. Dosya G/Ç ve Self-Hosting Derleyici Kancaları
    if (name == "read_file" && !args.empty()) {
      std::string text;
      return ReadFileText(args[0].ToString(), text) ? Value::Str(std::move(text)) : Value::Str("");
    }
    if (name == "write_file" && args.size() >= 2) {
      return Value::Bool(WriteFileText(args[0].ToString(), args[1].ToString()));
    }
    if (name == "file_exists" && !args.empty()) {
      std::error_code ec;
      return Value::Bool(std::filesystem::exists(Utf8ToWide(args[0].ToString()), ec));
    }
    if (name == "mkdir" && !args.empty()) {
      std::error_code ec;
      std::filesystem::create_directories(Utf8ToWide(args[0].ToString()), ec);
      return Value::Bool(!ec);
    }
    if (name == "boost_compile" && args.size() >= 3) {
      const std::string src_path = args[0].ToString();
      const std::string target   = args[1].ToString();
      const std::string out_path = args[2].ToString();
      int32_t kind = BOOST_TARGET_BIB;
      if (target == "exe")        { kind = BOOST_TARGET_EXE; }
      else if (target == "dll")   { kind = BOOST_TARGET_DLL; }
      else if (target == "bib")   { kind = BOOST_TARGET_BIB; }
      else if (target == "mchb")  { kind = BOOST_TARGET_MCHB; }
      else if (target == "boost") { kind = BOOST_TARGET_BOOST; }
      char rep[512]{};
      const int32_t rc = boost_compile_target(src_path.c_str(), kind, out_path.c_str(), rep, sizeof(rep));
      return Value::Int(rc);
    }
    if (name == "boost_emit_ir" && !args.empty()) {
      std::string src;
      if (!ReadFileText(args[0].ToString(), src)) { return Value::Str(""); }
      return Value::Str(EmitIrFromSource(src));
    }
    if (name == "boost_emit_cpp" && !args.empty()) {
      std::string src;
      if (!ReadFileText(args[0].ToString(), src)) { return Value::Str(""); }
      return Value::Str(EmitCpp20FromSource(src, "self_module"));
    }
    if (name == "sha256_file" && !args.empty()) {
      char hex[65]{};
      return (boost_sha256_file_hex(args[0].ToString().c_str(), hex) == BOOST_OK)
                 ? Value::Str(hex)
                 : Value::Str("");
    }

    // 5. Kripto, Matematik, Metin ve Liste Yardımcıları
    if (name == "crc32" && !args.empty()) {
      const std::string s = args[0].ToString();
      return Value::Int(static_cast<int64_t>(ComputeCrc32(reinterpret_cast<const uint8_t*>(s.data()), s.size())));
    }
    if (name == "sha256" && !args.empty()) {
      const std::string s = args[0].ToString();
      std::string hex;
      ComputeSha256Hex(reinterpret_cast<const uint8_t*>(s.data()), s.size(), hex);
      return Value::Str(hex);
    }
    if (name == "hash_fnv64" && !args.empty()) {
      const std::string s = args[0].ToString();
      return Value::Int(static_cast<int64_t>(ComputeFnv1a64(reinterpret_cast<const uint8_t*>(s.data()), s.size())));
    }
    if (name == "base64_enc" && !args.empty()) {
      const std::string s = args[0].ToString();
      return Value::Str(Base64Encode(reinterpret_cast<const uint8_t*>(s.data()), s.size()));
    }
    if (name == "base64_dec" && !args.empty()) {
      return Value::Str(Base64Decode(args[0].ToString()));
    }
    if (name == "len" && !args.empty()) {
      if (args[0].kind == Value::Kind::List && args[0].lval) { return Value::Int(static_cast<int64_t>(args[0].lval->size())); }
      return Value::Int(static_cast<int64_t>(args[0].ToString().size()));
    }
    if (name == "push" && args.size() >= 2 && args[0].kind == Value::Kind::List && args[0].lval) {
      args[0].lval->push_back(args[1]);
      return Value::Int(static_cast<int64_t>(args[0].lval->size()));
    }
    if (name == "upper" && !args.empty()) {
      std::string s = args[0].ToString();
      std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
      return Value::Str(s);
    }
    if (name == "lower" && !args.empty()) {
      std::string s = args[0].ToString();
      std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
      return Value::Str(s);
    }
    if (name == "trim" && !args.empty()) {
      std::string s = args[0].ToString();
      size_t b = 0; while (b < s.size() && std::isspace(static_cast<unsigned char>(s[b]))) { ++b; }
      size_t e = s.size(); while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) { --e; }
      return Value::Str(s.substr(b, e - b));
    }
    if (name == "contains" && args.size() >= 2) {
      return Value::Bool(args[0].ToString().find(args[1].ToString()) != std::string::npos);
    }
    if (name == "slugify" && !args.empty()) {
      std::string in = args[0].ToString();
      std::string out;
      bool last_dash = false;
      for (unsigned char c : in) {
        if (std::isalnum(c)) { out.push_back(static_cast<char>(std::tolower(c))); last_dash = false; }
        else if (!last_dash && !out.empty()) { out.push_back('-'); last_dash = true; }
      }
      if (!out.empty() && out.back() == '-') { out.pop_back(); }
      return Value::Str(out);
    }
    if (name == "word_count" && !args.empty()) {
      std::istringstream iss(args[0].ToString());
      std::string w;
      int64_t cnt = 0;
      while (iss >> w) { ++cnt; }
      return Value::Int(cnt);
    }
    if (name == "clamp" && args.size() >= 3) {
      const double v = args[0].AsDouble(), lo = args[1].AsDouble(), hi = args[2].AsDouble();
      const double r = (v < lo) ? lo : ((v > hi) ? hi : v);
      return (args[0].kind == Value::Kind::Int) ? Value::Int(static_cast<int64_t>(r)) : Value::Float(r);
    }
    if (name == "gcd" && args.size() >= 2) {
      int64_t a = std::llabs(args[0].AsInt()), b = std::llabs(args[1].AsInt());
      while (b != 0) { int64_t t = a % b; a = b; b = t; }
      return Value::Int(a);
    }
    if (name == "lcm" && args.size() >= 2) {
      int64_t a = std::llabs(args[0].AsInt()), b = std::llabs(args[1].AsInt());
      if (a == 0 || b == 0) { return Value::Int(0); }
      int64_t x = a, y = b;
      while (y != 0) { int64_t t = x % y; x = y; y = t; }
      return Value::Int((a / x) * b);
    }
    if (name == "is_prime" && !args.empty()) {
      const int64_t n = args[0].AsInt();
      if (n < 2) { return Value::Bool(false); }
      for (int64_t d = 2; d * d <= n; ++d) { if (n % d == 0) { return Value::Bool(false); } }
      return Value::Bool(true);
    }
    if (name == "fib" && !args.empty()) {
      const int64_t n = args[0].AsInt();
      if (n <= 0) { return Value::Int(0); }
      if (n == 1) { return Value::Int(1); }
      int64_t a = 0, b = 1;
      for (int64_t i = 2; i <= n; ++i) { int64_t c = a + b; a = b; b = c; }
      return Value::Int(b);
    }
    if (name == "str" && !args.empty()) { return Value::Str(args[0].ToString()); }
    if (name == "num" && !args.empty()) { return Value::Int(args[0].AsInt()); }

    throw std::runtime_error("Bilinmeyen fonksiyon: " + name);
  }
};

} // namespace

EvalResult EvalBoostScript(const std::string& source,
                           const std::string& packages_dir,
                           const std::string& base_dir) {
  EvalResult res;
  try {
    const BsmSections bsm = SplitBsmSource(source);
    const std::string& logic = bsm.has_logic ? bsm.logic : source;
    auto toks = std::make_shared<std::vector<Token>>(Tokenize(logic));
    Interpreter interp(toks, packages_dir, base_dir);
    interp.RunRange(0, toks->size());
    res.ok     = true;
    res.output = interp.Output();
  } catch (const std::exception& ex) {
    res.ok    = false;
    res.error = ex.what();
  }
  return res;
}

} // namespace boost_core
