/**
 * @file    c_bit_mem_core.c
 * @module  Boost.CCore.BitColorRngGeom
 * @purpose Boost saf C11 çekirdek kütüphanesinin Kategori 3 (105 fonksiyon)
 *          gerçekleştirmesini içerir: bit manipülasyonu, paketli 0xRRGGBBAA
 *          renk uzayı (RGB/HSV/HSL/WCAG kontrast/harmanlama), PCG32/SplitMix64/
 *          Xoshiro256** PRNG + prosedürel gürültü (value noise/fBm/UUID v4) ve
 *          2D/3D geometri/çarpışma/ışın (raycast) testleri.
 *          Bağımlılıklar: boost_c_core.h, <math.h>, <stddef.h>, <stdint.h>, <stdio.h>.
 */

#include "boost_c_core.h"

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

static const double BC_BM_PI = 3.14159265358979323846264338327950288;
static const double BC_BM_TWO_PI = 6.28318530717958647692528676655900577;
static const double BC_BM_EPS = 1e-12;

/* İş parçacığı yerel (thread-local) PRNG durumu: veri yarışını önler, kilit gerektirmez. */
#if defined(_MSC_VER)
  #define BC_TLS __declspec(thread)
#elif defined(__STDC_VERSION__) && (__STDC_VERSION__ >= 201112L) && !defined(__STDC_NO_THREADS__)
  #define BC_TLS _Thread_local
#else
  #define BC_TLS
#endif

static BC_TLS uint64_t g_pcg_state = 0x853C49E6748FEA9BULL;
static BC_TLS uint64_t g_pcg_inc = 0xDA3E39CB94B95BDBULL;

static BC_TLS uint64_t g_xoshiro_s[4] = {
  0x9E3779B97F4A7C15ULL,
  0xBF58476D1CE4E5B9ULL,
  0x94D049BB133111EBULL,
  0xD6E8FEB86659FD93ULL
};

/* ============================================================================
 * İÇ YARDIMCILAR (SIKIŞTIRMA VE KANAL DÖNÜŞÜMÜ)
 * ============================================================================ */

static double bc_bm_clamp01(double x) {
  if (x < 0.0) { return 0.0; }
  if (x > 1.0) { return 1.0; }
  return x;
}

static uint8_t bc_bm_f64_to_u8(double x) {
  double c = bc_bm_clamp01(x);
  return (uint8_t)floor(c * 255.0 + 0.5);
}

static int32_t bc_bm_hex_nibble(int32_t ch) {
  if (ch >= '0' && ch <= '9') { return ch - '0'; }
  if (ch >= 'a' && ch <= 'f') { return 10 + (ch - 'a'); }
  if (ch >= 'A' && ch <= 'F') { return 10 + (ch - 'A'); }
  return -1;
}

/* ============================================================================
 * BİT DÜZEYİ İŞLEMLER (25 FONKSİYON)
 * ============================================================================ */

BOOST_CCORE_API int32_t bc_bit_get(uint64_t x, uint32_t bit) {
  if (bit >= 64U) {
    return 0;
  }
  return (int32_t)((x >> bit) & 1ULL);
}

BOOST_CCORE_API uint64_t bc_bit_set(uint64_t x, uint32_t bit) {
  if (bit >= 64U) {
    return x;
  }
  return x | (1ULL << bit);
}

BOOST_CCORE_API uint64_t bc_bit_clear(uint64_t x, uint32_t bit) {
  if (bit >= 64U) {
    return x;
  }
  return x & ~(1ULL << bit);
}

BOOST_CCORE_API uint64_t bc_bit_toggle(uint64_t x, uint32_t bit) {
  if (bit >= 64U) {
    return x;
  }
  return x ^ (1ULL << bit);
}

BOOST_CCORE_API uint32_t bc_bit_popcount32(uint32_t x) {
  /* SWAR (SIMD Within A Register) algoritması: O(1), dal (branch) içermez. */
  x = x - ((x >> 1) & 0x55555555U);
  x = (x & 0x33333333U) + ((x >> 2) & 0x33333333U);
  x = (x + (x >> 4)) & 0x0F0F0F0FU;
  return (x * 0x01010101U) >> 24;
}

BOOST_CCORE_API uint32_t bc_bit_popcount64(uint64_t x) {
  x = x - ((x >> 1) & 0x5555555555555555ULL);
  x = (x & 0x3333333333333333ULL) + ((x >> 2) & 0x3333333333333333ULL);
  x = (x + (x >> 4)) & 0x0F0F0F0F0F0F0F0FULL;
  return (uint32_t)((x * 0x0101010101010101ULL) >> 56);
}

BOOST_CCORE_API uint32_t bc_bit_clz32(uint32_t x) {
  if (x == 0U) {
    return 32U;
  }
  uint32_t n = 0U;
  if ((x & 0xFFFF0000U) == 0U) { n += 16U; x <<= 16; }
  if ((x & 0xFF000000U) == 0U) { n += 8U;  x <<= 8;  }
  if ((x & 0xF0000000U) == 0U) { n += 4U;  x <<= 4;  }
  if ((x & 0xC0000000U) == 0U) { n += 2U;  x <<= 2;  }
  if ((x & 0x80000000U) == 0U) { n += 1U; }
  return n;
}

BOOST_CCORE_API uint32_t bc_bit_clz64(uint64_t x) {
  if (x == 0ULL) {
    return 64U;
  }
  uint32_t n = 0U;
  if ((x & 0xFFFFFFFF00000000ULL) == 0ULL) { n += 32U; x <<= 32; }
  if ((x & 0xFFFF000000000000ULL) == 0ULL) { n += 16U; x <<= 16; }
  if ((x & 0xFF00000000000000ULL) == 0ULL) { n += 8U;  x <<= 8;  }
  if ((x & 0xF000000000000000ULL) == 0ULL) { n += 4U;  x <<= 4;  }
  if ((x & 0xC000000000000000ULL) == 0ULL) { n += 2U;  x <<= 2;  }
  if ((x & 0x8000000000000000ULL) == 0ULL) { n += 1U; }
  return n;
}

BOOST_CCORE_API uint32_t bc_bit_ctz32(uint32_t x) {
  if (x == 0U) {
    return 32U;
  }
  uint32_t n = 0U;
  if ((x & 0x0000FFFFU) == 0U) { n += 16U; x >>= 16; }
  if ((x & 0x000000FFU) == 0U) { n += 8U;  x >>= 8;  }
  if ((x & 0x0000000FU) == 0U) { n += 4U;  x >>= 4;  }
  if ((x & 0x00000003U) == 0U) { n += 2U;  x >>= 2;  }
  if ((x & 0x00000001U) == 0U) { n += 1U; }
  return n;
}

