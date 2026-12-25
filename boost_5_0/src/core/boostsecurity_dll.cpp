/**
 * @file    boostsecurity_dll.cpp
 * @module  Core.Security
 * @purpose Windows CNG (bcrypt.lib) ile SHA-256, HMAC-SHA256, PBKDF2-HMAC-SHA256,
 *          CSPRNG, sabit zamanli karsilastirma (constant-time compare) ve PE64 + Shannon entropi
 *          dogrulamasi saglar.
 */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>

#include "b5_api.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

namespace {

// RAII sarmalayicisi: CNG algoritma tutamacini deterministik kapatir.
struct AlgHandle {
  BCRYPT_ALG_HANDLE h = nullptr;
  ~AlgHandle() {
    if (h) {
      BCryptCloseAlgorithmProvider(h, 0);
    }
  }
};

struct HashHandle {
  BCRYPT_HASH_HANDLE h = nullptr;
  ~HashHandle() {
    if (h) {
      BCryptDestroyHash(h);
    }
  }
};

void bytes_to_hex(const uint8_t* bytes, size_t len, char* out_hex) noexcept {
  static constexpr char kHex[] = "0123456789abcdef";
  for (size_t i = 0; i < len; ++i) {
    out_hex[i * 2 + 0] = kHex[(bytes[i] >> 4) & 0x0F];
    out_hex[i * 2 + 1] = kHex[bytes[i] & 0x0F];
  }
  out_hex[len * 2] = '\0';
}

std::wstring utf8_to_wide(const char* s) {
  if (!s || !*s) {
    return {};
  }
  const int needed = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
  if (needed <= 1) {
    return {};
  }
  std::wstring out(static_cast<size_t>(needed - 1), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s, -1, out.data(), needed);
  return out;
}

} // namespace

extern "C" {

B5_SECURITY_API int32_t b5_sec_sha256(const uint8_t* data, size_t len, uint8_t out_hash[32]) {
  if (!out_hash || (!data && len > 0)) {
    return B5_ERR_INVALID_ARG;
  }
  AlgHandle alg;
  if (!BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&alg.h, BCRYPT_SHA256_ALGORITHM, nullptr, 0))) {
    return B5_ERR_CRYPTO;
  }
  DWORD obj_len = 0;
  DWORD cb = 0;
  if (!BCRYPT_SUCCESS(BCryptGetProperty(alg.h, BCRYPT_OBJECT_LENGTH,
                                        reinterpret_cast<PUCHAR>(&obj_len), sizeof(obj_len), &cb, 0))) {
    return B5_ERR_CRYPTO;
  }
  std::vector<uint8_t> hash_obj(obj_len);
  HashHandle hh;
  if (!BCRYPT_SUCCESS(BCryptCreateHash(alg.h, &hh.h, hash_obj.data(), obj_len, nullptr, 0, 0))) {
    return B5_ERR_CRYPTO;
  }
  // Buyuk verileri 4 GB ustu guvenligi icin parca parca besle (chunked hashing).
  size_t offset = 0;
  while (offset < len) {
    const size_t remain = len - offset;
    const ULONG chunk = remain > 0x10000000ull ? 0x10000000ul : static_cast<ULONG>(remain);
    if (!BCRYPT_SUCCESS(BCryptHashData(hh.h, const_cast<PUCHAR>(data + offset), chunk, 0))) {
      return B5_ERR_CRYPTO;
    }
    offset += chunk;
  }
  if (!BCRYPT_SUCCESS(BCryptFinishHash(hh.h, out_hash, 32, 0))) {
    return B5_ERR_CRYPTO;
  }
  return B5_OK;
}

B5_SECURITY_API int32_t b5_sec_sha256_hex(const uint8_t* data, size_t len, char out_hex[65]) {
  if (!out_hex) {
    return B5_ERR_INVALID_ARG;
  }
  uint8_t digest[32]{};
  const int32_t rc = b5_sec_sha256(data, len, digest);
  if (rc != B5_OK) {
    return rc;
  }
  bytes_to_hex(digest, 32, out_hex);
  return B5_OK;
}

