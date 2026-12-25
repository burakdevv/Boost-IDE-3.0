/**
 * @file    std_extended_210.cpp
 * @module  Boost.StdLib.Extended215
 * @purpose Boost Standart Kütüphanesi (boost_stdlib.dll) için 215 yeni gerçek C-ABI
 *          fonksiyonunu (Kripto/Güvenlik 35, Win10/11 OS 30, Matris 2x2/3x3/4x4 35,
 *          Sinyal/DSP 30, Metin/Desen 30, Ağ/URL 25, İstatistik/Sıralama 30) sıfır
 *          yer tutucu, sıfır kaynak sızıntısı ve try/catch(...) kalkanıyla uygular.
 *          Bağımlılıklar: <windows.h>, <bcrypt.h>, <psapi.h>, <shlobj.h>,
 *                         <knownfolders.h>, <intrin.h>, boost_stdlib.h.
 */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>
#include <intrin.h>
#include <knownfolders.h>
#include <psapi.h>
#include <shlobj.h>

#include "boost_stdlib.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <limits>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#if defined(_MSC_VER)
#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "psapi.lib")
#endif

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kTwoPi = 6.28318530717958647692;
constexpr char kHexLower[17] = "0123456789abcdef";

/**
 * @brief  std::string içeriğini çağıranın C-ABI tamponuna null-sonlandırmalı kopyalar.
 * @return Tampona yazılan bayt sayısı ('\0' hariç).
 */
size_t CopyStrOut(const std::string& s, char* outBuf, size_t outCap) noexcept {
    if (outBuf == nullptr || outCap == 0U) {
        return 0U;
    }
    const size_t n = std::min(s.size(), outCap - 1U);
    if (n > 0U) {
        std::memcpy(outBuf, s.data(), n);
    }
    outBuf[n] = '\0';
    return n;
}

std::wstring Utf8ToWideExt(const char* utf8) {
    if (utf8 == nullptr || utf8[0] == '\0') {
        return std::wstring();
    }
    const int needed = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, nullptr, 0);
    if (needed <= 1) {
        return std::wstring();
    }
    std::wstring out(static_cast<size_t>(needed - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8, -1, out.data(), needed);
    return out;
}

std::string WideToUtf8Ext(const wchar_t* wide) {
    if (wide == nullptr || wide[0] == L'\0') {
        return std::string();
    }
    const int needed = WideCharToMultiByte(CP_UTF8, 0, wide, -1, nullptr, 0, nullptr, nullptr);
    if (needed <= 1) {
        return std::string();
    }
    std::string out(static_cast<size_t>(needed - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide, -1, out.data(), needed, nullptr, nullptr);
    return out;
}

/// @brief CoTaskMemFree gerektiren SHGetKnownFolderPath çıktısı için RAII sarmalayıcı.
class ScopedCoTaskMemW {
public:
    ScopedCoTaskMemW() noexcept = default;
    ~ScopedCoTaskMemW() noexcept {
        if (m_ptr != nullptr) {
            CoTaskMemFree(m_ptr);
        }
    }
    ScopedCoTaskMemW(const ScopedCoTaskMemW&) = delete;
    ScopedCoTaskMemW& operator=(const ScopedCoTaskMemW&) = delete;

    PWSTR* Put() noexcept { return &m_ptr; }
    const wchar_t* Get() const noexcept { return m_ptr; }

private:
    PWSTR m_ptr = nullptr;
};

/// @brief Win32 HKEY tutamacı için RAII sarmalayıcı.
class ScopedRegKeyExt {
public:
    ScopedRegKeyExt() noexcept = default;
    ~ScopedRegKeyExt() noexcept {
        if (m_key != nullptr) {
            RegCloseKey(m_key);
        }
    }
    ScopedRegKeyExt(const ScopedRegKeyExt&) = delete;
    ScopedRegKeyExt& operator=(const ScopedRegKeyExt&) = delete;

    HKEY* Put() noexcept { return &m_key; }
    HKEY Get() const noexcept { return m_key; }

private:
    HKEY m_key = nullptr;
};

void BytesToHexExt(const uint8_t* bytes, size_t count, char* outHex) noexcept {
    for (size_t i = 0U; i < count; ++i) {
        outHex[i * 2U] = kHexLower[(bytes[i] >> 4U) & 0x0FU];
        outHex[i * 2U + 1U] = kHexLower[bytes[i] & 0x0FU];
    }
    outHex[count * 2U] = '\0';
}

inline uint32_t RotL32Ext(uint32_t x, uint32_t n) noexcept {
    n &= 31U;
    return (n == 0U) ? x : ((x << n) | (x >> (32U - n)));
}

inline uint32_t RotR32Ext(uint32_t x, uint32_t n) noexcept {
    n &= 31U;
    return (n == 0U) ? x : ((x >> n) | (x << (32U - n)));
}

inline uint64_t RotL64Ext(uint64_t x, uint32_t n) noexcept {
    n &= 63U;
    return (n == 0U) ? x : ((x << n) | (x >> (64U - n)));
}

inline uint64_t RotR64Ext(uint64_t x, uint32_t n) noexcept {
    n &= 63U;
    return (n == 0U) ? x : ((x >> n) | (x << (64U - n)));
}

inline uint32_t LoadBE32Ext(const uint8_t* p) noexcept {
    return (static_cast<uint32_t>(p[0]) << 24U) | (static_cast<uint32_t>(p[1]) << 16U) |
           (static_cast<uint32_t>(p[2]) << 8U) | static_cast<uint32_t>(p[3]);
}

inline uint64_t LoadBE64Ext(const uint8_t* p) noexcept {
    return (static_cast<uint64_t>(p[0]) << 56U) | (static_cast<uint64_t>(p[1]) << 48U) |
           (static_cast<uint64_t>(p[2]) << 40U) | (static_cast<uint64_t>(p[3]) << 32U) |
           (static_cast<uint64_t>(p[4]) << 24U) | (static_cast<uint64_t>(p[5]) << 16U) |
           (static_cast<uint64_t>(p[6]) << 8U) | static_cast<uint64_t>(p[7]);
}

inline uint32_t LoadLE32Ext(const uint8_t* p) noexcept {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8U) |
           (static_cast<uint32_t>(p[2]) << 16U) | (static_cast<uint32_t>(p[3]) << 24U);
}

inline uint64_t LoadLE64Ext(const uint8_t* p) noexcept {
    return static_cast<uint64_t>(p[0]) | (static_cast<uint64_t>(p[1]) << 8U) |
           (static_cast<uint64_t>(p[2]) << 16U) | (static_cast<uint64_t>(p[3]) << 24U) |
           (static_cast<uint64_t>(p[4]) << 32U) | (static_cast<uint64_t>(p[5]) << 40U) |
           (static_cast<uint64_t>(p[6]) << 48U) | (static_cast<uint64_t>(p[7]) << 56U);
}

inline void StoreLE32Ext(uint8_t* p, uint32_t v) noexcept {
    p[0] = static_cast<uint8_t>(v & 0xFFU);
    p[1] = static_cast<uint8_t>((v >> 8U) & 0xFFU);
    p[2] = static_cast<uint8_t>((v >> 16U) & 0xFFU);
    p[3] = static_cast<uint8_t>((v >> 24U) & 0xFFU);
}

/* --- Dahili FIPS 180-4 SHA-256 & SHA-512, CRC64, ChaCha20, SipHash, BLAKE2s --- */

constexpr uint32_t kExtSha256K[64] = {
    0x428a2f98U, 0x71374491U, 0xb5c0fbcfU, 0xe9b5dba5U, 0x3956c25bU, 0x59f111f1U, 0x923f82a4U, 0xab1c5ed5U,
    0xd807aa98U, 0x12835b01U, 0x243185beU, 0x550c7dc3U, 0x72be5d74U, 0x80deb1feU, 0x9bdc06a7U, 0xc19bf174U,
    0xe49b69c1U, 0xefbe4786U, 0x0fc19dc6U, 0x240ca1ccU, 0x2de92c6fU, 0x4a7484aaU, 0x5cb0a9dcU, 0x76f988daU,
    0x983e5152U, 0xa831c66dU, 0xb00327c8U, 0xbf597fc7U, 0xc6e00bf3U, 0xd5a79147U, 0x06ca6351U, 0x14292967U,
    0x27b70a85U, 0x2e1b2138U, 0x4d2c6dfcU, 0x53380d13U, 0x650a7354U, 0x766a0abbU, 0x81c2c92eU, 0x92722c85U,
    0xa2bfe8a1U, 0xa81a664bU, 0xc24b8b70U, 0xc76c51a3U, 0xd192e819U, 0xd6990624U, 0xf40e3585U, 0x106aa070U,
    0x19a4c116U, 0x1e376c08U, 0x2748774cU, 0x34b0bcb5U, 0x391c0cb3U, 0x4ed8aa4aU, 0x5b9cca4fU, 0x682e6ff3U,
    0x748f82eeU, 0x78a5636fU, 0x84c87814U, 0x8cc70208U, 0x90befffaU, 0xa4506cebU, 0xbef9a3f7U, 0xc67178f2U
};

struct ExtSha256 {
    uint32_t st[8]{
        0x6a09e667U, 0xbb67ae85U, 0x3c6ef372U, 0xa54ff53aU,
        0x510e527fU, 0x9b05688cU, 0x1f83d9abU, 0x5be0cd19U
    };
    uint64_t bits = 0ULL;
    uint8_t buf[64]{};
    size_t blen = 0U;

    void Compress(const uint8_t blk[64]) noexcept {
        uint32_t w[64];
        for (int i = 0; i < 16; ++i) w[i] = LoadBE32Ext(blk + i * 4);
        for (int i = 16; i < 64; ++i) {
            const uint32_t s0 = RotR32Ext(w[i - 15], 7U) ^ RotR32Ext(w[i - 15], 18U) ^ (w[i - 15] >> 3U);
            const uint32_t s1 = RotR32Ext(w[i - 2], 17U) ^ RotR32Ext(w[i - 2], 19U) ^ (w[i - 2] >> 10U);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = st[0], b = st[1], c = st[2], d = st[3], e = st[4], f = st[5], g = st[6], h = st[7];
        for (int i = 0; i < 64; ++i) {
            const uint32_t S1 = RotR32Ext(e, 6U) ^ RotR32Ext(e, 11U) ^ RotR32Ext(e, 25U);
            const uint32_t ch = (e & f) ^ ((~e) & g);
            const uint32_t t1 = h + S1 + ch + kExtSha256K[i] + w[i];
            const uint32_t S0 = RotR32Ext(a, 2U) ^ RotR32Ext(a, 13U) ^ RotR32Ext(a, 22U);
            const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const uint32_t t2 = S0 + maj;
            h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
        }
        st[0] += a; st[1] += b; st[2] += c; st[3] += d;
        st[4] += e; st[5] += f; st[6] += g; st[7] += h;
    }

    void Update(const uint8_t* data, size_t len) noexcept {
        if (data == nullptr || len == 0U) return;
        size_t off = 0U;
        while (off < len) {
            const size_t take = std::min(64U - blen, len - off);
            std::memcpy(buf + blen, data + off, take);
            blen += take;
            off += take;
            if (blen == 64U) {
                Compress(buf);
                bits += 512ULL;
                blen = 0U;
            }
        }
    }

    void Final(uint8_t out[32]) noexcept {
        const uint64_t total = bits + static_cast<uint64_t>(blen) * 8ULL;
        buf[blen++] = 0x80U;
        if (blen > 56U) {
            std::memset(buf + blen, 0, 64U - blen);
            Compress(buf);
            blen = 0U;
        }
        std::memset(buf + blen, 0, 56U - blen);
        for (int i = 0; i < 8; ++i) buf[56 + i] = static_cast<uint8_t>((total >> (56 - i * 8)) & 0xFFU);
        Compress(buf);
        for (int i = 0; i < 8; ++i) {
            out[i * 4 + 0] = static_cast<uint8_t>((st[i] >> 24U) & 0xFFU);
            out[i * 4 + 1] = static_cast<uint8_t>((st[i] >> 16U) & 0xFFU);
            out[i * 4 + 2] = static_cast<uint8_t>((st[i] >> 8U) & 0xFFU);
            out[i * 4 + 3] = static_cast<uint8_t>(st[i] & 0xFFU);
        }
    }
};

constexpr uint64_t kExtSha512K[80] = {
    0x428a2f98d728ae22ULL, 0x7137449123ef65cdULL, 0xb5c0fbcfec4d3b2fULL, 0xe9b5dba58189dbbcULL,
    0x3956c25bf348b538ULL, 0x59f111f1b605d019ULL, 0x923f82a4af194f9bULL, 0xab1c5ed5da6d8118ULL,
    0xd807aa98a3030242ULL, 0x12835b0145706fbeULL, 0x243185be4ee4b28cULL, 0x550c7dc3d5ffb4e2ULL,
    0x72be5d74f27b896fULL, 0x80deb1fe3b1696b1ULL, 0x9bdc06a725c71235ULL, 0xc19bf174cf692694ULL,
    0xe49b69c19ef14ad2ULL, 0xefbe4786384f25e3ULL, 0x0fc19dc68b8cd5b5ULL, 0x240ca1cc77ac9c65ULL,
    0x2de92c6f592b0275ULL, 0x4a7484aa6ea6e483ULL, 0x5cb0a9dcbd41fbd4ULL, 0x76f988da831153b5ULL,
    0x983e5152ee66dfabULL, 0xa831c66d2db43210ULL, 0xb00327c898fb213fULL, 0xbf597fc7beef0ee4ULL,
    0xc6e00bf33da88fc2ULL, 0xd5a79147930aa725ULL, 0x06ca6351e003826fULL, 0x142929670a0e6e70ULL,
    0x27b70a8546d22ffcULL, 0x2e1b21385c26c926ULL, 0x4d2c6dfc5ac42aedULL, 0x53380d139d95b3dfULL,
    0x650a73548baf63deULL, 0x766a0abb3c77b2a8ULL, 0x81c2c92e47edaee6ULL, 0x92722c851482353bULL,
    0xa2bfe8a14cf10364ULL, 0xa81a664bbc423001ULL, 0xc24b8b70d0f89791ULL, 0xc76c51a30654be30ULL,
    0xd192e819d6ef5218ULL, 0xd69906245565a910ULL, 0xf40e35855771202aULL, 0x106aa07032bbd1b8ULL,
    0x19a4c116b8d2d0c8ULL, 0x1e376c085141ab53ULL, 0x2748774cdf8eeb99ULL, 0x34b0bcb5e19b48a8ULL,
    0x391c0cb3c5c95a63ULL, 0x4ed8aa4ae3418acbULL, 0x5b9cca4f7763e373ULL, 0x682e6ff3d6b2b8a3ULL,
    0x748f82ee5defb2fcULL, 0x78a5636f43172f60ULL, 0x84c87814a1f0ab72ULL, 0x8cc702081a6439ecULL,
    0x90befffa23631e28ULL, 0xa4506cebde82bde9ULL, 0xbef9a3f7b2c67915ULL, 0xc67178f2e372532bULL,
    0xca273eceea26619cULL, 0xd186b8c721c0c207ULL, 0xeada7dd6cde0eb1eULL, 0xf57d4f7fee6ed178ULL,
    0x06f067aa72176fbaULL, 0x0a637dc5a2c898a6ULL, 0x113f9804bef90daeULL, 0x1b710b35131c471bULL,
    0x28db77f523047d84ULL, 0x32caab7b40c72493ULL, 0x3c9ebe0a15c9bebcULL, 0x431d67c49c100d4cULL,
    0x4cc5d4becb3e42b6ULL, 0x597f299cfc657e2aULL, 0x5fcb6fab3ad6faecULL, 0x6c44198c4a475817ULL
};

struct ExtSha512 {
    uint64_t st[8]{
        0x6a09e667f3bcc908ULL, 0xbb67ae8584caa73bULL, 0x3c6ef372fe94f82bULL, 0xa54ff53a5f1d36f1ULL,
        0x510e527fade682d1ULL, 0x9b05688c2b3e6c1fULL, 0x1f83d9abfb41bd6bULL, 0x5be0cd19137e2179ULL
    };
    uint64_t bitsLo = 0ULL;
    uint64_t bitsHi = 0ULL;
    uint8_t buf[128]{};
    size_t blen = 0U;

    void AddBits(uint64_t b) noexcept {
        const uint64_t prev = bitsLo;
        bitsLo += b;
        if (bitsLo < prev) ++bitsHi;
    }

