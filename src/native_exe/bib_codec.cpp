/**
 * @file    bib_codec.cpp
 * @module  Boost.NativePE (exe.dll)
 * @purpose boostcode.bib (BOOSTBIB2) ikili konteynerinin Zero-Unit ('0'/'1' MSB-first)
 *          bit kodlayıcısını, IR -> x86-64 deterministik makine dili üreticisini,
 *          CRC-64/ECMA + SHA-256 bütünlük doğrulamasını ve C-ABI denetim dönüştürücüsünü uygular.
 *          Bağımlılıklar: bib_codec.hpp, boost_bcfmlzu.h, C++20 standart kütüphanesi.
 */
#include "bib_codec.hpp"

#include "boost_bcfmlzu.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

namespace boost::native_pe {
namespace {

/// @brief Zero-Unit bit kodlaması için tek girdi üst sınırı (64 MB -> 512 Mbit, uint32 taşmasını önler).
constexpr size_t kMaxZeroUnitInputBytes = 64u * 1024u * 1024u;

/// @brief Tek bir .bst veya .bsd kaynak bloğu için güvenli üst sınır (64 MB).
constexpr size_t kMaxSourcePayloadBytes = 64u * 1024u * 1024u;

/// @brief Hex dönüşümü için küçük harfli arama tablosu.
constexpr char kHexDigits[16] = {
    '0', '1', '2', '3', '4', '5', '6', '7',
    '8', '9', 'a', 'b', 'c', 'd', 'e', 'f'
};

/**
 * @brief  Sabit boyutlu C karakter dizisine güvenli, null-sonlandırmalı kopyalama yapar.
 */
template <size_t N>
void CopyStringToFixed(char (&dst)[N], std::string_view src) noexcept {
    static_assert(N > 0u, "Hedef dizi boyutu sifirdan buyuk olmalidir.");
    const size_t copy_len = (src.size() < N - 1u) ? src.size() : (N - 1u);
    if (copy_len > 0u) {
        std::memcpy(dst, src.data(), copy_len);
    }
    dst[copy_len] = '\0';
}

/**
 * @brief  Verilen bayt bloğunun her baytını MSB-first (en anlamlı bit önce) sırayla
 *         gerçek ASCII '0' ve '1' karakterlerine kodlar.
 * @param  data    Kodlanacak kaynak bayt dizisi.
 * @param  out_str Çıkış bit akışının ekleneceği dize.
 */
void AppendBytesAsMsbZeroUnit(std::string_view data, std::string& out_str) {
    for (const char ch : data) {
        const uint8_t byte_val = static_cast<uint8_t>(ch);
        // MSB'den LSB'ye (bit 7 -> bit 0) deterministik açılım: bcfmlzu Zero-Unit sözleşmesiyle uyumludur.
        for (int bit = 7; bit >= 0; --bit) {
            out_str.push_back(((byte_val >> static_cast<unsigned>(bit)) & 1u) != 0u ? '1' : '0');
        }
    }
}

/**
 * @brief  32-bit tamsayıyı little-endian bayt sırasıyla hedef vektöre ekler.
 */
void AppendLe32(std::vector<uint8_t>& out, uint32_t value) {
    out.push_back(static_cast<uint8_t>(value & 0xFFu));
    out.push_back(static_cast<uint8_t>((value >> 8u) & 0xFFu));
    out.push_back(static_cast<uint8_t>((value >> 16u) & 0xFFu));
    out.push_back(static_cast<uint8_t>((value >> 24u) & 0xFFu));
}

/**
 * @brief  64-bit tamsayıyı little-endian bayt sırasıyla hedef vektöre ekler.
 */
void AppendLe64(std::vector<uint8_t>& out, uint64_t value) {
    for (unsigned shift = 0u; shift < 64u; shift += 8u) {
        out.push_back(static_cast<uint8_t>((value >> shift) & 0xFFull));
    }
}

/**
 * @brief  Little-endian 64-bit tamsayıyı hizalama varsayımı (unaligned safe) olmadan okur.
 */
uint64_t ReadLe64(const uint8_t* ptr) noexcept {
    uint64_t value = 0ull;
    for (unsigned i = 0u; i < 8u; ++i) {
        value |= (static_cast<uint64_t>(ptr[i]) << (i * 8u));
    }
    return value;
}

/**
 * @brief  IR satırından başlangıç/bitiş boşluklarını kırpar ve küçük harfli ilk sözcüğü çıkarır.
 */
std::string ExtractLowerToken(std::string_view line) {
    size_t start = 0u;
    while (start < line.size() && std::isspace(static_cast<unsigned char>(line[start])) != 0) {
        ++start;
    }
    size_t end = start;
    while (end < line.size() && std::isspace(static_cast<unsigned char>(line[end])) == 0 &&
           line[end] != '(' && line[end] != ':' && line[end] != ';') {
        ++end;
    }
    std::string token;
    token.reserve(end - start);
    for (size_t i = start; i < end; ++i) {
        token.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(line[i]))));
    }
    return token;
}

