/**
 * @file    cross_emitters.cpp
 * @module  Boost.CrossTarget (BoostCrossTarget.dll)
 * @purpose Doğrulanmış `boostcode.bib` ikili yükünü gerçek 64-bit x86-64 Linux ELF64
 *          (`ET_EXEC`, `EM_X86_64`, 2 PT_LOAD program header, `.text` sys_exit(0) stub +
 *          gömülü `boostcode.bib`) ve gerçek 64-bit x86-64 macOS Mach-O64 (`0xFEEDFACF`,
 *          `CPU_TYPE_X86_64`, `MH_EXECUTE`, `LC_SEGMENT_64` `__TEXT` + `__BOOST`) ikililerine
 *          derler ve PE64/ELF64/MACH-O64 ikililerini başlık seviyesinde doğrular.
 *          Bağımlılıklar: boost_cross.h, <windows.h>, C++20 STL.
 */
#ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
  #define NOMINMAX
#endif

#include "boost_cross.h"

#include <windows.h>

#include <array>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

namespace {

namespace fs = std::filesystem;

/// @brief Sabit boyutlu C tamponuna taşmasız ve kesin null-sonlandırmalı metin kopyalar.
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

/// @brief UTF-8 yolunu Windows UTF-16 `std::filesystem::path` nesnesine çevirir.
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

/// @brief Belirtilen değeri sayfa (4096 bayt) sınırına yukarı yuvarlar.
constexpr uint64_t AlignPage4096(uint64_t val) noexcept {
    return (val + 0xFFFull) & ~0xFFFull;
}

/// @brief Küçük-uçlu (little-endian) ikili yazıcı yardımcıları (struct padding sürprizini sıfırlar).
void WriteU16Le(std::vector<uint8_t>& buf, size_t off, uint16_t v) noexcept {
    buf[off + 0u] = static_cast<uint8_t>(v & 0xFFu);
    buf[off + 1u] = static_cast<uint8_t>((v >> 8u) & 0xFFu);
}

void WriteU32Le(std::vector<uint8_t>& buf, size_t off, uint32_t v) noexcept {
    buf[off + 0u] = static_cast<uint8_t>(v & 0xFFu);
    buf[off + 1u] = static_cast<uint8_t>((v >> 8u) & 0xFFu);
    buf[off + 2u] = static_cast<uint8_t>((v >> 16u) & 0xFFu);
    buf[off + 3u] = static_cast<uint8_t>((v >> 24u) & 0xFFu);
}

void WriteU64Le(std::vector<uint8_t>& buf, size_t off, uint64_t v) noexcept {
    for (size_t i = 0u; i < 8u; ++i) {
        buf[off + i] = static_cast<uint8_t>((v >> (i * 8u)) & 0xFFu);
    }
}

void WriteFixedName16(std::vector<uint8_t>& buf, size_t off, std::string_view name) noexcept {
    const size_t n = (name.size() < 16u) ? name.size() : 16u;
    if (n > 0u) {
        std::memcpy(buf.data() + off, name.data(), n);
    }
}

uint16_t ReadU16Le(const uint8_t* p) noexcept {
    return static_cast<uint16_t>(p[0]) |
           static_cast<uint16_t>(static_cast<uint16_t>(p[1]) << 8u);
}

uint32_t ReadU32Le(const uint8_t* p) noexcept {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8u) |
           (static_cast<uint32_t>(p[2]) << 16u) |
           (static_cast<uint32_t>(p[3]) << 24u);
}

bool WriteFileBytes(const fs::path& p, const std::vector<uint8_t>& data) {
    std::error_code ec;
    if (p.has_parent_path()) {
        fs::create_directories(p.parent_path(), ec);
    }
    std::ofstream ofs(p, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) {
        return false;
    }
    if (!data.empty()) {
        ofs.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    }
    ofs.flush();
    return ofs.good();
}

} // namespace

BOOST_EXTERN_C_BEGIN