    void Compress(const uint8_t blk[128]) noexcept {
        uint64_t w[80];
        for (int i = 0; i < 16; ++i) w[i] = LoadBE64Ext(blk + i * 8);
        for (int i = 16; i < 80; ++i) {
            const uint64_t s0 = RotR64Ext(w[i - 15], 1U) ^ RotR64Ext(w[i - 15], 8U) ^ (w[i - 15] >> 7U);
            const uint64_t s1 = RotR64Ext(w[i - 2], 19U) ^ RotR64Ext(w[i - 2], 61U) ^ (w[i - 2] >> 6U);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint64_t a = st[0], b = st[1], c = st[2], d = st[3], e = st[4], f = st[5], g = st[6], h = st[7];
        for (int i = 0; i < 80; ++i) {
            const uint64_t S1 = RotR64Ext(e, 14U) ^ RotR64Ext(e, 18U) ^ RotR64Ext(e, 41U);
            const uint64_t ch = (e & f) ^ ((~e) & g);
            const uint64_t t1 = h + S1 + ch + kExtSha512K[i] + w[i];
            const uint64_t S0 = RotR64Ext(a, 28U) ^ RotR64Ext(a, 34U) ^ RotR64Ext(a, 39U);
            const uint64_t maj = (a & b) ^ (a & c) ^ (b & c);
            const uint64_t t2 = S0 + maj;
            h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
        }
        st[0] += a; st[1] += b; st[2] += c; st[3] += d;
        st[4] += e; st[5] += f; st[6] += g; st[7] += h;
    }

    void Update(const uint8_t* data, size_t len) noexcept {
        if (data == nullptr || len == 0U) return;
        size_t off = 0U;
        while (off < len) {
            const size_t take = std::min(128U - blen, len - off);
            std::memcpy(buf + blen, data + off, take);
            blen += take;
            off += take;
            if (blen == 128U) {
                Compress(buf);
                AddBits(1024ULL);
                blen = 0U;
            }
        }
    }

    void Final(uint8_t out[64]) noexcept {
        AddBits(static_cast<uint64_t>(blen) * 8ULL);
        buf[blen++] = 0x80U;
        if (blen > 112U) {
            std::memset(buf + blen, 0, 128U - blen);
            Compress(buf);
            blen = 0U;
        }
        std::memset(buf + blen, 0, 112U - blen);
        for (int i = 0; i < 8; ++i) {
            buf[112 + i] = static_cast<uint8_t>((bitsHi >> (56 - i * 8)) & 0xFFU);
            buf[120 + i] = static_cast<uint8_t>((bitsLo >> (56 - i * 8)) & 0xFFU);
        }
        Compress(buf);
        for (int i = 0; i < 8; ++i) {
            for (int j = 0; j < 8; ++j) {
                out[i * 8 + j] = static_cast<uint8_t>((st[i] >> (56 - j * 8)) & 0xFFU);
            }
        }
    }
};

void ExtHmacSha256Raw(
    const uint8_t* key,
    size_t keyLen,
    const uint8_t* data,
    size_t dataLen,
    uint8_t outMac[32]
) noexcept {
    uint8_t kblk[64]{};
    if (keyLen > 64U) {
        ExtSha256 kctx;
        kctx.Update(key, keyLen);
        kctx.Final(kblk);
    } else if (key != nullptr && keyLen > 0U) {
        std::memcpy(kblk, key, keyLen);
    }
    uint8_t ipad[64], opad[64];
    for (size_t i = 0U; i < 64U; ++i) {
        ipad[i] = static_cast<uint8_t>(kblk[i] ^ 0x36U);
        opad[i] = static_cast<uint8_t>(kblk[i] ^ 0x5CU);
    }
    uint8_t inner[32];
    ExtSha256 ictx;
    ictx.Update(ipad, 64U);
    ictx.Update(data, dataLen);
    ictx.Final(inner);
    ExtSha256 octx;
    octx.Update(opad, 64U);
    octx.Update(inner, 32U);
    octx.Final(outMac);
    SecureZeroMemory(kblk, sizeof(kblk));
    SecureZeroMemory(ipad, sizeof(ipad));
    SecureZeroMemory(opad, sizeof(opad));
    SecureZeroMemory(inner, sizeof(inner));
}

uint64_t ExtCrc64Update(uint64_t crc, const uint8_t* data, size_t len) noexcept {
    static const std::array<uint64_t, 256> kTable = []() {
        std::array<uint64_t, 256> t{};
        constexpr uint64_t kPoly = 0x42F0E1EBA9EA3693ULL;
        for (uint64_t i = 0ULL; i < 256ULL; ++i) {
            uint64_t c = i << 56U;
            for (int b = 0; b < 8; ++b) {
                c = ((c & 0x8000000000000000ULL) != 0ULL) ? ((c << 1U) ^ kPoly) : (c << 1U);
            }
            t[static_cast<size_t>(i)] = c;
        }
        return t;
    }();
    if (data == nullptr || len == 0U) return crc;
    for (size_t i = 0U; i < len; ++i) {
        crc = kTable[static_cast<uint8_t>((crc >> 56U) ^ data[i])] ^ (crc << 8U);
    }
    return crc;
}

inline void ExtChaChaQR(uint32_t& a, uint32_t& b, uint32_t& c, uint32_t& d) noexcept {
    a += b; d ^= a; d = RotL32Ext(d, 16U);
    c += d; b ^= c; b = RotL32Ext(b, 12U);
    a += b; d ^= a; d = RotL32Ext(d, 8U);
    c += d; b ^= c; b = RotL32Ext(b, 7U);
}

void ExtChaCha20Block(const uint8_t key[32], const uint8_t nonce[12], uint32_t counter, uint8_t out[64]) noexcept {
    uint32_t s[16]{
        0x61707865U, 0x3320646eU, 0x79622d32U, 0x6b206574U,
        LoadLE32Ext(key + 0), LoadLE32Ext(key + 4), LoadLE32Ext(key + 8), LoadLE32Ext(key + 12),
        LoadLE32Ext(key + 16), LoadLE32Ext(key + 20), LoadLE32Ext(key + 24), LoadLE32Ext(key + 28),
        counter, LoadLE32Ext(nonce + 0), LoadLE32Ext(nonce + 4), LoadLE32Ext(nonce + 8)
    };
    uint32_t w[16];
    std::memcpy(w, s, sizeof(s));
    for (int i = 0; i < 10; ++i) {
        ExtChaChaQR(w[0], w[4], w[8], w[12]); ExtChaChaQR(w[1], w[5], w[9], w[13]);
        ExtChaChaQR(w[2], w[6], w[10], w[14]); ExtChaChaQR(w[3], w[7], w[11], w[15]);
        ExtChaChaQR(w[0], w[5], w[10], w[15]); ExtChaChaQR(w[1], w[6], w[11], w[12]);
        ExtChaChaQR(w[2], w[7], w[8], w[13]); ExtChaChaQR(w[3], w[4], w[9], w[14]);
    }
    for (int i = 0; i < 16; ++i) StoreLE32Ext(out + i * 4, w[i] + s[i]);
}

/// @brief RFC 7693 BLAKE2s-256 sıkıştırma ve özetleme.
void ExtBlake2s256(const uint8_t* data, size_t len, uint8_t out[32]) noexcept {
    static constexpr uint32_t kIV[8] = {
        0x6A09E667U, 0xBB67AE85U, 0x3C6EF372U, 0xA54FF53AU,
        0x510E527FU, 0x9B05688CU, 0x1F83D9ABU, 0x5BE0CD19U
    };
    static constexpr uint8_t kSigma[10][16] = {
        {0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15},
        {14,10,4,8,9,15,13,6,1,12,0,2,11,7,5,3},
        {11,8,12,0,5,2,15,13,10,14,3,6,7,1,9,4},
        {7,9,3,1,13,12,11,14,2,6,5,10,4,0,15,8},
        {9,0,5,7,2,4,10,15,14,1,11,12,6,8,3,13},
        {2,12,6,10,0,11,8,3,4,13,7,5,15,14,1,9},
        {12,5,1,15,14,13,4,10,0,7,6,3,9,2,8,11},
        {13,11,7,14,12,1,3,9,5,0,15,4,8,6,2,10},
        {6,15,14,9,11,3,0,8,12,2,13,7,1,4,10,5},
        {10,2,8,4,7,6,1,5,15,11,9,14,3,12,13,0}
    };

    uint32_t h[8];
    std::memcpy(h, kIV, sizeof(h));
    h[0] ^= 0x01010020U; // digest=32, fanout=1, depth=1

    auto compress = [&](const uint8_t blk[64], uint64_t t, bool last) noexcept {
        uint32_t v[16];
        uint32_t m[16];
        for (int i = 0; i < 8; ++i) { v[i] = h[i]; v[i + 8] = kIV[i]; }
        v[12] ^= static_cast<uint32_t>(t & 0xFFFFFFFFULL);
        v[13] ^= static_cast<uint32_t>(t >> 32U);
        if (last) v[14] = ~v[14];
        for (int i = 0; i < 16; ++i) m[i] = LoadLE32Ext(blk + i * 4);
        auto G = [&](int a, int b, int c, int d, uint32_t x, uint32_t y) noexcept {
            v[a] = v[a] + v[b] + x; v[d] = RotR32Ext(v[d] ^ v[a], 16U);
            v[c] = v[c] + v[d];     v[b] = RotR32Ext(v[b] ^ v[c], 12U);
            v[a] = v[a] + v[b] + y; v[d] = RotR32Ext(v[d] ^ v[a], 8U);
            v[c] = v[c] + v[d];     v[b] = RotR32Ext(v[b] ^ v[c], 7U);
        };
        for (int r = 0; r < 10; ++r) {
            const auto& s = kSigma[r];
            G(0, 4, 8, 12, m[s[0]], m[s[1]]);   G(1, 5, 9, 13, m[s[2]], m[s[3]]);
            G(2, 6, 10, 14, m[s[4]], m[s[5]]);  G(3, 7, 11, 15, m[s[6]], m[s[7]]);
            G(0, 5, 10, 15, m[s[8]], m[s[9]]);  G(1, 6, 11, 12, m[s[10]], m[s[11]]);
            G(2, 7, 8, 13, m[s[12]], m[s[13]]); G(3, 4, 9, 14, m[s[14]], m[s[15]]);
        }
        for (int i = 0; i < 8; ++i) h[i] ^= v[i] ^ v[i + 8];
    };

    uint64_t t = 0ULL;
    size_t off = 0U;
    while (len > off + 64U) {
        t += 64ULL;
        compress(data + off, t, false);
        off += 64U;
    }
    uint8_t lastBlk[64]{};
    const size_t rem = len - off;
    if (rem > 0U && data != nullptr) {
        std::memcpy(lastBlk, data + off, rem);
    }
    t += static_cast<uint64_t>(rem);
    compress(lastBlk, t, true);
    for (int i = 0; i < 8; ++i) StoreLE32Ext(out + i * 4, h[i]);
}

using ExtFnRtlGetVersion = LONG(WINAPI*)(PRTL_OSVERSIONINFOW);

uint32_t QueryWinBuildExt() noexcept {
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    if (ntdll == nullptr) return 0U;
    const auto fn = reinterpret_cast<ExtFnRtlGetVersion>(GetProcAddress(ntdll, "RtlGetVersion"));
    if (fn == nullptr) return 0U;
    RTL_OSVERSIONINFOW osvi{};
    osvi.dwOSVersionInfoSize = static_cast<ULONG>(sizeof(osvi));
    return (fn(&osvi) == 0) ? static_cast<uint32_t>(osvi.dwBuildNumber) : 0U;
}

size_t GetKnownFolderUtf8(REFKNOWNFOLDERID rfid, char* outBuf, size_t outCap) {
    ScopedCoTaskMemW path;
    if (FAILED(SHGetKnownFolderPath(rfid, 0, nullptr, path.Put())) || path.Get() == nullptr) {
        return CopyStrOut("", outBuf, outCap);
    }
    return CopyStrOut(WideToUtf8Ext(path.Get()), outBuf, outCap);
}

} // namespace

BOOST_EXTERN_C_BEGIN

/* ============================================================================
 * KATEGORİ 5: KRİPTO VE GÜVENLİK (std_crypto) — 35 FONKSİYON
 * ============================================================================ */

BOOST_STDLIB_API int32_t boost_crypto_sha256_hex(const uint8_t* data, size_t len, char out_hex[65]) {
    try {
        if (out_hex == nullptr || (len > 0U && data == nullptr)) return -1;
        ExtSha256 ctx;
        ctx.Update(data, len);
        uint8_t dig[32];
        ctx.Final(dig);
        BytesToHexExt(dig, 32U, out_hex);
        return 0;
    } catch (...) { return -99; }
}

BOOST_STDLIB_API int32_t boost_crypto_sha256_str(const char* text, char out_hex[65]) {
    if (text == nullptr) return -1;
    return boost_crypto_sha256_hex(reinterpret_cast<const uint8_t*>(text), std::strlen(text), out_hex);
}

BOOST_STDLIB_API int32_t boost_crypto_sha512_hex(const uint8_t* data, size_t len, char out_hex[129]) {
    try {
        if (out_hex == nullptr || (len > 0U && data == nullptr)) return -1;
        ExtSha512 ctx;
        ctx.Update(data, len);
        uint8_t dig[64];
        ctx.Final(dig);
        BytesToHexExt(dig, 64U, out_hex);
        return 0;
    } catch (...) { return -99; }
}

BOOST_STDLIB_API int32_t boost_crypto_sha512_str(const char* text, char out_hex[129]) {
    if (text == nullptr) return -1;
    return boost_crypto_sha512_hex(reinterpret_cast<const uint8_t*>(text), std::strlen(text), out_hex);
}

BOOST_STDLIB_API int32_t boost_crypto_hmac_sha256_hex(
    const uint8_t* key, size_t key_len, const uint8_t* data, size_t data_len, char out_hex[65]
) {
    try {
        if (out_hex == nullptr || (key_len > 0U && key == nullptr) || (data_len > 0U && data == nullptr)) return -1;
        uint8_t mac[32];
        ExtHmacSha256Raw(key, key_len, data, data_len, mac);
        BytesToHexExt(mac, 32U, out_hex);
        SecureZeroMemory(mac, sizeof(mac));
        return 0;
    } catch (...) { return -99; }
}

BOOST_STDLIB_API int32_t boost_crypto_hmac_sha256_str(const char* key, const char* text, char out_hex[65]) {
    if (key == nullptr || text == nullptr) return -1;
    return boost_crypto_hmac_sha256_hex(
        reinterpret_cast<const uint8_t*>(key), std::strlen(key),
        reinterpret_cast<const uint8_t*>(text), std::strlen(text), out_hex
    );
}

BOOST_STDLIB_API int32_t boost_crypto_pbkdf2_sha256_hex(
    const char* password, const uint8_t* salt, size_t salt_len, uint32_t iterations, char out_hex[65]
) {
    try {
        if (password == nullptr || out_hex == nullptr || iterations == 0U || (salt_len > 0U && salt == nullptr)) return -1;
        const uint8_t* pw = reinterpret_cast<const uint8_t*>(password);
        const size_t pwLen = std::strlen(password);
        std::vector<uint8_t> sb(salt_len + 4U, 0U);
        if (salt_len > 0U) std::memcpy(sb.data(), salt, salt_len);
        sb[salt_len + 3U] = 1U;
        uint8_t u[32], t[32];
        ExtHmacSha256Raw(pw, pwLen, sb.data(), sb.size(), u);
        std::memcpy(t, u, 32U);
        for (uint32_t i = 1U; i < iterations; ++i) {
            uint8_t nextU[32];
            ExtHmacSha256Raw(pw, pwLen, u, 32U, nextU);
            for (size_t j = 0U; j < 32U; ++j) t[j] ^= nextU[j];
            std::memcpy(u, nextU, 32U);
            SecureZeroMemory(nextU, sizeof(nextU));
        }
        BytesToHexExt(t, 32U, out_hex);
        SecureZeroMemory(u, sizeof(u));
        SecureZeroMemory(t, sizeof(t));
        return 0;
    } catch (...) { return -99; }
}

BOOST_STDLIB_API int32_t boost_crypto_chacha20_xor(
    const uint8_t key[32], const uint8_t nonce[12], uint32_t counter,
    const uint8_t* in_data, uint8_t* out_data, size_t len
) {
    try {
        if (key == nullptr || nonce == nullptr) return -1;
        if (len == 0U) return 0;
        if (in_data == nullptr || out_data == nullptr) return -1;
        uint8_t ks[64];
        size_t off = 0U;
        uint32_t ctr = counter;
        while (off < len) {
            ExtChaCha20Block(key, nonce, ctr++, ks);
            const size_t chunk = std::min<size_t>(64U, len - off);
            for (size_t i = 0U; i < chunk; ++i) out_data[off + i] = static_cast<uint8_t>(in_data[off + i] ^ ks[i]);
            off += chunk;
        }
        SecureZeroMemory(ks, sizeof(ks));
        return 0;
    } catch (...) { return -99; }
}

BOOST_STDLIB_API int32_t boost_crypto_random_bytes(uint8_t* out_buf, size_t len) {
    try {
        if (len == 0U) return 0;
        if (out_buf == nullptr) return -1;
        size_t off = 0U;
        while (off < len) {
            const ULONG chunk = static_cast<ULONG>(std::min<size_t>(len - off, 0x7FFFFFFFU));
            if (BCryptGenRandom(nullptr, out_buf + off, chunk, BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0) return -2;
            off += static_cast<size_t>(chunk);
        }
        return 0;
    } catch (...) { return -99; }
}

BOOST_STDLIB_API uint32_t boost_crypto_random_u32(void) {
    uint32_t v = 0U;
    (void)boost_crypto_random_bytes(reinterpret_cast<uint8_t*>(&v), sizeof(v));
    return v;
}

BOOST_STDLIB_API uint64_t boost_crypto_random_u64(void) {
    uint64_t v = 0ULL;
    (void)boost_crypto_random_bytes(reinterpret_cast<uint8_t*>(&v), sizeof(v));
    return v;
}

BOOST_STDLIB_API size_t boost_crypto_random_hex(size_t byte_len, char* out_buf, size_t out_cap) {
    try {
        if (out_buf == nullptr || out_cap == 0U || byte_len == 0U) return 0U;
        const size_t maxBytes = std::min(byte_len, (out_cap - 1U) / 2U);
        if (maxBytes == 0U) { out_buf[0] = '\0'; return 0U; }
        std::vector<uint8_t> raw(maxBytes, 0U);
        if (boost_crypto_random_bytes(raw.data(), raw.size()) != 0) { out_buf[0] = '\0'; return 0U; }
        BytesToHexExt(raw.data(), raw.size(), out_buf);
        return maxBytes * 2U;
    } catch (...) { return 0U; }
}

BOOST_STDLIB_API size_t boost_crypto_random_token(size_t char_len, char* out_buf, size_t out_cap) {
    try {
        if (out_buf == nullptr || out_cap == 0U || char_len == 0U) return 0U;
        static constexpr char kAlpha[65] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
        const size_t n = std::min(char_len, out_cap - 1U);
        std::vector<uint8_t> raw(n, 0U);
        if (boost_crypto_random_bytes(raw.data(), raw.size()) != 0) { out_buf[0] = '\0'; return 0U; }
        for (size_t i = 0U; i < n; ++i) out_buf[i] = kAlpha[raw[i] & 63U];
        out_buf[n] = '\0';
        return n;
    } catch (...) { return 0U; }
}

BOOST_STDLIB_API int32_t boost_crypto_const_time_eq(const uint8_t* a, const uint8_t* b, size_t len) {
    if (len == 0U) return 1;
    if (a == nullptr || b == nullptr) return 0;
    volatile uint8_t diff = 0U;
    for (size_t i = 0U; i < len; ++i) diff = static_cast<uint8_t>(diff | static_cast<uint8_t>(a[i] ^ b[i]));
    return (diff == 0U) ? 1 : 0;
}

BOOST_STDLIB_API int32_t boost_crypto_const_time_str_eq(const char* a, const char* b) {
    if (a == nullptr || b == nullptr) return 0;
    const size_t la = std::strlen(a);
    const size_t lb = std::strlen(b);
    if (la != lb) return 0;
    return boost_crypto_const_time_eq(reinterpret_cast<const uint8_t*>(a), reinterpret_cast<const uint8_t*>(b), la);
}

BOOST_STDLIB_API void boost_crypto_secure_zero(void* ptr, size_t len) {
    if (ptr != nullptr && len > 0U) {
        SecureZeroMemory(ptr, len);
    }
}

BOOST_STDLIB_API uint64_t boost_crypto_crc64(const uint8_t* data, size_t len) {
    return ExtCrc64Update(0ULL, data, len);
}

BOOST_STDLIB_API uint64_t boost_crypto_crc64_str(const char* text) {
    if (text == nullptr) return 0ULL;
    return ExtCrc64Update(0ULL, reinterpret_cast<const uint8_t*>(text), std::strlen(text));
}

BOOST_STDLIB_API int32_t boost_crypto_sha256_file(const char* path, char out_hex[65]) {
    try {
        if (path == nullptr || out_hex == nullptr) return -1;
        std::ifstream ifs(path, std::ios::binary);
        if (!ifs.is_open()) return -2;
        ExtSha256 ctx;
        uint8_t buf[16384];
        while (ifs) {
            ifs.read(reinterpret_cast<char*>(buf), sizeof(buf));
            const std::streamsize got = ifs.gcount();
            if (got > 0) ctx.Update(buf, static_cast<size_t>(got));
        }
        uint8_t dig[32];
        ctx.Final(dig);
        BytesToHexExt(dig, 32U, out_hex);
        return 0;
    } catch (...) { return -99; }
}

BOOST_STDLIB_API int32_t boost_crypto_sha512_file(const char* path, char out_hex[129]) {
    try {
        if (path == nullptr || out_hex == nullptr) return -1;
        std::ifstream ifs(path, std::ios::binary);
        if (!ifs.is_open()) return -2;
        ExtSha512 ctx;
        uint8_t buf[16384];
        while (ifs) {
            ifs.read(reinterpret_cast<char*>(buf), sizeof(buf));
            const std::streamsize got = ifs.gcount();
            if (got > 0) ctx.Update(buf, static_cast<size_t>(got));
        }
        uint8_t dig[64];
        ctx.Final(dig);
        BytesToHexExt(dig, 64U, out_hex);
        return 0;
    } catch (...) { return -99; }
}

BOOST_STDLIB_API uint64_t boost_crypto_crc64_file(const char* path) {
    try {
        if (path == nullptr) return 0ULL;
        std::ifstream ifs(path, std::ios::binary);
        if (!ifs.is_open()) return 0ULL;
        uint64_t crc = 0ULL;
        uint8_t buf[16384];
        while (ifs) {
            ifs.read(reinterpret_cast<char*>(buf), sizeof(buf));
            const std::streamsize got = ifs.gcount();
            if (got > 0) crc = ExtCrc64Update(crc, buf, static_cast<size_t>(got));
        }
        return crc;
    } catch (...) { return 0ULL; }
}

BOOST_STDLIB_API int32_t boost_crypto_verify_file_sha256(const char* path, const char* expected_hex) {
    try {
        if (path == nullptr || expected_hex == nullptr || std::strlen(expected_hex) != 64U) return 0;
        char actual[65]{};
        if (boost_crypto_sha256_file(path, actual) != 0) return 0;
        std::string expLower(expected_hex, 64U);
        for (char& ch : expLower) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        return boost_crypto_const_time_eq(
            reinterpret_cast<const uint8_t*>(actual),
            reinterpret_cast<const uint8_t*>(expLower.data()), 64U
        );
    } catch (...) { return 0; }
}

BOOST_STDLIB_API int32_t boost_crypto_xor_cipher(
    const uint8_t* data, size_t len, const uint8_t* key, size_t key_len, uint8_t* out_buf
) {
    if (key == nullptr || key_len == 0U) return -1;
    if (len == 0U) return 0;
    if (data == nullptr || out_buf == nullptr) return -1;
    for (size_t i = 0U; i < len; ++i) out_buf[i] = static_cast<uint8_t>(data[i] ^ key[i % key_len]);
    return 0;
}

BOOST_STDLIB_API uint32_t boost_crypto_rotl32(uint32_t x, uint32_t n) { return RotL32Ext(x, n); }
BOOST_STDLIB_API uint32_t boost_crypto_rotr32(uint32_t x, uint32_t n) { return RotR32Ext(x, n); }
BOOST_STDLIB_API uint64_t boost_crypto_rotl64(uint64_t x, uint32_t n) { return RotL64Ext(x, n); }
BOOST_STDLIB_API uint64_t boost_crypto_rotr64(uint64_t x, uint32_t n) { return RotR64Ext(x, n); }

BOOST_STDLIB_API size_t boost_crypto_base64url_encode(const uint8_t* data, size_t len, char* out_buf, size_t out_cap) {
    try {
        if (out_buf == nullptr || out_cap == 0U || (len > 0U && data == nullptr)) return 0U;
        static constexpr char kTab[65] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
        std::string res;
        res.reserve(((len + 2U) / 3U) * 4U);
        size_t i = 0U;
        while (i + 3U <= len) {
            const uint32_t v = (static_cast<uint32_t>(data[i]) << 16U) | (static_cast<uint32_t>(data[i + 1U]) << 8U) | data[i + 2U];
            res.push_back(kTab[(v >> 18U) & 63U]);
            res.push_back(kTab[(v >> 12U) & 63U]);
            res.push_back(kTab[(v >> 6U) & 63U]);
            res.push_back(kTab[v & 63U]);
            i += 3U;
        }
        const size_t rem = len - i;
        if (rem == 1U) {
            const uint32_t v = static_cast<uint32_t>(data[i]) << 16U;
            res.push_back(kTab[(v >> 18U) & 63U]);
            res.push_back(kTab[(v >> 12U) & 63U]);
        } else if (rem == 2U) {
            const uint32_t v = (static_cast<uint32_t>(data[i]) << 16U) | (static_cast<uint32_t>(data[i + 1U]) << 8U);
            res.push_back(kTab[(v >> 18U) & 63U]);
            res.push_back(kTab[(v >> 12U) & 63U]);
            res.push_back(kTab[(v >> 6U) & 63U]);
        }
        return CopyStrOut(res, out_buf, out_cap);
    } catch (...) { return 0U; }
}

BOOST_STDLIB_API size_t boost_crypto_base64url_decode(const char* text, uint8_t* out_buf, size_t out_cap) {
    try {
        if (text == nullptr || out_buf == nullptr || out_cap == 0U) return 0U;
        auto valOf = [](char c) noexcept -> int {
            if (c >= 'A' && c <= 'Z') return c - 'A';
            if (c >= 'a' && c <= 'z') return c - 'a' + 26;
            if (c >= '0' && c <= '9') return c - '0' + 52;
            if (c == '-' || c == '+') return 62;
            if (c == '_' || c == '/') return 63;
            return -1;
        };
        uint32_t acc = 0U;
        int bits = 0;
        size_t written = 0U;
        for (const char* p = text; *p != '\0' && *p != '='; ++p) {
            const int v = valOf(*p);
            if (v < 0) continue;
            acc = (acc << 6U) | static_cast<uint32_t>(v);
            bits += 6;
            if (bits >= 8) {
                bits -= 8;
                if (written < out_cap) out_buf[written++] = static_cast<uint8_t>((acc >> bits) & 0xFFU);
            }
        }
        return written;
    } catch (...) { return 0U; }
}

BOOST_STDLIB_API uint64_t boost_crypto_siphash24(const uint8_t key[16], const uint8_t* data, size_t len) {
    if (key == nullptr || (len > 0U && data == nullptr)) return 0ULL;
    const uint64_t k0 = LoadLE64Ext(key);
    const uint64_t k1 = LoadLE64Ext(key + 8);
    uint64_t v0 = 0x736f6d6570736575ULL ^ k0;
    uint64_t v1 = 0x646f72616e646f6dULL ^ k1;
    uint64_t v2 = 0x6c7967656e657261ULL ^ k0;
    uint64_t v3 = 0x7465646279746573ULL ^ k1;
    auto sipRound = [&]() noexcept {
        v0 += v1; v1 = RotL64Ext(v1, 13U); v1 ^= v0; v0 = RotL64Ext(v0, 32U);
        v2 += v3; v3 = RotL64Ext(v3, 16U); v3 ^= v2;
        v0 += v3; v3 = RotL64Ext(v3, 21U); v3 ^= v0;
        v2 += v1; v1 = RotL64Ext(v1, 17U); v1 ^= v2; v2 = RotL64Ext(v2, 32U);
    };
    const size_t fullBlocks = len / 8U;
    for (size_t i = 0U; i < fullBlocks; ++i) {
        const uint64_t m = LoadLE64Ext(data + i * 8U);
        v3 ^= m; sipRound(); sipRound(); v0 ^= m;
    }
    uint64_t b = static_cast<uint64_t>(len & 0xFFU) << 56U;
    const uint8_t* tail = data + fullBlocks * 8U;
    switch (len & 7U) {
        case 7: b |= static_cast<uint64_t>(tail[6]) << 48U; [[fallthrough]];
        case 6: b |= static_cast<uint64_t>(tail[5]) << 40U; [[fallthrough]];
        case 5: b |= static_cast<uint64_t>(tail[4]) << 32U; [[fallthrough]];
        case 4: b |= static_cast<uint64_t>(tail[3]) << 24U; [[fallthrough]];
        case 3: b |= static_cast<uint64_t>(tail[2]) << 16U; [[fallthrough]];
        case 2: b |= static_cast<uint64_t>(tail[1]) << 8U;  [[fallthrough]];
        case 1: b |= static_cast<uint64_t>(tail[0]);        break;
        default: break;
    }
    v3 ^= b; sipRound(); sipRound(); v0 ^= b;
    v2 ^= 0xFFULL;
    sipRound(); sipRound(); sipRound(); sipRound();
    return v0 ^ v1 ^ v2 ^ v3;
}

BOOST_STDLIB_API int32_t boost_crypto_blake2s_hex(const uint8_t* data, size_t len, char out_hex[65]) {
    try {
        if (out_hex == nullptr || (len > 0U && data == nullptr)) return -1;
        uint8_t dig[32];
        ExtBlake2s256(data, len, dig);
        BytesToHexExt(dig, 32U, out_hex);
        return 0;
    } catch (...) { return -99; }
}

BOOST_STDLIB_API int32_t boost_crypto_hkdf_sha256(
    const uint8_t* ikm, size_t ikm_len, const uint8_t* salt, size_t salt_len,
    const uint8_t* info, size_t info_len, uint8_t* out_okm, size_t okm_len
) {
    try {
        if (out_okm == nullptr || okm_len == 0U || okm_len > 255U * 32U || (ikm_len > 0U && ikm == nullptr)) return -1;
        uint8_t zeroSalt[32]{};
        const uint8_t* sPtr = (salt != nullptr && salt_len > 0U) ? salt : zeroSalt;
        const size_t sLen = (salt != nullptr && salt_len > 0U) ? salt_len : 32U;
        uint8_t prk[32];
        ExtHmacSha256Raw(sPtr, sLen, ikm, ikm_len, prk);

        uint8_t t[32]{};
        size_t tLen = 0U;
        size_t written = 0U;
        uint8_t ctr = 1U;
        std::vector<uint8_t> msg;
        while (written < okm_len) {
            msg.clear();
            msg.insert(msg.end(), t, t + tLen);
            if (info != nullptr && info_len > 0U) msg.insert(msg.end(), info, info + info_len);
            msg.push_back(ctr++);
            ExtHmacSha256Raw(prk, 32U, msg.data(), msg.size(), t);
            tLen = 32U;
            const size_t take = std::min<size_t>(32U, okm_len - written);
            std::memcpy(out_okm + written, t, take);
            written += take;
        }
        SecureZeroMemory(prk, sizeof(prk));
        SecureZeroMemory(t, sizeof(t));
        return 0;
    } catch (...) { return -99; }
}

BOOST_STDLIB_API double boost_crypto_shannon_entropy(const uint8_t* data, size_t len) {
    if (data == nullptr || len == 0U) return 0.0;
    size_t freq[256]{};
    for (size_t i = 0U; i < len; ++i) ++freq[data[i]];
    double h = 0.0;
    const double n = static_cast<double>(len);
    for (size_t c : freq) {
        if (c > 0U) {
            const double p = static_cast<double>(c) / n;
            h -= p * std::log2(p);
        }
    }
    return h;
}

BOOST_STDLIB_API int32_t boost_crypto_password_strength(const char* password) {
    if (password == nullptr || password[0] == '\0') return 0;
    const size_t len = std::strlen(password);
    bool hasLo = false, hasUp = false, hasDig = false, hasSym = false;
    for (size_t i = 0U; i < len; ++i) {
        const unsigned char ch = static_cast<unsigned char>(password[i]);
        if (std::islower(ch)) hasLo = true;
        else if (std::isupper(ch)) hasUp = true;
        else if (std::isdigit(ch)) hasDig = true;
        else hasSym = true;
    }
    int32_t score = 0;
    if (len >= 8U) score += 20;
    if (len >= 12U) score += 20;
    if (len >= 16U) score += 15;
    if (hasLo) score += 10;
    if (hasUp) score += 10;
    if (hasDig) score += 10;
    if (hasSym) score += 15;
    return std::min(100, score);
}

BOOST_STDLIB_API size_t boost_crypto_uuid_v4_secure(char* out_buf, size_t out_cap) {
    try {
        if (out_buf == nullptr || out_cap < 37U) return 0U;
        uint8_t b[16]{};
        if (boost_crypto_random_bytes(b, 16U) != 0) return 0U;
        b[6] = static_cast<uint8_t>((b[6] & 0x0FU) | 0x40U); // UUID v4
        b[8] = static_cast<uint8_t>((b[8] & 0x3FU) | 0x80U); // RFC 4122 variant
        char uuid[37];
        std::snprintf(
            uuid, sizeof(uuid),
            "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
            b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7],
            b[8], b[9], b[10], b[11], b[12], b[13], b[14], b[15]
        );
        return CopyStrOut(uuid, out_buf, out_cap);
    } catch (...) { return 0U; }
}

/* ============================================================================
 * KATEGORİ 6: WIN10 / WIN11 İŞLETİM SİSTEMİ GENİŞLETİLMİŞ API (std_winos) — 30 FONKSİYON
 * ============================================================================ */

BOOST_STDLIB_API uint32_t boost_os_win_build_number(void) { return QueryWinBuildExt(); }
BOOST_STDLIB_API int32_t boost_os_is_windows11(void) { return (QueryWinBuildExt() >= 22000U) ? 1 : 0; }
BOOST_STDLIB_API int32_t boost_os_is_windows10(void) {
    const uint32_t b = QueryWinBuildExt();
    return (b >= 10240U && b < 22000U) ? 1 : 0;
}

BOOST_STDLIB_API int32_t boost_os_monitor_count(void) {
    const int c = GetSystemMetrics(SM_CMONITORS);
    return (c > 0) ? static_cast<int32_t>(c) : 1;
}

BOOST_STDLIB_API int32_t boost_os_primary_dpi(void) {
    HMODULE u32 = GetModuleHandleW(L"user32.dll");
    if (u32 != nullptr) {
        using FnGetDpi = UINT(WINAPI*)(void);
        const auto fn = reinterpret_cast<FnGetDpi>(GetProcAddress(u32, "GetDpiForSystem"));
        if (fn != nullptr) {
            const UINT d = fn();
            if (d > 0U) return static_cast<int32_t>(d);
        }
    }
    return 96;
}

BOOST_STDLIB_API double boost_os_dpi_scale(void) {
    return static_cast<double>(boost_os_primary_dpi()) / 96.0;
}

BOOST_STDLIB_API int32_t boost_os_battery_percent(void) {
    SYSTEM_POWER_STATUS sps{};
    if (GetSystemPowerStatus(&sps) == FALSE) return -1;
    if ((sps.BatteryFlag & 128U) != 0U || sps.BatteryLifePercent == 255U) return -1;
    return static_cast<int32_t>(sps.BatteryLifePercent);
}

BOOST_STDLIB_API int32_t boost_os_is_on_ac_power(void) {
    SYSTEM_POWER_STATUS sps{};
    if (GetSystemPowerStatus(&sps) == FALSE) return 1;
    return (sps.ACLineStatus == 1U) ? 1 : 0;
}

BOOST_STDLIB_API int32_t boost_os_dark_theme_enabled(void) {
    DWORD val = 1U;
    DWORD sz = sizeof(val);
    const LSTATUS st = RegGetValueW(
        HKEY_CURRENT_USER,
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
        L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &val, &sz
    );
    return (st == ERROR_SUCCESS && val == 0U) ? 1 : 0;
}

BOOST_STDLIB_API int32_t boost_os_high_contrast_enabled(void) {
    HIGHCONTRASTW hc{};
    hc.cbSize = static_cast<UINT>(sizeof(hc));
    if (SystemParametersInfoW(SPI_GETHIGHCONTRAST, hc.cbSize, &hc, 0) == FALSE) return 0;
    return ((hc.dwFlags & HCF_HIGHCONTRASTON) != 0U) ? 1 : 0;
}

BOOST_STDLIB_API int32_t boost_os_reduce_motion_enabled(void) {
    BOOL anim = TRUE;
    if (SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &anim, 0) == FALSE) return 0;
    return (anim == FALSE) ? 1 : 0;
}

