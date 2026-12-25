/**
 * @file    std_fs_sys.cpp
 * @module  Boost.StdLib.FsSys
 * @purpose std::filesystem + UTF.dll (boost_utf8_to_utf16 / boost_utf16_to_utf8)
 *          tabanlı Dosya Sistemi (25), Yol (15), Ortam (10), Sistem/Donanım (15),
 *          Zaman/Monotonik Sayaç (15), JSON (15), INI (10) ve CSV (10) olmak üzere
 *          toplam 115 C-ABI fonksiyonunu sıfır sızıntı ve try/catch(...) kalkanıyla uygular.
 *          Bağımlılıklar: boost_stdlib.h, boost_utf.h, <windows.h>, <filesystem>.
 */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>

#include "boost_stdlib.h"
#include "boost_utf.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace fs = std::filesystem;

namespace {

/// @brief C-ABI çıkış tamponuna '\0' sonlandırıcılı güvenli metin kopyalar.
size_t copy_out_str(const std::string& src, char* out_buf, size_t out_cap) noexcept {
  if (out_buf == nullptr || out_cap == 0U) {
    return src.size();
  }
  const size_t n = std::min(src.size(), out_cap - 1U);
  if (n > 0U) {
    std::memcpy(out_buf, src.data(), n);
  }
  out_buf[n] = '\0';
  return n;
}

/// @brief UTF-8 metni UTF.dll aracılığıyla UTF-16 std::wstring'e çevirir.
std::wstring utf8_to_wide(const char* utf8) {
  if (utf8 == nullptr || utf8[0] == '\0') {
    return {};
  }
  const size_t len = std::strlen(utf8);
  size_t needed = 0U;
  if (boost_utf8_to_utf16(utf8, len, nullptr, 0U, &needed) != BOOST_UTF_OK) {
    return {};
  }
  std::vector<uint16_t> buf(needed + 1U, 0U);
  size_t written = 0U;
  if (boost_utf8_to_utf16(utf8, len, buf.data(), buf.size(), &written) != BOOST_UTF_OK) {
    return {};
  }
  return std::wstring(reinterpret_cast<const wchar_t*>(buf.data()), written);
}

/// @brief UTF-16 metni UTF.dll aracılığıyla UTF-8 std::string'e çevirir.
std::string wide_to_utf8(const std::wstring& wide) {
  if (wide.empty()) {
    return {};
  }
  size_t needed = 0U;
  if (boost_utf16_to_utf8(reinterpret_cast<const uint16_t*>(wide.data()), wide.size(), nullptr, 0U,
                          &needed) != BOOST_UTF_OK) {
    return {};
  }
  std::vector<char> buf(needed + 1U, '\0');
  size_t written = 0U;
  if (boost_utf16_to_utf8(reinterpret_cast<const uint16_t*>(wide.data()), wide.size(), buf.data(),
                          buf.size(), &written) != BOOST_UTF_OK) {
    return {};
  }
  return std::string(buf.data(), written);
}

fs::path path_from_utf8(const char* p) {
  return fs::path(utf8_to_wide(p));
}

std::string path_to_utf8(const fs::path& p) {
  return wide_to_utf8(p.wstring());
}

std::string trim_copy(std::string_view sv) {
  size_t b = 0U;
  while (b < sv.size() && std::isspace(static_cast<unsigned char>(sv[b])) != 0) {
    ++b;
  }
  size_t e = sv.size();
  while (e > b && std::isspace(static_cast<unsigned char>(sv[e - 1U])) != 0) {
    --e;
  }
  return std::string(sv.substr(b, e - b));
}

bool iequals_ascii(std::string_view a, std::string_view b) noexcept {
  if (a.size() != b.size()) return false;
  for (size_t i = 0U; i < a.size(); ++i) {
    if (std::tolower(static_cast<unsigned char>(a[i])) !=
        std::tolower(static_cast<unsigned char>(b[i]))) {
      return false;
    }
  }
  return true;
}

/* ============================================================================
 * Minimal Tam RFC 8259 JSON Ayrıştırıcı (Recursive-Descent)
 * ============================================================================ */
struct JsonCursor {
  const char* s = nullptr;
  size_t len = 0U;
  size_t pos = 0U;

  void skip_ws() noexcept {
    while (pos < len) {
      const char c = s[pos];
      if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
        ++pos;
      } else {
        break;
      }
    }
  }

  bool eof() const noexcept { return pos >= len; }
  char peek() const noexcept { return pos < len ? s[pos] : '\0'; }
};

bool json_parse_value(JsonCursor& c, int depth);

bool json_parse_string(JsonCursor& c, std::string* out_decoded) {
  c.skip_ws();
  if (c.peek() != '"') return false;
  ++c.pos;
  std::string decoded;
  while (!c.eof()) {
    const unsigned char ch = static_cast<unsigned char>(c.s[c.pos++]);
    if (ch == '"') {
      if (out_decoded != nullptr) *out_decoded = std::move(decoded);
      return true;
    }
    if (ch < 0x20U) return false;  // Kaçışsız kontrol karakteri geçersiz.
    if (ch == '\\') {
      if (c.eof()) return false;
      const char esc = c.s[c.pos++];
      switch (esc) {
        case '"': decoded.push_back('"'); break;
        case '\\': decoded.push_back('\\'); break;
        case '/': decoded.push_back('/'); break;
        case 'b': decoded.push_back('\b'); break;
        case 'f': decoded.push_back('\f'); break;
        case 'n': decoded.push_back('\n'); break;
        case 'r': decoded.push_back('\r'); break;
        case 't': decoded.push_back('\t'); break;
        case 'u': {
          if (c.pos + 4U > c.len) return false;
          uint32_t cp = 0U;
          for (int i = 0; i < 4; ++i) {
            const char h = c.s[c.pos++];
            cp <<= 4U;
            if (h >= '0' && h <= '9') cp |= static_cast<uint32_t>(h - '0');
            else if (h >= 'a' && h <= 'f') cp |= static_cast<uint32_t>(h - 'a' + 10);
            else if (h >= 'A' && h <= 'F') cp |= static_cast<uint32_t>(h - 'A' + 10);
            else return false;
          }
          if (cp < 0x80U) {
            decoded.push_back(static_cast<char>(cp));
          } else if (cp < 0x800U) {
            decoded.push_back(static_cast<char>(0xC0U | (cp >> 6U)));
            decoded.push_back(static_cast<char>(0x80U | (cp & 0x3FU)));
          } else {
            decoded.push_back(static_cast<char>(0xE0U | (cp >> 12U)));
            decoded.push_back(static_cast<char>(0x80U | ((cp >> 6U) & 0x3FU)));
            decoded.push_back(static_cast<char>(0x80U | (cp & 0x3FU)));
          }
          break;
        }
        default: return false;
      }
    } else {
      decoded.push_back(static_cast<char>(ch));
    }
  }
  return false;
}

bool json_parse_number(JsonCursor& c) {
  c.skip_ws();
  if (c.peek() == '-') ++c.pos;
  if (c.eof()) return false;
  if (c.peek() == '0') {
    ++c.pos;
  } else if (c.peek() >= '1' && c.peek() <= '9') {
    while (!c.eof() && std::isdigit(static_cast<unsigned char>(c.peek())) != 0) ++c.pos;
  } else {
    return false;
  }
  if (c.peek() == '.') {
    ++c.pos;
    if (c.eof() || std::isdigit(static_cast<unsigned char>(c.peek())) == 0) return false;
    while (!c.eof() && std::isdigit(static_cast<unsigned char>(c.peek())) != 0) ++c.pos;
  }
  if (c.peek() == 'e' || c.peek() == 'E') {
    ++c.pos;
    if (c.peek() == '+' || c.peek() == '-') ++c.pos;
    if (c.eof() || std::isdigit(static_cast<unsigned char>(c.peek())) == 0) return false;
    while (!c.eof() && std::isdigit(static_cast<unsigned char>(c.peek())) != 0) ++c.pos;
  }
  return true;
}

