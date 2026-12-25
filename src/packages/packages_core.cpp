/**
 * @file    packages_core.cpp
 * @module  Boost.Packages (BoostPackages.dll)
 * @purpose Boost v5.5.0 paket yöneticisinin çekirdek gerçekleştirimidir:
 *          45 yerleşik Boost paketini yönetir, `boost-rules-ai` ("Boost Rules (AI Release)")
 *          kurulumunda proje dizinine kapsamlı `rules.txt` üretir, yerel geliştirici
 *          eklentileri için `.bpack` (JSON manifest) + `.bpackext` (CRC-64 kaynak bloğu) +
 *          `.b7zip` (B7ZIP RLE + SHA-256 arşivi) üçlü paketini oluşturur ve doğrular.
 *          Bağımlılıklar: boost_packages.h, <windows.h>, C++20 STL (sıfır dış paket).
 */
#ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
  #define NOMINMAX
#endif

#include "boost_packages.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace {

namespace fs = std::filesystem;

// =============================================================================
// 1. Yardımcı Güvenli Metin, Yol, CRC-64-ECMA, SHA-256 ve RLE Sıkıştırma Motoru
// =============================================================================

/// @brief Sabit boyutlu C tamponuna taşmasız ve kesin null-sonlandırmalı metin yazar.
void CopyToFixed(char* dst, size_t cap, std::string_view src) noexcept {
    if (dst == nullptr || cap == 0u) {
        return;
    }
    const size_t n = (src.size() < cap - 1u) ? src.size() : (cap - 1u);
    if (n > 0u) {
        std::memcpy(dst, src.data(), n);
    }
    dst[n] = '\0';
}

/// @brief UTF-8 dosya yolunu Windows UTF-16 `std::filesystem::path` nesnesine çevirir.
fs::path Utf8ToPath(std::string_view utf8) {
    if (utf8.empty()) {
        return {};
    }
    const int wlen = MultiByteToWideChar(
        CP_UTF8, 0u, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0
    );
    if (wlen > 0) {
        std::wstring wide(static_cast<size_t>(wlen), L'\0');
        if (MultiByteToWideChar(
                CP_UTF8, 0u, utf8.data(), static_cast<int>(utf8.size()), wide.data(), wlen) > 0) {
            return fs::path(wide);
        }
    }
    return fs::path(std::string(utf8));
}

/// @brief `std::filesystem::path` yolunu UTF-8 metnine dönüştürür.
std::string PathToUtf8(const fs::path& p) {
    const std::wstring wide = p.wstring();
    if (wide.empty()) {
        return {};
    }
    const int ulen = WideCharToMultiByte(
        CP_UTF8, 0u, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr
    );
    if (ulen > 0) {
        std::string out(static_cast<size_t>(ulen), '\0');
        if (WideCharToMultiByte(
                CP_UTF8, 0u, wide.data(), static_cast<int>(wide.size()), out.data(), ulen, nullptr, nullptr) > 0) {
            return out;
        }
    }
    return p.string();
}

/// @brief ASCII karakter dizisini küçük harfe çevirir (büyük/küçük harf duyarsız arama için).
std::string ToLowerAscii(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (char ch : sv) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    }
    return out;
}

/// @brief JSON string alanı için özel karakterleri kaçar.
std::string EscapeJson(std::string_view sv) {
    std::string out;
    out.reserve(sv.size() + 8u);
    for (char ch : sv) {
        switch (ch) {
            case '\\': out += "\\\\"; break;
            case '"':  out += "\\\""; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:   out.push_back(ch); break;
        }
    }
    return out;
}

/// @brief ECMA-182 polinomuyla 64-bit CRC bütünlük özeti hesaplar (BCFMLZU uyumlu).
uint64_t ComputeCrc64Ecma(const uint8_t* data, size_t len) noexcept {
    constexpr uint64_t kPoly = 0xC96C5795D7870F42ull;
    uint64_t crc = 0xFFFFFFFFFFFFFFFFull;
    for (size_t i = 0u; i < len; ++i) {
        crc ^= static_cast<uint64_t>(data[i]);
        for (int bit = 0; bit < 8; ++bit) {
            if ((crc & 1ull) != 0ull) {
                crc = (crc >> 1u) ^ kPoly;
            } else {
                crc >>= 1u;
            }
        }
    }
    return ~crc;
}

/// @brief 64-bit tamsayıyı 16 haneli küçük harf hex metnine dönüştürür.
std::string FormatHex64(uint64_t v) {
    char buf[24]{};
    std::snprintf(buf, sizeof(buf), "%016llx", static_cast<unsigned long long>(v));
    return std::string(buf);
}

/// @brief FIPS 180-4 standart SHA-256 özet hesaplayıcı (sıfır dış bağımlılık).
std::array<uint8_t, 32u> ComputeSha256(const uint8_t* data, size_t len) noexcept {
    static constexpr std::array<uint32_t, 64u> kK = {
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
        0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
        0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
        0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
        0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
        0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
        0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
        0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
    };

    auto rotr = [](uint32_t x, uint32_t n) noexcept -> uint32_t {
        return (x >> n) | (x << (32u - n));
    };

    std::array<uint32_t, 8u> h = {
        0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
        0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u
    };

    const uint64_t bit_len = static_cast<uint64_t>(len) * 8ull;
    const size_t pad_mod = (len + 9u) % 64u;
    const size_t total = len + 9u + ((pad_mod == 0u) ? 0u : (64u - pad_mod));
    std::vector<uint8_t> msg(total, 0u);
    if (len > 0u && data != nullptr) {
        std::memcpy(msg.data(), data, len);
    }
    msg[len] = 0x80u;
    for (int i = 0; i < 8; ++i) {
        msg[total - 1u - static_cast<size_t>(i)] = static_cast<uint8_t>((bit_len >> (i * 8)) & 0xFFu);
    }

    std::array<uint32_t, 64u> w{};
    for (size_t off = 0u; off < total; off += 64u) {
        for (size_t i = 0u; i < 16u; ++i) {
            const size_t b = off + i * 4u;
            w[i] = (static_cast<uint32_t>(msg[b]) << 24u) |
                   (static_cast<uint32_t>(msg[b + 1u]) << 16u) |
                   (static_cast<uint32_t>(msg[b + 2u]) << 8u) |
                   static_cast<uint32_t>(msg[b + 3u]);
        }
        for (size_t i = 16u; i < 64u; ++i) {
            const uint32_t s0 = rotr(w[i - 15u], 7u) ^ rotr(w[i - 15u], 18u) ^ (w[i - 15u] >> 3u);
            const uint32_t s1 = rotr(w[i - 2u], 17u) ^ rotr(w[i - 2u], 19u) ^ (w[i - 2u] >> 10u);
            w[i] = w[i - 16u] + s0 + w[i - 7u] + s1;
        }

        uint32_t a = h[0], b = h[1], c = h[2], d = h[3];
        uint32_t e = h[4], f = h[5], g = h[6], hh = h[7];

        for (size_t i = 0u; i < 64u; ++i) {
            const uint32_t S1 = rotr(e, 6u) ^ rotr(e, 11u) ^ rotr(e, 25u);
            const uint32_t ch = (e & f) ^ ((~e) & g);
            const uint32_t temp1 = hh + S1 + ch + kK[i] + w[i];
            const uint32_t S0 = rotr(a, 2u) ^ rotr(a, 13u) ^ rotr(a, 22u);
            const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const uint32_t temp2 = S0 + maj;

            hh = g; g = f; f = e; e = d + temp1;
            d = c; c = b; b = a; a = temp1 + temp2;
        }

        h[0] += a; h[1] += b; h[2] += c; h[3] += d;
        h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
    }

    std::array<uint8_t, 32u> digest{};
    for (size_t i = 0u; i < 8u; ++i) {
        digest[i * 4u + 0u] = static_cast<uint8_t>((h[i] >> 24u) & 0xFFu);
        digest[i * 4u + 1u] = static_cast<uint8_t>((h[i] >> 16u) & 0xFFu);
        digest[i * 4u + 2u] = static_cast<uint8_t>((h[i] >> 8u) & 0xFFu);
        digest[i * 4u + 3u] = static_cast<uint8_t>(h[i] & 0xFFu);
    }
    return digest;
}

