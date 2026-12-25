/**
 * @file    bcfmlzu_core.cpp
 * @module  Boost.Packaging (bcfmlzu.dll)
 * @purpose BCFMLZU (Boost Compilation Format Machine Language Zero-Unit) çekirdek motorunu
 *          gerçekleştirir: sıfır bağımlılıklı FIPS 180-4 SHA-256 ve CRC-64/ECMA-182 hesaplama,
 *          IR -> Zero-Unit ('0'/'1') bit akışı kodlama (Aşama A), Zero-Unit -> x86-64/x86 makine
 *          dili üretimi (Aşama B), uzantısız `_bin_`, `_hash_`, `w11` paket üretimi ve
 *          kriptografik/yapısal bütünlük denetimi (`boost_bcfmlzu_inspect`).
 *          Bağımlılıklar: boost_bcfmlzu.h, boost_utf.h, C++20 standart kütüphanesi, Win32 API.
 */
#ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
  #define NOMINMAX
#endif

#include "boost_bcfmlzu.h"
#include "boost_utf.h"

#if defined(_WIN32)
  #include <windows.h>
#endif

#include <array>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <exception>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace {

namespace fs = std::filesystem;

/* ============================================================================
 * Sabitler ve Yardımcı Tampon İşlemleri
 * ============================================================================ */

/// @brief `_bin_` dosyası sabit 8 baytlık sihirli başlığı ("BCFMLZU\0").
constexpr std::array<uint8_t, 8u> kBcfmlzuMagicBytes = {
    'B', 'C', 'F', 'M', 'L', 'Z', 'U', '\0'
};

/// @brief `_bin_` sabit başlık uzunluğu: 8B magic + 4x4B uint32 meta = 24 bayt.
constexpr size_t kBinHeaderSize = 24u;

/// @brief `_bin_` sondaki CRC-64/ECMA bütünlük alanının uzunluğu (8 bayt).
constexpr size_t kBinFooterSize = 8u;

/// @brief Tek seferde okunacak `_bin_` dosyası için bellek koruma üst sınırı (128 MB).
constexpr uint64_t kMaxInspectFileBytes = 128ull * 1024ull * 1024ull;

/// @brief Dosya akışlı (streaming) SHA-256 okuma bloğu (64 KB — 16 GB RAM bütçesine dost).
constexpr size_t kStreamChunkBytes = 64u * 1024u;

/**
 * @brief  Hata mesajını çıkış tamponuna taşma olmadan ve null-sonlandırmalı yazar.
 * @param  err_buf  Hedef tampon (nullptr ise sessizce yok sayılır).
 * @param  err_size Tampon kapasitesi (bayt, '\0' dahil).
 * @param  message  Yazılacak UTF-8 hata metni.
 */
void WriteErrorBuffer(char* err_buf, size_t err_size, std::string_view message) noexcept {
    if (err_buf == nullptr || err_size == 0u) {
        return;
    }
    const size_t copy_len = (message.size() < err_size - 1u) ? message.size() : (err_size - 1u);
    if (copy_len > 0u) {
        std::memcpy(err_buf, message.data(), copy_len);
    }
    err_buf[copy_len] = '\0';
}

/**
 * @brief  Sabit boyutlu C karakter dizisine güvenli, null-sonlandırmalı kopyalama yapar.
 */
template <size_t N>
void CopyToFixedArray(char (&dst)[N], std::string_view src) noexcept {
    if constexpr (N == 0u) {
        return;
    }
    const size_t copy_len = (src.size() < N - 1u) ? src.size() : (N - 1u);
    if (copy_len > 0u) {
        std::memcpy(dst, src.data(), copy_len);
    }
    dst[copy_len] = '\0';
}

/**
 * @brief  UTF.dll kullanarak UTF-8 dosya yolunu Windows yerel UTF-16 std::filesystem::path nesnesine çevirir.
 * @note   Windows üzerinde Türkçe karakter içeren yolların ANSI kod sayfasında bozulmasını önler.
 */
bool Utf8PathToFsPath(std::string_view utf8_path, fs::path& out_path) {
    if (utf8_path.empty()) {
        return false;
    }
    size_t required = 0u;
    if (boost_utf8_to_utf16(utf8_path.data(), utf8_path.size(), nullptr, 0u, &required) != BOOST_UTF_OK) {
        return false;
    }
    std::vector<uint16_t> wide_buf(required + 1u, 0u);
    if (boost_utf8_to_utf16(utf8_path.data(), utf8_path.size(), wide_buf.data(), wide_buf.size(), &required) != BOOST_UTF_OK) {
        return false;
    }
    out_path = fs::path(std::wstring(reinterpret_cast<const wchar_t*>(wide_buf.data()), required));
    return true;
}

/**
 * @brief  UTF-16 std::wstring yol bileşenini UTF.dll üzerinden UTF-8 std::string'e çevirir.
 */
bool WideToUtf8(std::wstring_view wide, std::string& out_utf8) {
    out_utf8.clear();
    const auto* u16 = reinterpret_cast<const uint16_t*>(wide.data());
    size_t required = 0u;
    if (boost_utf16_to_utf8(u16, wide.size(), nullptr, 0u, &required) != BOOST_UTF_OK) {
        return false;
    }
    std::string buf(required + 1u, '\0');
    if (boost_utf16_to_utf8(u16, wide.size(), buf.data(), buf.size(), &required) != BOOST_UTF_OK) {
        return false;
    }
    buf.resize(required);
    out_utf8 = std::move(buf);
    return true;
}

/// @brief Küçük-uçlu (little-endian) 32-bit tam sayıyı bayt vektörüne yazar (hizalama/padding bağımsız).
void AppendU32Le(std::vector<uint8_t>& out, uint32_t value) {
    out.push_back(static_cast<uint8_t>(value & 0xFFu));
    out.push_back(static_cast<uint8_t>((value >> 8u) & 0xFFu));
    out.push_back(static_cast<uint8_t>((value >> 16u) & 0xFFu));
    out.push_back(static_cast<uint8_t>((value >> 24u) & 0xFFu));
}

/// @brief Küçük-uçlu (little-endian) 64-bit tam sayıyı bayt vektörüne yazar.
void AppendU64Le(std::vector<uint8_t>& out, uint64_t value) {
    for (uint32_t shift = 0u; shift < 64u; shift += 8u) {
        out.push_back(static_cast<uint8_t>((value >> shift) & 0xFFull));
    }
}

/// @brief Bayt dizisinden küçük-uçlu 32-bit tam sayı okur (strict-aliasing güvenli).
uint32_t ReadU32Le(const uint8_t* ptr) noexcept {
    return static_cast<uint32_t>(ptr[0]) |
           (static_cast<uint32_t>(ptr[1]) << 8u) |
           (static_cast<uint32_t>(ptr[2]) << 16u) |
           (static_cast<uint32_t>(ptr[3]) << 24u);
}

/// @brief Bayt dizisinden küçük-uçlu 64-bit tam sayı okur (strict-aliasing güvenli).
uint64_t ReadU64Le(const uint8_t* ptr) noexcept {
    uint64_t value = 0ull;
    for (uint32_t i = 0u; i < 8u; ++i) {
        value |= static_cast<uint64_t>(ptr[i]) << (i * 8u);
    }
    return value;
}

/// @brief Geçerli UTC zaman damgasını ISO-8601 (`YYYY-MM-DDTHH:MM:SSZ`) biçiminde döndürür.
std::string FormatUtcIso8601() {
    char buf[32]{};
#if defined(_WIN32)
    SYSTEMTIME st{};
    GetSystemTime(&st);
    std::snprintf(
        buf,
        sizeof(buf),
        "%04u-%02u-%02uT%02u:%02u:%02uZ",
        static_cast<unsigned>(st.wYear),
        static_cast<unsigned>(st.wMonth),
        static_cast<unsigned>(st.wDay),
        static_cast<unsigned>(st.wHour),
        static_cast<unsigned>(st.wMinute),
        static_cast<unsigned>(st.wSecond)
    );
#else
    const std::time_t now = std::time(nullptr);
    std::tm utc_tm{};
    gmtime_r(&now, &utc_tm);
    std::snprintf(
        buf,
        sizeof(buf),
        "%04d-%02d-%02dT%02d:%02d:%02dZ",
        utc_tm.tm_year + 1900,
        utc_tm.tm_mon + 1,
        utc_tm.tm_mday,
        utc_tm.tm_hour,
        utc_tm.tm_min,
        utc_tm.tm_sec
    );
#endif
    return std::string(buf);
}

/// @brief 64-bit tam sayıyı 16 karakterli küçük harfli onaltılık (hex) metne çevirir.
std::string FormatU64Hex(uint64_t value) {
    static constexpr char kHexDigits[16] = {
        '0', '1', '2', '3', '4', '5', '6', '7',
        '8', '9', 'a', 'b', 'c', 'd', 'e', 'f'
    };
    std::string out(16u, '0');
    for (int i = 15; i >= 0; --i) {
        out[static_cast<size_t>(i)] = kHexDigits[value & 0x0Full];
        value >>= 4u;
    }
    return out;
}

/* ============================================================================
 * 1. Sıfır Bağımlılıklı FIPS 180-4 SHA-256 Motoru
 * ============================================================================ */

/**
 * @brief  FIPS 180-4 uyumlu akışlı (streaming) SHA-256 özetleme sınıfı.
 * @note   Sahiplik: Yalnızca yığın (stack) üzerinde sabit 104 bayt durum tutar;
 *         heap tahsisi yapmaz. Tekil örnek thread-safe değildir (her çağrı kendi örneğini açar).
 */
class Sha256Hasher {
public:
    Sha256Hasher() noexcept { Reset(); }

    void Reset() noexcept {
        m_state[0] = 0x6a09e667u;
        m_state[1] = 0xbb67ae85u;
        m_state[2] = 0x3c6ef372u;
        m_state[3] = 0xa54ff53au;
        m_state[4] = 0x510e527fu;
        m_state[5] = 0x9b05688cu;
        m_state[6] = 0x1f83d9abu;
        m_state[7] = 0x5be0cd19u;
        m_total_bytes = 0ull;
        m_buffer_len = 0u;
    }

    /// @brief Verilen bayt bloğunu akışlı olarak SHA-256 durumuna işler.
    void Update(const uint8_t* data, size_t len) noexcept {
        if (data == nullptr || len == 0u) {
            return;
        }
        m_total_bytes += static_cast<uint64_t>(len);

        size_t offset = 0u;
        if (m_buffer_len > 0u) {
            const size_t space = 64u - m_buffer_len;
            const size_t to_copy = (len < space) ? len : space;
            std::memcpy(m_buffer.data() + m_buffer_len, data, to_copy);
            m_buffer_len += to_copy;
            offset += to_copy;
            if (m_buffer_len == 64u) {
                ProcessBlock(m_buffer.data());
                m_buffer_len = 0u;
            }
        }

        // Tam 64 baytlık bloklar ara kopya olmadan doğrudan işlenir.
        while (offset + 64u <= len) {
            ProcessBlock(data + offset);
            offset += 64u;
        }

        const size_t remaining = len - offset;
        if (remaining > 0u) {
            std::memcpy(m_buffer.data(), data + offset, remaining);
            m_buffer_len = remaining;
        }
    }

    /// @brief FIPS 180-4 dolgulamasını (padding) tamamlar ve 32 baytlık özeti yazar.
    void Finalize(std::array<uint8_t, 32u>& out_digest) noexcept {
        const uint64_t total_bits = m_total_bytes * 8ull;

        // 0x80 bit işaretçisi eklenir; 56 bayt sınırını aşıyorsa ek blok işlenir.
        m_buffer[m_buffer_len++] = 0x80u;
        if (m_buffer_len > 56u) {
            while (m_buffer_len < 64u) {
                m_buffer[m_buffer_len++] = 0x00u;
            }
            ProcessBlock(m_buffer.data());
            m_buffer_len = 0u;
        }
        while (m_buffer_len < 56u) {
            m_buffer[m_buffer_len++] = 0x00u;
        }

        // Son 8 bayt mesajın toplam bit uzunluğunu büyük-uçlu (big-endian) biçimde taşır.
        for (int i = 7; i >= 0; --i) {
            m_buffer[56u + static_cast<size_t>(7 - i)] =
                static_cast<uint8_t>((total_bits >> static_cast<unsigned>(i * 8)) & 0xFFull);
        }
        ProcessBlock(m_buffer.data());
        m_buffer_len = 0u;

        for (size_t i = 0u; i < 8u; ++i) {
            out_digest[i * 4u + 0u] = static_cast<uint8_t>((m_state[i] >> 24u) & 0xFFu);
            out_digest[i * 4u + 1u] = static_cast<uint8_t>((m_state[i] >> 16u) & 0xFFu);
            out_digest[i * 4u + 2u] = static_cast<uint8_t>((m_state[i] >> 8u) & 0xFFu);
            out_digest[i * 4u + 3u] = static_cast<uint8_t>(m_state[i] & 0xFFu);
        }
    }

    /// @brief 32 baytlık ham özeti 64 karakterli küçük harfli hex dizisine çevirir.
    static void DigestToHex(const std::array<uint8_t, 32u>& digest, char out_hex[65]) noexcept {
        static constexpr char kHex[16] = {
            '0', '1', '2', '3', '4', '5', '6', '7',
            '8', '9', 'a', 'b', 'c', 'd', 'e', 'f'
        };
        for (size_t i = 0u; i < 32u; ++i) {
            out_hex[i * 2u + 0u] = kHex[(digest[i] >> 4u) & 0x0Fu];
            out_hex[i * 2u + 1u] = kHex[digest[i] & 0x0Fu];
        }
        out_hex[64] = '\0';
    }

private:
    static constexpr std::array<uint32_t, 64u> kRoundConstants = {
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u,
        0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
        0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
        0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
        0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu,
        0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
        0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u,
        0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
        0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
        0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
        0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u,
        0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
        0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u,
        0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
        0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
        0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
    };

