/**
 * @file    arch32_dll.cpp
 * @module  Core.Arch32
 * @purpose 32-bit uyumluluk tanimlayicilari (compatibility descriptors), endian donusumu,
 *          bit operasyonlari ve IEEE CRC-32 saglar.
 */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "b5_api.h"

#include <array>
#include <bit>
#include <cstdint>
#include <cstring>

namespace {

// IEEE 802.3 CRC-32 (0xEDB88320 ters polinomu) tablosu derleme zamaninda uretilir.
constexpr std::array<uint32_t, 256> make_crc32_table() noexcept {
  std::array<uint32_t, 256> table{};
  for (uint32_t i = 0; i < 256; ++i) {
    uint32_t c = i;
    for (int bit = 0; bit < 8; ++bit) {
      c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
    }
    table[i] = c;
  }
  return table;
}

constexpr auto kCrc32Table = make_crc32_table();

} // namespace

extern "C" {

B5_ARCH32_API int32_t b5_arch32_get_desc(B5Arch32Desc* out_desc) {
  if (!out_desc) {
    return B5_ERR_INVALID_ARG;
  }
  std::memset(out_desc, 0, sizeof(*out_desc));
  out_desc->pointer_size       = 4u;
  out_desc->word_bits          = 32u;
  out_desc->endian_little      = 1u;
  out_desc->alignment_default  = 4u;
  out_desc->max_addressable_mb = 4096u;
  std::strncpy(out_desc->abi_name, "x86-ilp32-compat", sizeof(out_desc->abi_name) - 1);
  return B5_OK;
}

B5_ARCH32_API uint16_t b5_arch32_bswap16(uint16_t v) {
  return static_cast<uint16_t>((v >> 8) | (v << 8));
}

B5_ARCH32_API uint32_t b5_arch32_bswap32(uint32_t v) {
  return ((v & 0x000000FFu) << 24) |
         ((v & 0x0000FF00u) << 8)  |
         ((v & 0x00FF0000u) >> 8)  |
         ((v & 0xFF000000u) >> 24);
}

B5_ARCH32_API uint32_t b5_arch32_rotl32(uint32_t v, uint32_t shift) {
  return std::rotl(v, static_cast<int>(shift & 31u));
}

B5_ARCH32_API uint32_t b5_arch32_rotr32(uint32_t v, uint32_t shift) {
  return std::rotr(v, static_cast<int>(shift & 31u));
}

B5_ARCH32_API uint32_t b5_arch32_popcnt32(uint32_t v) {
  return static_cast<uint32_t>(std::popcount(v));
}

B5_ARCH32_API uint32_t b5_arch32_clz32(uint32_t v) {
  return static_cast<uint32_t>(std::countl_zero(v));
}

B5_ARCH32_API uint32_t b5_arch32_ctz32(uint32_t v) {
  return static_cast<uint32_t>(std::countr_zero(v));
}

B5_ARCH32_API uint32_t b5_arch32_align_up(uint32_t v, uint32_t alignment) {
  if (alignment <= 1u) {
    return v;
  }
  const uint32_t mask = alignment - 1u;
  if ((alignment & mask) == 0u) {
    return (v + mask) & ~mask;
  }
  const uint32_t rem = v % alignment;
  return rem == 0u ? v : v + (alignment - rem);
}

B5_ARCH32_API uint32_t b5_arch32_crc32_update(uint32_t seed, const uint8_t* data, size_t len) {
  if (!data && len > 0) {
    return seed;
  }
  uint32_t crc = ~seed;
  for (size_t i = 0; i < len; ++i) {
    crc = kCrc32Table[(crc ^ data[i]) & 0xFFu] ^ (crc >> 8);
  }
  return ~crc;
}

B5_ARCH32_API uint32_t b5_arch32_crc32(const uint8_t* data, size_t len) {
  return b5_arch32_crc32_update(0u, data, len);
}

} // extern "C"