BOOST_CCORE_API uint32_t bc_bit_ctz64(uint64_t x) {
  if (x == 0ULL) {
    return 64U;
  }
  uint32_t n = 0U;
  if ((x & 0x00000000FFFFFFFFULL) == 0ULL) { n += 32U; x >>= 32; }
  if ((x & 0x000000000000FFFFULL) == 0ULL) { n += 16U; x >>= 16; }
  if ((x & 0x00000000000000FFULL) == 0ULL) { n += 8U;  x >>= 8;  }
  if ((x & 0x000000000000000FULL) == 0ULL) { n += 4U;  x >>= 4;  }
  if ((x & 0x0000000000000003ULL) == 0ULL) { n += 2U;  x >>= 2;  }
  if ((x & 0x0000000000000001ULL) == 0ULL) { n += 1U; }
  return n;
}

BOOST_CCORE_API uint32_t bc_bit_rotl32(uint32_t x, uint32_t r) {
  r &= 31U;
  return (r == 0U) ? x : ((x << r) | (x >> (32U - r)));
}

BOOST_CCORE_API uint32_t bc_bit_rotr32(uint32_t x, uint32_t r) {
  r &= 31U;
  return (r == 0U) ? x : ((x >> r) | (x << (32U - r)));
}

BOOST_CCORE_API uint64_t bc_bit_rotl64(uint64_t x, uint32_t r) {
  r &= 63U;
  return (r == 0U) ? x : ((x << r) | (x >> (64U - r)));
}

BOOST_CCORE_API uint64_t bc_bit_rotr64(uint64_t x, uint32_t r) {
  r &= 63U;
  return (r == 0U) ? x : ((x >> r) | (x << (64U - r)));
}

BOOST_CCORE_API uint16_t bc_bit_bswap16(uint16_t x) {
  return (uint16_t)(((x & 0x00FFU) << 8) | ((x & 0xFF00U) >> 8));
}

BOOST_CCORE_API uint32_t bc_bit_bswap32(uint32_t x) {
  return ((x & 0x000000FFU) << 24) |
         ((x & 0x0000FF00U) << 8) |
         ((x & 0x00FF0000U) >> 8) |
         ((x & 0xFF000000U) >> 24);
}

BOOST_CCORE_API uint64_t bc_bit_bswap64(uint64_t x) {
  return ((x & 0x00000000000000FFULL) << 56) |
         ((x & 0x000000000000FF00ULL) << 40) |
         ((x & 0x0000000000FF0000ULL) << 24) |
         ((x & 0x00000000FF000000ULL) << 8) |
         ((x & 0x000000FF00000000ULL) >> 8) |
         ((x & 0x0000FF0000000000ULL) >> 24) |
         ((x & 0x00FF000000000000ULL) >> 40) |
         ((x & 0xFF00000000000000ULL) >> 56);
}

BOOST_CCORE_API uint32_t bc_bit_reverse32(uint32_t x) {
  x = ((x >> 1) & 0x55555555U) | ((x & 0x55555555U) << 1);
  x = ((x >> 2) & 0x33333333U) | ((x & 0x33333333U) << 2);
  x = ((x >> 4) & 0x0F0F0F0FU) | ((x & 0x0F0F0F0FU) << 4);
  x = ((x >> 8) & 0x00FF00FFU) | ((x & 0x00FF00FFU) << 8);
  return (x >> 16) | (x << 16);
}

BOOST_CCORE_API int32_t bc_bit_parity32(uint32_t x) {
  return (int32_t)(bc_bit_popcount32(x) & 1U);
}

BOOST_CCORE_API int32_t bc_bit_parity64(uint64_t x) {
  return (int32_t)(bc_bit_popcount64(x) & 1U);
}

BOOST_CCORE_API uint64_t bc_bit_mask(uint32_t width) {
  if (width == 0U) {
    return 0ULL;
  }
  if (width >= 64U) {
    return UINT64_MAX;
  }
  return (1ULL << width) - 1ULL;
}

BOOST_CCORE_API uint64_t bc_bit_extract(uint64_t x, uint32_t offset, uint32_t width) {
  if (offset >= 64U || width == 0U) {
    return 0ULL;
  }
  return (x >> offset) & bc_bit_mask(width);
}

BOOST_CCORE_API uint64_t bc_bit_insert(uint64_t x, uint64_t val, uint32_t offset, uint32_t width) {
  if (offset >= 64U || width == 0U) {
    return x;
  }
  uint64_t mask = bc_bit_mask(width);
  uint64_t shifted_mask = mask << offset;
  return (x & ~shifted_mask) | ((val & mask) << offset);
}

BOOST_CCORE_API uint64_t bc_bit_align_up(uint64_t val, uint64_t align) {
  if (align <= 1ULL) {
    return val;
  }
  /* Hizalama 2'nin kuvvetiyse hızlı bit maskesi, değilse modüler yuvarlama kullanılır. */
  if ((align & (align - 1ULL)) == 0ULL) {
    return (val + align - 1ULL) & ~(align - 1ULL);
  }
  uint64_t rem = val % align;
  return (rem == 0ULL) ? val : (val + (align - rem));
}

BOOST_CCORE_API uint64_t bc_bit_align_down(uint64_t val, uint64_t align) {
  if (align <= 1ULL) {
    return val;
  }
  if ((align & (align - 1ULL)) == 0ULL) {
    return val & ~(align - 1ULL);
  }
  return val - (val % align);
}

/* ============================================================================
 * RENK İŞLEMLERİ: PAKETLİ 0xRRGGBBAA (30 FONKSİYON)
 * ============================================================================ */

BOOST_CCORE_API uint32_t bc_color_pack_rgba(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
  return ((uint32_t)r << 24) | ((uint32_t)g << 16) | ((uint32_t)b << 8) | (uint32_t)a;
}

BOOST_CCORE_API uint32_t bc_color_pack_rgb(uint8_t r, uint8_t g, uint8_t b) {
  return bc_color_pack_rgba(r, g, b, 255U);
}

BOOST_CCORE_API uint8_t bc_color_r(uint32_t rgba) {
  return (uint8_t)((rgba >> 24) & 0xFFU);
}

BOOST_CCORE_API uint8_t bc_color_g(uint32_t rgba) {
  return (uint8_t)((rgba >> 16) & 0xFFU);
}

BOOST_CCORE_API uint8_t bc_color_b(uint32_t rgba) {
  return (uint8_t)((rgba >> 8) & 0xFFU);
}

BOOST_CCORE_API uint8_t bc_color_a(uint32_t rgba) {
  return (uint8_t)(rgba & 0xFFU);
}

BOOST_CCORE_API uint32_t bc_color_with_alpha(uint32_t rgba, uint8_t a) {
  return (rgba & 0xFFFFFF00U) | (uint32_t)a;
}

BOOST_CCORE_API uint32_t bc_color_lerp(uint32_t c1, uint32_t c2, double t) {
  t = bc_bm_clamp01(t);
  double r = (double)bc_color_r(c1) + ((double)bc_color_r(c2) - (double)bc_color_r(c1)) * t;
  double g = (double)bc_color_g(c1) + ((double)bc_color_g(c2) - (double)bc_color_g(c1)) * t;
  double b = (double)bc_color_b(c1) + ((double)bc_color_b(c2) - (double)bc_color_b(c1)) * t;
  double a = (double)bc_color_a(c1) + ((double)bc_color_a(c2) - (double)bc_color_a(c1)) * t;
  return bc_color_pack_rgba(
      (uint8_t)floor(r + 0.5),
      (uint8_t)floor(g + 0.5),
      (uint8_t)floor(b + 0.5),
      (uint8_t)floor(a + 0.5));
}