std::string FormatSha256Hex(const std::array<uint8_t, 32u>& digest) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out(64u, '0');
    for (size_t i = 0u; i < 32u; ++i) {
        out[i * 2u] = kHex[(digest[i] >> 4u) & 0x0Fu];
        out[i * 2u + 1u] = kHex[digest[i] & 0x0Fu];
    }
    return out;
}

/// @brief Küçük-uçlu (little-endian) 32-bit/64-bit okuma-yazma yardımcıları.
void AppendU32Le(std::vector<uint8_t>& buf, uint32_t v) {
    buf.push_back(static_cast<uint8_t>(v & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 8u) & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 16u) & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 24u) & 0xFFu));
}

void AppendU64Le(std::vector<uint8_t>& buf, uint64_t v) {
    for (int i = 0; i < 8; ++i) {
        buf.push_back(static_cast<uint8_t>((v >> (i * 8)) & 0xFFu));
    }
}

uint32_t ReadU32Le(const uint8_t* p) noexcept {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8u) |
           (static_cast<uint32_t>(p[2]) << 16u) |
           (static_cast<uint32_t>(p[3]) << 24u);
}

uint64_t ReadU64Le(const uint8_t* p) noexcept {
    uint64_t out = 0ull;
    for (int i = 0; i < 8; ++i) {
        out |= (static_cast<uint64_t>(p[i]) << (i * 8));
    }
    return out;
}

/**
 * @brief  PackBits benzeri deterministik RLE sıkıştırıcı (`.b7zip` yükü için).
 *         İşaret baytı < 128 -> (n + 1) ham bayt; >= 128 -> (257 - n) tekrarlı bayt.
 */
std::vector<uint8_t> CompressRle(const uint8_t* src, size_t len) {
    std::vector<uint8_t> out;
    out.reserve(len + 16u);
    size_t i = 0u;
    while (i < len) {
        size_t run = 1u;
        while (i + run < len && run < 128u && src[i + run] == src[i]) {
            ++run;
        }
        if (run >= 3u) {
            out.push_back(static_cast<uint8_t>(257u - run));
            out.push_back(src[i]);
            i += run;
        } else {
            const size_t lit_start = i;
            size_t lit_len = 0u;
            while (i < len && lit_len < 128u) {
                if (i + 2u < len && src[i] == src[i + 1u] && src[i] == src[i + 2u]) {
                    break;
                }
                ++i;
                ++lit_len;
            }
            out.push_back(static_cast<uint8_t>(lit_len - 1u));
            out.insert(out.end(), src + lit_start, src + lit_start + lit_len);
        }
    }
    return out;
}

/// @brief `.b7zip` RLE sıkıştırılmış yükünü tam boyut kontrolüyle çözer.
bool DecompressRle(const uint8_t* src, size_t len, size_t expected_out, std::vector<uint8_t>& out) {
    out.clear();
    out.reserve(expected_out);
    size_t i = 0u;
    while (i < len) {
        const uint8_t ctrl = src[i++];
        if (ctrl < 128u) {
            const size_t count = static_cast<size_t>(ctrl) + 1u;
            if (i + count > len || out.size() + count > expected_out) {
                return false;
            }
            out.insert(out.end(), src + i, src + i + count);
            i += count;
        } else {
            const size_t count = 257u - static_cast<size_t>(ctrl);
            if (i >= len || out.size() + count > expected_out) {
                return false;
            }
            const uint8_t val = src[i++];
            out.insert(out.end(), count, val);
        }
    }
    return out.size() == expected_out;
}

/// @brief Diskten tüm baytları ikili kipte okur.
bool ReadBinaryFile(const fs::path& p, std::vector<uint8_t>& out) {
    out.clear();
    std::ifstream ifs(p, std::ios::binary);
    if (!ifs.is_open()) {
        return false;
    }
    ifs.seekg(0, std::ios::end);
    const std::streamoff sz = ifs.tellg();
    if (sz < 0) {
        return false;
    }
    ifs.seekg(0, std::ios::beg);
    out.resize(static_cast<size_t>(sz));
    if (sz > 0) {
        ifs.read(reinterpret_cast<char*>(out.data()), sz);
    }
    return ifs.good() || ifs.eof();
}

/// @brief Belirtilen bayt tamponunu diske atomik biçimde (trunc) yazar.
bool WriteBinaryFile(const fs::path& p, const uint8_t* data, size_t len) {
    std::error_code ec;
    if (p.has_parent_path()) {
        fs::create_directories(p.parent_path(), ec);
    }
    std::ofstream ofs(p, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) {
        return false;
    }
    if (len > 0u && data != nullptr) {
        ofs.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(len));
    }
    ofs.flush();
    return ofs.good();
}

/// @brief Basit düz JSON nesnesinden tırnaklı string alanı (`"key": "value"`) ayıklar.
bool ExtractJsonStringField(std::string_view json, std::string_view key, std::string& out_val) {
    out_val.clear();
    const std::string needle = "\"" + std::string(key) + "\"";
    size_t pos = json.find(needle);
    if (pos == std::string_view::npos) {
        return false;
    }
    pos += needle.size();
    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\r' || json[pos] == '\n')) {
        ++pos;
    }
    if (pos >= json.size() || json[pos] != ':') {
        return false;
    }
    ++pos;
    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\r' || json[pos] == '\n')) {
        ++pos;
    }
    if (pos >= json.size() || json[pos] != '"') {
        return false;
    }
    ++pos;
    while (pos < json.size() && json[pos] != '"') {
        if (json[pos] == '\\' && pos + 1u < json.size()) {
            ++pos;
            switch (json[pos]) {
                case 'n':  out_val.push_back('\n'); break;
                case 'r':  out_val.push_back('\r'); break;
                case 't':  out_val.push_back('\t'); break;
                case '"':  out_val.push_back('"'); break;
                case '\\': out_val.push_back('\\'); break;
                default:   out_val.push_back(json[pos]); break;
            }
        } else {
            out_val.push_back(json[pos]);
        }
        ++pos;
    }
    return pos < json.size() && json[pos] == '"';
}

