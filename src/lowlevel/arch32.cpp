/**
 * @file    arch32.cpp
 * @module  Boost.LowLevel.Arch32 (32.dll)
 * @purpose 32-bit (ILP32 / WOW64) hedef uyumluluk profili ve çalışma zamanı
 *          mimari kimlik metnini C-ABI üzerinden dışa aktarır.
 *          Bağımlılıklar: boost_graphics.h, <cstdint>, <cstdio>, <mutex>.
 */
#include "boost_graphics.h"

#include <cstdint>
#include <cstdio>
#include <mutex>

#if defined(_MSC_VER)
#include <intrin.h>
#elif defined(__GNUC__) || defined(__clang__)
#include <cpuid.h>
#endif

namespace {

/**
 * @brief  32-bit uyumluluk profili bilgisini tek seferde üreten statik önbellek.
 * @note   Sahiplik (ownership): Sabit boyutlu karakter dizisi süreç boyunca
 *         geçerlidir; çağıran tarafından serbest bırakılmaz.
 *         Thread-safety: std::call_once ile eşzamanlı çağrılara karşı güvenlidir.
 */
struct Arch32ProfileCache {
    std::once_flag initOnce;
    char infoBuffer[256] = {};
};

Arch32ProfileCache g_arch32Cache;

/**
 * @brief  İşlemcide temel 32-bit x86 vektör tabanı olan SSE2 desteğini doğrular.
 * @return SSE2 mevcutsa true, aksi hâlde false.
 */
bool DetectArch32Sse2Baseline() noexcept {
    int regs[4] = {};
#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
    __cpuid(regs, 0);
    if (regs[0] < 1) {
        return false;
    }
    __cpuid(regs, 1);
    return (static_cast<uint32_t>(regs[3]) & (1u << 26u)) != 0u;
#elif (defined(__GNUC__) || defined(__clang__)) && (defined(__x86_64__) || defined(__i386__))
    unsigned int eax = 0u;
    unsigned int ebx = 0u;
    unsigned int ecx = 0u;
    unsigned int edx = 0u;
    if (__get_cpuid(1u, &eax, &ebx, &ecx, &edx) == 0) {
        return false;
    }
    return (edx & (1u << 26u)) != 0u;
#else
    return false;
#endif
}

/**
 * @brief  32-bit hedef profil metnini derleme zamanı ve çalışma zamanı
 *         parametrelerinden deterministik biçimde oluşturur.
 */
void InitializeArch32Profile() noexcept {
    const bool hasSse2 = DetectArch32Sse2Baseline();
    const unsigned int hostBits = static_cast<unsigned int>(sizeof(void*) * 8u);

    // 64-bit konak süreçte WOW64 / çapraz-hedef (cross-target) 32-bit profili raporlanır.
    const char* modeLabel = (hostBits == 32u) ? "Native-32" : "WOW64/Cross-32";
    std::snprintf(
        g_arch32Cache.infoBuffer,
        sizeof(g_arch32Cache.infoBuffer),
        "Boost-Arch32 | Target: Win32-ILP32 (32-bit) | Mode: %s (Host %u-bit) | ABI: cdecl/stdcall | SIMD: %s",
        modeLabel,
        hostBits,
        hasSse2 ? "SSE2" : "x87"
    );
}

} // namespace

BOOST_EXTERN_C_BEGIN

BOOST_ARCH32_API const char* boost_arch32_info(void) {
    try {
        std::call_once(g_arch32Cache.initOnce, InitializeArch32Profile);
        return g_arch32Cache.infoBuffer;
    } catch (...) {
        return "Boost-Arch32 | Target: Win32-ILP32 (32-bit) | Fallback";
    }
}

BOOST_EXTERN_C_END
