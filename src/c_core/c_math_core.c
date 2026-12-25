/**
 * @file    c_math_core.c
 * @module  Boost.CCore.Math
 * @purpose Boost saf C11 çekirdek kütüphanesinin Kategori 1 (125 fonksiyon)
 *          gerçekleştirmesini içerir: temel matematik, aradeğerleme (interpolation),
 *          UI animasyon easing eğrileri, trigonometri, hiperbolik, üstel/logaritmik,
 *          sayı teorisi, kombinatorik, 2D/3D vektör cebiri, istatistik ve eğriler.
 *          Bağımlılıklar: boost_c_core.h, <math.h>, <float.h>, <limits.h>, <stdint.h>.
 */

#include "boost_c_core.h"

#include <float.h>
#include <limits.h>
#include <math.h>
#include <stdint.h>

/* Taşınabilir C11 sabitleri: M_PI POSIX uzantısı olduğu için yerel sabitler tanımlanır. */
static const double BC_PI = 3.14159265358979323846264338327950288;
static const double BC_HALF_PI = 1.57079632679489661923132169163975144;
static const double BC_DEG_TO_RAD = 0.01745329251994329576923690768488613;
static const double BC_RAD_TO_DEG = 57.29577951308232087679815481410517033;
static const double BC_EPSILON_ZERO = 1e-15;

/* ============================================================================
 * TEMEL ARİTMETİK, SIKIŞTIRMA VE ARADEĞERLEME (9 FONKSİYON)
 * ============================================================================ */

BOOST_CCORE_API double bc_abs_f64(double x) {
  return fabs(x);
}

BOOST_CCORE_API double bc_min_f64(double a, double b) {
  /* NaN yayılımı olmadan deterministik küçük değer seçimi. */
  return (a < b) ? a : b;
}

BOOST_CCORE_API double bc_max_f64(double a, double b) {
  return (a > b) ? a : b;
}

BOOST_CCORE_API double bc_clamp_f64(double x, double lo, double hi) {
  if (lo > hi) {
    double tmp = lo;
    lo = hi;
    hi = tmp;
  }
  if (x < lo) {
    return lo;
  }
  if (x > hi) {
    return hi;
  }
  return x;
}

BOOST_CCORE_API double bc_lerp(double a, double b, double t) {
  /* Uç nokta kesinliği (t=0 -> a, t=1 -> b) için a + (b - a) * t formu kullanılır. */
  return a + (b - a) * t;
}

BOOST_CCORE_API double bc_inv_lerp(double a, double b, double v) {
  double span = b - a;
  if (fabs(span) <= BC_EPSILON_ZERO) {
    return 0.0;
  }
  return (v - a) / span;
}

BOOST_CCORE_API double bc_remap(double v, double in_min, double in_max, double out_min, double out_max) {
  double t = bc_inv_lerp(in_min, in_max, v);
  return bc_lerp(out_min, out_max, t);
}

BOOST_CCORE_API double bc_smoothstep(double edge0, double edge1, double x) {
  double span = edge1 - edge0;
  if (fabs(span) <= BC_EPSILON_ZERO) {
    return (x < edge0) ? 0.0 : 1.0;
  }
  double t = bc_clamp_f64((x - edge0) / span, 0.0, 1.0);
  /* 3. dereceden Hermite polinomu: 3t^2 - 2t^3 (uç türevler 0). */
  return t * t * (3.0 - 2.0 * t);
}

BOOST_CCORE_API double bc_smootherstep(double edge0, double edge1, double x) {
  double span = edge1 - edge0;
  if (fabs(span) <= BC_EPSILON_ZERO) {
    return (x < edge0) ? 0.0 : 1.0;
  }
  double t = bc_clamp_f64((x - edge0) / span, 0.0, 1.0);
  /* Ken Perlin 5. dereceden polinomu: 6t^5 - 15t^4 + 10t^3 (1. ve 2. türev uçlarda 0). */
  return t * t * t * (t * (t * 6.0 - 15.0) + 10.0);
}

/* ============================================================================
 * ANİMASYON EASING EĞRİLERİ (23 FONKSİYON)
 * ============================================================================ */

