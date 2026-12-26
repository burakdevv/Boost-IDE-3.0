/**
 * @file    crypto.cpp
 * @module  Boost.Core.Crypto
 * @purpose Windows CNG (bcrypt.dll) SHA-256, CRC32/CRC64, Base64 ve RAII
 *          Win32 dosya G/Ç işlemlerini sıfır harici bağımlılıkla uygular.
 */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>

#include "core/crypto.hpp"

#include <cstring>
#include <filesystem>

namespace boost_core {

namespace {

/// @brief Win32 HANDLE için deterministik RAII sarmalayıcı (sızıntıyı engeller).
struct ScopedWinHandle {
  HANDLE h = INVALID_HANDLE_VALUE;
  ~ScopedWinHandle() {
    if (h != INVALID_HANDLE_VALUE && h != nullptr) {
      CloseHandle(h);
    }
  }
  ScopedWinHandle(const ScopedWinHandle&) = delete;
  ScopedWinHandle& operator=(const ScopedWinHandle&) = delete;
  explicit ScopedWinHandle(HANDLE handle) noexcept : h(handle) {}
};

/// @brief BCrypt algoritma tutamacı için RAII sarmalayıcı.
struct ScopedAlgHandle {
  BCRYPT_ALG_HANDLE h = nullptr;
  ~ScopedAlgHandle() {
    if (h) { BCryptCloseAlgorithmProvider(h, 0); }
  }
};

/// @brief BCrypt hash nesnesi için RAII sarmalayıcı.
struct ScopedHashHandle {
  BCRYPT_HASH_HANDLE h = nullptr;
  ~ScopedHashHandle() {
    if (h) { BCryptDestroyHash(h); }
  }
};

} // namespace

std::wstring Utf8ToWide(const std::string& utf8) {
  if (utf8.empty()) { return {}; }
  const int needed = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
  if (needed <= 0) { return {}; }
  std::wstring out(static_cast<size_t>(needed), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), needed);
  return out;
}

std::string WideToUtf8(const std::wstring& wide) {
  if (wide.empty()) { return {}; }
  const int needed = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()),
                                         nullptr, 0, nullptr, nullptr);
  if (needed <= 0) { return {}; }
  std::string out(static_cast<size_t>(needed), '\0');
  WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()),
                      out.data(), needed, nullptr, nullptr);
  return out;
}

