/**
 * @file    hash_bcfmlzu.cpp
 * @module  Boost.Security (hash-bcfmlzu.dll)
 * @purpose BCFMLZU ve Boost ekosistemi için FIPS 180-4 SHA-256 & SHA-512,
 *          CRC64-ECMA, RFC 2104 HMAC-SHA256, RFC 2898 PBKDF2-HMAC-SHA256,
 *          RFC 8439 ChaCha20, Windows CNG BCryptGenRandom, sabit zamanlı
 *          karşılaştırma ve `_hash_` manifest yazma/doğrulama işlevlerini
 *          sıfır harici bağımlılıkla gerçekleştirir.
 *          Bağımlılıklar: <windows.h>, <bcrypt.h>, boost_hash_bcfmlzu.h.
 */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>

#include "boost_hash_bcfmlzu.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#if defined(_MSC_VER)
#pragma comment(lib, "bcrypt.lib")
#endif

namespace {

constexpr char kHexDigits[17] = "0123456789abcdef";

/**
 * @brief  C-ABI hata veya rapor tamponuna null-sonlandırmalı UTF-8 metin yazar.
 * @param  buf Hedef tampon (nullptr veya cap == 0 ise sessizce çıkılır).
 * @param  cap Tampon kapasitesi (bayt).
 * @param  msg Yazılacak metin.
 */
void WriteSafeCString(char* buf, size_t cap, const std::string& msg) noexcept {
    if (buf == nullptr || cap == 0U) {
        return;
    }
    const size_t n = std::min(msg.size(), cap - 1U);
    if (n > 0U) {
        std::memcpy(buf, msg.data(), n);
    }
    buf[n] = '\0';
}

/**
 * @brief  Ham bayt dizisini küçük harfli null-sonlandırmalı hex dizisine çevirir.
 */
void BytesToHex(const uint8_t* bytes, size_t count, char* outHex) noexcept {
    for (size_t i = 0U; i < count; ++i) {
        outHex[i * 2U] = kHexDigits[(bytes[i] >> 4U) & 0x0FU];
        outHex[i * 2U + 1U] = kHexDigits[bytes[i] & 0x0FU];
    }
    outHex[count * 2U] = '\0';
}

/**
 * @brief  32-bit sağa dairesel kaydırma (SHA-256 sıkıştırma fonksiyonu için).
 */
inline uint32_t RotR32(uint32_t x, uint32_t n) noexcept {
    return (x >> n) | (x << (32U - n));
}

/**
 * @brief  32-bit sola dairesel kaydırma (ChaCha20 çeyrek turu için).
 */
inline uint32_t RotL32(uint32_t x, uint32_t n) noexcept {
    return (x << n) | (x >> (32U - n));
}

/**
 * @brief  64-bit sağa dairesel kaydırma (SHA-512 sıkıştırma fonksiyonu için).
 */
inline uint64_t RotR64(uint64_t x, uint32_t n) noexcept {
    return (x >> n) | (x << (64U - n));
}

inline uint32_t LoadBE32(const uint8_t* p) noexcept {
    return (static_cast<uint32_t>(p[0]) << 24U) |
           (static_cast<uint32_t>(p[1]) << 16U) |
           (static_cast<uint32_t>(p[2]) << 8U) |
           static_cast<uint32_t>(p[3]);
}

inline uint64_t LoadBE64(const uint8_t* p) noexcept {
    return (static_cast<uint64_t>(p[0]) << 56U) |
           (static_cast<uint64_t>(p[1]) << 48U) |
           (static_cast<uint64_t>(p[2]) << 40U) |
           (static_cast<uint64_t>(p[3]) << 32U) |
           (static_cast<uint64_t>(p[4]) << 24U) |
           (static_cast<uint64_t>(p[5]) << 16U) |
           (static_cast<uint64_t>(p[6]) << 8U) |
           static_cast<uint64_t>(p[7]);
}

inline uint32_t LoadLE32(const uint8_t* p) noexcept {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8U) |
           (static_cast<uint32_t>(p[2]) << 16U) |
           (static_cast<uint32_t>(p[3]) << 24U);
}

inline void StoreLE32(uint8_t* p, uint32_t v) noexcept {
    p[0] = static_cast<uint8_t>(v & 0xFFU);
    p[1] = static_cast<uint8_t>((v >> 8U) & 0xFFU);
    p[2] = static_cast<uint8_t>((v >> 16U) & 0xFFU);
    p[3] = static_cast<uint8_t>((v >> 24U) & 0xFFU);
}

/* ============================================================================
 * FIPS 180-4 SHA-256 Uygulaması
 * ============================================================================ */