BOOST_CCORE_API double bc_ease_in_quad(double t) {
  t = bc_clamp_f64(t, 0.0, 1.0);
  return t * t;
}

BOOST_CCORE_API double bc_ease_out_quad(double t) {
  t = bc_clamp_f64(t, 0.0, 1.0);
  double u = 1.0 - t;
  return 1.0 - u * u;
}

BOOST_CCORE_API double bc_ease_in_out_quad(double t) {
  t = bc_clamp_f64(t, 0.0, 1.0);
  if (t < 0.5) {
    return 2.0 * t * t;
  }
  double u = -2.0 * t + 2.0;
  return 1.0 - (u * u) * 0.5;
}

BOOST_CCORE_API double bc_ease_in_cubic(double t) {
  t = bc_clamp_f64(t, 0.0, 1.0);
  return t * t * t;
}

BOOST_CCORE_API double bc_ease_out_cubic(double t) {
  t = bc_clamp_f64(t, 0.0, 1.0);
  double u = 1.0 - t;
  return 1.0 - u * u * u;
}

BOOST_CCORE_API double bc_ease_in_out_cubic(double t) {
  t = bc_clamp_f64(t, 0.0, 1.0);
  if (t < 0.5) {
    return 4.0 * t * t * t;
  }
  double u = -2.0 * t + 2.0;
  return 1.0 - (u * u * u) * 0.5;
}

BOOST_CCORE_API double bc_ease_in_quart(double t) {
  t = bc_clamp_f64(t, 0.0, 1.0);
  double t2 = t * t;
  return t2 * t2;
}

BOOST_CCORE_API double bc_ease_out_quart(double t) {
  t = bc_clamp_f64(t, 0.0, 1.0);
  double u = 1.0 - t;
  double u2 = u * u;
  return 1.0 - u2 * u2;
}

BOOST_CCORE_API double bc_ease_in_out_quart(double t) {
  t = bc_clamp_f64(t, 0.0, 1.0);
  if (t < 0.5) {
    double t2 = t * t;
    return 8.0 * t2 * t2;
  }
  double u = -2.0 * t + 2.0;
  double u2 = u * u;
  return 1.0 - (u2 * u2) * 0.5;
}

BOOST_CCORE_API double bc_ease_in_quint(double t) {
  t = bc_clamp_f64(t, 0.0, 1.0);
  double t2 = t * t;
  return t2 * t2 * t;
}

BOOST_CCORE_API double bc_ease_out_quint(double t) {
  t = bc_clamp_f64(t, 0.0, 1.0);
  double u = 1.0 - t;
  double u2 = u * u;
  return 1.0 - u2 * u2 * u;
}

BOOST_CCORE_API double bc_ease_in_out_quint(double t) {
  t = bc_clamp_f64(t, 0.0, 1.0);
  if (t < 0.5) {
    double t2 = t * t;
    return 16.0 * t2 * t2 * t;
  }
  double u = -2.0 * t + 2.0;
  double u2 = u * u;
  return 1.0 - (u2 * u2 * u) * 0.5;
}

BOOST_CCORE_API double bc_ease_in_sine(double t) {
  t = bc_clamp_f64(t, 0.0, 1.0);
  return 1.0 - cos(t * BC_HALF_PI);
}

BOOST_CCORE_API double bc_ease_out_sine(double t) {
  t = bc_clamp_f64(t, 0.0, 1.0);
  return sin(t * BC_HALF_PI);
}

BOOST_CCORE_API double bc_ease_in_out_sine(double t) {
  t = bc_clamp_f64(t, 0.0, 1.0);
  return -(cos(BC_PI * t) - 1.0) * 0.5;
}

BOOST_CCORE_API double bc_ease_in_expo(double t) {
  t = bc_clamp_f64(t, 0.0, 1.0);
  if (t <= 0.0) {
    return 0.0;
  }
  return pow(2.0, 10.0 * t - 10.0);
}

BOOST_CCORE_API double bc_ease_out_expo(double t) {
  t = bc_clamp_f64(t, 0.0, 1.0);
  if (t >= 1.0) {
    return 1.0;
  }
  return 1.0 - pow(2.0, -10.0 * t);
}

