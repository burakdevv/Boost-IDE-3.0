/**
 * @file    boost_c_core.h
 * @module  Boost.CCore
 * @purpose Boost ekosisteminin saf C11 uyumlu, sıfır C++ bağımlılıklı temel C-ABI
 *          çekirdek kütüphanesi (boost_c_core.dll) için 335 gerçek fonksiyon
 *          bildirimini tek başlıkta toplar.
 *          Bağımlılıklar: boost_export.h, <stddef.h>, <stdint.h>.
 *          Kategoriler:
 *            1) Matematik, Trigonometri, İstatistik, Vektör2D/3D, İnterpolasyon/Easing (125)
 *            2) Metin, Karakter, Kodlama ve Hash (105)
 *            3) Bit, Renk (RGB/HSV/HSL/Blend/Alpha), PRNG (PCG32/Xoshiro), Geometri/Çarpışma (105)
 */
#pragma once

#include "boost_export.h"

#include <stddef.h>
#include <stdint.h>

BOOST_EXTERN_C_BEGIN

/* ============================================================================
 * KATEGORİ 1: MATEMATİK, TRİGONOMETRİ, İSTATİSTİK, VEKTÖR 2D/3D, EASING (125)
 * ============================================================================
 * Neden saf double / int64_t imzaları: C-ABI sınırında yapı (struct) hizalama
 * farklarını ortadan kaldırmak ve hem C11 hem C++20 hem de .bst derleyici
 * köprüsünden sıfır marshaling maliyetiyle doğrudan çağrılabilmek için seçildi.
 */

/** @brief Ondalıklı sayının mutlak değerini döndürür. */
BOOST_CCORE_API double bc_abs_f64(double x);
/** @brief İki double değerin küçüğünü döndürür. */
BOOST_CCORE_API double bc_min_f64(double a, double b);
/** @brief İki double değerin büyüğünü döndürür. */
BOOST_CCORE_API double bc_max_f64(double a, double b);
/** @brief x değerini [lo, hi] aralığına sıkıştırır (clamp). */
BOOST_CCORE_API double bc_clamp_f64(double x, double lo, double hi);
/** @brief a ve b arasında t oranında doğrusal aradeğerleme (linear interpolation) yapar. */
BOOST_CCORE_API double bc_lerp(double a, double b, double t);
/** @brief v değerinin [a, b] aralığındaki normalize t konumunu hesaplar. */
BOOST_CCORE_API double bc_inv_lerp(double a, double b, double v);
/** @brief v değerini [in_min, in_max] aralığından [out_min, out_max] aralığına eşler. */
BOOST_CCORE_API double bc_remap(double v, double in_min, double in_max, double out_min, double out_max);
/** @brief Kenarlar arasında 3. dereceden Hermite yumuşak geçiş (smoothstep) üretir. */
BOOST_CCORE_API double bc_smoothstep(double edge0, double edge1, double x);
/** @brief Kenarlar arasında 5. dereceden Ken Perlin yumuşak geçişi (smootherstep) üretir. */
BOOST_CCORE_API double bc_smootherstep(double edge0, double edge1, double x);

/* --- Animasyon Easing Eğrileri (UI geçişleri için [0, 1] -> [0, 1]) --- */
BOOST_CCORE_API double bc_ease_in_quad(double t);
BOOST_CCORE_API double bc_ease_out_quad(double t);
BOOST_CCORE_API double bc_ease_in_out_quad(double t);
BOOST_CCORE_API double bc_ease_in_cubic(double t);
BOOST_CCORE_API double bc_ease_out_cubic(double t);
BOOST_CCORE_API double bc_ease_in_out_cubic(double t);
BOOST_CCORE_API double bc_ease_in_quart(double t);
BOOST_CCORE_API double bc_ease_out_quart(double t);
BOOST_CCORE_API double bc_ease_in_out_quart(double t);
BOOST_CCORE_API double bc_ease_in_quint(double t);
BOOST_CCORE_API double bc_ease_out_quint(double t);
BOOST_CCORE_API double bc_ease_in_out_quint(double t);
BOOST_CCORE_API double bc_ease_in_sine(double t);
BOOST_CCORE_API double bc_ease_out_sine(double t);
BOOST_CCORE_API double bc_ease_in_out_sine(double t);
BOOST_CCORE_API double bc_ease_in_expo(double t);
BOOST_CCORE_API double bc_ease_out_expo(double t);
BOOST_CCORE_API double bc_ease_in_out_expo(double t);
BOOST_CCORE_API double bc_ease_in_circ(double t);
BOOST_CCORE_API double bc_ease_out_circ(double t);
BOOST_CCORE_API double bc_ease_in_out_circ(double t);
BOOST_CCORE_API double bc_ease_out_back(double t);
BOOST_CCORE_API double bc_ease_out_bounce(double t);