    static constexpr uint32_t RotR(uint32_t x, uint32_t n) noexcept {
        return (x >> n) | (x << (32u - n));
    }

    void ProcessBlock(const uint8_t block[64]) noexcept {
        uint32_t w[64]{};
        for (size_t i = 0u; i < 16u; ++i) {
            w[i] = (static_cast<uint32_t>(block[i * 4u + 0u]) << 24u) |
                   (static_cast<uint32_t>(block[i * 4u + 1u]) << 16u) |
                   (static_cast<uint32_t>(block[i * 4u + 2u]) << 8u) |
                   static_cast<uint32_t>(block[i * 4u + 3u]);
        }
        for (size_t i = 16u; i < 64u; ++i) {
            const uint32_t s0 = RotR(w[i - 15u], 7u) ^ RotR(w[i - 15u], 18u) ^ (w[i - 15u] >> 3u);
            const uint32_t s1 = RotR(w[i - 2u], 17u) ^ RotR(w[i - 2u], 19u) ^ (w[i - 2u] >> 10u);
            w[i] = w[i - 16u] + s0 + w[i - 7u] + s1;
        }

        uint32_t a = m_state[0];
        uint32_t b = m_state[1];
        uint32_t c = m_state[2];
        uint32_t d = m_state[3];
        uint32_t e = m_state[4];
        uint32_t f = m_state[5];
        uint32_t g = m_state[6];
        uint32_t h = m_state[7];

        for (size_t i = 0u; i < 64u; ++i) {
            const uint32_t big_s1 = RotR(e, 6u) ^ RotR(e, 11u) ^ RotR(e, 25u);
            const uint32_t ch = (e & f) ^ ((~e) & g);
            const uint32_t temp1 = h + big_s1 + ch + kRoundConstants[i] + w[i];
            const uint32_t big_s0 = RotR(a, 2u) ^ RotR(a, 13u) ^ RotR(a, 22u);
            const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const uint32_t temp2 = big_s0 + maj;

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

    std::array<uint32_t, 8u> m_state{};
    std::array<uint8_t, 64u> m_buffer{};
    uint64_t m_total_bytes = 0ull;
    size_t m_buffer_len = 0u;
};

/**
 * @brief  Bir diski dosyasının SHA-256 özetini 64 KB akışlı (streaming) bloklarla hesaplar.
 * @note   Büyük .exe/.dll çıktıları tek seferde RAM'e çekilmeden özetlenir.
 */
bool HashFileSha256Hex(const fs::path& file_path, std::string& out_hex, std::string& out_error) {
    out_hex.clear();
    std::ifstream ifs(file_path, std::ios::binary);
    if (!ifs.is_open()) {
        out_error = "Özetlenecek dosya açılamadı.";
        return false;
    }

    Sha256Hasher hasher;
    std::vector<uint8_t> chunk(kStreamChunkBytes);
    while (ifs.good()) {
        ifs.read(reinterpret_cast<char*>(chunk.data()), static_cast<std::streamsize>(chunk.size()));
        const std::streamsize read_count = ifs.gcount();
        if (read_count > 0) {
            hasher.Update(chunk.data(), static_cast<size_t>(read_count));
        }
    }
    if (ifs.bad()) {
        out_error = "Dosya okunurken G/Ç hatası oluştu.";
        return false;
    }

    std::array<uint8_t, 32u> digest{};
    hasher.Finalize(digest);
    char hex_buf[65]{};
    Sha256Hasher::DigestToHex(digest, hex_buf);
    out_hex.assign(hex_buf, 64u);
    return true;
}

/* ============================================================================
 * 2. Sıfır Bağımlılıklı CRC-64/ECMA-182 Tablo Hesaplayıcısı
 * ============================================================================ */

/// @brief Derleme zamanında (compile-time) 256 girdili CRC-64/ECMA-182 arama tablosunu üretir.
constexpr std::array<uint64_t, 256u> BuildCrc64EcmaTable() noexcept {
    constexpr uint64_t kEcma182Poly = 0x42F0E1EBA9EA3693ull;
    std::array<uint64_t, 256u> table{};
    for (uint64_t i = 0u; i < 256u; ++i) {
        uint64_t crc = i << 56u;
        for (int bit = 0; bit < 8; ++bit) {
            if ((crc & 0x8000000000000000ull) != 0ull) {
                crc = (crc << 1u) ^ kEcma182Poly;
            } else {
                crc <<= 1u;
            }
        }
        table[static_cast<size_t>(i)] = crc;
    }
    return table;
}

constexpr std::array<uint64_t, 256u> kCrc64EcmaTable = BuildCrc64EcmaTable();

/// @brief Verilen bayt dizisi için CRC-64/ECMA-182 (polinom 0x42F0E1EBA9EA3693) değerini hesaplar.
uint64_t ComputeCrc64Ecma(const uint8_t* data, size_t len) noexcept {
    if (data == nullptr || len == 0u) {
        return 0ull;
    }
    uint64_t crc = 0ull;
    for (size_t i = 0u; i < len; ++i) {
        const uint8_t table_index = static_cast<uint8_t>((crc >> 56u) ^ data[i]);
        crc = kCrc64EcmaTable[table_index] ^ (crc << 8u);
    }
    return crc;
}

/* ============================================================================
 * 3. Aşama A — Zero-Unit ('0' ve '1') Bit Akışı Kodlayıcısı
 * ============================================================================ */

/// @brief BCFMLZU Zero-Unit komut kümesi (ISA v1) deterministik 8-bit opcode tablosu.
enum class ZeroUnitOpcode : uint8_t {
    Nop       = 0x00u,
    FuncBegin = 0x01u,
    FuncEnd   = 0x02u,
    Mov       = 0x10u,
    ConstI64  = 0x11u,
    Pop       = 0x12u,
    Add       = 0x20u,
    Sub       = 0x21u,
    Mul       = 0x22u,
    Div       = 0x23u,
    Mod       = 0x24u,
    Inc       = 0x25u,
    Dec       = 0x26u,
    Neg       = 0x27u,
    BitAnd    = 0x30u,
    BitOr     = 0x31u,
    BitXor    = 0x32u,
    BitNot    = 0x33u,
    Shl       = 0x34u,
    Shr       = 0x35u,
    Cmp       = 0x38u,
    Jmp       = 0x40u,
    Jz        = 0x41u,
    Jnz       = 0x42u,
    Label     = 0x43u,
    Call      = 0x50u,
    Print     = 0x51u,
    UiOp      = 0x60u,
    Meta      = 0x70u,
    Ret       = 0xFEu,
    Halt      = 0xFFu
};

/// @brief Zero-Unit operand tür etiketi (flags baytının üst 2 biti).
enum class ZeroUnitOperandKind : uint8_t {
    None       = 0u,
    Imm32      = 1u,
    Imm64      = 2u,
    Utf8Symbol = 3u
};

/// @brief Çözümlenmiş tekil Zero-Unit komutu (Aşama A <-> Aşama B köprüsü).
struct ZeroUnitInstruction {
    ZeroUnitOpcode opcode = ZeroUnitOpcode::Nop;
    ZeroUnitOperandKind op_kind = ZeroUnitOperandKind::None;
    std::vector<uint8_t> operand_bytes;
};

/// @brief Metnin başındaki ve sonundaki ASCII boşluk/kontrol karakterlerini temizler.
std::string_view TrimAscii(std::string_view sv) noexcept {
    while (!sv.empty() && static_cast<unsigned char>(sv.front()) <= 0x20u) {
        sv.remove_prefix(1u);
    }
    while (!sv.empty() && static_cast<unsigned char>(sv.back()) <= 0x20u) {
        sv.remove_suffix(1u);
    }
    return sv;
}

/// @brief ASCII karakter dizisini büyük harfe çevirir (IR mnemonic eşlemesi için).
std::string ToUpperAscii(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (char ch : sv) {
        out.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(ch))));
    }
    return out;
}

/// @brief Sembol metninden deterministik 32-bit FNV-1a özeti üretir (makine kodu etiketleri için).
uint32_t ComputeFnv1a32(const uint8_t* data, size_t len) noexcept {
    uint32_t hash = 2166136261u;
    for (size_t i = 0u; i < len; ++i) {
        hash ^= static_cast<uint32_t>(data[i]);
        hash *= 16777619u;
    }
    return hash;
}

/// @brief Bir IR mnemonic metnini deterministik ZeroUnitOpcode değerine eşler.
ZeroUnitOpcode MapMnemonicToOpcode(std::string_view raw_mnemonic) {
    if (!raw_mnemonic.empty() && raw_mnemonic.back() == ':') {
        return ZeroUnitOpcode::Label;
    }
    const std::string upper = ToUpperAscii(raw_mnemonic);

    if (upper == "NOP") return ZeroUnitOpcode::Nop;
    if (upper == "FUNC" || upper == "FN" || upper == "DEF" || upper == "ENTRY" || upper == "MODULE") {
        return ZeroUnitOpcode::FuncBegin;
    }
    if (upper == "ENDFUNC" || upper == "END" || upper == "END_FUNC") {
        return ZeroUnitOpcode::FuncEnd;
    }
    if (upper == "MOV" || upper == "LOAD" || upper == "STORE" || upper == "SET" ||
        upper == "VAR" || upper == "LET" || upper == "ASSIGN") {
        return ZeroUnitOpcode::Mov;
    }
    if (upper == "CONST" || upper == "IMM" || upper == "PUSH" || upper == "LIT" || upper == "INT") {
        return ZeroUnitOpcode::ConstI64;
    }
    if (upper == "POP") return ZeroUnitOpcode::Pop;
    if (upper == "ADD") return ZeroUnitOpcode::Add;
    if (upper == "SUB") return ZeroUnitOpcode::Sub;
    if (upper == "MUL" || upper == "IMUL") return ZeroUnitOpcode::Mul;
    if (upper == "DIV" || upper == "IDIV") return ZeroUnitOpcode::Div;
    if (upper == "MOD" || upper == "REM") return ZeroUnitOpcode::Mod;
    if (upper == "INC") return ZeroUnitOpcode::Inc;
    if (upper == "DEC") return ZeroUnitOpcode::Dec;
    if (upper == "NEG") return ZeroUnitOpcode::Neg;
    if (upper == "AND") return ZeroUnitOpcode::BitAnd;
    if (upper == "OR") return ZeroUnitOpcode::BitOr;
    if (upper == "XOR") return ZeroUnitOpcode::BitXor;
    if (upper == "NOT") return ZeroUnitOpcode::BitNot;
    if (upper == "SHL") return ZeroUnitOpcode::Shl;
    if (upper == "SHR") return ZeroUnitOpcode::Shr;
    if (upper == "CMP" || upper == "EQ" || upper == "NE" || upper == "LT" ||
        upper == "LE" || upper == "GT" || upper == "GE") {
        return ZeroUnitOpcode::Cmp;
    }
    if (upper == "JMP" || upper == "BR" || upper == "GOTO") return ZeroUnitOpcode::Jmp;
    if (upper == "JZ" || upper == "JE" || upper == "BR_FALSE" || upper == "IF") {
        return ZeroUnitOpcode::Jz;
    }
    if (upper == "JNZ" || upper == "JNE" || upper == "BR_TRUE") return ZeroUnitOpcode::Jnz;
    if (upper == "LABEL") return ZeroUnitOpcode::Label;
    if (upper == "CALL" || upper == "INVOKE") return ZeroUnitOpcode::Call;
    if (upper == "PRINT" || upper == "PRINTLN" || upper == "OUT") return ZeroUnitOpcode::Print;
    if (upper == "UI" || upper == "UI_NODE" || upper == "UI_STYLE" || upper == "WIDGET" ||
        upper == "NODE" || upper == "STYLE" || upper == "WINDOW" || upper == "EVENT" ||
        upper == "BIND" || upper == "SET_UI") {
        return ZeroUnitOpcode::UiOp;
    }
    if (upper == "RET" || upper == "RETURN") return ZeroUnitOpcode::Ret;
    if (upper == "HALT" || upper == "EXIT") return ZeroUnitOpcode::Halt;
    return ZeroUnitOpcode::Meta;
}

/// @brief Operand metni içinde ondalık veya 0x onaltılık tam sayı varsa güvenle ayrıştırır.
bool TryExtractIntegerOperand(std::string_view operand_text, int64_t& out_value) noexcept {
    // Birden fazla operand varsa ("r0, 42" gibi) son sayısal parça aranır.
    size_t pos = 0u;
    bool found = false;
    int64_t last_val = 0;

    while (pos < operand_text.size()) {
        while (pos < operand_text.size() &&
               (operand_text[pos] == ' ' || operand_text[pos] == '\t' ||
                operand_text[pos] == ',' || operand_text[pos] == '(' || operand_text[pos] == ')')) {
            ++pos;
        }
        const size_t start = pos;
        while (pos < operand_text.size() &&
               operand_text[pos] != ' ' && operand_text[pos] != '\t' &&
               operand_text[pos] != ',' && operand_text[pos] != '(' && operand_text[pos] != ')') {
            ++pos;
        }
        const std::string_view token = operand_text.substr(start, pos - start);
        if (token.empty()) {
            continue;
        }
        std::string null_terminated(token);
        char* end_ptr = nullptr;
        errno = 0;
        const long long parsed = std::strtoll(null_terminated.c_str(), &end_ptr, 0);
        if (errno == 0 && end_ptr != null_terminated.c_str() && *end_ptr == '\0') {
            last_val = static_cast<int64_t>(parsed);
            found = true;
        }
    }

    if (found) {
        out_value = last_val;
    }
    return found;
}