BOOST_CCORE_API double bc_ease_in_out_expo(double t) {
  t = bc_clamp_f64(t, 0.0, 1.0);
  if (t <= 0.0) {
    return 0.0;
  }
  if (t >= 1.0) {
    return 1.0;
  }
  if (t < 0.5) {
    return pow(2.0, 20.0 * t - 10.0) * 0.5;
  }
  return (2.0 - pow(2.0, -20.0 * t + 10.0)) * 0.5;
}

BOOST_CCORE_API double bc_ease_in_circ(double t) {
  t = bc_clamp_f64(t, 0.0, 1.0);
  return 1.0 - sqrt(1.0 - t * t);
}

BOOST_CCORE_API double bc_ease_out_circ(double t) {
  t = bc_clamp_f64(t, 0.0, 1.0);
  double u = t - 1.0;
  return sqrt(1.0 - u * u);
}

BOOST_CCORE_API double bc_ease_in_out_circ(double t) {
  t = bc_clamp_f64(t, 0.0, 1.0);
  if (t < 0.5) {
    double a = 2.0 * t;
    return (1.0 - sqrt(1.0 - a * a)) * 0.5;
  }
  double a = -2.0 * t + 2.0;
  return (sqrt(1.0 - a * a) + 1.0) * 0.5;
}

BOOST_CCORE_API double bc_ease_out_back(double t) {
  /* Robert Penner standart overshoot sabiti: c1 = 1.70158, c3 = c1 + 1. */
  const double c1 = 1.70158;
  const double c3 = c1 + 1.0;
  t = bc_clamp_f64(t, 0.0, 1.0);
  double u = t - 1.0;
  return 1.0 + c3 * (u * u * u) + c1 * (u * u);
}

BOOST_CCORE_API double bc_ease_out_bounce(double t) {
  const double n1 = 7.5625;
  const double d1 = 2.75;
  t = bc_clamp_f64(t, 0.0, 1.0);
  if (t < 1.0 / d1) {
    return n1 * t * t;
  }
  if (t < 2.0 / d1) {
    t -= 1.5 / d1;
    return n1 * t * t + 0.75;
  }
  if (t < 2.5 / d1) {
    t -= 2.25 / d1;
    return n1 * t * t + 0.9375;
  }
  t -= 2.625 / d1;
  return n1 * t * t + 0.984375;
}

/* ============================================================================
 * TRİGONOMETRİ VE HİPERBOLİK FONKSİYONLAR (10 FONKSİYON)
 * ============================================================================ */

BOOST_CCORE_API double bc_sin(double x) {
  return sin(x);
}

BOOST_CCORE_API double bc_cos(double x) {
  return cos(x);
}

BOOST_CCORE_API double bc_tan(double x) {
  return tan(x);
}

BOOST_CCORE_API double bc_asin(double x) {
  /* Kayan nokta yuvarlama taşmalarında NaN üretmemek için [-1, 1] aralığına sıkıştırılır. */
  return asin(bc_clamp_f64(x, -1.0, 1.0));
}

BOOST_CCORE_API double bc_acos(double x) {
  return acos(bc_clamp_f64(x, -1.0, 1.0));
}

BOOST_CCORE_API double bc_atan(double x) {
  return atan(x);
}

BOOST_CCORE_API double bc_atan2(double y, double x) {
  return atan2(y, x);
}

BOOST_CCORE_API double bc_sinh(double x) {
  return sinh(x);
}

BOOST_CCORE_API double bc_cosh(double x) {
  return cosh(x);
}

BOOST_CCORE_API double bc_tanh(double x) {
  return tanh(x);
}

/* ============================================================================
 * ÜSTEL, LOGARİTMİK, KÖK VE YUVARLAMA İŞLEMLERİ (18 FONKSİYON)
 * ============================================================================ */

BOOST_CCORE_API double bc_sqrt(double x) {
  if (x <= 0.0) {
    return 0.0;
  }
  return sqrt(x);
}

BOOST_CCORE_API double bc_cbrt(double x) {
  return cbrt(x);
}

BOOST_CCORE_API double bc_pow(double base, double exponent) {
  return pow(base, exponent);
}

BOOST_CCORE_API double bc_exp(double x) {
  return exp(x);
}