// =============================================================================
// 2. Boost Rules (AI Release) — Eksiksiz `rules.txt` Dil Referansı
// =============================================================================

const char* GetBoostAiRulesContent() noexcept {
    return
R"BOOST_RULES(================================================================================
BOOST PROGRAMMING LANGUAGE v5.5.0 — AI RELEASE RULES & COMPLETE REFERENCE
Package: boost-rules-ai ("Boost Rules (AI Release)")
================================================================================

1. DOSYA TÜRLERİ VE EKOSİSTEM MİMARİSİ
--------------------------------------------------------------------------------
- `.bst`  : Boost ana kaynak ve olay mantığı betiği (derlenen ana kod).
- `.bsd`  : Boost Style & Design — görsel arayüz yerleşim ve bileşen şeması
            (`screen`, `style`, `component`, `panel`, `button`, `label`, `input`, `box`).
- `.bsa`  : Boost Assembly / Donanım — düşük seviye GPU/CPU tampon, shader ve çizim komutları
            (`buffer`, `shader`, `draw`).
- `.bscx` : Boost Manifest — JSON veya XML biçimli proje izinleri, mimari (x64/x86/w11) ve
            donanım/render arka ucu yapılandırması.
- `.bib`  : BOOSTBIB2 ikili ara paket (Zero-Unit '0'/'1' + x64 makine kodu + CRC-64 + SHA-256).
- `_bin_`, `_hash_`, `w11` : BCFMLZU bütünlük doğrulamalı dağıtım paketleri.

2. TEMEL SÖZDİZİMİ (`.bst`)
--------------------------------------------------------------------------------
- Paket içe aktarma (dosya başında veya içinde, en güncel v5.5.0 sözleşmesi):
    !ui_kit
    $pack_linux_elf64_pack
- Tasarım dosyası bağlama:
    use "app.bsd"
- Değişken ve sabit tanımlama:
    make sayac = 0
    make mesaj = "Merhaba Boost"
    lock PI = 3.14159
- Görev (fonksiyon) tanımlama ve değer döndürme (`give`):
    task topla(a, b)
        give a + b
    end
    task kare(x) -> x * x
- Koşul dallanması (`when` / `otherwise when` / `otherwise` / `end`):
    when skor >= 90
        show "Mükemmel"
    otherwise when skor >= 60
        show "Geçti"
    otherwise
        show "Tekrar dene"
    end
- Aralık döngüsü (`repeat ... in a..b ... end`):
    repeat i in 1..5
        show "Adım:", i
    end
- Koşul döngüsü (`keep ... end`):
    keep sayac < 10
        sayac += 1
    end
- Çıktı ve bekleme (`show`, `wait`):
    show "Toplam:", topla(3, 4)
    wait 250
- Yerleşik Sözlük (`dict` / `{}`):
    make ayar = {"tema": "dark", "port": 8080}
    ayar["dil"] = "tr"
    show ayar["tema"], ayar.boyut, ayar.var_mi("port")
    ayar.sil("port")
- GUI Olay Bağlama ve 60 FPS Ease-Out Animasyon (`on`, `animate`):
    on btn_baslat.press
        lbl_durum.text = "Çalışıyor"
        animate btn_baslat.at -> (48, 120) in 200
        animate btn_baslat.size -> (200, 48) in 180
        animate btn_baslat.fill -> #007ACC in 220
    end

3. STANDART KÜTÜPHANE: 1.005 FONKSİYON KATEGORİSİ (`boost_c_core` + `boost_stdlib`)
--------------------------------------------------------------------------------
1) Matematik & Lineer Cebir (165 fonksiyon): `bc_abs_i64`, `bc_clamp_f64`, `bc_lerp`,
   `bc_sin`, `bc_cos`, `bc_sqrt`, vektör/matris ve istatistik yardımcıları.
2) Metin & UTF-8 İşleme (140 fonksiyon): `bc_str_len`, `bc_str_cmp`, `boost_str_upper`,
   `boost_str_split`, `boost_str_replace`, `boost_utf8_validate`.
3) Koleksiyonlar & Algoritmalar (135 fonksiyon): `boost_dict_*`, sıralama, arama,
   yığın, kuyruk, halka tampon ve filtreleme işlevleri.
4) Dosya Sistemi & İşletim Sistemi (120 fonksiyon): `boost_fs_exists`, `boost_fs_read`,
   `boost_fs_write`, ortam değişkeni, süreç ve zamanlayıcı fonksiyonları.
5) GUI & Bileşen Motoru (130 fonksiyon): pencere, panel, buton, etiket, giriş,
   8px ızgara düzeni, 60 FPS ease-out animasyon ve DPI ölçekleme.
6) Girdi & Olay Yönetimi (75 fonksiyon): klavye, fare, sürükle-bırak ve kısayol işleyicileri.
7) Grafik, Direct3D 11 & Shader (95 fonksiyon): D3D11/D2D bağlama, SDF yuvarlak dikdörtgen,
   kamera ve parçacık yardımcıları (CUDA bağımlılığı yoktur; AMD RX 580 uyumlu).
8) Kriptografi, Güvenlik & BCFMLZU (70 fonksiyon): SHA-256, SHA-512, CRC-64-ECMA,
   HMAC, ChaCha20 ve BCFMLZU bütünlük doğrulaması.
9) Ağ, HTTP/HTTPS & Yerel Sunucu (75 fonksiyon): `http.dll`, `https.dll`, `wwwroot.dll`
   istemci/sunucu yardımcıları.

4. ÇALIŞAN ÖRNEK 1 — KONSOL VE SÖZLÜK (`hello_dict.bst`)
--------------------------------------------------------------------------------
!data_json
$pack_win_pe64_pack

lock UYGULAMA = "Boost v5.5.0"
make profil = {"ad": "Burak", "rol": "Geliştirici"}
profil["hedef"] = "x64"

task selamla(kisi) -> "Merhaba, " + kisi

show UYGULAMA
show selamla(profil["ad"])
show "Kayıt sayısı:", profil.boyut

repeat i in 1..3
    show "Döngü adımı:", i
end

5. ÇALIŞAN ÖRNEK 2 — GÖRSEL ARAYÜZ VE ANİMASYON (`app.bst` + `app.bsd`)
--------------------------------------------------------------------------------
!ui_kit
!ui_motion
use "app.bsd"

make tiklama = 0

on btn_say.press
    tiklama += 1
    lbl_sayac.text = "Tıklama: " + tiklama
    animate btn_say.fill -> #2563EB in 180
end

6. ÇALIŞAN ÖRNEK 3 — ÇAPRAZ PLATFORM DERLEME KOMUTLARI (`cmp.exe`)
--------------------------------------------------------------------------------
Windows PE64 (.exe) : cmp.exe app.bst -o app.exe
Windows DLL  (.dll) : cmp.exe app.bst --dll -o app.dll
Linux ELF64         : cmp.exe app.bst --target-linux -o app_linux
macOS Mach-O64      : cmp.exe app.bst --target-macos -o app_macos
BIB Doğrulama       : cmp.exe --inspect-bib boostcode.bib
BCFMLZU Doğrulama   : cmp.exe --inspect-bcfmlzu _bin_