constexpr uint32_t kSha256K[64] = {
    0x428a2f98U, 0x71374491U, 0xb5c0fbcfU, 0xe9b5dba5U,
    0x3956c25bU, 0x59f111f1U, 0x923f82a4U, 0xab1c5ed5U,
    0xd807aa98U, 0x12835b01U, 0x243185beU, 0x550c7dc3U,
    0x72be5d74U, 0x80deb1feU, 0x9bdc06a7U, 0xc19bf174U,
    0xe49b69c1U, 0xefbe4786U, 0x0fc19dc6U, 0x240ca1ccU,
    0x2de92c6fU, 0x4a7484aaU, 0x5cb0a9dcU, 0x76f988daU,
    0x983e5152U, 0xa831c66dU, 0xb00327c8U, 0xbf597fc7U,
    0xc6e00bf3U, 0xd5a79147U, 0x06ca6351U, 0x14292967U,
    0x27b70a85U, 0x2e1b2138U, 0x4d2c6dfcU, 0x53380d13U,
    0x650a7354U, 0x766a0abbU, 0x81c2c92eU, 0x92722c85U,
    0xa2bfe8a1U, 0xa81a664bU, 0xc24b8b70U, 0xc76c51a3U,
    0xd192e819U, 0xd6990624U, 0xf40e3585U, 0x106aa070U,
    0x19a4c116U, 0x1e376c08U, 0x2748774cU, 0x34b0bcb5U,
    0x391c0cb3U, 0x4ed8aa4aU, 0x5b9cca4fU, 0x682e6ff3U,
    0x748f82eeU, 0x78a5636fU, 0x84c87814U, 0x8cc70208U,
    0x90befffaU, 0xa4506cebU, 0xbef9a3f7U, 0xc67178f2U
};

/**
 * @brief  Akışlı (streaming) FIPS 180-4 SHA-256 bağlamı.
 * @note   Sahiplik: Yalnızca yığın (stack) bellek kullanır; yıkıcıda ara durum sıfırlanır.
 */
class Sha256Context {
public:
    Sha256Context() noexcept { Reset(); }

    ~Sha256Context() noexcept {
        SecureZeroMemory(m_state, sizeof(m_state));
        SecureZeroMemory(m_block, sizeof(m_block));
    }

    void Reset() noexcept {
        m_state[0] = 0x6a09e667U;
        m_state[1] = 0xbb67ae85U;
        m_state[2] = 0x3c6ef372U;
        m_state[3] = 0xa54ff53aU;
        m_state[4] = 0x510e527fU;
        m_state[5] = 0x9b05688cU;
        m_state[6] = 0x1f83d9abU;
        m_state[7] = 0x5be0cd19U;
        m_bitCount = 0U;
        m_bufLen = 0U;
    }

    void Update(const uint8_t* data, size_t len) noexcept {
        if (data == nullptr || len == 0U) {
            return;
        }
        size_t offset = 0U;
        while (offset < len) {
            const size_t space = 64U - m_bufLen;
            const size_t take = std::min(space, len - offset);
            std::memcpy(m_block + m_bufLen, data + offset, take);
            m_bufLen += take;
            offset += take;
            if (m_bufLen == 64U) {
                Compress(m_block);
                m_bitCount += 512U;
                m_bufLen = 0U;
            }
        }
    }

    void Final(uint8_t outDigest[32]) noexcept {
        const uint64_t totalBits = m_bitCount + static_cast<uint64_t>(m_bufLen) * 8U;
        m_block[m_bufLen++] = 0x80U;
        if (m_bufLen > 56U) {
            std::memset(m_block + m_bufLen, 0, 64U - m_bufLen);
            Compress(m_block);
            m_bufLen = 0U;
        }
        std::memset(m_block + m_bufLen, 0, 56U - m_bufLen);
        for (int i = 0; i < 8; ++i) {
            m_block[56 + i] = static_cast<uint8_t>((totalBits >> (56 - i * 8)) & 0xFFU);
        }
        Compress(m_block);
        for (int i = 0; i < 8; ++i) {
            outDigest[i * 4 + 0] = static_cast<uint8_t>((m_state[i] >> 24U) & 0xFFU);
            outDigest[i * 4 + 1] = static_cast<uint8_t>((m_state[i] >> 16U) & 0xFFU);
            outDigest[i * 4 + 2] = static_cast<uint8_t>((m_state[i] >> 8U) & 0xFFU);
            outDigest[i * 4 + 3] = static_cast<uint8_t>(m_state[i] & 0xFFU);
        }
    }

private:
    void Compress(const uint8_t block[64]) noexcept {
        uint32_t w[64];
        for (int i = 0; i < 16; ++i) {
            w[i] = LoadBE32(block + i * 4);
        }
        for (int i = 16; i < 64; ++i) {
            const uint32_t s0 = RotR32(w[i - 15], 7U) ^ RotR32(w[i - 15], 18U) ^ (w[i - 15] >> 3U);
            const uint32_t s1 = RotR32(w[i - 2], 17U) ^ RotR32(w[i - 2], 19U) ^ (w[i - 2] >> 10U);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }

        uint32_t a = m_state[0];
        uint32_t b = m_state[1];
        uint32_t c = m_state[2];
        uint32_t d = m_state[3];
        uint32_t e = m_state[4];
        uint32_t f = m_state[5];
        uint32_t g = m_state[6];
        uint32_t h = m_state[7];

        for (int i = 0; i < 64; ++i) {
            const uint32_t S1 = RotR32(e, 6U) ^ RotR32(e, 11U) ^ RotR32(e, 25U);
            const uint32_t ch = (e & f) ^ ((~e) & g);
            const uint32_t temp1 = h + S1 + ch + kSha256K[i] + w[i];
            const uint32_t S0 = RotR32(a, 2U) ^ RotR32(a, 13U) ^ RotR32(a, 22U);
            const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const uint32_t temp2 = S0 + maj;

            h = g;
            g = f;
            f = e;
            e = d + temp1;
            d = c;
            c = b;
            b = a;
            a = temp1 + temp2;
        }

        m_state[0] += a;
        m_state[1] += b;
        m_state[2] += c;
        m_state[3] += d;
        m_state[4] += e;
        m_state[5] += f;
        m_state[6] += g;
        m_state[7] += h;
    }