BOOST_CCORE_API double bc_exp2(double x) {
  return exp2(x);
}

BOOST_CCORE_API double bc_log(double x) {
  return log(x);
}

BOOST_CCORE_API double bc_log2(double x) {
  return log2(x);
}

BOOST_CCORE_API double bc_log10(double x) {
  return log10(x);
}

BOOST_CCORE_API double bc_floor(double x) {
  return floor(x);
}

BOOST_CCORE_API double bc_ceil(double x) {
  return ceil(x);
}

BOOST_CCORE_API double bc_round(double x) {
  return round(x);
}

BOOST_CCORE_API double bc_trunc(double x) {
  return trunc(x);
}

BOOST_CCORE_API double bc_fract(double x) {
  /* GLSL/HLSL uyumlu kesirli kısım: x - floor(x), her zaman [0, 1) aralığında. */
  return x - floor(x);
}

BOOST_CCORE_API double bc_fmod(double x, double y) {
  if (fabs(y) <= BC_EPSILON_ZERO) {
    return 0.0;
  }
  return fmod(x, y);
}

BOOST_CCORE_API double bc_hypot2(double x, double y) {
  return hypot(x, y);
}

BOOST_CCORE_API double bc_hypot3(double x, double y, double z) {
  /* Büyük değerlerde ara kare taşmasını önlemek için en büyük bileşene göre ölçeklenir. */
  double ax = fabs(x);
  double ay = fabs(y);
  double az = fabs(z);
  double m = ax;
  if (ay > m) {
    m = ay;
  }
  if (az > m) {
    m = az;
  }
  if (m == 0.0) {
    return 0.0;
  }
  double sx = ax / m;
  double sy = ay / m;
  double sz = az / m;
  return m * sqrt(sx * sx + sy * sy + sz * sz);
}

BOOST_CCORE_API double bc_deg_to_rad(double deg) {
  return deg * BC_DEG_TO_RAD;
}

BOOST_CCORE_API double bc_rad_to_deg(double rad) {
  return rad * BC_RAD_TO_DEG;
}

/* ============================================================================
 * İŞARET, TAM SAYI TEORİSİ VE KOMBİNATORİK (18 FONKSİYON)
 * ============================================================================ */

BOOST_CCORE_API double bc_sign_f64(double x) {
  if (x > 0.0) {
    return 1.0;
  }
  if (x < 0.0) {
    return -1.0;
  }
  return 0.0;
}

BOOST_CCORE_API int64_t bc_sign_i64(int64_t x) {
  if (x > 0) {
    return 1;
  }
  if (x < 0) {
    return -1;
  }
  return 0;
}

BOOST_CCORE_API int64_t bc_abs_i64(int64_t x) {
  /* INT64_MIN için işaretli taşma (UB) yerine INT64_MAX doygunluk değeri döndürülür. */
  if (x == INT64_MIN) {
    return INT64_MAX;
  }
  return (x < 0) ? -x : x;
}

BOOST_CCORE_API int64_t bc_min_i64(int64_t a, int64_t b) {
  return (a < b) ? a : b;
}

BOOST_CCORE_API int64_t bc_max_i64(int64_t a, int64_t b) {
  return (a > b) ? a : b;
}

BOOST_CCORE_API int64_t bc_clamp_i64(int64_t x, int64_t lo, int64_t hi) {
  if (lo > hi) {
    int64_t tmp = lo;
    lo = hi;
    hi = tmp;
  }
  if (x < lo) {
    return lo;
  }
  if (x > hi) {
    return hi;
  }
  return x;
}

/* İşaretsiz güvenli mutlak değer yardımcısı (INT64_MIN taşmasını önler). */
static uint64_t bc_internal_uabs_i64(int64_t x) {
  if (x >= 0) {
    return (uint64_t)x;
  }
  return (~(uint64_t)x) + 1ULL;
}

BOOST_CCORE_API int64_t bc_gcd(int64_t a, int64_t b) {
  uint64_t ua = bc_internal_uabs_i64(a);
  uint64_t ub = bc_internal_uabs_i64(b);
  while (ub != 0ULL) {
    uint64_t r = ua % ub;
    ua = ub;
    ub = r;
  }
  if (ua > (uint64_t)INT64_MAX) {
    return INT64_MAX;
  }
  return (int64_t)ua;
}