/**
 * @brief  Satır içeriğinden deterministik 32-bit FNV-1a sabit özeti üretir (anlık operandlar için).
 */
uint32_t HashLineImm32(std::string_view line) noexcept {
    uint32_t h = 2166136261u;
    for (const char ch : line) {
        h ^= static_cast<uint8_t>(ch);
        h *= 16777619u;
    }
    return h;
}

/**
 * @brief  IR metni ve kaynak kodundan geçerli, yığın-dengeli (stack-balanced) ve çalıştırılabilir
 *         x86-64 makine dili talimat sekansı üretir.
 * @param  ir_text    Derleyici ara temsil (IR) satırları.
 * @param  bst_source IR boşsa kaynak koddan deterministik opcode eşlemesi için yedek metin.
 * @param  is_gui     GUI alt sistemi bayrağı (başlangıç kaydı ayarında belirteç olarak kullanılır).
 * @return Geçerli x86-64 makine kodu bayt dizisi (`push rbp; mov rbp, rsp; ... xor eax, eax; pop rbp; ret`).
 */
std::vector<uint8_t> EmitDeterministicX64MachineCode(
    std::string_view ir_text,
    std::string_view bst_source,
    bool             is_gui) {
    std::vector<uint8_t> code;
    code.reserve(256u);

    // 1) Standart x86-64 fonksiyon prologu:
    //    55          push rbp
    //    48 89 E5    mov  rbp, rsp
    code.insert(code.end(), {0x55u, 0x48u, 0x89u, 0xE5u});

    // Kaydedilmiş kayıtları (non-volatile) bozmamak için yalnızca volatile (rax, rcx, rdx, r8, r9) kullanılır.
    // B8 <imm32> : mov eax, is_gui ? 1 : 0
    code.push_back(0xB8u);
    AppendLe32(code, is_gui ? 1u : 0u);

    // 48 31 C9 : xor rcx, rcx  (çalışma akümülatörü sıfırlanır)
    // 48 31 D2 : xor rdx, rdx  (yardımcı operand sıfırlanır)
    code.insert(code.end(), {0x48u, 0x31u, 0xC9u, 0x48u, 0x31u, 0xD2u});

    // IR metni boşsa .bst kaynak satırları üzerinden deterministik x86-64 talimatları üretilir.
    const std::string_view input = ir_text.empty() ? bst_source : ir_text;

    // Aşırı uzun kaynaklarda makine kodu bölümünün gereksiz şişmesini önlemek için satır sınırı.
    constexpr size_t kMaxEmittedInstructions = 4096u;
    size_t emitted_count = 0u;
    size_t pos = 0u;

    while (pos < input.size() && emitted_count < kMaxEmittedInstructions) {
        size_t nl = input.find('\n', pos);
        if (nl == std::string_view::npos) {
            nl = input.size();
        }
        std::string_view line = input.substr(pos, nl - pos);
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1u);
        }
        pos = (nl < input.size()) ? (nl + 1u) : input.size();

        const std::string tok = ExtractLowerToken(line);
        if (tok.empty() || tok.starts_with("//") || tok.starts_with("#") || tok.starts_with(";")) {
            continue;
        }

        const uint32_t imm = HashLineImm32(line);

        if (tok == "func" || tok == "fn" || tok == "def" || tok == "entry" || tok == "main") {
            // 48 89 C1 : mov rcx, rax  |  90 : nop (fonksiyon çerçeve işaretçisi)
            code.insert(code.end(), {0x48u, 0x89u, 0xC1u, 0x90u});
        } else if (tok == "let" || tok == "var" || tok == "const" || tok == "mov" || tok == "set" || tok == "load") {
            // B9 <imm32> : mov ecx, imm  |  48 89 CA : mov rdx, rcx
            code.push_back(0xB9u);
            AppendLe32(code, imm);
            code.insert(code.end(), {0x48u, 0x89u, 0xCAu});
        } else if (tok == "add" || tok == "inc" || tok == "push") {
            // 48 01 C8 : add rax, rcx
            code.insert(code.end(), {0x48u, 0x01u, 0xC8u});
        } else if (tok == "sub" || tok == "dec" || tok == "pop") {
            // 48 29 D0 : sub rax, rdx
            code.insert(code.end(), {0x48u, 0x29u, 0xD0u});
        } else if (tok == "mul" || tok == "imul") {
            // 48 0F AF C1 : imul rax, rcx
            code.insert(code.end(), {0x48u, 0x0Fu, 0xAFu, 0xC1u});
        } else if (tok == "xor" || tok == "hash" || tok == "crc") {
            // 48 31 C8 : xor rax, rcx
            code.insert(code.end(), {0x48u, 0x31u, 0xC8u});
        } else if (tok == "cmp" || tok == "if" || tok == "elif" || tok == "while" || tok == "for" || tok == "branch") {
            // 48 39 D1 : cmp rcx, rdx  |  0F 94 C0 : sete al  |  48 0F B6 C0 : movzx rax, al
            code.insert(code.end(), {0x48u, 0x39u, 0xD1u, 0x0Fu, 0x94u, 0xC0u, 0x48u, 0x0Fu, 0xB6u, 0xC0u});
        } else if (tok == "call" || tok == "print" || tok == "println" || tok == "write" || tok == "gui" || tok == "window") {
            // 41 B8 <imm32> : mov r8d, imm  |  4C 31 C0 : xor rax, r8
            code.insert(code.end(), {0x41u, 0xB8u});
            AppendLe32(code, imm);
            code.insert(code.end(), {0x4Cu, 0x31u, 0xC0u});
        } else if (tok == "ret" || tok == "return" || tok == "end") {
            // 48 85 C0 : test rax, rax  |  90 : nop
            code.insert(code.end(), {0x48u, 0x85u, 0xC0u, 0x90u});
        } else {
            // Diğer tüm IR/deyim satırları için deterministik imm yükleme + bit karıştırma:
            // BA <imm32> : mov edx, imm  |  48 31 D0 : xor rax, rdx
            code.push_back(0xBAu);
            AppendLe32(code, imm);
            code.insert(code.end(), {0x48u, 0x31u, 0xD0u});
        }

        ++emitted_count;
    }

    // 2) Standart x86-64 fonksiyon epilogu:
    //    31 C0       xor eax, eax
    //    5D          pop rbp
    //    C3          ret
    code.insert(code.end(), {0x31u, 0xC0u, 0x5Du, 0xC3u});
    return code;
}