    uint32_t m_state[8]{};
    uint64_t m_bitCount = 0U;
    uint8_t m_block[64]{};
    size_t m_bufLen = 0U;
};

/* ============================================================================
 * FIPS 180-4 SHA-512 Uygulaması
 * ============================================================================ */

constexpr uint64_t kSha512K[80] = {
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

/**
 * @brief  Akışlı (streaming) FIPS 180-4 SHA-512 bağlamı.
 * @note   Sahiplik: Yığın bellekte yaşar, yıkıcıda ara tamponlar sıfırlanır.
 */
class Sha512Context {
public:
    Sha512Context() noexcept { Reset(); }

    ~Sha512Context() noexcept {
        SecureZeroMemory(m_state, sizeof(m_state));
        SecureZeroMemory(m_block, sizeof(m_block));
    }

    void Reset() noexcept {
        m_state[0] = 0x6a09e667f3bcc908ULL;
        m_state[1] = 0xbb67ae8584caa73bULL;
        m_state[2] = 0x3c6ef372fe94f82bULL;
        m_state[3] = 0xa54ff53a5f1d36f1ULL;
        m_state[4] = 0x510e527fade682d1ULL;
        m_state[5] = 0x9b05688c2b3e6c1fULL;
        m_state[6] = 0x1f83d9abfb41bd6bULL;
        m_state[7] = 0x5be0cd19137e2179ULL;
        m_bitsLo = 0ULL;
        m_bitsHi = 0ULL;
        m_bufLen = 0U;
    }

    void Update(const uint8_t* data, size_t len) noexcept {
        if (data == nullptr || len == 0U) {
            return;
        }
        size_t offset = 0U;
        while (offset < len) {
            const size_t space = 128U - m_bufLen;
            const size_t take = std::min(space, len - offset);
            std::memcpy(m_block + m_bufLen, data + offset, take);
            m_bufLen += take;
            offset += take;
            if (m_bufLen == 128U) {
                Compress(m_block);
                AddBits(1024ULL);
                m_bufLen = 0U;
            }
        }
    }

    void Final(uint8_t outDigest[64]) noexcept {
        AddBits(static_cast<uint64_t>(m_bufLen) * 8ULL);
        m_block[m_bufLen++] = 0x80U;
        if (m_bufLen > 112U) {
            std::memset(m_block + m_bufLen, 0, 128U - m_bufLen);
            Compress(m_block);
            m_bufLen = 0U;
        }
        std::memset(m_block + m_bufLen, 0, 112U - m_bufLen);
        for (int i = 0; i < 8; ++i) {
            m_block[112 + i] = static_cast<uint8_t>((m_bitsHi >> (56 - i * 8)) & 0xFFU);
            m_block[120 + i] = static_cast<uint8_t>((m_bitsLo >> (56 - i * 8)) & 0xFFU);
        }
        Compress(m_block);
        for (int i = 0; i < 8; ++i) {
            for (int j = 0; j < 8; ++j) {
                outDigest[i * 8 + j] = static_cast<uint8_t>((m_state[i] >> (56 - j * 8)) & 0xFFU);
            }
        }
    }

private:
    void AddBits(uint64_t bits) noexcept {
        const uint64_t prev = m_bitsLo;
        m_bitsLo += bits;
        if (m_bitsLo < prev) {
            ++m_bitsHi;
        }
    }

    void Compress(const uint8_t block[128]) noexcept {
        uint64_t w[80];
        for (int i = 0; i < 16; ++i) {
            w[i] = LoadBE64(block + i * 8);
        }
        for (int i = 16; i < 80; ++i) {
            const uint64_t s0 = RotR64(w[i - 15], 1U) ^ RotR64(w[i - 15], 8U) ^ (w[i - 15] >> 7U);
            const uint64_t s1 = RotR64(w[i - 2], 19U) ^ RotR64(w[i - 2], 61U) ^ (w[i - 2] >> 6U);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }

        uint64_t a = m_state[0];
        uint64_t b = m_state[1];
        uint64_t c = m_state[2];
        uint64_t d = m_state[3];
        uint64_t e = m_state[4];
        uint64_t f = m_state[5];
        uint64_t g = m_state[6];
        uint64_t h = m_state[7];

        for (int i = 0; i < 80; ++i) {
            const uint64_t S1 = RotR64(e, 14U) ^ RotR64(e, 18U) ^ RotR64(e, 41U);
            const uint64_t ch = (e & f) ^ ((~e) & g);
            const uint64_t temp1 = h + S1 + ch + kSha512K[i] + w[i];
            const uint64_t S0 = RotR64(a, 28U) ^ RotR64(a, 34U) ^ RotR64(a, 39U);
            const uint64_t maj = (a & b) ^ (a & c) ^ (b & c);
            const uint64_t temp2 = S0 + maj;

            h = g;
            g = f;
            f = e;
            e = d + temp1;
            d = c;
            c = b;
            b = a;
            a = temp1 + temp2;
        }

        m_state[0] += a;
        m_state[1] += b;
        m_state[2] += c;
        m_state[3] += d;
        m_state[4] += e;
        m_state[5] += f;
        m_state[6] += g;
        m_state[7] += h;
    }

    uint64_t m_state[8]{};
    uint64_t m_bitsLo = 0ULL;
    uint64_t m_bitsHi = 0ULL;
    uint8_t m_block[128]{};
    size_t m_bufLen = 0U;
};

/**
 * @brief  RFC 2104 HMAC-SHA256 ham 32-bayt çıktısını hesaplar.
 */
void ComputeHmacSha256Raw(
    const uint8_t* key,
    size_t keyLen,
    const uint8_t* data,
    size_t dataLen,
    uint8_t outMac[32]
) noexcept {
    uint8_t keyBlock[64];
    std::memset(keyBlock, 0, sizeof(keyBlock));

    if (keyLen > 64U) {
        Sha256Context kctx;
        kctx.Update(key, keyLen);
        kctx.Final(keyBlock);
    } else if (key != nullptr && keyLen > 0U) {
        std::memcpy(keyBlock, key, keyLen);
    }

    uint8_t ipad[64];
    uint8_t opad[64];
    for (size_t i = 0U; i < 64U; ++i) {
        ipad[i] = static_cast<uint8_t>(keyBlock[i] ^ 0x36U);
        opad[i] = static_cast<uint8_t>(keyBlock[i] ^ 0x5CU);
    }

    uint8_t innerDigest[32];
    Sha256Context inner;
    inner.Update(ipad, 64U);
    if (data != nullptr && dataLen > 0U) {
        inner.Update(data, dataLen);
    }
    inner.Final(innerDigest);

    Sha256Context outer;
    outer.Update(opad, 64U);
    outer.Update(innerDigest, 32U);
    outer.Final(outMac);

    SecureZeroMemory(keyBlock, sizeof(keyBlock));
    SecureZeroMemory(ipad, sizeof(ipad));
    SecureZeroMemory(opad, sizeof(opad));
    SecureZeroMemory(innerDigest, sizeof(innerDigest));
}

/**
 * @brief  CRC64-ECMA-182 (polinom 0x42F0E1EBA9EA3693) tablosunu tek seferde üretir.
 */
const std::array<uint64_t, 256>& GetCrc64Table() noexcept {
    static const std::array<uint64_t, 256> kTable = []() {
        std::array<uint64_t, 256> t{};
        constexpr uint64_t kPoly = 0x42F0E1EBA9EA3693ULL;
        for (uint64_t i = 0ULL; i < 256ULL; ++i) {
            uint64_t crc = i << 56U;
            for (int b = 0; b < 8; ++b) {
                if ((crc & 0x8000000000000000ULL) != 0ULL) {
                    crc = (crc << 1U) ^ kPoly;
                } else {
                    crc <<= 1U;
                }
            }
            t[static_cast<size_t>(i)] = crc;
        }
        return t;
    }();
    return kTable;
}

uint64_t ComputeCrc64(const uint8_t* data, size_t len) noexcept {
    if (data == nullptr || len == 0U) {
        return 0ULL;
    }
    const auto& table = GetCrc64Table();
    uint64_t crc = 0ULL;
    for (size_t i = 0U; i < len; ++i) {
        const uint8_t idx = static_cast<uint8_t>((crc >> 56U) ^ data[i]);
        crc = table[idx] ^ (crc << 8U);
    }
    return crc;
}

/**
 * @brief  RFC 8439 ChaCha20 çeyrek tur (quarter-round) karıştırma işlemi.
 */
inline void ChaChaQuarterRound(uint32_t& a, uint32_t& b, uint32_t& c, uint32_t& d) noexcept {
    a += b; d ^= a; d = RotL32(d, 16U);
    c += d; b ^= c; b = RotL32(b, 12U);
    a += b; d ^= a; d = RotL32(d, 8U);
    c += d; b ^= c; b = RotL32(b, 7U);
}

/**
 * @brief  64 baytlık tek bir ChaCha20 anahtar akışı bloğu üretir (20 tur).
 */
void ChaCha20Block(
    const uint8_t key[32],
    const uint8_t nonce[12],
    uint32_t counter,
    uint8_t outBlock[64]
) noexcept {
    uint32_t state[16];
    // RFC 8439 sabitleri: "expand 32-byte k"
    state[0] = 0x61707865U;
    state[1] = 0x3320646eU;
    state[2] = 0x79622d32U;
    state[3] = 0x6b206574U;
    for (int i = 0; i < 8; ++i) {
        state[4 + i] = LoadLE32(key + i * 4);
    }
    state[12] = counter;
    state[13] = LoadLE32(nonce + 0);
    state[14] = LoadLE32(nonce + 4);
    state[15] = LoadLE32(nonce + 8);

    uint32_t working[16];
    std::memcpy(working, state, sizeof(state));

    for (int i = 0; i < 10; ++i) {
        // Sütun turları
        ChaChaQuarterRound(working[0], working[4], working[8], working[12]);
        ChaChaQuarterRound(working[1], working[5], working[9], working[13]);
        ChaChaQuarterRound(working[2], working[6], working[10], working[14]);
        ChaChaQuarterRound(working[3], working[7], working[11], working[15]);
        // Çapraz turlar
        ChaChaQuarterRound(working[0], working[5], working[10], working[15]);
        ChaChaQuarterRound(working[1], working[6], working[11], working[12]);
        ChaChaQuarterRound(working[2], working[7], working[8], working[13]);
        ChaChaQuarterRound(working[3], working[4], working[9], working[14]);
    }

    for (int i = 0; i < 16; ++i) {
        StoreLE32(outBlock + i * 4, working[i] + state[i]);
    }
    SecureZeroMemory(state, sizeof(state));
    SecureZeroMemory(working, sizeof(working));
}

/**
 * @brief  UTF-8 dosya yolundan tüm baytları akışlı şekilde okur.
 */
bool ReadAllBytesUtf8(const char* path, std::vector<uint8_t>& outBytes, std::string& outErr) {
    if (path == nullptr || path[0] == '\0') {
        outErr = "Bos dosya yolu.";
        return false;
    }
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs.is_open()) {
        outErr = std::string("Dosya acilamadi: ") + path;
        return false;
    }
    ifs.seekg(0, std::ios::end);
    const std::streamoff sz = ifs.tellg();
    if (sz < 0) {
        outErr = std::string("Dosya boyutu okunamadi: ") + path;
        return false;
    }
    ifs.seekg(0, std::ios::beg);
    outBytes.resize(static_cast<size_t>(sz));
    if (sz > 0) {
        ifs.read(reinterpret_cast<char*>(outBytes.data()), sz);
        if (!ifs) {
            outErr = std::string("Dosya okuma hatasi: ") + path;
            return false;
        }
    }
    return true;
}