/* --- Trigonometri ve Hiperbolik Fonksiyonlar (Radyan) --- */
BOOST_CCORE_API double bc_sin(double x);
BOOST_CCORE_API double bc_cos(double x);
BOOST_CCORE_API double bc_tan(double x);
BOOST_CCORE_API double bc_asin(double x);
BOOST_CCORE_API double bc_acos(double x);
BOOST_CCORE_API double bc_atan(double x);
BOOST_CCORE_API double bc_atan2(double y, double x);
BOOST_CCORE_API double bc_sinh(double x);
BOOST_CCORE_API double bc_cosh(double x);
BOOST_CCORE_API double bc_tanh(double x);

/* --- Üstel, Logaritmik, Kök ve Yuvarlama İşlemleri --- */
BOOST_CCORE_API double bc_sqrt(double x);
BOOST_CCORE_API double bc_cbrt(double x);
BOOST_CCORE_API double bc_pow(double base, double exponent);
BOOST_CCORE_API double bc_exp(double x);
BOOST_CCORE_API double bc_exp2(double x);
BOOST_CCORE_API double bc_log(double x);
BOOST_CCORE_API double bc_log2(double x);
BOOST_CCORE_API double bc_log10(double x);
BOOST_CCORE_API double bc_floor(double x);
BOOST_CCORE_API double bc_ceil(double x);
BOOST_CCORE_API double bc_round(double x);
BOOST_CCORE_API double bc_trunc(double x);
BOOST_CCORE_API double bc_fract(double x);
BOOST_CCORE_API double bc_fmod(double x, double y);
BOOST_CCORE_API double bc_hypot2(double x, double y);
BOOST_CCORE_API double bc_hypot3(double x, double y, double z);
BOOST_CCORE_API double bc_deg_to_rad(double deg);
BOOST_CCORE_API double bc_rad_to_deg(double rad);

/* --- İşaret, Tam Sayı Teorisi ve Kombinatorik --- */
BOOST_CCORE_API double bc_sign_f64(double x);
BOOST_CCORE_API int64_t bc_sign_i64(int64_t x);
BOOST_CCORE_API int64_t bc_abs_i64(int64_t x);
BOOST_CCORE_API int64_t bc_min_i64(int64_t a, int64_t b);
BOOST_CCORE_API int64_t bc_max_i64(int64_t a, int64_t b);
BOOST_CCORE_API int64_t bc_clamp_i64(int64_t x, int64_t lo, int64_t hi);
/** @brief En büyük ortak bölen (EBOB / GCD) — Öklid algoritmasıyla hesaplar. */
BOOST_CCORE_API int64_t bc_gcd(int64_t a, int64_t b);
/** @brief En küçük ortak kat (EKOK / LCM) — taşmayı önlemek için önce böler. */
BOOST_CCORE_API int64_t bc_lcm(int64_t a, int64_t b);
/** @brief n sayısının asal olup olmadığını 1/0 olarak döndürür. */
BOOST_CCORE_API int32_t bc_is_prime(int64_t n);
/** @brief n değerinden büyük veya eşit en küçük asal sayıyı döndürür. */
BOOST_CCORE_API int64_t bc_next_prime(int64_t n);
/** @brief n. Fibonacci sayısını iteratif O(n) döngüyle hesaplar. */
BOOST_CCORE_API int64_t bc_fib(int32_t n);
/** @brief n! faktöriyel değerini (0 <= n <= 20) taşma korumalı hesaplar. */
BOOST_CCORE_API int64_t bc_fact_i64(int32_t n);
/** @brief n elemanlı kümeden r kombinasyonu C(n, r) değerini döndürür. */
BOOST_CCORE_API int64_t bc_nCr(int32_t n, int32_t r);
/** @brief n elemanlı kümeden r permütasyonu P(n, r) değerini döndürür. */
BOOST_CCORE_API int64_t bc_nPr(int32_t n, int32_t r);
BOOST_CCORE_API int32_t bc_is_pow2(uint64_t x);
BOOST_CCORE_API uint64_t bc_next_pow2(uint64_t x);
BOOST_CCORE_API uint64_t bc_prev_pow2(uint64_t x);
BOOST_CCORE_API int32_t bc_ilog2(uint64_t x);