BOOST_CCORE_API uint32_t bc_color_blend_alpha(uint32_t dst, uint32_t src) {
  /* Porter-Duff Source-Over harmanlama denklemi. */
  double sa = (double)bc_color_a(src) / 255.0;
  double da = (double)bc_color_a(dst) / 255.0;
  double out_a = sa + da * (1.0 - sa);
  if (out_a <= BC_BM_EPS) {
    return 0U;
  }
  double sr = (double)bc_color_r(src) / 255.0;
  double sg = (double)bc_color_g(src) / 255.0;
  double sb = (double)bc_color_b(src) / 255.0;
  double dr = (double)bc_color_r(dst) / 255.0;
  double dg = (double)bc_color_g(dst) / 255.0;
  double db = (double)bc_color_b(dst) / 255.0;

  double inv_sa = 1.0 - sa;
  double out_r = (sr * sa + dr * da * inv_sa) / out_a;
  double out_g = (sg * sa + dg * da * inv_sa) / out_a;
  double out_b = (sb * sa + db * da * inv_sa) / out_a;
  return bc_color_pack_rgba(
      bc_bm_f64_to_u8(out_r),
      bc_bm_f64_to_u8(out_g),
      bc_bm_f64_to_u8(out_b),
      bc_bm_f64_to_u8(out_a));
}

BOOST_CCORE_API uint32_t bc_color_blend_add(uint32_t dst, uint32_t src) {
  uint32_t r = (uint32_t)bc_color_r(dst) + (uint32_t)bc_color_r(src);
  uint32_t g = (uint32_t)bc_color_g(dst) + (uint32_t)bc_color_g(src);
  uint32_t b = (uint32_t)bc_color_b(dst) + (uint32_t)bc_color_b(src);
  uint32_t a = (uint32_t)bc_color_a(dst) + (uint32_t)bc_color_a(src);
  return bc_color_pack_rgba(
      (uint8_t)(r > 255U ? 255U : r),
      (uint8_t)(g > 255U ? 255U : g),
      (uint8_t)(b > 255U ? 255U : b),
      (uint8_t)(a > 255U ? 255U : a));
}

BOOST_CCORE_API uint32_t bc_color_blend_multiply(uint32_t dst, uint32_t src) {
  uint8_t r = (uint8_t)(((uint32_t)bc_color_r(dst) * (uint32_t)bc_color_r(src) + 127U) / 255U);
  uint8_t g = (uint8_t)(((uint32_t)bc_color_g(dst) * (uint32_t)bc_color_g(src) + 127U) / 255U);
  uint8_t b = (uint8_t)(((uint32_t)bc_color_b(dst) * (uint32_t)bc_color_b(src) + 127U) / 255U);
  uint8_t a = (uint8_t)(((uint32_t)bc_color_a(dst) * (uint32_t)bc_color_a(src) + 127U) / 255U);
  return bc_color_pack_rgba(r, g, b, a);
}

BOOST_CCORE_API uint32_t bc_color_blend_screen(uint32_t dst, uint32_t src) {
  double dr = (double)bc_color_r(dst) / 255.0;
  double dg = (double)bc_color_g(dst) / 255.0;
  double db = (double)bc_color_b(dst) / 255.0;
  double sr = (double)bc_color_r(src) / 255.0;
  double sg = (double)bc_color_g(src) / 255.0;
  double sb = (double)bc_color_b(src) / 255.0;
  double r = 1.0 - (1.0 - dr) * (1.0 - sr);
  double g = 1.0 - (1.0 - dg) * (1.0 - sg);
  double b = 1.0 - (1.0 - db) * (1.0 - sb);
  return bc_color_pack_rgba(bc_bm_f64_to_u8(r), bc_bm_f64_to_u8(g), bc_bm_f64_to_u8(b), bc_color_a(dst));
}

BOOST_CCORE_API uint32_t bc_color_invert(uint32_t rgba) {
  return bc_color_pack_rgba(
      (uint8_t)(255U - bc_color_r(rgba)),
      (uint8_t)(255U - bc_color_g(rgba)),
      (uint8_t)(255U - bc_color_b(rgba)),
      bc_color_a(rgba));
}

BOOST_CCORE_API uint32_t bc_color_grayscale(uint32_t rgba) {
  /* ITU-R BT.709 algısal parlaklık katsayıları. */
  double y = 0.2126 * (double)bc_color_r(rgba) +
             0.7152 * (double)bc_color_g(rgba) +
             0.0722 * (double)bc_color_b(rgba);
  uint8_t g = (uint8_t)floor(y + 0.5);
  return bc_color_pack_rgba(g, g, g, bc_color_a(rgba));
}

BOOST_CCORE_API double bc_color_srgb_to_linear(double channel_0_1) {
  double c = bc_bm_clamp01(channel_0_1);
  /* IEC 61966-2-1 / WCAG 2.1 sRGB elektro-optik transfer fonksiyonu. */
  if (c <= 0.04045) {
    return c / 12.92;
  }
  return pow((c + 0.055) / 1.055, 2.4);
}

BOOST_CCORE_API double bc_color_luminance(uint32_t rgba) {
  double r = bc_color_srgb_to_linear((double)bc_color_r(rgba) / 255.0);
  double g = bc_color_srgb_to_linear((double)bc_color_g(rgba) / 255.0);
  double b = bc_color_srgb_to_linear((double)bc_color_b(rgba) / 255.0);
  return 0.2126 * r + 0.7152 * g + 0.0722 * b;
}

BOOST_CCORE_API double bc_color_contrast_ratio(uint32_t fg, uint32_t bg) {
  double l1 = bc_color_luminance(fg);
  double l2 = bc_color_luminance(bg);
  if (l2 > l1) {
    double tmp = l1;
    l1 = l2;
    l2 = tmp;
  }
  return (l1 + 0.05) / (l2 + 0.05);
}

BOOST_CCORE_API uint32_t bc_color_darken(uint32_t rgba, double amount) {
  double f = 1.0 - bc_bm_clamp01(amount);
  return bc_color_pack_rgba(
      bc_bm_f64_to_u8(((double)bc_color_r(rgba) / 255.0) * f),
      bc_bm_f64_to_u8(((double)bc_color_g(rgba) / 255.0) * f),
      bc_bm_f64_to_u8(((double)bc_color_b(rgba) / 255.0) * f),
      bc_color_a(rgba));
}

