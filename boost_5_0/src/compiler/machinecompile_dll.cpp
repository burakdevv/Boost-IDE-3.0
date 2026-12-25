/**
 * @file    machinecompile_dll.cpp
 * @module  Compiler.Machine
 * @purpose Zero-Unit ('0'/'1' bit akisi) kodlayici/cozucu, BCFMLZU x86_64 makine kodu
 *          stub ureticisi ve CRC-64 dogrulama katmanini saglar.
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

extern "C" {

B5_MACHINECOMPILE_API int32_t b5_mc_encode_zero_unit(const uint8_t* data, size_t len,
                                                     char* out_bits, size_t bits_cap, size_t* out_bit_len) {
  const size_t needed = len * 8;
  if (out_bit_len) {
    *out_bit_len = needed;
  }
  if (!out_bits || bits_cap < needed + 1 || (!data && len > 0)) {
    return (!out_bits || (!data && len > 0)) ? B5_ERR_INVALID_ARG : B5_ERR_BUFFER_SMALL;
  }
  size_t pos = 0;
  for (size_t i = 0; i < len; ++i) {
    const uint8_t b = data[i];
    // MSB -> LSB sirasiyla deterministik '0'/'1' bit akisi uret.
    for (int bit = 7; bit >= 0; --bit) {
      out_bits[pos++] = ((b >> bit) & 1u) ? '1' : '0';
    }
  }
  out_bits[pos] = '\0';
  return B5_OK;
}

B5_MACHINECOMPILE_API int32_t b5_mc_decode_zero_unit(const char* bits, size_t bit_len,
                                                     uint8_t* out_data, size_t data_cap, size_t* out_len) {
  if (!bits || (bit_len % 8) != 0) {
    return B5_ERR_INVALID_ARG;
  }
  const size_t needed = bit_len / 8;
  if (out_len) {
    *out_len = needed;
  }
  if (!out_data || data_cap < needed) {
    return !out_data ? B5_ERR_INVALID_ARG : B5_ERR_BUFFER_SMALL;
  }
  for (size_t i = 0; i < needed; ++i) {
    uint8_t b = 0;
    for (int bit = 0; bit < 8; ++bit) {
      const char ch = bits[i * 8 + bit];
      if (ch != '0' && ch != '1') {
        return B5_ERR_FORMAT;
      }
      b = static_cast<uint8_t>((b << 1) | (ch == '1' ? 1u : 0u));
    }
    out_data[i] = b;
  }
  return B5_OK;
}

B5_MACHINECOMPILE_API int32_t b5_mc_emit_bcfmlzu_stub(const char* entry_name,
                                                      uint32_t return_code,
                                                      uint8_t* out_code, size_t code_cap, size_t* out_len) {
  // BCFMLZU baslik (7 byte + 1 pad = 8 byte) + x86_64 "mov eax, imm32; ret" (6 byte) + CRC64 (8 byte) = 22 byte
  static constexpr uint8_t kMagic[8] = { 'B', 'C', 'F', 'M', 'L', 'Z', 'U', 0x05 };
  constexpr size_t kStubSize = 22;
  if (out_len) {
    *out_len = kStubSize;
  }
  if (!out_code || code_cap < kStubSize) {
    return !out_code ? B5_ERR_INVALID_ARG : B5_ERR_BUFFER_SMALL;
  }
  (void)entry_name;
  std::memcpy(out_code, kMagic, 8);
  // B8 xx xx xx xx C3 -> mov eax, return_code; ret (gercek calistirilabilir x86_64 komut dizisi)
  out_code[8] = 0xB8;
  std::memcpy(out_code + 9, &return_code, 4);
  out_code[13] = 0xC3;
  const uint64_t crc = b5_arch64_crc64_ecma(out_code, 14);
  std::memcpy(out_code + 14, &crc, 8);
  return B5_OK;
}

B5_MACHINECOMPILE_API uint64_t b5_mc_crc64(const uint8_t* data, size_t len) {
  return b5_arch64_crc64_ecma(data, len);
}

B5_MACHINECOMPILE_API int32_t b5_mc_verify_unit(const uint8_t* data, size_t len, uint64_t expected_crc64,
                                                B5MachineUnit* out_info) {
  if (!out_info) {
    return B5_ERR_INVALID_ARG;
  }
  std::memset(out_info, 0, sizeof(*out_info));
  const uint64_t actual = b5_arch64_crc64_ecma(data, len);
  out_info->crc64         = actual;
  out_info->raw_size      = static_cast<uint32_t>(len);
  out_info->bit_count     = static_cast<uint32_t>(len * 8);
  out_info->x64_stub_size = 22u;
  out_info->valid         = (actual == expected_crc64) ? 1u : 0u;
  return out_info->valid ? B5_OK : B5_ERR_CHECKSUM;
}

} // extern "C"