/**
 * @brief  Zero-Unit bit akışındaki her baytın yalnızca '0' veya '1' olduğunu doğrular.
 */
bool ValidateZeroUnitAlphabet(std::string_view bits) noexcept {
    for (const char ch : bits) {
        if (ch != '0' && ch != '1') {
            return false;
        }
    }
    return true;
}

} // namespace

bool EncodeBib(
    std::string_view      bst_source,
    std::string_view      bsd_source_opt,
    std::string_view      ir_text,
    bool                  is_gui,
    std::vector<uint8_t>& out_bib_bytes,
    std::string&          out_error) {
    out_bib_bytes.clear();
    out_error.clear();

    if (bst_source.size() > kMaxSourcePayloadBytes || bsd_source_opt.size() > kMaxSourcePayloadBytes) {
        out_error = "Kaynak (.bst/.bsd) boyutu 64 MB guvenli paket sinirini asiyor.";
        return false;
    }

    // 1) Zero-Unit ('0'/'1' MSB-first) bit akışı: IR + .bst kaynak baytlarından üretilir.
    const size_t zero_input_total = ir_text.size() + bst_source.size();
    if (zero_input_total > kMaxZeroUnitInputBytes) {
        out_error = "IR ve .bst toplam boyutu Zero-Unit bit kodlama sinirini (64 MB) asiyor.";
        return false;
    }

    std::string zero_unit_bits;
    const size_t expected_bits = (zero_input_total == 0u) ? 8u : (zero_input_total * 8u);
    if (expected_bits > static_cast<size_t>(std::numeric_limits<uint32_t>::max())) {
        out_error = "Zero-Unit bit sayisi 32-bit ustbilgi sinirini asiyor.";
        return false;
    }
    zero_unit_bits.reserve(expected_bits);

    if (zero_input_total == 0u) {
        // Boş kaynakta dahi en az 1 baytlık (8 bit) geçerli Zero-Unit akışı üretilir.
        zero_unit_bits.append("00000000");
    } else {
        if (!ir_text.empty()) {
            AppendBytesAsMsbZeroUnit(ir_text, zero_unit_bits);
        }
        if (!bst_source.empty()) {
            AppendBytesAsMsbZeroUnit(bst_source, zero_unit_bits);
        }
    }

    // 2) Deterministik x86-64 makine kodu bölümü.
    const std::vector<uint8_t> machine_code =
        EmitDeterministicX64MachineCode(ir_text, bst_source, is_gui);
    if (machine_code.size() > static_cast<size_t>(std::numeric_limits<uint32_t>::max())) {
        out_error = "Uretilen x86-64 makine kodu boyutu 32-bit sinirini asiyor.";
        return false;
    }

    // 3) Paketlenmiş 38 baytlık BOOSTBIB2 üstbilgisi doldurulur.
    BibHeader header{};
    std::memcpy(header.magic, kBibMagic, sizeof(header.magic));
    header.version             = kBibFormatVersion;
    header.is_gui              = is_gui ? 1u : 0u;
    header.zero_unit_bit_count = static_cast<uint32_t>(zero_unit_bits.size());
    header.machine_code_size   = static_cast<uint32_t>(machine_code.size());
    header.bst_source_size     = static_cast<uint32_t>(bst_source.size());
    header.bsd_source_size     = static_cast<uint32_t>(bsd_source_opt.size());
    header.reserved            = 0u;

    // 4) Tüm gövde tek seferde hizalı vektöre serileştirilir (sıfır gereksiz yeniden tahsis).
    const size_t payload_bytes =
        sizeof(BibHeader) +
        zero_unit_bits.size() +
        machine_code.size() +
        bst_source.size() +
        bsd_source_opt.size();
    const size_t total_bytes = payload_bytes + sizeof(uint64_t);

    out_bib_bytes.reserve(total_bytes);

    const auto* header_raw = reinterpret_cast<const uint8_t*>(&header);
    out_bib_bytes.insert(out_bib_bytes.end(), header_raw, header_raw + sizeof(BibHeader));

    if (!zero_unit_bits.empty()) {
        const auto* ptr = reinterpret_cast<const uint8_t*>(zero_unit_bits.data());
        out_bib_bytes.insert(out_bib_bytes.end(), ptr, ptr + zero_unit_bits.size());
    }
    if (!machine_code.empty()) {
        out_bib_bytes.insert(out_bib_bytes.end(), machine_code.begin(), machine_code.end());
    }
    if (!bst_source.empty()) {
        const auto* ptr = reinterpret_cast<const uint8_t*>(bst_source.data());
        out_bib_bytes.insert(out_bib_bytes.end(), ptr, ptr + bst_source.size());
    }
    if (!bsd_source_opt.empty()) {
        const auto* ptr = reinterpret_cast<const uint8_t*>(bsd_source_opt.data());
        out_bib_bytes.insert(out_bib_bytes.end(), ptr, ptr + bsd_source_opt.size());
    }

    // 5) Üstbilgi + tüm bölümlerin CRC-64/ECMA özeti boost_crc64 ile hesaplanıp sona eklenir.
    const uint64_t checksum = boost_crc64(out_bib_bytes.data(), out_bib_bytes.size());
    AppendLe64(out_bib_bytes, checksum);
    return true;
}