bool ReadFileBytes(const std::string& path_utf8, std::vector<uint8_t>& out) {
  out.clear();
  if (path_utf8.empty()) { return false; }
  const std::wstring wpath = Utf8ToWide(path_utf8);
  ScopedWinHandle fh(CreateFileW(wpath.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                 OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
  if (fh.h == INVALID_HANDLE_VALUE) { return false; }

  LARGE_INTEGER sz{};
  if (!GetFileSizeEx(fh.h, &sz) || sz.QuadPart < 0 || sz.QuadPart > 128ll * 1024ll * 1024ll) {
    return false;
  }

  out.resize(static_cast<size_t>(sz.QuadPart));
  size_t total = 0;
  while (total < out.size()) {
    DWORD chunk = static_cast<DWORD>((out.size() - total) > 0x10000000ull ? 0x10000000ul : (out.size() - total));
    DWORD rd = 0;
    if (!ReadFile(fh.h, out.data() + total, chunk, &rd, nullptr) || rd == 0) {
      return false;
    }
    total += rd;
  }
  return true;
}

bool ReadFileText(const std::string& path_utf8, std::string& out) {
  std::vector<uint8_t> bytes;
  if (!ReadFileBytes(path_utf8, bytes)) { return false; }
  // UTF-8 BOM varsa ayrıştırıcıyı temiz tutmak için soyulur.
  size_t start = 0;
  if (bytes.size() >= 3 && bytes[0] == 0xEF && bytes[1] == 0xBB && bytes[2] == 0xBF) {
    start = 3;
  }
  out.assign(reinterpret_cast<const char*>(bytes.data() + start), bytes.size() - start);
  return true;
}

bool WriteFileBytes(const std::string& path_utf8, const uint8_t* data, size_t len) {
  if (path_utf8.empty()) { return false; }
  const std::wstring wpath = Utf8ToWide(path_utf8);
  std::error_code ec;
  const auto parent = std::filesystem::path(wpath).parent_path();
  if (!parent.empty()) {
    std::filesystem::create_directories(parent, ec);
  }

  ScopedWinHandle fh(CreateFileW(wpath.c_str(), GENERIC_WRITE, 0, nullptr,
                                 CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
  if (fh.h == INVALID_HANDLE_VALUE) { return false; }

  size_t off = 0;
  while (off < len) {
    DWORD chunk = static_cast<DWORD>((len - off) > 0x10000000ull ? 0x10000000ul : (len - off));
    DWORD wr = 0;
    if (!WriteFile(fh.h, data + off, chunk, &wr, nullptr) || wr == 0) {
      return false;
    }
    off += wr;
  }
  return true;
}

bool WriteFileText(const std::string& path_utf8, const std::string& text) {
  return WriteFileBytes(path_utf8, reinterpret_cast<const uint8_t*>(text.data()), text.size());
}

bool ComputeSha256(const uint8_t* data, size_t len, uint8_t out_hash[32]) {
  if (!out_hash || (!data && len > 0)) { return false; }
  ScopedAlgHandle alg;
  if (!BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&alg.h, BCRYPT_SHA256_ALGORITHM, nullptr, 0))) {
    return false;
  }

  DWORD obj_size = 0;
  DWORD cb_data = 0;
  if (!BCRYPT_SUCCESS(BCryptGetProperty(alg.h, BCRYPT_OBJECT_LENGTH,
                                        reinterpret_cast<PUCHAR>(&obj_size), sizeof(obj_size), &cb_data, 0))) {
    return false;
  }

  std::vector<uint8_t> hash_obj(obj_size);
  ScopedHashHandle hash;
  if (!BCRYPT_SUCCESS(BCryptCreateHash(alg.h, &hash.h, hash_obj.data(), obj_size, nullptr, 0, 0))) {
    return false;
  }

  if (len > 0) {
    if (!BCRYPT_SUCCESS(BCryptHashData(hash.h, const_cast<PUCHAR>(data), static_cast<ULONG>(len), 0))) {
      return false;
    }
  }
  return BCRYPT_SUCCESS(BCryptFinishHash(hash.h, out_hash, 32, 0));
}

std::string Sha256BytesToHex(const uint8_t hash[32]) {
  static constexpr char kHex[] = "0123456789abcdef";
  std::string out(64, '0');
  for (int i = 0; i < 32; ++i) {
    out[static_cast<size_t>(i * 2)]     = kHex[(hash[i] >> 4) & 0xF];
    out[static_cast<size_t>(i * 2 + 1)] = kHex[hash[i] & 0xF];
  }
  return out;
}

bool ComputeSha256Hex(const uint8_t* data, size_t len, std::string& out_hex) {
  uint8_t digest[32]{};
  if (!ComputeSha256(data, len, digest)) { return false; }
  out_hex = Sha256BytesToHex(digest);
  return true;
}

bool ConstantTimeEquals(const uint8_t* a, const uint8_t* b, size_t len) noexcept {
  if (!a || !b) { return false; }
  uint8_t diff = 0;
  for (size_t i = 0; i < len; ++i) {
    diff |= static_cast<uint8_t>(a[i] ^ b[i]);
  }
  return diff == 0;
}

uint32_t ComputeCrc32(const uint8_t* data, size_t len) noexcept {
  if (!data && len > 0) { return 0; }
  uint32_t crc = 0xFFFFFFFFu;
  for (size_t i = 0; i < len; ++i) {
    crc ^= data[i];
    for (int bit = 0; bit < 8; ++bit) {
      const uint32_t mask = static_cast<uint32_t>(-static_cast<int32_t>(crc & 1u));
      crc = (crc >> 1) ^ (0xEDB88320u & mask);
    }
  }
  return ~crc;
}

uint64_t ComputeCrc64(const uint8_t* data, size_t len) noexcept {
  if (!data && len > 0) { return 0; }
  constexpr uint64_t kPoly = 0xC96C5795D7870F42ull;
  uint64_t crc = 0xFFFFFFFFFFFFFFFFull;
  for (size_t i = 0; i < len; ++i) {
    crc ^= static_cast<uint64_t>(data[i]);
    for (int bit = 0; bit < 8; ++bit) {
      const uint64_t mask = static_cast<uint64_t>(-static_cast<int64_t>(crc & 1ull));
      crc = (crc >> 1) ^ (kPoly & mask);
    }
  }
  return ~crc;
}

uint64_t ComputeFnv1a64(const uint8_t* data, size_t len) noexcept {
  uint64_t h = 14695981039346656037ull;
  if (!data) { return h; }
  for (size_t i = 0; i < len; ++i) {
    h ^= static_cast<uint64_t>(data[i]);
    h *= 1099511628211ull;
  }
  return h;
}

std::string Base64Encode(const uint8_t* data, size_t len) {
  static constexpr char kTbl[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  out.reserve(((len + 2) / 3) * 4);
  for (size_t i = 0; i < len; i += 3) {
    const uint32_t a = data[i];
    const uint32_t b = (i + 1 < len) ? data[i + 1] : 0u;
    const uint32_t c = (i + 2 < len) ? data[i + 2] : 0u;
    const uint32_t triple = (a << 16) | (b << 8) | c;
    out.push_back(kTbl[(triple >> 18) & 0x3Fu]);
    out.push_back(kTbl[(triple >> 12) & 0x3Fu]);
    out.push_back((i + 1 < len) ? kTbl[(triple >> 6) & 0x3Fu] : '=');
    out.push_back((i + 2 < len) ? kTbl[triple & 0x3Fu] : '=');
  }
  return out;
}

std::string Base64Decode(const std::string& input) {
  int val = 0;
  int valb = -8;
  std::string out;
  out.reserve((input.size() * 3) / 4);
  for (unsigned char c : input) {
    int d = -1;
    if (c >= 'A' && c <= 'Z') { d = c - 'A'; }
    else if (c >= 'a' && c <= 'z') { d = c - 'a' + 26; }
    else if (c >= '0' && c <= '9') { d = c - '0' + 52; }
    else if (c == '+') { d = 62; }
    else if (c == '/') { d = 63; }
    else if (c == '=') { break; }
    else { continue; }
    val = (val << 6) + d;
    valb += 6;
    if (valb >= 0) {
      out.push_back(static_cast<char>((val >> valb) & 0xFF));
      valb -= 8;
    }
  }
  return out;
}

void CopyToCBuffer(char* dst, size_t cap, const std::string& src) noexcept {
  if (!dst || cap == 0) { return; }
  const size_t n = (src.size() < cap - 1) ? src.size() : (cap - 1);
  if (n > 0) { std::memcpy(dst, src.data(), n); }
  dst[n] = '\0';
}

} // namespace boost_core