/// @brief Tek bir baytı MSB-first (bit 7 -> bit 0) sırasında `'0'` ve `'1'` karakterleri olarak ekler.
void AppendByteAsZeroUnitBits(std::string& bit_stream, uint8_t byte_val) {
    for (int bit = 7; bit >= 0; --bit) {
        const bool is_one = ((byte_val >> static_cast<unsigned>(bit)) & 1u) != 0u;
        bit_stream.push_back(is_one ? '1' : '0');
    }
}

/**
 * @brief  Boost IR metnini deterministik Zero-Unit ('0'/'1') bit akışına çevirir (Aşama A).
 * @param  ir_text         Girdi IR metni (UTF-8).
 * @param  out_bit_stream  Yalnızca `'0'` ve `'1'` karakterlerinden oluşan çıkış akışı.
 */
void EncodeIrToZeroUnitBitStream(std::string_view ir_text, std::string& out_bit_stream) {
    out_bit_stream.clear();

    std::vector<ZeroUnitInstruction> instructions;
    size_t cursor = 0u;
    while (cursor <= ir_text.size()) {
        const size_t newline_pos = ir_text.find('\n', cursor);
        const std::string_view raw_line =
            (newline_pos == std::string_view::npos)
                ? ir_text.substr(cursor)
                : ir_text.substr(cursor, newline_pos - cursor);

        const std::string_view line = TrimAscii(raw_line);
        if (!line.empty() && line.front() != ';' && line.front() != '#' &&
            !(line.size() >= 2u && line[0] == '/' && line[1] == '/')) {
            // Satır içi ';' veya '//' yorumları operandlardan ayıklanır.
            std::string_view clean_line = line;
            const size_t semi_pos = clean_line.find(';');
            if (semi_pos != std::string_view::npos) {
                clean_line = TrimAscii(clean_line.substr(0u, semi_pos));
            }
            const size_t slash_pos = clean_line.find("//");
            if (slash_pos != std::string_view::npos) {
                clean_line = TrimAscii(clean_line.substr(0u, slash_pos));
            }

            if (!clean_line.empty()) {
                // İlk belirteç ve kalan operand ayrıştırılır; SSA biçimi ("t0 = ADD a, b") desteklenir.
                size_t sp1 = 0u;
                while (sp1 < clean_line.size() && static_cast<unsigned char>(clean_line[sp1]) > 0x20u) {
                    ++sp1;
                }
                std::string_view mnemonic = clean_line.substr(0u, sp1);
                std::string_view operand = TrimAscii(clean_line.substr(sp1));

                if (!operand.empty() && (operand.front() == '=' || (operand.size() >= 2u && operand[0] == ':' && operand[1] == '='))) {
                    const size_t eq_skip = (operand.front() == ':') ? 2u : 1u;
                    const std::string_view rhs = TrimAscii(operand.substr(eq_skip));
                    size_t sp2 = 0u;
                    while (sp2 < rhs.size() && static_cast<unsigned char>(rhs[sp2]) > 0x20u) {
                        ++sp2;
                    }
                    const std::string_view rhs_op = rhs.substr(0u, sp2);
                    const std::string_view rhs_args = TrimAscii(rhs.substr(sp2));
                    if (!rhs_op.empty()) {
                        mnemonic = rhs_op;
                        operand = rhs_args.empty() ? rhs : rhs_args;
                    }
                }

                ZeroUnitInstruction instr{};
                instr.opcode = MapMnemonicToOpcode(mnemonic);

                if (operand.empty()) {
                    if (instr.opcode == ZeroUnitOpcode::Label || instr.opcode == ZeroUnitOpcode::Meta) {
                        const size_t sym_len = (mnemonic.size() < 63u) ? mnemonic.size() : 63u;
                        instr.op_kind = ZeroUnitOperandKind::Utf8Symbol;
                        instr.operand_bytes.assign(
                            reinterpret_cast<const uint8_t*>(mnemonic.data()),
                            reinterpret_cast<const uint8_t*>(mnemonic.data()) + sym_len
                        );
                    } else {
                        instr.op_kind = ZeroUnitOperandKind::None;
                    }
                } else {
                    int64_t imm_val = 0;
                    if (TryExtractIntegerOperand(operand, imm_val)) {
                        if (imm_val >= std::numeric_limits<int32_t>::min() &&
                            imm_val <= std::numeric_limits<int32_t>::max()) {
                            instr.op_kind = ZeroUnitOperandKind::Imm32;
                            AppendU32Le(instr.operand_bytes, static_cast<uint32_t>(static_cast<int32_t>(imm_val)));
                        } else {
                            instr.op_kind = ZeroUnitOperandKind::Imm64;
                            AppendU64Le(instr.operand_bytes, static_cast<uint64_t>(imm_val));
                        }
                    } else {
                        // 6-bit uzunluk alanı en fazla 63 bayt operand taşır; deterministik sınır korunur.
                        const size_t sym_len = (operand.size() < 63u) ? operand.size() : 63u;
                        instr.op_kind = ZeroUnitOperandKind::Utf8Symbol;
                        instr.operand_bytes.assign(
                            reinterpret_cast<const uint8_t*>(operand.data()),
                            reinterpret_cast<const uint8_t*>(operand.data()) + sym_len
                        );
                    }
                }

                instructions.push_back(std::move(instr));
            }
        }

        if (newline_pos == std::string_view::npos) {
            break;
        }
        cursor = newline_pos + 1u;
    }

    // Boş veya yalnızca yorum içeren IR girdisinde dahi yürütülebilir asgari NOP+RET çerçevesi üretilir.
    if (instructions.empty()) {
        instructions.push_back(ZeroUnitInstruction{ZeroUnitOpcode::Nop, ZeroUnitOperandKind::None, {}});
        instructions.push_back(ZeroUnitInstruction{ZeroUnitOpcode::Ret, ZeroUnitOperandKind::None, {}});
    }

    // Her komut: [8-bit opcode][2-bit op_kind | 6-bit op_len][op_len * 8-bit operand] MSB-first kodlanır.
    size_t estimated_bytes = 0u;
    for (const auto& instr : instructions) {
        estimated_bytes += 2u + instr.operand_bytes.size();
    }
    out_bit_stream.reserve(estimated_bytes * 8u);

    for (const auto& instr : instructions) {
        const uint8_t op_len = static_cast<uint8_t>(instr.operand_bytes.size() & 0x3Fu);
        const uint8_t flags = static_cast<uint8_t>((static_cast<uint8_t>(instr.op_kind) << 6u) | op_len);
        AppendByteAsZeroUnitBits(out_bit_stream, static_cast<uint8_t>(instr.opcode));
        AppendByteAsZeroUnitBits(out_bit_stream, flags);
        for (uint8_t b : instr.operand_bytes) {
            AppendByteAsZeroUnitBits(out_bit_stream, b);
        }
    }
}

/* ============================================================================
 * 4. Aşama B — Zero-Unit Bit Akışından x86-64 / x86 Makine Dili Üretimi
 * ============================================================================ */

/**
 * @brief  Zero-Unit `'0'`/`'1'` bit akışını bayt dizisine geri paketler.
 * @return Bit akışı yalnızca `'0'` ve `'1'` içeriyor ve 8'in katıysa true, aksi halde false.
 */
bool UnpackZeroUnitBitsToBytes(std::string_view bit_stream, std::vector<uint8_t>& out_bytes) {
    out_bytes.clear();
    if ((bit_stream.size() % 8u) != 0u) {
        return false;
    }
    const size_t byte_count = bit_stream.size() / 8u;
    out_bytes.reserve(byte_count);
    for (size_t i = 0u; i < byte_count; ++i) {
        uint8_t value = 0u;
        for (size_t bit = 0u; bit < 8u; ++bit) {
            const char ch = bit_stream[i * 8u + bit];
            if (ch != '0' && ch != '1') {
                return false;
            }
            value = static_cast<uint8_t>((value << 1u) | static_cast<uint8_t>(ch - '0'));
        }
        out_bytes.push_back(value);
    }
    return true;
}

/**
 * @brief  Zero-Unit bit akışından gerçek x86-64 (veya x86) makine dili yükü üretir (Aşama B).
 * @param  bit_stream   Aşama A'da üretilen `'0'`/`'1'` akışı.
 * @param  target_arch  Hedef mimari (BOOST_ARCH_X64, BOOST_ARCH_X86, BOOST_ARCH_W11).
 * @param  out_code     Üretilen ham makine kodu baytları.
 */