BOOST_STDLIB_API size_t boost_os_reg_read_hkcu(const char* subkey, const char* value_name, char* out_buf, size_t out_cap) {
    try {
        if (subkey == nullptr || out_buf == nullptr || out_cap == 0U) return 0U;
        out_buf[0] = '\0';
        const std::wstring wSub = Utf8ToWideExt(subkey);
        const std::wstring wVal = (value_name != nullptr && value_name[0] != '\0') ? Utf8ToWideExt(value_name) : std::wstring();
        DWORD bytes = 0U;
        if (RegGetValueW(HKEY_CURRENT_USER, wSub.c_str(), wVal.empty() ? nullptr : wVal.c_str(),
                         RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ, nullptr, nullptr, &bytes) != ERROR_SUCCESS || bytes == 0U) {
            return 0U;
        }
        std::vector<wchar_t> wbuf((bytes / sizeof(wchar_t)) + 2U, L'\0');
        DWORD rb = static_cast<DWORD>(wbuf.size() * sizeof(wchar_t));
        if (RegGetValueW(HKEY_CURRENT_USER, wSub.c_str(), wVal.empty() ? nullptr : wVal.c_str(),
                         RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ, nullptr, wbuf.data(), &rb) != ERROR_SUCCESS) {
            return 0U;
        }
        return CopyStrOut(WideToUtf8Ext(wbuf.data()), out_buf, out_cap);
    } catch (...) { return 0U; }
}