/* --- Sarma (Wrap), Ping-Pong ve Sönümlü Hareket --- */
BOOST_CCORE_API int64_t bc_wrap_i64(int64_t x, int64_t lo, int64_t hi);
BOOST_CCORE_API double bc_wrap_f64(double x, double lo, double hi);
BOOST_CCORE_API double bc_pingpong(double t, double length);
BOOST_CCORE_API double bc_move_toward(double current, double target, double max_delta);
BOOST_CCORE_API double bc_step(double edge, double x);
/** @brief Kare hızından bağımsız üstel sönümleme (frame-rate independent damping). */
BOOST_CCORE_API double bc_damp(double current, double target, double lambda, double dt);

/* --- Vektör 2D İşlemleri --- */
BOOST_CCORE_API double bc_vec2_len(double x, double y);
BOOST_CCORE_API double bc_vec2_len_sq(double x, double y);
BOOST_CCORE_API double bc_vec2_dot(double ax, double ay, double bx, double by);
BOOST_CCORE_API double bc_vec2_cross(double ax, double ay, double bx, double by);
BOOST_CCORE_API double bc_vec2_dist(double ax, double ay, double bx, double by);
BOOST_CCORE_API double bc_vec2_dist_sq(double ax, double ay, double bx, double by);
BOOST_CCORE_API double bc_vec2_angle(double x, double y);
BOOST_CCORE_API double bc_vec2_angle_between(double ax, double ay, double bx, double by);
BOOST_CCORE_API double bc_vec2_norm_x(double x, double y);
BOOST_CCORE_API double bc_vec2_norm_y(double x, double y);
BOOST_CCORE_API double bc_vec2_rot_x(double x, double y, double rad);
BOOST_CCORE_API double bc_vec2_rot_y(double x, double y, double rad);
BOOST_CCORE_API double bc_vec2_lerp_x(double ax, double bx, double t);
BOOST_CCORE_API double bc_vec2_lerp_y(double ay, double by, double t);

/* --- Vektör 3D İşlemleri --- */
BOOST_CCORE_API double bc_vec3_len(double x, double y, double z);
BOOST_CCORE_API double bc_vec3_len_sq(double x, double y, double z);
BOOST_CCORE_API double bc_vec3_dot(double ax, double ay, double az, double bx, double by, double bz);
BOOST_CCORE_API double bc_vec3_dist(double ax, double ay, double az, double bx, double by, double bz);
BOOST_CCORE_API double bc_vec3_cross_x(double ax, double ay, double az, double bx, double by, double bz);
BOOST_CCORE_API double bc_vec3_cross_y(double ax, double ay, double az, double bx, double by, double bz);
BOOST_CCORE_API double bc_vec3_cross_z(double ax, double ay, double az, double bx, double by, double bz);
BOOST_CCORE_API double bc_vec3_norm_x(double x, double y, double z);
BOOST_CCORE_API double bc_vec3_norm_y(double x, double y, double z);
BOOST_CCORE_API double bc_vec3_norm_z(double x, double y, double z);

/* --- Temel İstatistik, Eğriler ve Sayısal Kararlılık --- */
BOOST_CCORE_API double bc_stat_mean2(double a, double b);
BOOST_CCORE_API double bc_stat_mean3(double a, double b, double c);
BOOST_CCORE_API double bc_stat_mean4(double a, double b, double c, double d);
BOOST_CCORE_API double bc_stat_median3(double a, double b, double c);
BOOST_CCORE_API double bc_stat_rms2(double a, double b);
BOOST_CCORE_API double bc_stat_rms3(double a, double b, double c);
BOOST_CCORE_API double bc_stat_variance2(double a, double b);
BOOST_CCORE_API double bc_stat_variance3(double a, double b, double c);
BOOST_CCORE_API double bc_bezier_quad(double p0, double p1, double p2, double t);
BOOST_CCORE_API double bc_bezier_cubic(double p0, double p1, double p2, double p3, double t);
BOOST_CCORE_API double bc_catmull_rom(double p0, double p1, double p2, double p3, double t);
BOOST_CCORE_API int32_t bc_approx_eq(double a, double b, double eps);
BOOST_CCORE_API int32_t bc_is_nan(double x);
BOOST_CCORE_API int32_t bc_is_inf(double x);
BOOST_CCORE_API int32_t bc_is_finite(double x);
BOOST_CCORE_API double bc_saturate(double x);
BOOST_CCORE_API double bc_sigmoid(double x);

/* ============================================================================
 * KATEGORİ 2: METİN, KARAKTER, KODLAMA VE HASH (105)
 * ============================================================================
 * Neden arabellek + kapasite (out_buf, out_cap) deseni: DLL sınırında heap
 * sahipliği karışıklığını (farklı CRT allocator çakışması) önlemek için tüm
 * metin çıktıları çağıranın sağladığı tampona güvenli biçimde yazılır ve
 * her zaman '\0' sonlandırıcı garantisi verilir.
 */