bool json_parse_value(JsonCursor& c, int depth) {
  if (depth > 128) return false;
  c.skip_ws();
  if (c.eof()) return false;
  const char ch = c.peek();
  if (ch == '"') {
    return json_parse_string(c, nullptr);
  }
  if (ch == '{') {
    ++c.pos;
    c.skip_ws();
    if (c.peek() == '}') {
      ++c.pos;
      return true;
    }
    while (true) {
      if (!json_parse_string(c, nullptr)) return false;
      c.skip_ws();
      if (c.peek() != ':') return false;
      ++c.pos;
      if (!json_parse_value(c, depth + 1)) return false;
      c.skip_ws();
      if (c.peek() == ',') {
        ++c.pos;
        continue;
      }
      if (c.peek() == '}') {
        ++c.pos;
        return true;
      }
      return false;
    }
  }
  if (ch == '[') {
    ++c.pos;
    c.skip_ws();
    if (c.peek() == ']') {
      ++c.pos;
      return true;
    }
    while (true) {
      if (!json_parse_value(c, depth + 1)) return false;
      c.skip_ws();
      if (c.peek() == ',') {
        ++c.pos;
        continue;
      }
      if (c.peek() == ']') {
        ++c.pos;
        return true;
      }
      return false;
    }
  }
  if (ch == 't' && c.pos + 4U <= c.len && std::memcmp(c.s + c.pos, "true", 4U) == 0) {
    c.pos += 4U;
    return true;
  }
  if (ch == 'f' && c.pos + 5U <= c.len && std::memcmp(c.s + c.pos, "false", 5U) == 0) {
    c.pos += 5U;
    return true;
  }
  if (ch == 'n' && c.pos + 4U <= c.len && std::memcmp(c.s + c.pos, "null", 4U) == 0) {
    c.pos += 4U;
    return true;
  }
  if (ch == '-' || (ch >= '0' && ch <= '9')) {
    return json_parse_number(c);
  }
  return false;
}

/// @brief Üst seviye JSON nesnesinde belirtilen anahtarın değer dilimini [start, end) olarak bulur.
bool json_find_key_value_span(const char* json, const char* key, size_t& val_start,
                              size_t& val_end) {
  if (json == nullptr || key == nullptr) return false;
  JsonCursor c{json, std::strlen(json), 0U};
  c.skip_ws();
  if (c.peek() != '{') return false;
  ++c.pos;
  c.skip_ws();
  if (c.peek() == '}') return false;

  const std::string target_key(key);
  while (!c.eof()) {
    std::string cur_key;
    if (!json_parse_string(c, &cur_key)) return false;
    c.skip_ws();
    if (c.peek() != ':') return false;
    ++c.pos;
    c.skip_ws();
    const size_t vs = c.pos;
    if (!json_parse_value(c, 1)) return false;
    const size_t ve = c.pos;
    if (cur_key == target_key) {
      val_start = vs;
      val_end = ve;
      return true;
    }
    c.skip_ws();
    if (c.peek() == ',') {
      ++c.pos;
      continue;
    }
    break;
  }
  return false;
}

/// @brief Üst seviye JSON dizisinin eleman aralıklarını toplar.
bool json_collect_array_spans(const char* json_array,
                              std::vector<std::pair<size_t, size_t>>& spans) {
  spans.clear();
  if (json_array == nullptr) return false;
  JsonCursor c{json_array, std::strlen(json_array), 0U};
  c.skip_ws();
  if (c.peek() != '[') return false;
  ++c.pos;
  c.skip_ws();
  if (c.peek() == ']') {
    ++c.pos;
    return true;
  }
  while (!c.eof()) {
    c.skip_ws();
    const size_t s = c.pos;
    if (!json_parse_value(c, 1)) return false;
    const size_t e = c.pos;
    spans.emplace_back(s, e);
    c.skip_ws();
    if (c.peek() == ',') {
      ++c.pos;
      continue;
    }
    if (c.peek() == ']') {
      ++c.pos;
      return true;
    }
    return false;
  }
  return false;
}

std::string json_escape_str(const char* raw) {
  if (raw == nullptr) return {};
  std::string out;
  for (const unsigned char* p = reinterpret_cast<const unsigned char*>(raw); *p != 0U; ++p) {
    switch (*p) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\b': out += "\\b"; break;
      case '\f': out += "\\f"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (*p < 0x20U) {
          char hex[8]{};
          std::snprintf(hex, sizeof(hex), "\\u%04x", static_cast<unsigned int>(*p));
          out += hex;
        } else {
          out.push_back(static_cast<char>(*p));
        }
        break;
    }
  }
  return out;
}

/* ============================================================================
 * INI Yardımcıları
 * ============================================================================ */
struct IniEntry {
  std::string section;
  std::string key;
  std::string value;
};

std::vector<IniEntry> parse_ini_entries(const char* ini_text) {
  std::vector<IniEntry> entries;
  if (ini_text == nullptr) return entries;
  std::istringstream iss(ini_text);
  std::string line;
  std::string current_section;
  while (std::getline(iss, line)) {
    std::string t = trim_copy(line);
    if (t.empty() || t[0] == ';' || t[0] == '#') continue;
    if (t.front() == '[' && t.back() == ']') {
      current_section = trim_copy(std::string_view(t).substr(1U, t.size() - 2U));
      continue;
    }
    const size_t eq = t.find('=');
    if (eq == std::string::npos) continue;
    IniEntry e{};
    e.section = current_section;
    e.key = trim_copy(std::string_view(t).substr(0U, eq));
    e.value = trim_copy(std::string_view(t).substr(eq + 1U));
    entries.push_back(std::move(e));
  }
  return entries;
}

bool ini_lookup(const char* ini_text, const char* section, const char* key, std::string& out_val) {
  if (ini_text == nullptr || key == nullptr) return false;
  const std::string sec = (section != nullptr) ? section : "";
  const std::string k(key);
  const auto entries = parse_ini_entries(ini_text);
  for (const auto& e : entries) {
    if (iequals_ascii(e.section, sec) && iequals_ascii(e.key, k)) {
      out_val = e.value;
      return true;
    }
  }
  return false;
}

/* ============================================================================
 * RFC 4180 CSV Ayrıştırıcı
 * ============================================================================ */
std::vector<std::vector<std::string>> parse_csv_table(const char* csv_text) {
  std::vector<std::vector<std::string>> rows;
  if (csv_text == nullptr || csv_text[0] == '\0') return rows;

  std::vector<std::string> cur_row;
  std::string cur_cell;
  bool in_quotes = false;
  const size_t n = std::strlen(csv_text);

  for (size_t i = 0U; i < n; ++i) {
    const char ch = csv_text[i];
    if (in_quotes) {
      if (ch == '"') {
        if (i + 1U < n && csv_text[i + 1U] == '"') {
          cur_cell.push_back('"');
          ++i;
        } else {
          in_quotes = false;
        }
      } else {
        cur_cell.push_back(ch);
      }
    } else {
      if (ch == '"') {
        in_quotes = true;
      } else if (ch == ',') {
        cur_row.push_back(std::move(cur_cell));
        cur_cell.clear();
      } else if (ch == '\r') {
        if (i + 1U < n && csv_text[i + 1U] == '\n') ++i;
        cur_row.push_back(std::move(cur_cell));
        cur_cell.clear();
        rows.push_back(std::move(cur_row));
        cur_row.clear();
      } else if (ch == '\n') {
        cur_row.push_back(std::move(cur_cell));
        cur_cell.clear();
        rows.push_back(std::move(cur_row));
        cur_row.clear();
      } else {
        cur_cell.push_back(ch);
      }
    }
  }
  if (!cur_cell.empty() || !cur_row.empty()) {
    cur_row.push_back(std::move(cur_cell));
    rows.push_back(std::move(cur_row));
  }
  return rows;
}

/// @brief Win32 GetEnvironmentStringsW tamponunu RAII ile serbest bırakır.
class ScopedEnvBlock {
public:
  ScopedEnvBlock() noexcept : block_(::GetEnvironmentStringsW()) {}
  ~ScopedEnvBlock() noexcept {
    if (block_ != nullptr) {
      ::FreeEnvironmentStringsW(block_);
    }
  }
  ScopedEnvBlock(const ScopedEnvBlock&) = delete;
  ScopedEnvBlock& operator=(const ScopedEnvBlock&) = delete;

  const wchar_t* get() const noexcept { return block_; }

private:
  LPWCH block_ = nullptr;
};

}  // namespace

BOOST_EXTERN_C_BEGIN

/* ============================================================================
 * Dosya Sistemi (25)
 * ============================================================================ */

