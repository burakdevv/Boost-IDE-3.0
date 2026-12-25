/**
 * @file    arch64_dll.cpp
 * @module  Core.Arch64
 * @purpose x86_64 CPUID ozellik tespiti (AVX2/SSE4.2/FMA3), CRC64-ECMA ve
 *          Ryzen 5 5600 (AVX2) uyumlu hizali vektor matematik yardimcilarini saglar.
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
#include <array>
#include <bit>
#include <cstdint>
#include <cstring>
#include <immintrin.h>
#include <intrin.h>
#include <thread>

namespace {

// ECMA-182 CRC-64 (0xC96C5795D7870F42 ters polinomu) tablosu derleme zamaninda uretilir.
constexpr std::array<uint64_t, 256> make_crc64_table() noexcept {
  std::array<uint64_t, 256> table{};
  for (uint64_t i = 0; i < 256; ++i) {
    uint64_t c = i;
    for (int bit = 0; bit < 8; ++bit) {
      c = (c & 1ull) ? (0xC96C5795D7870F42ull ^ (c >> 1)) : (c >> 1);
    }
    table[i] = c;
  }
  return table;
}

constexpr auto kCrc64Table = make_crc64_table();

bool cpu_supports_avx2() noexcept {
  int info[4]{};
  __cpuid(info, 0);
  if (info[0] < 7) {
    return false;
  }
  __cpuid(info, 1);
  const bool os_xsave = (info[2] & (1 << 27)) != 0;
  const bool avx      = (info[2] & (1 << 28)) != 0;
  if (!os_xsave || !avx) {
    return false;
  }
  // XCR0 ile isletim sisteminin YMM yazmaclarini gercekten kaydettigini dogrula.
  const unsigned long long xcr0 = _xgetbv(0);
  if ((xcr0 & 0x6ull) != 0x6ull) {
    return false;
  }
  __cpuidex(info, 7, 0);
  return (info[1] & (1 << 5)) != 0;
}

} // namespace

extern "C" {

B5_ARCH64_API int32_t b5_arch64_detect_cpu(B5CpuFeatures* out_features) {
  if (!out_features) {
    return B5_ERR_INVALID_ARG;
  }
  std::memset(out_features, 0, sizeof(*out_features));

  int info[4]{};
  __cpuid(info, 0);
  const int max_leaf = info[0];
  std::memcpy(out_features->vendor + 0, &info[1], 4);
  std::memcpy(out_features->vendor + 4, &info[3], 4);
  std::memcpy(out_features->vendor + 8, &info[2], 4);
  out_features->vendor[12] = '\0';

  if (max_leaf >= 1) {
    __cpuid(info, 1);
    out_features->has_sse42  = (info[2] & (1 << 20)) ? 1u : 0u;
    out_features->has_popcnt = (info[2] & (1 << 23)) ? 1u : 0u;
    out_features->has_avx    = (info[2] & (1 << 28)) ? 1u : 0u;
    out_features->has_fma3   = (info[2] & (1 << 12)) ? 1u : 0u;
  }
  if (max_leaf >= 7) {
    __cpuidex(info, 7, 0);
    out_features->has_avx2    = ((info[1] & (1 << 5)) && cpu_supports_avx2()) ? 1u : 0u;
    out_features->has_bmi2    = (info[1] & (1 << 8)) ? 1u : 0u;
    out_features->has_avx512f = (info[1] & (1 << 16)) ? 1u : 0u;
  }

  // Islemci marka dizesini (brand string) genisletilmis CPUID yapraklarindan oku.
  __cpuid(info, static_cast<int>(0x80000000u));
  const unsigned int max_ext = static_cast<unsigned int>(info[0]);
  if (max_ext >= 0x80000004u) {
    char raw_brand[49]{};
    __cpuid(reinterpret_cast<int*>(raw_brand + 0),  static_cast<int>(0x80000002u));
    __cpuid(reinterpret_cast<int*>(raw_brand + 16), static_cast<int>(0x80000003u));
    __cpuid(reinterpret_cast<int*>(raw_brand + 32), static_cast<int>(0x80000004u));
    raw_brand[48] = '\0';
    const char* p = raw_brand;
    while (*p == ' ') { ++p; }
    std::strncpy(out_features->brand, p, sizeof(out_features->brand) - 1);
  } else {
    std::strncpy(out_features->brand, "x86_64 CPU", sizeof(out_features->brand) - 1);
  }

  out_features->logical_threads = std::max(1u, std::thread::hardware_concurrency());
  return B5_OK;
}

B5_ARCH64_API uint64_t b5_arch64_bswap64(uint64_t v) {
  return _byteswap_uint64(v);
}

B5_ARCH64_API uint64_t b5_arch64_rotl64(uint64_t v, uint32_t shift) {
  return std::rotl(v, static_cast<int>(shift & 63u));
}

B5_ARCH64_API uint64_t b5_arch64_rotr64(uint64_t v, uint32_t shift) {
  return std::rotr(v, static_cast<int>(shift & 63u));
}

B5_ARCH64_API uint64_t b5_arch64_popcnt64(uint64_t v) {
  return static_cast<uint64_t>(std::popcount(v));
}

B5_ARCH64_API uint64_t b5_arch64_align_up64(uint64_t v, uint64_t alignment) {
  if (alignment <= 1ull) {
    return v;
  }
  const uint64_t mask = alignment - 1ull;
  if ((alignment & mask) == 0ull) {
    return (v + mask) & ~mask;
  }
  const uint64_t rem = v % alignment;
  return rem == 0ull ? v : v + (alignment - rem);
}

B5_ARCH64_API uint64_t b5_arch64_crc64_update(uint64_t seed, const uint8_t* data, size_t len) {
  if (!data && len > 0) {
    return seed;
  }
  uint64_t crc = ~seed;
  for (size_t i = 0; i < len; ++i) {
    crc = kCrc64Table[(crc ^ data[i]) & 0xFFull] ^ (crc >> 8);
  }
  return ~crc;
}

B5_ARCH64_API uint64_t b5_arch64_crc64_ecma(const uint8_t* data, size_t len) {
  return b5_arch64_crc64_update(0ull, data, len);
}

B5_ARCH64_API int32_t b5_arch64_vec_add_f32(const float* a, const float* b, float* out, size_t count) {
  if (!a || !b || !out) {
    return B5_ERR_INVALID_ARG;
  }
  size_t i = 0;
  // AVX2 destekliyse 8'li float vektör toplama (Zen 3 Ryzen 5 5600 tam hiz).
  if (cpu_supports_avx2()) {
    for (; i + 8 <= count; i += 8) {
      const __m256 va = _mm256_loadu_ps(a + i);
      const __m256 vb = _mm256_loadu_ps(b + i);
      _mm256_storeu_ps(out + i, _mm256_add_ps(va, vb));
    }
  }
  for (; i < count; ++i) {
    out[i] = a[i] + b[i];
  }
  return B5_OK;
}

B5_ARCH64_API float b5_arch64_vec_dot_f32(const float* a, const float* b, size_t count) {
  if (!a || !b || count == 0) {
    return 0.0f;
  }
  size_t i = 0;
  float sum = 0.0f;
  if (cpu_supports_avx2()) {
    __m256 acc = _mm256_setzero_ps();
    for (; i + 8 <= count; i += 8) {
      const __m256 va = _mm256_loadu_ps(a + i);
      const __m256 vb = _mm256_loadu_ps(b + i);
      acc = _mm256_add_ps(acc, _mm256_mul_ps(va, vb));
    }
    alignas(32) float tmp[8]{};
    _mm256_store_ps(tmp, acc);
    for (float v : tmp) {
      sum += v;
    }
  }
  for (; i < count; ++i) {
    sum += a[i] * b[i];
  }
  return sum;
}

B5_ARCH64_API uint64_t b5_arch64_recommended_workers(void) {
  // amd.txt kurali: OS ve UI icin en az 2 izlek her zaman bos birakilir (maks 10).
  const uint32_t logical = std::thread::hardware_concurrency();
  if (logical <= 2u) {
    return 1ull;
  }
  const uint32_t avail = logical - 2u;
  return static_cast<uint64_t>(avail > 10u ? 10u : avail);
}

} // extern "C"