BOOST_STDLIB_API int32_t boost_os_reg_write_hkcu(const char* subkey, const char* value_name, const char* value) {
    try {
        if (subkey == nullptr || subkey[0] == '\0' || value == nullptr) return -1;
        const std::wstring wSub = Utf8ToWideExt(subkey);
        const std::wstring wVal = (value_name != nullptr && value_name[0] != '\0') ? Utf8ToWideExt(value_name) : std::wstring();
        const std::wstring wData = Utf8ToWideExt(value);
        ScopedRegKeyExt key;
        if (RegCreateKeyExW(HKEY_CURRENT_USER, wSub.c_str(), 0, nullptr, REG_OPTION_NON_VOLATILE,
                            KEY_SET_VALUE, nullptr, key.Put(), nullptr) != ERROR_SUCCESS) {
            return -2;
        }
        const DWORD bytes = static_cast<DWORD>((wData.size() + 1U) * sizeof(wchar_t));
        const LSTATUS st = RegSetValueExW(
            key.Get(), wVal.empty() ? nullptr : wVal.c_str(), 0, REG_SZ,
            reinterpret_cast<const BYTE*>(wData.c_str()), bytes
        );
        return (st == ERROR_SUCCESS) ? 0 : -3;
    } catch (...) { return -99; }
}

BOOST_STDLIB_API int32_t boost_os_reg_delete_hkcu_value(const char* subkey, const char* value_name) {
    try {
        if (subkey == nullptr || subkey[0] == '\0' || value_name == nullptr) return -1;
        const std::wstring wSub = Utf8ToWideExt(subkey);
        const std::wstring wVal = Utf8ToWideExt(value_name);
        return (RegDeleteKeyValueW(HKEY_CURRENT_USER, wSub.c_str(), wVal.c_str()) == ERROR_SUCCESS) ? 0 : -2;
    } catch (...) { return -99; }
}

BOOST_STDLIB_API int32_t boost_os_reg_key_exists_hkcu(const char* subkey) {
    try {
        if (subkey == nullptr || subkey[0] == '\0') return 0;
        const std::wstring wSub = Utf8ToWideExt(subkey);
        ScopedRegKeyExt key;
        return (RegOpenKeyExW(HKEY_CURRENT_USER, wSub.c_str(), 0, KEY_QUERY_VALUE, key.Put()) == ERROR_SUCCESS) ? 1 : 0;
    } catch (...) { return 0; }
}

BOOST_STDLIB_API size_t boost_os_locale_name(char* out_buf, size_t out_cap) {
    try {
        wchar_t loc[LOCALE_NAME_MAX_LENGTH]{};
        if (GetUserDefaultLocaleName(loc, LOCALE_NAME_MAX_LENGTH) <= 0) return CopyStrOut("en-US", out_buf, out_cap);
        return CopyStrOut(WideToUtf8Ext(loc), out_buf, out_cap);
    } catch (...) { return 0U; }
}

BOOST_STDLIB_API int32_t boost_os_timezone_offset_min(void) {
    TIME_ZONE_INFORMATION tzi{};
    const DWORD mode = GetTimeZoneInformation(&tzi);
    LONG bias = tzi.Bias;
    if (mode == TIME_ZONE_ID_DAYLIGHT) bias += tzi.DaylightBias;
    else if (mode == TIME_ZONE_ID_STANDARD) bias += tzi.StandardBias;
    return static_cast<int32_t>(-bias);
}

BOOST_STDLIB_API size_t boost_os_windows_dir(char* out_buf, size_t out_cap) {
    try {
        wchar_t buf[MAX_PATH]{};
        if (GetWindowsDirectoryW(buf, MAX_PATH) == 0U) return 0U;
        return CopyStrOut(WideToUtf8Ext(buf), out_buf, out_cap);
    } catch (...) { return 0U; }
}

BOOST_STDLIB_API size_t boost_os_system_dir(char* out_buf, size_t out_cap) {
    try {
        wchar_t buf[MAX_PATH]{};
        if (GetSystemDirectoryW(buf, MAX_PATH) == 0U) return 0U;
        return CopyStrOut(WideToUtf8Ext(buf), out_buf, out_cap);
    } catch (...) { return 0U; }
}

BOOST_STDLIB_API size_t boost_os_appdata_dir(char* out_buf, size_t out_cap) {
    try { return GetKnownFolderUtf8(FOLDERID_RoamingAppData, out_buf, out_cap); } catch (...) { return 0U; }
}

BOOST_STDLIB_API size_t boost_os_local_appdata_dir(char* out_buf, size_t out_cap) {
    try { return GetKnownFolderUtf8(FOLDERID_LocalAppData, out_buf, out_cap); } catch (...) { return 0U; }
}

BOOST_STDLIB_API size_t boost_os_desktop_dir(char* out_buf, size_t out_cap) {
    try { return GetKnownFolderUtf8(FOLDERID_Desktop, out_buf, out_cap); } catch (...) { return 0U; }
}

BOOST_STDLIB_API size_t boost_os_documents_dir(char* out_buf, size_t out_cap) {
    try { return GetKnownFolderUtf8(FOLDERID_Documents, out_buf, out_cap); } catch (...) { return 0U; }
}

BOOST_STDLIB_API uint64_t boost_os_process_memory_kb(void) {
    PROCESS_MEMORY_COUNTERS pmc{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), &pmc, static_cast<DWORD>(sizeof(pmc))) == FALSE) return 0ULL;
    return static_cast<uint64_t>(pmc.WorkingSetSize / 1024U);
}

BOOST_STDLIB_API uint32_t boost_os_process_handle_count(void) {
    DWORD count = 0U;
    if (GetProcessHandleCount(GetCurrentProcess(), &count) == FALSE) return 0U;
    return static_cast<uint32_t>(count);
}

BOOST_STDLIB_API int32_t boost_os_cpu_has_avx2(void) {
    int info[4]{};
    __cpuid(info, 0);
    if (info[0] < 7) return 0;
    __cpuidex(info, 7, 0);
    return ((info[1] & (1 << 5)) != 0) ? 1 : 0;
}

BOOST_STDLIB_API int32_t boost_os_cpu_has_sse42(void) {
    int info[4]{};
    __cpuid(info, 1);
    return ((info[2] & (1 << 20)) != 0) ? 1 : 0;
}

BOOST_STDLIB_API size_t boost_os_cpu_brand(char* out_buf, size_t out_cap) {
    try {
        int info[4]{};
        __cpuid(info, static_cast<int>(0x80000000U));
        if (static_cast<uint32_t>(info[0]) < 0x80000004U) return CopyStrOut("Unknown CPU", out_buf, out_cap);
        char brand[49]{};
        for (int i = 0; i < 3; ++i) {
            __cpuid(info, static_cast<int>(0x80000002U + static_cast<uint32_t>(i)));
            std::memcpy(brand + i * 16, info, 16U);
        }
        std::string s(brand);
        const size_t first = s.find_first_not_of(' ');
        if (first != std::string::npos) s = s.substr(first);
        return CopyStrOut(s, out_buf, out_cap);
    } catch (...) { return 0U; }
}

BOOST_STDLIB_API int32_t boost_os_set_process_dpi_v2(void) {
    HMODULE u32 = GetModuleHandleW(L"user32.dll");
    if (u32 == nullptr) return 0;
    using FnSetCtx = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
    const auto fn = reinterpret_cast<FnSetCtx>(GetProcAddress(u32, "SetProcessDpiAwarenessContext"));
    if (fn == nullptr) return 0;
    const auto pmV2 = reinterpret_cast<DPI_AWARENESS_CONTEXT>(static_cast<intptr_t>(-4));
    return (fn(pmV2) != FALSE || GetLastError() == ERROR_ACCESS_DENIED) ? 1 : 0;
}

BOOST_STDLIB_API uint32_t boost_os_logical_drives_mask(void) {
    return static_cast<uint32_t>(GetLogicalDrives());
}

/* ============================================================================
 * KATEGORİ 7: MATRİS 2x2 / 3x3 / 4x4 LİNEER CEBİR (std_matrix) — 35 FONKSİYON
 * ============================================================================ */

BOOST_STDLIB_API void boost_mat2_identity(double out[4]) {
    if (!out) return;
    out[0] = 1.0; out[1] = 0.0; out[2] = 0.0; out[3] = 1.0;
}
BOOST_STDLIB_API void boost_mat2_add(const double a[4], const double b[4], double out[4]) {
    if (!a || !b || !out) return;
    for (int i = 0; i < 4; ++i) out[i] = a[i] + b[i];
}
BOOST_STDLIB_API void boost_mat2_sub(const double a[4], const double b[4], double out[4]) {
    if (!a || !b || !out) return;
    for (int i = 0; i < 4; ++i) out[i] = a[i] - b[i];
}
BOOST_STDLIB_API void boost_mat2_mul(const double a[4], const double b[4], double out[4]) {
    if (!a || !b || !out) return;
    double r[4] = {
        a[0] * b[0] + a[1] * b[2], a[0] * b[1] + a[1] * b[3],
        a[2] * b[0] + a[3] * b[2], a[2] * b[1] + a[3] * b[3]
    };
    std::memcpy(out, r, sizeof(r));
}
BOOST_STDLIB_API void boost_mat2_scale(const double a[4], double s, double out[4]) {
    if (!a || !out) return;
    for (int i = 0; i < 4; ++i) out[i] = a[i] * s;
}
BOOST_STDLIB_API void boost_mat2_transpose(const double a[4], double out[4]) {
    if (!a || !out) return;
    double r[4] = { a[0], a[2], a[1], a[3] };
    std::memcpy(out, r, sizeof(r));
}
BOOST_STDLIB_API double boost_mat2_det(const double a[4]) {
    if (!a) return 0.0;
    return a[0] * a[3] - a[1] * a[2];
}
BOOST_STDLIB_API double boost_mat2_trace(const double a[4]) {
    if (!a) return 0.0;
    return a[0] + a[3];
}
BOOST_STDLIB_API int32_t boost_mat2_inverse(const double a[4], double out[4]) {
    if (!a || !out) return 0;
    const double d = boost_mat2_det(a);
    if (std::abs(d) < 1e-12) return 0;
    const double inv = 1.0 / d;
    double r[4] = { a[3] * inv, -a[1] * inv, -a[2] * inv, a[0] * inv };
    std::memcpy(out, r, sizeof(r));
    return 1;
}
BOOST_STDLIB_API void boost_mat2_rot(double rad, double out[4]) {
    if (!out) return;
    const double c = std::cos(rad), s = std::sin(rad);
    out[0] = c; out[1] = -s; out[2] = s; out[3] = c;
}
BOOST_STDLIB_API void boost_mat2_mul_vec2(const double m[4], double x, double y, double* out_x, double* out_y) {
    if (!m) return;
    const double rx = m[0] * x + m[1] * y;
    const double ry = m[2] * x + m[3] * y;
    if (out_x) *out_x = rx;
    if (out_y) *out_y = ry;
}