std::string TrimLine(const std::string& s) {
    size_t start = 0U;
    while (start < s.size() && (s[start] == ' ' || s[start] == '\t' || s[start] == '\r' || s[start] == '\n')) {
        ++start;
    }
    size_t end = s.size();
    while (end > start && (s[end - 1U] == ' ' || s[end - 1U] == '\t' || s[end - 1U] == '\r' || s[end - 1U] == '\n')) {
        --end;
    }
    return s.substr(start, end - start);
}

std::string FormatCrc64Hex(uint64_t crc) {
    char buf[17];
    std::snprintf(buf, sizeof(buf), "%016llx", static_cast<unsigned long long>(crc));
    return std::string(buf);
}

} // namespace

BOOST_EXTERN_C_BEGIN

BOOST_HASH_BCFMLZU_API int32_t boost_hb_sha256_hex(
    const uint8_t* data,
    size_t len,
    char out_hex[65]
) {
    try {
        if (out_hex == nullptr || (len > 0U && data == nullptr)) {
            return -1;
        }
        Sha256Context ctx;
        if (len > 0U) {
            ctx.Update(data, len);
        }
        uint8_t digest[32];
        ctx.Final(digest);
        BytesToHex(digest, 32U, out_hex);
        return 0;
    } catch (...) {
        return -99;
    }
}