7. AI KOD ÜRETİM KURALLARI
--------------------------------------------------------------------------------
- Her zaman UTF-8 kodlama ve 4 boşluk girinti kullan.
- Tasarım dosyalarında (`.bsd`) 4px/8px grid ve 150-250ms ease-out geçiş kullan.
- Cyberpunk, neon glow, hologram, scanline veya glitch efektleri YASAKTIR.
- Paket kullanırken dosya başına `!paket_adi` veya `$pack_paketadi` direktifi ekle.
================================================================================
)BOOST_RULES";
}

// =============================================================================
// 3. 45 Yerleşik Paket Kataloğu ve İş Parçacığı Güvenli Depo
// =============================================================================

struct BuiltinPkgSeed {
    const char* id;
    const char* display_name;
    const char* publisher;
    const char* category;
    const char* version;
    const char* description;
    uint32_t badge_rgb;
    int32_t default_installed;
    int32_t has_rules_txt;
};

/// @brief 45 gerçek, anlamlı Boost v5.5.0 yerleşik paket tanımı (1 AI + 10 UI + 8 GUI + 6 Cross + 6 Gfx + 6 Sec/Net + 8 Data/Tools).
constexpr std::array<BuiltinPkgSeed, 45u> kBuiltinSeeds = {{
    // 1. AI & Dil Kılavuzu (1)
    {"boost-rules-ai", "Boost Rules (AI Release)", "Boost Official", "AI & Docs", "5.5.0",
     "Proje dizinine tam Boost v5.5.0 dil referansını ve AI kodlama kurallarını (rules.txt) yazar.",
     0x007ACCu, 0, 1},

    // 2. Tasarım & UI Paketleri (10)
    {"ui_kit", "Boost UI Kit", "Boost UI", "UI & Design", "5.5.0",
     "Modern developer-tool arayüzleri için 4px/8px ızgaralı temel bileşen ve yüzey paketi.",
     0x2563EBu, 1, 0},
    {"ui_cards", "UI Cards & Panels", "Boost UI", "UI & Design", "5.5.0",
     "Katmanlı kart, başlık şeridi, rozet ve durum göstergesi bileşenleri.",
     0x2563EBu, 0, 0},
    {"ui_forms", "UI Forms & Validation", "Boost UI", "UI & Design", "5.5.0",
     "Doğrulamalı metin girdisi, seçici, onay kutusu ve erişilebilir form denetimleri.",
     0x2563EBu, 0, 0},
    {"ui_charts", "UI Telemetry Charts", "Boost UI", "UI & Design", "5.5.0",
     "Düşük gecikmeli çizgi, çubuk ve kıvılcım (sparkline) performans grafikleri.",
     0x0284C7u, 0, 0},
    {"ui_icons", "UI Vector Icons", "Boost UI", "UI & Design", "5.5.0",
     "16px/24px keskin vektörel IDE ve araç çubuğu simge seti.",
     0x0284C7u, 0, 0},
    {"ui_motion", "UI Ease-Out Motion", "Boost UI", "UI & Design", "5.5.0",
     "60 FPS 150-250ms ease-out (cubic-bezier) dönüşüm ve opaklık animasyon motoru.",
     0x0EA5E9u, 0, 0},
    {"ui_layout", "UI Grid & Flex Layout", "Boost UI", "UI & Design", "5.5.0",
     "4px/8px ızgara, bölünmüş görünüm (split-pane) ve duyarlı hizalama çözücüsü.",
     0x2563EBu, 0, 0},
    {"ui_theme_dark", "Modern Dark Theme", "Boost UI", "UI & Design", "5.5.0",
     "VS Code Modern Dark uyumlu katmanlı koyu yüzey (#181818 / #1F1F1F / #007ACC) teması.",
     0x334155u, 1, 0},
    {"ui_theme_light", "Modern Light Theme", "Boost UI", "UI & Design", "5.5.0",
     "Yüksek kontrastlı WCAG AA uyumlu aydınlık geliştirici aracı teması.",
     0x64748Bu, 0, 0},
    {"ui_typography", "UI Typography Pack", "Boost UI", "UI & Design", "5.5.0",
     "Segoe UI Variable ve Cascadia Mono tabular-nums tipografi ölçekleme yardımcıları.",
     0x475569u, 0, 0},

    // 3. GUI & Pencere Paketleri (8)
    {"gui_windows", "Native GUI Windows", "Boost GUI", "GUI & Window", "5.5.0",
     "PerMonitorV2 DPI farkındalıklı yerel Win32/DWM çerçeve ve pencere yöneticisi.",
     0x0D9488u, 1, 0},
    {"gui_dialogs", "Native File Dialogs", "Boost GUI", "GUI & Window", "5.5.0",
     "Yerel dosya açma, kaydetme, klasör seçme ve doğrulama iletişim kutuları.",
     0x0D9488u, 0, 0},
    {"gui_menus", "Command & Context Menus", "Boost GUI", "GUI & Window", "5.5.0",
     "Üst menü çubuğu, sağ tık bağlam menüsü ve kısayol komutu yönlendiricisi.",
     0x0F766Eu, 0, 0},
    {"gui_docking", "Dockable Workspace", "Boost GUI", "GUI & Window", "5.5.0",
     "Yeniden boyutlandırılabilir yan çubuk, alt terminal ve sekme yerleştirme yöneticisi.",
     0x0F766Eu, 0, 0},
    {"gui_canvas", "Retained Vector Canvas", "Boost GUI", "GUI & Window", "5.5.0",
     "Çift tamponlu (double-buffered) 2D çizim tuvali ve 8 tutamaçlı sürükleme yüzeyi.",
     0x14B8A6u, 0, 0},
    {"gui_tray", "System Tray Integration", "Boost GUI", "GUI & Window", "5.5.0",
     "Windows bildirim alanı (system tray) simgesi ve arka plan hizmet menüsü.",
     0x0D9488u, 0, 0},
    {"gui_notifications", "Toast Notifications", "Boost GUI", "GUI & Window", "5.5.0",
     "Engellemesiz (non-blocking) IDE durum bildirimleri ve ilerleme çubukları.",
     0x0F766Eu, 0, 0},
    {"gui_accessibility", "Accessibility & Focus", "Boost GUI", "GUI & Window", "5.5.0",
     "Klavye odak halkası, tab sırası ve ekran okuyucu UIA erişilebilirlik köprüsü.",
     0x14B8A6u, 0, 0},

    // 4. Çapraz Platform Derleme Paketleri (6)
    {"win_pe64_pack", "Windows PE64 Target", "Boost Compiler", "Cross-Target", "5.5.0",
     "Sıfır cl.exe ile doğrudan yerel Windows x64 PE64 (.exe / .dll) üretici paketi.",
     0x4F46E5u, 1, 0},
    {"linux_elf64_pack", "Linux ELF64 Target", "Boost Compiler", "Cross-Target", "5.5.0",
     "Gerçek 64-bit x86-64 Linux ELF (ET_EXEC, EM_X86_64) ikili hedef üreticisi.",
     0x4F46E5u, 0, 0},
    {"macos_macho64_pack", "macOS Mach-O64 Target", "Boost Compiler", "Cross-Target", "5.5.0",
     "Gerçek 64-bit macOS Mach-O (0xFEEDFACF, LC_SEGMENT_64) ikili hedef üreticisi.",
     0x4338CAu, 0, 0},
    {"bcfmlzu_pack", "BCFMLZU Integrity Pack", "Boost Compiler", "Cross-Target", "5.5.0",
     "Zero-Unit bit doğrulamalı _bin_, _hash_ ve w11 dağıtım paketleme motoru.",
     0x6366F1u, 1, 0},
    {"bib_runtime_pack", "BOOSTBIB2 Runtime Pack", "Boost Compiler", "Cross-Target", "5.5.0",
     "CRC-64 ve SHA-256 doğrulamalı boostcode.bib çalışma zamanı kapsayıcı paketi.",
     0x6366F1u, 1, 0},
    {"wasm_bridge_pack", "WebAssembly Bridge", "Boost Compiler", "Cross-Target", "5.5.0",
     "Boost IR modüllerini tarayıcı ve WASI çalışma zamanlarına bağlayan arayüz paketi.",
     0x4F46E5u, 0, 0},

    // 5. 2D/3D & Shader Paketleri (6)
    {"gfx_d3d11", "Direct3D 11 Renderer", "Boost Graphics", "2D/3D & Shader", "5.5.0",
     "AMD RX 580 ve DirectX 11 uyumlu donanım hızlandırmalı çizim arka ucu (CUDA'sız).",
     0xD97706u, 0, 0},
    {"gfx_d2d_vector", "Direct2D Vector Engine", "Boost Graphics", "2D/3D & Shader", "5.5.0",
     "ClearType metin ve keskin vektör çizimi için Direct2D/DirectWrite köprüsü.",
     0xD97706u, 0, 0},
    {"gfx_sdf_shaders", "SDF Shader Library", "Boost Graphics", "2D/3D & Shader", "5.5.0",
     "Pürüzsüz yuvarlak köşe ve gölge çizimi için imzalı uzaklık alanı (SDF) shader'ları.",
     0xB45309u, 0, 0},
    {"gfx_3d_mesh", "3D Mesh & Buffers", "Boost Graphics", "2D/3D & Shader", "5.5.0",
     "Vertex/Index tampon yönetimi, OBJ/glTF yükleyici ve 3B ağ dönüşüm araçları.",
     0xB45309u, 0, 0},
    {"gfx_camera", "3D Camera & Frustum", "Boost Graphics", "2D/3D & Shader", "5.5.0",
     "Perspektif/ortografik kamera, yörünge (orbit) kontrolü ve frustum kırpma matematiği.",
     0xEA580Cu, 0, 0},
    {"gfx_particles", "CPU/GPU Particle System", "Boost Graphics", "2D/3D & Shader", "5.5.0",
     "AVX2 SIMD hızlandırmalı, sabit bellek havuzlu parçacık yayıcı ve simülatör.",
     0xEA580Cu, 0, 0},

    // 6. Kripto, Güvenlik & Ağ Paketleri (6)
    {"sec_hash_bcfmlzu", "Hash-BCFMLZU Crypto", "Boost Security", "Security & Net", "5.5.0",
     "SHA-256, SHA-512, HMAC, PBKDF2 ve CRC-64-ECMA bütünlük doğrulama kütüphanesi.",
     0xDC2626u, 1, 0},
    {"sec_chacha20", "ChaCha20-Poly1305 AEAD", "Boost Security", "Security & Net", "5.5.0",
     "Yüksek hızlı akış şifreleme ve kimlik doğrulamalı veri koruma paketi.",
     0xDC2626u, 0, 0},
    {"sec_sandbox", "Process & I/O Sandbox", "Boost Security", "Security & Net", "5.5.0",
     ".bscx manifest izinlerine göre dosya sistemi ve ağ erişimini denetleyen kalkan.",
     0xB91C1Cu, 0, 0},
    {"net_http", "Boost HTTP Client/Server", "Boost Network", "Security & Net", "5.5.0",
     "WinHTTP/Winsock tabanlı hafif REST istemcisi ve yerel HTTP sunucusu.",
     0x059669u, 0, 0},
    {"net_https_tls", "Boost HTTPS TLS 1.3", "Boost Network", "Security & Net", "5.5.0",
     "Schannel tabanlı sertifika doğrulamalı güvenli HTTPS/TLS iletişim katmanı.",
     0x059669u, 0, 0},
    {"net_wwwroot", "Static WWWRoot Server", "Boost Network", "Security & Net", "5.5.0",
     "Yerel web önizleme ve statik dosya dağıtımı için sıfır bağımlılıklı sunucu.",
     0x047857u, 0, 0},

    // 7. Veri, Ses, Fizik & Araç Paketleri (8)
    {"data_json", "Boost JSON Codec", "Boost Data", "Data & Tools", "5.5.0",
     "RFC 8259 uyumlu, arena belleği destekli hızlı JSON ayrıştırıcı ve üretici.",
     0x7C3AEDu, 0, 0},
    {"data_csv", "Boost CSV Table Engine", "Boost Data", "Data & Tools", "5.5.0",
     "Büyük CSV/TSV dosyalarını akışlı (streaming) okuyan ve filtreleyen veri motoru.",
     0x7C3AEDu, 0, 0},
    {"data_ini", "Boost INI Config", "Boost Data", "Data & Tools", "5.5.0",
     "BCFMLZU.ini ve uygulama ayarları için tip güvenli INI okuyucu/yazıcı.",
     0x6D28D9u, 0, 0},
    {"data_sqlite_bridge", "SQLite C-ABI Bridge", "Boost Data", "Data & Tools", "5.5.0",
     "Yerel gömülü veritabanı sorguları için parametreli güvenli SQLite köprüsü.",
     0x6D28D9u, 0, 0},
    {"audio_core", "WASAPI Audio Core", "Boost Media", "Data & Tools", "5.5.0",
     "Düşük gecikmeli Windows WASAPI ses karıştırıcı ve WAV/PCM oynatma motoru.",
     0xDB2777u, 0, 0},
    {"phys_2d_aabb", "2D AABB Physics", "Boost Physics", "Data & Tools", "5.5.0",
     "Sabit zaman adımlı (FixedUpdate) 2D AABB çarpışma algılama ve çözümleyici.",
     0xE11D48u, 0, 0},
    {"dev_profiler", "Frame & Memory Profiler", "Boost DevTools", "Data & Tools", "5.5.0",
     "QueryPerformanceCounter ve _mym.dll arena istatistikleriyle canlı profilleyici.",
     0x0891B2u, 0, 0},
    {"dev_unit_test", "Boost Unit Test Runner", "Boost DevTools", "Data & Tools", "5.5.0",
     ".bst modülleri için deterministik birim test, iddia (assert) ve raporlama aracı.",
     0x0891B2u, 0, 0}
}};