BOOST_CCORE_API uint32_t bc_color_lighten(uint32_t rgba, double amount) {
  double t = bc_bm_clamp01(amount);
  double r = (double)bc_color_r(rgba) / 255.0;
  double g = (double)bc_color_g(rgba) / 255.0;
  double b = (double)bc_color_b(rgba) / 255.0;
  return bc_color_pack_rgba(
      bc_bm_f64_to_u8(r + (1.0 - r) * t),
      bc_bm_f64_to_u8(g + (1.0 - g) * t),
      bc_bm_f64_to_u8(b + (1.0 - b) * t),
      bc_color_a(rgba));
}

BOOST_CCORE_API uint32_t bc_color_saturate(uint32_t rgba, double amount) {
  double h = bc_color_to_hsv_h(rgba);
  double s = bc_bm_clamp01(bc_color_to_hsv_s(rgba) + amount);
  double v = bc_color_to_hsv_v(rgba);
  return bc_color_from_hsv(h, s, v, bc_color_a(rgba));
}

BOOST_CCORE_API uint32_t bc_color_desaturate(uint32_t rgba, double amount) {
  double h = bc_color_to_hsv_h(rgba);
  double s = bc_bm_clamp01(bc_color_to_hsv_s(rgba) - amount);
  double v = bc_color_to_hsv_v(rgba);
  return bc_color_from_hsv(h, s, v, bc_color_a(rgba));
}

BOOST_CCORE_API uint32_t bc_color_from_hsv(double h_deg, double s, double v, uint8_t a) {
  s = bc_bm_clamp01(s);
  v = bc_bm_clamp01(v);
  double h = fmod(h_deg, 360.0);
  if (h < 0.0) {
    h += 360.0;
  }
  double c = v * s;
  double hp = h / 60.0;
  double x = c * (1.0 - fabs(fmod(hp, 2.0) - 1.0));
  double r1 = 0.0, g1 = 0.0, b1 = 0.0;
  if (hp < 1.0)      { r1 = c; g1 = x; b1 = 0.0; }
  else if (hp < 2.0) { r1 = x; g1 = c; b1 = 0.0; }
  else if (hp < 3.0) { r1 = 0.0; g1 = c; b1 = x; }
  else if (hp < 4.0) { r1 = 0.0; g1 = x; b1 = c; }
  else if (hp < 5.0) { r1 = x; g1 = 0.0; b1 = c; }
  else               { r1 = c; g1 = 0.0; b1 = x; }
  double m = v - c;
  return bc_color_pack_rgba(bc_bm_f64_to_u8(r1 + m), bc_bm_f64_to_u8(g1 + m), bc_bm_f64_to_u8(b1 + m), a);
}

BOOST_CCORE_API uint32_t bc_color_from_hsl(double h_deg, double s, double l, uint8_t a) {
  s = bc_bm_clamp01(s);
  l = bc_bm_clamp01(l);
  double h = fmod(h_deg, 360.0);
  if (h < 0.0) {
    h += 360.0;
  }
  double c = (1.0 - fabs(2.0 * l - 1.0)) * s;
  double hp = h / 60.0;
  double x = c * (1.0 - fabs(fmod(hp, 2.0) - 1.0));
  double r1 = 0.0, g1 = 0.0, b1 = 0.0;
  if (hp < 1.0)      { r1 = c; g1 = x; b1 = 0.0; }
  else if (hp < 2.0) { r1 = x; g1 = c; b1 = 0.0; }
  else if (hp < 3.0) { r1 = 0.0; g1 = c; b1 = x; }
  else if (hp < 4.0) { r1 = 0.0; g1 = x; b1 = c; }
  else if (hp < 5.0) { r1 = x; g1 = 0.0; b1 = c; }
  else               { r1 = c; g1 = 0.0; b1 = x; }
  double m = l - c * 0.5;
  return bc_color_pack_rgba(bc_bm_f64_to_u8(r1 + m), bc_bm_f64_to_u8(g1 + m), bc_bm_f64_to_u8(b1 + m), a);
}

BOOST_CCORE_API double bc_color_to_hsv_h(uint32_t rgba) {
  double r = (double)bc_color_r(rgba) / 255.0;
  double g = (double)bc_color_g(rgba) / 255.0;
  double b = (double)bc_color_b(rgba) / 255.0;
  double maxc = (r > g) ? ((r > b) ? r : b) : ((g > b) ? g : b);
  double minc = (r < g) ? ((r < b) ? r : b) : ((g < b) ? g : b);
  double delta = maxc - minc;
  if (delta <= BC_BM_EPS) {
    return 0.0;
  }
  double h = 0.0;
  if (maxc == r) {
    h = 60.0 * fmod((g - b) / delta, 6.0);
  } else if (maxc == g) {
    h = 60.0 * (((b - r) / delta) + 2.0);
  } else {
    h = 60.0 * (((r - g) / delta) + 4.0);
  }
  if (h < 0.0) {
    h += 360.0;
  }
  return h;
}

BOOST_CCORE_API double bc_color_to_hsv_s(uint32_t rgba) {
  double r = (double)bc_color_r(rgba) / 255.0;
  double g = (double)bc_color_g(rgba) / 255.0;
  double b = (double)bc_color_b(rgba) / 255.0;
  double maxc = (r > g) ? ((r > b) ? r : b) : ((g > b) ? g : b);
  double minc = (r < g) ? ((r < b) ? r : b) : ((g < b) ? g : b);
  if (maxc <= BC_BM_EPS) {
    return 0.0;
  }
  return (maxc - minc) / maxc;
}

BOOST_CCORE_API double bc_color_to_hsv_v(uint32_t rgba) {
  double r = (double)bc_color_r(rgba) / 255.0;
  double g = (double)bc_color_g(rgba) / 255.0;
  double b = (double)bc_color_b(rgba) / 255.0;
  return (r > g) ? ((r > b) ? r : b) : ((g > b) ? g : b);
}

BOOST_CCORE_API double bc_color_to_hsl_l(uint32_t rgba) {
  double r = (double)bc_color_r(rgba) / 255.0;
  double g = (double)bc_color_g(rgba) / 255.0;
  double b = (double)bc_color_b(rgba) / 255.0;
  double maxc = (r > g) ? ((r > b) ? r : b) : ((g > b) ? g : b);
  double minc = (r < g) ? ((r < b) ? r : b) : ((g < b) ? g : b);
  return (maxc + minc) * 0.5;
}