BOOST_STDLIB_API void boost_mat3_identity(double out[9]) {
    if (!out) return;
    std::memset(out, 0, sizeof(double) * 9U);
    out[0] = 1.0; out[4] = 1.0; out[8] = 1.0;
}
BOOST_STDLIB_API void boost_mat3_add(const double a[9], const double b[9], double out[9]) {
    if (!a || !b || !out) return;
    for (int i = 0; i < 9; ++i) out[i] = a[i] + b[i];
}
BOOST_STDLIB_API void boost_mat3_sub(const double a[9], const double b[9], double out[9]) {
    if (!a || !b || !out) return;
    for (int i = 0; i < 9; ++i) out[i] = a[i] - b[i];
}
BOOST_STDLIB_API void boost_mat3_mul(const double a[9], const double b[9], double out[9]) {
    if (!a || !b || !out) return;
    double r[9]{};
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) {
            r[i * 3 + j] = a[i * 3 + 0] * b[0 * 3 + j] + a[i * 3 + 1] * b[1 * 3 + j] + a[i * 3 + 2] * b[2 * 3 + j];
        }
    }
    std::memcpy(out, r, sizeof(r));
}
BOOST_STDLIB_API void boost_mat3_scale(const double a[9], double s, double out[9]) {
    if (!a || !out) return;
    for (int i = 0; i < 9; ++i) out[i] = a[i] * s;
}
BOOST_STDLIB_API void boost_mat3_transpose(const double a[9], double out[9]) {
    if (!a || !out) return;
    double r[9];
    for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) r[j * 3 + i] = a[i * 3 + j];
    std::memcpy(out, r, sizeof(r));
}
BOOST_STDLIB_API double boost_mat3_det(const double a[9]) {
    if (!a) return 0.0;
    return a[0] * (a[4] * a[8] - a[5] * a[7]) -
           a[1] * (a[3] * a[8] - a[5] * a[6]) +
           a[2] * (a[3] * a[7] - a[4] * a[6]);
}
BOOST_STDLIB_API double boost_mat3_trace(const double a[9]) {
    if (!a) return 0.0;
    return a[0] + a[4] + a[8];
}
BOOST_STDLIB_API int32_t boost_mat3_inverse(const double a[9], double out[9]) {
    if (!a || !out) return 0;
    const double d = boost_mat3_det(a);
    if (std::abs(d) < 1e-12) return 0;
    const double inv = 1.0 / d;
    double r[9] = {
        (a[4] * a[8] - a[5] * a[7]) * inv, (a[2] * a[7] - a[1] * a[8]) * inv, (a[1] * a[5] - a[2] * a[4]) * inv,
        (a[5] * a[6] - a[3] * a[8]) * inv, (a[0] * a[8] - a[2] * a[6]) * inv, (a[2] * a[3] - a[0] * a[5]) * inv,
        (a[3] * a[7] - a[4] * a[6]) * inv, (a[1] * a[6] - a[0] * a[7]) * inv, (a[0] * a[4] - a[1] * a[3]) * inv
    };
    std::memcpy(out, r, sizeof(r));
    return 1;
}
BOOST_STDLIB_API void boost_mat3_rot_z(double rad, double out[9]) {
    if (!out) return;
    boost_mat3_identity(out);
    const double c = std::cos(rad), s = std::sin(rad);
    out[0] = c; out[1] = -s; out[3] = s; out[4] = c;
}
BOOST_STDLIB_API void boost_mat3_mul_vec3(
    const double m[9], double x, double y, double z, double* out_x, double* out_y, double* out_z
) {
    if (!m) return;
    const double rx = m[0] * x + m[1] * y + m[2] * z;
    const double ry = m[3] * x + m[4] * y + m[5] * z;
    const double rz = m[6] * x + m[7] * y + m[8] * z;
    if (out_x) *out_x = rx;
    if (out_y) *out_y = ry;
    if (out_z) *out_z = rz;
}

BOOST_STDLIB_API void boost_mat4_identity(double out[16]) {
    if (!out) return;
    std::memset(out, 0, sizeof(double) * 16U);
    out[0] = 1.0; out[5] = 1.0; out[10] = 1.0; out[15] = 1.0;
}
BOOST_STDLIB_API void boost_mat4_add(const double a[16], const double b[16], double out[16]) {
    if (!a || !b || !out) return;
    for (int i = 0; i < 16; ++i) out[i] = a[i] + b[i];
}
BOOST_STDLIB_API void boost_mat4_sub(const double a[16], const double b[16], double out[16]) {
    if (!a || !b || !out) return;
    for (int i = 0; i < 16; ++i) out[i] = a[i] - b[i];
}
BOOST_STDLIB_API void boost_mat4_mul(const double a[16], const double b[16], double out[16]) {
    if (!a || !b || !out) return;
    double r[16]{};
    for (int i = 0; i < 4; ++i) {
        for (int j = 0; j < 4; ++j) {
            double s = 0.0;
            for (int k = 0; k < 4; ++k) s += a[i * 4 + k] * b[k * 4 + j];
            r[i * 4 + j] = s;
        }
    }
    std::memcpy(out, r, sizeof(r));
}
BOOST_STDLIB_API void boost_mat4_transpose(const double a[16], double out[16]) {
    if (!a || !out) return;
    double r[16];
    for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j) r[j * 4 + i] = a[i * 4 + j];
    std::memcpy(out, r, sizeof(r));
}
BOOST_STDLIB_API double boost_mat4_det(const double a[16]) {
    if (!a) return 0.0;
    double m[16];
    std::memcpy(m, a, sizeof(m));
    double det = 1.0;
    for (int i = 0; i < 4; ++i) {
        int pivot = i;
        for (int r = i + 1; r < 4; ++r) {
            if (std::abs(m[r * 4 + i]) > std::abs(m[pivot * 4 + i])) pivot = r;
        }
        if (std::abs(m[pivot * 4 + i]) < 1e-12) return 0.0;
        if (pivot != i) {
            for (int c = 0; c < 4; ++c) std::swap(m[i * 4 + c], m[pivot * 4 + c]);
            det = -det;
        }
        det *= m[i * 4 + i];
        for (int r = i + 1; r < 4; ++r) {
            const double factor = m[r * 4 + i] / m[i * 4 + i];
            for (int c = i + 1; c < 4; ++c) m[r * 4 + c] -= factor * m[i * 4 + c];
        }
    }
    return det;
}
BOOST_STDLIB_API double boost_mat4_trace(const double a[16]) {
    if (!a) return 0.0;
    return a[0] + a[5] + a[10] + a[15];
}
BOOST_STDLIB_API int32_t boost_mat4_inverse(const double a[16], double out[16]) {
    if (!a || !out) return 0;
    double aug[4][8]{};
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) aug[r][c] = a[r * 4 + c];
        aug[r][4 + r] = 1.0;
    }
    for (int i = 0; i < 4; ++i) {
        int pivot = i;
        for (int r = i + 1; r < 4; ++r) {
            if (std::abs(aug[r][i]) > std::abs(aug[pivot][i])) pivot = r;
        }
        if (std::abs(aug[pivot][i]) < 1e-12) return 0;
        if (pivot != i) {
            for (int c = 0; c < 8; ++c) std::swap(aug[i][c], aug[pivot][c]);
        }
        const double diag = aug[i][i];
        for (int c = 0; c < 8; ++c) aug[i][c] /= diag;
        for (int r = 0; r < 4; ++r) {
            if (r == i) continue;
            const double f = aug[r][i];
            for (int c = 0; c < 8; ++c) aug[r][c] -= f * aug[i][c];
        }
    }
    for (int r = 0; r < 4; ++r) for (int c = 0; c < 4; ++c) out[r * 4 + c] = aug[r][4 + c];
    return 1;
}
BOOST_STDLIB_API void boost_mat4_translate(double tx, double ty, double tz, double out[16]) {
    if (!out) return;
    boost_mat4_identity(out);
    out[3] = tx; out[7] = ty; out[11] = tz;
}
BOOST_STDLIB_API void boost_mat4_scale_xyz(double sx, double sy, double sz, double out[16]) {
    if (!out) return;
    boost_mat4_identity(out);
    out[0] = sx; out[5] = sy; out[10] = sz;
}
BOOST_STDLIB_API void boost_mat4_rot_x(double rad, double out[16]) {
    if (!out) return;
    boost_mat4_identity(out);
    const double c = std::cos(rad), s = std::sin(rad);
    out[5] = c; out[6] = -s; out[9] = s; out[10] = c;
}
BOOST_STDLIB_API void boost_mat4_rot_y(double rad, double out[16]) {
    if (!out) return;
    boost_mat4_identity(out);
    const double c = std::cos(rad), s = std::sin(rad);
    out[0] = c; out[2] = s; out[8] = -s; out[10] = c;
}
BOOST_STDLIB_API void boost_mat4_perspective(double fov_y_rad, double aspect, double near_z, double far_z, double out[16]) {
    if (!out) return;
    std::memset(out, 0, sizeof(double) * 16U);
    const double t = std::tan(fov_y_rad * 0.5);
    if (std::abs(t) < 1e-12 || std::abs(aspect) < 1e-12 || std::abs(far_z - near_z) < 1e-12) {
        boost_mat4_identity(out);
        return;
    }
    const double f = 1.0 / t;
    out[0] = f / aspect;
    out[5] = f;
    out[10] = (far_z + near_z) / (near_z - far_z);
    out[11] = (2.0 * far_z * near_z) / (near_z - far_z);
    out[14] = -1.0;
}

/* ============================================================================
 * KATEGORİ 8: SİNYAL İŞLEME VE DSP (std_dsp) — 30 FONKSİYON
 * ============================================================================ */

BOOST_STDLIB_API double boost_dsp_sine(double phase_rad) { return std::sin(phase_rad); }
BOOST_STDLIB_API double boost_dsp_square(double phase_rad) { return (std::sin(phase_rad) >= 0.0) ? 1.0 : -1.0; }
BOOST_STDLIB_API double boost_dsp_triangle(double phase_rad) { return (2.0 / kPi) * std::asin(std::sin(phase_rad)); }
BOOST_STDLIB_API double boost_dsp_sawtooth(double phase_rad) {
    double p = std::fmod(phase_rad / kTwoPi, 1.0);
    if (p < 0.0) p += 1.0;
    return 2.0 * p - 1.0;
}
BOOST_STDLIB_API double boost_dsp_db_to_linear(double db) { return std::pow(10.0, db / 20.0); }
BOOST_STDLIB_API double boost_dsp_linear_to_db(double amp) {
    const double a = std::abs(amp);
    return (a <= 1e-15) ? -300.0 : (20.0 * std::log10(a));
}
BOOST_STDLIB_API double boost_dsp_rms(const double* samples, size_t count) {
    if (!samples || count == 0U) return 0.0;
    double acc = 0.0;
    for (size_t i = 0U; i < count; ++i) acc += samples[i] * samples[i];
    return std::sqrt(acc / static_cast<double>(count));
}
BOOST_STDLIB_API double boost_dsp_peak(const double* samples, size_t count) {
    if (!samples || count == 0U) return 0.0;
    double pk = 0.0;
    for (size_t i = 0U; i < count; ++i) pk = std::max(pk, std::abs(samples[i]));
    return pk;
}
BOOST_STDLIB_API double boost_dsp_energy(const double* samples, size_t count) {
    if (!samples || count == 0U) return 0.0;
    double e = 0.0;
    for (size_t i = 0U; i < count; ++i) e += samples[i] * samples[i];
    return e;
}
BOOST_STDLIB_API double boost_dsp_dc_offset(const double* samples, size_t count) {
    if (!samples || count == 0U) return 0.0;
    double s = 0.0;
    for (size_t i = 0U; i < count; ++i) s += samples[i];
    return s / static_cast<double>(count);
}
BOOST_STDLIB_API void boost_dsp_remove_dc(double* samples, size_t count) {
    if (!samples || count == 0U) return;
    const double dc = boost_dsp_dc_offset(samples, count);
    for (size_t i = 0U; i < count; ++i) samples[i] -= dc;
}
BOOST_STDLIB_API void boost_dsp_normalize(double* samples, size_t count, double target_peak) {
    if (!samples || count == 0U) return;
    const double pk = boost_dsp_peak(samples, count);
    if (pk <= 1e-15) return;
    const double scale = target_peak / pk;
    for (size_t i = 0U; i < count; ++i) samples[i] *= scale;
}
BOOST_STDLIB_API void boost_dsp_apply_gain(double* samples, size_t count, double gain) {
    if (!samples) return;
    for (size_t i = 0U; i < count; ++i) samples[i] *= gain;
}
BOOST_STDLIB_API void boost_dsp_clip(double* samples, size_t count, double min_val, double max_val) {
    if (!samples) return;
    for (size_t i = 0U; i < count; ++i) samples[i] = std::clamp(samples[i], min_val, max_val);
}
BOOST_STDLIB_API double boost_dsp_soft_clip_tanh(double x) { return std::tanh(x); }
BOOST_STDLIB_API double boost_dsp_zero_crossing_rate(const double* samples, size_t count) {
    if (!samples || count < 2U) return 0.0;
    size_t crossings = 0U;
    for (size_t i = 1U; i < count; ++i) {
        if ((samples[i - 1U] >= 0.0 && samples[i] < 0.0) || (samples[i - 1U] < 0.0 && samples[i] >= 0.0)) ++crossings;
    }
    return static_cast<double>(crossings) / static_cast<double>(count - 1U);
}
BOOST_STDLIB_API double boost_dsp_window_hann(size_t index, size_t size) {
    if (size <= 1U || index >= size) return 1.0;
    return 0.5 * (1.0 - std::cos(kTwoPi * static_cast<double>(index) / static_cast<double>(size - 1U)));
}
BOOST_STDLIB_API double boost_dsp_window_hamming(size_t index, size_t size) {
    if (size <= 1U || index >= size) return 1.0;
    return 0.54 - 0.46 * std::cos(kTwoPi * static_cast<double>(index) / static_cast<double>(size - 1U));
}
BOOST_STDLIB_API double boost_dsp_window_blackman(size_t index, size_t size) {
    if (size <= 1U || index >= size) return 1.0;
    const double r = static_cast<double>(index) / static_cast<double>(size - 1U);
    return 0.42 - 0.5 * std::cos(kTwoPi * r) + 0.08 * std::cos(2.0 * kTwoPi * r);
}
BOOST_STDLIB_API void boost_dsp_apply_hann(double* samples, size_t count) {
    if (!samples || count == 0U) return;
    for (size_t i = 0U; i < count; ++i) samples[i] *= boost_dsp_window_hann(i, count);
}
BOOST_STDLIB_API void boost_dsp_lowpass_1p(
    const double* in_buf, double* out_buf, size_t count, double cutoff_hz, double sample_rate
) {
    if (!in_buf || !out_buf || count == 0U || sample_rate <= 0.0) return;
    const double rc = 1.0 / (kTwoPi * std::max(cutoff_hz, 1e-6));
    const double dt = 1.0 / sample_rate;
    const double alpha = dt / (rc + dt);
    out_buf[0] = in_buf[0];
    for (size_t i = 1U; i < count; ++i) out_buf[i] = out_buf[i - 1U] + alpha * (in_buf[i] - out_buf[i - 1U]);
}
BOOST_STDLIB_API void boost_dsp_highpass_1p(
    const double* in_buf, double* out_buf, size_t count, double cutoff_hz, double sample_rate
) {
    if (!in_buf || !out_buf || count == 0U || sample_rate <= 0.0) return;
    const double rc = 1.0 / (kTwoPi * std::max(cutoff_hz, 1e-6));
    const double dt = 1.0 / sample_rate;
    const double alpha = rc / (rc + dt);
    out_buf[0] = in_buf[0];
    for (size_t i = 1U; i < count; ++i) out_buf[i] = alpha * (out_buf[i - 1U] + in_buf[i] - in_buf[i - 1U]);
}
BOOST_STDLIB_API void boost_dsp_moving_avg(const double* in_buf, double* out_buf, size_t count, size_t window_size) {
    if (!in_buf || !out_buf || count == 0U) return;
    const size_t w = std::max<size_t>(1U, window_size);
    double sum = 0.0;
    for (size_t i = 0U; i < count; ++i) {
        sum += in_buf[i];
        if (i >= w) sum -= in_buf[i - w];
        const size_t denom = (i + 1U < w) ? (i + 1U) : w;
        out_buf[i] = sum / static_cast<double>(denom);
    }
}
BOOST_STDLIB_API void boost_dsp_convolve(
    const double* sig, size_t sig_len, const double* kernel, size_t kernel_len, double* out_buf, size_t out_cap
) {
    if (!sig || !kernel || !out_buf || sig_len == 0U || kernel_len == 0U || out_cap == 0U) return;
    const size_t outLen = std::min(out_cap, sig_len + kernel_len - 1U);
    for (size_t n = 0U; n < outLen; ++n) {
        double acc = 0.0;
        const size_t kMin = (n >= kernel_len - 1U) ? (n - (kernel_len - 1U)) : 0U;
        const size_t kMax = std::min(n, sig_len - 1U);
        for (size_t k = kMin; k <= kMax; ++k) acc += sig[k] * kernel[n - k];
        out_buf[n] = acc;
    }
}
BOOST_STDLIB_API double boost_dsp_dot(const double* a, const double* b, size_t count) {
    if (!a || !b || count == 0U) return 0.0;
    double acc = 0.0;
    for (size_t i = 0U; i < count; ++i) acc += a[i] * b[i];
    return acc;
}
BOOST_STDLIB_API double boost_dsp_autocorr_lag(const double* samples, size_t count, size_t lag) {
    if (!samples || count == 0U || lag >= count) return 0.0;
    double acc = 0.0;
    for (size_t i = 0U; i + lag < count; ++i) acc += samples[i] * samples[i + lag];
    return acc / static_cast<double>(count - lag);
}
BOOST_STDLIB_API void boost_dsp_dft_mag(const double* samples, size_t count, double* out_mags, size_t out_bins) {
    if (!samples || !out_mags || count == 0U || out_bins == 0U) return;
    const double invN = kTwoPi / static_cast<double>(count);
    for (size_t k = 0U; k < out_bins; ++k) {
        double re = 0.0, im = 0.0;
        for (size_t n = 0U; n < count; ++n) {
            const double ang = invN * static_cast<double>(k * n);
            re += samples[n] * std::cos(ang);
            im -= samples[n] * std::sin(ang);
        }
        out_mags[k] = std::hypot(re, im);
    }
}
BOOST_STDLIB_API double boost_dsp_dominant_freq(const double* samples, size_t count, double sample_rate) {
    try {
        if (!samples || count < 2U || sample_rate <= 0.0) return 0.0;
        const size_t bins = count / 2U + 1U;
        std::vector<double> mags(bins, 0.0);
        boost_dsp_dft_mag(samples, count, mags.data(), bins);
        size_t bestBin = 1U;
        double bestMag = -1.0;
        for (size_t k = 1U; k < bins; ++k) {
            if (mags[k] > bestMag) { bestMag = mags[k]; bestBin = k; }
        }
        return static_cast<double>(bestBin) * sample_rate / static_cast<double>(count);
    } catch (...) { return 0.0; }
}
BOOST_STDLIB_API void boost_dsp_mix(const double* a, const double* b, double* out_buf, size_t count, double mix_b) {
    if (!a || !b || !out_buf) return;
    const double m = std::clamp(mix_b, 0.0, 1.0);
    const double ia = 1.0 - m;
    for (size_t i = 0U; i < count; ++i) out_buf[i] = a[i] * ia + b[i] * m;
}
BOOST_STDLIB_API void boost_dsp_fade_in_out(
    double* samples, size_t count, size_t fade_in_samples, size_t fade_out_samples
) {
    if (!samples || count == 0U) return;
    const size_t fin = std::min(fade_in_samples, count);
    for (size_t i = 0U; i < fin; ++i) samples[i] *= static_cast<double>(i) / static_cast<double>(fin);
    const size_t fout = std::min(fade_out_samples, count);
    for (size_t i = 0U; i < fout; ++i) {
        const size_t idx = count - 1U - i;
        samples[idx] *= static_cast<double>(i) / static_cast<double>(fout);
    }
}