BOOST_HASH_BCFMLZU_API int32_t boost_hb_sha512_hex(
    const uint8_t* data,
    size_t len,
    char out_hex[129]
) {
    try {
        if (out_hex == nullptr || (len > 0U && data == nullptr)) {
            return -1;
        }
        Sha512Context ctx;
        if (len > 0U) {
            ctx.Update(data, len);
        }
        uint8_t digest[64];
        ctx.Final(digest);
        BytesToHex(digest, 64U, out_hex);
        return 0;
    } catch (...) {
        return -99;
    }
}

BOOST_HASH_BCFMLZU_API uint64_t boost_hb_crc64(const uint8_t* data, size_t len) {
    try {
        return ComputeCrc64(data, len);
    } catch (...) {
        return 0ULL;
    }
}

BOOST_HASH_BCFMLZU_API int32_t boost_hb_hmac_sha256_hex(
    const uint8_t* key,
    size_t key_len,
    const uint8_t* data,
    size_t data_len,
    char out_hex[65]
) {
    try {
        if (out_hex == nullptr || (key_len > 0U && key == nullptr) || (data_len > 0U && data == nullptr)) {
            return -1;
        }
        uint8_t mac[32];
        ComputeHmacSha256Raw(key, key_len, data, data_len, mac);
        BytesToHex(mac, 32U, out_hex);
        SecureZeroMemory(mac, sizeof(mac));
        return 0;
    } catch (...) {
        return -99;
    }
}