BOOST_CCORE_API int64_t bc_lcm(int64_t a, int64_t b) {
  if (a == 0 || b == 0) {
    return 0;
  }
  uint64_t ua = bc_internal_uabs_i64(a);
  uint64_t ub = bc_internal_uabs_i64(b);
  uint64_t g = (uint64_t)bc_gcd(a, b);
  if (g == 0ULL) {
    return 0;
  }
  /* Ara çarpma taşmasını engellemek için önce EBOB'a bölünür. */
  uint64_t q = ua / g;
  if (q > (uint64_t)INT64_MAX / ub) {
    return INT64_MAX;
  }
  return (int64_t)(q * ub);
}

BOOST_CCORE_API int32_t bc_is_prime(int64_t n) {
  if (n < 2) {
    return 0;
  }
  if (n == 2 || n == 3) {
    return 1;
  }
  if ((n % 2) == 0 || (n % 3) == 0) {
    return 0;
  }
  /* 6k +/- 1 adımı ile tüm 2 ve 3 katları atlanarak O(sqrt(n)/3) kontrol yapılır. */
  uint64_t un = (uint64_t)n;
  for (uint64_t i = 5ULL; i <= un / i; i += 6ULL) {
    if ((un % i) == 0ULL || (un % (i + 2ULL)) == 0ULL) {
      return 0;
    }
  }
  return 1;
}

BOOST_CCORE_API int64_t bc_next_prime(int64_t n) {
  if (n <= 2) {
    return 2;
  }
  int64_t cand = ((n % 2) == 0) ? (n + 1) : n;
  while (cand > 0 && cand <= INT64_MAX - 2) {
    if (bc_is_prime(cand)) {
      return cand;
    }
    cand += 2;
  }
  return 0;
}

BOOST_CCORE_API int64_t bc_fib(int32_t n) {
  if (n <= 0) {
    return 0;
  }
  if (n == 1) {
    return 1;
  }
  /* 92. Fibonacci sayısı int64_t üst sınırına en yakın değerdir; üstü doygunluk verir. */
  if (n > 92) {
    return INT64_MAX;
  }
  int64_t a = 0;
  int64_t b = 1;
  for (int32_t i = 2; i <= n; ++i) {
    int64_t c = a + b;
    a = b;
    b = c;
  }
  return b;
}

BOOST_CCORE_API int64_t bc_fact_i64(int32_t n) {
  if (n < 0) {
    return 0;
  }
  /* 20! = 2432902008176640000 int64_t sınırındadır; 21! taşar. */
  if (n > 20) {
    return INT64_MAX;
  }
  int64_t acc = 1;
  for (int32_t i = 2; i <= n; ++i) {
    acc *= (int64_t)i;
  }
  return acc;
}

BOOST_CCORE_API int64_t bc_nCr(int32_t n, int32_t r) {
  if (n < 0 || r < 0 || r > n) {
    return 0;
  }
  if (r == 0 || r == n) {
    return 1;
  }
  if (r > n - r) {
    r = n - r;
  }
  /* Çarpımsal formül ve adım içi sadeleştirme ile ara taşma en aza indirilir. */
  uint64_t res = 1ULL;
  for (int32_t i = 1; i <= r; ++i) {
    uint64_t num = (uint64_t)(n - r + i);
    uint64_t den = (uint64_t)i;
    uint64_t g = (uint64_t)bc_gcd((int64_t)res, (int64_t)den);
    res /= g;
    den /= g;
    num /= den;
    if (res > (uint64_t)INT64_MAX / num) {
      return INT64_MAX;
    }
    res *= num;
  }
  return (int64_t)res;
}

BOOST_CCORE_API int64_t bc_nPr(int32_t n, int32_t r) {
  if (n < 0 || r < 0 || r > n) {
    return 0;
  }
  uint64_t res = 1ULL;
  for (int32_t i = 0; i < r; ++i) {
    uint64_t factor = (uint64_t)(n - i);
    if (factor != 0ULL && res > (uint64_t)INT64_MAX / factor) {
      return INT64_MAX;
    }
    res *= factor;
  }
  return (int64_t)res;
}