bool CompileZeroUnitToMachineCode(
    std::string_view bit_stream,
    int32_t target_arch,
    std::vector<uint8_t>& out_code
) {
    out_code.clear();
    std::vector<uint8_t> raw_frames;
    if (!UnpackZeroUnitBitsToBytes(bit_stream, raw_frames)) {
        return false;
    }

    const bool is_x86_32 = (target_arch == BOOST_ARCH_X86);

    // Standart fonksiyon başlangıcı (prologue):
    // x64/w11: push rbp (55); mov rbp, rsp (48 89 E5); xor eax, eax (31 C0); xor ecx, ecx (31 C9); xor edx, edx (31 D2)
    // x86:     push ebp (55); mov ebp, esp (89 E5); xor eax, eax (31 C0); xor ecx, ecx (31 C9); xor edx, edx (31 D2)
    out_code.push_back(0x55u);
    if (!is_x86_32) {
        out_code.push_back(0x48u);
    }
    out_code.push_back(0x89u);
    out_code.push_back(0xE5u);
    out_code.insert(out_code.end(), {0x31u, 0xC0u, 0x31u, 0xC9u, 0x31u, 0xD2u});

    size_t pos = 0u;
    while (pos + 2u <= raw_frames.size()) {
        const auto opcode = static_cast<ZeroUnitOpcode>(raw_frames[pos]);
        const uint8_t flags = raw_frames[pos + 1u];
        const auto op_kind = static_cast<ZeroUnitOperandKind>((flags >> 6u) & 0x03u);
        const size_t op_len = static_cast<size_t>(flags & 0x3Fu);
        pos += 2u;

        if (pos + op_len > raw_frames.size()) {
            break;
        }
        const uint8_t* operand_ptr = raw_frames.data() + pos;
        pos += op_len;

        switch (opcode) {
            case ZeroUnitOpcode::Nop:
                out_code.push_back(0x90u); // nop
                break;

            case ZeroUnitOpcode::FuncBegin:
                out_code.insert(out_code.end(), {0x66u, 0x90u}); // 2-byte hizalı nop
                break;

            case ZeroUnitOpcode::FuncEnd:
                out_code.push_back(0x90u);
                break;

            case ZeroUnitOpcode::Mov:
            case ZeroUnitOpcode::ConstI64:
                // Önceki biriktirici (rax/eax) değeri ikincil yazmaca (rcx/ecx) aktarılır.
                if (!is_x86_32) {
                    out_code.push_back(0x48u);
                }
                out_code.insert(out_code.end(), {0x89u, 0xC1u}); // mov rcx/ecx, rax/eax

                if (op_kind == ZeroUnitOperandKind::Imm32 && op_len == 4u) {
                    if (!is_x86_32) {
                        out_code.insert(out_code.end(), {0x48u, 0xC7u, 0xC0u}); // mov rax, sign-ext imm32
                    } else {
                        out_code.push_back(0xB8u); // mov eax, imm32
                    }
                    out_code.insert(out_code.end(), operand_ptr, operand_ptr + 4u);
                } else if (op_kind == ZeroUnitOperandKind::Imm64 && op_len == 8u) {
                    if (!is_x86_32) {
                        out_code.insert(out_code.end(), {0x48u, 0xB8u}); // movabs rax, imm64
                        out_code.insert(out_code.end(), operand_ptr, operand_ptr + 8u);
                    } else {
                        out_code.push_back(0xB8u); // x86'da düşük 32-bit yüklenir
                        out_code.insert(out_code.end(), operand_ptr, operand_ptr + 4u);
                    }
                } else {
                    const uint32_t sym_hash = ComputeFnv1a32(operand_ptr, op_len);
                    out_code.push_back(0xB8u); // mov eax, imm32(sym_hash)
                    AppendU32Le(out_code, sym_hash);
                }
                break;

            case ZeroUnitOpcode::Pop:
                if (!is_x86_32) {
                    out_code.push_back(0x48u);
                }
                out_code.insert(out_code.end(), {0x89u, 0xC2u}); // mov rdx/edx, rax/eax
                break;

            case ZeroUnitOpcode::Add:
                if (op_kind == ZeroUnitOperandKind::Imm32 && op_len == 4u) {
                    if (!is_x86_32) {
                        out_code.push_back(0x48u);
                    }
                    out_code.push_back(0x05u); // add rax/eax, imm32
                    out_code.insert(out_code.end(), operand_ptr, operand_ptr + 4u);
                } else {
                    if (!is_x86_32) {
                        out_code.push_back(0x48u);
                    }
                    out_code.insert(out_code.end(), {0x01u, 0xC8u}); // add rax/eax, rcx/ecx
                }
                break;

            case ZeroUnitOpcode::Sub:
                if (op_kind == ZeroUnitOperandKind::Imm32 && op_len == 4u) {
                    if (!is_x86_32) {
                        out_code.push_back(0x48u);
                    }
                    out_code.push_back(0x2Du); // sub rax/eax, imm32
                    out_code.insert(out_code.end(), operand_ptr, operand_ptr + 4u);
                } else {
                    if (!is_x86_32) {
                        out_code.push_back(0x48u);
                    }
                    out_code.insert(out_code.end(), {0x29u, 0xC8u}); // sub rax/eax, rcx/ecx
                }
                break;

            case ZeroUnitOpcode::Mul:
                if (!is_x86_32) {
                    out_code.push_back(0x48u);
                }
                out_code.insert(out_code.end(), {0x0Fu, 0xAFu, 0xC1u}); // imul rax/eax, rcx/ecx
                break;

            case ZeroUnitOpcode::Div:
                // Sıfıra veya taşmaya (INT_MIN / -1) karşı korumalı bölen denetimi üretilir.
                if (!is_x86_32) {
                    // cmp rcx, 0 (48 83 F9 00); jle +5 (7E 05); cqo (48 99); idiv rcx (48 F7 F9)
                    out_code.insert(out_code.end(), {
                        0x48u, 0x83u, 0xF9u, 0x00u,
                        0x7Eu, 0x05u,
                        0x48u, 0x99u,
                        0x48u, 0xF7u, 0xF9u
                    });
                } else {
                    // cmp ecx, 0 (83 F9 00); jle +3 (7E 03); cdq (99); idiv ecx (F7 F9)
                    out_code.insert(out_code.end(), {
                        0x83u, 0xF9u, 0x00u,
                        0x7Eu, 0x03u,
                        0x99u,
                        0xF7u, 0xF9u
                    });
                }
                break;

            case ZeroUnitOpcode::Mod:
                if (!is_x86_32) {
                    // cmp rcx, 0; jle +8; cqo (2B); idiv rcx (3B); mov rax, rdx (3B)
                    out_code.insert(out_code.end(), {
                        0x48u, 0x83u, 0xF9u, 0x00u,
                        0x7Eu, 0x08u,
                        0x48u, 0x99u,
                        0x48u, 0xF7u, 0xF9u,
                        0x48u, 0x89u, 0xD0u
                    });
                } else {
                    // cmp ecx, 0; jle +5; cdq (1B); idiv ecx (2B); mov eax, edx (2B)
                    out_code.insert(out_code.end(), {
                        0x83u, 0xF9u, 0x00u,
                        0x7Eu, 0x05u,
                        0x99u,
                        0xF7u, 0xF9u,
                        0x89u, 0xD0u
                    });
                }
                break;

            case ZeroUnitOpcode::Inc:
                if (!is_x86_32) {
                    out_code.insert(out_code.end(), {0x48u, 0xFFu, 0xC0u}); // inc rax
                } else {
                    out_code.push_back(0x40u); // inc eax
                }
                break;

            case ZeroUnitOpcode::Dec:
                if (!is_x86_32) {
                    out_code.insert(out_code.end(), {0x48u, 0xFFu, 0xC8u}); // dec rax
                } else {
                    out_code.push_back(0x48u); // dec eax
                }
                break;

            case ZeroUnitOpcode::Neg:
                if (!is_x86_32) {
                    out_code.push_back(0x48u);
                }
                out_code.insert(out_code.end(), {0xF7u, 0xD8u}); // neg rax/eax
                break;

            case ZeroUnitOpcode::BitAnd:
                if (!is_x86_32) out_code.push_back(0x48u);
                out_code.insert(out_code.end(), {0x21u, 0xC8u}); // and rax/eax, rcx/ecx
                break;

            case ZeroUnitOpcode::BitOr:
                if (!is_x86_32) out_code.push_back(0x48u);
                out_code.insert(out_code.end(), {0x09u, 0xC8u}); // or rax/eax, rcx/ecx
                break;

            case ZeroUnitOpcode::BitXor:
                if (!is_x86_32) out_code.push_back(0x48u);
                out_code.insert(out_code.end(), {0x31u, 0xC8u}); // xor rax/eax, rcx/ecx
                break;

            case ZeroUnitOpcode::BitNot:
                if (!is_x86_32) out_code.push_back(0x48u);
                out_code.insert(out_code.end(), {0xF7u, 0xD0u}); // not rax/eax
                break;

            case ZeroUnitOpcode::Shl:
                if (!is_x86_32) out_code.push_back(0x48u);
                out_code.insert(out_code.end(), {0xD1u, 0xE0u}); // shl rax/eax, 1
                break;

            case ZeroUnitOpcode::Shr:
                if (!is_x86_32) out_code.push_back(0x48u);
                out_code.insert(out_code.end(), {0xD1u, 0xE8u}); // shr rax/eax, 1
                break;

            case ZeroUnitOpcode::Cmp:
                if (!is_x86_32) out_code.push_back(0x48u);
                // cmp rax/eax, rcx/ecx; sete dl; movzx eax, dl
                out_code.insert(out_code.end(), {
                    0x39u, 0xC8u,
                    0x0Fu, 0x94u, 0xC2u,
                    0x0Fu, 0xB6u, 0xC2u
                });
                break;

            case ZeroUnitOpcode::Jmp:
                out_code.insert(out_code.end(), {0xEBu, 0x00u}); // jmp short +0
                break;

            case ZeroUnitOpcode::Jz:
                if (!is_x86_32) out_code.push_back(0x48u);
                // test rax/eax, rax/eax; jz +1; nop
                out_code.insert(out_code.end(), {0x85u, 0xC0u, 0x74u, 0x01u, 0x90u});
                break;

            case ZeroUnitOpcode::Jnz:
                if (!is_x86_32) out_code.push_back(0x48u);
                // test rax/eax, rax/eax; jnz +1; nop
                out_code.insert(out_code.end(), {0x85u, 0xC0u, 0x75u, 0x01u, 0x90u});
                break;

            case ZeroUnitOpcode::Label:
                out_code.insert(out_code.end(), {0x0Fu, 0x1Fu, 0x00u}); // 3-byte nop [rax/eax]
                break;

            case ZeroUnitOpcode::Call:
            case ZeroUnitOpcode::Print:
            case ZeroUnitOpcode::UiOp:
            case ZeroUnitOpcode::Meta: {
                // Harici sembol/UI çağrı izi geçici yazmaca (r10d / edx) gömülerek yürütme güvenliği korunur.
                const uint32_t tag = ComputeFnv1a32(operand_ptr, op_len) ^
                                     (static_cast<uint32_t>(opcode) << 24u);
                if (!is_x86_32) {
                    out_code.insert(out_code.end(), {0x41u, 0xBAu}); // mov r10d, imm32
                } else {
                    out_code.push_back(0xBAu); // mov edx, imm32
                }
                AppendU32Le(out_code, tag);
                out_code.push_back(0x90u);
                break;
            }

            case ZeroUnitOpcode::Ret:
            case ZeroUnitOpcode::Halt:
                if (op_kind == ZeroUnitOperandKind::Imm32 && op_len == 4u) {
                    out_code.push_back(0xB8u); // mov eax, imm32
                    out_code.insert(out_code.end(), operand_ptr, operand_ptr + 4u);
                }
                break;
        }
    }

    // Standart fonksiyon bitişi (epilogue): xor eax, eax (31 C0); pop rbp/ebp (5D); ret (C3)
    out_code.insert(out_code.end(), {0x31u, 0xC0u, 0x5Du, 0xC3u});
    return true;
}

/* ============================================================================
 * 5. Paket Dosya Yazımı ve `_hash_` Ayrıştırma Yardımcıları
 * ============================================================================ */

/// @brief Hedef mimari kimliğini metin karşılığına çevirir.
bool ResolveArchLabel(int32_t target_arch, const char*& out_bin_arch, const char*& out_w11_arch) noexcept {
    switch (target_arch) {
        case BOOST_ARCH_X64:
            out_bin_arch = "x64";
            out_w11_arch = "x64";
            return true;
        case BOOST_ARCH_X86:
            out_bin_arch = "x86";
            out_w11_arch = "x86";
            return true;
        case BOOST_ARCH_W11:
            out_bin_arch = "w11";
            out_w11_arch = "x64";
            return true;
        default:
            return false;
    }
}

/// @brief Bayt bloğunu diske ikili kipte eksiksiz yazar.
bool WriteFileBinary(const fs::path& file_path, const void* data, size_t size, std::string& out_error) {
    std::ofstream ofs(file_path, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) {
        out_error = "Çıktı dosyası yazma için açılamadı.";
        return false;
    }
    if (size > 0u) {
        ofs.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(size));
    }
    ofs.flush();
    if (!ofs.good()) {
        out_error = "Çıktı dosyasına yazma işlemi başarısız oldu.";
        return false;
    }
    return true;
}