BOOST_HASH_BCFMLZU_API int32_t boost_hb_pbkdf2_sha256_hex(
    const char* password,
    const uint8_t* salt,
    size_t salt_len,
    uint32_t iterations,
    char out_hex[65]
) {
    try {
        if (password == nullptr || out_hex == nullptr || iterations == 0U ||
            (salt_len > 0U && salt == nullptr)) {
            return -1;
        }
        const uint8_t* pwBytes = reinterpret_cast<const uint8_t*>(password);
        const size_t pwLen = std::strlen(password);

        // RFC 2898 tek 32-bayt blok (INT_32_BE(1)) türetimi: DK = T_1 = U_1 ^ U_2 ^ ... ^ U_c
        std::vector<uint8_t> saltBlock(salt_len + 4U, 0U);
        if (salt_len > 0U) {
            std::memcpy(saltBlock.data(), salt, salt_len);
        }
        saltBlock[salt_len + 0U] = 0U;
        saltBlock[salt_len + 1U] = 0U;
        saltBlock[salt_len + 2U] = 0U;
        saltBlock[salt_len + 3U] = 1U;

        uint8_t u[32];
        uint8_t t[32];
        ComputeHmacSha256Raw(pwBytes, pwLen, saltBlock.data(), saltBlock.size(), u);
        std::memcpy(t, u, 32U);

        for (uint32_t iter = 1U; iter < iterations; ++iter) {
            uint8_t nextU[32];
            ComputeHmacSha256Raw(pwBytes, pwLen, u, 32U, nextU);
            for (size_t j = 0U; j < 32U; ++j) {
                t[j] ^= nextU[j];
            }
            std::memcpy(u, nextU, 32U);
            SecureZeroMemory(nextU, sizeof(nextU));
        }

        BytesToHex(t, 32U, out_hex);
        SecureZeroMemory(u, sizeof(u));
        SecureZeroMemory(t, sizeof(t));
        if (!saltBlock.empty()) {
            SecureZeroMemory(saltBlock.data(), saltBlock.size());
        }
        return 0;
    } catch (...) {
        return -99;
    }
}

BOOST_HASH_BCFMLZU_API int32_t boost_hb_chacha20_xor(
    const uint8_t key[32],
    const uint8_t nonce[12],
    uint32_t counter,
    const uint8_t* in_data,
    uint8_t* out_data,
    size_t len
) {
    try {
        if (key == nullptr || nonce == nullptr) {
            return -1;
        }
        if (len == 0U) {
            return 0;
        }
        if (in_data == nullptr || out_data == nullptr) {
            return -1;
        }

        uint8_t keystream[64];
        size_t offset = 0U;
        uint32_t blkCounter = counter;
        while (offset < len) {
            ChaCha20Block(key, nonce, blkCounter++, keystream);
            const size_t chunk = std::min<size_t>(64U, len - offset);
            for (size_t i = 0U; i < chunk; ++i) {
                out_data[offset + i] = static_cast<uint8_t>(in_data[offset + i] ^ keystream[i]);
            }
            offset += chunk;
        }
        SecureZeroMemory(keystream, sizeof(keystream));
        return 0;
    } catch (...) {
        return -99;
    }
}

