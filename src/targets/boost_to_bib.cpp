/**
 * @file    boost_to_bib.cpp
 * @module  Boost.Packaging (Boost-To-BIB.dll)
 * @purpose Boost kaynak kodu ve derlenmiş IR çıktısını `BOOSTBIB` sihirli başlıklı,
 *          sürüm bilgili ve CRC-64/ECMA-182 bütünlük doğrulamalı ikili kütüphane
 *          kapsayıcısına (`.bib`) paketler.
 *          Bağımlılıklar: boost_bcfmlzu.h, boost_utf.h, C++20 standart kütüphanesi.
 */
#include "boost_bcfmlzu.h"
#include "boost_utf.h"

#include <array>
#include <cstdint>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

namespace {

namespace fs = std::filesystem;

/* ============================================================================
 * BOOSTBIB v1 İkili Kapsayıcı Başlık Sabitleri
 * ============================================================================ */

/// @brief `.bib` kapsayıcısı 8 baytlık sihirli başlığı ("BOOSTBIB").
constexpr std::array<uint8_t, 8u> kBoostBibMagic = {
    'B', 'O', 'O', 'S', 'T', 'B', 'I', 'B'
};

/// @brief BOOSTBIB kapsayıcı biçim sürümü.
constexpr uint32_t kBoostBibVersion = 1u;

/// @brief Kapsayıcı bayrakları: Bit 0 = UTF-8 doğrulanmış kaynak ve IR yükü.
constexpr uint32_t kBoostBibFlagUtf8Validated = 0x00000001u;

/// @brief Sabit 56 baytlık BOOSTBIB başlık boyutu (8B magic + 4B ver + 4B flags + 5x8B meta/CRC).
constexpr size_t kBoostBibHeaderSize = 56u;

/**
 * @brief  Hata mesajını çıkış tamponuna taşma olmadan ve null-sonlandırmalı yazar.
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
 * @brief  UTF.dll kullanarak UTF-8 dosya yolunu Windows UTF-16 `std::filesystem::path` nesnesine çevirir.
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

/// @brief Derleme zamanında 256 girdili CRC-64/ECMA-182 arama tablosunu üretir.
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

/**
 * @brief  Verilen başlangıç CRC değerini yeni bayt bloğuyla günceller (akışlı CRC-64/ECMA-182).
 * @note   `bcfmlzu.dll` bağımlılığı olmadan özdeş CRC-64/ECMA-182 özeti üreterek
 *         hem bağımsız DLL hem `BOOST_STATIC` monolitik bağlamayı çakışmasız kılar.
 */
uint64_t UpdateCrc64Ecma(uint64_t crc, const uint8_t* data, size_t len) noexcept {
    if (data == nullptr || len == 0u) {
        return crc;
    }
    for (size_t i = 0u; i < len; ++i) {
        const uint8_t idx = static_cast<uint8_t>((crc >> 56u) ^ data[i]);
        crc = kCrc64EcmaTable[idx] ^ (crc << 8u);
    }
    return crc;
}

/// @brief Küçük-uçlu 32-bit tam sayıyı bayt dizisine yazar.
void AppendU32Le(std::vector<uint8_t>& out, uint32_t value) {
    out.push_back(static_cast<uint8_t>(value & 0xFFu));
    out.push_back(static_cast<uint8_t>((value >> 8u) & 0xFFu));
    out.push_back(static_cast<uint8_t>((value >> 16u) & 0xFFu));
    out.push_back(static_cast<uint8_t>((value >> 24u) & 0xFFu));
}

/// @brief Küçük-uçlu 64-bit tam sayıyı bayt dizisine yazar.
void AppendU64Le(std::vector<uint8_t>& out, uint64_t value) {
    for (uint32_t shift = 0u; shift < 64u; shift += 8u) {
        out.push_back(static_cast<uint8_t>((value >> shift) & 0xFFull));
    }
}

} // namespace

/* ============================================================================
 * C-ABI Dışa Aktarılan `.bib` Paketleyici Fonksiyonu
 * ============================================================================ */

BOOST_EXTERN_C_BEGIN