BOOST_CCORE_API int32_t bc_is_pow2(uint64_t x) {
  return (x != 0ULL && (x & (x - 1ULL)) == 0ULL) ? 1 : 0;
}

BOOST_CCORE_API uint64_t bc_next_pow2(uint64_t x) {
  if (x <= 1ULL) {
    return 1ULL;
  }
  /* 2^63'ten büyük değerler 64-bit içinde bir üst 2'nin kuvvetine sığmaz. */
  if (x > (1ULL << 63)) {
    return 0ULL;
  }
  x -= 1ULL;
  x |= x >> 1;
  x |= x >> 2;
  x |= x >> 4;
  x |= x >> 8;
  x |= x >> 16;
  x |= x >> 32;
  return x + 1ULL;
}

BOOST_CCORE_API uint64_t bc_prev_pow2(uint64_t x) {
  if (x == 0ULL) {
    return 0ULL;
  }
  x |= x >> 1;
  x |= x >> 2;
  x |= x >> 4;
  x |= x >> 8;
  x |= x >> 16;
  x |= x >> 32;
  return x - (x >> 1);
}

BOOST_CCORE_API int32_t bc_ilog2(uint64_t x) {
  if (x == 0ULL) {
    return -1;
  }
  int32_t pos = 0;
  if (x >= (1ULL << 32)) { x >>= 32; pos += 32; }
  if (x >= (1ULL << 16)) { x >>= 16; pos += 16; }
  if (x >= (1ULL << 8))  { x >>= 8;  pos += 8;  }
  if (x >= (1ULL << 4))  { x >>= 4;  pos += 4;  }
  if (x >= (1ULL << 2))  { x >>= 2;  pos += 2;  }
  if (x >= (1ULL << 1))  { pos += 1; }
  return pos;
}

/* ============================================================================
 * SARMA (WRAP), PING-PONG VE SÖNÜMLÜ HAREKET (6 FONKSİYON)
 * ============================================================================ */

BOOST_CCORE_API int64_t bc_wrap_i64(int64_t x, int64_t lo, int64_t hi) {
  if (hi <= lo) {
    return lo;
  }
  uint64_t range = (uint64_t)hi - (uint64_t)lo;
  int64_t diff = x - lo;
  int64_t mod = (int64_t)((uint64_t)(diff % (int64_t)range));
  if (diff < 0 && mod != 0) {
    /* Negatif girdilerde matematiksel pozitif kalıntıya normalize edilir. */
    mod += (int64_t)range;
  }
  return lo + mod;
}

BOOST_CCORE_API double bc_wrap_f64(double x, double lo, double hi) {
  double range = hi - lo;
  if (range <= BC_EPSILON_ZERO) {
    return lo;
  }
  double offset = fmod(x - lo, range);
  if (offset < 0.0) {
    offset += range;
  }
  return lo + offset;
}

BOOST_CCORE_API double bc_pingpong(double t, double length) {
  if (length <= BC_EPSILON_ZERO) {
    return 0.0;
  }
  double period = length * 2.0;
  double m = fmod(t, period);
  if (m < 0.0) {
    m += period;
  }
  return length - fabs(m - length);
}

BOOST_CCORE_API double bc_move_toward(double current, double target, double max_delta) {
  if (max_delta <= 0.0) {
    return current;
  }
  double diff = target - current;
  if (fabs(diff) <= max_delta) {
    return target;
  }
  return current + ((diff > 0.0) ? max_delta : -max_delta);
}

BOOST_CCORE_API double bc_step(double edge, double x) {
  return (x < edge) ? 0.0 : 1.0;
}

BOOST_CCORE_API double bc_damp(double current, double target, double lambda, double dt) {
  if (dt <= 0.0 || lambda <= 0.0) {
    return current;
  }
  /* Kare hızından bağımsız üstel yaklaşım: lerp(a, b, 1 - exp(-lambda * dt)). */
  double factor = 1.0 - exp(-lambda * dt);
  return bc_lerp(current, target, factor);
}

/* ============================================================================
 * VEKTÖR 2D İŞLEMLERİ (14 FONKSİYON)
 * ============================================================================ */

BOOST_CCORE_API double bc_vec2_len(double x, double y) {
  return hypot(x, y);
}

