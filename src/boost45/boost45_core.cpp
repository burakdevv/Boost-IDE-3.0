/**
 * @file    boost45_core.cpp
 * @module  Boost.Runtime.Framework45 (boost45.dll)
 * @purpose Boost 4.5 Ana Framework C-ABI uygulamasını gerçekleştirir:
 *          idempotent yaşam döngüsü yönetimi (`boost45_init`/`boost45_shutdown`),
 *          sürüm/fonksiyon envanteri ve `boost_c_core.dll` + `boost_stdlib.dll`
 *          yerleşik (builtin) fonksiyonlarının ada göre güvenli, istisna-korumalı
 *          (`try/catch(...)`) C-ABI değerlendirme köprüsü (`boost45_eval_builtin`).
 *          Bağımlılıklar: boost_main45.h, boost_stdlib.h, boost_c_core.h, C++20 STL.
 */

#include "boost_main45.h"
#include "boost_c_core.h"
#include "boost_stdlib.h"

#include <atomic>
#include <cstdint>
#include <cstring>
#include <string_view>

namespace {

// =============================================================================
// 1. Modül Yaşam Döngüsü Durumu ve Yardımcı Araçlar
// =============================================================================

/// @brief Yeniden girişli (idempotent) başlatma referans sayacı (thread-safe).
std::atomic<int32_t> g_boost45_init_refs{0};

/// @brief boost45.dll sürüm dizesi (süreç boyunca salt-okunur ve geçerlidir).
constexpr const char* kBoost45VersionStr = "Boost 4.5 Native Framework (790+ Stdlib)";

/**
 * @brief  Sayısal argüman dizisinden sınır korumalı değer okur.
 * @param  num_args      Sayısal argüman dizisi (nullptr olabilir).
 * @param  arg_count     Toplam argüman sayısı.
 * @param  index         İstenen argüman indeksi.
 * @param  default_value Argüman eksikse veya dizi nullptr ise dönülecek değer.
 * @return İlgili argümanın double değeri.
 */
double GetNumArg(
    const double* num_args,
    size_t        arg_count,
    size_t        index,
    double        default_value = 0.0) noexcept {
    if (num_args == nullptr || index >= arg_count) {
        return default_value;
    }
    return num_args[index];
}

/**
 * @brief  Metin argüman dizisinden sınır korumalı UTF-8 C-string okur.
 * @param  str_args   UTF-8 metin işaretçi dizisi (nullptr olabilir).
 * @param  arg_count  Toplam argüman sayısı.
 * @param  index      İstenen argüman indeksi.
 * @return Geçerli NUL-sonlandırmalı UTF-8 dizesi (eksikse "").
 */
const char* GetStrArg(
    const char* const* str_args,
    size_t             arg_count,
    size_t             index) noexcept {
    if (str_args == nullptr || index >= arg_count || str_args[index] == nullptr) {
        return "";
    }
    return str_args[index];
}

/**
 * @brief  Sayısal dönüş değerini çağıran tamponlarına güvenli biçimde yazar.
 * @param  value       Döndürülecek sayısal sonuç.
 * @param  out_num     Sayısal çıkış adresi (nullptr olabilir).
 * @param  out_is_str  Metin bayrağı adresi (0 olarak işaretlenir; nullptr olabilir).
 */
void SetNumResult(double value, double* out_num, int32_t* out_is_str) noexcept {
    if (out_num != nullptr) {
        *out_num = value;
    }
    if (out_is_str != nullptr) {
        *out_is_str = 0;
    }
}

/**
 * @brief  Metin dönüş değerini taşma olmadan çağıran tamponuna yazar.
 * @param  text        Yazılacak UTF-8 metin.
 * @param  out_str     Hedef tampon (nullptr olabilir).
 * @param  out_str_cap Hedef tampon kapasitesi (bayt, '\0' dahil).
 * @param  out_is_str  Metin bayrağı adresi (1 olarak işaretlenir; nullptr olabilir).
 */
void SetStrResult(
    std::string_view text,
    char*            out_str,
    size_t           out_str_cap,
    int32_t*         out_is_str) noexcept {
    if (out_str != nullptr && out_str_cap > 0u) {
        const size_t copy_len = (text.size() < out_str_cap - 1u) ? text.size() : (out_str_cap - 1u);
        if (copy_len > 0u) {
            std::memcpy(out_str, text.data(), copy_len);
        }
        out_str[copy_len] = '\0';
    }
    if (out_is_str != nullptr) {
        *out_is_str = 1;
    }
}

/**
 * @brief  Ada göre yerleşik (builtin) fonksiyon yönlendirmesini yürütür.
 * @note   DLL sınırından C++ exception geçmesini önlemek için dış sarmalayıcı
 *         tarafından try/catch(...) içinde çağrılır.
 * @return Başarıda 0; bilinmeyen fonksiyon için -2.
 */
int32_t DispatchBuiltinImpl(
    std::string_view   fn,
    const double*      num_args,
    const char* const* str_args,
    size_t             arg_count,
    double*            out_num,
    char*              out_str,
    size_t             out_str_cap,
    int32_t*           out_is_str) {
    // -------------------------------------------------------------------------
    // A. Matematik, Easing, Sayı Teorisi, CRC ve PRNG (boost_c_core.dll)
    // -------------------------------------------------------------------------
    if (fn == "bc_lerp" || fn == "lerp") {
        const double a = GetNumArg(num_args, arg_count, 0u);
        const double b = GetNumArg(num_args, arg_count, 1u);
        const double t = GetNumArg(num_args, arg_count, 2u);
        SetNumResult(bc_lerp(a, b, t), out_num, out_is_str);
        return 0;
    }
    if (fn == "bc_clamp_f64" || fn == "clamp") {
        const double x  = GetNumArg(num_args, arg_count, 0u);
        const double lo = GetNumArg(num_args, arg_count, 1u);
        const double hi = GetNumArg(num_args, arg_count, 2u);
        SetNumResult(bc_clamp_f64(x, lo, hi), out_num, out_is_str);
        return 0;
    }
    if (fn == "bc_ease_out_cubic" || fn == "ease_out_cubic") {
        SetNumResult(bc_ease_out_cubic(GetNumArg(num_args, arg_count, 0u)), out_num, out_is_str);
        return 0;
    }
    if (fn == "bc_ease_in_cubic" || fn == "ease_in_cubic") {
        SetNumResult(bc_ease_in_cubic(GetNumArg(num_args, arg_count, 0u)), out_num, out_is_str);
        return 0;
    }
    if (fn == "bc_ease_in_out_cubic" || fn == "ease_in_out_cubic") {
        SetNumResult(bc_ease_in_out_cubic(GetNumArg(num_args, arg_count, 0u)), out_num, out_is_str);
        return 0;
    }
    if (fn == "bc_ease_out_quad" || fn == "ease_out_quad") {
        SetNumResult(bc_ease_out_quad(GetNumArg(num_args, arg_count, 0u)), out_num, out_is_str);
        return 0;
    }
    if (fn == "bc_smoothstep" || fn == "smoothstep") {
        const double e0 = GetNumArg(num_args, arg_count, 0u);
        const double e1 = GetNumArg(num_args, arg_count, 1u);
        const double x  = GetNumArg(num_args, arg_count, 2u);
        SetNumResult(bc_smoothstep(e0, e1, x), out_num, out_is_str);
        return 0;
    }
    if (fn == "bc_remap" || fn == "remap") {
        const double v  = GetNumArg(num_args, arg_count, 0u);
        const double a0 = GetNumArg(num_args, arg_count, 1u);
        const double a1 = GetNumArg(num_args, arg_count, 2u);
        const double b0 = GetNumArg(num_args, arg_count, 3u);
        const double b1 = GetNumArg(num_args, arg_count, 4u);
        SetNumResult(bc_remap(v, a0, a1, b0, b1), out_num, out_is_str);
        return 0;
    }
    if (fn == "bc_sin" || fn == "sin") {
        SetNumResult(bc_sin(GetNumArg(num_args, arg_count, 0u)), out_num, out_is_str);
        return 0;
    }
    if (fn == "bc_cos" || fn == "cos") {
        SetNumResult(bc_cos(GetNumArg(num_args, arg_count, 0u)), out_num, out_is_str);
        return 0;
    }
    if (fn == "bc_tan" || fn == "tan") {
        SetNumResult(bc_tan(GetNumArg(num_args, arg_count, 0u)), out_num, out_is_str);
        return 0;
    }
    if (fn == "bc_sqrt" || fn == "sqrt") {
        SetNumResult(bc_sqrt(GetNumArg(num_args, arg_count, 0u)), out_num, out_is_str);
        return 0;
    }
    if (fn == "bc_pow" || fn == "pow") {
        const double base = GetNumArg(num_args, arg_count, 0u);
        const double exp  = GetNumArg(num_args, arg_count, 1u);
        SetNumResult(bc_pow(base, exp), out_num, out_is_str);
        return 0;
    }
    if (fn == "bc_abs_f64" || fn == "abs") {
        SetNumResult(bc_abs_f64(GetNumArg(num_args, arg_count, 0u)), out_num, out_is_str);
        return 0;
    }
    if (fn == "bc_min_f64" || fn == "min") {
        const double a = GetNumArg(num_args, arg_count, 0u);
        const double b = GetNumArg(num_args, arg_count, 1u);
        SetNumResult(bc_min_f64(a, b), out_num, out_is_str);
        return 0;
    }
    if (fn == "bc_max_f64" || fn == "max") {
        const double a = GetNumArg(num_args, arg_count, 0u);
        const double b = GetNumArg(num_args, arg_count, 1u);
        SetNumResult(bc_max_f64(a, b), out_num, out_is_str);
        return 0;
    }
    if (fn == "bc_floor" || fn == "floor") {
        SetNumResult(bc_floor(GetNumArg(num_args, arg_count, 0u)), out_num, out_is_str);
        return 0;
    }
    if (fn == "bc_ceil" || fn == "ceil") {
        SetNumResult(bc_ceil(GetNumArg(num_args, arg_count, 0u)), out_num, out_is_str);
        return 0;
    }
    if (fn == "bc_round" || fn == "round") {
        SetNumResult(bc_round(GetNumArg(num_args, arg_count, 0u)), out_num, out_is_str);
        return 0;
    }
    if (fn == "bc_gcd" || fn == "gcd") {
        const auto a = static_cast<int64_t>(GetNumArg(num_args, arg_count, 0u));
        const auto b = static_cast<int64_t>(GetNumArg(num_args, arg_count, 1u));
        SetNumResult(static_cast<double>(bc_gcd(a, b)), out_num, out_is_str);
        return 0;
    }
    if (fn == "bc_lcm" || fn == "lcm") {
        const auto a = static_cast<int64_t>(GetNumArg(num_args, arg_count, 0u));
        const auto b = static_cast<int64_t>(GetNumArg(num_args, arg_count, 1u));
        SetNumResult(static_cast<double>(bc_lcm(a, b)), out_num, out_is_str);
        return 0;
    }
    if (fn == "bc_fib" || fn == "fib") {
        const auto n = static_cast<int32_t>(GetNumArg(num_args, arg_count, 0u));
        SetNumResult(static_cast<double>(bc_fib(n)), out_num, out_is_str);
        return 0;
    }
    if (fn == "bc_is_prime" || fn == "is_prime") {
        const auto n = static_cast<int64_t>(GetNumArg(num_args, arg_count, 0u));
        SetNumResult(static_cast<double>(bc_is_prime(n)), out_num, out_is_str);
        return 0;
    }
    if (fn == "bc_crc32" || fn == "crc32") {
        const char* s = GetStrArg(str_args, arg_count, 0u);
        const uint32_t crc = bc_crc32(s, std::strlen(s));
        SetNumResult(static_cast<double>(crc), out_num, out_is_str);
        return 0;
    }
    if (fn == "bc_rng_range" || fn == "bc_rng_range_i64" || fn == "rand_range") {
        const auto lo = static_cast<int64_t>(GetNumArg(num_args, arg_count, 0u));
        const auto hi = static_cast<int64_t>(GetNumArg(num_args, arg_count, 1u, 100.0));
        SetNumResult(static_cast<double>(bc_rng_range_i64(lo, hi)), out_num, out_is_str);
        return 0;
    }
    if (fn == "bc_rng_range_f64" || fn == "rand_range_f64") {
        const double lo = GetNumArg(num_args, arg_count, 0u);
        const double hi = GetNumArg(num_args, arg_count, 1u, 1.0);
        SetNumResult(bc_rng_range_f64(lo, hi), out_num, out_is_str);
        return 0;
    }
    if (fn == "bc_rng_seed") {
        bc_rng_seed(static_cast<uint64_t>(GetNumArg(num_args, arg_count, 0u, 1.0)));
        SetNumResult(0.0, out_num, out_is_str);
        return 0;
    }

    // -------------------------------------------------------------------------
    // B. Fare ve Klavye Girdi Katmanı (boost_stdlib.dll)
    // -------------------------------------------------------------------------
    if (fn == "boost_input_poll" || fn == "input_poll") {
        boost_input_poll();
        SetNumResult(0.0, out_num, out_is_str);
        return 0;
    }
    if (fn == "boost_mouse_x" || fn == "mouse_x" || fn == "fare_x") {
        SetNumResult(static_cast<double>(boost_mouse_x()), out_num, out_is_str);
        return 0;
    }
    if (fn == "boost_mouse_y" || fn == "mouse_y" || fn == "fare_y") {
        SetNumResult(static_cast<double>(boost_mouse_y()), out_num, out_is_str);
        return 0;
    }
    if (fn == "boost_mouse_left_down" || fn == "mouse_left") {
        SetNumResult(static_cast<double>(boost_mouse_left_down()), out_num, out_is_str);
        return 0;
    }
    if (fn == "boost_mouse_right_down" || fn == "mouse_right") {
        SetNumResult(static_cast<double>(boost_mouse_right_down()), out_num, out_is_str);
        return 0;
    }
    if (fn == "boost_key_down" || fn == "key_down" || fn == "tus_basili") {
        const auto vk = static_cast<int32_t>(GetNumArg(num_args, arg_count, 0u));
        SetNumResult(static_cast<double>(boost_key_down(vk)), out_num, out_is_str);
        return 0;
    }
    if (fn == "boost_key_shift" || fn == "key_shift") {
        SetNumResult(static_cast<double>(boost_key_shift()), out_num, out_is_str);
        return 0;
    }
    if (fn == "boost_key_ctrl" || fn == "key_ctrl") {
        SetNumResult(static_cast<double>(boost_key_ctrl()), out_num, out_is_str);
        return 0;
    }
    if (fn == "boost_key_alt" || fn == "key_alt") {
        SetNumResult(static_cast<double>(boost_key_alt()), out_num, out_is_str);
        return 0;
    }

    // -------------------------------------------------------------------------
    // C. Dosya Sistemi, Sistem Bilgisi, Zaman ve İzinler (boost_stdlib.dll)
    // -------------------------------------------------------------------------
    if (fn == "boost_fs_exists" || fn == "fs_exists" || fn == "dosya_var") {
        const char* path = GetStrArg(str_args, arg_count, 0u);
        SetNumResult(static_cast<double>(boost_fs_exists(path)), out_num, out_is_str);
        return 0;
    }
    if (fn == "boost_fs_is_file" || fn == "fs_is_file") {
        const char* path = GetStrArg(str_args, arg_count, 0u);
        SetNumResult(static_cast<double>(boost_fs_is_file(path)), out_num, out_is_str);
        return 0;
    }
    if (fn == "boost_fs_is_dir" || fn == "fs_is_dir") {
        const char* path = GetStrArg(str_args, arg_count, 0u);
        SetNumResult(static_cast<double>(boost_fs_is_dir(path)), out_num, out_is_str);
        return 0;
    }
    if (fn == "boost_fs_file_size") {
        const char* path = GetStrArg(str_args, arg_count, 0u);
        SetNumResult(static_cast<double>(boost_fs_file_size(path)), out_num, out_is_str);
        return 0;
    }
    if (fn == "boost_sys_cpu_cores" || fn == "cpu_cores") {
        SetNumResult(static_cast<double>(boost_sys_cpu_cores()), out_num, out_is_str);
        return 0;
    }
    if (fn == "boost_sys_ram_mb" || fn == "boost_sys_ram_total_mb" || fn == "ram_mb") {
        SetNumResult(static_cast<double>(boost_sys_ram_total_mb()), out_num, out_is_str);
        return 0;
    }
    if (fn == "boost_sys_ram_avail_mb") {
        SetNumResult(static_cast<double>(boost_sys_ram_avail_mb()), out_num, out_is_str);
        return 0;
    }
    if (fn == "boost_time_now_ms" || fn == "boost_time_unix_ms" || fn == "time_now_ms") {
        SetNumResult(static_cast<double>(boost_time_unix_ms()), out_num, out_is_str);
        return 0;
    }
    if (fn == "boost_time_monotonic_ms") {
        SetNumResult(static_cast<double>(boost_time_monotonic_ms()), out_num, out_is_str);
        return 0;
    }
    if (fn == "boost_perm_check_fs" || fn == "perm_check_fs") {
        SetNumResult(static_cast<double>(boost_perm_check_fs()), out_num, out_is_str);
        return 0;
    }
    if (fn == "boost_perm_check_net") {
        SetNumResult(static_cast<double>(boost_perm_check_net()), out_num, out_is_str);
        return 0;
    }
    if (fn == "boost_perm_check_gui") {
        SetNumResult(static_cast<double>(boost_perm_check_gui()), out_num, out_is_str);
        return 0;
    }
    if (fn == "boost_stdlib_total_function_count" || fn == "stdlib_count") {
        SetNumResult(static_cast<double>(boost_stdlib_total_function_count()), out_num, out_is_str);
        return 0;
    }
    if (fn == "boost_stdlib_c_core_function_count") {
        SetNumResult(static_cast<double>(boost_stdlib_c_core_function_count()), out_num, out_is_str);
        return 0;
    }

    // -------------------------------------------------------------------------
    // D. Metin İşleme ve Hash Fonksiyonları (boost_c_core.dll)
    // -------------------------------------------------------------------------
    if (fn == "bc_str_len" || fn == "str_len" || fn == "len") {
        const char* s = GetStrArg(str_args, arg_count, 0u);
        SetNumResult(static_cast<double>(bc_str_len(s)), out_num, out_is_str);
        return 0;
    }
    if (fn == "bc_str_hash_fnv1a" || fn == "bc_hash_fnv1a_str32") {
        const char* s = GetStrArg(str_args, arg_count, 0u);
        SetNumResult(static_cast<double>(bc_hash_fnv1a_str32(s)), out_num, out_is_str);
        return 0;
    }
    if (fn == "bc_hash_fnv1a_str64") {
        const char* s = GetStrArg(str_args, arg_count, 0u);
        SetNumResult(static_cast<double>(bc_hash_fnv1a_str64(s)), out_num, out_is_str);
        return 0;
    }
    if (fn == "bc_str_to_upper" || fn == "str_upper") {
        const char* s = GetStrArg(str_args, arg_count, 0u);
        if (out_str != nullptr && out_str_cap > 0u) {
            bc_str_to_upper(s, out_str, out_str_cap);
        }
        if (out_is_str != nullptr) {
            *out_is_str = 1;
        }
        return 0;
    }
    if (fn == "bc_str_to_lower" || fn == "str_lower") {
        const char* s = GetStrArg(str_args, arg_count, 0u);
        if (out_str != nullptr && out_str_cap > 0u) {
            bc_str_to_lower(s, out_str, out_str_cap);
        }
        if (out_is_str != nullptr) {
            *out_is_str = 1;
        }
        return 0;
    }
    if (fn == "bc_str_trim" || fn == "str_trim") {
        const char* s = GetStrArg(str_args, arg_count, 0u);
        if (out_str != nullptr && out_str_cap > 0u) {
            bc_str_trim(s, out_str, out_str_cap);
        }
        if (out_is_str != nullptr) {
            *out_is_str = 1;
        }
        return 0;
    }
    if (fn == "bc_str_reverse" || fn == "str_reverse") {
        const char* s = GetStrArg(str_args, arg_count, 0u);
        if (out_str != nullptr && out_str_cap > 0u) {
            bc_str_reverse(s, out_str, out_str_cap);
        }
        if (out_is_str != nullptr) {
            *out_is_str = 1;
        }
        return 0;
    }
    if (fn == "bc_str_contains" || fn == "str_contains") {
        const char* s   = GetStrArg(str_args, arg_count, 0u);
        const char* sub = GetStrArg(str_args, arg_count, 1u);
        SetNumResult(static_cast<double>(bc_str_contains(s, sub)), out_num, out_is_str);
        return 0;
    }
    if (fn == "bc_str_eq" || fn == "str_eq") {
        const char* a = GetStrArg(str_args, arg_count, 0u);
        const char* b = GetStrArg(str_args, arg_count, 1u);
        SetNumResult(static_cast<double>(bc_str_eq(a, b)), out_num, out_is_str);
        return 0;
    }
    if (fn == "boost45_version") {
        SetStrResult(kBoost45VersionStr, out_str, out_str_cap, out_is_str);
        return 0;
    }

    return -2;
}

} // namespace

