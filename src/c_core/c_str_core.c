/**
 * @file    c_str_core.c
 * @module  Boost.CCore.String
 * @purpose Boost saf C11 çekirdek kütüphanesinin Kategori 2 (105 fonksiyon)
 *          gerçekleştirmesini içerir: ASCII karakter sınıflandırma, güvenli
 *          metin sorgulama/karşılaştırma/dönüştürme, UTF-8 doğrulama, wildcard
 *          eşleme, Levenshtein mesafesi, sayı ayrıştırma/biçimlendirme,
 *          FNV-1a/djb2/sdbm/Murmur3/XXH32/CRC-32/Adler-32 hash ve Hex/Base64.
 *          Bağımlılıklar: boost_c_core.h, <limits.h>, <math.h>, <stddef.h>,
 *          <stdint.h>, <stdio.h>, <stdlib.h>, <string.h>.
 */

#include "boost_c_core.h"

#include <limits.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ============================================================================
 * İÇ YARDIMCI FONKSİYONLAR (TAMPON GÜVENLİĞİ VE CRC-32 TABLOSU)
 * ============================================================================ */

/** @brief Çıkış tamponuna taşma olmadan tek karakter yazar (her zaman '\0' için 1 byte saklar). */
static void bc_buf_push(char* out_buf, size_t out_cap, size_t* write_pos, char ch) {
  if (out_buf != NULL && out_cap > 0 && (*write_pos) + 1 < out_cap) {
    out_buf[*write_pos] = ch;
  }
  (*write_pos)++;
}

/** @brief Çıkış tamponunu her zaman NUL ile sonlandırır ve gerçek yazılan uzunluğu döndürür. */
static size_t bc_buf_finish(char* out_buf, size_t out_cap, size_t total_needed) {
  if (out_buf == NULL || out_cap == 0) {
    return 0;
  }
  size_t written = (total_needed < out_cap - 1) ? total_needed : (out_cap - 1);
  out_buf[written] = '\0';
  return written;
}

/** @brief 32-bit sola döndürme (hash karıştırma fonksiyonları için). */
static uint32_t bc_internal_rotl32(uint32_t x, uint32_t r) {
  return (x << r) | (x >> (32U - r));
}

/** @brief Küçük endian (little-endian) 32-bit okuma — hizalamadan bağımsız güvenli erişim. */
static uint32_t bc_read_u32_le(const uint8_t* p) {
  return ((uint32_t)p[0]) |
         ((uint32_t)p[1] << 8) |
         ((uint32_t)p[2] << 16) |
         ((uint32_t)p[3] << 24);
}

/* ============================================================================
 * KARAKTER SINIFLANDIRMA VE DÖNÜŞTÜRME (20 FONKSİYON)
 * ============================================================================ */