static_assert(kBuiltinSeeds.size() == 45u, "Yerlesik Boost paket katalogu tam 45 paket icermelidir.");

/// @brief Çalışma zamanında yerleşik + yerel kurulu paketleri tutan iş parçacığı güvenli kayıt deposu.
class PackageRegistry {
public:
    PackageRegistry() {
        m_items.reserve(64u);
        for (const auto& s : kBuiltinSeeds) {
            BoostPackageInfo info{};
            CopyToFixed(info.id, sizeof(info.id), s.id);
            CopyToFixed(info.display_name, sizeof(info.display_name), s.display_name);
            CopyToFixed(info.publisher, sizeof(info.publisher), s.publisher);
            CopyToFixed(info.category, sizeof(info.category), s.category);
            CopyToFixed(info.version, sizeof(info.version), s.version);
            CopyToFixed(info.description, sizeof(info.description), s.description);
            info.badge_rgb = s.badge_rgb;
            info.installed = s.default_installed;
            info.is_local = 0;
            info.has_rules_txt = s.has_rules_txt;
            m_items.push_back(info);
        }
    }

    size_t Count() const {
        std::lock_guard<std::mutex> lock(m_mtx);
        return m_items.size();
    }

    int32_t Get(size_t index, BoostPackageInfo* out_info) const {
        if (out_info == nullptr) {
            return -1;
        }
        std::lock_guard<std::mutex> lock(m_mtx);
        if (index >= m_items.size()) {
            return -2;
        }
        *out_info = m_items[index];
        return 0;
    }