BOOST_CCORE_API uint32_t bc_color_from_hex(const char* hex) {
  if (hex == NULL) {
    return 0U;
  }
  if (hex[0] == '#') {
    hex++;
  } else if (hex[0] == '0' && (hex[1] == 'x' || hex[1] == 'X')) {
    hex += 2;
  }
  size_t len = 0;
  while (hex[len] != '\0' && bc_bm_hex_nibble((unsigned char)hex[len]) >= 0) {
    len++;
  }
  if (len == 3) {
    /* #RGB kısa biçimi her nibble iki kez tekrarlanarak genişletilir. */
    uint8_t r = (uint8_t)(bc_bm_hex_nibble((unsigned char)hex[0]) * 17);
    uint8_t g = (uint8_t)(bc_bm_hex_nibble((unsigned char)hex[1]) * 17);
    uint8_t b = (uint8_t)(bc_bm_hex_nibble((unsigned char)hex[2]) * 17);
    return bc_color_pack_rgba(r, g, b, 255U);
  }
  if (len == 4) {
    uint8_t r = (uint8_t)(bc_bm_hex_nibble((unsigned char)hex[0]) * 17);
    uint8_t g = (uint8_t)(bc_bm_hex_nibble((unsigned char)hex[1]) * 17);
    uint8_t b = (uint8_t)(bc_bm_hex_nibble((unsigned char)hex[2]) * 17);
    uint8_t a = (uint8_t)(bc_bm_hex_nibble((unsigned char)hex[3]) * 17);
    return bc_color_pack_rgba(r, g, b, a);
  }
  if (len == 6 || len >= 8) {
    uint8_t r = (uint8_t)((bc_bm_hex_nibble((unsigned char)hex[0]) << 4) | bc_bm_hex_nibble((unsigned char)hex[1]));
    uint8_t g = (uint8_t)((bc_bm_hex_nibble((unsigned char)hex[2]) << 4) | bc_bm_hex_nibble((unsigned char)hex[3]));
    uint8_t b = (uint8_t)((bc_bm_hex_nibble((unsigned char)hex[4]) << 4) | bc_bm_hex_nibble((unsigned char)hex[5]));
    uint8_t a = 255U;
    if (len >= 8) {
      a = (uint8_t)((bc_bm_hex_nibble((unsigned char)hex[6]) << 4) | bc_bm_hex_nibble((unsigned char)hex[7]));
    }
    return bc_color_pack_rgba(r, g, b, a);
  }
  return 0U;
}

BOOST_CCORE_API size_t bc_color_to_hex(uint32_t rgba, int32_t include_alpha, char* out_buf, size_t out_cap) {
  if (out_buf == NULL || out_cap == 0) {
    return 0;
  }
  int n = include_alpha
      ? snprintf(out_buf, out_cap, "#%02X%02X%02X%02X",
                 (unsigned)bc_color_r(rgba), (unsigned)bc_color_g(rgba),
                 (unsigned)bc_color_b(rgba), (unsigned)bc_color_a(rgba))
      : snprintf(out_buf, out_cap, "#%02X%02X%02X",
                 (unsigned)bc_color_r(rgba), (unsigned)bc_color_g(rgba),
                 (unsigned)bc_color_b(rgba));
  if (n < 0) {
    out_buf[0] = '\0';
    return 0;
  }
  return ((size_t)n < out_cap) ? (size_t)n : (out_cap - 1);
}

BOOST_CCORE_API uint32_t bc_color_premultiply(uint32_t rgba) {
  uint32_t a = (uint32_t)bc_color_a(rgba);
  uint8_t r = (uint8_t)(((uint32_t)bc_color_r(rgba) * a + 127U) / 255U);
  uint8_t g = (uint8_t)(((uint32_t)bc_color_g(rgba) * a + 127U) / 255U);
  uint8_t b = (uint8_t)(((uint32_t)bc_color_b(rgba) * a + 127U) / 255U);
  return bc_color_pack_rgba(r, g, b, (uint8_t)a);
}

/* ============================================================================
 * PRNG (PCG32, SPLITMIX64, XOSHIRO256**) VE PROSEDÜREL GÜRÜLTÜ (20 FONKSİYON)
 * ============================================================================ */

BOOST_CCORE_API uint32_t bc_rng_pcg32_step(uint64_t* state, uint64_t inc) {
  if (state == NULL) {
    return 0U;
  }
  uint64_t oldstate = *state;
  /* PCG-XSH-RR 64->32 LCG adımı; artış değeri (inc) her zaman tek olmalıdır. */
  *state = oldstate * 6364136223846793005ULL + (inc | 1ULL);
  uint32_t xorshifted = (uint32_t)(((oldstate >> 18) ^ oldstate) >> 27);
  uint32_t rot = (uint32_t)(oldstate >> 59);
  return (xorshifted >> rot) | (xorshifted << ((0U - rot) & 31U));
}

BOOST_CCORE_API uint64_t bc_rng_splitmix64(uint64_t* state) {
  if (state == NULL) {
    return 0ULL;
  }
  uint64_t z = (*state += 0x9E3779B97F4A7C15ULL);
  z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
  z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
  return z ^ (z >> 31);
}

BOOST_CCORE_API void bc_rng_seed(uint64_t seed) {
  g_pcg_state = 0ULL;
  g_pcg_inc = (seed << 1) | 1ULL;
  (void)bc_rng_pcg32_step(&g_pcg_state, g_pcg_inc);
  g_pcg_state += seed;
  (void)bc_rng_pcg32_step(&g_pcg_state, g_pcg_inc);
}

BOOST_CCORE_API uint32_t bc_rng_next_u32(void) {
  return bc_rng_pcg32_step(&g_pcg_state, g_pcg_inc);
}

BOOST_CCORE_API uint64_t bc_rng_next_u64(void) {
  uint64_t hi = (uint64_t)bc_rng_next_u32();
  uint64_t lo = (uint64_t)bc_rng_next_u32();
  return (hi << 32) | lo;
}

BOOST_CCORE_API double bc_rng_next_f64(void) {
  /* IEEE 754 double 53-bit anlamlı kısmını tam düzgün [0.0, 1.0) aralığına eşler. */
  return (double)(bc_rng_next_u64() >> 11) * (1.0 / 9007199254740992.0);
}

BOOST_CCORE_API int64_t bc_rng_range_i64(int64_t lo, int64_t hi) {
  if (lo > hi) {
    int64_t tmp = lo;
    lo = hi;
    hi = tmp;
  }
  uint64_t span = (uint64_t)hi - (uint64_t)lo;
  if (span == UINT64_MAX) {
    return (int64_t)bc_rng_next_u64();
  }
  uint64_t bound = span + 1ULL;
  /* Modüler yanlılığı (modulo bias) ortadan kaldırmak için reddetme örneklemesi. */
  uint64_t threshold = (0ULL - bound) % bound;
  uint64_t r = 0ULL;
  do {
    r = bc_rng_next_u64();
  } while (r < threshold);
  return (int64_t)((uint64_t)lo + (r % bound));
}

BOOST_CCORE_API double bc_rng_range_f64(double lo, double hi) {
  if (lo > hi) {
    double tmp = lo;
    lo = hi;
    hi = tmp;
  }
  return lo + (hi - lo) * bc_rng_next_f64();
}

BOOST_CCORE_API int32_t bc_rng_chance(double probability) {
  if (probability <= 0.0) {
    return 0;
  }
  if (probability >= 1.0) {
    return 1;
  }
  return (bc_rng_next_f64() < probability) ? 1 : 0;
}

BOOST_CCORE_API int32_t bc_rng_sign(void) {
  return (bc_rng_next_u32() & 1U) ? 1 : -1;
}