BOOST_HASH_BCFMLZU_API int32_t boost_hb_random_bytes(uint8_t* out_buf, size_t len) {
    try {
        if (len == 0U) {
            return 0;
        }
        if (out_buf == nullptr) {
            return -1;
        }
        size_t offset = 0U;
        while (offset < len) {
            const ULONG chunk = static_cast<ULONG>(std::min<size_t>(len - offset, 0x7FFFFFFFU));
            const NTSTATUS status = BCryptGenRandom(
                nullptr,
                out_buf + offset,
                chunk,
                BCRYPT_USE_SYSTEM_PREFERRED_RNG
            );
            if (status < 0) {
                return -2;
            }
            offset += static_cast<size_t>(chunk);
        }
        return 0;
    } catch (...) {
        return -99;
    }
}

BOOST_HASH_BCFMLZU_API int32_t boost_hb_constant_time_eq(
    const uint8_t* a,
    const uint8_t* b,
    size_t len
) {
    try {
        if (len == 0U) {
            return 1;
        }
        if (a == nullptr || b == nullptr) {
            return 0;
        }
        // Derleyici erken çıkış (short-circuit) optimizasyonu yapamasın diye volatile kullanılır.
        volatile uint8_t diff = 0U;
        for (size_t i = 0U; i < len; ++i) {
            diff = static_cast<uint8_t>(diff | static_cast<uint8_t>(a[i] ^ b[i]));
        }
        return (diff == 0U) ? 1 : 0;
    } catch (...) {
        return 0;
    }
}

BOOST_HASH_BCFMLZU_API int32_t boost_hb_write_hash_manifest(
    const char* hash_file_path,
    const char* bin_path,
    const char* artifact_path,
    char* err_buf,
    size_t err_cap
) {
    try {
        if (hash_file_path == nullptr || hash_file_path[0] == '\0' ||
            bin_path == nullptr || bin_path[0] == '\0') {
            WriteSafeCString(err_buf, err_cap, "Gecersiz manifest veya _bin_ dosya yolu.");
            return -1;
        }

        std::vector<uint8_t> binBytes;
        std::string ioErr;
        if (!ReadAllBytesUtf8(bin_path, binBytes, ioErr)) {
            WriteSafeCString(err_buf, err_cap, ioErr);
            return -2;
        }

        char sha256Hex[65]{};
        char sha512Hex[129]{};
        if (boost_hb_sha256_hex(binBytes.data(), binBytes.size(), sha256Hex) != 0 ||
            boost_hb_sha512_hex(binBytes.data(), binBytes.size(), sha512Hex) != 0) {
            WriteSafeCString(err_buf, err_cap, "SHA-256/SHA-512 hesaplama hatasi.");
            return -3;
        }
        const uint64_t crc64Val = ComputeCrc64(binBytes.data(), binBytes.size());

        std::ostringstream oss;
        oss << "FORMAT=BCFMLZU-HASH-V5\n";
        oss << "SIGNER=Boost-BCFMLZU-v5.0\n";
        oss << "BIN_BYTES=" << binBytes.size() << "\n";
        oss << "BIN_CRC64=" << FormatCrc64Hex(crc64Val) << "\n";
        oss << "BIN_SHA256=" << sha256Hex << "\n";
        oss << "BIN_SHA512=" << sha512Hex << "\n";

        if (artifact_path != nullptr && artifact_path[0] != '\0') {
            std::vector<uint8_t> artBytes;
            std::string artErr;
            if (ReadAllBytesUtf8(artifact_path, artBytes, artErr)) {
                char artSha256[65]{};
                if (boost_hb_sha256_hex(artBytes.data(), artBytes.size(), artSha256) == 0) {
                    const uint64_t artCrc = ComputeCrc64(artBytes.data(), artBytes.size());
                    oss << "ARTIFACT_BYTES=" << artBytes.size() << "\n";
                    oss << "ARTIFACT_CRC64=" << FormatCrc64Hex(artCrc) << "\n";
                    oss << "ARTIFACT_SHA256=" << artSha256 << "\n";
                }
            }
        }

        std::ofstream ofs(hash_file_path, std::ios::binary | std::ios::trunc);
        if (!ofs.is_open()) {
            WriteSafeCString(err_buf, err_cap, std::string("Manifest dosyasi yazilamadi: ") + hash_file_path);
            return -4;
        }
        const std::string text = oss.str();
        ofs.write(text.data(), static_cast<std::streamsize>(text.size()));
        if (!ofs) {
            WriteSafeCString(err_buf, err_cap, "Manifest yazma akisi hatasi.");
            return -5;
        }
        WriteSafeCString(err_buf, err_cap, "");
        return 0;
    } catch (...) {
        WriteSafeCString(err_buf, err_cap, "Beklenmeyen kripto manifest yazma istisnasi.");
        return -99;
    }
}

