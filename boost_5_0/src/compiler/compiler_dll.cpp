/**
 * @file    compiler_dll.cpp
 * @module  Compiler.Frontend
 * @purpose .bst/.bsd/.bsa kaynak kodlari icin sozcuk cozumleyici (lexer), AST ozeti,
 *          ara temsil (IR) ureticisi ve C++20 transpiler API-si saglar.
 */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "b5_api.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace {

std::string trim_sv(std::string_view sv) {
  size_t a = 0;
  size_t b = sv.size();
  while (a < b && std::isspace(static_cast<unsigned char>(sv[a]))) { ++a; }
  while (b > a && std::isspace(static_cast<unsigned char>(sv[b - 1]))) { --b; }
  return std::string(sv.substr(a, b - a));
}

std::string unquote(const std::string& s) {
  if (s.size() >= 2 && ((s.front() == '"' && s.back() == '"') || (s.front() == '\'' && s.back() == '\''))) {
    return s.substr(1, s.size() - 2);
  }
  return s;
}

std::string escape_cpp(const std::string& s) {
  std::string out;
  out.reserve(s.size() + 4);
  for (char c : s) {
    if (c == '\\') { out += "\\\\"; }
    else if (c == '"') { out += "\\\""; }
    else if (c == '\n') { out += "\\n"; }
    else if (c == '\r') { continue; }
    else { out.push_back(c); }
  }
  return out;
}

struct AstLine {
  uint32_t    line_no = 0;
  std::string op;
  std::string arg1;
  std::string arg2;
};

std::vector<AstLine> parse_lines(const char* source, size_t len, B5CompileStats* stats) {
  std::vector<AstLine> out;
  size_t i = 0;
  uint32_t line_no = 1;
  while (i < len) {
    size_t end = i;
    while (end < len && source[end] != '\n') { ++end; }
    std::string line = trim_sv(std::string_view(source + i, end - i));
    i = (end < len) ? end + 1 : end;

    if (line.empty() || line.starts_with("//") || line.starts_with("#")) {
      ++line_no;
      continue;
    }

    AstLine node;
    node.line_no = line_no;
    size_t sp = 0;
    while (sp < line.size() && !std::isspace(static_cast<unsigned char>(line[sp]))) { ++sp; }
    node.op = line.substr(0, sp);
    std::transform(node.op.begin(), node.op.end(), node.op.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    std::string rest = trim_sv(std::string_view(line).substr(sp));

    if (node.op == "show" || node.op == "print") {
      node.arg1 = unquote(rest);
      if (stats) { ++stats->show_count; }
    } else if (node.op == "set" || node.op == "var" || node.op == "let") {
      const size_t eq = rest.find('=');
      if (eq != std::string::npos) {
        node.arg1 = trim_sv(std::string_view(rest).substr(0, eq));
        node.arg2 = trim_sv(std::string_view(rest).substr(eq + 1));
      } else {
        const size_t s2 = rest.find(' ');
        node.arg1 = (s2 == std::string::npos) ? rest : trim_sv(std::string_view(rest).substr(0, s2));
        node.arg2 = (s2 == std::string::npos) ? "0"  : trim_sv(std::string_view(rest).substr(s2 + 1));
      }
      if (stats) { ++stats->var_count; }
    } else if (node.op == "task" || node.op == "when" || node.op == "fn") {
      node.arg1 = rest;
      if (stats) { ++stats->task_count; }
    } else if (node.op == "screen" || node.op == "panel" || node.op == "button" ||
               node.op == "buffer" || node.op == "shader") {
      node.arg1 = rest;
      if (stats) { ++stats->ui_count; }
    } else {
      node.arg1 = rest;
    }

    out.push_back(std::move(node));
    if (stats) { ++stats->stmt_count; }
    ++line_no;
  }
  return out;
}

int32_t copy_out(const std::string& src, char* dst, size_t cap, size_t* out_len) {
  if (out_len) {
    *out_len = src.size();
  }
  if (!dst || cap == 0) {
    return B5_ERR_INVALID_ARG;
  }
  if (src.size() + 1 > cap) {
    return B5_ERR_BUFFER_SMALL;
  }
  std::memcpy(dst, src.data(), src.size());
  dst[src.size()] = '\0';
  return B5_OK;
}

} // namespace