/* ============================================================================
 * KATEGORİ 9: GELİŞMİŞ METİN VE DESEN İŞLEME (std_text) — 30 FONKSİYON
 * ============================================================================ */

BOOST_EXTERN_C_END

namespace {

bool GlobMatchImpl(const char* pat, const char* txt, bool ignoreCase) noexcept {
    if (!pat || !txt) return false;
    const char* starPat = nullptr;
    const char* starTxt = nullptr;
    auto eqChar = [&](char a, char b) noexcept -> bool {
        if (ignoreCase) {
            return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
        }
        return a == b;
    };
    while (*txt != '\0') {
        if (*pat == '*') {
            starPat = pat++;
            starTxt = txt;
        } else if (*pat == '?' || eqChar(*pat, *txt)) {
            ++pat;
            ++txt;
        } else if (starPat != nullptr) {
            pat = starPat + 1;
            txt = ++starTxt;
        } else {
            return false;
        }
    }
    while (*pat == '*') ++pat;
    return *pat == '\0';
}

std::vector<std::string> SplitWordsForCase(const char* src) {
    std::vector<std::string> words;
    if (!src) return words;
    std::string cur;
    const size_t n = std::strlen(src);
    for (size_t i = 0U; i < n; ++i) {
        const unsigned char c = static_cast<unsigned char>(src[i]);
        if (std::isalnum(c)) {
            if (!cur.empty() && std::isupper(c) && std::islower(static_cast<unsigned char>(cur.back()))) {
                words.push_back(cur);
                cur.clear();
            }
            cur.push_back(static_cast<char>(std::tolower(c)));
        } else if (!cur.empty()) {
            words.push_back(cur);
            cur.clear();
        }
    }
    if (!cur.empty()) words.push_back(cur);
    return words;
}

bool ParseSemverParts(const char* s, int64_t& maj, int64_t& min, int64_t& pat) noexcept {
    if (!s || s[0] == '\0') return false;
    const char* p = (*s == 'v' || *s == 'V') ? (s + 1) : s;
    auto readNum = [&](int64_t& out) noexcept -> bool {
        if (!std::isdigit(static_cast<unsigned char>(*p))) return false;
        int64_t v = 0;
        while (std::isdigit(static_cast<unsigned char>(*p))) {
            v = v * 10 + (*p - '0');
            ++p;
        }
        out = v;
        return true;
    };
    if (!readNum(maj) || *p != '.') return false;
    ++p;
    if (!readNum(min) || *p != '.') return false;
    ++p;
    if (!readNum(pat)) return false;
    return (*p == '\0' || *p == '-' || *p == '+');
}

} // namespace

BOOST_EXTERN_C_BEGIN

BOOST_STDLIB_API int32_t boost_text_glob_match(const char* pattern, const char* text) {
    return GlobMatchImpl(pattern, text, false) ? 1 : 0;
}

BOOST_STDLIB_API int32_t boost_text_glob_imatch(const char* pattern, const char* text) {
    return GlobMatchImpl(pattern, text, true) ? 1 : 0;
}

BOOST_STDLIB_API size_t boost_text_slugify(const char* src, char* out_buf, size_t out_cap) {
    try {
        if (!src) return CopyStrOut("", out_buf, out_cap);
        std::string res;
        bool prevDash = true;
        for (const char* p = src; *p != '\0'; ++p) {
            const unsigned char c = static_cast<unsigned char>(*p);
            if (std::isalnum(c)) {
                res.push_back(static_cast<char>(std::tolower(c)));
                prevDash = false;
            } else if (!prevDash) {
                res.push_back('-');
                prevDash = true;
            }
        }
        while (!res.empty() && res.back() == '-') res.pop_back();
        return CopyStrOut(res, out_buf, out_cap);
    } catch (...) { return 0U; }
}

BOOST_STDLIB_API size_t boost_text_snake_case(const char* src, char* out_buf, size_t out_cap) {
    try {
        const auto words = SplitWordsForCase(src);
        std::string res;
        for (size_t i = 0U; i < words.size(); ++i) {
            if (i > 0U) res.push_back('_');
            res += words[i];
        }
        return CopyStrOut(res, out_buf, out_cap);
    } catch (...) { return 0U; }
}

BOOST_STDLIB_API size_t boost_text_camel_case(const char* src, char* out_buf, size_t out_cap) {
    try {
        const auto words = SplitWordsForCase(src);
        std::string res;
        for (size_t i = 0U; i < words.size(); ++i) {
            std::string w = words[i];
            if (i > 0U && !w.empty()) w[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(w[0])));
            res += w;
        }
        return CopyStrOut(res, out_buf, out_cap);
    } catch (...) { return 0U; }
}

BOOST_STDLIB_API size_t boost_text_pascal_case(const char* src, char* out_buf, size_t out_cap) {
    try {
        const auto words = SplitWordsForCase(src);
        std::string res;
        for (std::string w : words) {
            if (!w.empty()) w[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(w[0])));
            res += w;
        }
        return CopyStrOut(res, out_buf, out_cap);
    } catch (...) { return 0U; }
}

BOOST_STDLIB_API size_t boost_text_kebab_case(const char* src, char* out_buf, size_t out_cap) {
    try {
        const auto words = SplitWordsForCase(src);
        std::string res;
        for (size_t i = 0U; i < words.size(); ++i) {
            if (i > 0U) res.push_back('-');
            res += words[i];
        }
        return CopyStrOut(res, out_buf, out_cap);
    } catch (...) { return 0U; }
}

BOOST_STDLIB_API size_t boost_text_truncate_ellipsis(const char* src, size_t max_len, char* out_buf, size_t out_cap) {
    try {
        if (!src) return CopyStrOut("", out_buf, out_cap);
        const std::string s(src);
        if (s.size() <= max_len) return CopyStrOut(s, out_buf, out_cap);
        if (max_len <= 3U) return CopyStrOut(s.substr(0U, max_len), out_buf, out_cap);
        return CopyStrOut(s.substr(0U, max_len - 3U) + "...", out_buf, out_cap);
    } catch (...) { return 0U; }
}

BOOST_STDLIB_API size_t boost_text_wrap_lines(const char* src, size_t width, char* out_buf, size_t out_cap) {
    try {
        if (!src || width == 0U) return CopyStrOut(src ? src : "", out_buf, out_cap);
        std::istringstream iss(src);
        std::string word, out, line;
        while (iss >> word) {
            if (line.empty()) {
                line = word;
            } else if (line.size() + 1U + word.size() <= width) {
                line += ' ';
                line += word;
            } else {
                if (!out.empty()) out += '\n';
                out += line;
                line = word;
            }
        }
        if (!line.empty()) {
            if (!out.empty()) out += '\n';
            out += line;
        }
        return CopyStrOut(out, out_buf, out_cap);
    } catch (...) { return 0U; }
}

BOOST_STDLIB_API size_t boost_text_indent_lines(const char* src, size_t spaces, char* out_buf, size_t out_cap) {
    try {
        if (!src) return CopyStrOut("", out_buf, out_cap);
        const std::string pad(spaces, ' ');
        std::string res;
        bool lineStart = true;
        for (const char* p = src; *p != '\0'; ++p) {
            if (lineStart && *p != '\n' && *p != '\r') {
                res += pad;
                lineStart = false;
            }
            res.push_back(*p);
            if (*p == '\n') lineStart = true;
        }
        return CopyStrOut(res, out_buf, out_cap);
    } catch (...) { return 0U; }
}

BOOST_STDLIB_API size_t boost_text_dedent_lines(const char* src, char* out_buf, size_t out_cap) {
    try {
        if (!src) return CopyStrOut("", out_buf, out_cap);
        std::vector<std::string> lines;
        std::istringstream iss(src);
        std::string line;
        size_t minIndent = std::numeric_limits<size_t>::max();
        while (std::getline(iss, line)) {
            lines.push_back(line);
            size_t sp = 0U;
            while (sp < line.size() && (line[sp] == ' ' || line[sp] == '\t')) ++sp;
            if (sp < line.size()) minIndent = std::min(minIndent, sp);
        }
        if (minIndent == std::numeric_limits<size_t>::max()) minIndent = 0U;
        std::string out;
        for (size_t i = 0U; i < lines.size(); ++i) {
            if (i > 0U) out.push_back('\n');
            if (lines[i].size() > minIndent) out += lines[i].substr(minIndent);
        }
        return CopyStrOut(out, out_buf, out_cap);
    } catch (...) { return 0U; }
}

BOOST_STDLIB_API size_t boost_text_normalize_newlines(const char* src, char* out_buf, size_t out_cap) {
    try {
        if (!src) return CopyStrOut("", out_buf, out_cap);
        std::string out;
        for (size_t i = 0U; src[i] != '\0'; ++i) {
            if (src[i] == '\r') {
                if (src[i + 1U] == '\n') ++i;
                out.push_back('\n');
            } else {
                out.push_back(src[i]);
            }
        }
        return CopyStrOut(out, out_buf, out_cap);
    } catch (...) { return 0U; }
}

BOOST_STDLIB_API size_t boost_text_strip_ansi(const char* src, char* out_buf, size_t out_cap) {
    try {
        if (!src) return CopyStrOut("", out_buf, out_cap);
        std::string out;
        for (size_t i = 0U; src[i] != '\0'; ++i) {
            if (src[i] == '\x1b' && src[i + 1U] == '[') {
                i += 2U;
                while (src[i] != '\0' && !(src[i] >= '@' && src[i] <= '~')) ++i;
                if (src[i] == '\0') break;
            } else {
                out.push_back(src[i]);
            }
        }
        return CopyStrOut(out, out_buf, out_cap);
    } catch (...) { return 0U; }
}

BOOST_STDLIB_API size_t boost_text_html_escape(const char* src, char* out_buf, size_t out_cap) {
    try {
        if (!src) return CopyStrOut("", out_buf, out_cap);
        std::string out;
        for (const char* p = src; *p != '\0'; ++p) {
            switch (*p) {
                case '&': out += "&amp;"; break;
                case '<': out += "&lt;"; break;
                case '>': out += "&gt;"; break;
                case '"': out += "&quot;"; break;
                case '\'': out += "&#39;"; break;
                default: out.push_back(*p); break;
            }
        }
        return CopyStrOut(out, out_buf, out_cap);
    } catch (...) { return 0U; }
}

BOOST_STDLIB_API size_t boost_text_html_unescape(const char* src, char* out_buf, size_t out_cap) {
    try {
        if (!src) return CopyStrOut("", out_buf, out_cap);
        std::string s(src), out;
        for (size_t i = 0U; i < s.size(); ++i) {
            if (s.compare(i, 5U, "&amp;") == 0) { out.push_back('&'); i += 4U; }
            else if (s.compare(i, 4U, "&lt;") == 0) { out.push_back('<'); i += 3U; }
            else if (s.compare(i, 4U, "&gt;") == 0) { out.push_back('>'); i += 3U; }
            else if (s.compare(i, 6U, "&quot;") == 0) { out.push_back('"'); i += 5U; }
            else if (s.compare(i, 5U, "&#39;") == 0) { out.push_back('\''); i += 4U; }
            else { out.push_back(s[i]); }
        }
        return CopyStrOut(out, out_buf, out_cap);
    } catch (...) { return 0U; }
}

BOOST_STDLIB_API int32_t boost_text_is_email_like(const char* s) {
    if (!s) return 0;
    const char* at = std::strchr(s, '@');
    if (!at || at == s || std::strchr(at + 1, '@') != nullptr) return 0;
    const char* dot = std::strchr(at + 1, '.');
    if (!dot || dot == at + 1 || dot[1] == '\0') return 0;
    for (const char* p = s; *p != '\0'; ++p) {
        if (std::isspace(static_cast<unsigned char>(*p))) return 0;
    }
    return 1;
}