/* --- Karakter Sınıflandırma ve Dönüştürme (20) --- */
BOOST_CCORE_API int32_t bc_char_is_alpha(int32_t ch);
BOOST_CCORE_API int32_t bc_char_is_digit(int32_t ch);
BOOST_CCORE_API int32_t bc_char_is_alnum(int32_t ch);
BOOST_CCORE_API int32_t bc_char_is_space(int32_t ch);
BOOST_CCORE_API int32_t bc_char_is_upper(int32_t ch);
BOOST_CCORE_API int32_t bc_char_is_lower(int32_t ch);
BOOST_CCORE_API int32_t bc_char_is_xdigit(int32_t ch);
BOOST_CCORE_API int32_t bc_char_is_punct(int32_t ch);
BOOST_CCORE_API int32_t bc_char_is_print(int32_t ch);
BOOST_CCORE_API int32_t bc_char_is_cntrl(int32_t ch);
BOOST_CCORE_API int32_t bc_char_is_ascii(int32_t ch);
BOOST_CCORE_API int32_t bc_char_is_blank(int32_t ch);
BOOST_CCORE_API int32_t bc_char_is_ident_start(int32_t ch);
BOOST_CCORE_API int32_t bc_char_is_ident_cont(int32_t ch);
BOOST_CCORE_API int32_t bc_char_to_upper(int32_t ch);
BOOST_CCORE_API int32_t bc_char_to_lower(int32_t ch);
BOOST_CCORE_API int32_t bc_char_hex_val(int32_t ch);
BOOST_CCORE_API int32_t bc_char_to_hex_upper(int32_t nibble);
BOOST_CCORE_API int32_t bc_char_to_hex_lower(int32_t nibble);
BOOST_CCORE_API int32_t bc_char_is_newline(int32_t ch);

/* --- Metin Sorgulama ve Karşılaştırma (25) --- */
BOOST_CCORE_API size_t bc_str_len(const char* s);
BOOST_CCORE_API size_t bc_str_nlen(const char* s, size_t max_len);
BOOST_CCORE_API int32_t bc_str_is_empty(const char* s);
BOOST_CCORE_API int32_t bc_str_is_blank(const char* s);
BOOST_CCORE_API int32_t bc_str_cmp(const char* a, const char* b);
BOOST_CCORE_API int32_t bc_str_ncmp(const char* a, const char* b, size_t n);
BOOST_CCORE_API int32_t bc_str_icmp(const char* a, const char* b);
BOOST_CCORE_API int32_t bc_str_nicmp(const char* a, const char* b, size_t n);
BOOST_CCORE_API int32_t bc_str_eq(const char* a, const char* b);
BOOST_CCORE_API int32_t bc_str_ieq(const char* a, const char* b);
BOOST_CCORE_API int32_t bc_str_starts_with(const char* s, const char* prefix);
BOOST_CCORE_API int32_t bc_str_ends_with(const char* s, const char* suffix);
BOOST_CCORE_API int32_t bc_str_istarts_with(const char* s, const char* prefix);
BOOST_CCORE_API int32_t bc_str_iends_with(const char* s, const char* suffix);
BOOST_CCORE_API int32_t bc_str_contains(const char* s, const char* sub);
BOOST_CCORE_API int32_t bc_str_icontains(const char* s, const char* sub);
BOOST_CCORE_API int64_t bc_str_find_char(const char* s, int32_t ch);
BOOST_CCORE_API int64_t bc_str_rfind_char(const char* s, int32_t ch);
BOOST_CCORE_API int64_t bc_str_find_sub(const char* s, const char* sub);
BOOST_CCORE_API int64_t bc_str_rfind_sub(const char* s, const char* sub);
BOOST_CCORE_API size_t bc_str_count_char(const char* s, int32_t ch);
BOOST_CCORE_API size_t bc_str_count_sub(const char* s, const char* sub);
BOOST_CCORE_API size_t bc_str_count_lines(const char* s);
BOOST_CCORE_API size_t bc_str_count_words(const char* s);
BOOST_CCORE_API int32_t bc_str_is_numeric(const char* s);

