#pragma once
/**
 * @file    crypto.hpp
 * @module  Boost.Core.Crypto
 * @purpose Windows CNG (bcrypt.dll) SHA-256, CRC-32 IEEE, CRC-64 ECMA,
 *          FNV-1a 64-bit, Base64 ve UTF-8/UTF-16 dosya yardımcıları.
 */

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace boost_core {

/// @brief UTF-8 metni Windows Win32 çağrıları için UTF-16 geniş dizgeye çevirir.
std::wstring Utf8ToWide(const std::string& utf8);

/// @brief UTF-16 geniş dizgeyi UTF-8 dizgeye çevirir.
std::string WideToUtf8(const std::wstring& wide);

/// @brief Dosyanın tamamını ikili olarak okur (maksimum güvenlik sınırı 128 MB).
bool ReadFileBytes(const std::string& path_utf8, std::vector<uint8_t>& out);

/// @brief Dosyayı UTF-8 metin olarak okur.
bool ReadFileText(const std::string& path_utf8, std::string& out);

/// @brief İkili veriyi atomik güvenli oluşturma ile diske yazar (üst klasörleri açar).
bool WriteFileBytes(const std::string& path_utf8, const uint8_t* data, size_t len);

/// @brief UTF-8 metni diske yazar.
bool WriteFileText(const std::string& path_utf8, const std::string& text);

/// @brief Windows CNG ile donanım hızlandırmalı SHA-256 özeti (32 bayt) hesaplar.
bool ComputeSha256(const uint8_t* data, size_t len, uint8_t out_hash[32]);

/// @brief 32 baytlık SHA-256 özetini 64 karakterlik küçük harf hex metne çevirir.
std::string Sha256BytesToHex(const uint8_t hash[32]);

/// @brief Bellek tamponu için doğrudan 64 karakterlik SHA-256 hex özeti döndürür.
bool ComputeSha256Hex(const uint8_t* data, size_t len, std::string& out_hex);

/// @brief Sabit zamanlı bayt karşılaştırması (zamanlama saldırısını önler).
bool ConstantTimeEquals(const uint8_t* a, const uint8_t* b, size_t len) noexcept;

/// @brief Standart IEEE 802.3 CRC-32 hesaplar ("123456789" -> 0xCBF43926).
uint32_t ComputeCrc32(const uint8_t* data, size_t len) noexcept;

/// @brief ECMA-182 CRC-64 hesaplar (BOOSTBIB2 ve B5MCHB01 bütünlük kilidi).
uint64_t ComputeCrc64(const uint8_t* data, size_t len) noexcept;

/// @brief 64-bit FNV-1a hızlı özet hesaplar.
uint64_t ComputeFnv1a64(const uint8_t* data, size_t len) noexcept;

/// @brief Base64 kodlama ve çözme yardımcıları.
std::string Base64Encode(const uint8_t* data, size_t len);
std::string Base64Decode(const std::string& input);

/// @brief C-ABI çıktı tamponuna null-terminated güvenli kopyalama.
void CopyToCBuffer(char* dst, size_t cap, const std::string& src) noexcept;

} // namespace boost_core