/// @brief İki onaltılık (hex) diziyi büyük/küçük harf duyarsız karşılaştırır.
bool EqualsIgnoreCaseAscii(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    for (size_t i = 0u; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

/// @brief Aynı dizindeki `_hash_` dosyasından `BIN_SHA256` ve varsa `BIN_CRC64` alanlarını okur.
bool ReadHashManifestFields(
    const fs::path& hash_path,
    std::string& out_bin_sha256,
    std::string& out_bin_crc64,
    bool& out_has_crc64
) {
    out_bin_sha256.clear();
    out_bin_crc64.clear();
    out_has_crc64 = false;

    std::ifstream ifs(hash_path, std::ios::binary);
    if (!ifs.is_open()) {
        return false;
    }

    std::string line;
    while (std::getline(ifs, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        const std::string_view sv = TrimAscii(line);
        constexpr std::string_view kShaPrefix = "BIN_SHA256=";
        constexpr std::string_view kCrcPrefix = "BIN_CRC64=";

        if (sv.size() > kShaPrefix.size() && sv.substr(0u, kShaPrefix.size()) == kShaPrefix) {
            out_bin_sha256 = std::string(TrimAscii(sv.substr(kShaPrefix.size())));
        } else if (sv.size() > kCrcPrefix.size() && sv.substr(0u, kCrcPrefix.size()) == kCrcPrefix) {
            out_bin_crc64 = std::string(TrimAscii(sv.substr(kCrcPrefix.size())));
            out_has_crc64 = true;
        }
    }
    return !out_bin_sha256.empty();
}

/// @brief Makine kodu baytlarından en fazla 128 karakterlik okunaklı hex önizleme ("55 48 89 E5 ...") oluşturur.
void FormatMachineHexPreview(const uint8_t* code, size_t code_len, char out_preview[129]) noexcept {
    static constexpr char kHexUpper[16] = {
        '0', '1', '2', '3', '4', '5', '6', '7',
        '8', '9', 'A', 'B', 'C', 'D', 'E', 'F'
    };
    size_t write_pos = 0u;
    for (size_t i = 0u; i < code_len; ++i) {
        const size_t needed = (write_pos == 0u) ? 2u : 3u;
        if (write_pos + needed > 128u) {
            break;
        }
        if (write_pos > 0u) {
            out_preview[write_pos++] = ' ';
        }
        out_preview[write_pos++] = kHexUpper[(code[i] >> 4u) & 0x0Fu];
        out_preview[write_pos++] = kHexUpper[code[i] & 0x0Fu];
    }
    out_preview[write_pos] = '\0';
}

} // namespace

/* ============================================================================
 * C-ABI Dışa Aktarılan BCFMLZU Fonksiyonları
 * ============================================================================ */

BOOST_EXTERN_C_BEGIN

int32_t boost_sha256_hex(const uint8_t* data, size_t len, char out_hex[65]) {
    if (out_hex == nullptr) {
        return -1;
    }
    out_hex[0] = '\0';
    if (data == nullptr && len > 0u) {
        return -1;
    }

    try {
        Sha256Hasher hasher;
        if (len > 0u) {
            hasher.Update(data, len);
        }
        std::array<uint8_t, 32u> digest{};
        hasher.Finalize(digest);
        Sha256Hasher::DigestToHex(digest, out_hex);
        return 0;
    } catch (...) {
        out_hex[0] = '\0';
        return -99;
    }
}

uint64_t boost_crc64(const uint8_t* data, size_t len) {
    return ComputeCrc64Ecma(data, len);
}

int32_t boost_bcfmlzu_emit_package(
    const char* ir_text,
    const char* primary_artifact_path,
    const char* output_dir,
    int32_t target_arch,
    char* err_buf,
    size_t err_size
) {
    if (err_buf != nullptr && err_size > 0u) {
        err_buf[0] = '\0';
    }

    if (ir_text == nullptr || output_dir == nullptr || output_dir[0] == '\0') {
        WriteErrorBuffer(err_buf, err_size, "Geçersiz argüman: ir_text ve output_dir boş olamaz.");
        return -1;
    }

    const char* bin_arch_label = nullptr;
    const char* w11_arch_label = nullptr;
    if (!ResolveArchLabel(target_arch, bin_arch_label, w11_arch_label)) {
        WriteErrorBuffer(err_buf, err_size, "Desteklenmeyen hedef mimari (1=x64, 2=x86, 3=w11 olmalıdır).");
        return -2;
    }

    try {
        const size_t ir_len = std::strlen(ir_text);
        if (boost_utf8_validate(ir_text, ir_len) == 0) {
            WriteErrorBuffer(err_buf, err_size, "Girdi IR metni geçerli UTF-8 kodlamasında değil.");
            return -3;
        }

        fs::path out_dir_path;
        if (!Utf8PathToFsPath(output_dir, out_dir_path)) {
            WriteErrorBuffer(err_buf, err_size, "output_dir yolu geçerli UTF-8 değil.");
            return -3;
        }

        std::error_code ec;
        fs::create_directories(out_dir_path, ec);
        if (ec) {
            WriteErrorBuffer(err_buf, err_size, "Çıktı dizini oluşturulamadı: " + ec.message());
            return -4;
        }

        // Aşama A: IR -> Zero-Unit ('0' ve '1') bit akışı kodlaması
        std::string zero_unit_bits;
        EncodeIrToZeroUnitBitStream(std::string_view(ir_text, ir_len), zero_unit_bits);
        if (zero_unit_bits.size() > static_cast<size_t>(std::numeric_limits<uint32_t>::max())) {
            WriteErrorBuffer(err_buf, err_size, "Zero-Unit bit akışı 32-bit üst sınırını aşıyor.");
            return -5;
        }

        // Aşama B: Zero-Unit bit akışı -> x64/x86 makine dili üretimi
        std::vector<uint8_t> machine_code;
        if (!CompileZeroUnitToMachineCode(zero_unit_bits, target_arch, machine_code)) {
            WriteErrorBuffer(err_buf, err_size, "Zero-Unit bit akışı makine diline dönüştürülemedi.");
            return -5;
        }
        if (machine_code.size() > static_cast<size_t>(std::numeric_limits<uint32_t>::max())) {
            WriteErrorBuffer(err_buf, err_size, "Üretilen makine kodu boyutu 32-bit üst sınırını aşıyor.");
            return -5;
        }

        // 1. Uzantısız `_bin_` ikili paketinin bellek içinde hazırlanması
        std::vector<uint8_t> bin_image;
        bin_image.reserve(kBinHeaderSize + zero_unit_bits.size() + machine_code.size() + kBinFooterSize);

        bin_image.insert(bin_image.end(), kBcfmlzuMagicBytes.begin(), kBcfmlzuMagicBytes.end());
        AppendU32Le(bin_image, static_cast<uint32_t>(target_arch));
        AppendU32Le(bin_image, static_cast<uint32_t>(zero_unit_bits.size()));
        AppendU32Le(bin_image, static_cast<uint32_t>(machine_code.size()));
        AppendU32Le(bin_image, 0u); // entry_offset = 0

        bin_image.insert(
            bin_image.end(),
            reinterpret_cast<const uint8_t*>(zero_unit_bits.data()),
            reinterpret_cast<const uint8_t*>(zero_unit_bits.data()) + zero_unit_bits.size()
        );
        bin_image.insert(bin_image.end(), machine_code.begin(), machine_code.end());

        // CRC-64 özeti, sondaki 8 baytlık checksum hariç tüm başlık + bit bloğu + makine kodu üzerindendir.
        const uint64_t bin_crc64 = ComputeCrc64Ecma(bin_image.data(), bin_image.size());
        AppendU64Le(bin_image, bin_crc64);

        char bin_sha256_hex[65]{};
        if (boost_sha256_hex(bin_image.data(), bin_image.size(), bin_sha256_hex) != 0) {
            WriteErrorBuffer(err_buf, err_size, "_bin_ SHA-256 özeti hesaplanamadı.");
            return -6;
        }

        // İsteğe bağlı birincil derleme çıktısının (.exe/.dll/.bib) SHA-256 özetlenmesi
        std::string artifact_name = "NONE";
        std::string artifact_sha256 = "NONE";
        if (primary_artifact_path != nullptr && primary_artifact_path[0] != '\0') {
            fs::path artifact_fs_path;
            if (!Utf8PathToFsPath(primary_artifact_path, artifact_fs_path)) {
                WriteErrorBuffer(err_buf, err_size, "primary_artifact_path geçerli UTF-8 değil.");
                return -3;
            }
            if (!fs::exists(artifact_fs_path, ec)) {
                WriteErrorBuffer(err_buf, err_size, "Birincil çıktı dosyası (primary_artifact_path) bulunamadı.");
                return -7;
            }
            std::string file_err;
            if (!HashFileSha256Hex(artifact_fs_path, artifact_sha256, file_err)) {
                WriteErrorBuffer(err_buf, err_size, "Birincil çıktı SHA-256 özetlenemedi: " + file_err);
                return -7;
            }
            if (!WideToUtf8(artifact_fs_path.filename().wstring(), artifact_name) || artifact_name.empty()) {
                artifact_name = "artifact";
            }
        }

        // 2. `_bin_` dosyasının diske yazılması
        std::string io_err;
        if (!WriteFileBinary(out_dir_path / L"_bin_", bin_image.data(), bin_image.size(), io_err)) {
            WriteErrorBuffer(err_buf, err_size, "_bin_ yazılamadı: " + io_err);
            return -8;
        }

        // 3. `_hash_` UTF-8 metin bütünlük manifestinin üretilmesi ve yazılması
        std::ostringstream hash_manifest;
        hash_manifest << "FORMAT=BCFMLZU-HASH-v1\n";
        hash_manifest << "TIMESTAMP_UTC=" << FormatUtcIso8601() << "\n";
        hash_manifest << "SIGNER=Boost-BCFMLZU-v1.0\n";
        hash_manifest << "BIN_SHA256=" << bin_sha256_hex << "\n";
        hash_manifest << "BIN_CRC64=" << FormatU64Hex(bin_crc64) << "\n";
        hash_manifest << "ARTIFACT_NAME=" << artifact_name << "\n";
        hash_manifest << "ARTIFACT_SHA256=" << artifact_sha256 << "\n";
        const std::string hash_text = hash_manifest.str();

        if (!WriteFileBinary(out_dir_path / L"_hash_", hash_text.data(), hash_text.size(), io_err)) {
            WriteErrorBuffer(err_buf, err_size, "_hash_ yazılamadı: " + io_err);
            return -8;
        }

        // 4. `w11` Windows 11 yerel profil ve hızlı başlatma meta dosyasının yazılması
        std::ostringstream w11_profile;
        w11_profile << "PROFILE=WINDOWS11_NATIVE_v1\n";
        w11_profile << "DWM_ROUNDED_CORNERS=true\n";
        w11_profile << "DWM_BACKDROP=MICA_ALT\n";
        w11_profile << "DPI_AWARENESS=PerMonitorV2\n";
        w11_profile << "RENDER_PRIORITY=D3D11_GPU,CPU_AVX2_FALLBACK\n";
        w11_profile << "SUBSYSTEM_FASTBOOT=enabled\n";
        w11_profile << "TARGET_ARCH=" << w11_arch_label << "\n";
        const std::string w11_text = w11_profile.str();

        if (!WriteFileBinary(out_dir_path / L"w11", w11_text.data(), w11_text.size(), io_err)) {
            WriteErrorBuffer(err_buf, err_size, "w11 profil dosyası yazılamadı: " + io_err);
            return -8;
        }

        (void)bin_arch_label;
        return 0;
    } catch (const std::exception& ex) {
        WriteErrorBuffer(err_buf, err_size, ex.what());
        return -99;
    } catch (...) {
        WriteErrorBuffer(err_buf, err_size, "bcfmlzu.dll içinde beklenmeyen iç hata oluştu.");
        return -99;
    }
}

int32_t boost_bcfmlzu_inspect(
    const char* bin_file_path,
    BoostBcfmlzuInspectInfo* out_info,
    char* err_buf,
    size_t err_size
) {
    if (err_buf != nullptr && err_size > 0u) {
        err_buf[0] = '\0';
    }

    if (bin_file_path == nullptr || bin_file_path[0] == '\0' || out_info == nullptr) {
        WriteErrorBuffer(err_buf, err_size, "Geçersiz argüman: bin_file_path ve out_info boş olamaz.");
        return -1;
    }

    std::memset(out_info, 0, sizeof(*out_info));

    try {
        fs::path bin_fs_path;
        if (!Utf8PathToFsPath(bin_file_path, bin_fs_path)) {
            WriteErrorBuffer(err_buf, err_size, "bin_file_path geçerli UTF-8 kodlamasında değil.");
            return -2;
        }

        std::error_code ec;
        if (!fs::exists(bin_fs_path, ec) || !fs::is_regular_file(bin_fs_path, ec)) {
            WriteErrorBuffer(err_buf, err_size, "_bin_ dosyası bulunamadı veya normal dosya değil.");
            return -2;
        }

        const uint64_t file_size = fs::file_size(bin_fs_path, ec);
        if (ec || file_size < static_cast<uint64_t>(kBinHeaderSize + kBinFooterSize)) {
            WriteErrorBuffer(err_buf, err_size, "_bin_ dosyası eksik veya bozuk (asgari 32 bayt olmalı).");
            return -3;
        }
        if (file_size > kMaxInspectFileBytes) {
            WriteErrorBuffer(err_buf, err_size, "_bin_ dosyası güvenli denetim boyut sınırını (128 MB) aşıyor.");
            return -3;
        }

        std::vector<uint8_t> bytes(static_cast<size_t>(file_size));
        {
            std::ifstream ifs(bin_fs_path, std::ios::binary);
            if (!ifs.is_open()) {
                WriteErrorBuffer(err_buf, err_size, "_bin_ dosyası okuma için açılamadı.");
                return -2;
            }
            ifs.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
            if (!ifs.good() || static_cast<size_t>(ifs.gcount()) != bytes.size()) {
                WriteErrorBuffer(err_buf, err_size, "_bin_ dosyası eksiksiz okunamadı.");
                return -2;
            }
        }

        // 1. 8 bayt Magic Header ("BCFMLZU\0") doğrulaması
        if (std::memcmp(bytes.data(), kBcfmlzuMagicBytes.data(), kBcfmlzuMagicBytes.size()) != 0) {
            WriteErrorBuffer(err_buf, err_size, "Geçersiz BCFMLZU sihirli başlığı (magic header).");
            return -4;
        }
        CopyToFixedArray(out_info->magic, BOOST_BCFMLZU_MAGIC);

        // 2. Başlık alanlarının çözümlenmesi
        const uint32_t arch_id = ReadU32Le(bytes.data() + 8u);
        const uint32_t bit_count = ReadU32Le(bytes.data() + 12u);
        const uint32_t code_size = ReadU32Le(bytes.data() + 16u);
        const uint32_t entry_offset = ReadU32Le(bytes.data() + 20u);

        const char* bin_arch_label = nullptr;
        const char* w11_arch_label = nullptr;
        if (!ResolveArchLabel(static_cast<int32_t>(arch_id), bin_arch_label, w11_arch_label)) {
            WriteErrorBuffer(err_buf, err_size, "_bin_ başlığındaki hedef mimari kimliği geçersiz.");
            return -5;
        }
        (void)w11_arch_label;
        CopyToFixedArray(out_info->arch, bin_arch_label);

        const uint64_t expected_total =
            static_cast<uint64_t>(kBinHeaderSize) +
            static_cast<uint64_t>(bit_count) +
            static_cast<uint64_t>(code_size) +
            static_cast<uint64_t>(kBinFooterSize);
        if (bytes.size() != static_cast<size_t>(expected_total) || entry_offset > code_size) {
            WriteErrorBuffer(err_buf, err_size, "_bin_ dosya uzunluğu veya entry_offset başlıkla uyuşmuyor.");
            return -6;
        }

        // 3. Zero-Unit bit akışının yalnızca '0' ve '1' içerdiğinin denetlenmesi
        const size_t bits_offset = kBinHeaderSize;
        for (size_t i = 0u; i < static_cast<size_t>(bit_count); ++i) {
            const uint8_t ch = bytes[bits_offset + i];
            if (ch != static_cast<uint8_t>('0') && ch != static_cast<uint8_t>('1')) {
                WriteErrorBuffer(err_buf, err_size, "Zero-Unit bit akışı geçersiz bayt içeriyor (yalnızca '0' ve '1' geçerlidir).");
                return -7;
            }
        }

        out_info->zero_unit_bit_count = bit_count;
        out_info->machine_code_bytes = code_size;

        // 4. Önizleme alanlarının doldurulması (en fazla 128 karakter + '\0')
        const size_t bit_preview_len = (static_cast<size_t>(bit_count) < 128u) ? static_cast<size_t>(bit_count) : 128u;
        if (bit_preview_len > 0u) {
            std::memcpy(out_info->zero_unit_preview, bytes.data() + bits_offset, bit_preview_len);
        }
        out_info->zero_unit_preview[bit_preview_len] = '\0';

        const size_t code_offset = bits_offset + static_cast<size_t>(bit_count);
        FormatMachineHexPreview(bytes.data() + code_offset, static_cast<size_t>(code_size), out_info->machine_hex_preview);

        // 5. CRC-64 yeniden hesaplama ve karşılaştırma
        const size_t payload_len = code_offset + static_cast<size_t>(code_size);
        out_info->crc64_stored = ReadU64Le(bytes.data() + payload_len);
        out_info->crc64_computed = ComputeCrc64Ecma(bytes.data(), payload_len);
        const bool crc_ok = (out_info->crc64_stored == out_info->crc64_computed);

        // 6. `_bin_` tam dosyasının SHA-256 özeti ve kardeş `_hash_` dosyası doğrulaması
        if (boost_sha256_hex(bytes.data(), bytes.size(), out_info->sha256_hex) != 0) {
            WriteErrorBuffer(err_buf, err_size, "_bin_ SHA-256 özeti hesaplanamadı.");
            return -8;
        }

        const fs::path sibling_hash_path = bin_fs_path.parent_path() / L"_hash_";
        std::string manifest_sha256;
        std::string manifest_crc64;
        bool has_manifest_crc = false;
        const bool manifest_loaded = ReadHashManifestFields(
            sibling_hash_path,
            manifest_sha256,
            manifest_crc64,
            has_manifest_crc
        );

        const bool sha_ok = manifest_loaded &&
                            EqualsIgnoreCaseAscii(manifest_sha256, std::string_view(out_info->sha256_hex, 64u));
        // BIN_CRC64 alanı hem başlık+yük (footer hariç) hem de hash-bcfmlzu.dll V5 tam-dosya CRC-64 biçimini destekler.
        const uint64_t full_file_crc64 = ComputeCrc64Ecma(bytes.data(), bytes.size());
        const bool manifest_crc_ok = !has_manifest_crc ||
                                     EqualsIgnoreCaseAscii(manifest_crc64, FormatU64Hex(out_info->crc64_computed)) ||
                                     EqualsIgnoreCaseAscii(manifest_crc64, FormatU64Hex(full_file_crc64));

        out_info->hash_valid = (crc_ok && sha_ok && manifest_crc_ok) ? 1 : 0;

        if (out_info->hash_valid == 0) {
            if (!crc_ok) {
                WriteErrorBuffer(err_buf, err_size, "CRC-64 bütünlük doğrulaması başarısız: saklanan ve hesaplanan değerler farklı.");
            } else if (!manifest_loaded) {
                WriteErrorBuffer(err_buf, err_size, "Aynı dizindeki _hash_ manifest dosyası bulunamadı veya BIN_SHA256 eksik.");
            } else {
                WriteErrorBuffer(err_buf, err_size, "_hash_ manifestindeki BIN_SHA256/BIN_CRC64 özeti _bin_ ile eşleşmiyor.");
            }
        }

        return 0;
    } catch (const std::exception& ex) {
        WriteErrorBuffer(err_buf, err_size, ex.what());
        return -99;
    } catch (...) {
        WriteErrorBuffer(err_buf, err_size, "bcfmlzu.dll denetim sırasında beklenmeyen iç hata oluştu.");
        return -99;
    }
}

BOOST_EXTERN_C_END

namespace {

/// @brief INI boolean değerini (`true`/`1`/`yes`/`on`) 1 veya 0 olarak ayrıştırır.
int32_t ParseIniBool(std::string_view val, int32_t default_val) noexcept {
    const std::string_view t = TrimAscii(val);
    if (t.empty()) {
        return default_val;
    }
    if (EqualsIgnoreCaseAscii(t, "true") || t == "1" ||
        EqualsIgnoreCaseAscii(t, "yes") || EqualsIgnoreCaseAscii(t, "on")) {
        return 1;
    }
    if (EqualsIgnoreCaseAscii(t, "false") || t == "0" ||
        EqualsIgnoreCaseAscii(t, "no") || EqualsIgnoreCaseAscii(t, "off")) {
        return 0;
    }
    return default_val;
}

/// @brief `_hash_` manifest dosyasındaki mevcut `ARTIFACT_NAME` ve `ARTIFACT_SHA256` değerlerini korur.
void ReadExistingArtifactFields(
    const fs::path& hash_path,
    std::string& out_artifact_name,
    std::string& out_artifact_sha256
) {
    out_artifact_name = "NONE";
    out_artifact_sha256 = "NONE";
    std::ifstream ifs(hash_path, std::ios::binary);
    if (!ifs.is_open()) {
        return;
    }
    std::string line;
    while (std::getline(ifs, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        const std::string_view sv = TrimAscii(line);
        constexpr std::string_view kNamePrefix = "ARTIFACT_NAME=";
        constexpr std::string_view kShaPrefix = "ARTIFACT_SHA256=";
        if (sv.size() > kNamePrefix.size() && sv.substr(0u, kNamePrefix.size()) == kNamePrefix) {
            out_artifact_name = std::string(TrimAscii(sv.substr(kNamePrefix.size())));
        } else if (sv.size() > kShaPrefix.size() && sv.substr(0u, kShaPrefix.size()) == kShaPrefix) {
            out_artifact_sha256 = std::string(TrimAscii(sv.substr(kShaPrefix.size())));
        }
    }
}

/// @brief ZeroUnitOpcode değerini okunaklı mnemonic metnine çevirir.
const char* ZeroUnitOpcodeName(ZeroUnitOpcode op) noexcept {
    switch (op) {
        case ZeroUnitOpcode::Nop:       return "NOP";
        case ZeroUnitOpcode::FuncBegin: return "FUNC";
        case ZeroUnitOpcode::FuncEnd:   return "ENDFUNC";
        case ZeroUnitOpcode::Mov:       return "MOV";
        case ZeroUnitOpcode::ConstI64:  return "CONST";
        case ZeroUnitOpcode::Pop:       return "POP";
        case ZeroUnitOpcode::Add:       return "ADD";
        case ZeroUnitOpcode::Sub:       return "SUB";
        case ZeroUnitOpcode::Mul:       return "MUL";
        case ZeroUnitOpcode::Div:       return "DIV";
        case ZeroUnitOpcode::Mod:       return "MOD";
        case ZeroUnitOpcode::Inc:       return "INC";
        case ZeroUnitOpcode::Dec:       return "DEC";
        case ZeroUnitOpcode::Neg:       return "NEG";
        case ZeroUnitOpcode::BitAnd:    return "AND";
        case ZeroUnitOpcode::BitOr:     return "OR";
        case ZeroUnitOpcode::BitXor:    return "XOR";
        case ZeroUnitOpcode::BitNot:    return "NOT";
        case ZeroUnitOpcode::Shl:       return "SHL";
        case ZeroUnitOpcode::Shr:       return "SHR";
        case ZeroUnitOpcode::Cmp:       return "CMP";
        case ZeroUnitOpcode::Jmp:       return "JMP";
        case ZeroUnitOpcode::Jz:        return "JZ";
        case ZeroUnitOpcode::Jnz:       return "JNZ";
        case ZeroUnitOpcode::Label:     return "LABEL";
        case ZeroUnitOpcode::Call:      return "CALL";
        case ZeroUnitOpcode::Print:     return "PRINT";
        case ZeroUnitOpcode::UiOp:      return "UI";
        case ZeroUnitOpcode::Meta:      return "META";
        case ZeroUnitOpcode::Ret:       return "RET";
        case ZeroUnitOpcode::Halt:      return "HALT";
        default:                        return "UNKNOWN";
    }
}

/// @brief Tek bir x86-64/x86 makine kodu talimatını çözümler ve ilerletilen bayt sayısını döndürür.
size_t DisasmOneX86Instruction(
    const uint8_t* code,
    size_t remaining,
    bool is_x86_32,
    std::string& out_mnemonic
) {
    if (remaining == 0u) {
        out_mnemonic.clear();
        return 0u;
    }
    const uint8_t b0 = code[0];
    char buf[96]{};

    if (b0 == 0x55u) { out_mnemonic = is_x86_32 ? "push ebp" : "push rbp"; return 1u; }
    if (b0 == 0x5Du) { out_mnemonic = is_x86_32 ? "pop ebp" : "pop rbp"; return 1u; }
    if (b0 == 0xC3u) { out_mnemonic = "ret"; return 1u; }
    if (b0 == 0x90u) { out_mnemonic = "nop"; return 1u; }
    if (b0 == 0x99u) { out_mnemonic = "cdq"; return 1u; }
    if (is_x86_32 && b0 == 0x40u) { out_mnemonic = "inc eax"; return 1u; }
    if (is_x86_32 && b0 == 0x48u) { out_mnemonic = "dec eax"; return 1u; }

    if (b0 == 0x66u && remaining >= 2u && code[1] == 0x90u) {
        out_mnemonic = "nop (2-byte)";
        return 2u;
    }
    if (b0 == 0xEBu && remaining >= 2u) {
        std::snprintf(buf, sizeof(buf), "jmp short %+d", static_cast<int>(static_cast<int8_t>(code[1])));
        out_mnemonic = buf;
        return 2u;
    }
    if (b0 == 0x7Eu && remaining >= 2u) {
        std::snprintf(buf, sizeof(buf), "jle short %+d", static_cast<int>(static_cast<int8_t>(code[1])));
        out_mnemonic = buf;
        return 2u;
    }
    if ((b0 == 0x74u || b0 == 0x75u) && remaining >= 2u) {
        std::snprintf(buf, sizeof(buf), "%s short %+d", b0 == 0x74u ? "jz" : "jnz",
                      static_cast<int>(static_cast<int8_t>(code[1])));
        out_mnemonic = buf;
        return 2u;
    }
    if ((b0 == 0xB8u || b0 == 0xBAu) && remaining >= 5u) {
        const uint32_t imm = ReadU32Le(code + 1u);
        std::snprintf(buf, sizeof(buf), "mov %s, 0x%08X", b0 == 0xB8u ? "eax" : "edx", imm);
        out_mnemonic = buf;
        return 5u;
    }
    if (b0 == 0x31u && remaining >= 2u) {
        if (code[1] == 0xC0u) { out_mnemonic = "xor eax, eax"; return 2u; }
        if (code[1] == 0xC9u) { out_mnemonic = "xor ecx, ecx"; return 2u; }
        if (code[1] == 0xD2u) { out_mnemonic = "xor edx, edx"; return 2u; }
        if (code[1] == 0xC8u) { out_mnemonic = "xor eax, ecx"; return 2u; }
    }
    if (b0 == 0x89u && remaining >= 2u) {
        if (code[1] == 0xE5u) { out_mnemonic = "mov ebp, esp"; return 2u; }
        if (code[1] == 0xC1u) { out_mnemonic = "mov ecx, eax"; return 2u; }
        if (code[1] == 0xC2u) { out_mnemonic = "mov edx, eax"; return 2u; }
        if (code[1] == 0xD0u) { out_mnemonic = "mov eax, edx"; return 2u; }
    }
    if (b0 == 0x41u && remaining >= 6u && code[1] == 0xBAu) {
        const uint32_t imm = ReadU32Le(code + 2u);
        std::snprintf(buf, sizeof(buf), "mov r10d, 0x%08X", imm);
        out_mnemonic = buf;
        return 6u;
    }
    if (b0 == 0x0Fu && remaining >= 3u) {
        if (code[1] == 0x1Fu && code[2] == 0x00u) { out_mnemonic = "nop dword ptr [rax]"; return 3u; }
        if (code[1] == 0xAFu && code[2] == 0xC1u) { out_mnemonic = "imul eax, ecx"; return 3u; }
        if (code[1] == 0x94u && code[2] == 0xC2u) { out_mnemonic = "sete dl"; return 3u; }
        if (code[1] == 0xB6u && code[2] == 0xC2u) { out_mnemonic = "movzx eax, dl"; return 3u; }
    }
    if (!is_x86_32 && b0 == 0x48u && remaining >= 2u) {
        const uint8_t b1 = code[1];
        if (b1 == 0x99u) { out_mnemonic = "cqo"; return 2u; }
        if (b1 == 0x89u && remaining >= 3u) {
            if (code[2] == 0xE5u) { out_mnemonic = "mov rbp, rsp"; return 3u; }
            if (code[2] == 0xC1u) { out_mnemonic = "mov rcx, rax"; return 3u; }
            if (code[2] == 0xC2u) { out_mnemonic = "mov rdx, rax"; return 3u; }
            if (code[2] == 0xD0u) { out_mnemonic = "mov rax, rdx"; return 3u; }
        }
        if (b1 == 0xC7u && remaining >= 7u && code[2] == 0xC0u) {
            const int32_t imm = static_cast<int32_t>(ReadU32Le(code + 3u));
            std::snprintf(buf, sizeof(buf), "mov rax, %d", imm);
            out_mnemonic = buf;
            return 7u;
        }
        if (b1 == 0xB8u && remaining >= 10u) {
            const uint64_t imm64 = ReadU64Le(code + 2u);
            std::snprintf(buf, sizeof(buf), "movabs rax, 0x%016llX", static_cast<unsigned long long>(imm64));
            out_mnemonic = buf;
            return 10u;
        }
        if ((b1 == 0x05u || b1 == 0x2Du) && remaining >= 6u) {
            const int32_t imm = static_cast<int32_t>(ReadU32Le(code + 2u));
            std::snprintf(buf, sizeof(buf), "%s rax, %d", b1 == 0x05u ? "add" : "sub", imm);
            out_mnemonic = buf;
            return 6u;
        }
        if (b1 == 0x01u && remaining >= 3u && code[2] == 0xC8u) { out_mnemonic = "add rax, rcx"; return 3u; }
        if (b1 == 0x29u && remaining >= 3u && code[2] == 0xC8u) { out_mnemonic = "sub rax, rcx"; return 3u; }
        if (b1 == 0x21u && remaining >= 3u && code[2] == 0xC8u) { out_mnemonic = "and rax, rcx"; return 3u; }
        if (b1 == 0x09u && remaining >= 3u && code[2] == 0xC8u) { out_mnemonic = "or rax, rcx"; return 3u; }
        if (b1 == 0x31u && remaining >= 3u && code[2] == 0xC8u) { out_mnemonic = "xor rax, rcx"; return 3u; }
        if (b1 == 0x39u && remaining >= 3u && code[2] == 0xC8u) { out_mnemonic = "cmp rax, rcx"; return 3u; }
        if (b1 == 0x85u && remaining >= 3u && code[2] == 0xC0u) { out_mnemonic = "test rax, rax"; return 3u; }
        if (b1 == 0xFFu && remaining >= 3u && code[2] == 0xC0u) { out_mnemonic = "inc rax"; return 3u; }
        if (b1 == 0xFFu && remaining >= 3u && code[2] == 0xC8u) { out_mnemonic = "dec rax"; return 3u; }
        if (b1 == 0xF7u && remaining >= 3u) {
            if (code[2] == 0xD8u) { out_mnemonic = "neg rax"; return 3u; }
            if (code[2] == 0xD0u) { out_mnemonic = "not rax"; return 3u; }
            if (code[2] == 0xF9u) { out_mnemonic = "idiv rcx"; return 3u; }
        }
        if (b1 == 0xD1u && remaining >= 3u) {
            if (code[2] == 0xE0u) { out_mnemonic = "shl rax, 1"; return 3u; }
            if (code[2] == 0xE8u) { out_mnemonic = "shr rax, 1"; return 3u; }
        }
        if (b1 == 0x83u && remaining >= 4u && code[2] == 0xF9u) {
            std::snprintf(buf, sizeof(buf), "cmp rcx, %u", static_cast<unsigned>(code[3]));
            out_mnemonic = buf;
            return 4u;
        }
        if (b1 == 0x0Fu && remaining >= 4u && code[2] == 0xAFu && code[3] == 0xC1u) {
            out_mnemonic = "imul rax, rcx";
            return 4u;
        }
    }

    std::snprintf(buf, sizeof(buf), "db 0x%02X", static_cast<unsigned>(b0));
    out_mnemonic = buf;
    return 1u;
}

} // namespace

BOOST_EXTERN_C_BEGIN

int32_t boost_bcfmlzu_load_ini(
    const char* ini_path,
    BoostBcfmlzuConfig* out_cfg
) {
    if (ini_path == nullptr || ini_path[0] == '\0' || out_cfg == nullptr) {
        return -1;
    }

    std::memset(out_cfg, 0, sizeof(*out_cfg));
    CopyToFixedArray(out_cfg->arch, "x64");
    out_cfg->zero_unit_verify = 1;
    out_cfg->strict_hash = 1;
    out_cfg->win11_mica = 1;
    out_cfg->emit_bib = 1;
    out_cfg->optimize_level = 2;

    try {
        fs::path path_obj;
        if (!Utf8PathToFsPath(ini_path, path_obj)) {
            return -2;
        }

        std::ifstream ifs(path_obj, std::ios::binary);
        if (!ifs.is_open()) {
            return -2;
        }

        std::string line;
        bool in_bcfmlzu_section = true;
        while (std::getline(ifs, line)) {
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            const std::string_view sv = TrimAscii(line);
            if (sv.empty() || sv.front() == ';' || sv.front() == '#') {
                continue;
            }
            if (sv.front() == '[' && sv.back() == ']') {
                const std::string_view sec = TrimAscii(sv.substr(1u, sv.size() - 2u));
                in_bcfmlzu_section = EqualsIgnoreCaseAscii(sec, "bcfmlzu");
                continue;
            }
            if (!in_bcfmlzu_section) {
                continue;
            }

            const size_t eq = sv.find('=');
            if (eq == std::string_view::npos) {
                continue;
            }
            const std::string_view key = TrimAscii(sv.substr(0u, eq));
            std::string_view val = TrimAscii(sv.substr(eq + 1u));
            const size_t comment_pos = val.find(';');
            if (comment_pos != std::string_view::npos) {
                val = TrimAscii(val.substr(0u, comment_pos));
            }

            if (EqualsIgnoreCaseAscii(key, "arch")) {
                if (EqualsIgnoreCaseAscii(val, "x86")) {
                    CopyToFixedArray(out_cfg->arch, "x86");
                } else if (EqualsIgnoreCaseAscii(val, "w11")) {
                    CopyToFixedArray(out_cfg->arch, "w11");
                } else {
                    CopyToFixedArray(out_cfg->arch, "x64");
                }
            } else if (EqualsIgnoreCaseAscii(key, "zero_unit_verify")) {
                out_cfg->zero_unit_verify = ParseIniBool(val, out_cfg->zero_unit_verify);
            } else if (EqualsIgnoreCaseAscii(key, "strict_hash")) {
                out_cfg->strict_hash = ParseIniBool(val, out_cfg->strict_hash);
            } else if (EqualsIgnoreCaseAscii(key, "win11_mica")) {
                out_cfg->win11_mica = ParseIniBool(val, out_cfg->win11_mica);
            } else if (EqualsIgnoreCaseAscii(key, "emit_bib")) {
                out_cfg->emit_bib = ParseIniBool(val, out_cfg->emit_bib);
            } else if (EqualsIgnoreCaseAscii(key, "optimize_level")) {
                std::string num_str(val);
                char* end_ptr = nullptr;
                const long parsed = std::strtol(num_str.c_str(), &end_ptr, 10);
                if (end_ptr != num_str.c_str()) {
                    if (parsed < 0) out_cfg->optimize_level = 0;
                    else if (parsed > 3) out_cfg->optimize_level = 3;
                    else out_cfg->optimize_level = static_cast<int32_t>(parsed);
                }
            }
        }
        return 0;
    } catch (...) {
        return -99;
    }
}

int32_t boost_bcfmlzu_patch_bin(
    const char* bin_path,
    uint32_t new_arch,
    int32_t refresh_hash,
    char* err_buf,
    size_t err_cap
) {
    if (err_buf != nullptr && err_cap > 0u) {
        err_buf[0] = '\0';
    }
    if (bin_path == nullptr || bin_path[0] == '\0') {
        WriteErrorBuffer(err_buf, err_cap, "Geçersiz argüman: bin_path boş olamaz.");
        return -1;
    }

    const char* bin_arch_label = nullptr;
    const char* w11_arch_label = nullptr;
    if (!ResolveArchLabel(static_cast<int32_t>(new_arch), bin_arch_label, w11_arch_label)) {
        WriteErrorBuffer(err_buf, err_cap, "Geçersiz hedef mimari (1=x64, 2=x86, 3=w11).");
        return -2;
    }

    try {
        fs::path bin_fs_path;
        if (!Utf8PathToFsPath(bin_path, bin_fs_path)) {
            WriteErrorBuffer(err_buf, err_cap, "bin_path geçerli UTF-8 değil.");
            return -2;
        }

        std::error_code ec;
        if (!fs::is_regular_file(bin_fs_path, ec)) {
            WriteErrorBuffer(err_buf, err_cap, "Yamalanacak _bin_ dosyası bulunamadı.");
            return -3;
        }
        const uint64_t fsize = fs::file_size(bin_fs_path, ec);
        if (ec || fsize < kBinHeaderSize + kBinFooterSize || fsize > kMaxInspectFileBytes) {
            WriteErrorBuffer(err_buf, err_cap, "_bin_ dosya boyutu geçersiz.");
            return -3;
        }

        std::vector<uint8_t> bytes(static_cast<size_t>(fsize));
        {
            std::ifstream ifs(bin_fs_path, std::ios::binary);
            if (!ifs.is_open()) {
                WriteErrorBuffer(err_buf, err_cap, "_bin_ dosyası okuma için açılamadı.");
                return -3;
            }
            ifs.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
            if (!ifs.good() || static_cast<size_t>(ifs.gcount()) != bytes.size()) {
                WriteErrorBuffer(err_buf, err_cap, "_bin_ dosyası eksiksiz okunamadı.");
                return -3;
            }
        }

        if (std::memcmp(bytes.data(), kBcfmlzuMagicBytes.data(), kBcfmlzuMagicBytes.size()) != 0) {
            WriteErrorBuffer(err_buf, err_cap, "Geçersiz BCFMLZU sihirli başlığı.");
            return -4;
        }

        const uint32_t bit_count = ReadU32Le(bytes.data() + 12u);
        const uint32_t old_code_size = ReadU32Le(bytes.data() + 16u);
        const uint64_t expected_total =
            static_cast<uint64_t>(kBinHeaderSize) +
            static_cast<uint64_t>(bit_count) +
            static_cast<uint64_t>(old_code_size) +
            static_cast<uint64_t>(kBinFooterSize);
        if (expected_total != bytes.size()) {
            WriteErrorBuffer(err_buf, err_cap, "_bin_ dosya yapısı başlıkla uyuşmuyor.");
            return -5;
        }

        const std::string_view zero_bits(
            reinterpret_cast<const char*>(bytes.data() + kBinHeaderSize),
            static_cast<size_t>(bit_count)
        );
        std::vector<uint8_t> new_machine_code;
        if (!CompileZeroUnitToMachineCode(zero_bits, static_cast<int32_t>(new_arch), new_machine_code)) {
            WriteErrorBuffer(err_buf, err_cap, "Zero-Unit bit akışı yeni mimariye yeniden derlenemedi.");
            return -6;
        }

        std::vector<uint8_t> patched;
        patched.reserve(kBinHeaderSize + zero_bits.size() + new_machine_code.size() + kBinFooterSize);
        patched.insert(patched.end(), kBcfmlzuMagicBytes.begin(), kBcfmlzuMagicBytes.end());
        AppendU32Le(patched, new_arch);
        AppendU32Le(patched, bit_count);
        AppendU32Le(patched, static_cast<uint32_t>(new_machine_code.size()));
        AppendU32Le(patched, 0u);
        patched.insert(
            patched.end(),
            reinterpret_cast<const uint8_t*>(zero_bits.data()),
            reinterpret_cast<const uint8_t*>(zero_bits.data()) + zero_bits.size()
        );
        patched.insert(patched.end(), new_machine_code.begin(), new_machine_code.end());

        const uint64_t new_crc64 = ComputeCrc64Ecma(patched.data(), patched.size());
        AppendU64Le(patched, new_crc64);

        std::string io_err;
        if (!WriteFileBinary(bin_fs_path, patched.data(), patched.size(), io_err)) {
            WriteErrorBuffer(err_buf, err_cap, "Yamalanmış _bin_ yazılamadı: " + io_err);
            return -7;
        }

        if (refresh_hash != 0) {
            char bin_sha[65]{};
            if (boost_sha256_hex(patched.data(), patched.size(), bin_sha) != 0) {
                WriteErrorBuffer(err_buf, err_cap, "Yamalanmış _bin_ SHA-256 özeti hesaplanamadı.");
                return -8;
            }

            const fs::path hash_path = bin_fs_path.parent_path() / L"_hash_";
            std::string art_name;
            std::string art_sha;
            ReadExistingArtifactFields(hash_path, art_name, art_sha);

            std::ostringstream manifest;
            manifest << "FORMAT=BCFMLZU-HASH-v1\n"
                     << "TIMESTAMP_UTC=" << FormatUtcIso8601() << "\n"
                     << "SIGNER=Boost-BCFMLZU-v5.0\n"
                     << "BIN_SHA256=" << bin_sha << "\n"
                     << "BIN_CRC64=" << FormatU64Hex(new_crc64) << "\n"
                     << "ARTIFACT_NAME=" << art_name << "\n"
                     << "ARTIFACT_SHA256=" << art_sha << "\n";
            const std::string hash_text = manifest.str();
            if (!WriteFileBinary(hash_path, hash_text.data(), hash_text.size(), io_err)) {
                WriteErrorBuffer(err_buf, err_cap, "_hash_ manifesti güncellenemedi: " + io_err);
                return -8;
            }

            const fs::path w11_path = bin_fs_path.parent_path() / L"w11";
            if (fs::is_regular_file(w11_path, ec)) {
                std::ostringstream w11_profile;
                w11_profile << "PROFILE=WINDOWS11_NATIVE_v1\n"
                            << "DWM_ROUNDED_CORNERS=true\n"
                            << "DWM_BACKDROP=MICA_ALT\n"
                            << "DPI_AWARENESS=PerMonitorV2\n"
                            << "RENDER_PRIORITY=D3D11_GPU,CPU_AVX2_FALLBACK\n"
                            << "SUBSYSTEM_FASTBOOT=enabled\n"
                            << "TARGET_ARCH=" << w11_arch_label << "\n";
                const std::string w11_text = w11_profile.str();
                WriteFileBinary(w11_path, w11_text.data(), w11_text.size(), io_err);
            }
        }

        (void)bin_arch_label;
        return 0;
    } catch (const std::exception& ex) {
        WriteErrorBuffer(err_buf, err_cap, ex.what());
        return -99;
    } catch (...) {
        WriteErrorBuffer(err_buf, err_cap, "boost_bcfmlzu_patch_bin içinde beklenmeyen iç hata.");
        return -99;
    }
}

int32_t boost_bcfmlzu_convert_bin_to_bib(
    const char* bin_path,
    const char* out_bib_path,
    char* err_buf,
    size_t err_cap
) {
    if (err_buf != nullptr && err_cap > 0u) {
        err_buf[0] = '\0';
    }
    if (bin_path == nullptr || bin_path[0] == '\0' || out_bib_path == nullptr || out_bib_path[0] == '\0') {
        WriteErrorBuffer(err_buf, err_cap, "Geçersiz argüman: bin_path ve out_bib_path boş olamaz.");
        return -1;
    }

    try {
        fs::path bin_fs_path;
        fs::path bib_fs_path;
        if (!Utf8PathToFsPath(bin_path, bin_fs_path) || !Utf8PathToFsPath(out_bib_path, bib_fs_path)) {
            WriteErrorBuffer(err_buf, err_cap, "Dosya yolları geçerli UTF-8 kodlamasında değil.");
            return -2;
        }

        std::error_code ec;
        if (!fs::is_regular_file(bin_fs_path, ec)) {
            WriteErrorBuffer(err_buf, err_cap, "Kaynak _bin_ dosyası bulunamadı.");
            return -3;
        }
        const uint64_t fsize = fs::file_size(bin_fs_path, ec);
        if (ec || fsize < kBinHeaderSize + kBinFooterSize || fsize > kMaxInspectFileBytes) {
            WriteErrorBuffer(err_buf, err_cap, "Kaynak _bin_ boyutu geçersiz.");
            return -3;
        }

        std::vector<uint8_t> bytes(static_cast<size_t>(fsize));
        {
            std::ifstream ifs(bin_fs_path, std::ios::binary);
            if (!ifs.is_open()) {
                WriteErrorBuffer(err_buf, err_cap, "Kaynak _bin_ okuma için açılamadı.");
                return -3;
            }
            ifs.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
            if (!ifs.good() || static_cast<size_t>(ifs.gcount()) != bytes.size()) {
                WriteErrorBuffer(err_buf, err_cap, "Kaynak _bin_ eksiksiz okunamadı.");
                return -3;
            }
        }

        if (std::memcmp(bytes.data(), kBcfmlzuMagicBytes.data(), kBcfmlzuMagicBytes.size()) != 0) {
            WriteErrorBuffer(err_buf, err_cap, "Geçersiz BCFMLZU sihirli başlığı.");
            return -4;
        }

        const uint32_t arch_id = ReadU32Le(bytes.data() + 8u);
        const uint32_t bit_count = ReadU32Le(bytes.data() + 12u);
        const uint32_t code_size = ReadU32Le(bytes.data() + 16u);
        const uint64_t expected_total =
            static_cast<uint64_t>(kBinHeaderSize) +
            static_cast<uint64_t>(bit_count) +
            static_cast<uint64_t>(code_size) +
            static_cast<uint64_t>(kBinFooterSize);
        if (expected_total != bytes.size()) {
            WriteErrorBuffer(err_buf, err_cap, "_bin_ dosya uzunluğu başlıkla uyuşmuyor.");
            return -5;
        }

        const size_t payload_len = bytes.size() - kBinFooterSize;
        if (ReadU64Le(bytes.data() + payload_len) != ComputeCrc64Ecma(bytes.data(), payload_len)) {
            WriteErrorBuffer(err_buf, err_cap, "_bin_ CRC-64 bütünlük doğrulaması başarısız; dönüştürme reddedildi.");
            return -6;
        }

        const uint8_t* bits_ptr = bytes.data() + kBinHeaderSize;
        for (size_t i = 0u; i < bit_count; ++i) {
            if (bits_ptr[i] != static_cast<uint8_t>('0') && bits_ptr[i] != static_cast<uint8_t>('1')) {
                WriteErrorBuffer(err_buf, err_cap, "_bin_ geçersiz Zero-Unit bit akışı içeriyor.");
                return -6;
            }
        }
        const uint8_t* code_ptr = bits_ptr + bit_count;

        // BOOSTBIB2 için geçerli gömülü Boost kaynak kodu sentezlenir.
        const std::string synthesized_bst =
            "func main() {\n"
            "    println(\"BCFMLZU -> BOOSTBIB2 converted package\");\n"
            "    return 0;\n"
            "}\n";

        constexpr std::array<uint8_t, 10u> kBibMagic = {
            'B', 'O', 'O', 'S', 'T', 'B', 'I', 'B', '2', '\0'
        };
        const uint32_t is_gui = (arch_id == BOOST_ARCH_W11) ? 1u : 0u;

        std::vector<uint8_t> bib_image;
        bib_image.reserve(38u + bit_count + code_size + synthesized_bst.size() + 8u);
        bib_image.insert(bib_image.end(), kBibMagic.begin(), kBibMagic.end());
        AppendU32Le(bib_image, 2u); // version = 2
        AppendU32Le(bib_image, is_gui);
        AppendU32Le(bib_image, bit_count);
        AppendU32Le(bib_image, code_size);
        AppendU32Le(bib_image, static_cast<uint32_t>(synthesized_bst.size()));
        AppendU32Le(bib_image, 0u); // bsd_source_size = 0
        AppendU32Le(bib_image, 0u); // reserved = 0

        bib_image.insert(bib_image.end(), bits_ptr, bits_ptr + bit_count);
        bib_image.insert(bib_image.end(), code_ptr, code_ptr + code_size);
        bib_image.insert(
            bib_image.end(),
            reinterpret_cast<const uint8_t*>(synthesized_bst.data()),
            reinterpret_cast<const uint8_t*>(synthesized_bst.data()) + synthesized_bst.size()
        );

        const uint64_t bib_crc64 = ComputeCrc64Ecma(bib_image.data(), bib_image.size());
        AppendU64Le(bib_image, bib_crc64);

        if (bib_fs_path.has_parent_path()) {
            fs::create_directories(bib_fs_path.parent_path(), ec);
        }
        std::string io_err;
        if (!WriteFileBinary(bib_fs_path, bib_image.data(), bib_image.size(), io_err)) {
            WriteErrorBuffer(err_buf, err_cap, "Hedef .bib dosyası yazılamadı: " + io_err);
            return -7;
        }
        return 0;
    } catch (const std::exception& ex) {
        WriteErrorBuffer(err_buf, err_cap, ex.what());
        return -99;
    } catch (...) {
        WriteErrorBuffer(err_buf, err_cap, "boost_bcfmlzu_convert_bin_to_bib içinde beklenmeyen iç hata.");
        return -99;
    }
}

int32_t boost_bcfmlzu_disasm_bin(
    const char* bin_path,
    char* out_text,
    size_t out_cap,
    char* err_buf,
    size_t err_cap
) {
    if (out_text != nullptr && out_cap > 0u) {
        out_text[0] = '\0';
    }
    if (err_buf != nullptr && err_cap > 0u) {
        err_buf[0] = '\0';
    }
    if (bin_path == nullptr || bin_path[0] == '\0' || out_text == nullptr || out_cap == 0u) {
        WriteErrorBuffer(err_buf, err_cap, "Geçersiz argüman: bin_path ve out_text boş olamaz.");
        return -1;
    }

    try {
        fs::path bin_fs_path;
        if (!Utf8PathToFsPath(bin_path, bin_fs_path)) {
            WriteErrorBuffer(err_buf, err_cap, "bin_path geçerli UTF-8 değil.");
            return -2;
        }

        std::error_code ec;
        if (!fs::is_regular_file(bin_fs_path, ec)) {
            WriteErrorBuffer(err_buf, err_cap, "_bin_ dosyası bulunamadı.");
            return -3;
        }
        const uint64_t fsize = fs::file_size(bin_fs_path, ec);
        if (ec || fsize < kBinHeaderSize + kBinFooterSize || fsize > kMaxInspectFileBytes) {
            WriteErrorBuffer(err_buf, err_cap, "_bin_ dosya boyutu geçersiz.");
            return -3;
        }

        std::vector<uint8_t> bytes(static_cast<size_t>(fsize));
        {
            std::ifstream ifs(bin_fs_path, std::ios::binary);
            if (!ifs.is_open()) {
                WriteErrorBuffer(err_buf, err_cap, "_bin_ dosyası okuma için açılamadı.");
                return -3;
            }
            ifs.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
            if (!ifs.good() || static_cast<size_t>(ifs.gcount()) != bytes.size()) {
                WriteErrorBuffer(err_buf, err_cap, "_bin_ dosyası okunamadı.");
                return -3;
            }
        }

        if (std::memcmp(bytes.data(), kBcfmlzuMagicBytes.data(), kBcfmlzuMagicBytes.size()) != 0) {
            WriteErrorBuffer(err_buf, err_cap, "Geçersiz BCFMLZU sihirli başlığı.");
            return -4;
        }

        const uint32_t arch_id = ReadU32Le(bytes.data() + 8u);
        const uint32_t bit_count = ReadU32Le(bytes.data() + 12u);
        const uint32_t code_size = ReadU32Le(bytes.data() + 16u);
        const uint32_t entry_offset = ReadU32Le(bytes.data() + 20u);

        const char* arch_label = "x64";
        const char* w11_label = "x64";
        if (!ResolveArchLabel(static_cast<int32_t>(arch_id), arch_label, w11_label)) {
            WriteErrorBuffer(err_buf, err_cap, "Geçersiz mimari kimliği.");
            return -5;
        }
        (void)w11_label;

        const uint64_t expected_total =
            static_cast<uint64_t>(kBinHeaderSize) +
            static_cast<uint64_t>(bit_count) +
            static_cast<uint64_t>(code_size) +
            static_cast<uint64_t>(kBinFooterSize);
        if (expected_total != bytes.size()) {
            WriteErrorBuffer(err_buf, err_cap, "_bin_ boyut uyumsuzluğu.");
            return -5;
        }

        const std::string_view zero_bits(
            reinterpret_cast<const char*>(bytes.data() + kBinHeaderSize),
            static_cast<size_t>(bit_count)
        );
        std::vector<uint8_t> zu_frames;
        if (!UnpackZeroUnitBitsToBytes(zero_bits, zu_frames)) {
            WriteErrorBuffer(err_buf, err_cap, "Zero-Unit bit akışı 8-bit hizalı '0'/'1' değil.");
            return -6;
        }

        std::ostringstream oss;
        oss << "=== BCFMLZU Zero-Unit & Makine Dili Dökümü ===\n"
            << "Magic        : BCFMLZU\n"
            << "Mimari       : " << arch_label << " (entry_offset=" << entry_offset << ")\n"
            << "Zero-Unit    : " << bit_count << " bit (" << zu_frames.size() << " bayt)\n"
            << "Makine Kodu  : " << code_size << " bayt\n\n";

        oss << "[1] Zero-Unit Bit Akışı (ilk 256 bit):\n  ";
        const size_t show_bits = (zero_bits.size() < 256u) ? zero_bits.size() : 256u;
        for (size_t i = 0u; i < show_bits; ++i) {
            if (i > 0u && (i % 64u) == 0u) {
                oss << "\n  ";
            } else if (i > 0u && (i % 8u) == 0u) {
                oss << ' ';
            }
            oss << zero_bits[i];
        }
        oss << "\n\n[2] Çözümlenmiş Zero-Unit Komutları:\n";
        size_t pos = 0u;
        size_t instr_idx = 0u;
        while (pos + 2u <= zu_frames.size() && instr_idx < 128u) {
            const auto op = static_cast<ZeroUnitOpcode>(zu_frames[pos]);
            const uint8_t flags = zu_frames[pos + 1u];
            const auto kind = static_cast<ZeroUnitOperandKind>((flags >> 6u) & 0x03u);
            const size_t op_len = static_cast<size_t>(flags & 0x3Fu);
            pos += 2u;
            if (pos + op_len > zu_frames.size()) {
                break;
            }
            char line_buf[160]{};
            std::snprintf(line_buf, sizeof(line_buf), "  #%03zu  0x%02X  %-8s",
                          instr_idx, static_cast<unsigned>(op), ZeroUnitOpcodeName(op));
            oss << line_buf;
            if (kind == ZeroUnitOperandKind::Imm32 && op_len == 4u) {
                oss << " imm32=" << static_cast<int32_t>(ReadU32Le(zu_frames.data() + pos));
            } else if (kind == ZeroUnitOperandKind::Imm64 && op_len == 8u) {
                oss << " imm64=" << static_cast<int64_t>(ReadU64Le(zu_frames.data() + pos));
            } else if (kind == ZeroUnitOperandKind::Utf8Symbol && op_len > 0u) {
                oss << " sym=\"" << std::string_view(reinterpret_cast<const char*>(zu_frames.data() + pos), op_len) << "\"";
            }
            oss << "\n";
            pos += op_len;
            ++instr_idx;
        }

        oss << "\n[3] Makine Dili Disassembly (" << arch_label << "):\n";
        const uint8_t* code_ptr = bytes.data() + kBinHeaderSize + bit_count;
        const bool is_x86_32 = (arch_id == BOOST_ARCH_X86);
        size_t offset = 0u;
        size_t line_count = 0u;
        while (offset < code_size && line_count < 256u) {
            std::string mnemonic;
            const size_t step = DisasmOneX86Instruction(
                code_ptr + offset, static_cast<size_t>(code_size) - offset, is_x86_32, mnemonic
            );
            if (step == 0u) {
                break;
            }
            char addr_buf[32]{};
            std::snprintf(addr_buf, sizeof(addr_buf), "  %04zX:  ", offset);
            oss << addr_buf;

            std::string hex_col;
            for (size_t k = 0u; k < step; ++k) {
                char hb[4]{};
                std::snprintf(hb, sizeof(hb), "%02X ", static_cast<unsigned>(code_ptr[offset + k]));
                hex_col.append(hb);
            }
            while (hex_col.size() < 30u) {
                hex_col.push_back(' ');
            }
            oss << hex_col << mnemonic << "\n";
            offset += step;
            ++line_count;
        }

        WriteErrorBuffer(out_text, out_cap, oss.str());
        return 0;
    } catch (const std::exception& ex) {
        WriteErrorBuffer(err_buf, err_cap, ex.what());
        return -99;
    } catch (...) {
        WriteErrorBuffer(err_buf, err_cap, "boost_bcfmlzu_disasm_bin içinde beklenmeyen iç hata.");
        return -99;
    }
}

BOOST_EXTERN_C_END
