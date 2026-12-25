/**
 * @file    utf_core.cpp
 * @module  Boost.UTF (UTF.dll)
 * @purpose Sıfır dış bağımlılıkla RFC 3629 uyumlu UTF-8 doğrulama, Unicode kod noktası
 *          (code point) sayımı ve UTF-8 <-> UTF-16 dönüşüm işlemlerini C-ABI üzerinden
 *          gerçekleştirir.
 *          Kritik bağımlılıklar: boost_utf.h, <cstddef>, <cstdint> (harici OS başlığı yok).
 */
#include "boost_utf.h"

#include <cstddef>
#include <cstdint>

namespace {

/**
 * @brief  UTF-8 bayt dizisinden tek bir geçerli Unicode kod noktası (code point) çözer.
 * @param  data   Kaynak UTF-8 bayt tamponu (salt-okunur, sahiplik devredilmez).
 * @param  len    Kaynak tamponun toplam bayt uzunluğu.
 * @param  index  Mevcut okuma indeksi; başarıda bir sonraki kod noktasına ilerletilir.
 * @param  out_cp Çözülen Unicode kod noktası (0x0000..0x10FFFF, vekil aralığı hariç).
 * @return Geçerli bir kod noktası çözüldüyse true, bozuk/eksik bayt dizisinde false.
 */
bool DecodeUtf8CodePoint(const uint8_t* data, size_t len, size_t& index, uint32_t& out_cp) noexcept {
    if (index >= len) {
        return false;
    }

    const size_t remaining = len - index;
    const uint8_t b0 = data[index];

    // 1 baytlı ASCII hızlı yolu: 0xxxxxxx (0x00..0x7F).
    if (b0 < 0x80u) {
        out_cp = static_cast<uint32_t>(b0);
        index += 1u;
        return true;
    }

    // 2 baytlı dizi: 110xxxxx 10xxxxxx (0x0080..0x07FF).
    // Toplama taşmasını (integer overflow) önlemek için kalan bayt sayısı (remaining) kontrol edilir.
    if ((b0 & 0xE0u) == 0xC0u) {
        if (remaining < 2u) {
            return false;
        }
        const uint8_t b1 = data[index + 1u];
        if ((b1 & 0xC0u) != 0x80u) {
            return false;
        }
        const uint32_t cp = (static_cast<uint32_t>(b0 & 0x1Fu) << 6u) |
                            static_cast<uint32_t>(b1 & 0x3Fu);
        // Aşırı uzun (overlong) kodlamalar RFC 3629 ve güvenlik gereği kesinlikle reddedilir.
        if (cp < 0x80u) {
            return false;
        }
        out_cp = cp;
        index += 2u;
        return true;
    }

    // 3 baytlı dizi: 1110xxxx 10xxxxxx 10xxxxxx (0x0800..0xFFFF, UTF-16 vekil aralığı hariç).
    if ((b0 & 0xF0u) == 0xE0u) {
        if (remaining < 3u) {
            return false;
        }
        const uint8_t b1 = data[index + 1u];
        const uint8_t b2 = data[index + 2u];
        if ((b1 & 0xC0u) != 0x80u || (b2 & 0xC0u) != 0x80u) {
            return false;
        }
        const uint32_t cp = (static_cast<uint32_t>(b0 & 0x0Fu) << 12u) |
                            (static_cast<uint32_t>(b1 & 0x3Fu) << 6u) |
                            static_cast<uint32_t>(b2 & 0x3Fu);
        // Overlong (0x0000..0x07FF) ve UTF-16 vekil (surrogate, 0xD800..0xDFFF) kodları geçersizdir.
        if (cp < 0x800u || (cp >= 0xD800u && cp <= 0xDFFFu)) {
            return false;
        }
        out_cp = cp;
        index += 3u;
        return true;
    }

    // 4 baytlı dizi: 11110xxx 10xxxxxx 10xxxxxx 10xxxxxx (0x10000..0x10FFFF).
    if ((b0 & 0xF8u) == 0xF0u) {
        if (remaining < 4u) {
            return false;
        }
        const uint8_t b1 = data[index + 1u];
        const uint8_t b2 = data[index + 2u];
        const uint8_t b3 = data[index + 3u];
        if ((b1 & 0xC0u) != 0x80u || (b2 & 0xC0u) != 0x80u || (b3 & 0xC0u) != 0x80u) {
            return false;
        }
        const uint32_t cp = (static_cast<uint32_t>(b0 & 0x07u) << 18u) |
                            (static_cast<uint32_t>(b1 & 0x3Fu) << 12u) |
                            (static_cast<uint32_t>(b2 & 0x3Fu) << 6u) |
                            static_cast<uint32_t>(b3 & 0x3Fu);
        // RFC 3629 üst sınırı olan U+10FFFF üzeri ve 4 baytlı overlong diziler reddedilir.
        if (cp < 0x10000u || cp > 0x10FFFFu) {
            return false;
        }
        out_cp = cp;
        index += 4u;
        return true;
    }

    return false;
}

/**
 * @brief  UTF-16 kod birimi dizisinden tek bir Unicode kod noktası çözer (vekil çifti destekli).
 * @param  data   Kaynak UTF-16 tamponu (salt-okunur, sahiplik devredilmez).
 * @param  len    Kaynak tamponun uint16_t kod birimi uzunluğu.
 * @param  index  Mevcut okuma indeksi; başarıda 1 veya 2 birim ilerletilir.
 * @param  out_cp Çözülen Unicode kod noktası (0x0000..0x10FFFF).
 * @return Geçerli bir kod noktası çözüldüyse true, eşleşmemiş vekil (unpaired surrogate) varsa false.
 */
bool DecodeUtf16CodePoint(const uint16_t* data, size_t len, size_t& index, uint32_t& out_cp) noexcept {
    if (index >= len) {
        return false;
    }

    const size_t remaining = len - index;
    const uint16_t w1 = data[index];

    if (w1 >= 0xD800u && w1 <= 0xDBFFu) {
        // Yüksek vekil (high surrogate) mutlaka hemen ardından gelen düşük vekil (low surrogate) ile eşleşmelidir.
        if (remaining < 2u) {
            return false;
        }
        const uint16_t w2 = data[index + 1u];
        if (w2 < 0xDC00u || w2 > 0xDFFFu) {
            return false;
        }
        out_cp = 0x10000u + ((static_cast<uint32_t>(w1 - 0xD800u) << 10u) |
                             static_cast<uint32_t>(w2 - 0xDC00u));
        index += 2u;
        return true;
    }

    // Eşleşmemiş düşük vekil (unpaired low surrogate) geçersiz UTF-16 dizisidir.
    if (w1 >= 0xDC00u && w1 <= 0xDFFFu) {
        return false;
    }

    out_cp = static_cast<uint32_t>(w1);
    index += 1u;
    return true;
}

} // namespace