/* --- Metin Dönüştürme ve Güvenli Tampon İşlemleri (30) --- */
BOOST_CCORE_API size_t bc_str_copy(const char* src, char* out_buf, size_t out_cap);
BOOST_CCORE_API size_t bc_str_concat(const char* a, const char* b, char* out_buf, size_t out_cap);
BOOST_CCORE_API size_t bc_str_to_upper(const char* src, char* out_buf, size_t out_cap);
BOOST_CCORE_API size_t bc_str_to_lower(const char* src, char* out_buf, size_t out_cap);
BOOST_CCORE_API size_t bc_str_capitalize(const char* src, char* out_buf, size_t out_cap);
BOOST_CCORE_API size_t bc_str_title(const char* src, char* out_buf, size_t out_cap);
BOOST_CCORE_API size_t bc_str_reverse(const char* src, char* out_buf, size_t out_cap);
BOOST_CCORE_API size_t bc_str_trim(const char* src, char* out_buf, size_t out_cap);
BOOST_CCORE_API size_t bc_str_ltrim(const char* src, char* out_buf, size_t out_cap);
BOOST_CCORE_API size_t bc_str_rtrim(const char* src, char* out_buf, size_t out_cap);
BOOST_CCORE_API size_t bc_str_slice(const char* src, size_t start, size_t len, char* out_buf, size_t out_cap);
BOOST_CCORE_API size_t bc_str_replace_char(const char* src, int32_t from_ch, int32_t to_ch, char* out_buf, size_t out_cap);
BOOST_CCORE_API size_t bc_str_replace_sub(const char* src, const char* from_sub, const char* to_sub, char* out_buf, size_t out_cap);
BOOST_CCORE_API size_t bc_str_remove_char(const char* src, int32_t ch, char* out_buf, size_t out_cap);
BOOST_CCORE_API size_t bc_str_pad_left(const char* src, size_t width, int32_t pad_ch, char* out_buf, size_t out_cap);
BOOST_CCORE_API size_t bc_str_pad_right(const char* src, size_t width, int32_t pad_ch, char* out_buf, size_t out_cap);
BOOST_CCORE_API size_t bc_str_repeat(const char* src, size_t count, char* out_buf, size_t out_cap);
BOOST_CCORE_API size_t bc_str_strip_prefix(const char* src, const char* prefix, char* out_buf, size_t out_cap);
BOOST_CCORE_API size_t bc_str_strip_suffix(const char* src, const char* suffix, char* out_buf, size_t out_cap);
BOOST_CCORE_API size_t bc_str_collapse_spaces(const char* src, char* out_buf, size_t out_cap);
BOOST_CCORE_API size_t bc_str_escape_json(const char* src, char* out_buf, size_t out_cap);
BOOST_CCORE_API size_t bc_str_unescape_json(const char* src, char* out_buf, size_t out_cap);
BOOST_CCORE_API size_t bc_str_url_encode(const char* src, char* out_buf, size_t out_cap);
BOOST_CCORE_API size_t bc_str_url_decode(const char* src, char* out_buf, size_t out_cap);
BOOST_CCORE_API size_t bc_str_common_prefix_len(const char* a, const char* b);
BOOST_CCORE_API size_t bc_str_common_suffix_len(const char* a, const char* b);
/** @brief İki metin arasındaki Levenshtein düzenleme mesafesini hesaplar. */
BOOST_CCORE_API size_t bc_str_levenshtein(const char* a, const char* b);
BOOST_CCORE_API size_t bc_str_utf8_char_count(const char* s);
BOOST_CCORE_API int32_t bc_str_utf8_valid(const char* s, size_t len);
BOOST_CCORE_API int32_t bc_str_wildcard_match(const char* pattern, const char* text);

/* --- Ayrıştırma (Parse) ve Biçimlendirme (Format) (10) --- */
BOOST_CCORE_API int32_t bc_parse_i64(const char* s, int64_t* out_val);
BOOST_CCORE_API int32_t bc_parse_u64(const char* s, uint64_t* out_val);
BOOST_CCORE_API int32_t bc_parse_f64(const char* s, double* out_val);
BOOST_CCORE_API int32_t bc_parse_hex_u64(const char* s, uint64_t* out_val);
BOOST_CCORE_API int32_t bc_parse_bool(const char* s, int32_t* out_val);
BOOST_CCORE_API size_t bc_format_i64(int64_t val, char* out_buf, size_t out_cap);
BOOST_CCORE_API size_t bc_format_u64(uint64_t val, char* out_buf, size_t out_cap);
BOOST_CCORE_API size_t bc_format_f64(double val, int32_t precision, char* out_buf, size_t out_cap);
BOOST_CCORE_API size_t bc_format_hex_u64(uint64_t val, int32_t uppercase, char* out_buf, size_t out_cap);
BOOST_CCORE_API size_t bc_format_bytes(uint64_t bytes, char* out_buf, size_t out_cap);