    size_t Search(const char* query_utf8, size_t* out_indices, size_t max_indices) const {
        std::lock_guard<std::mutex> lock(m_mtx);
        const std::string q = (query_utf8 != nullptr) ? ToLowerAscii(query_utf8) : std::string{};
        size_t matched = 0u;
        for (size_t i = 0u; i < m_items.size(); ++i) {
            bool hit = q.empty();
            if (!hit) {
                const auto& it = m_items[i];
                if (ToLowerAscii(it.id).find(q) != std::string::npos ||
                    ToLowerAscii(it.display_name).find(q) != std::string::npos ||
                    ToLowerAscii(it.category).find(q) != std::string::npos ||
                    ToLowerAscii(it.publisher).find(q) != std::string::npos ||
                    ToLowerAscii(it.description).find(q) != std::string::npos) {
                    hit = true;
                }
            }
            if (hit) {
                if (out_indices != nullptr && matched < max_indices) {
                    out_indices[matched] = i;
                }
                ++matched;
            }
        }
        return matched;
    }

    int32_t SetInstalled(const char* pkg_id, int32_t state, BoostPackageInfo* out_copy) {
        if (pkg_id == nullptr || pkg_id[0] == '\0') {
            return -1;
        }
        std::lock_guard<std::mutex> lock(m_mtx);
        for (auto& it : m_items) {
            if (std::strcmp(it.id, pkg_id) == 0) {
                it.installed = (state != 0) ? 1 : 0;
                if (out_copy != nullptr) {
                    *out_copy = it;
                }
                return 0;
            }
        }
        return -2;
    }

    int32_t IsInstalled(const char* pkg_id) const {
        if (pkg_id == nullptr || pkg_id[0] == '\0') {
            return 0;
        }
        std::lock_guard<std::mutex> lock(m_mtx);
        for (const auto& it : m_items) {
            if (std::strcmp(it.id, pkg_id) == 0) {
                return it.installed != 0 ? 1 : 0;
            }
        }
        return 0;
    }

    void UpsertLocalPackage(const BoostPackageInfo& info) {
        std::lock_guard<std::mutex> lock(m_mtx);
        for (auto& it : m_items) {
            if (std::strcmp(it.id, info.id) == 0) {
                it = info;
                return;
            }
        }
        m_items.push_back(info);
    }

private:
    mutable std::mutex m_mtx;
    std::vector<BoostPackageInfo> m_items;
};

PackageRegistry& GlobalRegistry() {
    static PackageRegistry instance;
    return instance;
}

} // namespace

// =============================================================================
// 4. C-ABI Dışa Aktarım Fonksiyonları (`BoostPackages.dll`)
// =============================================================================

BOOST_EXTERN_C_BEGIN

BOOST_PACKAGES_API size_t boost_pkg_count(void) {
    try {
        return GlobalRegistry().Count();
    } catch (...) {
        return 0u;
    }
}

BOOST_PACKAGES_API int32_t boost_pkg_get(size_t index, BoostPackageInfo* out_info) {
    try {
        return GlobalRegistry().Get(index, out_info);
    } catch (...) {
        return -99;
    }
}

BOOST_PACKAGES_API size_t boost_pkg_search(
    const char* query_utf8,
    size_t* out_indices,
    size_t max_indices
) {
    try {
        return GlobalRegistry().Search(query_utf8, out_indices, max_indices);
    } catch (...) {
        return 0u;
    }
}

BOOST_PACKAGES_API int32_t boost_pkg_write_ai_rules_txt(
    const char* dest_path_utf8,
    char* err_buf,
    size_t err_cap
) {
    try {
        if (dest_path_utf8 == nullptr || dest_path_utf8[0] == '\0') {
            CopyToFixed(err_buf, err_cap, "Hedef rules.txt dosya yolu boş olamaz.");
            return -1;
        }
        const char* content = GetBoostAiRulesContent();
        const size_t len = std::strlen(content);
        const fs::path target = Utf8ToPath(dest_path_utf8);
        if (!WriteBinaryFile(target, reinterpret_cast<const uint8_t*>(content), len)) {
            CopyToFixed(err_buf, err_cap, std::string("rules.txt dosyası yazılamadı: ") + dest_path_utf8);
            return -2;
        }
        CopyToFixed(err_buf, err_cap, "");
        return 0;
    } catch (...) {
        CopyToFixed(err_buf, err_cap, "rules.txt yazılırken beklenmeyen istisna oluştu.");
        return -99;
    }
}

BOOST_PACKAGES_API int32_t boost_pkg_install(
    const char* pkg_id,
    const char* workspace_dir_opt,
    char* out_msg,
    size_t msg_cap
) {
    try {
        if (pkg_id == nullptr || pkg_id[0] == '\0') {
            CopyToFixed(out_msg, msg_cap, "Paket kimliği boş olamaz.");
            return -1;
        }
        BoostPackageInfo info{};
        const int32_t rc = GlobalRegistry().SetInstalled(pkg_id, 1, &info);
        if (rc != 0) {
            CopyToFixed(out_msg, msg_cap, std::string("Paket katalogda bulunamadı: ") + pkg_id);
            return -2;
        }

        // `boost-rules-ai` kurulduğunda çalışma alanı klasörüne `rules.txt` otomatik yazılır.
        if (info.has_rules_txt != 0 && workspace_dir_opt != nullptr && workspace_dir_opt[0] != '\0') {
            const fs::path rules_path = Utf8ToPath(workspace_dir_opt) / L"rules.txt";
            const std::string rules_utf8 = PathToUtf8(rules_path);
            char err_local[512]{};
            const int32_t wrc = boost_pkg_write_ai_rules_txt(rules_utf8.c_str(), err_local, sizeof(err_local));
            if (wrc != 0) {
                CopyToFixed(out_msg, msg_cap, err_local);
                return -3;
            }
            CopyToFixed(
                out_msg,
                msg_cap,
                std::string(info.display_name) + " kuruldu ve rules.txt yazıldı: " + rules_utf8
            );
            return 0;
        }

        CopyToFixed(out_msg, msg_cap, std::string(info.display_name) + " başarıyla kuruldu.");
        return 0;
    } catch (...) {
        CopyToFixed(out_msg, msg_cap, "Paket kurulumu sırasında beklenmeyen istisna oluştu.");
        return -99;
    }
}