BOOST_CCORE_API double bc_vec2_len_sq(double x, double y) {
  return x * x + y * y;
}

BOOST_CCORE_API double bc_vec2_dot(double ax, double ay, double bx, double by) {
  return ax * bx + ay * by;
}

BOOST_CCORE_API double bc_vec2_cross(double ax, double ay, double bx, double by) {
  /* 2D çapraz çarpımın skaler Z bileşeni (işaretli paralelkenar alanı). */
  return ax * by - ay * bx;
}

BOOST_CCORE_API double bc_vec2_dist(double ax, double ay, double bx, double by) {
  return hypot(bx - ax, by - ay);
}

BOOST_CCORE_API double bc_vec2_dist_sq(double ax, double ay, double bx, double by) {
  double dx = bx - ax;
  double dy = by - ay;
  return dx * dx + dy * dy;
}

BOOST_CCORE_API double bc_vec2_angle(double x, double y) {
  return atan2(y, x);
}

BOOST_CCORE_API double bc_vec2_angle_between(double ax, double ay, double bx, double by) {
  double la = hypot(ax, ay);
  double lb = hypot(bx, by);
  if (la <= BC_EPSILON_ZERO || lb <= BC_EPSILON_ZERO) {
    return 0.0;
  }
  double cos_theta = bc_clamp_f64((ax * bx + ay * by) / (la * lb), -1.0, 1.0);
  return acos(cos_theta);
}

BOOST_CCORE_API double bc_vec2_norm_x(double x, double y) {
  double len = hypot(x, y);
  if (len <= BC_EPSILON_ZERO) {
    return 0.0;
  }
  return x / len;
}

BOOST_CCORE_API double bc_vec2_norm_y(double x, double y) {
  double len = hypot(x, y);
  if (len <= BC_EPSILON_ZERO) {
    return 0.0;
  }
  return y / len;
}

BOOST_CCORE_API double bc_vec2_rot_x(double x, double y, double rad) {
  return x * cos(rad) - y * sin(rad);
}

BOOST_CCORE_API double bc_vec2_rot_y(double x, double y, double rad) {
  return x * sin(rad) + y * cos(rad);
}

BOOST_CCORE_API double bc_vec2_lerp_x(double ax, double bx, double t) {
  return bc_lerp(ax, bx, t);
}

BOOST_CCORE_API double bc_vec2_lerp_y(double ay, double by, double t) {
  return bc_lerp(ay, by, t);
}

/* ============================================================================
 * VEKTÖR 3D İŞLEMLERİ (10 FONKSİYON)
 * ============================================================================ */

BOOST_CCORE_API double bc_vec3_len(double x, double y, double z) {
  return bc_hypot3(x, y, z);
}

BOOST_CCORE_API double bc_vec3_len_sq(double x, double y, double z) {
  return x * x + y * y + z * z;
}

BOOST_CCORE_API double bc_vec3_dot(double ax, double ay, double az, double bx, double by, double bz) {
  return ax * bx + ay * by + az * bz;
}

BOOST_CCORE_API double bc_vec3_dist(double ax, double ay, double az, double bx, double by, double bz) {
  return bc_hypot3(bx - ax, by - ay, bz - az);
}

BOOST_CCORE_API double bc_vec3_cross_x(double ax, double ay, double az, double bx, double by, double bz) {
  (void)ax;
  (void)bx;
  return ay * bz - az * by;
}

BOOST_CCORE_API double bc_vec3_cross_y(double ax, double ay, double az, double bx, double by, double bz) {
  (void)ay;
  (void)by;
  return az * bx - ax * bz;
}

BOOST_CCORE_API double bc_vec3_cross_z(double ax, double ay, double az, double bx, double by, double bz) {
  (void)az;
  (void)bz;
  return ax * by - ay * bx;
}

BOOST_CCORE_API double bc_vec3_norm_x(double x, double y, double z) {
  double len = bc_hypot3(x, y, z);
  if (len <= BC_EPSILON_ZERO) {
    return 0.0;
  }
  return x / len;
}

