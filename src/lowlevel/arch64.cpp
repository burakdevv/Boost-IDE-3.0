/**
 * @file    arch64.cpp
 * @module  Boost.LowLevel.Arch64 (64.dll)
 * @purpose 64-bit (x86_64) çalışma zamanı mimari tanım metnini ve donanım
 *          seviyesinde gerçek CPUID + XGETBV doğrulamalı AVX2 vektör komut
 *          kümesi (SIMD) desteğini C-ABI üzerinden dışa aktarır.
 *          Bağımlılıklar: boost_graphics.h, <intrin.h> (MSVC) / <cpuid.h>,
 *          <cstdint>, <cstdio>, <cstring>, <mutex>.
 */
#include "boost_graphics.h"

#include <cstddef>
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
 * @brief  Platform bağımsız CPUID leaf ve subleaf sorgulaması yürütür.
 * @param  leaf    CPUID ana işlev kodu (EAX girişi).
 * @param  subleaf CPUID alt işlev kodu (ECX girişi).
 * @param  outRegs Çıktı yazmaçları: [0]=EAX, [1]=EBX, [2]=ECX, [3]=EDX.
 */
void QueryCpuIdEx(int leaf, int subleaf, int outRegs[4]) noexcept {
    outRegs[0] = 0;
    outRegs[1] = 0;
    outRegs[2] = 0;
    outRegs[3] = 0;
#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
    __cpuidex(outRegs, leaf, subleaf);
#elif (defined(__GNUC__) || defined(__clang__)) && (defined(__x86_64__) || defined(__i386__))
    unsigned int eax = 0u;
    unsigned int ebx = 0u;
    unsigned int ecx = 0u;
    unsigned int edx = 0u;
    __cpuid_count(
        static_cast<unsigned int>(leaf),
        static_cast<unsigned int>(subleaf),
        eax,
        ebx,
        ecx,
        edx
    );
    outRegs[0] = static_cast<int>(eax);
    outRegs[1] = static_cast<int>(ebx);
    outRegs[2] = static_cast<int>(ecx);
    outRegs[3] = static_cast<int>(edx);
#else
    (void)leaf;
    (void)subleaf;
#endif
}

/**
 * @brief  İşletim sisteminin XMM/YMM vektör yazmaç durumunu bağlam değişiminde
 *         koruduğunu doğrulamak için XCR0 yazmacını okur.
 * @return XCR0 64-bit maskesi; x86/x64 dışında 0.
 */
uint64_t ReadExtendedControlRegister0() noexcept {
#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
    return _xgetbv(0u);
#elif (defined(__GNUC__) || defined(__clang__)) && (defined(__x86_64__) || defined(__i386__))
    uint32_t eax = 0u;
    uint32_t edx = 0u;
    __asm__ __volatile__("xgetbv" : "=a"(eax), "=d"(edx) : "c"(0u));
    return (static_cast<uint64_t>(edx) << 32u) | static_cast<uint64_t>(eax);
#else
    return 0ull;
#endif
}

/**
 * @brief  İşlemci yetenek (ISA) ve marka bilgilerini bir kez önbellekleyen yapı.
 * @note   Sahiplik (ownership): Sabit boyutlu dahili tampon kullanır; heap
 *         tahsisi yapmaz ve süreç boyunca salt-okunur C metni olarak yaşar.
 *         Thread-safety: std::call_once ile tekil ve yarışsız (race-free) kurulur.
 */
struct Arch64TelemetryCache {
    std::once_flag initOnce;
    int32_t hasAvx2 = 0;
    int32_t hasFma3 = 0;
    int32_t hasSse42 = 0;
    int32_t hasAvx = 0;
    char infoBuffer[256] = {};
};

Arch64TelemetryCache g_arch64Cache;

/**
 * @brief  CPUID genişletilmiş yapraklarından (0x80000002..0x80000004) işlemci
 *         marka dizgisini okur ve baştaki/sondaki boşlukları temizler.
 * @param  outBrand Hedef karakter dizisi (en az 49 bayt).
 * @param  brandCap Hedef dizi kapasitesi.
 */