B5_SECURITY_API int32_t b5_sec_sha256_file(const char* path_utf8, char out_hex[65]) {
  if (!path_utf8 || !out_hex) {
    return B5_ERR_INVALID_ARG;
  }
  const std::wstring wpath = utf8_to_wide(path_utf8);
  HANDLE fh = CreateFileW(wpath.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                          OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (fh == INVALID_HANDLE_VALUE) {
    return B5_ERR_IO;
  }

  AlgHandle alg;
  if (!BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&alg.h, BCRYPT_SHA256_ALGORITHM, nullptr, 0))) {
    CloseHandle(fh);
    return B5_ERR_CRYPTO;
  }
  DWORD obj_len = 0, cb = 0;
  if (!BCRYPT_SUCCESS(BCryptGetProperty(alg.h, BCRYPT_OBJECT_LENGTH,
                                        reinterpret_cast<PUCHAR>(&obj_len), sizeof(obj_len), &cb, 0))) {
    CloseHandle(fh);
    return B5_ERR_CRYPTO;
  }
  std::vector<uint8_t> hash_obj(obj_len);
  HashHandle hh;
  if (!BCRYPT_SUCCESS(BCryptCreateHash(alg.h, &hh.h, hash_obj.data(), obj_len, nullptr, 0, 0))) {
    CloseHandle(fh);
    return B5_ERR_CRYPTO;
  }

  // 16 GB RAM sinirini korumak icin dosyayi 64 KB bloklarla akisli (streaming) ozetle.
  std::array<uint8_t, 65536> buf{};
  DWORD bytes_read = 0;
  int32_t rc = B5_OK;
  while (ReadFile(fh, buf.data(), static_cast<DWORD>(buf.size()), &bytes_read, nullptr)) {
    if (bytes_read == 0) {
      break;
    }
    if (!BCRYPT_SUCCESS(BCryptHashData(hh.h, buf.data(), bytes_read, 0))) {
      rc = B5_ERR_CRYPTO;
      break;
    }
  }
  CloseHandle(fh);

  if (rc != B5_OK) {
    return rc;
  }
  uint8_t digest[32]{};
  if (!BCRYPT_SUCCESS(BCryptFinishHash(hh.h, digest, 32, 0))) {
    return B5_ERR_CRYPTO;
  }
  bytes_to_hex(digest, 32, out_hex);
  return B5_OK;
}

B5_SECURITY_API int32_t b5_sec_hmac_sha256(const uint8_t* key, size_t key_len,
                                           const uint8_t* data, size_t data_len,
                                           uint8_t out_mac[32]) {
  if (!out_mac || (!key && key_len > 0) || (!data && data_len > 0)) {
    return B5_ERR_INVALID_ARG;
  }
  AlgHandle alg;
  if (!BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&alg.h, BCRYPT_SHA256_ALGORITHM,
                                                  nullptr, BCRYPT_ALG_HANDLE_HMAC_FLAG))) {
    return B5_ERR_CRYPTO;
  }
  DWORD obj_len = 0, cb = 0;
  if (!BCRYPT_SUCCESS(BCryptGetProperty(alg.h, BCRYPT_OBJECT_LENGTH,
                                        reinterpret_cast<PUCHAR>(&obj_len), sizeof(obj_len), &cb, 0))) {
    return B5_ERR_CRYPTO;
  }
  std::vector<uint8_t> hash_obj(obj_len);
  HashHandle hh;
  if (!BCRYPT_SUCCESS(BCryptCreateHash(alg.h, &hh.h, hash_obj.data(), obj_len,
                                       const_cast<PUCHAR>(key), static_cast<ULONG>(key_len), 0))) {
    return B5_ERR_CRYPTO;
  }
  if (data_len > 0) {
    if (!BCRYPT_SUCCESS(BCryptHashData(hh.h, const_cast<PUCHAR>(data),
                                       static_cast<ULONG>(data_len), 0))) {
      return B5_ERR_CRYPTO;
    }
  }
  if (!BCRYPT_SUCCESS(BCryptFinishHash(hh.h, out_mac, 32, 0))) {
    return B5_ERR_CRYPTO;
  }
  return B5_OK;
}