BOOST_CCORE_API double bc_vec3_norm_y(double x, double y, double z) {
  double len = bc_hypot3(x, y, z);
  if (len <= BC_EPSILON_ZERO) {
    return 0.0;
  }
  return y / len;
}

BOOST_CCORE_API double bc_vec3_norm_z(double x, double y, double z) {
  double len = bc_hypot3(x, y, z);
  if (len <= BC_EPSILON_ZERO) {
    return 0.0;
  }
  return z / len;
}

/* ============================================================================
 * TEMEL İSTATİSTİK, EĞRİLER VE SAYISAL KARARLILIK (17 FONKSİYON)
 * ============================================================================ */

BOOST_CCORE_API double bc_stat_mean2(double a, double b) {
  return (a + b) * 0.5;
}

BOOST_CCORE_API double bc_stat_mean3(double a, double b, double c) {
  return (a + b + c) / 3.0;
}

BOOST_CCORE_API double bc_stat_mean4(double a, double b, double c, double d) {
  return (a + b + c + d) * 0.25;
}

BOOST_CCORE_API double bc_stat_median3(double a, double b, double c) {
  if (a > b) { double t = a; a = b; b = t; }
  if (b > c) { double t = b; b = c; c = t; }
  if (a > b) { double t = a; a = b; b = t; }
  return b;
}

BOOST_CCORE_API double bc_stat_rms2(double a, double b) {
  return sqrt((a * a + b * b) * 0.5);
}

BOOST_CCORE_API double bc_stat_rms3(double a, double b, double c) {
  return sqrt((a * a + b * b + c * c) / 3.0);
}

BOOST_CCORE_API double bc_stat_variance2(double a, double b) {
  double mean = (a + b) * 0.5;
  double da = a - mean;
  double db = b - mean;
  return (da * da + db * db) * 0.5;
}

BOOST_CCORE_API double bc_stat_variance3(double a, double b, double c) {
  double mean = (a + b + c) / 3.0;
  double da = a - mean;
  double db = b - mean;
  double dc = c - mean;
  return (da * da + db * db + dc * dc) / 3.0;
}

BOOST_CCORE_API double bc_bezier_quad(double p0, double p1, double p2, double t) {
  double u = 1.0 - t;
  return u * u * p0 + 2.0 * u * t * p1 + t * t * p2;
}

BOOST_CCORE_API double bc_bezier_cubic(double p0, double p1, double p2, double p3, double t) {
  double u = 1.0 - t;
  double u2 = u * u;
  double t2 = t * t;
  return (u2 * u) * p0 + 3.0 * u2 * t * p1 + 3.0 * u * t2 * p2 + (t2 * t) * p3;
}

BOOST_CCORE_API double bc_catmull_rom(double p0, double p1, double p2, double p3, double t) {
  /* Standart düzgün (uniform) Catmull-Rom spline matrisi (gerilim = 0.5). */
  double t2 = t * t;
  double t3 = t2 * t;
  return 0.5 * (
      (2.0 * p1) +
      (-p0 + p2) * t +
      (2.0 * p0 - 5.0 * p1 + 4.0 * p2 - p3) * t2 +
      (-p0 + 3.0 * p1 - 3.0 * p2 + p3) * t3);
}

BOOST_CCORE_API int32_t bc_approx_eq(double a, double b, double eps) {
  if (eps < 0.0) {
    eps = fabs(eps);
  }
  return (fabs(a - b) <= eps) ? 1 : 0;
}

BOOST_CCORE_API int32_t bc_is_nan(double x) {
  return isnan(x) ? 1 : 0;
}

BOOST_CCORE_API int32_t bc_is_inf(double x) {
  return isinf(x) ? 1 : 0;
}

BOOST_CCORE_API int32_t bc_is_finite(double x) {
  return isfinite(x) ? 1 : 0;
}

BOOST_CCORE_API double bc_saturate(double x) {
  return bc_clamp_f64(x, 0.0, 1.0);
}

BOOST_CCORE_API double bc_sigmoid(double x) {
  /* Sayısal taşmayı önlemek için pozitif ve negatif yarımlar ayrı hesaplanır. */
  if (x >= 0.0) {
    double e = exp(-x);
    return 1.0 / (1.0 + e);
  }
  double e = exp(x);
  return e / (1.0 + e);
}