BOOST_PACKAGES_API int32_t boost_pkg_uninstall(
    const char* pkg_id,
    char* out_msg,
    size_t msg_cap
) {
    try {
        if (pkg_id == nullptr || pkg_id[0] == '\0') {
            CopyToFixed(out_msg, msg_cap, "Paket kimliği boş olamaz.");
            return -1;
        }
        BoostPackageInfo info{};
        const int32_t rc = GlobalRegistry().SetInstalled(pkg_id, 0, &info);
        if (rc != 0) {
            CopyToFixed(out_msg, msg_cap, std::string("Paket katalogda bulunamadı: ") + pkg_id);
            return -2;
        }
        CopyToFixed(out_msg, msg_cap, std::string(info.display_name) + " kaldırıldı.");
        return 0;
    } catch (...) {
        CopyToFixed(out_msg, msg_cap, "Paket kaldırma sırasında beklenmeyen istisna oluştu.");
        return -99;
    }
}

BOOST_PACKAGES_API int32_t boost_pkg_is_installed(const char* pkg_id) {
    try {
        return GlobalRegistry().IsInstalled(pkg_id);
    } catch (...) {
        return 0;
    }
}

BOOST_PACKAGES_API int32_t boost_pkg_build_local_triplet(
    const char* pkg_id,
    const char* display_name,
    const char* category,
    const char* boost_source,
    const char* out_dir,
    char* out_bpack,
    size_t cap1,
    char* out_bpackext,
    size_t cap2,
    char* out_b7zip,
    size_t cap3,
    char* err_buf,
    size_t err_cap
) {
    try {
        if (pkg_id == nullptr || pkg_id[0] == '\0' ||
            display_name == nullptr || display_name[0] == '\0' ||
            out_dir == nullptr || out_dir[0] == '\0') {
            CopyToFixed(err_buf, err_cap, "Paket kimliği, görünen ad ve çıktı klasörü zorunludur.");
            return -1;
        }

        const std::string id_str(pkg_id);
        const std::string name_str(display_name);
        const std::string cat_str = (category != nullptr && category[0] != '\0') ? category : "Local Plugin";
        const std::string src_str = (boost_source != nullptr) ? boost_source : "";

        // 1. `.bpackext` (BPACKEXT v1 + CRC-64 + kimlik uzunluğu + kaynak uzunluğu + ham kaynak/IR bloğu)
        std::vector<uint8_t> ext_payload;
        ext_payload.reserve(id_str.size() + src_str.size() + 32u);
        AppendU32Le(ext_payload, static_cast<uint32_t>(id_str.size()));
        ext_payload.insert(ext_payload.end(), id_str.begin(), id_str.end());
        AppendU32Le(ext_payload, static_cast<uint32_t>(src_str.size()));
        ext_payload.insert(ext_payload.end(), src_str.begin(), src_str.end());
        const uint64_t ext_crc64 = ComputeCrc64Ecma(ext_payload.data(), ext_payload.size());

        std::vector<uint8_t> bpackext_bytes;
        bpackext_bytes.reserve(24u + ext_payload.size());
        static constexpr char kExtMagic[8] = {'B', 'P', 'A', 'C', 'K', 'E', 'X', 'T'};
        bpackext_bytes.insert(bpackext_bytes.end(), kExtMagic, kExtMagic + 8);
        AppendU32Le(bpackext_bytes, 1u); // version
        AppendU32Le(bpackext_bytes, static_cast<uint32_t>(ext_payload.size()));
        AppendU64Le(bpackext_bytes, ext_crc64);
        bpackext_bytes.insert(bpackext_bytes.end(), ext_payload.begin(), ext_payload.end());

        // 2. `.b7zip` (B7ZIP v1 + orijinal boyut + sıkıştırılmış boyut + SHA-256 + RLE yük)
        const std::vector<uint8_t> compressed = CompressRle(bpackext_bytes.data(), bpackext_bytes.size());
        const auto raw_sha256 = ComputeSha256(bpackext_bytes.data(), bpackext_bytes.size());

        std::vector<uint8_t> b7zip_bytes;
        b7zip_bytes.reserve(48u + compressed.size());
        static constexpr uint8_t kB7Magic[8] = {'B', '7', 'Z', 'I', 'P', 0x01u, 0x00u, 0x00u};
        b7zip_bytes.insert(b7zip_bytes.end(), kB7Magic, kB7Magic + 8);
        AppendU32Le(b7zip_bytes, static_cast<uint32_t>(bpackext_bytes.size()));
        AppendU32Le(b7zip_bytes, static_cast<uint32_t>(compressed.size()));
        b7zip_bytes.insert(b7zip_bytes.end(), raw_sha256.begin(), raw_sha256.end());
        b7zip_bytes.insert(b7zip_bytes.end(), compressed.begin(), compressed.end());

        const auto archive_sha256 = ComputeSha256(b7zip_bytes.data(), b7zip_bytes.size());
        const std::string archive_sha_hex = FormatSha256Hex(archive_sha256);
        const std::string ext_crc_hex = FormatHex64(ext_crc64);

        // 3. `.bpack` JSON manifest
        std::ostringstream manifest;
        manifest << "{\n"
                 << "  \"format\": \"BPACK_V1\",\n"
                 << "  \"id\": \"" << EscapeJson(id_str) << "\",\n"
                 << "  \"display_name\": \"" << EscapeJson(name_str) << "\",\n"
                 << "  \"publisher\": \"Local Developer\",\n"
                 << "  \"category\": \"" << EscapeJson(cat_str) << "\",\n"
                 << "  \"version\": \"1.0.0\",\n"
                 << "  \"ext_crc64\": \"" << ext_crc_hex << "\",\n"
                 << "  \"archive_sha256\": \"" << archive_sha_hex << "\"\n"
                 << "}\n";
        const std::string bpack_text = manifest.str();

        const fs::path base_dir = Utf8ToPath(out_dir);
        const fs::path p_bpack = base_dir / Utf8ToPath(id_str + ".bpack");
        const fs::path p_bpackext = base_dir / Utf8ToPath(id_str + ".bpackext");
        const fs::path p_b7zip = base_dir / Utf8ToPath(id_str + ".b7zip");

        if (!WriteBinaryFile(p_bpack, reinterpret_cast<const uint8_t*>(bpack_text.data()), bpack_text.size()) ||
            !WriteBinaryFile(p_bpackext, bpackext_bytes.data(), bpackext_bytes.size()) ||
            !WriteBinaryFile(p_b7zip, b7zip_bytes.data(), b7zip_bytes.size())) {
            CopyToFixed(err_buf, err_cap, "Yerel üçlü paket dosyaları (.bpack/.bpackext/.b7zip) diske yazılamadı.");
            return -2;
        }

        CopyToFixed(out_bpack, cap1, PathToUtf8(p_bpack));
        CopyToFixed(out_bpackext, cap2, PathToUtf8(p_bpackext));
        CopyToFixed(out_b7zip, cap3, PathToUtf8(p_b7zip));
        CopyToFixed(err_buf, err_cap, "");
        return 0;
    } catch (...) {
        CopyToFixed(err_buf, err_cap, "Yerel üçlü paket üretilirken beklenmeyen istisna oluştu.");
        return -99;
    }
}