/* --- Hash, Sağlama Toplamı (Checksum), Hex ve Base64 (20) --- */
BOOST_CCORE_API uint32_t bc_hash_fnv1a_32(const void* data, size_t len);
BOOST_CCORE_API uint64_t bc_hash_fnv1a_64(const void* data, size_t len);
BOOST_CCORE_API uint32_t bc_hash_fnv1a_str32(const char* s);
BOOST_CCORE_API uint64_t bc_hash_fnv1a_str64(const char* s);
BOOST_CCORE_API uint64_t bc_hash_djb2(const char* s);
BOOST_CCORE_API uint64_t bc_hash_sdbm(const char* s);
BOOST_CCORE_API uint32_t bc_hash_murmur3_32(const void* data, size_t len, uint32_t seed);
BOOST_CCORE_API uint32_t bc_hash_xxh32_simple(const void* data, size_t len, uint32_t seed);
BOOST_CCORE_API uint64_t bc_hash_combine_64(uint64_t h1, uint64_t h2);
BOOST_CCORE_API uint64_t bc_hash_u64_mix(uint64_t x);
/** @brief IEEE 802.3 CRC-32 sağlama toplamını hesaplar. */
BOOST_CCORE_API uint32_t bc_crc32(const void* data, size_t len);
/** @brief Akışlı (streaming) CRC-32 hesaplaması için önceki crc değerini günceller. */
BOOST_CCORE_API uint32_t bc_crc32_update(uint32_t prev_crc, const void* data, size_t len);
BOOST_CCORE_API uint32_t bc_adler32(const void* data, size_t len);
BOOST_CCORE_API uint8_t bc_checksum_xor8(const void* data, size_t len);
BOOST_CCORE_API size_t bc_hex_encode(const void* data, size_t len, int32_t uppercase, char* out_buf, size_t out_cap);
BOOST_CCORE_API size_t bc_hex_decode(const char* hex, uint8_t* out_buf, size_t out_cap);
BOOST_CCORE_API size_t bc_base64_encoded_len(size_t raw_len);
BOOST_CCORE_API size_t bc_base64_decoded_len(const char* b64, size_t b64_len);
BOOST_CCORE_API size_t bc_base64_encode(const void* data, size_t len, char* out_buf, size_t out_cap);
BOOST_CCORE_API size_t bc_base64_decode(const char* b64, size_t b64_len, uint8_t* out_buf, size_t out_cap);

/* ============================================================================
 * KATEGORİ 3: BİT, RENK, PRNG (PCG32/XOSHIRO) VE GEOMETRİ/ÇARPIŞMA (105)
 * ============================================================================
 */

/* --- Bit Düzeyi İşlemler (25) --- */
BOOST_CCORE_API int32_t bc_bit_get(uint64_t x, uint32_t bit);
BOOST_CCORE_API uint64_t bc_bit_set(uint64_t x, uint32_t bit);
BOOST_CCORE_API uint64_t bc_bit_clear(uint64_t x, uint32_t bit);
BOOST_CCORE_API uint64_t bc_bit_toggle(uint64_t x, uint32_t bit);
BOOST_CCORE_API uint32_t bc_bit_popcount32(uint32_t x);
BOOST_CCORE_API uint32_t bc_bit_popcount64(uint64_t x);
BOOST_CCORE_API uint32_t bc_bit_clz32(uint32_t x);
BOOST_CCORE_API uint32_t bc_bit_clz64(uint64_t x);
BOOST_CCORE_API uint32_t bc_bit_ctz32(uint32_t x);
BOOST_CCORE_API uint32_t bc_bit_ctz64(uint64_t x);
BOOST_CCORE_API uint32_t bc_bit_rotl32(uint32_t x, uint32_t r);
BOOST_CCORE_API uint32_t bc_bit_rotr32(uint32_t x, uint32_t r);
BOOST_CCORE_API uint64_t bc_bit_rotl64(uint64_t x, uint32_t r);
BOOST_CCORE_API uint64_t bc_bit_rotr64(uint64_t x, uint32_t r);
BOOST_CCORE_API uint16_t bc_bit_bswap16(uint16_t x);
BOOST_CCORE_API uint32_t bc_bit_bswap32(uint32_t x);
BOOST_CCORE_API uint64_t bc_bit_bswap64(uint64_t x);
BOOST_CCORE_API uint32_t bc_bit_reverse32(uint32_t x);
BOOST_CCORE_API int32_t bc_bit_parity32(uint32_t x);
BOOST_CCORE_API int32_t bc_bit_parity64(uint64_t x);
BOOST_CCORE_API uint64_t bc_bit_mask(uint32_t width);
BOOST_CCORE_API uint64_t bc_bit_extract(uint64_t x, uint32_t offset, uint32_t width);
BOOST_CCORE_API uint64_t bc_bit_insert(uint64_t x, uint64_t val, uint32_t offset, uint32_t width);
BOOST_CCORE_API uint64_t bc_bit_align_up(uint64_t val, uint64_t align);
BOOST_CCORE_API uint64_t bc_bit_align_down(uint64_t val, uint64_t align);