BOOST_EXTERN_C_BEGIN

/**
 * @brief  UTF-8 bayt dizisinin RFC 3629 uyumluluğunu C-ABI istisna kalkanıyla denetler.
 */
BOOST_UTF_API int32_t boost_utf8_validate(const char* utf8, size_t byte_len) {
    try {
        if (utf8 == nullptr) {
            // Boş dilim (byte_len == 0) geçerli kabul edilir; sıfırdan büyük uzunlukta nullptr geçersizdir.
            return (byte_len == 0u) ? 1 : 0;
        }

        const auto* bytes = reinterpret_cast<const uint8_t*>(utf8);
        size_t idx = 0u;
        uint32_t cp = 0u;
        while (idx < byte_len) {
            if (!DecodeUtf8CodePoint(bytes, byte_len, idx, cp)) {
                return 0;
            }
        }
        return 1;
    } catch (...) {
        // C-ABI DLL sınırından istisna (exception) sızması kesinlikle engellenir.
        return 0;
    }
}

/**
 * @brief  Geçerli UTF-8 bayt dizisindeki toplam Unicode kod noktası sayısını hesaplar.
 */
BOOST_UTF_API int32_t boost_utf8_char_count(const char* utf8, size_t byte_len, size_t* out_count) {
    try {
        if (out_count == nullptr) {
            return BOOST_UTF_ERR_NULL_ARG;
        }
        *out_count = 0u;

        if (utf8 == nullptr) {
            return (byte_len == 0u) ? BOOST_UTF_OK : BOOST_UTF_ERR_NULL_ARG;
        }

        const auto* bytes = reinterpret_cast<const uint8_t*>(utf8);
        size_t idx = 0u;
        size_t count = 0u;
        uint32_t cp = 0u;
        while (idx < byte_len) {
            if (!DecodeUtf8CodePoint(bytes, byte_len, idx, cp)) {
                return BOOST_UTF_ERR_INVALID_UTF;
            }
            ++count;
        }

        *out_count = count;
        return BOOST_UTF_OK;
    } catch (...) {
        return BOOST_UTF_ERR_INVALID_UTF;
    }
}