BOOST_STDLIB_API int32_t boost_fs_exists(const char* path) {
  try {
    if (path == nullptr || path[0] == '\0' || boost_perm_check_fs() == 0) return 0;
    std::error_code ec;
    return fs::exists(path_from_utf8(path), ec) && !ec ? 1 : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_fs_is_file(const char* path) {
  try {
    if (path == nullptr || path[0] == '\0' || boost_perm_check_fs() == 0) return 0;
    std::error_code ec;
    return fs::is_regular_file(path_from_utf8(path), ec) && !ec ? 1 : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_fs_is_dir(const char* path) {
  try {
    if (path == nullptr || path[0] == '\0' || boost_perm_check_fs() == 0) return 0;
    std::error_code ec;
    return fs::is_directory(path_from_utf8(path), ec) && !ec ? 1 : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int64_t boost_fs_file_size(const char* path) {
  try {
    if (path == nullptr || path[0] == '\0' || boost_perm_check_fs() == 0) return -1;
    std::error_code ec;
    const auto sz = fs::file_size(path_from_utf8(path), ec);
    return ec ? -1 : static_cast<int64_t>(sz);
  } catch (...) {
    return -1;
  }
}

BOOST_STDLIB_API size_t boost_fs_read_text(const char* path, char* out_buf, size_t out_cap) {
  try {
    if (out_buf != nullptr && out_cap > 0U) out_buf[0] = '\0';
    if (path == nullptr || path[0] == '\0' || boost_perm_check_fs() == 0) return 0U;
    std::ifstream ifs(path_from_utf8(path), std::ios::binary);
    if (!ifs.is_open()) return 0U;
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return copy_out_str(oss.str(), out_buf, out_cap);
  } catch (...) {
    return 0U;
  }
}

BOOST_STDLIB_API int32_t boost_fs_write_text(const char* path, const char* text) {
  try {
    if (path == nullptr || path[0] == '\0' || boost_perm_check_fs() == 0) return 0;
    std::ofstream ofs(path_from_utf8(path), std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) return 0;
    if (text != nullptr) {
      const size_t len = std::strlen(text);
      if (len > 0U) ofs.write(text, static_cast<std::streamsize>(len));
    }
    return ofs.good() ? 1 : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_fs_append_text(const char* path, const char* text) {
  try {
    if (path == nullptr || path[0] == '\0' || boost_perm_check_fs() == 0) return 0;
    std::ofstream ofs(path_from_utf8(path), std::ios::binary | std::ios::app);
    if (!ofs.is_open()) return 0;
    if (text != nullptr) {
      const size_t len = std::strlen(text);
      if (len > 0U) ofs.write(text, static_cast<std::streamsize>(len));
    }
    return ofs.good() ? 1 : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API size_t boost_fs_read_bytes(const char* path, uint8_t* out_buf, size_t out_cap) {
  try {
    if (path == nullptr || path[0] == '\0' || boost_perm_check_fs() == 0) return 0U;
    std::ifstream ifs(path_from_utf8(path), std::ios::binary | std::ios::ate);
    if (!ifs.is_open()) return 0U;
    const std::streamoff total = ifs.tellg();
    if (total <= 0) return 0U;
    const size_t fsize = static_cast<size_t>(total);
    if (out_buf == nullptr || out_cap == 0U) return fsize;
    const size_t to_read = std::min(fsize, out_cap);
    ifs.seekg(0, std::ios::beg);
    ifs.read(reinterpret_cast<char*>(out_buf), static_cast<std::streamsize>(to_read));
    return static_cast<size_t>(ifs.gcount());
  } catch (...) {
    return 0U;
  }
}

BOOST_STDLIB_API int32_t boost_fs_write_bytes(const char* path, const void* data, size_t len) {
  try {
    if (path == nullptr || path[0] == '\0' || boost_perm_check_fs() == 0) return 0;
    std::ofstream ofs(path_from_utf8(path), std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) return 0;
    if (data != nullptr && len > 0U) {
      ofs.write(static_cast<const char*>(data), static_cast<std::streamsize>(len));
    }
    return ofs.good() ? 1 : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_fs_copy_file(const char* src, const char* dst, int32_t overwrite) {
  try {
    if (src == nullptr || dst == nullptr || boost_perm_check_fs() == 0) return 0;
    std::error_code ec;
    const auto opt = overwrite != 0 ? fs::copy_options::overwrite_existing : fs::copy_options::none;
    return fs::copy_file(path_from_utf8(src), path_from_utf8(dst), opt, ec) && !ec ? 1 : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_fs_move_file(const char* src, const char* dst) {
  try {
    if (src == nullptr || dst == nullptr || boost_perm_check_fs() == 0) return 0;
    std::error_code ec;
    fs::rename(path_from_utf8(src), path_from_utf8(dst), ec);
    return ec ? 0 : 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_fs_delete_file(const char* path) {
  try {
    if (path == nullptr || path[0] == '\0' || boost_perm_check_fs() == 0) return 0;
    std::error_code ec;
    return fs::remove(path_from_utf8(path), ec) && !ec ? 1 : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_fs_mkdir(const char* path) {
  try {
    if (path == nullptr || path[0] == '\0' || boost_perm_check_fs() == 0) return 0;
    std::error_code ec;
    return fs::create_directory(path_from_utf8(path), ec) && !ec ? 1 : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_fs_mkdir_all(const char* path) {
  try {
    if (path == nullptr || path[0] == '\0' || boost_perm_check_fs() == 0) return 0;
    std::error_code ec;
    fs::create_directories(path_from_utf8(path), ec);
    return ec ? 0 : 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_fs_rmdir(const char* path) {
  try {
    if (path == nullptr || path[0] == '\0' || boost_perm_check_fs() == 0) return 0;
    std::error_code ec;
    return fs::remove(path_from_utf8(path), ec) && !ec ? 1 : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_fs_rmdir_all(const char* path) {
  try {
    if (path == nullptr || path[0] == '\0' || boost_perm_check_fs() == 0) return 0;
    std::error_code ec;
    const auto removed = fs::remove_all(path_from_utf8(path), ec);
    return (!ec && removed > 0U) ? 1 : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API size_t boost_fs_list_dir(const char* dir_path, char* out_buf, size_t out_cap) {
  try {
    if (out_buf != nullptr && out_cap > 0U) out_buf[0] = '\0';
    if (dir_path == nullptr || dir_path[0] == '\0' || boost_perm_check_fs() == 0) return 0U;
    std::error_code ec;
    std::vector<std::string> names;
    for (const auto& entry : fs::directory_iterator(path_from_utf8(dir_path), ec)) {
      if (ec) break;
      names.push_back(path_to_utf8(entry.path().filename()));
    }
    std::sort(names.begin(), names.end());
    std::string joined;
    for (size_t i = 0U; i < names.size(); ++i) {
      if (i > 0U) joined.push_back('\n');
      joined += names[i];
    }
    return copy_out_str(joined, out_buf, out_cap);
  } catch (...) {
    return 0U;
  }
}

BOOST_STDLIB_API int32_t boost_fs_list_count(const char* dir_path) {
  try {
    if (dir_path == nullptr || dir_path[0] == '\0' || boost_perm_check_fs() == 0) return -1;
    std::error_code ec;
    int32_t count = 0;
    for (const auto& entry : fs::directory_iterator(path_from_utf8(dir_path), ec)) {
      (void)entry;
      if (ec) return -1;
      ++count;
    }
    return ec ? -1 : count;
  } catch (...) {
    return -1;
  }
}

BOOST_STDLIB_API size_t boost_fs_cwd(char* out_buf, size_t out_cap) {
  try {
    if (boost_perm_check_fs() == 0) {
      if (out_buf != nullptr && out_cap > 0U) out_buf[0] = '\0';
      return 0U;
    }
    std::error_code ec;
    const fs::path p = fs::current_path(ec);
    if (ec) return 0U;
    return copy_out_str(path_to_utf8(p), out_buf, out_cap);
  } catch (...) {
    return 0U;
  }
}

BOOST_STDLIB_API int32_t boost_fs_set_cwd(const char* path) {
  try {
    if (path == nullptr || path[0] == '\0' || boost_perm_check_fs() == 0) return 0;
    std::error_code ec;
    fs::current_path(path_from_utf8(path), ec);
    return ec ? 0 : 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API size_t boost_fs_temp_dir(char* out_buf, size_t out_cap) {
  try {
    std::error_code ec;
    const fs::path p = fs::temp_directory_path(ec);
    if (ec) return 0U;
    return copy_out_str(path_to_utf8(p), out_buf, out_cap);
  } catch (...) {
    return 0U;
  }
}

BOOST_STDLIB_API size_t boost_fs_home_dir(char* out_buf, size_t out_cap) {
  try {
    wchar_t buf[32768]{};
    DWORD n = ::GetEnvironmentVariableW(L"USERPROFILE", buf, 32768U);
    if (n == 0U) {
      n = ::GetEnvironmentVariableW(L"HOME", buf, 32768U);
    }
    if (n == 0U || n >= 32768U) {
      if (out_buf != nullptr && out_cap > 0U) out_buf[0] = '\0';
      return 0U;
    }
    return copy_out_str(wide_to_utf8(std::wstring(buf, n)), out_buf, out_cap);
  } catch (...) {
    return 0U;
  }
}

BOOST_STDLIB_API int64_t boost_fs_mtime_unix(const char* path) {
  try {
    if (path == nullptr || path[0] == '\0' || boost_perm_check_fs() == 0) return -1;
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    const std::wstring wpath = utf8_to_wide(path);
    if (::GetFileAttributesExW(wpath.c_str(), GetFileExInfoStandard, &fad) == FALSE) {
      return -1;
    }
    ULARGE_INTEGER uli{};
    uli.LowPart = fad.ftLastWriteTime.dwLowDateTime;
    uli.HighPart = fad.ftLastWriteTime.dwHighDateTime;
    // Windows FILETIME (1601) -> Unix Epoch (1970) dönüşümü: 11644473600 saniye ofset.
    constexpr uint64_t WINDOWS_TO_UNIX_EPOCH_100NS = 116444736000000000ULL;
    if (uli.QuadPart < WINDOWS_TO_UNIX_EPOCH_100NS) return 0;
    return static_cast<int64_t>((uli.QuadPart - WINDOWS_TO_UNIX_EPOCH_100NS) / 10000000ULL);
  } catch (...) {
    return -1;
  }
}

BOOST_STDLIB_API int32_t boost_fs_touch(const char* path) {
  try {
    if (path == nullptr || path[0] == '\0' || boost_perm_check_fs() == 0) return 0;
    const std::wstring wpath = utf8_to_wide(path);
    HANDLE h = ::CreateFileW(wpath.c_str(), FILE_WRITE_ATTRIBUTES,
                             FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                             OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return 0;
    FILETIME ft{};
    ::GetSystemTimeAsFileTime(&ft);
    const BOOL ok = ::SetFileTime(h, nullptr, nullptr, &ft);
    ::CloseHandle(h);
    return ok != FALSE ? 1 : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API size_t boost_fs_read_line(const char* path, int32_t line_index, char* out_buf,
                                           size_t out_cap) {
  try {
    if (out_buf != nullptr && out_cap > 0U) out_buf[0] = '\0';
    if (path == nullptr || line_index < 0 || boost_perm_check_fs() == 0) return 0U;
    std::ifstream ifs(path_from_utf8(path));
    if (!ifs.is_open()) return 0U;
    std::string line;
    int32_t cur = 0;
    while (std::getline(ifs, line)) {
      if (!line.empty() && line.back() == '\r') line.pop_back();
      if (cur == line_index) {
        return copy_out_str(line, out_buf, out_cap);
      }
      ++cur;
    }
    return 0U;
  } catch (...) {
    return 0U;
  }
}

/* ============================================================================
 * Yol (Path) İşlemleri (15)
 * ============================================================================ */

BOOST_STDLIB_API size_t boost_path_join(const char* a, const char* b, char* out_buf,
                                        size_t out_cap) {
  try {
    fs::path p = path_from_utf8(a);
    if (b != nullptr && b[0] != '\0') p /= path_from_utf8(b);
    return copy_out_str(path_to_utf8(p), out_buf, out_cap);
  } catch (...) {
    return 0U;
  }
}

BOOST_STDLIB_API size_t boost_path_normalize(const char* path, char* out_buf, size_t out_cap) {
  try {
    return copy_out_str(path_to_utf8(path_from_utf8(path).lexically_normal()), out_buf, out_cap);
  } catch (...) {
    return 0U;
  }
}

BOOST_STDLIB_API size_t boost_path_dirname(const char* path, char* out_buf, size_t out_cap) {
  try {
    return copy_out_str(path_to_utf8(path_from_utf8(path).parent_path()), out_buf, out_cap);
  } catch (...) {
    return 0U;
  }
}

BOOST_STDLIB_API size_t boost_path_basename(const char* path, char* out_buf, size_t out_cap) {
  try {
    return copy_out_str(path_to_utf8(path_from_utf8(path).filename()), out_buf, out_cap);
  } catch (...) {
    return 0U;
  }
}

BOOST_STDLIB_API size_t boost_path_stem(const char* path, char* out_buf, size_t out_cap) {
  try {
    return copy_out_str(path_to_utf8(path_from_utf8(path).stem()), out_buf, out_cap);
  } catch (...) {
    return 0U;
  }
}

BOOST_STDLIB_API size_t boost_path_ext(const char* path, char* out_buf, size_t out_cap) {
  try {
    return copy_out_str(path_to_utf8(path_from_utf8(path).extension()), out_buf, out_cap);
  } catch (...) {
    return 0U;
  }
}

BOOST_STDLIB_API size_t boost_path_replace_ext(const char* path, const char* new_ext, char* out_buf,
                                               size_t out_cap) {
  try {
    fs::path p = path_from_utf8(path);
    p.replace_extension(path_from_utf8(new_ext));
    return copy_out_str(path_to_utf8(p), out_buf, out_cap);
  } catch (...) {
    return 0U;
  }
}

BOOST_STDLIB_API int32_t boost_path_is_abs(const char* path) {
  try {
    if (path == nullptr || path[0] == '\0') return 0;
    return path_from_utf8(path).is_absolute() ? 1 : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_path_has_ext(const char* path, const char* ext) {
  try {
    if (path == nullptr || ext == nullptr) return 0;
    const std::string actual = path_to_utf8(path_from_utf8(path).extension());
    std::string target(ext);
    if (!target.empty() && target[0] != '.') target.insert(target.begin(), '.');
    return iequals_ascii(actual, target) ? 1 : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API size_t boost_path_to_slash(const char* path, char* out_buf, size_t out_cap) {
  try {
    std::string s = (path != nullptr) ? path : "";
    std::replace(s.begin(), s.end(), '\\', '/');
    return copy_out_str(s, out_buf, out_cap);
  } catch (...) {
    return 0U;
  }
}

BOOST_STDLIB_API size_t boost_path_to_backslash(const char* path, char* out_buf, size_t out_cap) {
  try {
    std::string s = (path != nullptr) ? path : "";
    std::replace(s.begin(), s.end(), '/', '\\');
    return copy_out_str(s, out_buf, out_cap);
  } catch (...) {
    return 0U;
  }
}

BOOST_STDLIB_API size_t boost_path_abs(const char* path, char* out_buf, size_t out_cap) {
  try {
    std::error_code ec;
    const fs::path p = fs::absolute(path_from_utf8(path), ec);
    if (ec) return 0U;
    return copy_out_str(path_to_utf8(p), out_buf, out_cap);
  } catch (...) {
    return 0U;
  }
}

BOOST_STDLIB_API size_t boost_path_relative(const char* path, const char* base, char* out_buf,
                                            size_t out_cap) {
  try {
    std::error_code ec;
    const fs::path p = fs::relative(path_from_utf8(path), path_from_utf8(base), ec);
    if (ec) return 0U;
    return copy_out_str(path_to_utf8(p), out_buf, out_cap);
  } catch (...) {
    return 0U;
  }
}

BOOST_STDLIB_API size_t boost_path_split_root(const char* path, char* out_buf, size_t out_cap) {
  try {
    return copy_out_str(path_to_utf8(path_from_utf8(path).root_path()), out_buf, out_cap);
  } catch (...) {
    return 0U;
  }
}

BOOST_STDLIB_API int32_t boost_path_is_valid_name(const char* filename) {
  try {
    if (filename == nullptr || filename[0] == '\0') return 0;
    const std::string_view sv(filename);
    if (sv == "." || sv == "..") return 0;
    if (sv.back() == ' ' || sv.back() == '.') return 0;
    for (unsigned char c : sv) {
      if (c < 0x20U || c == '<' || c == '>' || c == ':' || c == '"' || c == '/' || c == '\\' ||
          c == '|' || c == '?' || c == '*') {
        return 0;
      }
    }
    return 1;
  } catch (...) {
    return 0;
  }
}

/* ============================================================================
 * Ortam Değişkenleri (10)
 * ============================================================================ */

BOOST_STDLIB_API size_t boost_env_get(const char* name, char* out_buf, size_t out_cap) {
  try {
    if (out_buf != nullptr && out_cap > 0U) out_buf[0] = '\0';
    if (name == nullptr || name[0] == '\0' || boost_perm_check_env() == 0) return 0U;
    const std::wstring wname = utf8_to_wide(name);
    const DWORD needed = ::GetEnvironmentVariableW(wname.c_str(), nullptr, 0U);
    if (needed == 0U) return 0U;
    std::wstring val(needed, L'\0');
    const DWORD written = ::GetEnvironmentVariableW(wname.c_str(), val.data(), needed);
    if (written == 0U) return 0U;
    val.resize(written);
    return copy_out_str(wide_to_utf8(val), out_buf, out_cap);
  } catch (...) {
    return 0U;
  }
}

BOOST_STDLIB_API int32_t boost_env_set(const char* name, const char* value) {
  try {
    if (name == nullptr || name[0] == '\0' || boost_perm_check_env() == 0) return 0;
    const std::wstring wname = utf8_to_wide(name);
    const std::wstring wval = utf8_to_wide(value != nullptr ? value : "");
    return ::SetEnvironmentVariableW(wname.c_str(), wval.c_str()) != FALSE ? 1 : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_env_unset(const char* name) {
  try {
    if (name == nullptr || name[0] == '\0' || boost_perm_check_env() == 0) return 0;
    const std::wstring wname = utf8_to_wide(name);
    return ::SetEnvironmentVariableW(wname.c_str(), nullptr) != FALSE ? 1 : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_env_has(const char* name) {
  try {
    if (name == nullptr || name[0] == '\0' || boost_perm_check_env() == 0) return 0;
    const std::wstring wname = utf8_to_wide(name);
    return ::GetEnvironmentVariableW(wname.c_str(), nullptr, 0U) > 0U ? 1 : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API size_t boost_env_expand(const char* input, char* out_buf, size_t out_cap) {
  try {
    if (out_buf != nullptr && out_cap > 0U) out_buf[0] = '\0';
    if (input == nullptr || boost_perm_check_env() == 0) return 0U;
    const std::wstring win = utf8_to_wide(input);
    const DWORD needed = ::ExpandEnvironmentStringsW(win.c_str(), nullptr, 0U);
    if (needed == 0U) return 0U;
    std::wstring wout(needed, L'\0');
    const DWORD written = ::ExpandEnvironmentStringsW(win.c_str(), wout.data(), needed);
    if (written == 0U) return 0U;
    if (written > 0U && wout[written - 1U] == L'\0') {
      wout.resize(written - 1U);
    } else {
      wout.resize(written);
    }
    return copy_out_str(wide_to_utf8(wout), out_buf, out_cap);
  } catch (...) {
    return 0U;
  }
}

BOOST_STDLIB_API size_t boost_env_user_name(char* out_buf, size_t out_cap) {
  try {
    wchar_t buf[512]{};
    DWORD len = 512U;
    if (::GetUserNameW(buf, &len) == FALSE || len == 0U) return 0U;
    return copy_out_str(wide_to_utf8(std::wstring(buf, len - 1U)), out_buf, out_cap);
  } catch (...) {
    return 0U;
  }
}

BOOST_STDLIB_API size_t boost_env_computer_name(char* out_buf, size_t out_cap) {
  try {
    wchar_t buf[512]{};
    DWORD len = 512U;
    if (::GetComputerNameW(buf, &len) == FALSE) return 0U;
    return copy_out_str(wide_to_utf8(std::wstring(buf, len)), out_buf, out_cap);
  } catch (...) {
    return 0U;
  }
}

BOOST_STDLIB_API size_t boost_env_exe_path(char* out_buf, size_t out_cap) {
  try {
    std::wstring buf(32768U, L'\0');
    const DWORD len = ::GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
    if (len == 0U) return 0U;
    buf.resize(len);
    return copy_out_str(wide_to_utf8(buf), out_buf, out_cap);
  } catch (...) {
    return 0U;
  }
}

BOOST_STDLIB_API size_t boost_env_exe_dir(char* out_buf, size_t out_cap) {
  try {
    std::wstring buf(32768U, L'\0');
    const DWORD len = ::GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
    if (len == 0U) return 0U;
    buf.resize(len);
    return copy_out_str(path_to_utf8(fs::path(buf).parent_path()), out_buf, out_cap);
  } catch (...) {
    return 0U;
  }
}

BOOST_STDLIB_API int32_t boost_env_count(void) {
  try {
    if (boost_perm_check_env() == 0) return 0;
    ScopedEnvBlock block;
    const wchar_t* p = block.get();
    if (p == nullptr) return 0;
    int32_t count = 0;
    while (*p != L'\0') {
      if (*p != L'=') ++count;
      p += std::wcslen(p) + 1U;
    }
    return count;
  } catch (...) {
    return 0;
  }
}

/* ============================================================================
 * Sistem ve Donanım Bilgisi (15)
 * ============================================================================ */

BOOST_STDLIB_API size_t boost_sys_os_name(char* out_buf, size_t out_cap) {
  try {
    return copy_out_str("Windows", out_buf, out_cap);
  } catch (...) {
    return 0U;
  }
}

BOOST_STDLIB_API size_t boost_sys_arch_name(char* out_buf, size_t out_cap) {
  try {
#if defined(_M_X64) || defined(__x86_64__)
    return copy_out_str("x86_64", out_buf, out_cap);
#elif defined(_M_ARM64) || defined(__aarch64__)
    return copy_out_str("arm64", out_buf, out_cap);
#else
    return copy_out_str("x86", out_buf, out_cap);
#endif
  } catch (...) {
    return 0U;
  }
}

BOOST_STDLIB_API int32_t boost_sys_cpu_cores(void) {
  try {
    SYSTEM_INFO si{};
    ::GetSystemInfo(&si);
    return static_cast<int32_t>(si.dwNumberOfProcessors);
  } catch (...) {
    return 1;
  }
}

BOOST_STDLIB_API uint64_t boost_sys_ram_total_mb(void) {
  try {
    MEMORYSTATUSEX ms{};
    ms.dwLength = sizeof(ms);
    if (::GlobalMemoryStatusEx(&ms) == FALSE) return 0ULL;
    return ms.ullTotalPhys / (1024ULL * 1024ULL);
  } catch (...) {
    return 0ULL;
  }
}

BOOST_STDLIB_API uint64_t boost_sys_ram_avail_mb(void) {
  try {
    MEMORYSTATUSEX ms{};
    ms.dwLength = sizeof(ms);
    if (::GlobalMemoryStatusEx(&ms) == FALSE) return 0ULL;
    return ms.ullAvailPhys / (1024ULL * 1024ULL);
  } catch (...) {
    return 0ULL;
  }
}

BOOST_STDLIB_API uint32_t boost_sys_pid(void) {
  return static_cast<uint32_t>(::GetCurrentProcessId());
}

BOOST_STDLIB_API uint32_t boost_sys_tid(void) {
  return static_cast<uint32_t>(::GetCurrentThreadId());
}

BOOST_STDLIB_API uint64_t boost_sys_uptime_ms(void) {
  return static_cast<uint64_t>(::GetTickCount64());
}

BOOST_STDLIB_API int32_t boost_sys_is_admin(void) {
  try {
    SID_IDENTIFIER_AUTHORITY nt_auth = SECURITY_NT_AUTHORITY;
    PSID admin_group = nullptr;
    if (::AllocateAndInitializeSid(&nt_auth, 2, SECURITY_BUILTIN_DOMAIN_RID,
                                   DOMAIN_ALIAS_RID_ADMINS, 0, 0, 0, 0, 0, 0,
                                   &admin_group) == FALSE) {
      return 0;
    }
    BOOL is_member = FALSE;
    const BOOL ok = ::CheckTokenMembership(nullptr, admin_group, &is_member);
    ::FreeSid(admin_group);
    return (ok != FALSE && is_member != FALSE) ? 1 : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_sys_is_64bit(void) {
  return sizeof(void*) == 8U ? 1 : 0;
}

BOOST_STDLIB_API uint32_t boost_sys_page_size(void) {
  SYSTEM_INFO si{};
  ::GetSystemInfo(&si);
  return static_cast<uint32_t>(si.dwPageSize);
}

BOOST_STDLIB_API uint64_t boost_sys_disk_free_mb(const char* path) {
  try {
    const std::wstring wpath = utf8_to_wide((path != nullptr && path[0] != '\0') ? path : "C:\\");
    ULARGE_INTEGER free_avail{}, total{}, free_total{};
    if (::GetDiskFreeSpaceExW(wpath.c_str(), &free_avail, &total, &free_total) == FALSE) {
      return 0ULL;
    }
    return free_avail.QuadPart / (1024ULL * 1024ULL);
  } catch (...) {
    return 0ULL;
  }
}

BOOST_STDLIB_API uint64_t boost_sys_disk_total_mb(const char* path) {
  try {
    const std::wstring wpath = utf8_to_wide((path != nullptr && path[0] != '\0') ? path : "C:\\");
    ULARGE_INTEGER free_avail{}, total{}, free_total{};
    if (::GetDiskFreeSpaceExW(wpath.c_str(), &free_avail, &total, &free_total) == FALSE) {
      return 0ULL;
    }
    return total.QuadPart / (1024ULL * 1024ULL);
  } catch (...) {
    return 0ULL;
  }
}

BOOST_STDLIB_API void boost_sys_sleep_ms(uint32_t ms) {
  ::Sleep(ms);
}

BOOST_STDLIB_API uint32_t boost_sys_last_error(void) {
  return static_cast<uint32_t>(::GetLastError());
}

/* ============================================================================
 * Zaman ve Yüksek Çözünürlüklü Monotonik Sayaç (15)
 * ============================================================================ */

BOOST_STDLIB_API int64_t boost_time_unix_sec(void) {
  const auto now = std::chrono::system_clock::now().time_since_epoch();
  return std::chrono::duration_cast<std::chrono::seconds>(now).count();
}

BOOST_STDLIB_API int64_t boost_time_unix_ms(void) {
  const auto now = std::chrono::system_clock::now().time_since_epoch();
  return std::chrono::duration_cast<std::chrono::milliseconds>(now).count();
}

BOOST_STDLIB_API int64_t boost_time_unix_us(void) {
  const auto now = std::chrono::system_clock::now().time_since_epoch();
  return std::chrono::duration_cast<std::chrono::microseconds>(now).count();
}

BOOST_STDLIB_API int64_t boost_time_monotonic_ms(void) {
  const auto now = std::chrono::steady_clock::now().time_since_epoch();
  return std::chrono::duration_cast<std::chrono::milliseconds>(now).count();
}

BOOST_STDLIB_API int64_t boost_time_monotonic_us(void) {
  const auto now = std::chrono::steady_clock::now().time_since_epoch();
  return std::chrono::duration_cast<std::chrono::microseconds>(now).count();
}

BOOST_STDLIB_API int64_t boost_time_monotonic_ns(void) {
  const auto now = std::chrono::steady_clock::now().time_since_epoch();
  return std::chrono::duration_cast<std::chrono::nanoseconds>(now).count();
}

BOOST_STDLIB_API int32_t boost_time_year(void) {
  SYSTEMTIME st{};
  ::GetLocalTime(&st);
  return static_cast<int32_t>(st.wYear);
}

BOOST_STDLIB_API int32_t boost_time_month(void) {
  SYSTEMTIME st{};
  ::GetLocalTime(&st);
  return static_cast<int32_t>(st.wMonth);
}

BOOST_STDLIB_API int32_t boost_time_day(void) {
  SYSTEMTIME st{};
  ::GetLocalTime(&st);
  return static_cast<int32_t>(st.wDay);
}

BOOST_STDLIB_API int32_t boost_time_hour(void) {
  SYSTEMTIME st{};
  ::GetLocalTime(&st);
  return static_cast<int32_t>(st.wHour);
}

BOOST_STDLIB_API int32_t boost_time_minute(void) {
  SYSTEMTIME st{};
  ::GetLocalTime(&st);
  return static_cast<int32_t>(st.wMinute);
}

BOOST_STDLIB_API int32_t boost_time_second(void) {
  SYSTEMTIME st{};
  ::GetLocalTime(&st);
  return static_cast<int32_t>(st.wSecond);
}

BOOST_STDLIB_API int32_t boost_time_weekday(void) {
  SYSTEMTIME st{};
  ::GetLocalTime(&st);
  return static_cast<int32_t>(st.wDayOfWeek);
}

BOOST_STDLIB_API size_t boost_time_format_iso8601(char* out_buf, size_t out_cap) {
  try {
    SYSTEMTIME st{};
    ::GetSystemTime(&st);
    char iso[64]{};
    std::snprintf(iso, sizeof(iso), "%04u-%02u-%02uT%02u:%02u:%02uZ",
                  static_cast<unsigned int>(st.wYear), static_cast<unsigned int>(st.wMonth),
                  static_cast<unsigned int>(st.wDay), static_cast<unsigned int>(st.wHour),
                  static_cast<unsigned int>(st.wMinute), static_cast<unsigned int>(st.wSecond));
    return copy_out_str(iso, out_buf, out_cap);
  } catch (...) {
    return 0U;
  }
}

BOOST_STDLIB_API double boost_time_stopwatch_delta_ms(int64_t start_us) {
  const int64_t now_us = boost_time_monotonic_us();
  return static_cast<double>(now_us - start_us) / 1000.0;
}

/* ============================================================================
 * JSON Yardımcıları (15)
 * ============================================================================ */

BOOST_STDLIB_API int32_t boost_json_validate(const char* json) {
  try {
    if (json == nullptr) return 0;
    JsonCursor c{json, std::strlen(json), 0U};
    if (!json_parse_value(c, 0)) return 0;
    c.skip_ws();
    return c.eof() ? 1 : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API size_t boost_json_get_string(const char* json, const char* key, char* out_buf,
                                              size_t out_cap) {
  try {
    if (out_buf != nullptr && out_cap > 0U) out_buf[0] = '\0';
    size_t vs = 0U, ve = 0U;
    if (!json_find_key_value_span(json, key, vs, ve)) return 0U;
    JsonCursor c{json + vs, ve - vs, 0U};
    std::string decoded;
    if (!json_parse_string(c, &decoded)) return 0U;
    return copy_out_str(decoded, out_buf, out_cap);
  } catch (...) {
    return 0U;
  }
}

BOOST_STDLIB_API int32_t boost_json_get_i64(const char* json, const char* key, int64_t* out_val) {
  try {
    if (out_val == nullptr) return 0;
    size_t vs = 0U, ve = 0U;
    if (!json_find_key_value_span(json, key, vs, ve)) return 0;
    const std::string tok(json + vs, ve - vs);
    char* endp = nullptr;
    const long long v = std::strtoll(tok.c_str(), &endp, 10);
    if (endp == tok.c_str() || *endp != '\0') return 0;
    *out_val = static_cast<int64_t>(v);
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_json_get_f64(const char* json, const char* key, double* out_val) {
  try {
    if (out_val == nullptr) return 0;
    size_t vs = 0U, ve = 0U;
    if (!json_find_key_value_span(json, key, vs, ve)) return 0;
    const std::string tok(json + vs, ve - vs);
    char* endp = nullptr;
    const double v = std::strtod(tok.c_str(), &endp);
    if (endp == tok.c_str() || *endp != '\0') return 0;
    *out_val = v;
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_json_get_bool(const char* json, const char* key, int32_t* out_val) {
  try {
    if (out_val == nullptr) return 0;
    size_t vs = 0U, ve = 0U;
    if (!json_find_key_value_span(json, key, vs, ve)) return 0;
    const std::string_view sv(json + vs, ve - vs);
    if (sv == "true") {
      *out_val = 1;
      return 1;
    }
    if (sv == "false") {
      *out_val = 0;
      return 1;
    }
    return 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_json_has_key(const char* json, const char* key) {
  try {
    size_t vs = 0U, ve = 0U;
    return json_find_key_value_span(json, key, vs, ve) ? 1 : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_json_type_of(const char* json, const char* key) {
  try {
    size_t vs = 0U, ve = 0U;
    if (!json_find_key_value_span(json, key, vs, ve) || vs >= ve) return 0;
    const char ch = json[vs];
    if (ch == 'n') return 1;  // null
    if (ch == 't' || ch == 'f') return 2;  // bool
    if (ch == '-' || (ch >= '0' && ch <= '9')) return 3;  // number
    if (ch == '"') return 4;  // string
    if (ch == '[') return 5;  // array
    if (ch == '{') return 6;  // object
    return 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_json_array_len(const char* json_array) {
  try {
    std::vector<std::pair<size_t, size_t>> spans;
    if (!json_collect_array_spans(json_array, spans)) return -1;
    return static_cast<int32_t>(spans.size());
  } catch (...) {
    return -1;
  }
}

BOOST_STDLIB_API size_t boost_json_array_get_str(const char* json_array, int32_t index,
                                                 char* out_buf, size_t out_cap) {
  try {
    if (out_buf != nullptr && out_cap > 0U) out_buf[0] = '\0';
    if (index < 0) return 0U;
    std::vector<std::pair<size_t, size_t>> spans;
    if (!json_collect_array_spans(json_array, spans)) return 0U;
    const size_t idx = static_cast<size_t>(index);
    if (idx >= spans.size()) return 0U;
    const auto [s, e] = spans[idx];
    JsonCursor c{json_array + s, e - s, 0U};
    std::string decoded;
    if (!json_parse_string(c, &decoded)) return 0U;
    return copy_out_str(decoded, out_buf, out_cap);
  } catch (...) {
    return 0U;
  }
}

BOOST_STDLIB_API int32_t boost_json_array_get_i64(const char* json_array, int32_t index,
                                                  int64_t* out_val) {
  try {
    if (out_val == nullptr || index < 0) return 0;
    std::vector<std::pair<size_t, size_t>> spans;
    if (!json_collect_array_spans(json_array, spans)) return 0;
    const size_t idx = static_cast<size_t>(index);
    if (idx >= spans.size()) return 0;
    const auto [s, e] = spans[idx];
    const std::string tok(json_array + s, e - s);
    char* endp = nullptr;
    const long long v = std::strtoll(tok.c_str(), &endp, 10);
    if (endp == tok.c_str() || *endp != '\0') return 0;
    *out_val = static_cast<int64_t>(v);
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API size_t boost_json_escape(const char* raw, char* out_buf, size_t out_cap) {
  try {
    return copy_out_str(json_escape_str(raw), out_buf, out_cap);
  } catch (...) {
    return 0U;
  }
}

BOOST_STDLIB_API size_t boost_json_build_kv_str(const char* key, const char* val, char* out_buf,
                                                size_t out_cap) {
  try {
    const std::string res = "\"" + json_escape_str(key) + "\":\"" + json_escape_str(val) + "\"";
    return copy_out_str(res, out_buf, out_cap);
  } catch (...) {
    return 0U;
  }
}

BOOST_STDLIB_API size_t boost_json_build_kv_i64(const char* key, int64_t val, char* out_buf,
                                                size_t out_cap) {
  try {
    const std::string res = "\"" + json_escape_str(key) + "\":" + std::to_string(val);
    return copy_out_str(res, out_buf, out_cap);
  } catch (...) {
    return 0U;
  }
}

BOOST_STDLIB_API size_t boost_json_build_kv_f64(const char* key, double val, char* out_buf,
                                                size_t out_cap) {
  try {
    std::ostringstream oss;
    oss << "\"" << json_escape_str(key) << "\":" << std::setprecision(15) << val;
    return copy_out_str(oss.str(), out_buf, out_cap);
  } catch (...) {
    return 0U;
  }
}

BOOST_STDLIB_API size_t boost_json_minify(const char* json, char* out_buf, size_t out_cap) {
  try {
    if (json == nullptr) {
      if (out_buf != nullptr && out_cap > 0U) out_buf[0] = '\0';
      return 0U;
    }
    std::string out;
    bool in_str = false;
    bool esc = false;
    for (const char* p = json; *p != '\0'; ++p) {
      const char ch = *p;
      if (in_str) {
        out.push_back(ch);
        if (esc) {
          esc = false;
        } else if (ch == '\\') {
          esc = true;
        } else if (ch == '"') {
          in_str = false;
        }
      } else {
        if (ch == '"') {
          in_str = true;
          out.push_back(ch);
        } else if (ch != ' ' && ch != '\t' && ch != '\r' && ch != '\n') {
          out.push_back(ch);
        }
      }
    }
    return copy_out_str(out, out_buf, out_cap);
  } catch (...) {
    return 0U;
  }
}

/* ============================================================================
 * INI Yapılandırma İşlemleri (10)
 * ============================================================================ */

BOOST_STDLIB_API size_t boost_ini_get_str(const char* ini_text, const char* section,
                                          const char* key, char* out_buf, size_t out_cap) {
  try {
    if (out_buf != nullptr && out_cap > 0U) out_buf[0] = '\0';
    std::string val;
    if (!ini_lookup(ini_text, section, key, val)) return 0U;
    return copy_out_str(val, out_buf, out_cap);
  } catch (...) {
    return 0U;
  }
}

BOOST_STDLIB_API int32_t boost_ini_get_i64(const char* ini_text, const char* section,
                                           const char* key, int64_t* out_val) {
  try {
    if (out_val == nullptr) return 0;
    std::string val;
    if (!ini_lookup(ini_text, section, key, val)) return 0;
    char* endp = nullptr;
    const long long v = std::strtoll(val.c_str(), &endp, 10);
    if (endp == val.c_str() || *endp != '\0') return 0;
    *out_val = static_cast<int64_t>(v);
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_ini_get_f64(const char* ini_text, const char* section,
                                           const char* key, double* out_val) {
  try {
    if (out_val == nullptr) return 0;
    std::string val;
    if (!ini_lookup(ini_text, section, key, val)) return 0;
    char* endp = nullptr;
    const double v = std::strtod(val.c_str(), &endp);
    if (endp == val.c_str() || *endp != '\0') return 0;
    *out_val = v;
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_ini_get_bool(const char* ini_text, const char* section,
                                            const char* key, int32_t* out_val) {
  try {
    if (out_val == nullptr) return 0;
    std::string val;
    if (!ini_lookup(ini_text, section, key, val)) return 0;
    if (iequals_ascii(val, "true") || iequals_ascii(val, "yes") || iequals_ascii(val, "on") ||
        val == "1") {
      *out_val = 1;
      return 1;
    }
    if (iequals_ascii(val, "false") || iequals_ascii(val, "no") || iequals_ascii(val, "off") ||
        val == "0") {
      *out_val = 0;
      return 1;
    }
    return 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_ini_has_key(const char* ini_text, const char* section,
                                           const char* key) {
  try {
    std::string dummy;
    return ini_lookup(ini_text, section, key, dummy) ? 1 : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_ini_has_section(const char* ini_text, const char* section) {
  try {
    if (ini_text == nullptr || section == nullptr) return 0;
    const std::string target(section);
    std::istringstream iss(ini_text);
    std::string line;
    while (std::getline(iss, line)) {
      std::string t = trim_copy(line);
      if (t.size() >= 2U && t.front() == '[' && t.back() == ']') {
        const std::string sec = trim_copy(std::string_view(t).substr(1U, t.size() - 2U));
        if (iequals_ascii(sec, target)) return 1;
      }
    }
    return 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API size_t boost_ini_set_str(const char* ini_text, const char* section,
                                          const char* key, const char* value, char* out_buf,
                                          size_t out_cap) {
  try {
    if (key == nullptr || key[0] == '\0') return 0U;
    const std::string target_sec = (section != nullptr) ? section : "";
    const std::string target_key(key);
    const std::string target_val = (value != nullptr) ? value : "";

    std::vector<std::string> lines;
    if (ini_text != nullptr) {
      std::istringstream iss(ini_text);
      std::string ln;
      while (std::getline(iss, ln)) {
        if (!ln.empty() && ln.back() == '\r') ln.pop_back();
        lines.push_back(std::move(ln));
      }
    }

    std::string cur_sec;
    bool replaced = false;
    int target_sec_end_idx = -1;
    for (size_t i = 0U; i < lines.size(); ++i) {
      const std::string t = trim_copy(lines[i]);
      if (t.size() >= 2U && t.front() == '[' && t.back() == ']') {
        cur_sec = trim_copy(std::string_view(t).substr(1U, t.size() - 2U));
        if (iequals_ascii(cur_sec, target_sec)) {
          target_sec_end_idx = static_cast<int>(i);
        }
        continue;
      }
      if (iequals_ascii(cur_sec, target_sec)) {
        target_sec_end_idx = static_cast<int>(i);
        const size_t eq = t.find('=');
        if (eq != std::string::npos) {
          const std::string k = trim_copy(std::string_view(t).substr(0U, eq));
          if (iequals_ascii(k, target_key)) {
            lines[i] = target_key + "=" + target_val;
            replaced = true;
            break;
          }
        }
      }
    }

    if (!replaced) {
      if (target_sec_end_idx >= 0) {
        lines.insert(lines.begin() + target_sec_end_idx + 1, target_key + "=" + target_val);
      } else {
        if (!target_sec.empty()) lines.push_back("[" + target_sec + "]");
        lines.push_back(target_key + "=" + target_val);
      }
    }

    std::string result;
    for (size_t i = 0U; i < lines.size(); ++i) {
      if (i > 0U) result.push_back('\n');
      result += lines[i];
    }
    return copy_out_str(result, out_buf, out_cap);
  } catch (...) {
    return 0U;
  }
}

BOOST_STDLIB_API size_t boost_ini_remove_key(const char* ini_text, const char* section,
                                             const char* key, char* out_buf, size_t out_cap) {
  try {
    if (ini_text == nullptr || key == nullptr) return 0U;
    const std::string target_sec = (section != nullptr) ? section : "";
    const std::string target_key(key);

    std::istringstream iss(ini_text);
    std::string ln;
    std::string cur_sec;
    std::string result;
    bool first = true;
    while (std::getline(iss, ln)) {
      if (!ln.empty() && ln.back() == '\r') ln.pop_back();
      const std::string t = trim_copy(ln);
      if (t.size() >= 2U && t.front() == '[' && t.back() == ']') {
        cur_sec = trim_copy(std::string_view(t).substr(1U, t.size() - 2U));
      } else if (iequals_ascii(cur_sec, target_sec)) {
        const size_t eq = t.find('=');
        if (eq != std::string::npos) {
          const std::string k = trim_copy(std::string_view(t).substr(0U, eq));
          if (iequals_ascii(k, target_key)) {
            continue;
          }
        }
      }
      if (!first) result.push_back('\n');
      result += ln;
      first = false;
    }
    return copy_out_str(result, out_buf, out_cap);
  } catch (...) {
    return 0U;
  }
}

BOOST_STDLIB_API int32_t boost_ini_section_count(const char* ini_text) {
  try {
    if (ini_text == nullptr) return 0;
    std::istringstream iss(ini_text);
    std::string line;
    int32_t count = 0;
    while (std::getline(iss, line)) {
      const std::string t = trim_copy(line);
      if (t.size() >= 2U && t.front() == '[' && t.back() == ']') {
        ++count;
      }
    }
    return count;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_ini_key_count(const char* ini_text, const char* section) {
  try {
    if (ini_text == nullptr) return 0;
    const std::string target_sec = (section != nullptr) ? section : "";
    const auto entries = parse_ini_entries(ini_text);
    int32_t count = 0;
    for (const auto& e : entries) {
      if (iequals_ascii(e.section, target_sec)) ++count;
    }
    return count;
  } catch (...) {
    return 0;
  }
}

/* ============================================================================
 * CSV Tablo İşlemleri (10)
 * ============================================================================ */

BOOST_STDLIB_API int32_t boost_csv_row_count(const char* csv_text) {
  try {
    return static_cast<int32_t>(parse_csv_table(csv_text).size());
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_csv_col_count(const char* csv_text, int32_t row) {
  try {
    if (row < 0) return 0;
    const auto table = parse_csv_table(csv_text);
    const size_t r = static_cast<size_t>(row);
    return (r < table.size()) ? static_cast<int32_t>(table[r].size()) : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API size_t boost_csv_get_cell(const char* csv_text, int32_t row, int32_t col,
                                           char* out_buf, size_t out_cap) {
  try {
    if (out_buf != nullptr && out_cap > 0U) out_buf[0] = '\0';
    if (row < 0 || col < 0) return 0U;
    const auto table = parse_csv_table(csv_text);
    const size_t r = static_cast<size_t>(row);
    const size_t c = static_cast<size_t>(col);
    if (r >= table.size() || c >= table[r].size()) return 0U;
    return copy_out_str(table[r][c], out_buf, out_cap);
  } catch (...) {
    return 0U;
  }
}

BOOST_STDLIB_API int32_t boost_csv_get_i64(const char* csv_text, int32_t row, int32_t col,
                                           int64_t* out_val) {
  try {
    if (out_val == nullptr || row < 0 || col < 0) return 0;
    const auto table = parse_csv_table(csv_text);
    const size_t r = static_cast<size_t>(row);
    const size_t c = static_cast<size_t>(col);
    if (r >= table.size() || c >= table[r].size()) return 0;
    const std::string cell = trim_copy(table[r][c]);
    char* endp = nullptr;
    const long long v = std::strtoll(cell.c_str(), &endp, 10);
    if (endp == cell.c_str() || *endp != '\0') return 0;
    *out_val = static_cast<int64_t>(v);
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_csv_get_f64(const char* csv_text, int32_t row, int32_t col,
                                           double* out_val) {
  try {
    if (out_val == nullptr || row < 0 || col < 0) return 0;
    const auto table = parse_csv_table(csv_text);
    const size_t r = static_cast<size_t>(row);
    const size_t c = static_cast<size_t>(col);
    if (r >= table.size() || c >= table[r].size()) return 0;
    const std::string cell = trim_copy(table[r][c]);
    char* endp = nullptr;
    const double v = std::strtod(cell.c_str(), &endp);
    if (endp == cell.c_str() || *endp != '\0') return 0;
    *out_val = v;
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API size_t boost_csv_escape_cell(const char* raw, char* out_buf, size_t out_cap) {
  try {
    if (raw == nullptr) return copy_out_str("", out_buf, out_cap);
    const std::string_view sv(raw);
    const bool needs_quote = sv.find_first_of(",\"\r\n") != std::string_view::npos;
    if (!needs_quote) return copy_out_str(std::string(sv), out_buf, out_cap);
    std::string out = "\"";
    for (char ch : sv) {
      if (ch == '"') out += "\"\"";
      else out.push_back(ch);
    }
    out.push_back('"');
    return copy_out_str(out, out_buf, out_cap);
  } catch (...) {
    return 0U;
  }
}

BOOST_STDLIB_API size_t boost_csv_join_row(const char* const* cells, int32_t count, char* out_buf,
                                           size_t out_cap) {
  try {
    if (cells == nullptr || count <= 0) return copy_out_str("", out_buf, out_cap);
    std::string out;
    for (int32_t i = 0; i < count; ++i) {
      if (i > 0) out.push_back(',');
      const char* raw = (cells[i] != nullptr) ? cells[i] : "";
      const std::string_view sv(raw);
      const bool needs_quote = sv.find_first_of(",\"\r\n") != std::string_view::npos;
      if (!needs_quote) {
        out.append(sv.data(), sv.size());
      } else {
        out.push_back('"');
        for (char ch : sv) {
          if (ch == '"') out += "\"\"";
          else out.push_back(ch);
        }
        out.push_back('"');
      }
    }
    return copy_out_str(out, out_buf, out_cap);
  } catch (...) {
    return 0U;
  }
}

BOOST_STDLIB_API int32_t boost_csv_find_row(const char* csv_text, int32_t col, const char* needle) {
  try {
    if (col < 0 || needle == nullptr) return -1;
    const auto table = parse_csv_table(csv_text);
    const size_t c = static_cast<size_t>(col);
    const std::string target(needle);
    for (size_t r = 0U; r < table.size(); ++r) {
      if (c < table[r].size() && table[r][c] == target) {
        return static_cast<int32_t>(r);
      }
    }
    return -1;
  } catch (...) {
    return -1;
  }
}

BOOST_STDLIB_API double boost_csv_sum_col(const char* csv_text, int32_t col, int32_t skip_header) {
  try {
    if (col < 0) return 0.0;
    const auto table = parse_csv_table(csv_text);
    const size_t c = static_cast<size_t>(col);
    const size_t start = (skip_header != 0) ? 1U : 0U;
    double sum = 0.0;
    for (size_t r = start; r < table.size(); ++r) {
      if (c >= table[r].size()) continue;
      const std::string cell = trim_copy(table[r][c]);
      char* endp = nullptr;
      const double v = std::strtod(cell.c_str(), &endp);
      if (endp != cell.c_str() && *endp == '\0') {
        sum += v;
      }
    }
    return sum;
  } catch (...) {
    return 0.0;
  }
}

BOOST_STDLIB_API double boost_csv_avg_col(const char* csv_text, int32_t col, int32_t skip_header) {
  try {
    if (col < 0) return 0.0;
    const auto table = parse_csv_table(csv_text);
    const size_t c = static_cast<size_t>(col);
    const size_t start = (skip_header != 0) ? 1U : 0U;
    double sum = 0.0;
    size_t cnt = 0U;
    for (size_t r = start; r < table.size(); ++r) {
      if (c >= table[r].size()) continue;
      const std::string cell = trim_copy(table[r][c]);
      char* endp = nullptr;
      const double v = std::strtod(cell.c_str(), &endp);
      if (endp != cell.c_str() && *endp == '\0') {
        sum += v;
        ++cnt;
      }
    }
    return cnt > 0U ? (sum / static_cast<double>(cnt)) : 0.0;
  } catch (...) {
    return 0.0;
  }
}

BOOST_EXTERN_C_END