void ReadCpuBrandString(char* outBrand, size_t brandCap) noexcept {
    if (outBrand == nullptr || brandCap == 0u) {
        return;
    }
    outBrand[0] = '\0';

    int regs[4] = {};
    QueryCpuIdEx(static_cast<int>(0x80000000u), 0, regs);
    const uint32_t maxExtLeaf = static_cast<uint32_t>(regs[0]);
    if (maxExtLeaf < 0x80000004u) {
        std::snprintf(outBrand, brandCap, "%s", "Generic x86_64 CPU");
        return;
    }

    char raw[49] = {};
    for (uint32_t i = 0u; i < 3u; ++i) {
        QueryCpuIdEx(static_cast<int>(0x80000002u + i), 0, regs);
        std::memcpy(raw + (i * 16u), regs, 16u);
    }
    raw[48] = '\0';

    // Baş boşlukları atlanır (bazı Intel/AMD marka dizgileri sola hizalı boşluk taşır).
    size_t start = 0u;
    while (raw[start] == ' ' || raw[start] == '\t') {
        ++start;
    }

    // Sondaki boşluklar kırpılır.
    size_t end = std::strlen(raw);
    while (end > start && (raw[end - 1u] == ' ' || raw[end - 1u] == '\t')) {
        --end;
    }

    const size_t cleanLen = end - start;
    if (cleanLen == 0u) {
        std::snprintf(outBrand, brandCap, "%s", "Generic x86_64 CPU");
        return;
    }

    const size_t copyLen = (cleanLen < (brandCap - 1u)) ? cleanLen : (brandCap - 1u);
    std::memcpy(outBrand, raw + start, copyLen);
    outBrand[copyLen] = '\0';
}

/**
 * @brief  Donanım CPUID ve OS XSAVE/XGETBV bayraklarını tek seferde doğrular.
 *         Yalnızca CPU AVX2 biti değil, işletim sisteminin YMM durumunu
 *         sakladığı da (XCR0 bit 1 ve 2) kontrol edilir; aksi hâlde AVX2
 *         talimatları yasadışı komut (SIGILL) üretebilir.
 */
void InitializeArch64Telemetry() noexcept {
    int leaf0[4] = {};
    QueryCpuIdEx(0, 0, leaf0);
    const int maxStdLeaf = leaf0[0];

    bool sse42 = false;
    bool avx = false;
    bool fma3 = false;
    bool avx2 = false;

    if (maxStdLeaf >= 1) {
        int leaf1[4] = {};
        QueryCpuIdEx(1, 0, leaf1);
        const uint32_t ecx1 = static_cast<uint32_t>(leaf1[2]);

        sse42 = (ecx1 & (1u << 20u)) != 0u;
        const bool osUsesXSAVE = (ecx1 & (1u << 27u)) != 0u;
        const bool cpuSupportsAvx = (ecx1 & (1u << 28u)) != 0u;
        const bool cpuSupportsFma = (ecx1 & (1u << 12u)) != 0u;

        // OS XSAVE ve XCR0[2:1] (XMM + YMM) etkin değilse AVX/AVX2 kullanımı güvensizdir.
        bool osSavesYmm = false;
        if (osUsesXSAVE && cpuSupportsAvx) {
            const uint64_t xcr0 = ReadExtendedControlRegister0();
            osSavesYmm = (xcr0 & 0x6ull) == 0x6ull;
        }

        avx = osSavesYmm && cpuSupportsAvx;
        fma3 = avx && cpuSupportsFma;

        if (avx && maxStdLeaf >= 7) {
            int leaf7[4] = {};
            QueryCpuIdEx(7, 0, leaf7);
            const uint32_t ebx7 = static_cast<uint32_t>(leaf7[1]);
            // Yaprak 7 alt-yaprak 0, EBX bit 5 gerçek AVX2 donanım desteğini gösterir.
            avx2 = (ebx7 & (1u << 5u)) != 0u;
        }
    }

    g_arch64Cache.hasSse42 = sse42 ? 1 : 0;
    g_arch64Cache.hasAvx = avx ? 1 : 0;
    g_arch64Cache.hasFma3 = fma3 ? 1 : 0;
    g_arch64Cache.hasAvx2 = avx2 ? 1 : 0;

    char brand[64] = {};
    ReadCpuBrandString(brand, sizeof(brand));

    const unsigned int ptrBits = static_cast<unsigned int>(sizeof(void*) * 8u);
    std::snprintf(
        g_arch64Cache.infoBuffer,
        sizeof(g_arch64Cache.infoBuffer),
        "Boost-Arch64 | x86_64 (%u-bit) | CPU: %s | ISA: SSE2%s%s%s%s",
        ptrBits,
        brand,
        sse42 ? ", SSE4.2" : "",
        avx ? ", AVX" : "",
        avx2 ? ", AVX2" : "",
        fma3 ? ", FMA3" : ""
    );
}

void EnsureArch64Initialized() noexcept {
    std::call_once(g_arch64Cache.initOnce, InitializeArch64Telemetry);
}

} // namespace

BOOST_EXTERN_C_BEGIN

BOOST_ARCH64_API const char* boost_arch64_info(void) {
    try {
        EnsureArch64Initialized();
        return g_arch64Cache.infoBuffer;
    } catch (...) {
        return "Boost-Arch64 | x86_64 | Fallback";
    }
}

BOOST_ARCH64_API int32_t boost_arch64_has_avx2(void) {
    try {
        EnsureArch64Initialized();
        return g_arch64Cache.hasAvx2;
    } catch (...) {
        return 0;
    }
}

BOOST_EXTERN_C_END
