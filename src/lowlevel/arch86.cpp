/**
 * @file    arch86.cpp
 * @module  Boost.LowLevel.Arch86 (86.dll)
 * @purpose x86 ailesi (IA-32 / x86-64 ortak taban) hedef profil bilgilerini,
 *          CPUID üretici kimliğini (vendor ID) ve aile/model/adım (stepping)
 *          telemetrisini C-ABI üzerinden sunar.
 *          Bağımlılıklar: boost_graphics.h, <cstdint>, <cstdio>, <cstring>, <mutex>.
 */
#include "boost_graphics.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>

#if defined(_MSC_VER)
#include <intrin.h>
#elif defined(__GNUC__) || defined(__clang__)
#include <cpuid.h>
#endif

namespace {

/**
 * @brief  x86 hedef profili ve CPUID üretici kimliğini önbellekleyen yapı.
 * @note   Sahiplik (ownership): Sabit boyutlu dahili karakter tamponu süreç
 *         ömrü boyunca yaşar; dışarıdan serbest bırakılmaz.
 *         Thread-safety: std::call_once ile yarışsız (thread-safe) ilklendirilir.
 */
struct Arch86ProfileCache {
    std::once_flag initOnce;
    char infoBuffer[256] = {};
};

Arch86ProfileCache g_arch86Cache;

/**
 * @brief  CPUID yaprak 0 üzerinden 12 karakterlik işlemci üretici kimliğini
 *         (ör. "AuthenticAMD" veya "GenuineIntel") ve yaprak 1 üzerinden
 *         aile/model/stepping bilgisini toplar.
 */
void InitializeArch86Profile() noexcept {
    char vendor[13] = "UnknownX86";
    uint32_t displayFamily = 0u;
    uint32_t displayModel = 0u;
    uint32_t stepping = 0u;
    bool hasSse2 = false;
    bool hasSsse3 = false;

#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
    int leaf0[4] = {};
    __cpuid(leaf0, 0);
    // CPUID yaprak 0 üretici metnini EBX, EDX, ECX sırasında 12 bayt olarak döndürür.
    std::memcpy(vendor + 0, &leaf0[1], 4u);
    std::memcpy(vendor + 4, &leaf0[3], 4u);
    std::memcpy(vendor + 8, &leaf0[2], 4u);
    vendor[12] = '\0';

    if (leaf0[0] >= 1) {
        int leaf1[4] = {};
        __cpuid(leaf1, 1);
        const uint32_t eax = static_cast<uint32_t>(leaf1[0]);
        const uint32_t ecx = static_cast<uint32_t>(leaf1[2]);
        const uint32_t edx = static_cast<uint32_t>(leaf1[3]);

        stepping = eax & 0xFu;
        const uint32_t baseModel = (eax >> 4u) & 0xFu;
        const uint32_t baseFamily = (eax >> 8u) & 0xFu;
        const uint32_t extModel = (eax >> 16u) & 0xFu;
        const uint32_t extFamily = (eax >> 20u) & 0xFFu;

        // AMD/Intel CPUID belirtimine göre genişletilmiş aile ve model hesaplanır.
        displayFamily = (baseFamily == 0xFu) ? (baseFamily + extFamily) : baseFamily;
        displayModel = (baseFamily == 0x6u || baseFamily == 0xFu)
                           ? ((extModel << 4u) | baseModel)
                           : baseModel;
        hasSse2 = (edx & (1u << 26u)) != 0u;
        hasSsse3 = (ecx & (1u << 9u)) != 0u;
    }
#elif (defined(__GNUC__) || defined(__clang__)) && (defined(__x86_64__) || defined(__i386__))
    unsigned int eax = 0u;
    unsigned int ebx = 0u;
    unsigned int ecx = 0u;
    unsigned int edx = 0u;
    if (__get_cpuid(0u, &eax, &ebx, &ecx, &edx) != 0) {
        std::memcpy(vendor + 0, &ebx, 4u);
        std::memcpy(vendor + 4, &edx, 4u);
        std::memcpy(vendor + 8, &ecx, 4u);
        vendor[12] = '\0';
    }
    if (__get_cpuid(1u, &eax, &ebx, &ecx, &edx) != 0) {
        stepping = eax & 0xFu;
        const uint32_t baseModel = (eax >> 4u) & 0xFu;
        const uint32_t baseFamily = (eax >> 8u) & 0xFu;
        const uint32_t extModel = (eax >> 16u) & 0xFu;
        const uint32_t extFamily = (eax >> 20u) & 0xFFu;
        displayFamily = (baseFamily == 0xFu) ? (baseFamily + extFamily) : baseFamily;
        displayModel = (baseFamily == 0x6u || baseFamily == 0xFu)
                           ? ((extModel << 4u) | baseModel)
                           : baseModel;
        hasSse2 = (edx & (1u << 26u)) != 0u;
        hasSsse3 = (ecx & (1u << 9u)) != 0u;
    }
#endif

    std::snprintf(
        g_arch86Cache.infoBuffer,
        sizeof(g_arch86Cache.infoBuffer),
        "Boost-Arch86 | x86 Little-Endian | Vendor: %s | Family: %u Model: %u Stepping: %u | Baseline: %s%s",
        vendor,
        displayFamily,
        displayModel,
        stepping,
        hasSse2 ? "SSE2" : "IA32",
        hasSsse3 ? "+SSSE3" : ""
    );
}

} // namespace

BOOST_EXTERN_C_BEGIN

BOOST_ARCH86_API const char* boost_arch86_info(void) {
    try {
        std::call_once(g_arch86Cache.initOnce, InitializeArch86Profile);
        return g_arch86Cache.infoBuffer;
    } catch (...) {
        return "Boost-Arch86 | x86 Little-Endian | Fallback";
    }
}

BOOST_EXTERN_C_END