BOOST_CROSS_API int32_t boost_cross_emit_linux_elf64(
    const uint8_t* bib_data,
    size_t bib_size,
    const char* out_elf_path,
    char* err_buf,
    size_t err_cap
) {
    try {
        if (bib_data == nullptr || bib_size == 0u || out_elf_path == nullptr || out_elf_path[0] == '\0') {
            CopyToFixed(err_buf, err_cap, "ELF64 üretimi için geçerli boostcode.bib verisi ve çıktı yolu gereklidir.");
            return -1;
        }

        // Bellek/dosya düzeni (4 KB sayfa hizalı, gerçek Linux x86-64 ELF64 ET_EXEC):
        //   0x0000 .. 0x003F : Elf64_Ehdr (64 bayt)
        //   0x0040 .. 0x00AF : 2 x Elf64_Phdr (112 bayt)
        //   0x1000 .. 0x1FFF : .text yürütülebilir kod (x86-64 Linux sys_exit(0) stub)
        //   0x2000 ..        : Gömülü boostcode.bib salt-okunur veri segmenti (PT_LOAD PF_R)
        constexpr uint64_t kBaseVaddr = 0x0000000000400000ull;
        constexpr uint64_t kTextFileOff = 0x1000ull;
        constexpr uint64_t kEntryVaddr = kBaseVaddr + kTextFileOff;
        constexpr uint64_t kBibFileOff = 0x2000ull;
        constexpr uint64_t kBibVaddr = kBaseVaddr + kBibFileOff;

        // x86-64 Linux sys_exit(0): mov eax, 60; xor edi, edi; syscall
        static constexpr std::array<uint8_t, 9u> kLinuxExitStub = {
            0xB8u, 0x3Cu, 0x00u, 0x00u, 0x00u, // mov eax, 60 (SYS_exit)
            0x31u, 0xFFu,                       // xor edi, edi (status = 0)
            0x0Fu, 0x05u                        // syscall
        };

        const uint64_t bib_aligned = AlignPage4096(static_cast<uint64_t>(bib_size));
        const uint64_t total_size = kBibFileOff + bib_aligned;
        std::vector<uint8_t> image(static_cast<size_t>(total_size), 0u);

        // --- Elf64_Ehdr (64 bayt) ---
        image[0] = 0x7Fu; // EI_MAG0
        image[1] = 'E';   // EI_MAG1
        image[2] = 'L';   // EI_MAG2
        image[3] = 'F';   // EI_MAG3
        image[4] = 2u;    // ELFCLASS64
        image[5] = 1u;    // ELFDATA2LSB
        image[6] = 1u;    // EV_CURRENT
        image[7] = 0u;    // ELFOSABI_NONE (System V / Linux)
        WriteU16Le(image, 16u, 2u);           // e_type      = ET_EXEC
        WriteU16Le(image, 18u, 62u);          // e_machine   = EM_X86_64
        WriteU32Le(image, 20u, 1u);           // e_version   = EV_CURRENT
        WriteU64Le(image, 24u, kEntryVaddr);  // e_entry     = 0x401000
        WriteU64Le(image, 32u, 64ull);        // e_phoff     = 64
        WriteU64Le(image, 40u, 0ull);         // e_shoff     = 0
        WriteU32Le(image, 48u, 0u);           // e_flags     = 0
        WriteU16Le(image, 52u, 64u);          // e_ehsize    = 64
        WriteU16Le(image, 54u, 56u);          // e_phentsize = 56
        WriteU16Le(image, 56u, 2u);           // e_phnum     = 2
        WriteU16Le(image, 58u, 64u);          // e_shentsize = 64
        WriteU16Le(image, 60u, 0u);           // e_shnum     = 0
        WriteU16Le(image, 62u, 0u);           // e_shstrndx  = 0

        // --- Elf64_Phdr #0: PT_LOAD (PF_R | PF_X) — Başlık + .text ---
        constexpr size_t kPh0 = 64u;
        WriteU32Le(image, kPh0 + 0u, 1u);              // p_type   = PT_LOAD
        WriteU32Le(image, kPh0 + 4u, 5u);              // p_flags  = PF_R | PF_X
        WriteU64Le(image, kPh0 + 8u, 0ull);            // p_offset = 0
        WriteU64Le(image, kPh0 + 16u, kBaseVaddr);     // p_vaddr  = 0x400000
        WriteU64Le(image, kPh0 + 24u, kBaseVaddr);     // p_paddr  = 0x400000
        WriteU64Le(image, kPh0 + 32u, kBibFileOff);    // p_filesz = 0x2000
        WriteU64Le(image, kPh0 + 40u, kBibFileOff);    // p_memsz  = 0x2000
        WriteU64Le(image, kPh0 + 48u, 0x1000ull);      // p_align  = 4096

        // --- Elf64_Phdr #1: PT_LOAD (PF_R) — Gömülü boostcode.bib ---
        constexpr size_t kPh1 = 64u + 56u;
        WriteU32Le(image, kPh1 + 0u, 1u);                              // p_type   = PT_LOAD
        WriteU32Le(image, kPh1 + 4u, 4u);                              // p_flags  = PF_R
        WriteU64Le(image, kPh1 + 8u, kBibFileOff);                     // p_offset = 0x2000
        WriteU64Le(image, kPh1 + 16u, kBibVaddr);                      // p_vaddr  = 0x402000
        WriteU64Le(image, kPh1 + 24u, kBibVaddr);                      // p_paddr  = 0x402000
        WriteU64Le(image, kPh1 + 32u, static_cast<uint64_t>(bib_size)); // p_filesz
        WriteU64Le(image, kPh1 + 40u, static_cast<uint64_t>(bib_size)); // p_memsz
        WriteU64Le(image, kPh1 + 48u, 0x1000ull);                      // p_align  = 4096

        // --- .text stub ve gömülü boostcode.bib kopyalaması ---
        std::memcpy(image.data() + kTextFileOff, kLinuxExitStub.data(), kLinuxExitStub.size());
        std::memcpy(image.data() + kBibFileOff, bib_data, bib_size);

        if (!WriteFileBytes(Utf8ToPath(out_elf_path), image)) {
            CopyToFixed(err_buf, err_cap, std::string("Linux ELF64 dosyası yazılamadı: ") + out_elf_path);
            return -2;
        }

        CopyToFixed(err_buf, err_cap, "");
        return 0;
    } catch (...) {
        CopyToFixed(err_buf, err_cap, "Linux ELF64 üretimi sırasında beklenmeyen istisna oluştu.");
        return -99;
    }
}