B5_SECURITY_API int32_t b5_sec_pbkdf2_sha256(const uint8_t* password, size_t password_len,
                                             const uint8_t* salt, size_t salt_len,
                                             uint32_t iterations,
                                             uint8_t* out_key, size_t out_len) {
  if (!out_key || out_len == 0 || iterations == 0 ||
      (!password && password_len > 0) || (!salt && salt_len > 0)) {
    return B5_ERR_INVALID_ARG;
  }
  AlgHandle alg;
  if (!BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&alg.h, BCRYPT_SHA256_ALGORITHM,
                                                  nullptr, BCRYPT_ALG_HANDLE_HMAC_FLAG))) {
    return B5_ERR_CRYPTO;
  }
  const NTSTATUS st = BCryptDeriveKeyPBKDF2(
      alg.h,
      const_cast<PUCHAR>(password), static_cast<ULONG>(password_len),
      const_cast<PUCHAR>(salt), static_cast<ULONG>(salt_len),
      static_cast<ULONGLONG>(iterations),
      out_key, static_cast<ULONG>(out_len), 0);
  return BCRYPT_SUCCESS(st) ? B5_OK : B5_ERR_CRYPTO;
}

B5_SECURITY_API int32_t b5_sec_csprng(uint8_t* out_buf, size_t len) {
  if (!out_buf && len > 0) {
    return B5_ERR_INVALID_ARG;
  }
  if (len == 0) {
    return B5_OK;
  }
  const NTSTATUS st = BCryptGenRandom(nullptr, out_buf, static_cast<ULONG>(len),
                                      BCRYPT_USE_SYSTEM_PREFERRED_RNG);
  return BCRYPT_SUCCESS(st) ? B5_OK : B5_ERR_CRYPTO;
}

B5_SECURITY_API int32_t b5_sec_const_time_eq(const uint8_t* a, const uint8_t* b, size_t len) {
  if (!a || !b) {
    return 0;
  }
  // Zamanlama saldirilarini (timing attack) onlemek icin erken cikis yapmadan tum baytlari XOR-la.
  volatile uint8_t diff = 0;
  for (size_t i = 0; i < len; ++i) {
    diff = static_cast<uint8_t>(diff | (a[i] ^ b[i]));
  }
  return diff == 0 ? 1 : 0;
}

B5_SECURITY_API double b5_sec_shannon_entropy(const uint8_t* data, size_t len) {
  if (!data || len == 0) {
    return 0.0;
  }
  std::array<uint64_t, 256> freq{};
  for (size_t i = 0; i < len; ++i) {
    freq[data[i]] += 1;
  }
  const double inv = 1.0 / static_cast<double>(len);
  double entropy = 0.0;
  for (uint64_t c : freq) {
    if (c == 0) {
      continue;
    }
    const double p = static_cast<double>(c) * inv;
    entropy -= p * std::log2(p);
  }
  return entropy;
}

B5_SECURITY_API int32_t b5_sec_validate_pe64(const uint8_t* data, size_t len, B5Pe64Check* out_info) {
  if (!out_info) {
    return B5_ERR_INVALID_ARG;
  }
  std::memset(out_info, 0, sizeof(*out_info));
  if (!data || len < sizeof(IMAGE_DOS_HEADER)) {
    return B5_ERR_FORMAT;
  }
  out_info->entropy = b5_sec_shannon_entropy(data, len);
  out_info->high_entropy_flag = out_info->entropy >= 7.2 ? 1u : 0u;

  IMAGE_DOS_HEADER dos{};
  std::memcpy(&dos, data, sizeof(dos));
  if (dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < 0) {
    return B5_ERR_FORMAT;
  }
  const size_t nt_off = static_cast<size_t>(dos.e_lfanew);
  if (nt_off > len || len - nt_off < sizeof(IMAGE_NT_HEADERS64)) {
    return B5_ERR_FORMAT;
  }
  IMAGE_NT_HEADERS64 nt{};
  std::memcpy(&nt, data + nt_off, sizeof(nt));
  if (nt.Signature != IMAGE_NT_SIGNATURE) {
    return B5_ERR_FORMAT;
  }
  if (nt.FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64 ||
      nt.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) {
    return B5_ERR_FORMAT;
  }
  out_info->is_valid_pe64 = 1u;
  out_info->is_dll        = (nt.FileHeader.Characteristics & IMAGE_FILE_DLL) ? 1u : 0u;
  out_info->machine       = nt.FileHeader.Machine;
  out_info->section_count = nt.FileHeader.NumberOfSections;
  out_info->entry_rva     = nt.OptionalHeader.AddressOfEntryPoint;
  out_info->image_base    = nt.OptionalHeader.ImageBase;
  return B5_OK;
}

} // extern "C"