/**
 * @brief  UTF-8 dizisini iki geçişli (two-pass) doğrulamayla UTF-16'ya çevirir.
 * @note   İki geçişli strateji, hatalı girdide veya yetersiz tamponda hedef belleğe
 *         kısmi/bozuk veri yazılmasını önler ve çağıranın tam boyutu sorgulamasını sağlar.
 */
BOOST_UTF_API int32_t boost_utf8_to_utf16(
    const char* utf8,
    size_t utf8_len,
    uint16_t* out_utf16,
    size_t out_cap,
    size_t* out_written
) {
    try {
        if (out_written != nullptr) {
            *out_written = 0u;
        }
        if (utf8 == nullptr && utf8_len > 0u) {
            return BOOST_UTF_ERR_NULL_ARG;
        }

        // İlk geçiş: UTF-8 geçerliliği doğrulanır ve gereken UTF-16 kod birimi uzunluğu ölçülür.
        const auto* bytes = reinterpret_cast<const uint8_t*>(utf8);
        size_t idx = 0u;
        size_t required = 0u;
        uint32_t cp = 0u;
        while (idx < utf8_len) {
            if (!DecodeUtf8CodePoint(bytes, utf8_len, idx, cp)) {
                return BOOST_UTF_ERR_INVALID_UTF;
            }
            const size_t step = (cp > 0xFFFFu) ? 2u : 1u;
            if (required > (SIZE_MAX - step)) {
                return BOOST_UTF_ERR_BUFFER_TOO_SMALL;
            }
            required += step;
        }

        if (out_written != nullptr) {
            *out_written = required;
        }

        // Çıkış tamponu nullptr ise çağıran yalnızca gereken uzunluğu sorgulamaktadır.
        if (out_utf16 == nullptr) {
            return BOOST_UTF_OK;
        }

        // Null-sonlandırıcı dahil kapasite denetimi taşmasız (overflow-safe) biçimde yapılır.
        if (out_cap == 0u || (out_cap - 1u) < required) {
            return BOOST_UTF_ERR_BUFFER_TOO_SMALL;
        }

        // İkinci geçiş: Doğrulanmış girdi hedef UTF-16 tamponuna yazılır.
        idx = 0u;
        size_t pos = 0u;
        while (idx < utf8_len) {
            if (!DecodeUtf8CodePoint(bytes, utf8_len, idx, cp)) {
                out_utf16[0] = 0u;
                return BOOST_UTF_ERR_INVALID_UTF;
            }
            if (cp <= 0xFFFFu) {
                out_utf16[pos++] = static_cast<uint16_t>(cp);
            } else {
                // BMP dışı kod noktaları (U+10000..U+10FFFF) UTF-16 vekil çiftine (surrogate pair) ayrılır.
                const uint32_t adjusted = cp - 0x10000u;
                out_utf16[pos++] = static_cast<uint16_t>(0xD800u + (adjusted >> 10u));
                out_utf16[pos++] = static_cast<uint16_t>(0xDC00u + (adjusted & 0x3FFu));
            }
        }
        out_utf16[pos] = 0u;
        return BOOST_UTF_OK;
    } catch (...) {
        return BOOST_UTF_ERR_INVALID_UTF;
    }
}