BOOST_HASH_BCFMLZU_API int32_t boost_hb_verify_hash_manifest(
    const char* hash_file_path,
    const char* bin_path,
    char* out_report,
    size_t report_cap
) {
    try {
        if (hash_file_path == nullptr || hash_file_path[0] == '\0' ||
            bin_path == nullptr || bin_path[0] == '\0') {
            WriteSafeCString(out_report, report_cap, "HATA: Gecersiz manifest veya _bin_ yolu.");
            return -1;
        }

        std::ifstream mfs(hash_file_path, std::ios::binary);
        if (!mfs.is_open()) {
            WriteSafeCString(out_report, report_cap, "HATA: Manifest dosyasi acilamadi.");
            return -2;
        }

        std::string expSha256;
        std::string expSha512;
        std::string expCrc64;
        std::string line;
        while (std::getline(mfs, line)) {
            const std::string trimmed = TrimLine(line);
            const size_t eq = trimmed.find('=');
            if (eq == std::string::npos) {
                continue;
            }
            const std::string key = trimmed.substr(0U, eq);
            const std::string val = trimmed.substr(eq + 1U);
            if (key == "BIN_SHA256") {
                expSha256 = val;
            } else if (key == "BIN_SHA512") {
                expSha512 = val;
            } else if (key == "BIN_CRC64") {
                expCrc64 = val;
            }
        }

        if (expSha256.size() != 64U) {
            WriteSafeCString(out_report, report_cap, "HATA: Manifestte gecerli BIN_SHA256 bulunamadi.");
            return -3;
        }

        std::vector<uint8_t> binBytes;
        std::string ioErr;
        if (!ReadAllBytesUtf8(bin_path, binBytes, ioErr)) {
            WriteSafeCString(out_report, report_cap, std::string("HATA: ") + ioErr);
            return -4;
        }

        char actualSha256[65]{};
        char actualSha512[129]{};
        if (boost_hb_sha256_hex(binBytes.data(), binBytes.size(), actualSha256) != 0 ||
            boost_hb_sha512_hex(binBytes.data(), binBytes.size(), actualSha512) != 0) {
            WriteSafeCString(out_report, report_cap, "HATA: _bin_ ozeti hesaplanamadi.");
            return -5;
        }
        const std::string actualCrc64Full = FormatCrc64Hex(ComputeCrc64(binBytes.data(), binBytes.size()));
        // BCFMLZU _bin_ biçimi son 8 baytta CRC-64 altbilgisi (footer) taşır ve _hash_ içindeki
        // BIN_CRC64 alanı başlık+yük (footer hariç) CRC-64 değerini kaydeder; her iki biçim desteklenir.
        std::string actualCrc64Payload;
        if (binBytes.size() > 32U && std::memcmp(binBytes.data(), "BCFMLZU\0", 8U) == 0) {
            actualCrc64Payload = FormatCrc64Hex(ComputeCrc64(binBytes.data(), binBytes.size() - 8U));
        }

        const bool ok256 = boost_hb_constant_time_eq(
            reinterpret_cast<const uint8_t*>(expSha256.data()),
            reinterpret_cast<const uint8_t*>(actualSha256),
            64U
        ) == 1;

        bool ok512 = true;
        if (!expSha512.empty()) {
            ok512 = (expSha512.size() == 128U) &&
                    (boost_hb_constant_time_eq(
                         reinterpret_cast<const uint8_t*>(expSha512.data()),
                         reinterpret_cast<const uint8_t*>(actualSha512),
                         128U) == 1);
        }

        bool okCrc = true;
        if (!expCrc64.empty()) {
            const bool matchFull = (expCrc64.size() == 16U) &&
                                   (boost_hb_constant_time_eq(
                                        reinterpret_cast<const uint8_t*>(expCrc64.data()),
                                        reinterpret_cast<const uint8_t*>(actualCrc64Full.data()),
                                        16U) == 1);
            const bool matchPayload = !actualCrc64Payload.empty() &&
                                      (expCrc64.size() == 16U) &&
                                      (boost_hb_constant_time_eq(
                                           reinterpret_cast<const uint8_t*>(expCrc64.data()),
                                           reinterpret_cast<const uint8_t*>(actualCrc64Payload.data()),
                                           16U) == 1);
            okCrc = matchFull || matchPayload;
        }

        std::ostringstream rep;
        rep << "SHA256=" << (ok256 ? "OK" : "FAIL")
            << " | SHA512=" << (ok512 ? "OK" : "FAIL")
            << " | CRC64=" << (okCrc ? "OK" : "FAIL")
            << " | BYTES=" << binBytes.size();
        WriteSafeCString(out_report, report_cap, rep.str());

        return (ok256 && ok512 && okCrc) ? 0 : -6;
    } catch (...) {
        WriteSafeCString(out_report, report_cap, "HATA: Manifest dogrulama istisnasi.");
        return -99;
    }
}

BOOST_HASH_BCFMLZU_API const char* boost_hb_version(void) {
    return "Boost-hash-bcfmlzu-5.0.0";
}

BOOST_EXTERN_C_END