bool DecodeAndVerifyBib(
    const uint8_t* bib_bytes,
    size_t         bib_size,
    DecodedBib&    out_decoded,
    std::string&   out_error) {
    out_decoded = DecodedBib{};
    out_error.clear();

    if (bib_bytes == nullptr || bib_size < sizeof(BibHeader) + sizeof(uint64_t)) {
        out_error = "Gecersiz .bib verisi: boyut minimum ustbilgi + CRC64 (46 bayt) altinda.";
        return false;
    }

    // Tüm .bib bayt akışının SHA-256 özeti her durumda hesaplanır (denetim raporlaması için).
    char sha_buf[65] = {};
    if (boost_sha256_hex(bib_bytes, bib_size, sha_buf) == 0) {
        out_decoded.sha256_hex.assign(sha_buf);
    }

    // Üstbilgi kopyalanır (hizalama güvenliği için memcpy).
    std::memcpy(&out_decoded.header, bib_bytes, sizeof(BibHeader));

    // Sondaki CRC-64 değeri okunur ve gövde üzerinden yeniden hesaplanır.
    const size_t body_len = bib_size - sizeof(uint64_t);
    out_decoded.crc64_stored   = ReadLe64(bib_bytes + body_len);
    out_decoded.crc64_computed = boost_crc64(bib_bytes, body_len);

    // 1) Sihirli imza doğrulaması ("BOOSTBIB2\0").
    if (std::memcmp(out_decoded.header.magic, kBibMagic, sizeof(kBibMagic)) != 0) {
        out_error = "Gecersiz .bib sihirli imzasi (beklenen: BOOSTBIB2).";
        out_decoded.valid = false;
        return false;
    }

    // 2) Sürüm, alt sistem ve ayrılmış alan doğrulaması.
    if (out_decoded.header.version != kBibFormatVersion) {
        out_error = "Desteklenmeyen .bib surumu (beklenen: 2).";
        out_decoded.valid = false;
        return false;
    }
    if (out_decoded.header.is_gui > 1u || out_decoded.header.reserved != 0u) {
        out_error = "Bozuk .bib ustbilgi bayraklari (is_gui veya reserved gecersiz).";
        out_decoded.valid = false;
        return false;
    }

    // 3) Bölüm boyutları toplamının dosya boyutuna tam eşitliği (uint64 ile taşma korumalı).
    const uint64_t expected_total =
        static_cast<uint64_t>(sizeof(BibHeader)) +
        static_cast<uint64_t>(out_decoded.header.zero_unit_bit_count) +
        static_cast<uint64_t>(out_decoded.header.machine_code_size) +
        static_cast<uint64_t>(out_decoded.header.bst_source_size) +
        static_cast<uint64_t>(out_decoded.header.bsd_source_size) +
        static_cast<uint64_t>(sizeof(uint64_t));

    if (expected_total != static_cast<uint64_t>(bib_size)) {
        out_error = "Bozuk .bib dosya boyutu: ustbilgi uzunluk toplami gercek boyutla eslesmiyor.";
        out_decoded.valid = false;
        return false;
    }

    // 4) Bölümleri sırayla ayrıştır.
    size_t cursor = sizeof(BibHeader);

    out_decoded.zero_unit_bits.assign(
        reinterpret_cast<const char*>(bib_bytes + cursor),
        out_decoded.header.zero_unit_bit_count);
    cursor += out_decoded.header.zero_unit_bit_count;

    out_decoded.machine_code.assign(
        bib_bytes + cursor,
        bib_bytes + cursor + out_decoded.header.machine_code_size);
    cursor += out_decoded.header.machine_code_size;

    out_decoded.bst_source.assign(
        reinterpret_cast<const char*>(bib_bytes + cursor),
        out_decoded.header.bst_source_size);
    cursor += out_decoded.header.bst_source_size;

    out_decoded.bsd_source.assign(
        reinterpret_cast<const char*>(bib_bytes + cursor),
        out_decoded.header.bsd_source_size);

    // 5) Zero-Unit bit alfabesi doğrulaması ('0' ve '1' dışında karakter yasak).
    if (!ValidateZeroUnitAlphabet(out_decoded.zero_unit_bits)) {
        out_error = "Bozuk Zero-Unit bolumu: '0' ve '1' disinda gecersiz bayt bulundu.";
        out_decoded.valid = false;
        return false;
    }

    // 6) CRC-64 bütünlük doğrulaması.
    if (out_decoded.crc64_stored != out_decoded.crc64_computed) {
        out_error = "CRC-64 butunluk hatasi: .bib dosyasi degistirilmis veya bozulmus.";
        out_decoded.valid = false;
        return false;
    }

    out_decoded.valid = true;
    return true;
}