/**
 * @brief  UTF-16 kod birimlerini iki geçişli doğrulamayla UTF-8 bayt dizisine çevirir.
 */
BOOST_UTF_API int32_t boost_utf16_to_utf8(
    const uint16_t* utf16,
    size_t utf16_len,
    char* out_utf8,
    size_t out_cap,
    size_t* out_written
) {
    try {
        if (out_written != nullptr) {
            *out_written = 0u;
        }
        if (utf16 == nullptr && utf16_len > 0u) {
            return BOOST_UTF_ERR_NULL_ARG;
        }

        // İlk geçiş: UTF-16 geçerliliği doğrulanır ve gereken UTF-8 bayt uzunluğu hesaplanır.
        size_t idx = 0u;
        size_t required = 0u;
        uint32_t cp = 0u;
        while (idx < utf16_len) {
            if (!DecodeUtf16CodePoint(utf16, utf16_len, idx, cp)) {
                return BOOST_UTF_ERR_INVALID_UTF;
            }
            size_t step = 0u;
            if (cp < 0x80u) {
                step = 1u;
            } else if (cp < 0x800u) {
                step = 2u;
            } else if (cp < 0x10000u) {
                step = 3u;
            } else {
                step = 4u;
            }
            if (required > (SIZE_MAX - step)) {
                return BOOST_UTF_ERR_BUFFER_TOO_SMALL;
            }
            required += step;
        }

        if (out_written != nullptr) {
            *out_written = required;
        }

        // Çıkış tamponu nullptr ise çağıran yalnızca gereken bayt uzunluğunu sorgulamaktadır.
        if (out_utf8 == nullptr) {
            return BOOST_UTF_OK;
        }

        // Null-sonlandırıcı dahil kapasite denetimi taşmasız biçimde yapılır.
        if (out_cap == 0u || (out_cap - 1u) < required) {
            return BOOST_UTF_ERR_BUFFER_TOO_SMALL;
        }

        // İkinci geçiş: Doğrulanmış UTF-16 kod noktaları UTF-8 baytları olarak yazılır.
        idx = 0u;
        size_t pos = 0u;
        while (idx < utf16_len) {
            if (!DecodeUtf16CodePoint(utf16, utf16_len, idx, cp)) {
                out_utf8[0] = '\0';
                return BOOST_UTF_ERR_INVALID_UTF;
            }
            if (cp < 0x80u) {
                out_utf8[pos++] = static_cast<char>(cp);
            } else if (cp < 0x800u) {
                out_utf8[pos++] = static_cast<char>(0xC0u | (cp >> 6u));
                out_utf8[pos++] = static_cast<char>(0x80u | (cp & 0x3Fu));
            } else if (cp < 0x10000u) {
                out_utf8[pos++] = static_cast<char>(0xE0u | (cp >> 12u));
                out_utf8[pos++] = static_cast<char>(0x80u | ((cp >> 6u) & 0x3Fu));
                out_utf8[pos++] = static_cast<char>(0x80u | (cp & 0x3Fu));
            } else {
                out_utf8[pos++] = static_cast<char>(0xF0u | (cp >> 18u));
                out_utf8[pos++] = static_cast<char>(0x80u | ((cp >> 12u) & 0x3Fu));
                out_utf8[pos++] = static_cast<char>(0x80u | ((cp >> 6u) & 0x3Fu));
                out_utf8[pos++] = static_cast<char>(0x80u | (cp & 0x3Fu));
            }
        }
        out_utf8[pos] = '\0';
        return BOOST_UTF_OK;
    } catch (...) {
        return BOOST_UTF_ERR_INVALID_UTF;
    }
}

BOOST_EXTERN_C_END