BOOST_PACKAGES_API int32_t boost_pkg_install_local_triplet(
    const char* bpack_path,
    const char* bpackext_path,
    const char* b7zip_path,
    char* out_msg,
    size_t msg_cap
) {
    try {
        if (bpack_path == nullptr || bpackext_path == nullptr || b7zip_path == nullptr ||
            bpack_path[0] == '\0' || bpackext_path[0] == '\0' || b7zip_path[0] == '\0') {
            CopyToFixed(out_msg, msg_cap, "Üç dosya yolu da (.bpack, .bpackext, .b7zip) zorunludur.");
            return -1;
        }

        std::vector<uint8_t> bpack_raw;
        std::vector<uint8_t> ext_raw;
        std::vector<uint8_t> b7_raw;

        if (!ReadBinaryFile(Utf8ToPath(bpack_path), bpack_raw)) {
            CopyToFixed(out_msg, msg_cap, "Manifest (.bpack) okunamadı.");
            return -2;
        }
        if (!ReadBinaryFile(Utf8ToPath(bpackext_path), ext_raw)) {
            CopyToFixed(out_msg, msg_cap, "Eklenti kaynağı (.bpackext) okunamadı.");
            return -3;
        }
        if (!ReadBinaryFile(Utf8ToPath(b7zip_path), b7_raw)) {
            CopyToFixed(out_msg, msg_cap, "Paket arşivi (.b7zip) okunamadı.");
            return -4;
        }

        // 1. `.bpack` JSON doğrulaması
        const std::string_view manifest(reinterpret_cast<const char*>(bpack_raw.data()), bpack_raw.size());
        std::string fmt, id, display_name, publisher, category, version, expected_crc_hex, expected_sha_hex;
        if (!ExtractJsonStringField(manifest, "format", fmt) || fmt != "BPACK_V1" ||
            !ExtractJsonStringField(manifest, "id", id) || id.empty() ||
            !ExtractJsonStringField(manifest, "display_name", display_name) ||
            !ExtractJsonStringField(manifest, "ext_crc64", expected_crc_hex) ||
            !ExtractJsonStringField(manifest, "archive_sha256", expected_sha_hex)) {
            CopyToFixed(out_msg, msg_cap, ".bpack manifest biçimi geçersiz veya eksik alan içeriyor.");
            return -5;
        }
        (void)ExtractJsonStringField(manifest, "publisher", publisher);
        (void)ExtractJsonStringField(manifest, "category", category);
        (void)ExtractJsonStringField(manifest, "version", version);

        // 2. `.bpackext` imza ve CRC-64 doğrulaması
        if (ext_raw.size() < 24u || std::memcmp(ext_raw.data(), "BPACKEXT", 8u) != 0) {
            CopyToFixed(out_msg, msg_cap, ".bpackext sihirli imzası (BPACKEXT) geçersiz.");
            return -6;
        }
        const uint32_t ext_payload_len = ReadU32Le(ext_raw.data() + 12u);
        const uint64_t ext_stored_crc = ReadU64Le(ext_raw.data() + 16u);
        if (24u + static_cast<size_t>(ext_payload_len) != ext_raw.size()) {
            CopyToFixed(out_msg, msg_cap, ".bpackext boyut bütünlüğü bozuk.");
            return -7;
        }
        const uint64_t ext_calc_crc = ComputeCrc64Ecma(ext_raw.data() + 24u, ext_payload_len);
        if (ext_calc_crc != ext_stored_crc || FormatHex64(ext_calc_crc) != expected_crc_hex) {
            CopyToFixed(out_msg, msg_cap, ".bpackext CRC-64 bütünlük doğrulaması başarısız.");
            return -8;
        }

        // 3. `.b7zip` imza, RLE açılımı ve SHA-256 doğrulaması
        static constexpr uint8_t kB7Magic[8] = {'B', '7', 'Z', 'I', 'P', 0x01u, 0x00u, 0x00u};
        if (b7_raw.size() < 48u || std::memcmp(b7_raw.data(), kB7Magic, 8u) != 0) {
            CopyToFixed(out_msg, msg_cap, ".b7zip arşiv sihirli imzası (B7ZIP) geçersiz.");
            return -9;
        }
        const auto actual_archive_sha = ComputeSha256(b7_raw.data(), b7_raw.size());
        if (FormatSha256Hex(actual_archive_sha) != expected_sha_hex) {
            CopyToFixed(out_msg, msg_cap, ".b7zip arşiv SHA-256 özeti .bpack manifesti ile uyuşmuyor.");
            return -10;
        }
        const uint32_t orig_len = ReadU32Le(b7_raw.data() + 8u);
        const uint32_t comp_len = ReadU32Le(b7_raw.data() + 12u);
        if (48u + static_cast<size_t>(comp_len) != b7_raw.size()) {
            CopyToFixed(out_msg, msg_cap, ".b7zip sıkıştırılmış yük boyutu uyuşmuyor.");
            return -11;
        }
        std::vector<uint8_t> decompressed;
        if (!DecompressRle(b7_raw.data() + 48u, comp_len, orig_len, decompressed)) {
            CopyToFixed(out_msg, msg_cap, ".b7zip RLE açma işlemi başarısız (bozuk arşiv).");
            return -12;
        }
        const auto inner_sha = ComputeSha256(decompressed.data(), decompressed.size());
        if (std::memcmp(inner_sha.data(), b7_raw.data() + 16u, 32u) != 0) {
            CopyToFixed(out_msg, msg_cap, ".b7zip iç veri SHA-256 doğrulaması başarısız.");
            return -13;
        }

        // 4. Doğrulanan yerel paketi kataloğa `Installed` olarak ekle
        BoostPackageInfo info{};
        CopyToFixed(info.id, sizeof(info.id), id);
        CopyToFixed(info.display_name, sizeof(info.display_name), display_name);
        CopyToFixed(info.publisher, sizeof(info.publisher), publisher.empty() ? "Local Developer" : publisher);
        CopyToFixed(info.category, sizeof(info.category), category.empty() ? "Local Plugin" : category);
        CopyToFixed(info.version, sizeof(info.version), version.empty() ? "1.0.0" : version);
        CopyToFixed(info.description, sizeof(info.description), "Doğrulanmış yerel .bpack/.bpackext/.b7zip eklentisi.");
        info.badge_rgb = 0x0D9488u;
        info.installed = 1;
        info.is_local = 1;
        info.has_rules_txt = 0;

        GlobalRegistry().UpsertLocalPackage(info);
        CopyToFixed(out_msg, msg_cap, display_name + " (.bpack/.bpackext/.b7zip) doğrulandı ve kuruldu.");
        return 0;
    } catch (...) {
        CopyToFixed(out_msg, msg_cap, "Yerel üçlü paket kurulurken beklenmeyen istisna oluştu.");
        return -99;
    }
}

BOOST_PACKAGES_API const char* boost_pkg_version(void) {
    return "5.5.0";
}

BOOST_EXTERN_C_END