BOOST_CCORE_API double bc_rng_gaussian(double mean, double stddev) {
  /* Box-Muller dönüşümü; u1 == 0 için log(0) koruması uygulanır. */
  double u1 = bc_rng_next_f64();
  double u2 = bc_rng_next_f64();
  if (u1 < 1e-15) {
    u1 = 1e-15;
  }
  double z0 = sqrt(-2.0 * log(u1)) * cos(BC_BM_TWO_PI * u2);
  return mean + z0 * stddev;
}

BOOST_CCORE_API void bc_rng_xoshiro_seed(uint64_t seed) {
  uint64_t s = seed;
  g_xoshiro_s[0] = bc_rng_splitmix64(&s);
  g_xoshiro_s[1] = bc_rng_splitmix64(&s);
  g_xoshiro_s[2] = bc_rng_splitmix64(&s);
  g_xoshiro_s[3] = bc_rng_splitmix64(&s);
}

BOOST_CCORE_API uint64_t bc_rng_xoshiro_next_u64(void) {
  /* Blackman & Vigna xoshiro256** standart algoritması. */
  uint64_t result = bc_bit_rotl64(g_xoshiro_s[1] * 5ULL, 7U) * 9ULL;
  uint64_t t = g_xoshiro_s[1] << 17;
  g_xoshiro_s[2] ^= g_xoshiro_s[0];
  g_xoshiro_s[3] ^= g_xoshiro_s[1];
  g_xoshiro_s[1] ^= g_xoshiro_s[2];
  g_xoshiro_s[0] ^= g_xoshiro_s[3];
  g_xoshiro_s[2] ^= t;
  g_xoshiro_s[3] = bc_bit_rotl64(g_xoshiro_s[3], 45U);
  return result;
}

BOOST_CCORE_API double bc_rng_xoshiro_next_f64(void) {
  return (double)(bc_rng_xoshiro_next_u64() >> 11) * (1.0 / 9007199254740992.0);
}

BOOST_CCORE_API int64_t bc_rng_xoshiro_range_i64(int64_t lo, int64_t hi) {
  if (lo > hi) {
    int64_t tmp = lo;
    lo = hi;
    hi = tmp;
  }
  uint64_t span = (uint64_t)hi - (uint64_t)lo;
  if (span == UINT64_MAX) {
    return (int64_t)bc_rng_xoshiro_next_u64();
  }
  uint64_t bound = span + 1ULL;
  uint64_t threshold = (0ULL - bound) % bound;
  uint64_t r = 0ULL;
  do {
    r = bc_rng_xoshiro_next_u64();
  } while (r < threshold);
  return (int64_t)((uint64_t)lo + (r % bound));
}

BOOST_CCORE_API double bc_rng_noise_1d(int64_t x, uint64_t seed) {
  uint64_t h = (uint64_t)x * 0x9E3779B97F4A7C15ULL ^ (seed + 0xBF58476D1CE4E5B9ULL);
  h = bc_rng_splitmix64(&h);
  return (double)(h >> 11) * (1.0 / 9007199254740992.0);
}

BOOST_CCORE_API double bc_rng_noise_2d(int64_t x, int64_t y, uint64_t seed) {
  uint64_t h = ((uint64_t)x * 0x9E3779B97F4A7C15ULL) ^
               ((uint64_t)y * 0xBF58476D1CE4E5B9ULL) ^
               (seed * 0x94D049BB133111EBULL);
  h = bc_rng_splitmix64(&h);
  return (double)(h >> 11) * (1.0 / 9007199254740992.0);
}

BOOST_CCORE_API double bc_rng_value_noise_2d(double x, double y, uint64_t seed) {
  double fx = floor(x);
  double fy = floor(y);
  int64_t ix = (int64_t)fx;
  int64_t iy = (int64_t)fy;
  double tx = x - fx;
  double ty = y - fy;
  /* 3. dereceden Hermite yumuşatma ile ızgara süreksizlikleri giderilir. */
  double ux = tx * tx * (3.0 - 2.0 * tx);
  double uy = ty * ty * (3.0 - 2.0 * ty);

  double n00 = bc_rng_noise_2d(ix,     iy,     seed);
  double n10 = bc_rng_noise_2d(ix + 1, iy,     seed);
  double n01 = bc_rng_noise_2d(ix,     iy + 1, seed);
  double n11 = bc_rng_noise_2d(ix + 1, iy + 1, seed);

  double nx0 = n00 + (n10 - n00) * ux;
  double nx1 = n01 + (n11 - n01) * ux;
  return nx0 + (nx1 - nx0) * uy;
}

BOOST_CCORE_API double bc_rng_fbm_2d(double x, double y, int32_t octaves, uint64_t seed) {
  if (octaves <= 0) {
    return 0.0;
  }
  if (octaves > 16) {
    octaves = 16;
  }
  double sum = 0.0;
  double amp = 0.5;
  double freq = 1.0;
  double norm = 0.0;
  for (int32_t i = 0; i < octaves; ++i) {
    sum += amp * bc_rng_value_noise_2d(x * freq, y * freq, seed + (uint64_t)i * 1013ULL);
    norm += amp;
    amp *= 0.5;
    freq *= 2.0;
  }
  return (norm > BC_BM_EPS) ? (sum / norm) : 0.0;
}

BOOST_CCORE_API size_t bc_rng_uuid_v4_str(char* out_buf, size_t out_cap) {
  if (out_buf == NULL || out_cap == 0) {
    return 0;
  }
  uint64_t hi = bc_rng_xoshiro_next_u64() ^ bc_rng_next_u64();
  uint64_t lo = bc_rng_xoshiro_next_u64() ^ bc_rng_next_u64();
  /* RFC 4122 sürüm 4 (0100) ve varyant (10xx) bitleri zorunlu olarak ayarlanır. */
  hi = (hi & 0xFFFFFFFFFFFF0FFFULL) | 0x0000000000004000ULL;
  lo = (lo & 0x3FFFFFFFFFFFFFFFULL) | 0x8000000000000000ULL;

  uint32_t p1 = (uint32_t)(hi >> 32);
  uint16_t p2 = (uint16_t)((hi >> 16) & 0xFFFFU);
  uint16_t p3 = (uint16_t)(hi & 0xFFFFU);
  uint16_t p4 = (uint16_t)(lo >> 48);
  uint64_t p5 = lo & 0x0000FFFFFFFFFFFFULL;

  int n = snprintf(out_buf, out_cap, "%08x-%04x-%04x-%04x-%012llx",
                   p1, (unsigned)p2, (unsigned)p3, (unsigned)p4, (unsigned long long)p5);
  if (n < 0) {
    out_buf[0] = '\0';
    return 0;
  }
  return ((size_t)n < out_cap) ? (size_t)n : (out_cap - 1);
}

/* ============================================================================
 * 2D / 3D GEOMETRİ VE ÇARPIŞMA TESTLERİ + FONKSİYON SAYACI (30 FONKSİYON)
 * ============================================================================ */