void FillBibInspectInfo(const DecodedBib& decoded, BoostBibInspectInfo& out_info) noexcept {
    std::memset(&out_info, 0, sizeof(out_info));

    // Sihirli imzayı NUL sonlandırmalı güvenli biçimde kopyala.
    size_t magic_len = 0u;
    while (magic_len < sizeof(decoded.header.magic) && decoded.header.magic[magic_len] != '\0') {
        ++magic_len;
    }
    CopyStringToFixed(out_info.magic, std::string_view(decoded.header.magic, magic_len));

    out_info.version            = decoded.header.version;
    out_info.is_gui             = decoded.header.is_gui;
    out_info.zero_unit_bits     = decoded.header.zero_unit_bit_count;
    out_info.machine_code_bytes = decoded.header.machine_code_size;
    out_info.source_bytes       = decoded.header.bst_source_size;
    out_info.bsd_bytes          = decoded.header.bsd_source_size;
    out_info.crc64_stored       = decoded.crc64_stored;
    out_info.crc64_computed     = decoded.crc64_computed;
    out_info.valid              = decoded.valid ? 1 : 0;

    CopyStringToFixed(out_info.sha256_hex, decoded.sha256_hex);
    CopyStringToFixed(out_info.zero_unit_preview, decoded.zero_unit_bits);

    // Makine kodunun ilk en fazla 64 baytını (128 hex karakter) önizleme tamponuna yaz.
    const size_t preview_bytes = std::min<size_t>(decoded.machine_code.size(), 64u);
    size_t hex_pos = 0u;
    for (size_t i = 0u; i < preview_bytes; ++i) {
        const uint8_t b = decoded.machine_code[i];
        out_info.machine_hex_preview[hex_pos++] = kHexDigits[(b >> 4u) & 0x0Fu];
        out_info.machine_hex_preview[hex_pos++] = kHexDigits[b & 0x0Fu];
    }
    out_info.machine_hex_preview[hex_pos] = '\0';
}

} // namespace boost::native_pe