BOOST_CROSS_API int32_t boost_cross_emit_macos_macho64(
    const uint8_t* bib_data,
    size_t bib_size,
    const char* out_macho_path,
    char* err_buf,
    size_t err_cap
) {
    try {
        if (bib_data == nullptr || bib_size == 0u || out_macho_path == nullptr || out_macho_path[0] == '\0') {
            CopyToFixed(err_buf, err_cap, "Mach-O64 üretimi için geçerli boostcode.bib verisi ve çıktı yolu gereklidir.");
            return -1;
        }

        // Gerçek 64-bit macOS x86-64 Mach-O (MH_MAGIC_64 = 0xFEEDFACF) düzeni:
        //   mach_header_64 (32 bayt)
        //   Load Command 0: LC_SEGMENT_64 __PAGEZERO (72 bayt)
        //   Load Command 1: LC_SEGMENT_64 __TEXT + section_64 __text (72 + 80 = 152 bayt)
        //   Load Command 2: LC_SEGMENT_64 __BOOST + section_64 __bib (72 + 80 = 152 bayt)
        //   0x1000: __text (x86-64 macOS BSD sys_exit(0) stub)
        //   0x2000: __bib  (gömülü boostcode.bib verisi)
        constexpr uint32_t kMhMagic64 = 0xFEEDFACFu;
        constexpr uint32_t kCpuTypeX86_64 = 0x01000007u;
        constexpr uint32_t kCpuSubTypeAll = 3u;
        constexpr uint32_t kMhExecute = 2u;
        constexpr uint32_t kLcSegment64 = 0x19u;

        constexpr uint64_t kTextVmAddr = 0x0000000100000000ull;
        constexpr uint64_t kTextFileOff = 0x1000ull;
        constexpr uint64_t kBibFileOff = 0x2000ull;
        constexpr uint64_t kBibVmAddr = kTextVmAddr + kBibFileOff;

        // x86-64 macOS BSD sys_exit(0): mov eax, 0x02000001; xor edi, edi; syscall
        static constexpr std::array<uint8_t, 9u> kMacExitStub = {
            0xB8u, 0x01u, 0x00u, 0x00u, 0x02u, // mov eax, 0x02000001 (BSD SYS_exit)
            0x31u, 0xFFu,                       // xor edi, edi (status = 0)
            0x0Fu, 0x05u                        // syscall
        };

        const uint64_t bib_aligned = AlignPage4096(static_cast<uint64_t>(bib_size));
        const uint64_t total_size = kBibFileOff + bib_aligned;
        std::vector<uint8_t> image(static_cast<size_t>(total_size), 0u);

        constexpr uint32_t kCmdPageZeroSize = 72u;
        constexpr uint32_t kCmdTextSize = 72u + 80u;
        constexpr uint32_t kCmdBoostSize = 72u + 80u;
        constexpr uint32_t kSizeOfCmds = kCmdPageZeroSize + kCmdTextSize + kCmdBoostSize;

        // --- mach_header_64 (32 bayt) ---
        WriteU32Le(image, 0u, kMhMagic64);
        WriteU32Le(image, 4u, kCpuTypeX86_64);
        WriteU32Le(image, 8u, kCpuSubTypeAll);
        WriteU32Le(image, 12u, kMhExecute);
        WriteU32Le(image, 16u, 3u);           // ncmds = 3
        WriteU32Le(image, 20u, kSizeOfCmds);  // sizeofcmds
        WriteU32Le(image, 24u, 0x00200085u);  // MH_NOUNDEFS | MH_DYLDLINK | MH_TWOLEVEL | MH_PIE
        WriteU32Le(image, 28u, 0u);           // reserved

        size_t off = 32u;

        // --- LC_SEGMENT_64 #0: __PAGEZERO ---
        WriteU32Le(image, off + 0u, kLcSegment64);
        WriteU32Le(image, off + 4u, kCmdPageZeroSize);
        WriteFixedName16(image, off + 8u, "__PAGEZERO");
        WriteU64Le(image, off + 24u, 0ull);           // vmaddr
        WriteU64Le(image, off + 32u, kTextVmAddr);    // vmsize (4 GB)
        WriteU64Le(image, off + 40u, 0ull);           // fileoff
        WriteU64Le(image, off + 48u, 0ull);           // filesize
        WriteU32Le(image, off + 56u, 0u);             // maxprot
        WriteU32Le(image, off + 60u, 0u);             // initprot
        WriteU32Le(image, off + 64u, 0u);             // nsects
        WriteU32Le(image, off + 68u, 0u);             // flags
        off += kCmdPageZeroSize;

        // --- LC_SEGMENT_64 #1: __TEXT + section_64 __text ---
        WriteU32Le(image, off + 0u, kLcSegment64);
        WriteU32Le(image, off + 4u, kCmdTextSize);
        WriteFixedName16(image, off + 8u, "__TEXT");
        WriteU64Le(image, off + 24u, kTextVmAddr);    // vmaddr
        WriteU64Le(image, off + 32u, kBibFileOff);    // vmsize = 0x2000
        WriteU64Le(image, off + 40u, 0ull);           // fileoff = 0
        WriteU64Le(image, off + 48u, kBibFileOff);    // filesize = 0x2000
        WriteU32Le(image, off + 56u, 7u);             // maxprot = rwx
        WriteU32Le(image, off + 60u, 5u);             // initprot = r-x
        WriteU32Le(image, off + 64u, 1u);             // nsects = 1
        WriteU32Le(image, off + 68u, 0u);             // flags
        const size_t sect_text = off + 72u;
        WriteFixedName16(image, sect_text + 0u, "__text");
        WriteFixedName16(image, sect_text + 16u, "__TEXT");
        WriteU64Le(image, sect_text + 32u, kTextVmAddr + kTextFileOff);               // addr
        WriteU64Le(image, sect_text + 40u, static_cast<uint64_t>(kMacExitStub.size())); // size
        WriteU32Le(image, sect_text + 48u, static_cast<uint32_t>(kTextFileOff));      // offset
        WriteU32Le(image, sect_text + 52u, 4u);                                       // align (2^4 = 16)
        WriteU32Le(image, sect_text + 56u, 0u);                                       // reloff
        WriteU32Le(image, sect_text + 60u, 0u);                                       // nreloc
        WriteU32Le(image, sect_text + 64u, 0x80000400u);                              // S_ATTR_PURE_INSTRUCTIONS | S_ATTR_SOME_INSTRUCTIONS
        off += kCmdTextSize;

        // --- LC_SEGMENT_64 #2: __BOOST + section_64 __bib ---
        WriteU32Le(image, off + 0u, kLcSegment64);
        WriteU32Le(image, off + 4u, kCmdBoostSize);
        WriteFixedName16(image, off + 8u, "__BOOST");
        WriteU64Le(image, off + 24u, kBibVmAddr);     // vmaddr
        WriteU64Le(image, off + 32u, bib_aligned);    // vmsize
        WriteU64Le(image, off + 40u, kBibFileOff);    // fileoff
        WriteU64Le(image, off + 48u, bib_aligned);    // filesize
        WriteU32Le(image, off + 56u, 1u);             // maxprot = r--
        WriteU32Le(image, off + 60u, 1u);             // initprot = r--
        WriteU32Le(image, off + 64u, 1u);             // nsects = 1
        WriteU32Le(image, off + 68u, 0u);             // flags
        const size_t sect_bib = off + 72u;
        WriteFixedName16(image, sect_bib + 0u, "__bib");
        WriteFixedName16(image, sect_bib + 16u, "__BOOST");
        WriteU64Le(image, sect_bib + 32u, kBibVmAddr);                      // addr
        WriteU64Le(image, sect_bib + 40u, static_cast<uint64_t>(bib_size)); // size
        WriteU32Le(image, sect_bib + 48u, static_cast<uint32_t>(kBibFileOff)); // offset
        WriteU32Le(image, sect_bib + 52u, 12u);                             // align (2^12 = 4096)

        // --- __text stub ve gömülü boostcode.bib kopyalaması ---
        std::memcpy(image.data() + kTextFileOff, kMacExitStub.data(), kMacExitStub.size());
        std::memcpy(image.data() + kBibFileOff, bib_data, bib_size);

        if (!WriteFileBytes(Utf8ToPath(out_macho_path), image)) {
            CopyToFixed(err_buf, err_cap, std::string("macOS Mach-O64 dosyası yazılamadı: ") + out_macho_path);
            return -2;
        }

        CopyToFixed(err_buf, err_cap, "");
        return 0;
    } catch (...) {
        CopyToFixed(err_buf, err_cap, "macOS Mach-O64 üretimi sırasında beklenmeyen istisna oluştu.");
        return -99;
    }
}