BOOST_STDLIB_API int32_t boost_text_is_uuid(const char* s) {
    if (!s || std::strlen(s) != 36U) return 0;
    for (size_t i = 0U; i < 36U; ++i) {
        if (i == 8U || i == 13U || i == 18U || i == 23U) {
            if (s[i] != '-') return 0;
        } else if (!std::isxdigit(static_cast<unsigned char>(s[i]))) {
            return 0;
        }
    }
    return 1;
}

BOOST_STDLIB_API int32_t boost_text_is_hex_string(const char* s) {
    if (!s || s[0] == '\0') return 0;
    const char* p = (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) ? (s + 2) : s;
    if (*p == '\0') return 0;
    for (; *p != '\0'; ++p) {
        if (!std::isxdigit(static_cast<unsigned char>(*p))) return 0;
    }
    return 1;
}

BOOST_STDLIB_API int32_t boost_text_is_identifier(const char* s) {
    if (!s || s[0] == '\0') return 0;
    const unsigned char c0 = static_cast<unsigned char>(s[0]);
    if (!(std::isalpha(c0) || c0 == '_')) return 0;
    for (size_t i = 1U; s[i] != '\0'; ++i) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if (!(std::isalnum(c) || c == '_')) return 0;
    }
    return 1;
}

BOOST_STDLIB_API int32_t boost_text_is_semver(const char* s) {
    int64_t a = 0, b = 0, c = 0;
    return ParseSemverParts(s, a, b, c) ? 1 : 0;
}

BOOST_STDLIB_API int32_t boost_text_compare_semver(const char* a, const char* b) {
    int64_t a1 = 0, a2 = 0, a3 = 0, b1 = 0, b2 = 0, b3 = 0;
    const bool okA = ParseSemverParts(a, a1, a2, a3);
    const bool okB = ParseSemverParts(b, b1, b2, b3);
    if (!okA && !okB) return 0;
    if (!okA) return -1;
    if (!okB) return 1;
    if (a1 != b1) return (a1 < b1) ? -1 : 1;
    if (a2 != b2) return (a2 < b2) ? -1 : 1;
    if (a3 != b3) return (a3 < b3) ? -1 : 1;
    return 0;
}

BOOST_STDLIB_API int32_t boost_text_natural_cmp(const char* a, const char* b) {
    if (!a && !b) return 0;
    if (!a) return -1;
    if (!b) return 1;
    while (*a != '\0' && *b != '\0') {
        if (std::isdigit(static_cast<unsigned char>(*a)) && std::isdigit(static_cast<unsigned char>(*b))) {
            uint64_t na = 0ULL, nb = 0ULL;
            while (std::isdigit(static_cast<unsigned char>(*a))) { na = na * 10ULL + static_cast<uint64_t>(*a - '0'); ++a; }
            while (std::isdigit(static_cast<unsigned char>(*b))) { nb = nb * 10ULL + static_cast<uint64_t>(*b - '0'); ++b; }
            if (na != nb) return (na < nb) ? -1 : 1;
        } else {
            if (*a != *b) return (static_cast<unsigned char>(*a) < static_cast<unsigned char>(*b)) ? -1 : 1;
            ++a; ++b;
        }
    }
    if (*a == '\0' && *b == '\0') return 0;
    return (*a == '\0') ? -1 : 1;
}

BOOST_STDLIB_API double boost_text_jaccard_similarity(const char* a, const char* b) {
    try {
        if (!a || !b) return 0.0;
        const std::string sa(a), sb(b);
        if (sa.empty() && sb.empty()) return 1.0;
        if (sa.size() < 2U || sb.size() < 2U) return (sa == sb) ? 1.0 : 0.0;
        std::set<std::string> setA, setB;
        for (size_t i = 0U; i + 1U < sa.size(); ++i) setA.insert(sa.substr(i, 2U));
        for (size_t i = 0U; i + 1U < sb.size(); ++i) setB.insert(sb.substr(i, 2U));
        size_t inter = 0U;
        for (const auto& bg : setA) if (setB.count(bg) > 0U) ++inter;
        const size_t uni = setA.size() + setB.size() - inter;
        return (uni == 0U) ? 1.0 : (static_cast<double>(inter) / static_cast<double>(uni));
    } catch (...) { return 0.0; }
}

BOOST_STDLIB_API double boost_text_dice_similarity(const char* a, const char* b) {
    try {
        if (!a || !b) return 0.0;
        const std::string sa(a), sb(b);
        if (sa.empty() && sb.empty()) return 1.0;
        if (sa.size() < 2U || sb.size() < 2U) return (sa == sb) ? 1.0 : 0.0;
        std::set<std::string> setA, setB;
        for (size_t i = 0U; i + 1U < sa.size(); ++i) setA.insert(sa.substr(i, 2U));
        for (size_t i = 0U; i + 1U < sb.size(); ++i) setB.insert(sb.substr(i, 2U));
        size_t inter = 0U;
        for (const auto& bg : setA) if (setB.count(bg) > 0U) ++inter;
        return (2.0 * static_cast<double>(inter)) / static_cast<double>(setA.size() + setB.size());
    } catch (...) { return 0.0; }
}

BOOST_STDLIB_API size_t boost_text_hamming_distance(const char* a, const char* b) {
    if (!a || !b) return 0U;
    const size_t la = std::strlen(a), lb = std::strlen(b);
    const size_t m = std::min(la, lb);
    size_t diff = (la > lb) ? (la - lb) : (lb - la);
    for (size_t i = 0U; i < m; ++i) if (a[i] != b[i]) ++diff;
    return diff;
}

BOOST_STDLIB_API size_t boost_text_soundex(const char* word, char out_code[5]) {
    if (!out_code) return 0U;
    std::memcpy(out_code, "0000", 5U);
    if (!word || word[0] == '\0') return 4U;
    static constexpr char kMap[26] = {
        '0','1','2','3','0','1','2','0','0','2','2','4','5',
        '5','0','1','2','6','2','3','0','1','0','2','0','2'
    };
    const unsigned char first = static_cast<unsigned char>(std::toupper(static_cast<unsigned char>(word[0])));
    if (first < 'A' || first > 'Z') return 4U;
    out_code[0] = static_cast<char>(first);
    char prev = kMap[first - 'A'];
    size_t pos = 1U;
    for (size_t i = 1U; word[i] != '\0' && pos < 4U; ++i) {
        const unsigned char c = static_cast<unsigned char>(std::toupper(static_cast<unsigned char>(word[i])));
        if (c < 'A' || c > 'Z') continue;
        const char code = kMap[c - 'A'];
        if (code != '0' && code != prev) out_code[pos++] = code;
        prev = code;
    }
    return 4U;
}

BOOST_STDLIB_API size_t boost_text_extract_between(
    const char* src, const char* left_delim, const char* right_delim, char* out_buf, size_t out_cap
) {
    try {
        if (!src || !left_delim || !right_delim) return CopyStrOut("", out_buf, out_cap);
        const std::string s(src), l(left_delim), r(right_delim);
        const size_t p1 = s.find(l);
        if (p1 == std::string::npos) return CopyStrOut("", out_buf, out_cap);
        const size_t start = p1 + l.size();
        const size_t p2 = s.find(r, start);
        if (p2 == std::string::npos) return CopyStrOut("", out_buf, out_cap);
        return CopyStrOut(s.substr(start, p2 - start), out_buf, out_cap);
    } catch (...) { return 0U; }
}

BOOST_STDLIB_API size_t boost_text_get_token(const char* src, int32_t delim, int32_t index, char* out_buf, size_t out_cap) {
    try {
        if (!src || index < 0) return CopyStrOut("", out_buf, out_cap);
        const char d = static_cast<char>(delim);
        int32_t cur = 0;
        const char* segStart = src;
        for (const char* p = src; ; ++p) {
            if (*p == d || *p == '\0') {
                if (cur == index) return CopyStrOut(std::string(segStart, static_cast<size_t>(p - segStart)), out_buf, out_cap);
                if (*p == '\0') break;
                ++cur;
                segStart = p + 1;
            }
        }
        return CopyStrOut("", out_buf, out_cap);
    } catch (...) { return 0U; }
}

BOOST_STDLIB_API int32_t boost_text_count_tokens(const char* src, int32_t delim) {
    if (!src || src[0] == '\0') return 0;
    const char d = static_cast<char>(delim);
    int32_t count = 1;
    for (const char* p = src; *p != '\0'; ++p) if (*p == d) ++count;
    return count;
}

BOOST_STDLIB_API size_t boost_text_mask_secret(const char* src, size_t visible_tail, char* out_buf, size_t out_cap) {
    try {
        if (!src) return CopyStrOut("", out_buf, out_cap);
        std::string s(src);
        const size_t maskLen = (s.size() > visible_tail) ? (s.size() - visible_tail) : s.size();
        for (size_t i = 0U; i < maskLen; ++i) s[i] = '*';
        return CopyStrOut(s, out_buf, out_cap);
    } catch (...) { return 0U; }
}

/* ============================================================================
 * KATEGORİ 10: AĞ VE URL YARDIMCILARI (std_neturl) — 25 FONKSİYON
 * ============================================================================ */

BOOST_EXTERN_C_END

namespace {

bool ParseIpv4Strict(const char* ip, uint32_t& outBe) noexcept {
    if (!ip || ip[0] == '\0') return false;
    uint32_t parts[4]{};
    const char* p = ip;
    for (int i = 0; i < 4; ++i) {
        if (!std::isdigit(static_cast<unsigned char>(*p))) return false;
        if (*p == '0' && std::isdigit(static_cast<unsigned char>(p[1]))) return false;
        uint32_t val = 0U;
        int digits = 0;
        while (std::isdigit(static_cast<unsigned char>(*p))) {
            val = val * 10U + static_cast<uint32_t>(*p - '0');
            if (val > 255U || ++digits > 3) return false;
            ++p;
        }
        parts[i] = val;
        if (i < 3) {
            if (*p != '.') return false;
            ++p;
        }
    }
    if (*p != '\0') return false;
    outBe = (parts[0] << 24U) | (parts[1] << 16U) | (parts[2] << 8U) | parts[3];
    return true;
}

struct ParsedUrlParts {
    std::string scheme;
    std::string host;
    int32_t port = -1;
    std::string path;
    std::string query;
    std::string fragment;
};

ParsedUrlParts ParseUrlSimple(const char* url) {
    ParsedUrlParts p;
    if (!url) return p;
    std::string s(url);
    size_t pos = 0U;
    const size_t sc = s.find("://");
    if (sc != std::string::npos) {
        p.scheme = s.substr(0U, sc);
        pos = sc + 3U;
    }
    const size_t hashPos = s.find('#', pos);
    if (hashPos != std::string::npos) {
        p.fragment = s.substr(hashPos + 1U);
        s.resize(hashPos);
    }
    const size_t qPos = s.find('?', pos);
    if (qPos != std::string::npos) {
        p.query = s.substr(qPos + 1U);
        s.resize(qPos);
    }
    const size_t slashPos = s.find('/', pos);
    std::string authority;
    if (slashPos != std::string::npos) {
        authority = s.substr(pos, slashPos - pos);
        p.path = s.substr(slashPos);
    } else {
        authority = s.substr(pos);
        p.path = "/";
    }
    const size_t atPos = authority.rfind('@');
    if (atPos != std::string::npos) authority = authority.substr(atPos + 1U);
    const size_t colonPos = authority.rfind(':');
    if (colonPos != std::string::npos && authority.find(']') == std::string::npos) {
        p.host = authority.substr(0U, colonPos);
        const std::string portStr = authority.substr(colonPos + 1U);
        if (!portStr.empty()) p.port = static_cast<int32_t>(std::atoi(portStr.c_str()));
    } else {
        p.host = authority;
    }
    return p;
}

} // namespace

BOOST_EXTERN_C_BEGIN

BOOST_STDLIB_API int32_t boost_net_is_valid_ipv4(const char* ip) {
    uint32_t dummy = 0U;
    return ParseIpv4Strict(ip, dummy) ? 1 : 0;
}

BOOST_STDLIB_API int32_t boost_net_is_valid_ipv6(const char* ip) {
    if (!ip || ip[0] == '\0') return 0;
    int colons = 0, doubleColons = 0, groupChars = 0, groups = 0;
    for (size_t i = 0U; ip[i] != '\0'; ++i) {
        const char c = ip[i];
        if (c == ':') {
            ++colons;
            if (ip[i + 1U] == ':') { ++doubleColons; if (doubleColons > 1) return 0; }
            if (groupChars > 0) ++groups;
            groupChars = 0;
        } else if (std::isxdigit(static_cast<unsigned char>(c))) {
            if (++groupChars > 4) return 0;
        } else {
            return 0;
        }
    }
    if (groupChars > 0) ++groups;
    if (colons < 2) return 0;
    return (doubleColons == 1) ? (groups <= 7 ? 1 : 0) : (groups == 8 ? 1 : 0);
}

BOOST_STDLIB_API uint32_t boost_net_ipv4_to_u32(const char* ip) {
    uint32_t v = 0U;
    return ParseIpv4Strict(ip, v) ? v : 0U;
}

BOOST_STDLIB_API size_t boost_net_u32_to_ipv4(uint32_t ip_be, char* out_buf, size_t out_cap) {
    char tmp[32];
    std::snprintf(
        tmp, sizeof(tmp), "%u.%u.%u.%u",
        (ip_be >> 24U) & 0xFFU, (ip_be >> 16U) & 0xFFU,
        (ip_be >> 8U) & 0xFFU, ip_be & 0xFFU
    );
    return CopyStrOut(tmp, out_buf, out_cap);
}

BOOST_STDLIB_API int32_t boost_net_ipv4_is_private(uint32_t ip_be) {
    const uint32_t a = (ip_be >> 24U) & 0xFFU;
    const uint32_t b = (ip_be >> 16U) & 0xFFU;
    if (a == 10U) return 1;
    if (a == 172U && b >= 16U && b <= 31U) return 1;
    if (a == 192U && b == 168U) return 1;
    return 0;
}

BOOST_STDLIB_API int32_t boost_net_ipv4_is_loopback(uint32_t ip_be) {
    return (((ip_be >> 24U) & 0xFFU) == 127U) ? 1 : 0;
}

BOOST_STDLIB_API int32_t boost_net_ipv4_in_cidr(const char* ip, const char* cidr) {
    try {
        if (!ip || !cidr) return 0;
        uint32_t ipVal = 0U;
        if (!ParseIpv4Strict(ip, ipVal)) return 0;
        const char* slash = std::strchr(cidr, '/');
        if (!slash) return 0;
        const std::string netStr(cidr, static_cast<size_t>(slash - cidr));
        uint32_t netVal = 0U;
        if (!ParseIpv4Strict(netStr.c_str(), netVal)) return 0;
        const int prefix = std::atoi(slash + 1);
        if (prefix < 0 || prefix > 32) return 0;
        const uint32_t mask = (prefix == 0) ? 0U : (0xFFFFFFFFU << (32 - prefix));
        return ((ipVal & mask) == (netVal & mask)) ? 1 : 0;
    } catch (...) { return 0; }
}

BOOST_STDLIB_API int32_t boost_net_is_valid_port(int32_t port) {
    return (port >= 1 && port <= 65535) ? 1 : 0;
}

BOOST_STDLIB_API int32_t boost_net_is_valid_hostname(const char* host) {
    if (!host || host[0] == '\0') return 0;
    const size_t len = std::strlen(host);
    if (len > 253U) return 0;
    size_t labelLen = 0U;
    for (size_t i = 0U; i < len; ++i) {
        const unsigned char c = static_cast<unsigned char>(host[i]);
        if (c == '.') {
            if (labelLen == 0U || labelLen > 63U || host[i - 1U] == '-') return 0;
            labelLen = 0U;
        } else if (std::isalnum(c) || c == '-') {
            if (labelLen == 0U && c == '-') return 0;
            ++labelLen;
        } else {
            return 0;
        }
    }
    return (labelLen > 0U && labelLen <= 63U && host[len - 1U] != '-') ? 1 : 0;
}