/* --- Renk İşlemleri: Paketli 0xRRGGBBAA (30) --- */
BOOST_CCORE_API uint32_t bc_color_pack_rgba(uint8_t r, uint8_t g, uint8_t b, uint8_t a);
BOOST_CCORE_API uint32_t bc_color_pack_rgb(uint8_t r, uint8_t g, uint8_t b);
BOOST_CCORE_API uint8_t bc_color_r(uint32_t rgba);
BOOST_CCORE_API uint8_t bc_color_g(uint32_t rgba);
BOOST_CCORE_API uint8_t bc_color_b(uint32_t rgba);
BOOST_CCORE_API uint8_t bc_color_a(uint32_t rgba);
BOOST_CCORE_API uint32_t bc_color_with_alpha(uint32_t rgba, uint8_t a);
BOOST_CCORE_API uint32_t bc_color_lerp(uint32_t c1, uint32_t c2, double t);
BOOST_CCORE_API uint32_t bc_color_blend_alpha(uint32_t dst, uint32_t src);
BOOST_CCORE_API uint32_t bc_color_blend_add(uint32_t dst, uint32_t src);
BOOST_CCORE_API uint32_t bc_color_blend_multiply(uint32_t dst, uint32_t src);
BOOST_CCORE_API uint32_t bc_color_blend_screen(uint32_t dst, uint32_t src);
BOOST_CCORE_API uint32_t bc_color_invert(uint32_t rgba);
BOOST_CCORE_API uint32_t bc_color_grayscale(uint32_t rgba);
/** @brief WCAG 2.1 göreli parlaklık (relative luminance, [0.0, 1.0]) değerini hesaplar. */
BOOST_CCORE_API double bc_color_luminance(uint32_t rgba);
/** @brief WCAG AA/AAA denetimi için iki renk arasındaki kontrast oranını [1.0, 21.0] döndürür. */
BOOST_CCORE_API double bc_color_contrast_ratio(uint32_t fg, uint32_t bg);
BOOST_CCORE_API uint32_t bc_color_darken(uint32_t rgba, double amount);
BOOST_CCORE_API uint32_t bc_color_lighten(uint32_t rgba, double amount);
BOOST_CCORE_API uint32_t bc_color_saturate(uint32_t rgba, double amount);
BOOST_CCORE_API uint32_t bc_color_desaturate(uint32_t rgba, double amount);
BOOST_CCORE_API uint32_t bc_color_from_hsv(double h_deg, double s, double v, uint8_t a);
BOOST_CCORE_API uint32_t bc_color_from_hsl(double h_deg, double s, double l, uint8_t a);
BOOST_CCORE_API double bc_color_to_hsv_h(uint32_t rgba);
BOOST_CCORE_API double bc_color_to_hsv_s(uint32_t rgba);
BOOST_CCORE_API double bc_color_to_hsv_v(uint32_t rgba);
BOOST_CCORE_API double bc_color_to_hsl_l(uint32_t rgba);
BOOST_CCORE_API uint32_t bc_color_from_hex(const char* hex);
BOOST_CCORE_API size_t bc_color_to_hex(uint32_t rgba, int32_t include_alpha, char* out_buf, size_t out_cap);
BOOST_CCORE_API uint32_t bc_color_premultiply(uint32_t rgba);
BOOST_CCORE_API double bc_color_srgb_to_linear(double channel_0_1);

/* --- PRNG (PCG32, SplitMix64, Xoshiro256**) ve Prosedürel Gürültü (20) --- */
BOOST_CCORE_API void bc_rng_seed(uint64_t seed);
BOOST_CCORE_API uint32_t bc_rng_next_u32(void);
BOOST_CCORE_API uint64_t bc_rng_next_u64(void);
BOOST_CCORE_API double bc_rng_next_f64(void);
BOOST_CCORE_API int64_t bc_rng_range_i64(int64_t lo, int64_t hi);
BOOST_CCORE_API double bc_rng_range_f64(double lo, double hi);
BOOST_CCORE_API int32_t bc_rng_chance(double probability);
BOOST_CCORE_API int32_t bc_rng_sign(void);
BOOST_CCORE_API double bc_rng_gaussian(double mean, double stddev);
BOOST_CCORE_API uint32_t bc_rng_pcg32_step(uint64_t* state, uint64_t inc);
BOOST_CCORE_API uint64_t bc_rng_splitmix64(uint64_t* state);
BOOST_CCORE_API void bc_rng_xoshiro_seed(uint64_t seed);
BOOST_CCORE_API uint64_t bc_rng_xoshiro_next_u64(void);
BOOST_CCORE_API double bc_rng_xoshiro_next_f64(void);
BOOST_CCORE_API int64_t bc_rng_xoshiro_range_i64(int64_t lo, int64_t hi);
BOOST_CCORE_API double bc_rng_noise_1d(int64_t x, uint64_t seed);
BOOST_CCORE_API double bc_rng_noise_2d(int64_t x, int64_t y, uint64_t seed);
BOOST_CCORE_API double bc_rng_value_noise_2d(double x, double y, uint64_t seed);
BOOST_CCORE_API double bc_rng_fbm_2d(double x, double y, int32_t octaves, uint64_t seed);
BOOST_CCORE_API size_t bc_rng_uuid_v4_str(char* out_buf, size_t out_cap);