// =============================================================================
// 2. Dışa Aktarılan Saf C-ABI Fonksiyonları (boost45.dll)
// =============================================================================

BOOST_EXTERN_C_BEGIN

int32_t boost45_init(void) {
    try {
        // İdempotent başlatma: ilk çağrıda girdi alt sistemini hazırlar, sonrakilerde yalnızca sayacı artırır.
        const int32_t prev = g_boost45_init_refs.fetch_add(1, std::memory_order_acq_rel);
        if (prev == 0) {
            boost_input_poll();
        }
        return 0;
    } catch (...) {
        return -99;
    }
}

void boost45_shutdown(void) {
    try {
        // Başlatılmamış durumda çağrıldığında sayaç negatifleşmez (güvenli no-op).
        int32_t current = g_boost45_init_refs.load(std::memory_order_acquire);
        while (current > 0) {
            if (g_boost45_init_refs.compare_exchange_weak(
                    current, current - 1, std::memory_order_acq_rel)) {
                if (current == 1) {
                    boost_input_reset();
                }
                break;
            }
        }
    } catch (...) {
        // C-ABI sınırında istisna asla dışarı sızmaz.
    }
}

const char* boost45_version(void) {
    return kBoost45VersionStr;
}

int32_t boost45_stdlib_function_count(void) {
    try {
        return boost_stdlib_total_function_count();
    } catch (...) {
        return 0;
    }
}

int32_t boost45_eval_builtin(
    const char*        func_name,
    const double*      num_args,
    const char* const* str_args,
    size_t             arg_count,
    double*            out_num,
    char*              out_str,
    size_t             out_str_cap,
    int32_t*           out_is_str) {
    if (out_num != nullptr) {
        *out_num = 0.0;
    }
    if (out_str != nullptr && out_str_cap > 0u) {
        out_str[0] = '\0';
    }
    if (out_is_str != nullptr) {
        *out_is_str = 0;
    }

    if (func_name == nullptr || func_name[0] == '\0') {
        return -1;
    }

    try {
        return DispatchBuiltinImpl(
            std::string_view(func_name),
            num_args,
            str_args,
            arg_count,
            out_num,
            out_str,
            out_str_cap,
            out_is_str);
    } catch (...) {
        return -99;
    }
}

BOOST_EXTERN_C_END