BOOST_STDLIB_API size_t boost_url_get_scheme(const char* url, char* out_buf, size_t out_cap) {
    try { return CopyStrOut(ParseUrlSimple(url).scheme, out_buf, out_cap); } catch (...) { return 0U; }
}
BOOST_STDLIB_API size_t boost_url_get_host(const char* url, char* out_buf, size_t out_cap) {
    try { return CopyStrOut(ParseUrlSimple(url).host, out_buf, out_cap); } catch (...) { return 0U; }
}
BOOST_STDLIB_API int32_t boost_url_get_port(const char* url) {
    try {
        const auto p = ParseUrlSimple(url);
        if (p.port > 0) return p.port;
        if (p.scheme == "http") return 80;
        if (p.scheme == "https") return 443;
        return -1;
    } catch (...) { return -1; }
}
BOOST_STDLIB_API size_t boost_url_get_path(const char* url, char* out_buf, size_t out_cap) {
    try { return CopyStrOut(ParseUrlSimple(url).path, out_buf, out_cap); } catch (...) { return 0U; }
}
BOOST_STDLIB_API size_t boost_url_get_query(const char* url, char* out_buf, size_t out_cap) {
    try { return CopyStrOut(ParseUrlSimple(url).query, out_buf, out_cap); } catch (...) { return 0U; }
}
BOOST_STDLIB_API size_t boost_url_get_fragment(const char* url, char* out_buf, size_t out_cap) {
    try { return CopyStrOut(ParseUrlSimple(url).fragment, out_buf, out_cap); } catch (...) { return 0U; }
}

BOOST_STDLIB_API size_t boost_url_query_get_param(const char* query, const char* key, char* out_buf, size_t out_cap) {
    try {
        if (!query || !key || key[0] == '\0') return CopyStrOut("", out_buf, out_cap);
        const char* q = (*query == '?') ? (query + 1) : query;
        const std::string target(key);
        const char* p = q;
        while (*p != '\0') {
            const char* amp = std::strchr(p, '&');
            const std::string pair = amp ? std::string(p, static_cast<size_t>(amp - p)) : std::string(p);
            const size_t eq = pair.find('=');
            const std::string k = (eq == std::string::npos) ? pair : pair.substr(0U, eq);
            if (k == target) {
                return CopyStrOut((eq == std::string::npos) ? "" : pair.substr(eq + 1U), out_buf, out_cap);
            }
            if (!amp) break;
            p = amp + 1;
        }
        return CopyStrOut("", out_buf, out_cap);
    } catch (...) { return 0U; }
}

BOOST_STDLIB_API int32_t boost_url_query_has_param(const char* query, const char* key) {
    try {
        if (!query || !key || key[0] == '\0') return 0;
        const char* q = (*query == '?') ? (query + 1) : query;
        const std::string target(key);
        const char* p = q;
        while (*p != '\0') {
            const char* amp = std::strchr(p, '&');
            const std::string pair = amp ? std::string(p, static_cast<size_t>(amp - p)) : std::string(p);
            const size_t eq = pair.find('=');
            const std::string k = (eq == std::string::npos) ? pair : pair.substr(0U, eq);
            if (k == target) return 1;
            if (!amp) break;
            p = amp + 1;
        }
        return 0;
    } catch (...) { return 0; }
}

BOOST_STDLIB_API int32_t boost_url_query_param_count(const char* query) {
    if (!query) return 0;
    const char* q = (*query == '?') ? (query + 1) : query;
    if (*q == '\0') return 0;
    int32_t c = 1;
    for (const char* p = q; *p != '\0'; ++p) if (*p == '&') ++c;
    return c;
}

BOOST_STDLIB_API size_t boost_url_join_path(const char* base_url, const char* rel_path, char* out_buf, size_t out_cap) {
    try {
        std::string b = base_url ? base_url : "";
        std::string r = rel_path ? rel_path : "";
        while (!b.empty() && b.back() == '/') b.pop_back();
        while (!r.empty() && r.front() == '/') r.erase(r.begin());
        if (b.empty()) return CopyStrOut(r, out_buf, out_cap);
        if (r.empty()) return CopyStrOut(b, out_buf, out_cap);
        return CopyStrOut(b + "/" + r, out_buf, out_cap);
    } catch (...) { return 0U; }
}

BOOST_STDLIB_API int32_t boost_url_is_http_or_https(const char* url) {
    try {
        const auto sc = ParseUrlSimple(url).scheme;
        return (sc == "http" || sc == "https") ? 1 : 0;
    } catch (...) { return 0; }
}

BOOST_STDLIB_API size_t boost_net_mime_from_ext(const char* ext, char* out_buf, size_t out_cap) {
    try {
        if (!ext) return CopyStrOut("application/octet-stream", out_buf, out_cap);
        std::string e(ext);
        if (!e.empty() && e[0] == '.') e.erase(e.begin());
        for (char& c : e) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        const char* mime = "application/octet-stream";
        if (e == "html" || e == "htm") mime = "text/html; charset=utf-8";
        else if (e == "css") mime = "text/css; charset=utf-8";
        else if (e == "js" || e == "mjs") mime = "application/javascript; charset=utf-8";
        else if (e == "json") mime = "application/json; charset=utf-8";
        else if (e == "txt" || e == "bst" || e == "bsd") mime = "text/plain; charset=utf-8";
        else if (e == "png") mime = "image/png";
        else if (e == "jpg" || e == "jpeg") mime = "image/jpeg";
        else if (e == "svg") mime = "image/svg+xml";
        else if (e == "ico") mime = "image/x-icon";
        else if (e == "wasm") mime = "application/wasm";
        return CopyStrOut(mime, out_buf, out_cap);
    } catch (...) { return 0U; }
}

BOOST_STDLIB_API const char* boost_net_http_status_reason(int32_t status_code) {
    switch (status_code) {
        case 200: return "OK";
        case 201: return "Created";
        case 204: return "No Content";
        case 301: return "Moved Permanently";
        case 302: return "Found";
        case 304: return "Not Modified";
        case 400: return "Bad Request";
        case 401: return "Unauthorized";
        case 403: return "Forbidden";
        case 404: return "Not Found";
        case 405: return "Method Not Allowed";
        case 429: return "Too Many Requests";
        case 500: return "Internal Server Error";
        case 502: return "Bad Gateway";
        case 503: return "Service Unavailable";
        case 504: return "Gateway Timeout";
        default:  return "Unknown";
    }
}

BOOST_STDLIB_API int32_t boost_net_http_status_is_success(int32_t status_code) {
    return (status_code >= 200 && status_code < 300) ? 1 : 0;
}
BOOST_STDLIB_API int32_t boost_net_http_status_is_redirect(int32_t status_code) {
    return (status_code >= 300 && status_code < 400) ? 1 : 0;
}
BOOST_STDLIB_API int32_t boost_net_http_status_is_error(int32_t status_code) {
    return (status_code >= 400 && status_code < 600) ? 1 : 0;
}

/* ============================================================================
 * KATEGORİ 11: İSTATİSTİK VE SIRALAMA (std_stats) — 30 FONKSİYON
 * ============================================================================ */

BOOST_STDLIB_API double boost_stats_sum(const double* data, size_t n) {
    if (!data || n == 0U) return 0.0;
    double s = 0.0;
    for (size_t i = 0U; i < n; ++i) s += data[i];
    return s;
}

BOOST_STDLIB_API double boost_stats_mean(const double* data, size_t n) {
    if (!data || n == 0U) return 0.0;
    return boost_stats_sum(data, n) / static_cast<double>(n);
}

BOOST_STDLIB_API double boost_stats_geometric_mean(const double* data, size_t n) {
    if (!data || n == 0U) return 0.0;
    double logSum = 0.0;
    for (size_t i = 0U; i < n; ++i) {
        if (data[i] <= 0.0) return 0.0;
        logSum += std::log(data[i]);
    }
    return std::exp(logSum / static_cast<double>(n));
}

BOOST_STDLIB_API double boost_stats_harmonic_mean(const double* data, size_t n) {
    if (!data || n == 0U) return 0.0;
    double invSum = 0.0;
    for (size_t i = 0U; i < n; ++i) {
        if (data[i] == 0.0) return 0.0;
        invSum += 1.0 / data[i];
    }
    return (invSum == 0.0) ? 0.0 : (static_cast<double>(n) / invSum);
}

BOOST_STDLIB_API double boost_stats_min(const double* data, size_t n) {
    if (!data || n == 0U) return 0.0;
    double m = data[0];
    for (size_t i = 1U; i < n; ++i) if (data[i] < m) m = data[i];
    return m;
}

BOOST_STDLIB_API double boost_stats_max(const double* data, size_t n) {
    if (!data || n == 0U) return 0.0;
    double m = data[0];
    for (size_t i = 1U; i < n; ++i) if (data[i] > m) m = data[i];
    return m;
}

BOOST_STDLIB_API double boost_stats_range(const double* data, size_t n) {
    if (!data || n == 0U) return 0.0;
    return boost_stats_max(data, n) - boost_stats_min(data, n);
}

BOOST_STDLIB_API int64_t boost_stats_argmin(const double* data, size_t n) {
    if (!data || n == 0U) return -1;
    size_t idx = 0U;
    for (size_t i = 1U; i < n; ++i) if (data[i] < data[idx]) idx = i;
    return static_cast<int64_t>(idx);
}

BOOST_STDLIB_API int64_t boost_stats_argmax(const double* data, size_t n) {
    if (!data || n == 0U) return -1;
    size_t idx = 0U;
    for (size_t i = 1U; i < n; ++i) if (data[i] > data[idx]) idx = i;
    return static_cast<int64_t>(idx);
}

BOOST_STDLIB_API double boost_stats_variance_pop(const double* data, size_t n) {
    if (!data || n == 0U) return 0.0;
    const double mean = boost_stats_mean(data, n);
    double acc = 0.0;
    for (size_t i = 0U; i < n; ++i) { const double d = data[i] - mean; acc += d * d; }
    return acc / static_cast<double>(n);
}

BOOST_STDLIB_API double boost_stats_variance_sample(const double* data, size_t n) {
    if (!data || n < 2U) return 0.0;
    const double mean = boost_stats_mean(data, n);
    double acc = 0.0;
    for (size_t i = 0U; i < n; ++i) { const double d = data[i] - mean; acc += d * d; }
    return acc / static_cast<double>(n - 1U);
}

BOOST_STDLIB_API double boost_stats_stddev_pop(const double* data, size_t n) {
    return std::sqrt(boost_stats_variance_pop(data, n));
}

BOOST_STDLIB_API double boost_stats_stddev_sample(const double* data, size_t n) {
    return std::sqrt(boost_stats_variance_sample(data, n));
}

BOOST_STDLIB_API double boost_stats_median(const double* data, size_t n) {
    return boost_stats_percentile(data, n, 50.0);
}

BOOST_STDLIB_API double boost_stats_percentile(const double* data, size_t n, double p_0_100) {
    try {
        if (!data || n == 0U) return 0.0;
        std::vector<double> v(data, data + n);
        std::sort(v.begin(), v.end());
        const double p = std::clamp(p_0_100, 0.0, 100.0) / 100.0;
        const double pos = p * static_cast<double>(n - 1U);
        const size_t lo = static_cast<size_t>(std::floor(pos));
        const size_t hi = std::min(lo + 1U, n - 1U);
        const double frac = pos - static_cast<double>(lo);
        return v[lo] + frac * (v[hi] - v[lo]);
    } catch (...) { return 0.0; }
}

BOOST_STDLIB_API double boost_stats_iqr(const double* data, size_t n) {
    if (!data || n == 0U) return 0.0;
    return boost_stats_percentile(data, n, 75.0) - boost_stats_percentile(data, n, 25.0);
}

BOOST_STDLIB_API double boost_stats_mad(const double* data, size_t n) {
    try {
        if (!data || n == 0U) return 0.0;
        const double med = boost_stats_median(data, n);
        std::vector<double> devs(n, 0.0);
        for (size_t i = 0U; i < n; ++i) devs[i] = std::abs(data[i] - med);
        return boost_stats_median(devs.data(), devs.size());
    } catch (...) { return 0.0; }
}

BOOST_STDLIB_API double boost_stats_skewness(const double* data, size_t n) {
    if (!data || n < 3U) return 0.0;
    const double mean = boost_stats_mean(data, n);
    const double sd = boost_stats_stddev_pop(data, n);
    if (sd <= 1e-15) return 0.0;
    double m3 = 0.0;
    for (size_t i = 0U; i < n; ++i) {
        const double z = (data[i] - mean) / sd;
        m3 += z * z * z;
    }
    return m3 / static_cast<double>(n);
}

BOOST_STDLIB_API double boost_stats_kurtosis(const double* data, size_t n) {
    if (!data || n < 4U) return 0.0;
    const double mean = boost_stats_mean(data, n);
    const double sd = boost_stats_stddev_pop(data, n);
    if (sd <= 1e-15) return 0.0;
    double m4 = 0.0;
    for (size_t i = 0U; i < n; ++i) {
        const double z = (data[i] - mean) / sd;
        m4 += z * z * z * z;
    }
    return (m4 / static_cast<double>(n)) - 3.0;
}

BOOST_STDLIB_API double boost_stats_covariance(const double* x, const double* y, size_t n) {
    if (!x || !y || n == 0U) return 0.0;
    const double mx = boost_stats_mean(x, n);
    const double my = boost_stats_mean(y, n);
    double acc = 0.0;
    for (size_t i = 0U; i < n; ++i) acc += (x[i] - mx) * (y[i] - my);
    return acc / static_cast<double>(n);
}

BOOST_STDLIB_API double boost_stats_pearson_r(const double* x, const double* y, size_t n) {
    if (!x || !y || n < 2U) return 0.0;
    const double sx = boost_stats_stddev_pop(x, n);
    const double sy = boost_stats_stddev_pop(y, n);
    if (sx <= 1e-15 || sy <= 1e-15) return 0.0;
    return boost_stats_covariance(x, y, n) / (sx * sy);
}

BOOST_STDLIB_API int32_t boost_stats_linear_regression(
    const double* x, const double* y, size_t n, double* out_slope, double* out_intercept
) {
    if (!x || !y || n < 2U) return 0;
    const double mx = boost_stats_mean(x, n);
    const double my = boost_stats_mean(y, n);
    double num = 0.0, den = 0.0;
    for (size_t i = 0U; i < n; ++i) {
        const double dx = x[i] - mx;
        num += dx * (y[i] - my);
        den += dx * dx;
    }
    if (std::abs(den) < 1e-15) return 0;
    const double slope = num / den;
    const double intercept = my - slope * mx;
    if (out_slope) *out_slope = slope;
    if (out_intercept) *out_intercept = intercept;
    return 1;
}

BOOST_STDLIB_API double boost_stats_zscore(double value, double mean, double stddev) {
    return (std::abs(stddev) < 1e-15) ? 0.0 : ((value - mean) / stddev);
}

BOOST_STDLIB_API void boost_sort_f64_asc(double* data, size_t n) {
    if (data && n > 1U) std::sort(data, data + n);
}
BOOST_STDLIB_API void boost_sort_f64_desc(double* data, size_t n) {
    if (data && n > 1U) std::sort(data, data + n, [](double a, double b) noexcept { return a > b; });
}
BOOST_STDLIB_API void boost_sort_i64_asc(int64_t* data, size_t n) {
    if (data && n > 1U) std::sort(data, data + n);
}
BOOST_STDLIB_API void boost_sort_i64_desc(int64_t* data, size_t n) {
    if (data && n > 1U) std::sort(data, data + n, [](int64_t a, int64_t b) noexcept { return a > b; });
}

BOOST_STDLIB_API int32_t boost_sort_is_sorted_f64(const double* data, size_t n) {
    if (!data || n <= 1U) return 1;
    for (size_t i = 1U; i < n; ++i) if (data[i] < data[i - 1U]) return 0;
    return 1;
}

BOOST_STDLIB_API int64_t boost_search_binary_f64(const double* sorted_data, size_t n, double target) {
    if (!sorted_data || n == 0U) return -1;
    size_t lo = 0U, hi = n;
    while (lo < hi) {
        const size_t mid = lo + (hi - lo) / 2U;
        if (sorted_data[mid] < target) lo = mid + 1U;
        else hi = mid;
    }
    return (lo < n && sorted_data[lo] == target) ? static_cast<int64_t>(lo) : -1;
}

BOOST_STDLIB_API size_t boost_sort_unique_i64(int64_t* sorted_data, size_t n) {
    if (!sorted_data || n == 0U) return 0U;
    size_t w = 1U;
    for (size_t r = 1U; r < n; ++r) {
        if (sorted_data[r] != sorted_data[w - 1U]) sorted_data[w++] = sorted_data[r];
    }
    return w;
}

BOOST_EXTERN_C_END