/* --- 2D / 3D Geometri ve Çarpışma Testleri (30) --- */
BOOST_CCORE_API int32_t bc_rect_contains_point(double rx, double ry, double rw, double rh, double px, double py);
BOOST_CCORE_API int32_t bc_rect_intersects(double ax, double ay, double aw, double ah, double bx, double by, double bw, double bh);
BOOST_CCORE_API double bc_rect_area(double rw, double rh);
BOOST_CCORE_API double bc_rect_perimeter(double rw, double rh);
BOOST_CCORE_API double bc_rect_center_x(double rx, double rw);
BOOST_CCORE_API double bc_rect_center_y(double ry, double rh);
BOOST_CCORE_API double bc_rect_overlap_area(double ax, double ay, double aw, double ah, double bx, double by, double bw, double bh);
BOOST_CCORE_API double bc_rect_distance_to_point(double rx, double ry, double rw, double rh, double px, double py);
BOOST_CCORE_API int32_t bc_circle_contains_point(double cx, double cy, double r, double px, double py);
BOOST_CCORE_API int32_t bc_circle_intersects_circle(double ax, double ay, double ar, double bx, double by, double br);
BOOST_CCORE_API int32_t bc_circle_intersects_rect(double cx, double cy, double r, double rx, double ry, double rw, double rh);
BOOST_CCORE_API double bc_circle_area(double r);
BOOST_CCORE_API double bc_circle_circumference(double r);
BOOST_CCORE_API int32_t bc_aabb2d_overlap(double min_ax, double min_ay, double max_ax, double max_ay, double min_bx, double min_by, double max_bx, double max_by);
BOOST_CCORE_API int32_t bc_aabb2d_contains_point(double min_x, double min_y, double max_x, double max_y, double px, double py);
BOOST_CCORE_API double bc_aabb2d_expand_x(double min_x, double max_x, double px);
BOOST_CCORE_API double bc_aabb2d_expand_y(double min_y, double max_y, double py);
BOOST_CCORE_API int32_t bc_aabb3d_overlap(double min_ax, double min_ay, double min_az, double max_ax, double max_ay, double max_az, double min_bx, double min_by, double min_bz, double max_bx, double max_by, double max_bz);
BOOST_CCORE_API int32_t bc_aabb3d_contains_point(double min_x, double min_y, double min_z, double max_x, double max_y, double max_z, double px, double py, double pz);
BOOST_CCORE_API double bc_aabb3d_volume(double min_x, double min_y, double min_z, double max_x, double max_y, double max_z);
BOOST_CCORE_API int32_t bc_sphere_contains_point(double cx, double cy, double cz, double r, double px, double py, double pz);
BOOST_CCORE_API int32_t bc_sphere_intersects_sphere(double ax, double ay, double az, double ar, double bx, double by, double bz, double br);
BOOST_CCORE_API int32_t bc_sphere_intersects_aabb3d(double cx, double cy, double cz, double r, double min_x, double min_y, double min_z, double max_x, double max_y, double max_z);
BOOST_CCORE_API int32_t bc_point_in_triangle(double px, double py, double ax, double ay, double bx, double by, double cx, double cy);
BOOST_CCORE_API double bc_triangle_area(double ax, double ay, double bx, double by, double cx, double cy);
BOOST_CCORE_API int32_t bc_segment_intersects_segment(double ax, double ay, double bx, double by, double cx, double cy, double dx, double dy);
BOOST_CCORE_API double bc_point_to_segment_dist(double px, double py, double ax, double ay, double bx, double by);
BOOST_CCORE_API double bc_ray_intersects_circle(double ox, double oy, double dx, double dy, double cx, double cy, double r);
BOOST_CCORE_API double bc_ray_intersects_aabb2d(double ox, double oy, double dx, double dy, double min_x, double min_y, double max_x, double max_y);
/** @brief boost_c_core.dll içinde kayıtlı toplam gerçek C-ABI fonksiyon sayısını döndürür (335). */
BOOST_CCORE_API int32_t bc_c_core_function_count(void);

BOOST_EXTERN_C_END
