/**
 * @file    bib_dll.cpp
 * @module  Compiler.BIB
 * @purpose BOOSTBIB2 ikili konteyner okuyucu, yazici, CRC-64 (machinecompile.dll)
 *          ve SHA-256 (boostsecurity.dll) butunluk dogrulayicisini saglar.
 */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "b5_api.h"

#include <cstdint>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

namespace {

static constexpr char kBibMagic[10] = { 'B','O','O','S','T','B','I','B','2','\0' };

#pragma pack(push, 1)
struct BibFileHeader {
  char     magic[10];
  uint32_t version;
  uint32_t flags;
  uint64_t crc64;
  uint64_t payload_size;
  uint64_t machine_size;
  uint64_t meta_size;
  char     name[64];
  uint8_t  sha256[32];
};
#pragma pack(pop)

std::wstring utf8_to_wide(const char* s) {
  if (!s || !*s) { return {}; }
  const int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
  if (n <= 1) { return {}; }
  std::wstring w(static_cast<size_t>(n - 1), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s, -1, w.data(), n);
  return w;
}

void bytes_to_hex(const uint8_t bytes[32], char out_hex[65]) noexcept {
  static constexpr char kHex[] = "0123456789abcdef";
  for (int i = 0; i < 32; ++i) {
    out_hex[i * 2]     = kHex[(bytes[i] >> 4) & 0xF];
    out_hex[i * 2 + 1] = kHex[bytes[i] & 0xF];
  }
  out_hex[64] = '\0';
}

bool read_all_bytes(const char* path_utf8, std::vector<uint8_t>& out) {
  const std::wstring wpath = utf8_to_wide(path_utf8);
  HANDLE fh = CreateFileW(wpath.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                          OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (fh == INVALID_HANDLE_VALUE) { return false; }
  LARGE_INTEGER sz{};
  if (!GetFileSizeEx(fh, &sz) || sz.QuadPart < 0 || sz.QuadPart > 256ll * 1024ll * 1024ll) {
    CloseHandle(fh);
    return false;
  }
  out.resize(static_cast<size_t>(sz.QuadPart));
  DWORD total = 0;
  while (total < out.size()) {
    DWORD rd = 0;
    if (!ReadFile(fh, out.data() + total, static_cast<DWORD>(out.size() - total), &rd, nullptr) || rd == 0) {
      CloseHandle(fh);
      return false;
    }
    total += rd;
  }
  CloseHandle(fh);
  return true;
}

bool write_all_bytes(const char* path_utf8, const uint8_t* data, size_t len) {
  const std::wstring wpath = utf8_to_wide(path_utf8);
  HANDLE fh = CreateFileW(wpath.c_str(), GENERIC_WRITE, 0, nullptr,
                          CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (fh == INVALID_HANDLE_VALUE) { return false; }
  size_t off = 0;
  while (off < len) {
    DWORD wr = 0;
    const DWORD chunk = static_cast<DWORD>((len - off) > 0x10000000ull ? 0x10000000ul : (len - off));
    if (!WriteFile(fh, data + off, chunk, &wr, nullptr) || wr == 0) {
      CloseHandle(fh);
      return false;
    }
    off += wr;
  }
  CloseHandle(fh);
  return true;
}

void fill_info(const BibFileHeader& hdr, B5BibHeaderInfo* out_info, uint32_t verified) {
  std::memset(out_info, 0, sizeof(*out_info));
  std::memcpy(out_info->magic, hdr.magic, sizeof(out_info->magic));
  out_info->version      = hdr.version;
  out_info->flags        = hdr.flags;
  out_info->crc64        = hdr.crc64;
  out_info->payload_size = hdr.payload_size;
  out_info->machine_size = hdr.machine_size;
  std::memcpy(out_info->name, hdr.name, sizeof(out_info->name));
  out_info->name[sizeof(out_info->name) - 1] = '\0';
  bytes_to_hex(hdr.sha256, out_info->sha256_hex);
  out_info->verified = verified;
}

} // namespace

extern "C" {

B5_BIB_API int32_t b5_bib_write_file(const char* out_path_utf8,
                                     const char* name,
                                     const uint8_t* bytecode, size_t bytecode_len,
                                     const char* source_meta_utf8, size_t meta_len) {
  if (!out_path_utf8 || !name || (!bytecode && bytecode_len > 0)) {
    return B5_ERR_INVALID_ARG;
  }
  uint8_t stub[64]{};
  size_t stub_len = 0;
  const int32_t s_rc = b5_mc_emit_bcfmlzu_stub(name, 0u, stub, sizeof(stub), &stub_len);
  if (s_rc != B5_OK) {
    return s_rc;
  }

  // Govdeyi tek blokta birlestir: bytecode + BCFMLZU x86_64 stub + UTF-8 meta
  std::vector<uint8_t> body;
  body.reserve(bytecode_len + stub_len + meta_len);
  if (bytecode_len > 0) {
    body.insert(body.end(), bytecode, bytecode + bytecode_len);
  }
  body.insert(body.end(), stub, stub + stub_len);
  if (source_meta_utf8 && meta_len > 0) {
    body.insert(body.end(),
                reinterpret_cast<const uint8_t*>(source_meta_utf8),
                reinterpret_cast<const uint8_t*>(source_meta_utf8) + meta_len);
  }

  BibFileHeader hdr{};
  std::memcpy(hdr.magic, kBibMagic, sizeof(kBibMagic));
  hdr.version      = 2u;
  hdr.flags        = 0x01u; // BCFMLZU stub mevcut
  hdr.crc64        = b5_mc_crc64(body.data(), body.size());
  hdr.payload_size = bytecode_len;
  hdr.machine_size = stub_len;
  hdr.meta_size    = source_meta_utf8 ? meta_len : 0u;
  std::strncpy(hdr.name, name, sizeof(hdr.name) - 1);

  if (b5_sec_sha256(body.data(), body.size(), hdr.sha256) != B5_OK) {
    return B5_ERR_CRYPTO;
  }

  std::vector<uint8_t> file_bytes(sizeof(hdr) + body.size());
  std::memcpy(file_bytes.data(), &hdr, sizeof(hdr));
  if (!body.empty()) {
    std::memcpy(file_bytes.data() + sizeof(hdr), body.data(), body.size());
  }
  return write_all_bytes(out_path_utf8, file_bytes.data(), file_bytes.size()) ? B5_OK : B5_ERR_IO;
}

B5_BIB_API int32_t b5_bib_read_info(const char* path_utf8, B5BibHeaderInfo* out_info) {
  return b5_bib_verify_file(path_utf8, out_info);
}

B5_BIB_API int32_t b5_bib_verify_file(const char* path_utf8, B5BibHeaderInfo* out_info) {
  if (!path_utf8 || !out_info) {
    return B5_ERR_INVALID_ARG;
  }
  std::vector<uint8_t> bytes;
  if (!read_all_bytes(path_utf8, bytes)) {
    return B5_ERR_IO;
  }
  if (bytes.size() < sizeof(BibFileHeader)) {
    return B5_ERR_FORMAT;
  }
  BibFileHeader hdr{};
  std::memcpy(&hdr, bytes.data(), sizeof(hdr));
  if (std::memcmp(hdr.magic, kBibMagic, sizeof(kBibMagic)) != 0 || hdr.version != 2u) {
    return B5_ERR_FORMAT;
  }
  const size_t expected_body = static_cast<size_t>(hdr.payload_size + hdr.machine_size + hdr.meta_size);
  if (bytes.size() != sizeof(BibFileHeader) + expected_body) {
    return B5_ERR_FORMAT;
  }
  const uint8_t* body = bytes.data() + sizeof(BibFileHeader);
  const uint64_t actual_crc = b5_mc_crc64(body, expected_body);
  uint8_t actual_sha[32]{};
  if (b5_sec_sha256(body, expected_body, actual_sha) != B5_OK) {
    return B5_ERR_CRYPTO;
  }
  const bool crc_ok = (actual_crc == hdr.crc64);
  const bool sha_ok = (b5_sec_const_time_eq(actual_sha, hdr.sha256, 32) == 1);
  fill_info(hdr, out_info, (crc_ok && sha_ok) ? 1u : 0u);
  return (crc_ok && sha_ok) ? B5_OK : B5_ERR_CHECKSUM;
}

B5_BIB_API int32_t b5_bib_read_payload(const char* path_utf8,
                                       uint8_t* out_bytecode, size_t cap, size_t* out_len,
                                       B5BibHeaderInfo* out_info) {
  if (!path_utf8 || (!out_bytecode && cap > 0)) {
    return B5_ERR_INVALID_ARG;
  }
  std::vector<uint8_t> bytes;
  if (!read_all_bytes(path_utf8, bytes)) {
    return B5_ERR_IO;
  }
  if (bytes.size() < sizeof(BibFileHeader)) {
    return B5_ERR_FORMAT;
  }
  BibFileHeader hdr{};
  std::memcpy(&hdr, bytes.data(), sizeof(hdr));
  if (std::memcmp(hdr.magic, kBibMagic, sizeof(kBibMagic)) != 0 || hdr.version != 2u) {
    return B5_ERR_FORMAT;
  }
  const size_t expected_body = static_cast<size_t>(hdr.payload_size + hdr.machine_size + hdr.meta_size);
  if (bytes.size() != sizeof(BibFileHeader) + expected_body) {
    return B5_ERR_FORMAT;
  }
  const uint8_t* body = bytes.data() + sizeof(BibFileHeader);
  const uint64_t actual_crc = b5_mc_crc64(body, expected_body);
  uint8_t actual_sha[32]{};
  if (b5_sec_sha256(body, expected_body, actual_sha) != B5_OK) {
    return B5_ERR_CRYPTO;
  }
  const bool verified = (actual_crc == hdr.crc64) && (b5_sec_const_time_eq(actual_sha, hdr.sha256, 32) == 1);
  if (out_info) {
    fill_info(hdr, out_info, verified ? 1u : 0u);
  }
  if (!verified) {
    return B5_ERR_CHECKSUM;
  }
  if (out_len) {
    *out_len = static_cast<size_t>(hdr.payload_size);
  }
  if (hdr.payload_size > cap) {
    return B5_ERR_BUFFER_SMALL;
  }
  if (hdr.payload_size > 0) {
    std::memcpy(out_bytecode, body, static_cast<size_t>(hdr.payload_size));
  }
  return B5_OK;
}

} // extern "C"