BOOST_CROSS_API int32_t boost_cross_verify_binary(
    const char* path_utf8,
    char* out_format,
    size_t fmt_cap
) {
    try {
        CopyToFixed(out_format, fmt_cap, "");
        if (path_utf8 == nullptr || path_utf8[0] == '\0') {
            return -1;
        }

        std::ifstream ifs(Utf8ToPath(path_utf8), std::ios::binary);
        if (!ifs.is_open()) {
            return -2;
        }

        std::array<uint8_t, 512u> head{};
        ifs.read(reinterpret_cast<char*>(head.data()), static_cast<std::streamsize>(head.size()));
        const size_t got = static_cast<size_t>(ifs.gcount());
        if (got < 32u) {
            return -3;
        }

        // 1. Windows PE64 ("MZ" -> e_lfanew -> "PE\0\0" + IMAGE_FILE_MACHINE_AMD64 0x8664)
        if (head[0] == 'M' && head[1] == 'Z' && got >= 64u) {
            const uint32_t pe_off = ReadU32Le(head.data() + 60u);
            if (pe_off + 24u <= got &&
                head[pe_off] == 'P' && head[pe_off + 1u] == 'E' &&
                head[pe_off + 2u] == 0u && head[pe_off + 3u] == 0u) {
                const uint16_t machine = ReadU16Le(head.data() + pe_off + 4u);
                if (machine == 0x8664u) {
                    CopyToFixed(out_format, fmt_cap, "PE64");
                    return 0;
                }
            }
        }

        // 2. Linux ELF64 (0x7F 'E' 'L' 'F', ELFCLASS64=2, EM_X86_64=62)
        if (head[0] == 0x7Fu && head[1] == 'E' && head[2] == 'L' && head[3] == 'F' && got >= 64u) {
            const uint8_t elf_class = head[4];
            const uint16_t machine = ReadU16Le(head.data() + 18u);
            if (elf_class == 2u && (machine == 62u || machine == 183u)) {
                CopyToFixed(out_format, fmt_cap, "ELF64");
                return 0;
            }
        }

        // 3. macOS Mach-O64 (MH_MAGIC_64 = 0xFEEDFACF, CPU_TYPE_X86_64 veya CPU_TYPE_ARM64)
        const uint32_t magic = ReadU32Le(head.data());
        if (magic == 0xFEEDFACFu && got >= 32u) {
            const uint32_t cputype = ReadU32Le(head.data() + 4u);
            if (cputype == 0x01000007u || cputype == 0x0100000Cu) {
                CopyToFixed(out_format, fmt_cap, "MACH-O64");
                return 0;
            }
        }

        return -4;
    } catch (...) {
        return -99;
    }
}

BOOST_EXTERN_C_END
