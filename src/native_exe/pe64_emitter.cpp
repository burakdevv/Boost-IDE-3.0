/**
 * @file    pe64_emitter.cpp
 * @module  Boost.NativePE (exe.dll)
 * @purpose Doğrudan geçerli Windows x86-64 PE32+ (AMD64) `.exe` ve `.dll` ikilileri üretir:
 *          DOS başlığı + stub, PE imzası, COFF başlığı, OptionalHeader64, 3 bölüm (.text,
 *          .rdata, .bib), RIP-relative x86-64 giriş/export makine kodu, Import Directory +
 *          IAT (`boostmain.dll!boostmain_entry_exe`, `KERNEL32.dll!ExitProcess`) ve DLL
 *          modunda Export Directory (`boost_module.dll!boost_module_run`).
 *          Bağımlılıklar: pe64_emitter.hpp, C++20 standart kütüphanesi (OS başlığı gerektirmez).
 */
#include "pe64_emitter.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

namespace boost::native_pe {
namespace {

/// @brief Tek bir PE gömülü `.bib` yükü için güvenli üst sınır (256 MB).
constexpr size_t kMaxEmbeddedBibBytes = 256u * 1024u * 1024u;

/// @brief PE32+ üstbilgilerinin (DOS + Stub + PE + COFF + Optional64 + 3 Section) disk boyutu.
constexpr uint32_t kSizeOfHeaders = 0x200u;

/// @brief `.text` bölümü RVA başlangıcı.
constexpr uint32_t kTextSectionRva = 0x1000u;

/// @brief `.rdata` bölümü RVA başlangıcı.
constexpr uint32_t kRdataSectionRva = 0x2000u;

/// @brief DLL içindeki `boost_module_run` dışa aktarım fonksiyonunun `.text` içi ofseti (RVA = 0x1010).
constexpr uint32_t kDllExportRunOffset = 0x10u;

/// @brief Deterministik zaman damgası (tekrarlanabilir ikili üretim için).
constexpr uint32_t kDeterministicPeTimestamp = 0x67000000u;

#pragma pack(push, 1)

/**
 * @struct PeDosHeader
 * @brief  64 baytlık standart MS-DOS MZ üstbilgisi (`e_lfanew` = 0x80).
 */
struct PeDosHeader {
    uint16_t e_magic;
    uint16_t e_cblp;
    uint16_t e_cp;
    uint16_t e_crlc;
    uint16_t e_cparhdr;
    uint16_t e_minalloc;
    uint16_t e_maxalloc;
    uint16_t e_ss;
    uint16_t e_sp;
    uint16_t e_csum;
    uint16_t e_ip;
    uint16_t e_cs;
    uint16_t e_lfarlc;
    uint16_t e_ovno;
    uint16_t e_res[4];
    uint16_t e_oemid;
    uint16_t e_oeminfo;
    uint16_t e_res2[10];
    uint32_t e_lfanew;
};

/**
 * @struct PeCoffHeader
 * @brief  20 baytlık COFF dosya başlığı (AMD64 = 0x8664).
 */
struct PeCoffHeader {
    uint16_t Machine;
    uint16_t NumberOfSections;
    uint32_t TimeDateStamp;
    uint32_t PointerToSymbolTable;
    uint32_t NumberOfSymbols;
    uint16_t SizeOfOptionalHeader;
    uint16_t Characteristics;
};

/**
 * @struct PeDataDirectory
 * @brief  8 baytlık PE veri dizini girişi (VirtualAddress + Size).
 */
struct PeDataDirectory {
    uint32_t VirtualAddress;
    uint32_t Size;
};

/**
 * @struct PeOptionalHeader64
 * @brief  240 (0xF0) baytlık PE32+ (64-bit) isteğe bağlı üstbilgi.
 */
struct PeOptionalHeader64 {
    uint16_t        Magic;
    uint8_t         MajorLinkerVersion;
    uint8_t         MinorLinkerVersion;
    uint32_t        SizeOfCode;
    uint32_t        SizeOfInitializedData;
    uint32_t        SizeOfUninitializedData;
    uint32_t        AddressOfEntryPoint;
    uint32_t        BaseOfCode;
    uint64_t        ImageBase;
    uint32_t        SectionAlignment;
    uint32_t        FileAlignment;
    uint16_t        MajorOperatingSystemVersion;
    uint16_t        MinorOperatingSystemVersion;
    uint16_t        MajorImageVersion;
    uint16_t        MinorImageVersion;
    uint16_t        MajorSubsystemVersion;
    uint16_t        MinorSubsystemVersion;
    uint32_t        Win32VersionValue;
    uint32_t        SizeOfImage;
    uint32_t        SizeOfHeaders;
    uint32_t        CheckSum;
    uint16_t        Subsystem;
    uint16_t        DllCharacteristics;
    uint64_t        SizeOfStackReserve;
    uint64_t        SizeOfStackCommit;
    uint64_t        SizeOfHeapReserve;
    uint64_t        SizeOfHeapCommit;
    uint32_t        LoaderFlags;
    uint32_t        NumberOfRvaAndSizes;
    PeDataDirectory DataDirectory[16];
};

/**
 * @struct PeSectionHeader
 * @brief  40 baytlık PE bölüm tablosu kaydı.
 */
struct PeSectionHeader {
    char     Name[8];
    uint32_t VirtualSize;
    uint32_t VirtualAddress;
    uint32_t SizeOfRawData;
    uint32_t PointerToRawData;
    uint32_t PointerToRelocations;
    uint32_t PointerToLinenumbers;
    uint16_t NumberOfRelocations;
    uint16_t NumberOfLinenumbers;
    uint32_t Characteristics;
};

/**
 * @struct PeImportDescriptor
 * @brief  20 baytlık PE içe aktarma (Import Directory) tanımlayıcısı.
 */
struct PeImportDescriptor {
    uint32_t OriginalFirstThunk;
    uint32_t TimeDateStamp;
    uint32_t ForwarderChain;
    uint32_t Name;
    uint32_t FirstThunk;
};

/**
 * @struct PeExportDirectory
 * @brief  40 baytlık PE dışa aktarma (Export Directory) tablosu.
 */
struct PeExportDirectory {
    uint32_t Characteristics;
    uint32_t TimeDateStamp;
    uint16_t MajorVersion;
    uint16_t MinorVersion;
    uint32_t Name;
    uint32_t Base;
    uint32_t NumberOfFunctions;
    uint32_t NumberOfNames;
    uint32_t AddressOfFunctions;
    uint32_t AddressOfNames;
    uint32_t AddressOfNameOrdinals;
};

#pragma pack(pop)

// PE32+ ikili düzeninin derleme zamanında matematiksel doğruluğunu kilitleyen kontroller.
static_assert(sizeof(PeDosHeader) == 64u, "PeDosHeader 64 bayt olmalidir.");
static_assert(sizeof(PeCoffHeader) == 20u, "PeCoffHeader 20 bayt olmalidir.");
static_assert(sizeof(PeOptionalHeader64) == 0xF0u, "PeOptionalHeader64 240 bayt (0xF0) olmalidir.");
static_assert(sizeof(PeSectionHeader) == 40u, "PeSectionHeader 40 bayt olmalidir.");
static_assert(sizeof(PeImportDescriptor) == 20u, "PeImportDescriptor 20 bayt olmalidir.");
static_assert(sizeof(PeExportDirectory) == 40u, "PeExportDirectory 40 bayt olmalidir.");
static_assert(0x80u + 4u + sizeof(PeCoffHeader) + sizeof(PeOptionalHeader64) + 3u * sizeof(PeSectionHeader) == kSizeOfHeaders,
              "Toplam PE ustbilgi boyutu tam 0x200 (512 bayt) olmalidir.");

/**
 * @brief  Değeri 2'nin kuvveti olan hizalama sınırına yukarı yuvarlar.
 */
uint32_t AlignUp(uint32_t value, uint32_t alignment) noexcept {
    if (alignment == 0u) {
        return value;
    }
    const uint32_t rem = value % alignment;
    return (rem == 0u) ? value : (value + (alignment - rem));
}

/**
 * @brief  32-bit tamsayıyı little-endian olarak vektörün sonuna yazar.
 */
void AppendU32(std::vector<uint8_t>& buf, uint32_t val) {
    buf.push_back(static_cast<uint8_t>(val & 0xFFu));
    buf.push_back(static_cast<uint8_t>((val >> 8u) & 0xFFu));
    buf.push_back(static_cast<uint8_t>((val >> 16u) & 0xFFu));
    buf.push_back(static_cast<uint8_t>((val >> 24u) & 0xFFu));
}

/**
 * @brief  İşaretli 32-bit RIP-relative göreli ofseti little-endian olarak yazar.
 */
void AppendI32(std::vector<uint8_t>& buf, int32_t val) {
    AppendU32(buf, static_cast<uint32_t>(val));
}

/**
 * @brief  Hedef tampon içinde belirtilen ofsete 32-bit little-endian değer yazar.
 */
void WriteU32At(std::vector<uint8_t>& buf, size_t offset, uint32_t val) noexcept {
    buf[offset + 0u] = static_cast<uint8_t>(val & 0xFFu);
    buf[offset + 1u] = static_cast<uint8_t>((val >> 8u) & 0xFFu);
    buf[offset + 2u] = static_cast<uint8_t>((val >> 16u) & 0xFFu);
    buf[offset + 3u] = static_cast<uint8_t>((val >> 24u) & 0xFFu);
}

/**
 * @brief  Hedef tampon içinde belirtilen ofsete 64-bit little-endian değer yazar.
 */
void WriteU64At(std::vector<uint8_t>& buf, size_t offset, uint64_t val) noexcept {
    for (unsigned i = 0u; i < 8u; ++i) {
        buf[offset + i] = static_cast<uint8_t>((val >> (i * 8u)) & 0xFFull);
    }
}

/**
 * @brief  Vektör boyutunu istenen hizalama katına 0x00 baytlarıyla tamamlar.
 */
void PadToAlignment(std::vector<uint8_t>& buf, size_t alignment) {
    const size_t rem = buf.size() % alignment;
    if (rem != 0u) {
        buf.insert(buf.end(), alignment - rem, 0x00u);
    }
}

/**
 * @brief  Null-sonlandırmalı ASCII metni vektöre ekler ve başlangıç ofsetini döndürür.
 */
uint32_t AppendNullTerminatedString(std::vector<uint8_t>& buf, std::string_view text) {
    const uint32_t start_off = static_cast<uint32_t>(buf.size());
    for (const char ch : text) {
        buf.push_back(static_cast<uint8_t>(ch));
    }
    buf.push_back(0x00u);
    return start_off;
}

/**
 * @brief  2-bayt hizalı PE IMAGE_IMPORT_BY_NAME (Hint=0 + ASCII sembol adı) kaydı ekler.
 */
uint32_t AppendImportByName(std::vector<uint8_t>& buf, std::string_view func_name) {
    PadToAlignment(buf, 2u);
    const uint32_t start_off = static_cast<uint32_t>(buf.size());
    // 2 baytlık Hint alanı (0x0000: loader isimle eşleştirir)
    buf.push_back(0x00u);
    buf.push_back(0x00u);
    for (const char ch : func_name) {
        buf.push_back(static_cast<uint8_t>(ch));
    }
    buf.push_back(0x00u);
    // PE spesifikasyonu gereği tek uzunlukta ise 1 bayt dolgu eklenir.
    PadToAlignment(buf, 2u);
    return start_off;
}

/**
 * @struct RdataLayout
 * @brief  `.rdata` bölümü içinde üretilen Import, IAT ve (DLL için) Export dizinlerinin
 *         tam RVA ve boyut bilgilerini tutar.
 */
struct RdataLayout {
    std::vector<uint8_t> bytes;
    uint32_t             iat_rva = 0u;
    uint32_t             iat_size = 0u;
    uint32_t             iat_boostmain_rva = 0u;
    uint32_t             iat_exitproc_rva = 0u;
    uint32_t             import_dir_rva = 0u;
    uint32_t             import_dir_size = 0u;
    uint32_t             export_dir_rva = 0u;
    uint32_t             export_dir_size = 0u;
};

/**
 * @brief  `.rdata` bölümünün tamamını (IAT, Import Directory, ILT, Hint/Name dizeleri ve
 *         DLL modunda Export Directory) inşa eder.
 * @param  is_dll true ise `boost_module.dll` / `boost_module_run` Export Directory eklenir.
 * @return Tampon ve tüm DataDirectory RVA/boyut bilgilerini içeren RdataLayout.
 */
RdataLayout BuildRdataSection(bool is_dll) {
    RdataLayout layout{};
    auto& buf = layout.bytes;
    buf.reserve(512u);

    // 1) IAT bloğu `.rdata` başına (RVA 0x2000) yerleştirilir:
    //    +0x00: boostmain.dll IAT (2 x uint64: entry + null) -> 16 bayt
    //    +0x10: KERNEL32.dll  IAT (2 x uint64: entry + null) -> 16 bayt
    //    Toplam IAT boyutu: 0x20 (32 bayt). Windows loader DataDirectory[12] üzerinden
    //    yalnızca bu aralığı yükleme anında geçici yazılabilir yapıp adresleri yamar.
    const uint32_t iat_off           = 0x00u;
    const uint32_t iat_boostmain_off = 0x00u;
    const uint32_t iat_exitproc_off  = 0x10u;
    buf.resize(0x20u, 0x00u);

    layout.iat_rva           = kRdataSectionRva + iat_off;
    layout.iat_size          = 0x20u;
    layout.iat_boostmain_rva = kRdataSectionRva + iat_boostmain_off;
    layout.iat_exitproc_rva  = kRdataSectionRva + iat_exitproc_off;

    // 2) Import Directory Table (3 x 20 bayt = 60 bayt: boostmain.dll, KERNEL32.dll, null sonlandırıcı)
    const uint32_t import_dir_off = static_cast<uint32_t>(buf.size()); // 0x20
    const uint32_t import_dir_sz  = static_cast<uint32_t>(3u * sizeof(PeImportDescriptor));
    buf.resize(buf.size() + import_dir_sz, 0x00u);

    layout.import_dir_rva  = kRdataSectionRva + import_dir_off;
    layout.import_dir_size = import_dir_sz;

    // 3) ILT (Import Lookup Table) — 8-bayt hizalı
    PadToAlignment(buf, 8u);
    const uint32_t ilt_boostmain_off = static_cast<uint32_t>(buf.size());
    buf.resize(buf.size() + 16u, 0x00u);
    const uint32_t ilt_exitproc_off = static_cast<uint32_t>(buf.size());
    buf.resize(buf.size() + 16u, 0x00u);

    // 4) Hint/Name kayıtları ve DLL isimleri
    const uint32_t hint_boostmain_off = AppendImportByName(buf, "boostmain_entry_exe");
    const uint32_t hint_exitproc_off  = AppendImportByName(buf, "ExitProcess");
    const uint32_t dll_boostmain_off  = AppendNullTerminatedString(buf, "boostmain.dll");
    const uint32_t dll_kernel32_off   = AppendNullTerminatedString(buf, "KERNEL32.dll");

    const uint64_t hint_boostmain_rva = static_cast<uint64_t>(kRdataSectionRva + hint_boostmain_off);
    const uint64_t hint_exitproc_rva  = static_cast<uint64_t>(kRdataSectionRva + hint_exitproc_off);

    // ILT ve IAT girişlerini Hint/Name RVA'larıyla doldur (bit 63 = 0 -> isimle import).
    WriteU64At(buf, ilt_boostmain_off, hint_boostmain_rva);
    WriteU64At(buf, iat_boostmain_off, hint_boostmain_rva);
    WriteU64At(buf, ilt_exitproc_off, hint_exitproc_rva);
    WriteU64At(buf, iat_exitproc_off, hint_exitproc_rva);

    // Import Descriptor 0: boostmain.dll
    PeImportDescriptor desc0{};
    desc0.OriginalFirstThunk = kRdataSectionRva + ilt_boostmain_off;
    desc0.TimeDateStamp      = 0u;
    desc0.ForwarderChain     = 0u;
    desc0.Name               = kRdataSectionRva + dll_boostmain_off;
    desc0.FirstThunk         = kRdataSectionRva + iat_boostmain_off;
    std::memcpy(buf.data() + import_dir_off, &desc0, sizeof(desc0));

    // Import Descriptor 1: KERNEL32.dll
    PeImportDescriptor desc1{};
    desc1.OriginalFirstThunk = kRdataSectionRva + ilt_exitproc_off;
    desc1.TimeDateStamp      = 0u;
    desc1.ForwarderChain     = 0u;
    desc1.Name               = kRdataSectionRva + dll_kernel32_off;
    desc1.FirstThunk         = kRdataSectionRva + iat_exitproc_off;
    std::memcpy(buf.data() + import_dir_off + sizeof(PeImportDescriptor), &desc1, sizeof(desc1));
    // Descriptor 2 zaten sıfırlanmış durumda (null sonlandırıcı).

    // 5) DLL modunda Export Directory (`boost_module.dll` -> `boost_module_run` @ RVA 0x1010)
    if (is_dll) {
        PadToAlignment(buf, 4u);
        const uint32_t export_start_off = static_cast<uint32_t>(buf.size());
        buf.resize(buf.size() + sizeof(PeExportDirectory), 0x00u);

        // Export Address Table (EAT): 1 fonksiyon -> RVA 0x1010
        const uint32_t eat_off = static_cast<uint32_t>(buf.size());
        AppendU32(buf, kTextSectionRva + kDllExportRunOffset);

        // Export Name Pointer Table (ENPT): 1 isim RVA'sı (aşağıda yamanacak)
        const uint32_t enpt_off = static_cast<uint32_t>(buf.size());
        AppendU32(buf, 0u);

        // Export Ordinal Table (EOT): 16-bit 0 indeksi (Base=1 ile ordinal 1)
        const uint32_t eot_off = static_cast<uint32_t>(buf.size());
        buf.push_back(0x00u);
        buf.push_back(0x00u);

        // DLL ve dışa aktarılan fonksiyon isim dizeleri
        const uint32_t export_dll_name_off  = AppendNullTerminatedString(buf, "boost_module.dll");
        const uint32_t export_func_name_off = AppendNullTerminatedString(buf, "boost_module_run");

        // ENPT kaydını fonksiyon adının gerçek RVA'sıyla yama.
        WriteU32At(buf, enpt_off, kRdataSectionRva + export_func_name_off);

        PeExportDirectory exp{};
        exp.Characteristics       = 0u;
        exp.TimeDateStamp         = kDeterministicPeTimestamp;
        exp.MajorVersion          = 1u;
        exp.MinorVersion          = 0u;
        exp.Name                  = kRdataSectionRva + export_dll_name_off;
        exp.Base                  = 1u;
        exp.NumberOfFunctions     = 1u;
        exp.NumberOfNames         = 1u;
        exp.AddressOfFunctions    = kRdataSectionRva + eat_off;
        exp.AddressOfNames        = kRdataSectionRva + enpt_off;
        exp.AddressOfNameOrdinals = kRdataSectionRva + eot_off;
        std::memcpy(buf.data() + export_start_off, &exp, sizeof(exp));

        const uint32_t export_end_off = static_cast<uint32_t>(buf.size());
        layout.export_dir_rva  = kRdataSectionRva + export_start_off;
        layout.export_dir_size = export_end_off - export_start_off;
    }

    return layout;
}

/**
 * @brief  `.text` bölümü için x86-64 RIP-relative giriş ve (DLL ise) `boost_module_run`
 *         makine kodunu üretir.
 * @param  is_dll            true ise DllMain (0x1000) + boost_module_run (0x1010); false ise EXE girişi.
 * @param  bib_rva           Gömülü `.bib` bölümünün sanal RVA başlangıcı (0x3000).
 * @param  bib_size          Gömülü `boostcode.bib` verisinin gerçek bayt uzunluğu.
 * @param  iat_boostmain_rva `boostmain_entry_exe` IAT slot RVA'sı.
 * @param  iat_exitproc_rva  `ExitProcess` IAT slot RVA'sı.
 * @return `.text` bölümünün ham makine kodu baytları.
 */
std::vector<uint8_t> BuildTextSection(
    bool     is_dll,
    uint32_t bib_rva,
    uint32_t bib_size,
    uint32_t iat_boostmain_rva,
    uint32_t iat_exitproc_rva) {
    std::vector<uint8_t> code;
    code.reserve(64u);

    auto current_rva = [&code]() noexcept -> uint32_t {
        return kTextSectionRva + static_cast<uint32_t>(code.size());
    };

    if (!is_dll) {
        // --- EXE Giriş Noktası (RVA 0x1000) ---
        // 48 83 EC 28 : sub rsp, 0x28 (32B shadow space + 16B x64 ABI stack hizalama)
        code.insert(code.end(), {0x48u, 0x83u, 0xECu, 0x28u});

        // 48 8D 0D <disp32> : lea rcx, [rip + disp32]  -> rcx = &embedded_bib (RVA 0x3000)
        {
            const uint32_t next_rva = current_rva() + 7u;
            const int32_t disp = static_cast<int32_t>(bib_rva) - static_cast<int32_t>(next_rva);
            code.insert(code.end(), {0x48u, 0x8Du, 0x0Du});
            AppendI32(code, disp);
        }

        // BA <imm32> : mov edx, bib_size
        code.push_back(0xBAu);
        AppendU32(code, bib_size);

        // 45 31 C0 : xor r8d, r8d (3. argüman = 0 / nullptr)
        code.insert(code.end(), {0x45u, 0x31u, 0xC0u});

        // FF 15 <disp32> : call qword ptr [rip + disp32] -> boostmain.dll!boostmain_entry_exe
        {
            const uint32_t next_rva = current_rva() + 6u;
            const int32_t disp = static_cast<int32_t>(iat_boostmain_rva) - static_cast<int32_t>(next_rva);
            code.insert(code.end(), {0xFFu, 0x15u});
            AppendI32(code, disp);
        }

        // 89 C1 : mov ecx, eax (çıkış kodunu ExitProcess ilk parametresine aktar)
        code.insert(code.end(), {0x89u, 0xC1u});

        // FF 15 <disp32> : call qword ptr [rip + disp32] -> KERNEL32.dll!ExitProcess
        {
            const uint32_t next_rva = current_rva() + 6u;
            const int32_t disp = static_cast<int32_t>(iat_exitproc_rva) - static_cast<int32_t>(next_rva);
            code.insert(code.end(), {0xFFu, 0x15u});
            AppendI32(code, disp);
        }

        // 48 83 C4 28 : add rsp, 0x28
        // C3          : ret
        code.insert(code.end(), {0x48u, 0x83u, 0xC4u, 0x28u, 0xC3u});
    } else {
        // --- DLL Giriş Noktası: DllMain (RVA 0x1000) ---
        // B8 01 00 00 00 : mov eax, 1 (TRUE)
        // C3             : ret
        code.insert(code.end(), {0xB8u, 0x01u, 0x00u, 0x00u, 0x00u, 0xC3u});

        // Fonksiyon sınırı 16-bayt hizalama dolgusu (0xCC = int3) -> boost_module_run tam RVA 0x1010'da başlar.
        while (code.size() < kDllExportRunOffset) {
            code.push_back(0xCCu);
        }

        // --- DLL Export: boost_module_run (RVA 0x1010) ---
        // 48 83 EC 28 : sub rsp, 0x28
        code.insert(code.end(), {0x48u, 0x83u, 0xECu, 0x28u});

        // 48 8D 0D <disp32> : lea rcx, [rip + disp32] -> rcx = &embedded_bib
        {
            const uint32_t next_rva = current_rva() + 7u;
            const int32_t disp = static_cast<int32_t>(bib_rva) - static_cast<int32_t>(next_rva);
            code.insert(code.end(), {0x48u, 0x8Du, 0x0Du});
            AppendI32(code, disp);
        }

        // BA <imm32> : mov edx, bib_size
        code.push_back(0xBAu);
        AppendU32(code, bib_size);

        // 45 31 C0 : xor r8d, r8d
        code.insert(code.end(), {0x45u, 0x31u, 0xC0u});

        // FF 15 <disp32> : call qword ptr [rip + disp32] -> boostmain.dll!boostmain_entry_exe
        {
            const uint32_t next_rva = current_rva() + 6u;
            const int32_t disp = static_cast<int32_t>(iat_boostmain_rva) - static_cast<int32_t>(next_rva);
            code.insert(code.end(), {0xFFu, 0x15u});
            AppendI32(code, disp);
        }

        // 48 83 C4 28 : add rsp, 0x28
        // C3          : ret (eax dönüş kodu aynen korunur)
        code.insert(code.end(), {0x48u, 0x83u, 0xC4u, 0x28u, 0xC3u});
    }

    return code;
}

/**
 * @brief  EXE ve DLL için ortak PE32+ (AMD64) ikili birleştirme çekirdeği.
 */
bool EmitPe64Image(
    const std::vector<uint8_t>& bib_bytes,
    bool                        is_dll,
    bool                        is_gui,
    std::vector<uint8_t>&       out_pe_bytes,
    std::string&                out_error) {
    out_pe_bytes.clear();
    out_error.clear();

    if (bib_bytes.empty()) {
        out_error = "PE32+ uretimi icin gomulecek boostcode.bib verisi bos olamaz.";
        return false;
    }
    if (bib_bytes.size() > kMaxEmbeddedBibBytes) {
        out_error = "Gomulecek boostcode.bib boyutu 256 MB PE32+ guvenli sinirini asiyor.";
        return false;
    }

    // 1) `.rdata` bölümünü oluştur ve RVA yerleşimini hesapla.
    const RdataLayout rdata = BuildRdataSection(is_dll);
    const uint32_t rdata_virtual_size = static_cast<uint32_t>(rdata.bytes.size());
    const uint32_t rdata_raw_size     = AlignUp(std::max<uint32_t>(rdata_virtual_size, 1u), kPeFileAlignment);
    const uint32_t rdata_virtual_span = AlignUp(std::max<uint32_t>(rdata_virtual_size, 1u), kPeSectionAlignment);

    // `.bib` bölümü standartta RVA 0x3000'de başlar (`.rdata` < 4 KB olduğu sürece tam 0x3000).
    const uint32_t bib_rva          = kRdataSectionRva + rdata_virtual_span;
    const uint32_t bib_virtual_size = static_cast<uint32_t>(bib_bytes.size());
    const uint32_t bib_raw_size     = AlignUp(bib_virtual_size, kPeFileAlignment);
    const uint32_t bib_virtual_span = AlignUp(bib_virtual_size, kPeSectionAlignment);

    // 2) `.text` bölümünü kesin RVA'larla oluştur.
    const std::vector<uint8_t> text_code = BuildTextSection(
        is_dll,
        bib_rva,
        bib_virtual_size,
        rdata.iat_boostmain_rva,
        rdata.iat_exitproc_rva);
    const uint32_t text_virtual_size = static_cast<uint32_t>(text_code.size());
    const uint32_t text_raw_size     = AlignUp(std::max<uint32_t>(text_virtual_size, 1u), kPeFileAlignment);

    // 3) Ham dosya ofsetleri (FileAlignment = 0x200).
    const uint32_t text_raw_ptr  = kSizeOfHeaders;                 // 0x200
    const uint32_t rdata_raw_ptr = text_raw_ptr + text_raw_size;   // 0x400
    const uint32_t bib_raw_ptr   = rdata_raw_ptr + rdata_raw_size; // 0x600
    const uint32_t total_file_sz = bib_raw_ptr + bib_raw_size;

    // 4) Toplam sanal görüntü boyutu (SizeOfImage = SectionAlignment katı).
    const uint32_t size_of_image = AlignUp(bib_rva + bib_virtual_span, kPeSectionAlignment);

    // Çıkış tamponunu sıfır dolgulu olarak tek tahsiste ayır.
    out_pe_bytes.assign(total_file_sz, 0x00u);

    // --- A) DOS Header (0x00 .. 0x3F) ---
    PeDosHeader dos{};
    dos.e_magic    = 0x5A4Du; // 'M','Z'
    dos.e_cblp     = 0x0090u;
    dos.e_cp       = 0x0003u;
    dos.e_cparhdr  = 0x0004u;
    dos.e_maxalloc = 0xFFFFu;
    dos.e_sp       = 0x00B8u;
    dos.e_lfarlc   = 0x0040u;
    dos.e_lfanew   = 0x00000080u;
    std::memcpy(out_pe_bytes.data(), &dos, sizeof(dos));

    // --- B) Standart 16-bit DOS Stub (0x40 .. 0x7F) ---
    static constexpr std::array<uint8_t, 57u> kDosStub = {
        0x0Eu, 0x1Fu, 0xBAu, 0x0Eu, 0x00u, 0xB4u, 0x09u, 0xCDu,
        0x21u, 0xB8u, 0x01u, 0x4Cu, 0xCDu, 0x21u,
        'T', 'h', 'i', 's', ' ', 'p', 'r', 'o', 'g', 'r', 'a', 'm', ' ',
        'c', 'a', 'n', 'n', 'o', 't', ' ', 'b', 'e', ' ', 'r', 'u', 'n', ' ',
        'i', 'n', ' ', 'D', 'O', 'S', ' ', 'm', 'o', 'd', 'e', '.', '\r', '\r', '\n', '$'
    };
    std::memcpy(out_pe_bytes.data() + 0x40u, kDosStub.data(), kDosStub.size());

    // --- C) PE Signature (0x80 .. 0x83) ---
    out_pe_bytes[0x80u] = 'P';
    out_pe_bytes[0x81u] = 'E';
    out_pe_bytes[0x82u] = 0x00u;
    out_pe_bytes[0x83u] = 0x00u;

    // --- D) COFF File Header (0x84 .. 0x97) ---
    PeCoffHeader coff{};
    coff.Machine              = 0x8664u; // IMAGE_FILE_MACHINE_AMD64
    coff.NumberOfSections     = 3u;
    coff.TimeDateStamp        = kDeterministicPeTimestamp;
    coff.PointerToSymbolTable = 0u;
    coff.NumberOfSymbols      = 0u;
    coff.SizeOfOptionalHeader = static_cast<uint16_t>(sizeof(PeOptionalHeader64)); // 0xF0
    // EXE: EXECUTABLE_IMAGE | LARGE_ADDRESS_AWARE (0x0022)
    // DLL: EXECUTABLE_IMAGE | LARGE_ADDRESS_AWARE | DLL (0x2022)
    coff.Characteristics      = is_dll ? 0x2022u : 0x0022u;
    std::memcpy(out_pe_bytes.data() + 0x84u, &coff, sizeof(coff));

    // --- E) Optional Header64 (0x98 .. 0x187) ---
    PeOptionalHeader64 opt{};
    opt.Magic                       = 0x020Bu; // PE32+
    opt.MajorLinkerVersion          = 14u;
    opt.MinorLinkerVersion          = 40u;
    opt.SizeOfCode                  = text_raw_size;
    opt.SizeOfInitializedData       = rdata_raw_size + bib_raw_size;
    opt.SizeOfUninitializedData     = 0u;
    opt.AddressOfEntryPoint         = kTextSectionRva; // 0x1000
    opt.BaseOfCode                  = kTextSectionRva; // 0x1000
    opt.ImageBase                   = is_dll ? kPeDllImageBase : kPeExeImageBase;
    opt.SectionAlignment            = kPeSectionAlignment;
    opt.FileAlignment               = kPeFileAlignment;
    opt.MajorOperatingSystemVersion = 6u;
    opt.MinorOperatingSystemVersion = 0u;
    opt.MajorImageVersion           = 1u;
    opt.MinorImageVersion           = 0u;
    opt.MajorSubsystemVersion       = 6u;
    opt.MinorSubsystemVersion       = 0u;
    opt.Win32VersionValue           = 0u;
    opt.SizeOfImage                 = size_of_image;
    opt.SizeOfHeaders               = kSizeOfHeaders;
    opt.CheckSum                    = 0u;
    opt.Subsystem                   = is_dll ? 3u : (is_gui ? 2u : 3u);
    // HIGH_ENTROPY_VA | DYNAMIC_BASE | NX_COMPAT | TERMINAL_SERVER_AWARE (0x8160).
    // Tüm .text talimatları saf RIP-relative olduğu için ASLR altında relocation tablosu olmadan çalışır.
    opt.DllCharacteristics          = 0x8160u;
    opt.SizeOfStackReserve          = 0x0000000000100000ull;
    opt.SizeOfStackCommit           = 0x0000000000001000ull;
    opt.SizeOfHeapReserve           = 0x0000000000100000ull;
    opt.SizeOfHeapCommit            = 0x0000000000001000ull;
    opt.LoaderFlags                 = 0u;
    opt.NumberOfRvaAndSizes         = 16u;

    // DataDirectory[0]: Export Directory (yalnızca DLL)
    if (is_dll) {
        opt.DataDirectory[0].VirtualAddress = rdata.export_dir_rva;
        opt.DataDirectory[0].Size           = rdata.export_dir_size;
    }
    // DataDirectory[1]: Import Directory
    opt.DataDirectory[1].VirtualAddress = rdata.import_dir_rva;
    opt.DataDirectory[1].Size           = rdata.import_dir_size;
    // DataDirectory[12]: Import Address Table (IAT)
    opt.DataDirectory[12].VirtualAddress = rdata.iat_rva;
    opt.DataDirectory[12].Size           = rdata.iat_size;

    std::memcpy(out_pe_bytes.data() + 0x98u, &opt, sizeof(opt));

    // --- F) 3 Bölüm Başlığı (0x188 .. 0x1FF) ---
    PeSectionHeader sections[3] = {};

    // Bölüm 0: .text (CODE | EXECUTE | READ = 0x60000020)
    std::memcpy(sections[0].Name, ".text", 5u);
    sections[0].VirtualSize      = text_virtual_size;
    sections[0].VirtualAddress   = kTextSectionRva;
    sections[0].SizeOfRawData    = text_raw_size;
    sections[0].PointerToRawData = text_raw_ptr;
    sections[0].Characteristics  = 0x60000020u;

    // Bölüm 1: .rdata (INITIALIZED_DATA | READ = 0x40000040)
    std::memcpy(sections[1].Name, ".rdata", 6u);
    sections[1].VirtualSize      = rdata_virtual_size;
    sections[1].VirtualAddress   = kRdataSectionRva;
    sections[1].SizeOfRawData    = rdata_raw_size;
    sections[1].PointerToRawData = rdata_raw_ptr;
    sections[1].Characteristics  = 0x40000040u;

    // Bölüm 2: .bib (INITIALIZED_DATA | READ = 0x40000040)
    std::memcpy(sections[2].Name, ".bib", 4u);
    sections[2].VirtualSize      = bib_virtual_size;
    sections[2].VirtualAddress   = bib_rva;
    sections[2].SizeOfRawData    = bib_raw_size;
    sections[2].PointerToRawData = bib_raw_ptr;
    sections[2].Characteristics  = 0x40000040u;

    std::memcpy(out_pe_bytes.data() + 0x188u, sections, sizeof(sections));

    // --- G) Bölüm Gövdelerini Disk Ofsetlerine Kopyala ---
    std::memcpy(out_pe_bytes.data() + text_raw_ptr, text_code.data(), text_code.size());
    std::memcpy(out_pe_bytes.data() + rdata_raw_ptr, rdata.bytes.data(), rdata.bytes.size());
    std::memcpy(out_pe_bytes.data() + bib_raw_ptr, bib_bytes.data(), bib_bytes.size());

    return true;
}

} // namespace

bool EmitPe64Exe(
    const std::vector<uint8_t>& bib_bytes,
    bool                        is_gui,
    std::vector<uint8_t>&       out_pe_bytes,
    std::string&                out_error) {
    return EmitPe64Image(bib_bytes, false, is_gui, out_pe_bytes, out_error);
}

bool EmitPe64Dll(
    const std::vector<uint8_t>& bib_bytes,
    std::vector<uint8_t>&       out_pe_bytes,
    std::string&                out_error) {
    return EmitPe64Image(bib_bytes, true, false, out_pe_bytes, out_error);
}

} // namespace boost::native_pe