BOOST_CCORE_API int32_t bc_char_is_alpha(int32_t ch) {
  return ((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z')) ? 1 : 0;
}

BOOST_CCORE_API int32_t bc_char_is_digit(int32_t ch) {
  return (ch >= '0' && ch <= '9') ? 1 : 0;
}

BOOST_CCORE_API int32_t bc_char_is_alnum(int32_t ch) {
  return (bc_char_is_alpha(ch) || bc_char_is_digit(ch)) ? 1 : 0;
}

BOOST_CCORE_API int32_t bc_char_is_space(int32_t ch) {
  return (ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r' || ch == '\v' || ch == '\f') ? 1 : 0;
}

BOOST_CCORE_API int32_t bc_char_is_upper(int32_t ch) {
  return (ch >= 'A' && ch <= 'Z') ? 1 : 0;
}

BOOST_CCORE_API int32_t bc_char_is_lower(int32_t ch) {
  return (ch >= 'a' && ch <= 'z') ? 1 : 0;
}

BOOST_CCORE_API int32_t bc_char_is_xdigit(int32_t ch) {
  return ((ch >= '0' && ch <= '9') ||
          (ch >= 'a' && ch <= 'f') ||
          (ch >= 'A' && ch <= 'F')) ? 1 : 0;
}

BOOST_CCORE_API int32_t bc_char_is_punct(int32_t ch) {
  return (ch >= 33 && ch <= 126 && !bc_char_is_alnum(ch)) ? 1 : 0;
}

BOOST_CCORE_API int32_t bc_char_is_print(int32_t ch) {
  return (ch >= 32 && ch <= 126) ? 1 : 0;
}

BOOST_CCORE_API int32_t bc_char_is_cntrl(int32_t ch) {
  return ((ch >= 0 && ch <= 31) || ch == 127) ? 1 : 0;
}

BOOST_CCORE_API int32_t bc_char_is_ascii(int32_t ch) {
  return (ch >= 0 && ch <= 127) ? 1 : 0;
}

BOOST_CCORE_API int32_t bc_char_is_blank(int32_t ch) {
  return (ch == ' ' || ch == '\t') ? 1 : 0;
}

BOOST_CCORE_API int32_t bc_char_is_ident_start(int32_t ch) {
  return (bc_char_is_alpha(ch) || ch == '_') ? 1 : 0;
}

BOOST_CCORE_API int32_t bc_char_is_ident_cont(int32_t ch) {
  return (bc_char_is_alnum(ch) || ch == '_') ? 1 : 0;
}

BOOST_CCORE_API int32_t bc_char_to_upper(int32_t ch) {
  if (ch >= 'a' && ch <= 'z') {
    return ch - ('a' - 'A');
  }
  return ch;
}

BOOST_CCORE_API int32_t bc_char_to_lower(int32_t ch) {
  if (ch >= 'A' && ch <= 'Z') {
    return ch + ('a' - 'A');
  }
  return ch;
}

BOOST_CCORE_API int32_t bc_char_hex_val(int32_t ch) {
  if (ch >= '0' && ch <= '9') {
    return ch - '0';
  }
  if (ch >= 'a' && ch <= 'f') {
    return 10 + (ch - 'a');
  }
  if (ch >= 'A' && ch <= 'F') {
    return 10 + (ch - 'A');
  }
  return -1;
}

BOOST_CCORE_API int32_t bc_char_to_hex_upper(int32_t nibble) {
  static const char digits[] = "0123456789ABCDEF";
  return (int32_t)digits[nibble & 0x0F];
}

BOOST_CCORE_API int32_t bc_char_to_hex_lower(int32_t nibble) {
  static const char digits[] = "0123456789abcdef";
  return (int32_t)digits[nibble & 0x0F];
}

BOOST_CCORE_API int32_t bc_char_is_newline(int32_t ch) {
  return (ch == '\n' || ch == '\r') ? 1 : 0;
}

/* ============================================================================
 * METİN SORGULAMA VE KARŞILAŞTIRMA (25 FONKSİYON)
 * ============================================================================ */

BOOST_CCORE_API size_t bc_str_len(const char* s) {
  if (s == NULL) {
    return 0;
  }
  return strlen(s);
}

BOOST_CCORE_API size_t bc_str_nlen(const char* s, size_t max_len) {
  if (s == NULL) {
    return 0;
  }
  size_t n = 0;
  while (n < max_len && s[n] != '\0') {
    n++;
  }
  return n;
}

BOOST_CCORE_API int32_t bc_str_is_empty(const char* s) {
  return (s == NULL || s[0] == '\0') ? 1 : 0;
}

BOOST_CCORE_API int32_t bc_str_is_blank(const char* s) {
  if (s == NULL) {
    return 1;
  }
  while (*s != '\0') {
    if (!bc_char_is_space((unsigned char)*s)) {
      return 0;
    }
    s++;
  }
  return 1;
}

BOOST_CCORE_API int32_t bc_str_cmp(const char* a, const char* b) {
  if (a == b) {
    return 0;
  }
  if (a == NULL) {
    return -1;
  }
  if (b == NULL) {
    return 1;
  }
  int r = strcmp(a, b);
  return (r < 0) ? -1 : ((r > 0) ? 1 : 0);
}

BOOST_CCORE_API int32_t bc_str_ncmp(const char* a, const char* b, size_t n) {
  if (n == 0 || a == b) {
    return 0;
  }
  if (a == NULL) {
    return -1;
  }
  if (b == NULL) {
    return 1;
  }
  int r = strncmp(a, b, n);
  return (r < 0) ? -1 : ((r > 0) ? 1 : 0);
}

BOOST_CCORE_API int32_t bc_str_icmp(const char* a, const char* b) {
  if (a == b) {
    return 0;
  }
  if (a == NULL) {
    return -1;
  }
  if (b == NULL) {
    return 1;
  }
  while (*a != '\0' && *b != '\0') {
    int32_t ca = bc_char_to_lower((unsigned char)*a);
    int32_t cb = bc_char_to_lower((unsigned char)*b);
    if (ca != cb) {
      return (ca < cb) ? -1 : 1;
    }
    a++;
    b++;
  }
  int32_t ca = bc_char_to_lower((unsigned char)*a);
  int32_t cb = bc_char_to_lower((unsigned char)*b);
  return (ca < cb) ? -1 : ((ca > cb) ? 1 : 0);
}

BOOST_CCORE_API int32_t bc_str_nicmp(const char* a, const char* b, size_t n) {
  if (n == 0 || a == b) {
    return 0;
  }
  if (a == NULL) {
    return -1;
  }
  if (b == NULL) {
    return 1;
  }
  for (size_t i = 0; i < n; ++i) {
    int32_t ca = bc_char_to_lower((unsigned char)a[i]);
    int32_t cb = bc_char_to_lower((unsigned char)b[i]);
    if (ca != cb) {
      return (ca < cb) ? -1 : 1;
    }
    if (ca == '\0') {
      return 0;
    }
  }
  return 0;
}

BOOST_CCORE_API int32_t bc_str_eq(const char* a, const char* b) {
  return (bc_str_cmp(a, b) == 0) ? 1 : 0;
}

BOOST_CCORE_API int32_t bc_str_ieq(const char* a, const char* b) {
  return (bc_str_icmp(a, b) == 0) ? 1 : 0;
}

BOOST_CCORE_API int32_t bc_str_starts_with(const char* s, const char* prefix) {
  if (s == NULL || prefix == NULL) {
    return 0;
  }
  size_t plen = strlen(prefix);
  return (strncmp(s, prefix, plen) == 0) ? 1 : 0;
}

BOOST_CCORE_API int32_t bc_str_ends_with(const char* s, const char* suffix) {
  if (s == NULL || suffix == NULL) {
    return 0;
  }
  size_t slen = strlen(s);
  size_t suflen = strlen(suffix);
  if (suflen > slen) {
    return 0;
  }
  return (memcmp(s + (slen - suflen), suffix, suflen) == 0) ? 1 : 0;
}

BOOST_CCORE_API int32_t bc_str_istarts_with(const char* s, const char* prefix) {
  if (s == NULL || prefix == NULL) {
    return 0;
  }
  size_t plen = strlen(prefix);
  return (bc_str_nicmp(s, prefix, plen) == 0) ? 1 : 0;
}

BOOST_CCORE_API int32_t bc_str_iends_with(const char* s, const char* suffix) {
  if (s == NULL || suffix == NULL) {
    return 0;
  }
  size_t slen = strlen(s);
  size_t suflen = strlen(suffix);
  if (suflen > slen) {
    return 0;
  }
  return (bc_str_nicmp(s + (slen - suflen), suffix, suflen) == 0) ? 1 : 0;
}

BOOST_CCORE_API int32_t bc_str_contains(const char* s, const char* sub) {
  if (s == NULL || sub == NULL) {
    return 0;
  }
  return (strstr(s, sub) != NULL) ? 1 : 0;
}

BOOST_CCORE_API int32_t bc_str_icontains(const char* s, const char* sub) {
  if (s == NULL || sub == NULL) {
    return 0;
  }
  size_t sublen = strlen(sub);
  if (sublen == 0) {
    return 1;
  }
  size_t slen = strlen(s);
  if (sublen > slen) {
    return 0;
  }
  for (size_t i = 0; i <= slen - sublen; ++i) {
    if (bc_str_nicmp(s + i, sub, sublen) == 0) {
      return 1;
    }
  }
  return 0;
}

BOOST_CCORE_API int64_t bc_str_find_char(const char* s, int32_t ch) {
  if (s == NULL) {
    return -1;
  }
  unsigned char target = (unsigned char)ch;
  for (size_t i = 0; s[i] != '\0'; ++i) {
    if ((unsigned char)s[i] == target) {
      return (int64_t)i;
    }
  }
  return -1;
}

BOOST_CCORE_API int64_t bc_str_rfind_char(const char* s, int32_t ch) {
  if (s == NULL) {
    return -1;
  }
  unsigned char target = (unsigned char)ch;
  int64_t found = -1;
  for (size_t i = 0; s[i] != '\0'; ++i) {
    if ((unsigned char)s[i] == target) {
      found = (int64_t)i;
    }
  }
  return found;
}

BOOST_CCORE_API int64_t bc_str_find_sub(const char* s, const char* sub) {
  if (s == NULL || sub == NULL) {
    return -1;
  }
  const char* pos = strstr(s, sub);
  if (pos == NULL) {
    return -1;
  }
  return (int64_t)(pos - s);
}

BOOST_CCORE_API int64_t bc_str_rfind_sub(const char* s, const char* sub) {
  if (s == NULL || sub == NULL) {
    return -1;
  }
  size_t slen = strlen(s);
  size_t sublen = strlen(sub);
  if (sublen == 0) {
    return (int64_t)slen;
  }
  if (sublen > slen) {
    return -1;
  }
  for (size_t i = slen - sublen + 1; i > 0; --i) {
    size_t idx = i - 1;
    if (memcmp(s + idx, sub, sublen) == 0) {
      return (int64_t)idx;
    }
  }
  return -1;
}

BOOST_CCORE_API size_t bc_str_count_char(const char* s, int32_t ch) {
  if (s == NULL) {
    return 0;
  }
  unsigned char target = (unsigned char)ch;
  size_t count = 0;
  for (size_t i = 0; s[i] != '\0'; ++i) {
    if ((unsigned char)s[i] == target) {
      count++;
    }
  }
  return count;
}

BOOST_CCORE_API size_t bc_str_count_sub(const char* s, const char* sub) {
  if (s == NULL || sub == NULL || sub[0] == '\0') {
    return 0;
  }
  size_t sublen = strlen(sub);
  size_t count = 0;
  const char* p = s;
  while ((p = strstr(p, sub)) != NULL) {
    count++;
    /* Çakışmayan (non-overlapping) alt metin sayımı. */
    p += sublen;
  }
  return count;
}

BOOST_CCORE_API size_t bc_str_count_lines(const char* s) {
  if (s == NULL || s[0] == '\0') {
    return 0;
  }
  size_t lines = 1;
  for (size_t i = 0; s[i] != '\0'; ++i) {
    if (s[i] == '\n') {
      lines++;
    }
  }
  return lines;
}

BOOST_CCORE_API size_t bc_str_count_words(const char* s) {
  if (s == NULL) {
    return 0;
  }
  size_t words = 0;
  int32_t in_word = 0;
  for (size_t i = 0; s[i] != '\0'; ++i) {
    if (bc_char_is_space((unsigned char)s[i])) {
      in_word = 0;
    } else if (!in_word) {
      in_word = 1;
      words++;
    }
  }
  return words;
}

BOOST_CCORE_API int32_t bc_str_is_numeric(const char* s) {
  if (s == NULL || s[0] == '\0') {
    return 0;
  }
  size_t i = 0;
  if (s[i] == '+' || s[i] == '-') {
    i++;
  }
  if (s[i] == '\0') {
    return 0;
  }
  int32_t has_digit = 0;
  int32_t has_dot = 0;
  for (; s[i] != '\0'; ++i) {
    if (bc_char_is_digit((unsigned char)s[i])) {
      has_digit = 1;
    } else if (s[i] == '.' && !has_dot) {
      has_dot = 1;
    } else {
      return 0;
    }
  }
  return has_digit;
}

/* ============================================================================
 * METİN DÖNÜŞTÜRME VE GÜVENLİ TAMPON İŞLEMLERİ (30 FONKSİYON)
 * ============================================================================ */

BOOST_CCORE_API size_t bc_str_copy(const char* src, char* out_buf, size_t out_cap) {
  if (out_buf == NULL || out_cap == 0) {
    return 0;
  }
  if (src == NULL) {
    out_buf[0] = '\0';
    return 0;
  }
  size_t len = strlen(src);
  size_t to_copy = (len < out_cap - 1) ? len : (out_cap - 1);
  if (to_copy > 0) {
    memmove(out_buf, src, to_copy);
  }
  out_buf[to_copy] = '\0';
  return to_copy;
}

BOOST_CCORE_API size_t bc_str_concat(const char* a, const char* b, char* out_buf, size_t out_cap) {
  if (out_buf == NULL || out_cap == 0) {
    return 0;
  }
  size_t pos = 0;
  if (a != NULL) {
    for (size_t i = 0; a[i] != '\0'; ++i) {
      bc_buf_push(out_buf, out_cap, &pos, a[i]);
    }
  }
  if (b != NULL) {
    for (size_t i = 0; b[i] != '\0'; ++i) {
      bc_buf_push(out_buf, out_cap, &pos, b[i]);
    }
  }
  return bc_buf_finish(out_buf, out_cap, pos);
}

BOOST_CCORE_API size_t bc_str_to_upper(const char* src, char* out_buf, size_t out_cap) {
  if (out_buf == NULL || out_cap == 0) {
    return 0;
  }
  if (src == NULL) {
    out_buf[0] = '\0';
    return 0;
  }
  size_t pos = 0;
  for (size_t i = 0; src[i] != '\0'; ++i) {
    bc_buf_push(out_buf, out_cap, &pos, (char)bc_char_to_upper((unsigned char)src[i]));
  }
  return bc_buf_finish(out_buf, out_cap, pos);
}

BOOST_CCORE_API size_t bc_str_to_lower(const char* src, char* out_buf, size_t out_cap) {
  if (out_buf == NULL || out_cap == 0) {
    return 0;
  }
  if (src == NULL) {
    out_buf[0] = '\0';
    return 0;
  }
  size_t pos = 0;
  for (size_t i = 0; src[i] != '\0'; ++i) {
    bc_buf_push(out_buf, out_cap, &pos, (char)bc_char_to_lower((unsigned char)src[i]));
  }
  return bc_buf_finish(out_buf, out_cap, pos);
}

BOOST_CCORE_API size_t bc_str_capitalize(const char* src, char* out_buf, size_t out_cap) {
  if (out_buf == NULL || out_cap == 0) {
    return 0;
  }
  if (src == NULL) {
    out_buf[0] = '\0';
    return 0;
  }
  size_t pos = 0;
  for (size_t i = 0; src[i] != '\0'; ++i) {
    int32_t ch = (unsigned char)src[i];
    ch = (i == 0) ? bc_char_to_upper(ch) : bc_char_to_lower(ch);
    bc_buf_push(out_buf, out_cap, &pos, (char)ch);
  }
  return bc_buf_finish(out_buf, out_cap, pos);
}

BOOST_CCORE_API size_t bc_str_title(const char* src, char* out_buf, size_t out_cap) {
  if (out_buf == NULL || out_cap == 0) {
    return 0;
  }
  if (src == NULL) {
    out_buf[0] = '\0';
    return 0;
  }
  size_t pos = 0;
  int32_t new_word = 1;
  for (size_t i = 0; src[i] != '\0'; ++i) {
    int32_t ch = (unsigned char)src[i];
    if (bc_char_is_space(ch)) {
      new_word = 1;
      bc_buf_push(out_buf, out_cap, &pos, (char)ch);
    } else {
      ch = new_word ? bc_char_to_upper(ch) : bc_char_to_lower(ch);
      new_word = 0;
      bc_buf_push(out_buf, out_cap, &pos, (char)ch);
    }
  }
  return bc_buf_finish(out_buf, out_cap, pos);
}

BOOST_CCORE_API size_t bc_str_reverse(const char* src, char* out_buf, size_t out_cap) {
  if (out_buf == NULL || out_cap == 0) {
    return 0;
  }
  if (src == NULL) {
    out_buf[0] = '\0';
    return 0;
  }
  size_t len = strlen(src);
  size_t to_write = (len < out_cap - 1) ? len : (out_cap - 1);
  if (src == out_buf) {
    /* Yerinde (in-place) ters çevirme durumunda çift uçlu takas uygulanır. */
    for (size_t i = 0; i < to_write / 2; ++i) {
      char tmp = out_buf[i];
      out_buf[i] = out_buf[to_write - 1 - i];
      out_buf[to_write - 1 - i] = tmp;
    }
  } else {
    for (size_t i = 0; i < to_write; ++i) {
      out_buf[i] = src[len - 1 - i];
    }
  }
  out_buf[to_write] = '\0';
  return to_write;
}

BOOST_CCORE_API size_t bc_str_ltrim(const char* src, char* out_buf, size_t out_cap) {
  if (out_buf == NULL || out_cap == 0) {
    return 0;
  }
  if (src == NULL) {
    out_buf[0] = '\0';
    return 0;
  }
  while (*src != '\0' && bc_char_is_space((unsigned char)*src)) {
    src++;
  }
  return bc_str_copy(src, out_buf, out_cap);
}

BOOST_CCORE_API size_t bc_str_rtrim(const char* src, char* out_buf, size_t out_cap) {
  if (out_buf == NULL || out_cap == 0) {
    return 0;
  }
  if (src == NULL) {
    out_buf[0] = '\0';
    return 0;
  }
  size_t end = strlen(src);
  while (end > 0 && bc_char_is_space((unsigned char)src[end - 1])) {
    end--;
  }
  size_t to_copy = (end < out_cap - 1) ? end : (out_cap - 1);
  if (to_copy > 0) {
    memmove(out_buf, src, to_copy);
  }
  out_buf[to_copy] = '\0';
  return to_copy;
}

BOOST_CCORE_API size_t bc_str_trim(const char* src, char* out_buf, size_t out_cap) {
  if (out_buf == NULL || out_cap == 0) {
    return 0;
  }
  if (src == NULL) {
    out_buf[0] = '\0';
    return 0;
  }
  while (*src != '\0' && bc_char_is_space((unsigned char)*src)) {
    src++;
  }
  return bc_str_rtrim(src, out_buf, out_cap);
}

BOOST_CCORE_API size_t bc_str_slice(const char* src, size_t start, size_t len, char* out_buf, size_t out_cap) {
  if (out_buf == NULL || out_cap == 0) {
    return 0;
  }
  if (src == NULL) {
    out_buf[0] = '\0';
    return 0;
  }
  size_t slen = strlen(src);
  if (start >= slen || len == 0) {
    out_buf[0] = '\0';
    return 0;
  }
  size_t avail = slen - start;
  size_t take = (len < avail) ? len : avail;
  if (take > out_cap - 1) {
    take = out_cap - 1;
  }
  memmove(out_buf, src + start, take);
  out_buf[take] = '\0';
  return take;
}

BOOST_CCORE_API size_t bc_str_replace_char(const char* src, int32_t from_ch, int32_t to_ch, char* out_buf, size_t out_cap) {
  if (out_buf == NULL || out_cap == 0) {
    return 0;
  }
  if (src == NULL) {
    out_buf[0] = '\0';
    return 0;
  }
  unsigned char target = (unsigned char)from_ch;
  char repl = (char)to_ch;
  size_t pos = 0;
  for (size_t i = 0; src[i] != '\0'; ++i) {
    char c = ((unsigned char)src[i] == target) ? repl : src[i];
    bc_buf_push(out_buf, out_cap, &pos, c);
  }
  return bc_buf_finish(out_buf, out_cap, pos);
}

BOOST_CCORE_API size_t bc_str_replace_sub(const char* src, const char* from_sub, const char* to_sub, char* out_buf, size_t out_cap) {
  if (out_buf == NULL || out_cap == 0) {
    return 0;
  }
  if (src == NULL) {
    out_buf[0] = '\0';
    return 0;
  }
  if (from_sub == NULL || from_sub[0] == '\0') {
    return bc_str_copy(src, out_buf, out_cap);
  }
  if (to_sub == NULL) {
    to_sub = "";
  }
  size_t flen = strlen(from_sub);
  size_t tlen = strlen(to_sub);
  size_t pos = 0;
  const char* p = src;
  while (*p != '\0') {
    const char* hit = strstr(p, from_sub);
    if (hit == NULL) {
      while (*p != '\0') {
        bc_buf_push(out_buf, out_cap, &pos, *p++);
      }
      break;
    }
    while (p < hit) {
      bc_buf_push(out_buf, out_cap, &pos, *p++);
    }
    for (size_t i = 0; i < tlen; ++i) {
      bc_buf_push(out_buf, out_cap, &pos, to_sub[i]);
    }
    p += flen;
  }
  return bc_buf_finish(out_buf, out_cap, pos);
}

BOOST_CCORE_API size_t bc_str_remove_char(const char* src, int32_t ch, char* out_buf, size_t out_cap) {
  if (out_buf == NULL || out_cap == 0) {
    return 0;
  }
  if (src == NULL) {
    out_buf[0] = '\0';
    return 0;
  }
  unsigned char target = (unsigned char)ch;
  size_t pos = 0;
  for (size_t i = 0; src[i] != '\0'; ++i) {
    if ((unsigned char)src[i] != target) {
      bc_buf_push(out_buf, out_cap, &pos, src[i]);
    }
  }
  return bc_buf_finish(out_buf, out_cap, pos);
}

BOOST_CCORE_API size_t bc_str_pad_left(const char* src, size_t width, int32_t pad_ch, char* out_buf, size_t out_cap) {
  if (out_buf == NULL || out_cap == 0) {
    return 0;
  }
  const char* s = (src != NULL) ? src : "";
  size_t slen = strlen(s);
  size_t pad = (width > slen) ? (width - slen) : 0;
  size_t pos = 0;
  for (size_t i = 0; i < pad; ++i) {
    bc_buf_push(out_buf, out_cap, &pos, (char)pad_ch);
  }
  for (size_t i = 0; i < slen; ++i) {
    bc_buf_push(out_buf, out_cap, &pos, s[i]);
  }
  return bc_buf_finish(out_buf, out_cap, pos);
}

BOOST_CCORE_API size_t bc_str_pad_right(const char* src, size_t width, int32_t pad_ch, char* out_buf, size_t out_cap) {
  if (out_buf == NULL || out_cap == 0) {
    return 0;
  }
  const char* s = (src != NULL) ? src : "";
  size_t slen = strlen(s);
  size_t pad = (width > slen) ? (width - slen) : 0;
  size_t pos = 0;
  for (size_t i = 0; i < slen; ++i) {
    bc_buf_push(out_buf, out_cap, &pos, s[i]);
  }
  for (size_t i = 0; i < pad; ++i) {
    bc_buf_push(out_buf, out_cap, &pos, (char)pad_ch);
  }
  return bc_buf_finish(out_buf, out_cap, pos);
}

BOOST_CCORE_API size_t bc_str_repeat(const char* src, size_t count, char* out_buf, size_t out_cap) {
  if (out_buf == NULL || out_cap == 0) {
    return 0;
  }
  if (src == NULL || count == 0 || src[0] == '\0') {
    out_buf[0] = '\0';
    return 0;
  }
  size_t slen = strlen(src);
  size_t pos = 0;
  for (size_t c = 0; c < count && pos + 1 < out_cap; ++c) {
    for (size_t i = 0; i < slen && pos + 1 < out_cap; ++i) {
      bc_buf_push(out_buf, out_cap, &pos, src[i]);
    }
  }
  return bc_buf_finish(out_buf, out_cap, pos);
}

BOOST_CCORE_API size_t bc_str_strip_prefix(const char* src, const char* prefix, char* out_buf, size_t out_cap) {
  if (out_buf == NULL || out_cap == 0) {
    return 0;
  }
  if (src == NULL) {
    out_buf[0] = '\0';
    return 0;
  }
  if (prefix != NULL && bc_str_starts_with(src, prefix)) {
    return bc_str_copy(src + strlen(prefix), out_buf, out_cap);
  }
  return bc_str_copy(src, out_buf, out_cap);
}

BOOST_CCORE_API size_t bc_str_strip_suffix(const char* src, const char* suffix, char* out_buf, size_t out_cap) {
  if (out_buf == NULL || out_cap == 0) {
    return 0;
  }
  if (src == NULL) {
    out_buf[0] = '\0';
    return 0;
  }
  size_t slen = strlen(src);
  if (suffix != NULL && bc_str_ends_with(src, suffix)) {
    size_t suflen = strlen(suffix);
    return bc_str_slice(src, 0, slen - suflen, out_buf, out_cap);
  }
  return bc_str_copy(src, out_buf, out_cap);
}

BOOST_CCORE_API size_t bc_str_collapse_spaces(const char* src, char* out_buf, size_t out_cap) {
  if (out_buf == NULL || out_cap == 0) {
    return 0;
  }
  if (src == NULL) {
    out_buf[0] = '\0';
    return 0;
  }
  size_t pos = 0;
  int32_t prev_space = 1;
  size_t i = 0;
  while (src[i] != '\0' && bc_char_is_space((unsigned char)src[i])) {
    i++;
  }
  for (; src[i] != '\0'; ++i) {
    if (bc_char_is_space((unsigned char)src[i])) {
      if (!prev_space) {
        bc_buf_push(out_buf, out_cap, &pos, ' ');
        prev_space = 1;
      }
    } else {
      bc_buf_push(out_buf, out_cap, &pos, src[i]);
      prev_space = 0;
    }
  }
  size_t written = bc_buf_finish(out_buf, out_cap, pos);
  if (written > 0 && out_buf[written - 1] == ' ') {
    written--;
    out_buf[written] = '\0';
  }
  return written;
}

BOOST_CCORE_API size_t bc_str_escape_json(const char* src, char* out_buf, size_t out_cap) {
  if (out_buf == NULL || out_cap == 0) {
    return 0;
  }
  if (src == NULL) {
    out_buf[0] = '\0';
    return 0;
  }
  size_t pos = 0;
  for (size_t i = 0; src[i] != '\0'; ++i) {
    unsigned char c = (unsigned char)src[i];
    switch (c) {
      case '"':  bc_buf_push(out_buf, out_cap, &pos, '\\'); bc_buf_push(out_buf, out_cap, &pos, '"');  break;
      case '\\': bc_buf_push(out_buf, out_cap, &pos, '\\'); bc_buf_push(out_buf, out_cap, &pos, '\\'); break;
      case '\b': bc_buf_push(out_buf, out_cap, &pos, '\\'); bc_buf_push(out_buf, out_cap, &pos, 'b');  break;
      case '\f': bc_buf_push(out_buf, out_cap, &pos, '\\'); bc_buf_push(out_buf, out_cap, &pos, 'f');  break;
      case '\n': bc_buf_push(out_buf, out_cap, &pos, '\\'); bc_buf_push(out_buf, out_cap, &pos, 'n');  break;
      case '\r': bc_buf_push(out_buf, out_cap, &pos, '\\'); bc_buf_push(out_buf, out_cap, &pos, 'r');  break;
      case '\t': bc_buf_push(out_buf, out_cap, &pos, '\\'); bc_buf_push(out_buf, out_cap, &pos, 't');  break;
      default:
        if (c < 0x20U) {
          /* RFC 8259 uyarınca 0x00..0x1F kontrol karakterleri \u00XX olarak kaçırılır. */
          bc_buf_push(out_buf, out_cap, &pos, '\\');
          bc_buf_push(out_buf, out_cap, &pos, 'u');
          bc_buf_push(out_buf, out_cap, &pos, '0');
          bc_buf_push(out_buf, out_cap, &pos, '0');
          bc_buf_push(out_buf, out_cap, &pos, (char)bc_char_to_hex_lower((int32_t)(c >> 4)));
          bc_buf_push(out_buf, out_cap, &pos, (char)bc_char_to_hex_lower((int32_t)(c & 0x0FU)));
        } else {
          bc_buf_push(out_buf, out_cap, &pos, (char)c);
        }
        break;
    }
  }
  return bc_buf_finish(out_buf, out_cap, pos);
}

BOOST_CCORE_API size_t bc_str_unescape_json(const char* src, char* out_buf, size_t out_cap) {
  if (out_buf == NULL || out_cap == 0) {
    return 0;
  }
  if (src == NULL) {
    out_buf[0] = '\0';
    return 0;
  }
  size_t pos = 0;
  for (size_t i = 0; src[i] != '\0'; ++i) {
    if (src[i] == '\\' && src[i + 1] != '\0') {
      i++;
      switch (src[i]) {
        case '"':  bc_buf_push(out_buf, out_cap, &pos, '"');  break;
        case '\\': bc_buf_push(out_buf, out_cap, &pos, '\\'); break;
        case '/':  bc_buf_push(out_buf, out_cap, &pos, '/');  break;
        case 'b':  bc_buf_push(out_buf, out_cap, &pos, '\b'); break;
        case 'f':  bc_buf_push(out_buf, out_cap, &pos, '\f'); break;
        case 'n':  bc_buf_push(out_buf, out_cap, &pos, '\n'); break;
        case 'r':  bc_buf_push(out_buf, out_cap, &pos, '\r'); break;
        case 't':  bc_buf_push(out_buf, out_cap, &pos, '\t'); break;
        case 'u': {
          /* \uXXXX Unicode kaçış dizisini UTF-8 baytlarına dönüştürür. */
          int32_t h0 = (src[i + 1] != '\0') ? bc_char_hex_val((unsigned char)src[i + 1]) : -1;
          int32_t h1 = (h0 >= 0 && src[i + 2] != '\0') ? bc_char_hex_val((unsigned char)src[i + 2]) : -1;
          int32_t h2 = (h1 >= 0 && src[i + 3] != '\0') ? bc_char_hex_val((unsigned char)src[i + 3]) : -1;
          int32_t h3 = (h2 >= 0 && src[i + 4] != '\0') ? bc_char_hex_val((unsigned char)src[i + 4]) : -1;
          if (h3 >= 0) {
            uint32_t cp = ((uint32_t)h0 << 12) | ((uint32_t)h1 << 8) | ((uint32_t)h2 << 4) | (uint32_t)h3;
            i += 4;
            if (cp <= 0x7FU) {
              bc_buf_push(out_buf, out_cap, &pos, (char)cp);
            } else if (cp <= 0x7FFU) {
              bc_buf_push(out_buf, out_cap, &pos, (char)(0xC0U | (cp >> 6)));
              bc_buf_push(out_buf, out_cap, &pos, (char)(0x80U | (cp & 0x3FU)));
            } else {
              bc_buf_push(out_buf, out_cap, &pos, (char)(0xE0U | (cp >> 12)));
              bc_buf_push(out_buf, out_cap, &pos, (char)(0x80U | ((cp >> 6) & 0x3FU)));
              bc_buf_push(out_buf, out_cap, &pos, (char)(0x80U | (cp & 0x3FU)));
            }
          } else {
            bc_buf_push(out_buf, out_cap, &pos, 'u');
          }
          break;
        }
        default:
          bc_buf_push(out_buf, out_cap, &pos, src[i]);
          break;
      }
    } else {
      bc_buf_push(out_buf, out_cap, &pos, src[i]);
    }
  }
  return bc_buf_finish(out_buf, out_cap, pos);
}

BOOST_CCORE_API size_t bc_str_url_encode(const char* src, char* out_buf, size_t out_cap) {
  if (out_buf == NULL || out_cap == 0) {
    return 0;
  }
  if (src == NULL) {
    out_buf[0] = '\0';
    return 0;
  }
  size_t pos = 0;
  for (size_t i = 0; src[i] != '\0'; ++i) {
    unsigned char c = (unsigned char)src[i];
    /* RFC 3986 ayrılmamış (unreserved) karakterler doğrudan yazılır. */
    if (bc_char_is_alnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
      bc_buf_push(out_buf, out_cap, &pos, (char)c);
    } else {
      bc_buf_push(out_buf, out_cap, &pos, '%');
      bc_buf_push(out_buf, out_cap, &pos, (char)bc_char_to_hex_upper((int32_t)(c >> 4)));
      bc_buf_push(out_buf, out_cap, &pos, (char)bc_char_to_hex_upper((int32_t)(c & 0x0FU)));
    }
  }
  return bc_buf_finish(out_buf, out_cap, pos);
}

BOOST_CCORE_API size_t bc_str_url_decode(const char* src, char* out_buf, size_t out_cap) {
  if (out_buf == NULL || out_cap == 0) {
    return 0;
  }
  if (src == NULL) {
    out_buf[0] = '\0';
    return 0;
  }
  size_t pos = 0;
  for (size_t i = 0; src[i] != '\0'; ++i) {
    if (src[i] == '%' && src[i + 1] != '\0' && src[i + 2] != '\0') {
      int32_t hi = bc_char_hex_val((unsigned char)src[i + 1]);
      int32_t lo = bc_char_hex_val((unsigned char)src[i + 2]);
      if (hi >= 0 && lo >= 0) {
        bc_buf_push(out_buf, out_cap, &pos, (char)((hi << 4) | lo));
        i += 2;
        continue;
      }
    }
    if (src[i] == '+') {
      bc_buf_push(out_buf, out_cap, &pos, ' ');
    } else {
      bc_buf_push(out_buf, out_cap, &pos, src[i]);
    }
  }
  return bc_buf_finish(out_buf, out_cap, pos);
}

BOOST_CCORE_API size_t bc_str_common_prefix_len(const char* a, const char* b) {
  if (a == NULL || b == NULL) {
    return 0;
  }
  size_t n = 0;
  while (a[n] != '\0' && b[n] != '\0' && a[n] == b[n]) {
    n++;
  }
  return n;
}

BOOST_CCORE_API size_t bc_str_common_suffix_len(const char* a, const char* b) {
  if (a == NULL || b == NULL) {
    return 0;
  }
  size_t la = strlen(a);
  size_t lb = strlen(b);
  size_t n = 0;
  while (n < la && n < lb && a[la - 1 - n] == b[lb - 1 - n]) {
    n++;
  }
  return n;
}

BOOST_CCORE_API size_t bc_str_levenshtein(const char* a, const char* b) {
  if (a == NULL && b == NULL) {
    return 0;
  }
  if (a == NULL) {
    return strlen(b);
  }
  if (b == NULL) {
    return strlen(a);
  }
  size_t m = strlen(a);
  size_t n = strlen(b);
  if (m == 0) {
    return n;
  }
  if (n == 0) {
    return m;
  }
  /* Bellek kullanımını O(min(m, n)) tutmak için kısa metin sütun seçilir. */
  if (n > m) {
    const char* tmp_s = a; a = b; b = tmp_s;
    size_t tmp_l = m; m = n; n = tmp_l;
  }
  /* Kısa metinlerde (<= 256 byte) yığın tamponu ile sıfır heap tahsisi sağlanır. */
  size_t stack_row[257];
  size_t* row = stack_row;
  int32_t heap_allocated = 0;
  if (n + 1 > 257) {
    row = (size_t*)malloc((n + 1) * sizeof(size_t));
    if (row == NULL) {
      return (m > n) ? m : n;
    }
    heap_allocated = 1;
  }
  for (size_t j = 0; j <= n; ++j) {
    row[j] = j;
  }
  for (size_t i = 1; i <= m; ++i) {
    size_t prev_diag = row[0];
    row[0] = i;
    for (size_t j = 1; j <= n; ++j) {
      size_t saved = row[j];
      size_t cost = (a[i - 1] == b[j - 1]) ? 0 : 1;
      size_t del_cost = row[j] + 1;
      size_t ins_cost = row[j - 1] + 1;
      size_t sub_cost = prev_diag + cost;
      size_t best = (del_cost < ins_cost) ? del_cost : ins_cost;
      if (sub_cost < best) {
        best = sub_cost;
      }
      row[j] = best;
      prev_diag = saved;
    }
  }
  size_t result = row[n];
  if (heap_allocated) {
    free(row);
  }
  return result;
}

BOOST_CCORE_API size_t bc_str_utf8_char_count(const char* s) {
  if (s == NULL) {
    return 0;
  }
  size_t count = 0;
  /* UTF-8 devam baytları (10xxxxxx) hariç her bayt yeni bir kod noktasının başlangıcıdır. */
  for (size_t i = 0; s[i] != '\0'; ++i) {
    unsigned char b = (unsigned char)s[i];
    if ((b & 0xC0U) != 0x80U) {
      count++;
    }
  }
  return count;
}

BOOST_CCORE_API int32_t bc_str_utf8_valid(const char* s, size_t len) {
  if (s == NULL) {
    return (len == 0) ? 1 : 0;
  }
  const uint8_t* p = (const uint8_t*)s;
  size_t i = 0;
  while (i < len) {
    uint8_t b0 = p[i];
    if (b0 <= 0x7FU) {
      i += 1;
    } else if ((b0 & 0xE0U) == 0xC0U) {
      if (i + 1 >= len) { return 0; }
      uint8_t b1 = p[i + 1];
      if ((b1 & 0xC0U) != 0x80U) { return 0; }
      uint32_t cp = ((uint32_t)(b0 & 0x1FU) << 6) | (uint32_t)(b1 & 0x3FU);
      if (cp < 0x80U) { return 0; } /* Aşırı uzun (overlong) kodlama reddedilir. */
      i += 2;
    } else if ((b0 & 0xF0U) == 0xE0U) {
      if (i + 2 >= len) { return 0; }
      uint8_t b1 = p[i + 1];
      uint8_t b2 = p[i + 2];
      if ((b1 & 0xC0U) != 0x80U || (b2 & 0xC0U) != 0x80U) { return 0; }
      uint32_t cp = ((uint32_t)(b0 & 0x0FU) << 12) | ((uint32_t)(b1 & 0x3FU) << 6) | (uint32_t)(b2 & 0x3FU);
      if (cp < 0x800U || (cp >= 0xD800U && cp <= 0xDFFFU)) { return 0; }
      i += 3;
    } else if ((b0 & 0xF8U) == 0xF0U) {
      if (i + 3 >= len) { return 0; }
      uint8_t b1 = p[i + 1];
      uint8_t b2 = p[i + 2];
      uint8_t b3 = p[i + 3];
      if ((b1 & 0xC0U) != 0x80U || (b2 & 0xC0U) != 0x80U || (b3 & 0xC0U) != 0x80U) { return 0; }
      uint32_t cp = ((uint32_t)(b0 & 0x07U) << 18) | ((uint32_t)(b1 & 0x3FU) << 12) |
                    ((uint32_t)(b2 & 0x3FU) << 6) | (uint32_t)(b3 & 0x3FU);
      if (cp < 0x10000U || cp > 0x10FFFFU) { return 0; }
      i += 4;
    } else {
      return 0;
    }
  }
  return 1;
}

BOOST_CCORE_API int32_t bc_str_wildcard_match(const char* pattern, const char* text) {
  if (pattern == NULL || text == NULL) {
    return 0;
  }
  /* İteratif geri izleme (backtracking) — üstel özyineleme patlamasını önler. */
  const char* star_pat = NULL;
  const char* star_txt = NULL;
  while (*text != '\0') {
    if (*pattern == '?' || *pattern == *text) {
      pattern++;
      text++;
    } else if (*pattern == '*') {
      star_pat = pattern++;
      star_txt = text;
    } else if (star_pat != NULL) {
      pattern = star_pat + 1;
      text = ++star_txt;
    } else {
      return 0;
    }
  }
  while (*pattern == '*') {
    pattern++;
  }
  return (*pattern == '\0') ? 1 : 0;
}

/* ============================================================================
 * AYRIŞTIRMA (PARSE) VE BİÇİMLENDİRME (FORMAT) (10 FONKSİYON)
 * ============================================================================ */

BOOST_CCORE_API int32_t bc_parse_i64(const char* s, int64_t* out_val) {
  if (s == NULL || out_val == NULL) {
    return 0;
  }
  while (bc_char_is_space((unsigned char)*s)) {
    s++;
  }
  int32_t neg = 0;
  if (*s == '-') {
    neg = 1;
    s++;
  } else if (*s == '+') {
    s++;
  }
  if (!bc_char_is_digit((unsigned char)*s)) {
    return 0;
  }
  uint64_t limit = neg ? ((uint64_t)INT64_MAX + 1ULL) : (uint64_t)INT64_MAX;
  uint64_t acc = 0ULL;
  while (bc_char_is_digit((unsigned char)*s)) {
    uint64_t d = (uint64_t)(*s - '0');
    if (acc > (limit - d) / 10ULL) {
      return 0; /* Taşma tespiti. */
    }
    acc = acc * 10ULL + d;
    s++;
  }
  while (bc_char_is_space((unsigned char)*s)) {
    s++;
  }
  if (*s != '\0') {
    return 0;
  }
  if (neg) {
    if (acc == (uint64_t)INT64_MAX + 1ULL) {
      *out_val = INT64_MIN;
    } else {
      *out_val = -(int64_t)acc;
    }
  } else {
    *out_val = (int64_t)acc;
  }
  return 1;
}

BOOST_CCORE_API int32_t bc_parse_u64(const char* s, uint64_t* out_val) {
  if (s == NULL || out_val == NULL) {
    return 0;
  }
  while (bc_char_is_space((unsigned char)*s)) {
    s++;
  }
  if (*s == '+') {
    s++;
  }
  if (!bc_char_is_digit((unsigned char)*s)) {
    return 0;
  }
  uint64_t acc = 0ULL;
  while (bc_char_is_digit((unsigned char)*s)) {
    uint64_t d = (uint64_t)(*s - '0');
    if (acc > (UINT64_MAX - d) / 10ULL) {
      return 0;
    }
    acc = acc * 10ULL + d;
    s++;
  }
  while (bc_char_is_space((unsigned char)*s)) {
    s++;
  }
  if (*s != '\0') {
    return 0;
  }
  *out_val = acc;
  return 1;
}

BOOST_CCORE_API int32_t bc_parse_f64(const char* s, double* out_val) {
  if (s == NULL || out_val == NULL) {
    return 0;
  }
  while (bc_char_is_space((unsigned char)*s)) {
    s++;
  }
  if (*s == '\0') {
    return 0;
  }
  char* end = NULL;
  double val = strtod(s, &end);
  if (end == s || !isfinite(val)) {
    return 0;
  }
  while (bc_char_is_space((unsigned char)*end)) {
    end++;
  }
  if (*end != '\0') {
    return 0;
  }
  *out_val = val;
  return 1;
}

BOOST_CCORE_API int32_t bc_parse_hex_u64(const char* s, uint64_t* out_val) {
  if (s == NULL || out_val == NULL) {
    return 0;
  }
  while (bc_char_is_space((unsigned char)*s)) {
    s++;
  }
  if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
    s += 2;
  } else if (s[0] == '#') {
    s += 1;
  }
  if (!bc_char_is_xdigit((unsigned char)*s)) {
    return 0;
  }
  uint64_t acc = 0ULL;
  size_t digits = 0;
  while (bc_char_is_xdigit((unsigned char)*s)) {
    int32_t v = bc_char_hex_val((unsigned char)*s);
    if (digits >= 16 && (acc >> 60) != 0ULL) {
      return 0;
    }
    acc = (acc << 4) | (uint64_t)v;
    digits++;
    s++;
  }
  while (bc_char_is_space((unsigned char)*s)) {
    s++;
  }
  if (*s != '\0') {
    return 0;
  }
  *out_val = acc;
  return 1;
}

BOOST_CCORE_API int32_t bc_parse_bool(const char* s, int32_t* out_val) {
  if (s == NULL || out_val == NULL) {
    return 0;
  }
  while (bc_char_is_space((unsigned char)*s)) {
    s++;
  }
  size_t len = strlen(s);
  while (len > 0 && bc_char_is_space((unsigned char)s[len - 1])) {
    len--;
  }
  if (len == 0) {
    return 0;
  }
  if ((len == 4 && bc_str_nicmp(s, "true", 4) == 0) ||
      (len == 1 && s[0] == '1') ||
      (len == 3 && bc_str_nicmp(s, "yes", 3) == 0) ||
      (len == 2 && bc_str_nicmp(s, "on", 2) == 0)) {
    *out_val = 1;
    return 1;
  }
  if ((len == 5 && bc_str_nicmp(s, "false", 5) == 0) ||
      (len == 1 && s[0] == '0') ||
      (len == 2 && bc_str_nicmp(s, "no", 2) == 0) ||
      (len == 3 && bc_str_nicmp(s, "off", 3) == 0)) {
    *out_val = 0;
    return 1;
  }
  return 0;
}

BOOST_CCORE_API size_t bc_format_i64(int64_t val, char* out_buf, size_t out_cap) {
  if (out_buf == NULL || out_cap == 0) {
    return 0;
  }
  int n = snprintf(out_buf, out_cap, "%lld", (long long)val);
  if (n < 0) {
    out_buf[0] = '\0';
    return 0;
  }
  return ((size_t)n < out_cap) ? (size_t)n : (out_cap - 1);
}

BOOST_CCORE_API size_t bc_format_u64(uint64_t val, char* out_buf, size_t out_cap) {
  if (out_buf == NULL || out_cap == 0) {
    return 0;
  }
  int n = snprintf(out_buf, out_cap, "%llu", (unsigned long long)val);
  if (n < 0) {
    out_buf[0] = '\0';
    return 0;
  }
  return ((size_t)n < out_cap) ? (size_t)n : (out_cap - 1);
}

BOOST_CCORE_API size_t bc_format_f64(double val, int32_t precision, char* out_buf, size_t out_cap) {
  if (out_buf == NULL || out_cap == 0) {
    return 0;
  }
  if (precision < 0) {
    precision = 0;
  } else if (precision > 15) {
    precision = 15;
  }
  int n = snprintf(out_buf, out_cap, "%.*f", (int)precision, val);
  if (n < 0) {
    out_buf[0] = '\0';
    return 0;
  }
  return ((size_t)n < out_cap) ? (size_t)n : (out_cap - 1);
}

BOOST_CCORE_API size_t bc_format_hex_u64(uint64_t val, int32_t uppercase, char* out_buf, size_t out_cap) {
  if (out_buf == NULL || out_cap == 0) {
    return 0;
  }
  const char* fmt = uppercase ? "%llX" : "%llx";
  int n = snprintf(out_buf, out_cap, fmt, (unsigned long long)val);
  if (n < 0) {
    out_buf[0] = '\0';
    return 0;
  }
  return ((size_t)n < out_cap) ? (size_t)n : (out_cap - 1);
}

BOOST_CCORE_API size_t bc_format_bytes(uint64_t bytes, char* out_buf, size_t out_cap) {
  if (out_buf == NULL || out_cap == 0) {
    return 0;
  }
  static const char* const units[] = { "B", "KB", "MB", "GB", "TB", "PB", "EB" };
  double val = (double)bytes;
  size_t idx = 0;
  while (val >= 1024.0 && idx < 6) {
    val /= 1024.0;
    idx++;
  }
  int n = (idx == 0)
      ? snprintf(out_buf, out_cap, "%llu B", (unsigned long long)bytes)
      : snprintf(out_buf, out_cap, "%.2f %s", val, units[idx]);
  if (n < 0) {
    out_buf[0] = '\0';
    return 0;
  }
  return ((size_t)n < out_cap) ? (size_t)n : (out_cap - 1);
}

/* ============================================================================
 * HASH, SAĞLAMA TOPLAMI (CHECKSUM), HEX VE BASE64 (20 FONKSİYON)
 * ============================================================================ */

BOOST_CCORE_API uint32_t bc_hash_fnv1a_32(const void* data, size_t len) {
  uint32_t h = 2166136261U;
  if (data == NULL || len == 0) {
    return h;
  }
  const uint8_t* p = (const uint8_t*)data;
  for (size_t i = 0; i < len; ++i) {
    h ^= (uint32_t)p[i];
    h *= 16777619U;
  }
  return h;
}

BOOST_CCORE_API uint64_t bc_hash_fnv1a_64(const void* data, size_t len) {
  uint64_t h = 14695981039346656037ULL;
  if (data == NULL || len == 0) {
    return h;
  }
  const uint8_t* p = (const uint8_t*)data;
  for (size_t i = 0; i < len; ++i) {
    h ^= (uint64_t)p[i];
    h *= 1099511628211ULL;
  }
  return h;
}

BOOST_CCORE_API uint32_t bc_hash_fnv1a_str32(const char* s) {
  if (s == NULL) {
    return 2166136261U;
  }
  return bc_hash_fnv1a_32(s, strlen(s));
}

BOOST_CCORE_API uint64_t bc_hash_fnv1a_str64(const char* s) {
  if (s == NULL) {
    return 14695981039346656037ULL;
  }
  return bc_hash_fnv1a_64(s, strlen(s));
}

BOOST_CCORE_API uint64_t bc_hash_djb2(const char* s) {
  uint64_t h = 5381ULL;
  if (s == NULL) {
    return h;
  }
  while (*s != '\0') {
    /* h * 33 + c */
    h = ((h << 5) + h) + (uint64_t)(unsigned char)(*s);
    s++;
  }
  return h;
}

BOOST_CCORE_API uint64_t bc_hash_sdbm(const char* s) {
  uint64_t h = 0ULL;
  if (s == NULL) {
    return h;
  }
  while (*s != '\0') {
    /* h * 65599 + c */
    h = (uint64_t)(unsigned char)(*s) + (h << 6) + (h << 16) - h;
    s++;
  }
  return h;
}

BOOST_CCORE_API uint32_t bc_hash_murmur3_32(const void* data, size_t len, uint32_t seed) {
  const uint32_t c1 = 0xCC9E2D51U;
  const uint32_t c2 = 0x1B873593U;
  uint32_t h1 = seed;
  if (data != NULL && len > 0) {
    const uint8_t* p = (const uint8_t*)data;
    size_t nblocks = len / 4;
    for (size_t i = 0; i < nblocks; ++i) {
      uint32_t k1 = bc_read_u32_le(p + i * 4);
      k1 *= c1;
      k1 = bc_internal_rotl32(k1, 15U);
      k1 *= c2;
      h1 ^= k1;
      h1 = bc_internal_rotl32(h1, 13U);
      h1 = h1 * 5U + 0xE6546B64U;
    }
    const uint8_t* tail = p + nblocks * 4;
    uint32_t k1 = 0U;
    switch (len & 3U) {
      case 3: k1 ^= ((uint32_t)tail[2]) << 16; /* fallthrough */
      case 2: k1 ^= ((uint32_t)tail[1]) << 8;  /* fallthrough */
      case 1: k1 ^= ((uint32_t)tail[0]);
              k1 *= c1;
              k1 = bc_internal_rotl32(k1, 15U);
              k1 *= c2;
              h1 ^= k1;
              break;
      default: break;
    }
  }
  h1 ^= (uint32_t)len;
  /* fmix32 son çığ (avalanche) karıştırması. */
  h1 ^= h1 >> 16;
  h1 *= 0x85EBCA6BU;
  h1 ^= h1 >> 13;
  h1 *= 0xC2B2AE35U;
  h1 ^= h1 >> 16;
  return h1;
}

BOOST_CCORE_API uint32_t bc_hash_xxh32_simple(const void* data, size_t len, uint32_t seed) {
  const uint32_t P1 = 2654435761U;
  const uint32_t P2 = 2246822519U;
  const uint32_t P3 = 3266489917U;
  const uint32_t P4 = 668265263U;
  const uint32_t P5 = 374761393U;

  uint32_t h32 = 0U;
  const uint8_t* p = (const uint8_t*)data;
  const uint8_t* end = (p != NULL) ? (p + len) : NULL;

  if (p != NULL && len >= 16) {
    const uint8_t* limit = end - 16;
    uint32_t v1 = seed + P1 + P2;
    uint32_t v2 = seed + P2;
    uint32_t v3 = seed;
    uint32_t v4 = seed - P1;
    do {
      v1 = bc_internal_rotl32(v1 + bc_read_u32_le(p) * P2, 13U) * P1; p += 4;
      v2 = bc_internal_rotl32(v2 + bc_read_u32_le(p) * P2, 13U) * P1; p += 4;
      v3 = bc_internal_rotl32(v3 + bc_read_u32_le(p) * P2, 13U) * P1; p += 4;
      v4 = bc_internal_rotl32(v4 + bc_read_u32_le(p) * P2, 13U) * P1; p += 4;
    } while (p <= limit);
    h32 = bc_internal_rotl32(v1, 1U) + bc_internal_rotl32(v2, 7U) +
          bc_internal_rotl32(v3, 12U) + bc_internal_rotl32(v4, 18U);
  } else {
    h32 = seed + P5;
  }

  h32 += (uint32_t)len;
  if (p != NULL) {
    while (p + 4 <= end) {
      h32 += bc_read_u32_le(p) * P3;
      h32 = bc_internal_rotl32(h32, 17U) * P4;
      p += 4;
    }
    while (p < end) {
      h32 += (uint32_t)(*p) * P5;
      h32 = bc_internal_rotl32(h32, 11U) * P1;
      p++;
    }
  }

  h32 ^= h32 >> 15;
  h32 *= P2;
  h32 ^= h32 >> 13;
  h32 *= P3;
  h32 ^= h32 >> 16;
  return h32;
}

BOOST_CCORE_API uint64_t bc_hash_combine_64(uint64_t h1, uint64_t h2) {
  /* Altın oran (0x9E3779B97F4A7C15) sabitiyle simetrik olmayan birleştirme. */
  h1 ^= h2 + 0x9E3779B97F4A7C15ULL + (h1 << 6) + (h1 >> 2);
  return h1;
}

BOOST_CCORE_API uint64_t bc_hash_u64_mix(uint64_t x) {
  /* SplitMix64 son karıştırıcı: tüm bitlerde tam çığ (avalanche) etkisi. */
  x ^= x >> 30;
  x *= 0xBF58476D1CE4E5B9ULL;
  x ^= x >> 27;
  x *= 0x94D049BB133111EBULL;
  x ^= x >> 31;
  return x;
}

BOOST_CCORE_API uint32_t bc_crc32_update(uint32_t prev_crc, const void* data, size_t len) {
  if (data == NULL || len == 0) {
    return prev_crc;
  }
  /* IEEE 802.3 ters (reflected) polinomu: 0xEDB88320 — tablo başlatma yarışması olmadan saf döngü. */
  const uint8_t* p = (const uint8_t*)data;
  uint32_t crc = ~prev_crc;
  for (size_t i = 0; i < len; ++i) {
    crc ^= (uint32_t)p[i];
    for (int32_t b = 0; b < 8; ++b) {
      uint32_t mask = (uint32_t)(0U - (crc & 1U));
      crc = (crc >> 1) ^ (0xEDB88320U & mask);
    }
  }
  return ~crc;
}

BOOST_CCORE_API uint32_t bc_crc32(const void* data, size_t len) {
  return bc_crc32_update(0U, data, len);
}

BOOST_CCORE_API uint32_t bc_adler32(const void* data, size_t len) {
  const uint32_t MOD_ADLER = 65521U;
  uint32_t a = 1U;
  uint32_t b = 0U;
  if (data != NULL) {
    const uint8_t* p = (const uint8_t*)data;
    for (size_t i = 0; i < len; ++i) {
      a = (a + (uint32_t)p[i]) % MOD_ADLER;
      b = (b + a) % MOD_ADLER;
    }
  }
  return (b << 16) | a;
}

BOOST_CCORE_API uint8_t bc_checksum_xor8(const void* data, size_t len) {
  uint8_t acc = 0U;
  if (data != NULL) {
    const uint8_t* p = (const uint8_t*)data;
    for (size_t i = 0; i < len; ++i) {
      acc ^= p[i];
    }
  }
  return acc;
}

BOOST_CCORE_API size_t bc_hex_encode(const void* data, size_t len, int32_t uppercase, char* out_buf, size_t out_cap) {
  if (out_buf == NULL || out_cap == 0) {
    return 0;
  }
  if (data == NULL || len == 0) {
    out_buf[0] = '\0';
    return 0;
  }
  const uint8_t* p = (const uint8_t*)data;
  size_t pos = 0;
  for (size_t i = 0; i < len; ++i) {
    int32_t hi = (int32_t)(p[i] >> 4);
    int32_t lo = (int32_t)(p[i] & 0x0FU);
    bc_buf_push(out_buf, out_cap, &pos, (char)(uppercase ? bc_char_to_hex_upper(hi) : bc_char_to_hex_lower(hi)));
    bc_buf_push(out_buf, out_cap, &pos, (char)(uppercase ? bc_char_to_hex_upper(lo) : bc_char_to_hex_lower(lo)));
  }
  return bc_buf_finish(out_buf, out_cap, pos);
}

BOOST_CCORE_API size_t bc_hex_decode(const char* hex, uint8_t* out_buf, size_t out_cap) {
  if (hex == NULL || out_buf == NULL || out_cap == 0) {
    return 0;
  }
  size_t written = 0;
  size_t i = 0;
  while (hex[i] != '\0' && written < out_cap) {
    while (bc_char_is_space((unsigned char)hex[i])) {
      i++;
    }
    if (hex[i] == '\0' || hex[i + 1] == '\0') {
      break;
    }
    int32_t hi = bc_char_hex_val((unsigned char)hex[i]);
    int32_t lo = bc_char_hex_val((unsigned char)hex[i + 1]);
    if (hi < 0 || lo < 0) {
      break;
    }
    out_buf[written++] = (uint8_t)((hi << 4) | lo);
    i += 2;
  }
  return written;
}

BOOST_CCORE_API size_t bc_base64_encoded_len(size_t raw_len) {
  return ((raw_len + 2) / 3) * 4;
}

BOOST_CCORE_API size_t bc_base64_decoded_len(const char* b64, size_t b64_len) {
  if (b64 == NULL || b64_len < 4) {
    return 0;
  }
  size_t pad = 0;
  if (b64[b64_len - 1] == '=') { pad++; }
  if (b64_len >= 2 && b64[b64_len - 2] == '=') { pad++; }
  return (b64_len / 4) * 3 - pad;
}

BOOST_CCORE_API size_t bc_base64_encode(const void* data, size_t len, char* out_buf, size_t out_cap) {
  static const char table[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  if (out_buf == NULL || out_cap == 0) {
    return 0;
  }
  if (data == NULL || len == 0) {
    out_buf[0] = '\0';
    return 0;
  }
  const uint8_t* p = (const uint8_t*)data;
  size_t pos = 0;
  size_t i = 0;
  while (i + 3 <= len) {
    uint32_t v = ((uint32_t)p[i] << 16) | ((uint32_t)p[i + 1] << 8) | (uint32_t)p[i + 2];
    bc_buf_push(out_buf, out_cap, &pos, table[(v >> 18) & 0x3FU]);
    bc_buf_push(out_buf, out_cap, &pos, table[(v >> 12) & 0x3FU]);
    bc_buf_push(out_buf, out_cap, &pos, table[(v >> 6) & 0x3FU]);
    bc_buf_push(out_buf, out_cap, &pos, table[v & 0x3FU]);
    i += 3;
  }
  size_t rem = len - i;
  if (rem == 1) {
    uint32_t v = (uint32_t)p[i] << 16;
    bc_buf_push(out_buf, out_cap, &pos, table[(v >> 18) & 0x3FU]);
    bc_buf_push(out_buf, out_cap, &pos, table[(v >> 12) & 0x3FU]);
    bc_buf_push(out_buf, out_cap, &pos, '=');
    bc_buf_push(out_buf, out_cap, &pos, '=');
  } else if (rem == 2) {
    uint32_t v = ((uint32_t)p[i] << 16) | ((uint32_t)p[i + 1] << 8);
    bc_buf_push(out_buf, out_cap, &pos, table[(v >> 18) & 0x3FU]);
    bc_buf_push(out_buf, out_cap, &pos, table[(v >> 12) & 0x3FU]);
    bc_buf_push(out_buf, out_cap, &pos, table[(v >> 6) & 0x3FU]);
    bc_buf_push(out_buf, out_cap, &pos, '=');
  }
  return bc_buf_finish(out_buf, out_cap, pos);
}

/** @brief Tek Base64 karakterini [0..63] değerine çevirir; geçersizse -1 döndürür. */
static int32_t bc_base64_val(unsigned char ch) {
  if (ch >= 'A' && ch <= 'Z') { return (int32_t)(ch - 'A'); }
  if (ch >= 'a' && ch <= 'z') { return (int32_t)(ch - 'a' + 26); }
  if (ch >= '0' && ch <= '9') { return (int32_t)(ch - '0' + 52); }
  if (ch == '+') { return 62; }
  if (ch == '/') { return 63; }
  return -1;
}

BOOST_CCORE_API size_t bc_base64_decode(const char* b64, size_t b64_len, uint8_t* out_buf, size_t out_cap) {
  if (b64 == NULL || b64_len == 0 || out_buf == NULL || out_cap == 0) {
    return 0;
  }
  size_t written = 0;
  uint32_t buf = 0U;
  int32_t bits = 0;
  for (size_t i = 0; i < b64_len; ++i) {
    unsigned char ch = (unsigned char)b64[i];
    if (ch == '=') {
      break;
    }
    if (bc_char_is_space(ch)) {
      continue;
    }
    int32_t v = bc_base64_val(ch);
    if (v < 0) {
      break;
    }
    buf = (buf << 6) | (uint32_t)v;
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      if (written < out_cap) {
        out_buf[written++] = (uint8_t)((buf >> bits) & 0xFFU);
      } else {
        break;
      }
    }
  }
  return written;
}