BOOST_CCORE_API int32_t bc_rect_contains_point(double rx, double ry, double rw, double rh, double px, double py) {
  if (rw < 0.0 || rh < 0.0) {
    return 0;
  }
  return (px >= rx && px <= rx + rw && py >= ry && py <= ry + rh) ? 1 : 0;
}

BOOST_CCORE_API int32_t bc_rect_intersects(double ax, double ay, double aw, double ah, double bx, double by, double bw, double bh) {
  if (aw < 0.0 || ah < 0.0 || bw < 0.0 || bh < 0.0) {
    return 0;
  }
  return (ax <= bx + bw && ax + aw >= bx && ay <= by + bh && ay + ah >= by) ? 1 : 0;
}

BOOST_CCORE_API double bc_rect_area(double rw, double rh) {
  return (rw > 0.0 && rh > 0.0) ? (rw * rh) : 0.0;
}

BOOST_CCORE_API double bc_rect_perimeter(double rw, double rh) {
  return (rw > 0.0 && rh > 0.0) ? (2.0 * (rw + rh)) : 0.0;
}

BOOST_CCORE_API double bc_rect_center_x(double rx, double rw) {
  return rx + rw * 0.5;
}

BOOST_CCORE_API double bc_rect_center_y(double ry, double rh) {
  return ry + rh * 0.5;
}

BOOST_CCORE_API double bc_rect_overlap_area(double ax, double ay, double aw, double ah, double bx, double by, double bw, double bh) {
  if (aw <= 0.0 || ah <= 0.0 || bw <= 0.0 || bh <= 0.0) {
    return 0.0;
  }
  double x1 = (ax > bx) ? ax : bx;
  double y1 = (ay > by) ? ay : by;
  double x2 = (ax + aw < bx + bw) ? (ax + aw) : (bx + bw);
  double y2 = (ay + ah < by + bh) ? (ay + ah) : (by + bh);
  if (x2 <= x1 || y2 <= y1) {
    return 0.0;
  }
  return (x2 - x1) * (y2 - y1);
}

BOOST_CCORE_API double bc_rect_distance_to_point(double rx, double ry, double rw, double rh, double px, double py) {
  double max_x = rx + (rw > 0.0 ? rw : 0.0);
  double max_y = ry + (rh > 0.0 ? rh : 0.0);
  double cx = (px < rx) ? rx : ((px > max_x) ? max_x : px);
  double cy = (py < ry) ? ry : ((py > max_y) ? max_y : py);
  return hypot(px - cx, py - cy);
}

BOOST_CCORE_API int32_t bc_circle_contains_point(double cx, double cy, double r, double px, double py) {
  if (r < 0.0) {
    return 0;
  }
  double dx = px - cx;
  double dy = py - cy;
  return (dx * dx + dy * dy <= r * r) ? 1 : 0;
}

BOOST_CCORE_API int32_t bc_circle_intersects_circle(double ax, double ay, double ar, double bx, double by, double br) {
  if (ar < 0.0 || br < 0.0) {
    return 0;
  }
  double dx = bx - ax;
  double dy = by - ay;
  double rsum = ar + br;
  return (dx * dx + dy * dy <= rsum * rsum) ? 1 : 0;
}

BOOST_CCORE_API int32_t bc_circle_intersects_rect(double cx, double cy, double r, double rx, double ry, double rw, double rh) {
  if (r < 0.0 || rw < 0.0 || rh < 0.0) {
    return 0;
  }
  double dist = bc_rect_distance_to_point(rx, ry, rw, rh, cx, cy);
  return (dist <= r) ? 1 : 0;
}

BOOST_CCORE_API double bc_circle_area(double r) {
  return (r > 0.0) ? (BC_BM_PI * r * r) : 0.0;
}

BOOST_CCORE_API double bc_circle_circumference(double r) {
  return (r > 0.0) ? (BC_BM_TWO_PI * r) : 0.0;
}

BOOST_CCORE_API int32_t bc_aabb2d_overlap(double min_ax, double min_ay, double max_ax, double max_ay, double min_bx, double min_by, double max_bx, double max_by) {
  return (min_ax <= max_bx && max_ax >= min_bx &&
          min_ay <= max_by && max_ay >= min_by) ? 1 : 0;
}

BOOST_CCORE_API int32_t bc_aabb2d_contains_point(double min_x, double min_y, double max_x, double max_y, double px, double py) {
  return (px >= min_x && px <= max_x && py >= min_y && py <= max_y) ? 1 : 0;
}

BOOST_CCORE_API double bc_aabb2d_expand_x(double min_x, double max_x, double px) {
  double lo = (px < min_x) ? px : min_x;
  double hi = (px > max_x) ? px : max_x;
  return hi - lo;
}

BOOST_CCORE_API double bc_aabb2d_expand_y(double min_y, double max_y, double py) {
  double lo = (py < min_y) ? py : min_y;
  double hi = (py > max_y) ? py : max_y;
  return hi - lo;
}

BOOST_CCORE_API int32_t bc_aabb3d_overlap(double min_ax, double min_ay, double min_az, double max_ax, double max_ay, double max_az, double min_bx, double min_by, double min_bz, double max_bx, double max_by, double max_bz) {
  return (min_ax <= max_bx && max_ax >= min_bx &&
          min_ay <= max_by && max_ay >= min_by &&
          min_az <= max_bz && max_az >= min_bz) ? 1 : 0;
}

BOOST_CCORE_API int32_t bc_aabb3d_contains_point(double min_x, double min_y, double min_z, double max_x, double max_y, double max_z, double px, double py, double pz) {
  return (px >= min_x && px <= max_x &&
          py >= min_y && py <= max_y &&
          pz >= min_z && pz <= max_z) ? 1 : 0;
}

BOOST_CCORE_API double bc_aabb3d_volume(double min_x, double min_y, double min_z, double max_x, double max_y, double max_z) {
  double dx = max_x - min_x;
  double dy = max_y - min_y;
  double dz = max_z - min_z;
  if (dx <= 0.0 || dy <= 0.0 || dz <= 0.0) {
    return 0.0;
  }
  return dx * dy * dz;
}

BOOST_CCORE_API int32_t bc_sphere_contains_point(double cx, double cy, double cz, double r, double px, double py, double pz) {
  if (r < 0.0) {
    return 0;
  }
  double dx = px - cx;
  double dy = py - cy;
  double dz = pz - cz;
  return (dx * dx + dy * dy + dz * dz <= r * r) ? 1 : 0;
}

BOOST_CCORE_API int32_t bc_sphere_intersects_sphere(double ax, double ay, double az, double ar, double bx, double by, double bz, double br) {
  if (ar < 0.0 || br < 0.0) {
    return 0;
  }
  double dx = bx - ax;
  double dy = by - ay;
  double dz = bz - az;
  double rsum = ar + br;
  return (dx * dx + dy * dy + dz * dz <= rsum * rsum) ? 1 : 0;
}