int32_t boost_to_bib_pack(
    const char* source_code,
    const char* ir_code,
    const char* output_bib_path,
    char* err_buf,
    size_t err_size
) {
    if (err_buf != nullptr && err_size > 0u) {
        err_buf[0] = '\0';
    }

    if (source_code == nullptr || ir_code == nullptr ||
        output_bib_path == nullptr || output_bib_path[0] == '\0') {
        WriteErrorBuffer(err_buf, err_size, "Geçersiz argüman: source_code, ir_code ve output_bib_path boş olamaz.");
        return -1;
    }

    try {
        const size_t source_len = std::strlen(source_code);
        const size_t ir_len = std::strlen(ir_code);

        if (boost_utf8_validate(source_code, source_len) == 0) {
            WriteErrorBuffer(err_buf, err_size, "Kaynak kod (source_code) geçerli UTF-8 kodlamasında değil.");
            return -2;
        }
        if (boost_utf8_validate(ir_code, ir_len) == 0) {
            WriteErrorBuffer(err_buf, err_size, "IR metni (ir_code) geçerli UTF-8 kodlamasında değil.");
            return -2;
        }

        fs::path bib_fs_path;
        if (!Utf8PathToFsPath(output_bib_path, bib_fs_path)) {
            WriteErrorBuffer(err_buf, err_size, "output_bib_path geçerli UTF-8 kodlamasında değil.");
            return -2;
        }

        std::error_code ec;
        const fs::path abs_bib_path = fs::absolute(bib_fs_path, ec);
        if (abs_bib_path.has_parent_path()) {
            fs::create_directories(abs_bib_path.parent_path(), ec);
            if (ec) {
                WriteErrorBuffer(err_buf, err_size, "Hedef .bib dizini oluşturulamadı: " + ec.message());
                return -3;
            }
        }

        const auto* source_bytes = reinterpret_cast<const uint8_t*>(source_code);
        const auto* ir_bytes = reinterpret_cast<const uint8_t*>(ir_code);

        // Bölüm bazlı CRC-64/ECMA-182 bütünlük özetleri hesaplanır.
        const uint64_t source_crc64 = UpdateCrc64Ecma(0ull, source_bytes, source_len);
        const uint64_t ir_crc64 = UpdateCrc64Ecma(0ull, ir_bytes, ir_len);

        // 56 baytlık BOOSTBIB başlığı: ilk 48 bayt (meta + bölüm CRC'leri), son 8 bayt (tüm kapsayıcı CRC).
        std::vector<uint8_t> header;
        header.reserve(kBoostBibHeaderSize);
        header.insert(header.end(), kBoostBibMagic.begin(), kBoostBibMagic.end());
        AppendU32Le(header, kBoostBibVersion);
        AppendU32Le(header, kBoostBibFlagUtf8Validated);
        AppendU64Le(header, static_cast<uint64_t>(source_len));
        AppendU64Le(header, static_cast<uint64_t>(ir_len));
        AppendU64Le(header, source_crc64);
        AppendU64Le(header, ir_crc64);

        // Kapsayıcı bütünlük CRC-64'ü başlık meta verisini + kaynak kodunu + IR yükünü tek zincirde kapsar.
        uint64_t container_crc64 = UpdateCrc64Ecma(0ull, header.data(), header.size());
        container_crc64 = UpdateCrc64Ecma(container_crc64, source_bytes, source_len);
        container_crc64 = UpdateCrc64Ecma(container_crc64, ir_bytes, ir_len);
        AppendU64Le(header, container_crc64);

        std::ofstream ofs(abs_bib_path, std::ios::binary | std::ios::trunc);
        if (!ofs.is_open()) {
            WriteErrorBuffer(err_buf, err_size, "Hedef .bib dosyası yazma için açılamadı.");
            return -4;
        }

        ofs.write(reinterpret_cast<const char*>(header.data()), static_cast<std::streamsize>(header.size()));
        if (source_len > 0u) {
            ofs.write(source_code, static_cast<std::streamsize>(source_len));
        }
        if (ir_len > 0u) {
            ofs.write(ir_code, static_cast<std::streamsize>(ir_len));
        }
        ofs.flush();

        if (!ofs.good()) {
            WriteErrorBuffer(err_buf, err_size, ".bib kapsayıcısı diske eksiksiz yazılamadı.");
            return -5;
        }
        return 0;
    } catch (const std::exception& ex) {
        WriteErrorBuffer(err_buf, err_size, ex.what());
        return -99;
    } catch (...) {
        WriteErrorBuffer(err_buf, err_size, "Boost-To-BIB.dll içinde beklenmeyen iç hata oluştu.");
        return -99;
    }
}

BOOST_EXTERN_C_END