extern "C" {

B5_COMPILER_API int32_t b5_comp_analyze(const char* source, size_t len, B5CompileStats* out_stats) {
  if (!source || !out_stats) {
    return B5_ERR_INVALID_ARG;
  }
  std::memset(out_stats, 0, sizeof(*out_stats));

  std::vector<B5SyntaxToken> toks(2048);
  const int32_t tok_n = b5_codes_tokenize(source, len, toks.data(), static_cast<int32_t>(toks.size()));
  out_stats->token_count = tok_n > 0 ? static_cast<uint32_t>(tok_n) : 0u;

  const auto nodes = parse_lines(source, len, out_stats);
  for (const auto& n : nodes) {
    if ((n.op == "set" || n.op == "var") && n.arg1.empty()) {
      ++out_stats->error_count;
      if (out_stats->first_error[0] == '\0') {
        std::snprintf(out_stats->first_error, sizeof(out_stats->first_error),
                      "Satir %u: degisken adi bos", n.line_no);
      }
    }
  }
  return out_stats->error_count == 0 ? B5_OK : B5_ERR_FORMAT;
}

B5_COMPILER_API int32_t b5_comp_emit_ir(const char* source, size_t len,
                                        char* out_ir, size_t ir_cap, size_t* out_len) {
  if (!source) {
    return B5_ERR_INVALID_ARG;
  }
  B5CompileStats stats{};
  const auto nodes = parse_lines(source, len, &stats);
  std::ostringstream oss;
  oss << "; Boost 5.0 IR v1\n";
  oss << "; stmts=" << stats.stmt_count << " vars=" << stats.var_count
      << " shows=" << stats.show_count << " tasks=" << stats.task_count << "\n";
  for (const auto& n : nodes) {
    if (n.op == "show" || n.op == "print") {
      oss << "SHOW \"" << escape_cpp(n.arg1) << "\"\n";
    } else if (n.op == "set" || n.op == "var" || n.op == "let") {
      oss << "SET " << n.arg1 << " " << n.arg2 << "\n";
    } else if (n.op == "add" || n.op == "sub" || n.op == "mul") {
      std::string up = n.op;
      std::transform(up.begin(), up.end(), up.begin(),
                     [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
      oss << up << " " << n.arg1 << "\n";
    } else {
      oss << "META " << n.op << " " << n.arg1 << "\n";
    }
  }
  oss << "HALT\n";
  return copy_out(oss.str(), out_ir, ir_cap, out_len);
}

B5_COMPILER_API int32_t b5_comp_transpile_cpp20(const char* source, size_t len,
                                                const char* module_name,
                                                char* out_cpp, size_t cpp_cap, size_t* out_len) {
  if (!source) {
    return B5_ERR_INVALID_ARG;
  }
  const std::string mod = (module_name && *module_name) ? module_name : "boost_module";
  B5CompileStats stats{};
  const auto nodes = parse_lines(source, len, &stats);

  std::ostringstream oss;
  oss << "// Boost 5.0 tarafindan otomatik uretildi — modul: " << mod << "\n";
  oss << "#include <cstdint>\n";
  oss << "#include <iostream>\n";
  oss << "#include <string>\n\n";
  oss << "int main() {\n";
  for (const auto& n : nodes) {
    if (n.op == "show" || n.op == "print") {
      oss << "  std::cout << \"" << escape_cpp(n.arg1) << "\" << '\\n';\n";
    } else if (n.op == "set" || n.op == "var" || n.op == "let") {
      if (!n.arg1.empty()) {
        const bool is_str = (!n.arg2.empty() && n.arg2.front() == '"');
        if (is_str) {
          oss << "  std::string " << n.arg1 << " = " << n.arg2 << ";\n";
        } else {
          oss << "  int64_t " << n.arg1 << " = " << (n.arg2.empty() ? "0" : n.arg2) << ";\n";
        }
      }
    } else {
      oss << "  // [" << n.op << "] " << n.arg1 << "\n";
    }
  }
  oss << "  return 0;\n";
  oss << "}\n";
  return copy_out(oss.str(), out_cpp, cpp_cap, out_len);
}

} // extern "C"