BOOST_CCORE_API int32_t bc_sphere_intersects_aabb3d(double cx, double cy, double cz, double r, double min_x, double min_y, double min_z, double max_x, double max_y, double max_z) {
  if (r < 0.0) {
    return 0;
  }
  double px = (cx < min_x) ? min_x : ((cx > max_x) ? max_x : cx);
  double py = (cy < min_y) ? min_y : ((cy > max_y) ? max_y : cy);
  double pz = (cz < min_z) ? min_z : ((cz > max_z) ? max_z : cz);
  double dx = cx - px;
  double dy = cy - py;
  double dz = cz - pz;
  return (dx * dx + dy * dy + dz * dz <= r * r) ? 1 : 0;
}

BOOST_CCORE_API int32_t bc_point_in_triangle(double px, double py, double ax, double ay, double bx, double by, double cx, double cy) {
  /* İşaretli kenar testleri (hem saat yönü hem ters saat yönü sarımını kabul eder). */
  double d1 = (px - bx) * (ay - by) - (ax - bx) * (py - by);
  double d2 = (px - cx) * (by - cy) - (bx - cx) * (py - cy);
  double d3 = (px - ax) * (cy - ay) - (cx - ax) * (py - ay);
  int32_t has_neg = (d1 < 0.0) || (d2 < 0.0) || (d3 < 0.0);
  int32_t has_pos = (d1 > 0.0) || (d2 > 0.0) || (d3 > 0.0);
  return !(has_neg && has_pos) ? 1 : 0;
}

BOOST_CCORE_API double bc_triangle_area(double ax, double ay, double bx, double by, double cx, double cy) {
  return 0.5 * fabs((bx - ax) * (cy - ay) - (cx - ax) * (by - ay));
}

static double bc_orient2d(double ax, double ay, double bx, double by, double cx, double cy) {
  return (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
}

static int32_t bc_on_segment(double ax, double ay, double bx, double by, double px, double py) {
  double min_x = (ax < bx) ? ax : bx;
  double max_x = (ax > bx) ? ax : bx;
  double min_y = (ay < by) ? ay : by;
  double max_y = (ay > by) ? ay : by;
  return (px >= min_x - BC_BM_EPS && px <= max_x + BC_BM_EPS &&
          py >= min_y - BC_BM_EPS && py <= max_y + BC_BM_EPS) ? 1 : 0;
}

BOOST_CCORE_API int32_t bc_segment_intersects_segment(double ax, double ay, double bx, double by, double cx, double cy, double dx, double dy) {
  double o1 = bc_orient2d(ax, ay, bx, by, cx, cy);
  double o2 = bc_orient2d(ax, ay, bx, by, dx, dy);
  double o3 = bc_orient2d(cx, cy, dx, dy, ax, ay);
  double o4 = bc_orient2d(cx, cy, dx, dy, bx, by);

  if (((o1 > BC_BM_EPS && o2 < -BC_BM_EPS) || (o1 < -BC_BM_EPS && o2 > BC_BM_EPS)) &&
      ((o3 > BC_BM_EPS && o4 < -BC_BM_EPS) || (o3 < -BC_BM_EPS && o4 > BC_BM_EPS))) {
    return 1;
  }
  /* Eşdoğrusal (collinear) ve uç nokta temas durumları ayrıca kontrol edilir. */
  if (fabs(o1) <= BC_BM_EPS && bc_on_segment(ax, ay, bx, by, cx, cy)) { return 1; }
  if (fabs(o2) <= BC_BM_EPS && bc_on_segment(ax, ay, bx, by, dx, dy)) { return 1; }
  if (fabs(o3) <= BC_BM_EPS && bc_on_segment(cx, cy, dx, dy, ax, ay)) { return 1; }
  if (fabs(o4) <= BC_BM_EPS && bc_on_segment(cx, cy, dx, dy, bx, by)) { return 1; }
  return 0;
}

BOOST_CCORE_API double bc_point_to_segment_dist(double px, double py, double ax, double ay, double bx, double by) {
  double vx = bx - ax;
  double vy = by - ay;
  double len_sq = vx * vx + vy * vy;
  if (len_sq <= BC_BM_EPS) {
    return hypot(px - ax, py - ay);
  }
  double t = ((px - ax) * vx + (py - ay) * vy) / len_sq;
  t = bc_bm_clamp01(t);
  double proj_x = ax + t * vx;
  double proj_y = ay + t * vy;
  return hypot(px - proj_x, py - proj_y);
}

BOOST_CCORE_API double bc_ray_intersects_circle(double ox, double oy, double dx, double dy, double cx, double cy, double r) {
  if (r < 0.0) {
    return -1.0;
  }
  double a = dx * dx + dy * dy;
  if (a <= BC_BM_EPS) {
    return -1.0;
  }
  double fx = ox - cx;
  double fy = oy - cy;
  double b = 2.0 * (fx * dx + fy * dy);
  double c = (fx * fx + fy * fy) - r * r;
  double disc = b * b - 4.0 * a * c;
  if (disc < 0.0) {
    return -1.0;
  }
  double sq = sqrt(disc);
  double t1 = (-b - sq) / (2.0 * a);
  if (t1 >= 0.0) {
    return t1;
  }
  double t2 = (-b + sq) / (2.0 * a);
  if (t2 >= 0.0) {
    return t2;
  }
  return -1.0;
}

BOOST_CCORE_API double bc_ray_intersects_aabb2d(double ox, double oy, double dx, double dy, double min_x, double min_y, double max_x, double max_y) {
  /* Kay-Kajiya dilim (slab) yöntemi: ışın kesişim parametresi t >= 0, kesişmezse -1.0. */
  double tmin = -1e308;
  double tmax = 1e308;

  if (fabs(dx) <= BC_BM_EPS) {
    if (ox < min_x || ox > max_x) {
      return -1.0;
    }
  } else {
    double tx1 = (min_x - ox) / dx;
    double tx2 = (max_x - ox) / dx;
    if (tx1 > tx2) { double tmp = tx1; tx1 = tx2; tx2 = tmp; }
    if (tx1 > tmin) { tmin = tx1; }
    if (tx2 < tmax) { tmax = tx2; }
  }

  if (fabs(dy) <= BC_BM_EPS) {
    if (oy < min_y || oy > max_y) {
      return -1.0;
    }
  } else {
    double ty1 = (min_y - oy) / dy;
    double ty2 = (max_y - oy) / dy;
    if (ty1 > ty2) { double tmp = ty1; ty1 = ty2; ty2 = tmp; }
    if (ty1 > tmin) { tmin = ty1; }
    if (ty2 < tmax) { tmax = ty2; }
  }

  if (tmax < tmin || tmax < 0.0) {
    return -1.0;
  }
  return (tmin >= 0.0) ? tmin : tmax;
}

BOOST_CCORE_API int32_t bc_c_core_function_count(void) {
  /* Kategori 1 (125) + Kategori 2 (105) + Kategori 3 (105) = 335 gerçek C-ABI fonksiyonu. */
  return 335;
}
