/**
 * @file    codesboost_dll.cpp
 * @module  Core.CodesBoost
 * @purpose .bst/.bsd/.bsa/.bscx kaynak dosyalarinin sozdizimi belirtecleyicisini (tokenizer),
 *          anahat sembol cikaricisini (outline extractor) ve kod parcacigi (snippet) deposunu saglar.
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
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

namespace {

std::mutex                                   g_snip_mtx;
std::unordered_map<std::string, std::string> g_snippets;

bool is_ident_start(char c) noexcept {
  return std::isalpha(static_cast<unsigned char>(c)) || c == '_';
}

bool is_ident_char(char c) noexcept {
  return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-';
}

B5TokenKind classify_word(std::string_view w) noexcept {
  static const std::unordered_set<std::string_view> kCommands = {
    "use", "set", "var", "let", "show", "print", "if", "else", "loop", "for",
    "while", "return", "import", "export", "run", "build", "halt", "end"
  };
  static const std::unordered_set<std::string_view> kFns = {
    "task", "when", "fn", "func", "add", "sub", "mul", "div", "call", "emit", "load"
  };
  static const std::unordered_set<std::string_view> kUi = {
    "screen", "panel", "button", "label", "input", "slider", "grid", "row", "col",
    "buffer", "shader", "mesh", "camera", "light", "window", "canvas"
  };
  static const std::unordered_set<std::string_view> kSpecial = {
    "true", "false", "null", "self", "async", "await", "gpu", "cpu", "avx2", "dx12"
  };

  if (kCommands.contains(w)) { return B5_TOK_COMMAND; }
  if (kFns.contains(w))      { return B5_TOK_FN; }
  if (kUi.contains(w))       { return B5_TOK_UI; }
  if (kSpecial.contains(w))  { return B5_TOK_SPECIAL; }
  return B5_TOK_IDENT;
}

bool is_outline_kind(std::string_view w) noexcept {
  return w == "task" || w == "when" || w == "screen" || w == "panel" ||
         w == "button" || w == "buffer" || w == "shader";
}

bool is_hex_digit(char c) noexcept {
  return std::isxdigit(static_cast<unsigned char>(c)) != 0;
}

} // namespace

extern "C" {

B5_CODESBOOST_API int32_t b5_codes_tokenize(const char* source, size_t len,
                                            B5SyntaxToken* out_tokens, int32_t max_tokens) {
  if (!source || !out_tokens || max_tokens <= 0) {
    return B5_ERR_INVALID_ARG;
  }
  int32_t count = 0;
  size_t i = 0;
  uint32_t line = 1;

  while (i < len && count < max_tokens) {
    const char c = source[i];
    if (c == '\n') {
      ++line;
      ++i;
      continue;
    }
    if (std::isspace(static_cast<unsigned char>(c))) {
      ++i;
      continue;
    }
    // Yorum satiri: // veya #
    if ((c == '/' && i + 1 < len && source[i + 1] == '/') || c == '#') {
      const size_t start = i;
      // #RRGGBB renk literali kontrolu
      if (c == '#' && i + 6 < len) {
        size_t hex_len = 0;
        while (i + 1 + hex_len < len && hex_len < 8 && is_hex_digit(source[i + 1 + hex_len])) {
          ++hex_len;
        }
        if ((hex_len == 3 || hex_len == 6 || hex_len == 8) &&
            (i + 1 + hex_len == len || !is_ident_char(source[i + 1 + hex_len]))) {
          out_tokens[count++] = { static_cast<uint32_t>(start),
                                  static_cast<uint32_t>(1 + hex_len),
                                  line, B5_TOK_COLOR };
          i += 1 + hex_len;
          continue;
        }
      }
      while (i < len && source[i] != '\n') { ++i; }
      out_tokens[count++] = { static_cast<uint32_t>(start),
                              static_cast<uint32_t>(i - start),
                              line, B5_TOK_COMMENT };
      continue;
    }
    // Metin literali
    if (c == '"' || c == '\'') {
      const char q = c;
      const size_t start = i++;
      while (i < len) {
        if (source[i] == '\\' && i + 1 < len) {
          i += 2;
          continue;
        }
        if (source[i] == '\n') { ++line; }
        if (source[i] == q) {
          ++i;
          break;
        }
        ++i;
      }
      out_tokens[count++] = { static_cast<uint32_t>(start),
                              static_cast<uint32_t>(i - start),
                              line, B5_TOK_STR };
      continue;
    }
    // Sayi literali
    if (std::isdigit(static_cast<unsigned char>(c))) {
      const size_t start = i++;
      while (i < len && (std::isalnum(static_cast<unsigned char>(source[i])) || source[i] == '.')) {
        ++i;
      }
      out_tokens[count++] = { static_cast<uint32_t>(start),
                              static_cast<uint32_t>(i - start),
                              line, B5_TOK_NUM };
      continue;
    }
    // Anahtar kelime veya tanimlayici
    if (is_ident_start(c)) {
      const size_t start = i++;
      while (i < len && is_ident_char(source[i])) { ++i; }
      const std::string_view word(source + start, i - start);
      out_tokens[count++] = { static_cast<uint32_t>(start),
                              static_cast<uint32_t>(i - start),
                              line, static_cast<uint32_t>(classify_word(word)) };
      continue;
    }
    out_tokens[count++] = { static_cast<uint32_t>(i), 1u, line, B5_TOK_PUNCT };
    ++i;
  }
  return count;
}

B5_CODESBOOST_API int32_t b5_codes_extract_outline(const char* source, size_t len,
                                                   B5OutlineSymbol* out_syms, int32_t max_syms) {
  if (!source || !out_syms || max_syms <= 0) {
    return B5_ERR_INVALID_ARG;
  }
  int32_t count = 0;
  size_t i = 0;
  uint32_t line = 1;

  while (i < len && count < max_syms) {
    while (i < len && (source[i] == ' ' || source[i] == '\t' || source[i] == '\r')) { ++i; }
    if (i >= len) { break; }
    if (source[i] == '\n') { ++line; ++i; continue; }

    // Satirin ilk kelimesini oku
    const size_t line_start = i;
    size_t line_end = i;
    while (line_end < len && source[line_end] != '\n') { ++line_end; }

    if (is_ident_start(source[i])) {
      size_t k_end = i;
      while (k_end < line_end && is_ident_char(source[k_end])) { ++k_end; }
      const std::string_view kw(source + i, k_end - i);
      if (is_outline_kind(kw)) {
        size_t n_start = k_end;
        while (n_start < line_end && (source[n_start] == ' ' || source[n_start] == '\t' || source[n_start] == '"')) {
          ++n_start;
        }
        size_t n_end = n_start;
        while (n_end < line_end && (is_ident_char(source[n_end]) || source[n_end] == '.')) {
          ++n_end;
        }
        B5OutlineSymbol sym{};
        sym.line = line;
        const size_t klen = std::min(kw.size(), sizeof(sym.kind) - 1);
        std::memcpy(sym.kind, kw.data(), klen);
        const size_t nlen = std::min(n_end - n_start, sizeof(sym.name) - 1);
        if (nlen > 0) {
          std::memcpy(sym.name, source + n_start, nlen);
        } else {
          std::strncpy(sym.name, "<anon>", sizeof(sym.name) - 1);
        }
        out_syms[count++] = sym;
      }
    }
    (void)line_start;
    i = (line_end < len && source[line_end] == '\n') ? line_end + 1 : line_end;
    ++line;
  }
  return count;
}

B5_CODESBOOST_API int32_t b5_codes_register_snippet(const char* name, const char* ext, const char* body) {
  if (!name || !body) {
    return B5_ERR_INVALID_ARG;
  }
  std::string key(name);
  if (ext && *ext) {
    key += ":";
    key += ext;
  }
  std::lock_guard<std::mutex> lock(g_snip_mtx);
  g_snippets[key] = body;
  g_snippets[name] = body;
  return B5_OK;
}

B5_CODESBOOST_API const char* b5_codes_lookup_snippet(const char* name) {
  if (!name) {
    return nullptr;
  }
  std::lock_guard<std::mutex> lock(g_snip_mtx);
  const auto it = g_snippets.find(name);
  return it != g_snippets.end() ? it->second.c_str() : nullptr;
}

B5_CODESBOOST_API int32_t b5_codes_is_boost_ext(const char* path_utf8) {
  if (!path_utf8) {
    return 0;
  }
  std::string_view p(path_utf8);
  const size_t dot = p.find_last_of('.');
  if (dot == std::string_view::npos) {
    return 0;
  }
  std::string ext(p.substr(dot));
  std::transform(ext.begin(), ext.end(), ext.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return (ext == ".bst" || ext == ".bsd" || ext == ".bsa" || ext == ".bscx") ? 1 : 0;
}

} // extern "C"
