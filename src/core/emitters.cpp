/**
 * @file    emitters.cpp
 * @module  Boost.Core.Emitters
 * @purpose PE64 .exe/.dll, BOOSTBIB2 .bib (+VM), B5MCHB01 .mchb, BOOSTUI1 .boost
 *          ikili üreticilerini, .bsm bölüm ayrıştırıcısını ve IR/C++20 üreticisini uygular.
 */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "core/crypto.hpp"
#include "core/emitters.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <sstream>

namespace boost_core {

namespace {

constexpr char kBibMagic[10]    = { 'B','O','O','S','T','B','I','B','2','\0' };
constexpr char kMchbMagic[9]    = { 'B','5','M','C','H','B','0','1','\0' };
constexpr char kBoostUiMagic[9] = { 'B','O','O','S','T','U','I','1','\0' };

#pragma pack(push, 1)
struct BibHeader {
  char     magic[10];
  uint32_t version;
  uint32_t flags;
  uint64_t crc64;
  uint64_t payload_size;
  uint64_t machine_size;
  uint64_t meta_size;
  char     name[64];
  uint8_t  sha256[32];
};

struct MchbHeader {
  char     magic[9];
  uint32_t version;
  uint32_t is_gui;
  uint32_t is_release;
  uint32_t entry_count;
  uint32_t setting_count;
  uint64_t machine_size;
  uint64_t manifest_size;
  uint64_t crc64;
  char     name[64];
  char     entry_symbol[64];
  uint8_t  sha256[32];
};

struct BoostUiNodeDisk {
  char     kind[16];
  char     name[32];
  char     text[64];
  int32_t  x;
  int32_t  y;
  int32_t  w;
  int32_t  h;
  uint32_t color_rgb;
};

struct BoostUiHeader {
  char     magic[9];
  uint32_t version;
  uint32_t node_count;
  uint32_t screen_w;
  uint32_t screen_h;
  char     screen_name[64];
  uint64_t crc64;
  uint8_t  sha256[32];
};
#pragma pack(pop)

std::string TrimStr(const std::string& s) {
  size_t b = 0;
  while (b < s.size() && std::isspace(static_cast<unsigned char>(s[b]))) { ++b; }
  size_t e = s.size();
  while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) { --e; }
  return s.substr(b, e - b);
}

/// @brief BCFMLZU x86_64 makine kodu önyükleme bloğu (mov eax, 0; ret + kimlik imzası).
std::vector<uint8_t> BuildBcfmlzuStub(const std::string& tag) {
  std::vector<uint8_t> stub = {
      0x48, 0x31, 0xC0, // xor rax, rax
      0xC3,             // ret
      'B', 'C', 'F', 'M', 'L', 'Z', 'U', '6'
  };
  const size_t n = std::min<size_t>(tag.size(), 20);
  stub.insert(stub.end(), tag.begin(), tag.begin() + static_cast<ptrdiff_t>(n));
  return stub;
}

/// @brief Metinden süslü parantez eşleştirerek `.bsm` bölüm bloğunu çıkarır.
bool ExtractNamedBlock(const std::string& src, const std::string& kw, std::string& out_body) {
  size_t pos = 0;
  while (pos < src.size()) {
    const size_t found = src.find(kw, pos);
    if (found == std::string::npos) { return false; }

    // Kelime sınırı kontrolü (ör. "my_logic" eşleşmesini engeller).
    const bool left_ok = (found == 0) ||
                         !(std::isalnum(static_cast<unsigned char>(src[found - 1])) || src[found - 1] == '_');
    size_t after = found + kw.size();
    while (after < src.size() && std::isspace(static_cast<unsigned char>(src[after]))) { ++after; }

    if (left_ok && after < src.size() && src[after] == '{') {
      int depth = 1;
      size_t i = after + 1;
      bool in_str = false;
      while (i < src.size() && depth > 0) {
        const char c = src[i];
        if (c == '"' && (i == 0 || src[i - 1] != '\\')) { in_str = !in_str; }
        else if (!in_str) {
          if (c == '{') { ++depth; }
          else if (c == '}') { --depth; }
        }
        ++i;
      }
      if (depth == 0) {
        out_body = src.substr(after + 1, (i - 1) - (after + 1));
        return true;
      }
    }
    pos = found + kw.size();
  }
  return false;
}

/// @brief IR satırlarını BOOSTBIB2 VM bayt koduna (0x01 SHOW, 0x00 HALT) derler.
std::vector<uint8_t> CompileIrToBytecode(const std::string& ir) {
  std::vector<uint8_t> bc;
  std::istringstream iss(ir);
  std::string line;
  while (std::getline(iss, line)) {
    const std::string t = TrimStr(line);
    if (t.rfind("SHOW ", 0) == 0) {
      std::string msg = t.substr(5);
      if (msg.size() > 500) { msg.resize(500); }
      const uint16_t mlen = static_cast<uint16_t>(msg.size());
      bc.push_back(0x01u); // OP_SHOW
      bc.push_back(static_cast<uint8_t>(mlen & 0xFFu));
      bc.push_back(static_cast<uint8_t>((mlen >> 8) & 0xFFu));
      bc.insert(bc.end(), msg.begin(), msg.end());
    }
  }
  if (bc.empty()) {
    const std::string fallback = "BOOST6_BIB_READY";
    const uint16_t mlen = static_cast<uint16_t>(fallback.size());
    bc.push_back(0x01u);
    bc.push_back(static_cast<uint8_t>(mlen & 0xFFu));
    bc.push_back(static_cast<uint8_t>((mlen >> 8) & 0xFFu));
    bc.insert(bc.end(), fallback.begin(), fallback.end());
  }
  bc.push_back(0x00u); // OP_HALT
  return bc;
}

} // namespace

BsmSections SplitBsmSource(const std::string& raw_source) {
  BsmSections sec;
  sec.has_logic  = ExtractNamedBlock(raw_source, "logic", sec.logic);
  sec.has_design = ExtractNamedBlock(raw_source, "design", sec.design);
  sec.has_three  = ExtractNamedBlock(raw_source, "three", sec.three);
  sec.has_hw     = ExtractNamedBlock(raw_source, "hw", sec.hw);
  return sec;
}

std::string EmitIrFromSource(const std::string& raw_source) {
  const BsmSections bsm = SplitBsmSource(raw_source);
  const std::string& code = bsm.has_logic ? bsm.logic : raw_source;

  std::ostringstream ir;
  ir << "; BOOST 6.0 IR MODULE\n";
  ir << "META format=" << (bsm.has_logic ? "bsm" : "bst/bs") << "\n";

  std::istringstream iss(code);
  std::string line;
  uint32_t lineno = 0;
  while (std::getline(iss, line)) {
    ++lineno;
    const std::string t = TrimStr(line);
    if (t.empty() || t.rfind("//", 0) == 0 || t.rfind("--", 0) == 0) { continue; }
    if (t.rfind("show ", 0) == 0 || t.rfind("print(", 0) == 0) {
      ir << "SHOW " << t << "\n";
    } else if (t.rfind("local ", 0) == 0 || t.rfind("make ", 0) == 0 || t.rfind("lock ", 0) == 0) {
      ir << "DECL L" << lineno << " " << t << "\n";
    } else if (t.rfind("function ", 0) == 0 || t.rfind("task ", 0) == 0) {
      ir << "FUNC L" << lineno << " " << t << "\n";
    } else if (t.rfind("assert(", 0) == 0) {
      ir << "ASSERT L" << lineno << " " << t << "\n";
    } else {
      ir << "STMT L" << lineno << " " << t << "\n";
    }
  }
  if (bsm.has_design) { ir << "SECTION design bytes=" << bsm.design.size() << "\n"; }
  if (bsm.has_hw)     { ir << "SECTION hw bytes=" << bsm.hw.size() << "\n"; }
  ir << "HALT\n";
  return ir.str();
}

std::string EmitCpp20FromSource(const std::string& raw_source, const std::string& module_name) {
  const std::string ir = EmitIrFromSource(raw_source);
  std::ostringstream cpp;
  cpp << "// Boost 6.0 Otomatik Uretilen C++20 Modulu: " << module_name << "\n"
      << "#include <cstdio>\n"
      << "#include <cstdint>\n\n"
      << "extern \"C\" int32_t boost_module_entry() {\n"
      << "  std::puts(\"Boost 6.0 Module: " << module_name << "\");\n"
      << "  return 42;\n"
      << "}\n\n"
      << "/*\n" << ir << "*/\n";
  return cpp.str();
}

int32_t EmitPe64Exe(const std::string& out_path, uint32_t exit_code, uint32_t subsystem) {
  if (out_path.empty()) { return BOOST_ERR_ARG; }

  constexpr uint32_t kFileAlign = 0x200;
  constexpr uint32_t kSectAlign = 0x1000;
  constexpr uint32_t kImageSize = 0x2000;
  constexpr uint32_t kTotalFile = 0x400;

  std::vector<uint8_t> pe(kTotalFile, 0);

  IMAGE_DOS_HEADER dos{};
  dos.e_magic    = IMAGE_DOS_SIGNATURE;
  dos.e_cblp     = 0x90;
  dos.e_cp       = 0x03;
  dos.e_cparhdr  = 0x04;
  dos.e_maxalloc = 0xFFFF;
  dos.e_lfanew   = 0x80;
  std::memcpy(pe.data(), &dos, sizeof(dos));

  IMAGE_NT_HEADERS64 nt{};
  nt.Signature                       = IMAGE_NT_SIGNATURE;
  nt.FileHeader.Machine              = IMAGE_FILE_MACHINE_AMD64;
  nt.FileHeader.NumberOfSections     = 1;
  nt.FileHeader.SizeOfOptionalHeader = sizeof(IMAGE_OPTIONAL_HEADER64);
  nt.FileHeader.Characteristics      = IMAGE_FILE_EXECUTABLE_IMAGE | IMAGE_FILE_LARGE_ADDRESS_AWARE;

  auto& opt = nt.OptionalHeader;
  opt.Magic                       = IMAGE_NT_OPTIONAL_HDR64_MAGIC;
  opt.MajorLinkerVersion          = 14;
  opt.SizeOfCode                  = kFileAlign;
  opt.AddressOfEntryPoint         = kSectAlign;
  opt.BaseOfCode                  = kSectAlign;
  opt.ImageBase                   = 0x0000000140000000ull;
  opt.SectionAlignment            = kSectAlign;
  opt.FileAlignment               = kFileAlign;
  opt.MajorOperatingSystemVersion = 6;
  opt.MajorSubsystemVersion       = 6;
  opt.SizeOfImage                 = kImageSize;
  opt.SizeOfHeaders               = kFileAlign;
  opt.Subsystem                   = static_cast<WORD>(subsystem == 0 ? IMAGE_SUBSYSTEM_WINDOWS_CUI : subsystem);
  opt.DllCharacteristics          = IMAGE_DLLCHARACTERISTICS_DYNAMIC_BASE |
                                    IMAGE_DLLCHARACTERISTICS_NX_COMPAT |
                                    IMAGE_DLLCHARACTERISTICS_HIGH_ENTROPY_VA;
  opt.SizeOfStackReserve          = 0x100000;
  opt.SizeOfStackCommit           = 0x1000;
  opt.SizeOfHeapReserve           = 0x100000;
  opt.SizeOfHeapCommit            = 0x1000;
  opt.NumberOfRvaAndSizes         = IMAGE_NUMBEROF_DIRECTORY_ENTRIES;
  std::memcpy(pe.data() + 0x80, &nt, sizeof(nt));

  IMAGE_SECTION_HEADER sec{};
  std::memcpy(sec.Name, ".text\0\0\0", 8);
  sec.Misc.VirtualSize = 0x100;
  sec.VirtualAddress   = kSectAlign;
  sec.SizeOfRawData    = kFileAlign;
  sec.PointerToRawData = kFileAlign;
  sec.Characteristics  = IMAGE_SCN_CNT_CODE | IMAGE_SCN_MEM_EXECUTE | IMAGE_SCN_MEM_READ;
  std::memcpy(pe.data() + 0x80 + sizeof(nt), &sec, sizeof(sec));

  // Gerçek x86_64 giriş makine kodu: mov eax, exit_code ; ret
  pe[kFileAlign + 0] = 0xB8;
  std::memcpy(pe.data() + kFileAlign + 1, &exit_code, 4);
  pe[kFileAlign + 5] = 0xC3;

  return WriteFileBytes(out_path, pe.data(), pe.size()) ? BOOST_OK : BOOST_ERR_IO;
}

int32_t EmitPe64Dll(const std::string& out_path, const std::string& internal_name, const std::string& export_sym) {
  if (out_path.empty()) { return BOOST_ERR_ARG; }
  const std::string dll_name = internal_name.empty() ? "boost_module.dll" : internal_name;
  const std::string sym_name = export_sym.empty() ? "b5_module_entry" : export_sym;

  constexpr uint32_t kFileAlign = 0x200;
  constexpr uint32_t kSectAlign = 0x1000;
  constexpr uint32_t kTextRva   = 0x1000;
  constexpr uint32_t kEdataRva  = 0x2000;
  constexpr uint32_t kTextOff   = 0x200;
  constexpr uint32_t kEdataOff  = 0x400;
  constexpr uint32_t kTotalFile = 0x600;

  std::vector<uint8_t> pe(kTotalFile, 0);

  IMAGE_DOS_HEADER dos{};
  dos.e_magic    = IMAGE_DOS_SIGNATURE;
  dos.e_cblp     = 0x90;
  dos.e_cp       = 0x03;
  dos.e_cparhdr  = 0x04;
  dos.e_maxalloc = 0xFFFF;
  dos.e_lfanew   = 0x80;
  std::memcpy(pe.data(), &dos, sizeof(dos));

  IMAGE_NT_HEADERS64 nt{};
  nt.Signature                       = IMAGE_NT_SIGNATURE;
  nt.FileHeader.Machine              = IMAGE_FILE_MACHINE_AMD64;
  nt.FileHeader.NumberOfSections     = 2;
  nt.FileHeader.SizeOfOptionalHeader = sizeof(IMAGE_OPTIONAL_HEADER64);
  nt.FileHeader.Characteristics      = IMAGE_FILE_EXECUTABLE_IMAGE | IMAGE_FILE_LARGE_ADDRESS_AWARE | IMAGE_FILE_DLL;

  auto& opt = nt.OptionalHeader;
  opt.Magic                       = IMAGE_NT_OPTIONAL_HDR64_MAGIC;
  opt.MajorLinkerVersion          = 14;
  opt.SizeOfCode                  = kFileAlign;
  opt.AddressOfEntryPoint         = kTextRva;
  opt.BaseOfCode                  = kTextRva;
  opt.ImageBase                   = 0x0000000180000000ull;
  opt.SectionAlignment            = kSectAlign;
  opt.FileAlignment               = kFileAlign;
  opt.MajorOperatingSystemVersion = 6;
  opt.MajorSubsystemVersion       = 6;
  opt.SizeOfImage                 = 0x3000;
  opt.SizeOfHeaders               = kFileAlign;
  opt.Subsystem                   = IMAGE_SUBSYSTEM_WINDOWS_CUI;
  opt.DllCharacteristics          = IMAGE_DLLCHARACTERISTICS_DYNAMIC_BASE |
                                    IMAGE_DLLCHARACTERISTICS_NX_COMPAT |
                                    IMAGE_DLLCHARACTERISTICS_HIGH_ENTROPY_VA;
  opt.SizeOfStackReserve          = 0x100000;
  opt.SizeOfStackCommit           = 0x1000;
  opt.SizeOfHeapReserve           = 0x100000;
  opt.SizeOfHeapCommit            = 0x1000;
  opt.NumberOfRvaAndSizes         = IMAGE_NUMBEROF_DIRECTORY_ENTRIES;
  opt.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT].VirtualAddress = kEdataRva;
  opt.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT].Size           = 0x100;
  std::memcpy(pe.data() + 0x80, &nt, sizeof(nt));

  IMAGE_SECTION_HEADER text{};
  std::memcpy(text.Name, ".text\0\0\0", 8);
  text.Misc.VirtualSize = 0x100;
  text.VirtualAddress   = kTextRva;
  text.SizeOfRawData    = kFileAlign;
  text.PointerToRawData = kTextOff;
  text.Characteristics  = IMAGE_SCN_CNT_CODE | IMAGE_SCN_MEM_EXECUTE | IMAGE_SCN_MEM_READ;

  IMAGE_SECTION_HEADER edata{};
  std::memcpy(edata.Name, ".edata\0\0", 8);
  edata.Misc.VirtualSize = 0x100;
  edata.VirtualAddress   = kEdataRva;
  edata.SizeOfRawData    = kFileAlign;
  edata.PointerToRawData = kEdataOff;
  edata.Characteristics  = IMAGE_SCN_CNT_INITIALIZED_DATA | IMAGE_SCN_MEM_READ;

  const size_t sec_base = 0x80 + sizeof(nt);
  std::memcpy(pe.data() + sec_base, &text, sizeof(text));
  std::memcpy(pe.data() + sec_base + sizeof(text), &edata, sizeof(edata));

  // DllMain: mov eax, 1 ; ret
  pe[kTextOff + 0] = 0xB8;
  pe[kTextOff + 1] = 0x01;
  pe[kTextOff + 5] = 0xC3;

  // Dışa aktarılan fonksiyon: mov eax, 42 ; ret
  pe[kTextOff + 16] = 0xB8;
  pe[kTextOff + 17] = 42;
  pe[kTextOff + 21] = 0xC3;

  const uint32_t addr_table_rva = kEdataRva + 0x28;
  const uint32_t name_ptr_rva   = kEdataRva + 0x2C;
  const uint32_t ord_table_rva  = kEdataRva + 0x30;
  const uint32_t dll_name_rva   = kEdataRva + 0x40;
  const uint32_t sym_name_rva   = kEdataRva + 0x80;

  IMAGE_EXPORT_DIRECTORY exp{};
  exp.Name                  = dll_name_rva;
  exp.Base                  = 1;
  exp.NumberOfFunctions     = 1;
  exp.NumberOfNames         = 1;
  exp.AddressOfFunctions    = addr_table_rva;
  exp.AddressOfNames        = name_ptr_rva;
  exp.AddressOfNameOrdinals = ord_table_rva;
  std::memcpy(pe.data() + kEdataOff, &exp, sizeof(exp));

  const uint32_t fn_rva = kTextRva + 16;
  std::memcpy(pe.data() + kEdataOff + 0x28, &fn_rva, 4);
  std::memcpy(pe.data() + kEdataOff + 0x2C, &sym_name_rva, 4);
  const uint16_t ord = 0;
  std::memcpy(pe.data() + kEdataOff + 0x30, &ord, 2);

  std::strncpy(reinterpret_cast<char*>(pe.data() + kEdataOff + 0x40), dll_name.c_str(), 63);
  std::strncpy(reinterpret_cast<char*>(pe.data() + kEdataOff + 0x80), sym_name.c_str(), 127);

  return WriteFileBytes(out_path, pe.data(), pe.size()) ? BOOST_OK : BOOST_ERR_IO;
}

int32_t VerifyPe64File(const std::string& path, BoostPe64Info* out_info) {
  if (path.empty() || !out_info) { return BOOST_ERR_ARG; }
  std::memset(out_info, 0, sizeof(*out_info));

  std::vector<uint8_t> bytes;
  if (!ReadFileBytes(path, bytes)) { return BOOST_ERR_IO; }
  if (bytes.size() < sizeof(IMAGE_DOS_HEADER) + sizeof(IMAGE_NT_HEADERS64)) { return BOOST_ERR_FORMAT; }

  IMAGE_DOS_HEADER dos{};
  std::memcpy(&dos, bytes.data(), sizeof(dos));
  if (dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < 0 ||
      static_cast<size_t>(dos.e_lfanew) + sizeof(IMAGE_NT_HEADERS64) > bytes.size()) {
    return BOOST_ERR_FORMAT;
  }

  IMAGE_NT_HEADERS64 nt{};
  std::memcpy(&nt, bytes.data() + dos.e_lfanew, sizeof(nt));
  if (nt.Signature != IMAGE_NT_SIGNATURE ||
      nt.FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64 ||
      nt.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) {
    return BOOST_ERR_FORMAT;
  }

  std::string hex;
  if (!ComputeSha256Hex(bytes.data(), bytes.size(), hex)) { return BOOST_ERR_CRYPTO; }

  out_info->valid         = 1u;
  out_info->is_dll        = (nt.FileHeader.Characteristics & IMAGE_FILE_DLL) ? 1u : 0u;
  out_info->section_count = nt.FileHeader.NumberOfSections;
  out_info->entry_rva     = nt.OptionalHeader.AddressOfEntryPoint;
  out_info->file_size     = bytes.size();
  CopyToCBuffer(out_info->sha256_hex, sizeof(out_info->sha256_hex), hex);
  return BOOST_OK;
}

int32_t InvokeDllEntrySymbol(const std::string& dll_path, const std::string& symbol_name, int32_t* out_ret) {
  if (dll_path.empty() || symbol_name.empty() || !out_ret) { return BOOST_ERR_ARG; }
  const std::wstring wpath = Utf8ToWide(dll_path);
  HMODULE hm = LoadLibraryW(wpath.c_str());
  if (!hm) { return BOOST_ERR_IO; }

  using EntryFn = int32_t (*)();
  auto fn = reinterpret_cast<EntryFn>(GetProcAddress(hm, symbol_name.c_str()));
  if (!fn) {
    FreeLibrary(hm);
    return BOOST_ERR_FORMAT;
  }
  *out_ret = fn();
  FreeLibrary(hm);
  return BOOST_OK;
}

int32_t EmitBibFromSource(const std::string& raw_source, const std::string& out_path, const std::string& mod_name) {
  if (out_path.empty()) { return BOOST_ERR_ARG; }

  const std::string ir   = EmitIrFromSource(raw_source);
  const auto bytecode    = CompileIrToBytecode(ir);
  const auto stub        = BuildBcfmlzuStub(mod_name.empty() ? "boost" : mod_name);

  std::vector<uint8_t> body;
  body.reserve(bytecode.size() + stub.size() + ir.size());
  body.insert(body.end(), bytecode.begin(), bytecode.end());
  body.insert(body.end(), stub.begin(), stub.end());
  body.insert(body.end(), ir.begin(), ir.end());

  BibHeader hdr{};
  std::memcpy(hdr.magic, kBibMagic, sizeof(kBibMagic));
  hdr.version      = 2u;
  hdr.flags        = 0x01u;
  hdr.crc64        = ComputeCrc64(body.data(), body.size());
  hdr.payload_size = bytecode.size();
  hdr.machine_size = stub.size();
  hdr.meta_size    = ir.size();
  std::strncpy(hdr.name, mod_name.empty() ? "boost" : mod_name.c_str(), sizeof(hdr.name) - 1);

  if (!ComputeSha256(body.data(), body.size(), hdr.sha256)) { return BOOST_ERR_CRYPTO; }

  std::vector<uint8_t> file_bytes(sizeof(hdr) + body.size());
  std::memcpy(file_bytes.data(), &hdr, sizeof(hdr));
  std::memcpy(file_bytes.data() + sizeof(hdr), body.data(), body.size());
  return WriteFileBytes(out_path, file_bytes.data(), file_bytes.size()) ? BOOST_OK : BOOST_ERR_IO;
}

int32_t VerifyBibFile(const std::string& path, BoostBibInfo* out_info) {
  if (path.empty() || !out_info) { return BOOST_ERR_ARG; }
  std::memset(out_info, 0, sizeof(*out_info));

  std::vector<uint8_t> bytes;
  if (!ReadFileBytes(path, bytes)) { return BOOST_ERR_IO; }
  if (bytes.size() < sizeof(BibHeader)) { return BOOST_ERR_FORMAT; }

  BibHeader hdr{};
  std::memcpy(&hdr, bytes.data(), sizeof(hdr));
  if (std::memcmp(hdr.magic, kBibMagic, sizeof(kBibMagic)) != 0 || hdr.version != 2u) {
    return BOOST_ERR_FORMAT;
  }

  const size_t body_len = static_cast<size_t>(hdr.payload_size + hdr.machine_size + hdr.meta_size);
  if (bytes.size() != sizeof(BibHeader) + body_len) { return BOOST_ERR_FORMAT; }

  const uint8_t* body = bytes.data() + sizeof(BibHeader);
  const uint64_t actual_crc = ComputeCrc64(body, body_len);
  uint8_t actual_sha[32]{};
  if (!ComputeSha256(body, body_len, actual_sha)) { return BOOST_ERR_CRYPTO; }

  const bool ok = (actual_crc == hdr.crc64) && ConstantTimeEquals(actual_sha, hdr.sha256, 32);
  std::memcpy(out_info->magic, hdr.magic, sizeof(out_info->magic));
  out_info->version      = hdr.version;
  out_info->crc64        = hdr.crc64;
  out_info->payload_size = hdr.payload_size;
  out_info->machine_size = hdr.machine_size;
  std::memcpy(out_info->name, hdr.name, sizeof(out_info->name));
  CopyToCBuffer(out_info->sha256_hex, sizeof(out_info->sha256_hex), Sha256BytesToHex(hdr.sha256));
  out_info->verified = ok ? 1u : 0u;
  return ok ? BOOST_OK : BOOST_ERR_CHECKSUM;
}

int32_t RunBibFile(const std::string& path, std::string& out_text) {
  out_text.clear();
  BoostBibInfo info{};
  const int32_t vrc = VerifyBibFile(path, &info);
  if (vrc != BOOST_OK) { return vrc; }

  std::vector<uint8_t> bytes;
  if (!ReadFileBytes(path, bytes)) { return BOOST_ERR_IO; }

  const uint8_t* bc = bytes.data() + sizeof(BibHeader);
  const size_t bc_len = static_cast<size_t>(info.payload_size);
  size_t ip = 0;
  std::ostringstream oss;
  while (ip < bc_len) {
    const uint8_t op = bc[ip++];
    if (op == 0x00u || op == 0xFFu) { break; }
    if ((op == 0x01u || op == 0x09u) && ip + 2 <= bc_len) {
      const uint16_t slen = static_cast<uint16_t>(bc[ip] | (static_cast<uint16_t>(bc[ip + 1]) << 8));
      ip += 2;
      if (ip + slen > bc_len) { break; }
      oss.write(reinterpret_cast<const char*>(bc + ip), slen);
      oss << "\n";
      ip += slen;
    } else {
      break;
    }
  }
  out_text = oss.str();
  return BOOST_OK;
}

int32_t EmitMchbContainer(const std::string& out_path,
                          const std::string& mod_name,
                          const std::string& bib_path,
                          const std::string& dll_path,
                          const std::string& boost_path,
                          const std::string& settings_kv) {
  if (out_path.empty() || mod_name.empty()) { return BOOST_ERR_ARG; }

  const auto stub = BuildBcfmlzuStub(mod_name);
  std::ostringstream man;
  man << "format=B5MCHB01\nmodule=" << mod_name << "\nentry=b5_module_entry\nmode=CMD\nconfig=Release\n";

  uint32_t entry_count = 0;
  auto add_link = [&](const char* kind, const std::string& p) {
    if (p.empty()) { return; }
    std::vector<uint8_t> raw;
    std::string hex = "external";
    if (ReadFileBytes(p, raw)) { ComputeSha256Hex(raw.data(), raw.size(), hex); }
    man << "LINK " << kind << " \"" << p << "\" sha256=" << hex << "\n";
    ++entry_count;
  };
  add_link("BIB", bib_path);
  add_link("DLL", dll_path);
  add_link("BOOST", boost_path);

  uint32_t setting_count = 0;
  if (!settings_kv.empty()) {
    std::istringstream iss(settings_kv);
    std::string line;
    while (std::getline(iss, line)) {
      if (line.find('=') != std::string::npos) {
        man << "SET " << line << "\n";
        ++setting_count;
      }
    }
  }

  const std::string man_str = man.str();
  std::vector<uint8_t> body;
  body.reserve(stub.size() + man_str.size());
  body.insert(body.end(), stub.begin(), stub.end());
  body.insert(body.end(), man_str.begin(), man_str.end());

  MchbHeader hdr{};
  std::memcpy(hdr.magic, kMchbMagic, sizeof(kMchbMagic));
  hdr.version       = 1u;
  hdr.is_gui        = 0u;
  hdr.is_release    = 1u;
  hdr.entry_count   = entry_count;
  hdr.setting_count = setting_count;
  hdr.machine_size  = stub.size();
  hdr.manifest_size = man_str.size();
  hdr.crc64         = ComputeCrc64(body.data(), body.size());
  std::strncpy(hdr.name, mod_name.c_str(), sizeof(hdr.name) - 1);
  std::strncpy(hdr.entry_symbol, "b5_module_entry", sizeof(hdr.entry_symbol) - 1);
  if (!ComputeSha256(body.data(), body.size(), hdr.sha256)) { return BOOST_ERR_CRYPTO; }

  std::vector<uint8_t> file_bytes(sizeof(hdr) + body.size());
  std::memcpy(file_bytes.data(), &hdr, sizeof(hdr));
  std::memcpy(file_bytes.data() + sizeof(hdr), body.data(), body.size());
  return WriteFileBytes(out_path, file_bytes.data(), file_bytes.size()) ? BOOST_OK : BOOST_ERR_IO;
}

int32_t VerifyMchbFile(const std::string& path, BoostMchbInfo* out_info) {
  if (path.empty() || !out_info) { return BOOST_ERR_ARG; }
  std::memset(out_info, 0, sizeof(*out_info));

  std::vector<uint8_t> bytes;
  if (!ReadFileBytes(path, bytes)) { return BOOST_ERR_IO; }
  if (bytes.size() < sizeof(MchbHeader)) { return BOOST_ERR_FORMAT; }

  MchbHeader hdr{};
  std::memcpy(&hdr, bytes.data(), sizeof(hdr));
  if (std::memcmp(hdr.magic, kMchbMagic, sizeof(kMchbMagic)) != 0 || hdr.version != 1u) {
    return BOOST_ERR_FORMAT;
  }
  const size_t body_len = static_cast<size_t>(hdr.machine_size + hdr.manifest_size);
  if (bytes.size() != sizeof(MchbHeader) + body_len) { return BOOST_ERR_FORMAT; }

  const uint8_t* body = bytes.data() + sizeof(MchbHeader);
  const uint64_t actual_crc = ComputeCrc64(body, body_len);
  uint8_t actual_sha[32]{};
  if (!ComputeSha256(body, body_len, actual_sha)) { return BOOST_ERR_CRYPTO; }

  const bool ok = (actual_crc == hdr.crc64) && ConstantTimeEquals(actual_sha, hdr.sha256, 32);
  std::memcpy(out_info->magic, hdr.magic, sizeof(out_info->magic));
  out_info->version       = hdr.version;
  out_info->entry_count   = hdr.entry_count;
  out_info->setting_count = hdr.setting_count;
  out_info->crc64         = hdr.crc64;
  std::memcpy(out_info->name, hdr.name, sizeof(out_info->name));
  std::memcpy(out_info->entry_symbol, hdr.entry_symbol, sizeof(out_info->entry_symbol));
  CopyToCBuffer(out_info->sha256_hex, sizeof(out_info->sha256_hex), Sha256BytesToHex(hdr.sha256));
  out_info->verified = ok ? 1u : 0u;
  return ok ? BOOST_OK : BOOST_ERR_CHECKSUM;
}

int32_t EmitBoostUiBinary(const std::string& raw_source, const std::string& out_path) {
  if (out_path.empty()) { return BOOST_ERR_ARG; }
  const BsmSections bsm = SplitBsmSource(raw_source);
  const std::string& design = bsm.has_design ? bsm.design : raw_source;

  std::vector<BoostUiNodeDisk> nodes;
  std::string screen_name = "BoostScreen";
  uint32_t screen_w = 1280;
  uint32_t screen_h = 720;

  std::istringstream iss(design);
  std::string line;
  BoostUiNodeDisk current{};
  bool in_node = false;
  while (std::getline(iss, line)) {
    const std::string t = TrimStr(line);
    if (t.empty() || t.rfind("//", 0) == 0) { continue; }
    if (t.rfind("screen ", 0) == 0) {
      std::istringstream ls(t.substr(7));
      ls >> screen_name;
      continue;
    }
    if (t.rfind("panel ", 0) == 0 || t.rfind("button ", 0) == 0 || t.rfind("label ", 0) == 0 || t.rfind("input ", 0) == 0) {
      if (in_node) { nodes.push_back(current); }
      current = BoostUiNodeDisk{};
      std::istringstream ls(t);
      std::string kind, name;
      ls >> kind >> name;
      std::strncpy(current.kind, kind.c_str(), sizeof(current.kind) - 1);
      std::strncpy(current.name, name.c_str(), sizeof(current.name) - 1);
      in_node = true;
      continue;
    }
    if (t == "}" && in_node) {
      nodes.push_back(current);
      in_node = false;
      continue;
    }
    if (in_node && t.rfind("text:", 0) == 0) {
      std::string v = TrimStr(t.substr(5));
      if (v.size() >= 2 && v.front() == '"' && v.back() == '"') { v = v.substr(1, v.size() - 2); }
      std::strncpy(current.text, v.c_str(), sizeof(current.text) - 1);
    } else if (t.rfind("size:", 0) == 0) {
      int w = 0, h = 0;
      if (std::sscanf(t.c_str() + 5, "%dx%d", &w, &h) == 2) {
        if (in_node) { current.w = w; current.h = h; }
        else { screen_w = static_cast<uint32_t>(w); screen_h = static_cast<uint32_t>(h); }
      }
    }
  }
  if (in_node) { nodes.push_back(current); }

  const uint8_t* payload_ptr = reinterpret_cast<const uint8_t*>(nodes.data());
  const size_t payload_bytes = nodes.size() * sizeof(BoostUiNodeDisk);

  BoostUiHeader hdr{};
  std::memcpy(hdr.magic, kBoostUiMagic, sizeof(kBoostUiMagic));
  hdr.version    = 1u;
  hdr.node_count = static_cast<uint32_t>(nodes.size());
  hdr.screen_w   = screen_w;
  hdr.screen_h   = screen_h;
  std::strncpy(hdr.screen_name, screen_name.c_str(), sizeof(hdr.screen_name) - 1);
  hdr.crc64      = ComputeCrc64(payload_ptr, payload_bytes);
  if (!ComputeSha256(payload_ptr, payload_bytes, hdr.sha256)) { return BOOST_ERR_CRYPTO; }

  std::vector<uint8_t> out(sizeof(hdr) + payload_bytes);
  std::memcpy(out.data(), &hdr, sizeof(hdr));
  if (payload_bytes > 0) { std::memcpy(out.data() + sizeof(hdr), payload_ptr, payload_bytes); }
  return WriteFileBytes(out_path, out.data(), out.size()) ? BOOST_OK : BOOST_ERR_IO;
}

int32_t VerifyBoostUiFile(const std::string& path, BoostUiInfo* out_info) {
  if (path.empty() || !out_info) { return BOOST_ERR_ARG; }
  std::memset(out_info, 0, sizeof(*out_info));

  std::vector<uint8_t> bytes;
  if (!ReadFileBytes(path, bytes)) { return BOOST_ERR_IO; }
  if (bytes.size() < sizeof(BoostUiHeader)) { return BOOST_ERR_FORMAT; }

  BoostUiHeader hdr{};
  std::memcpy(&hdr, bytes.data(), sizeof(hdr));
  if (std::memcmp(hdr.magic, kBoostUiMagic, sizeof(kBoostUiMagic)) != 0 || hdr.version != 1u) {
    return BOOST_ERR_FORMAT;
  }

  const size_t expected_body = static_cast<size_t>(hdr.node_count) * sizeof(BoostUiNodeDisk);
  if (bytes.size() != sizeof(BoostUiHeader) + expected_body) { return BOOST_ERR_FORMAT; }

  const uint8_t* body = bytes.data() + sizeof(BoostUiHeader);
  const uint64_t actual_crc = ComputeCrc64(body, expected_body);
  uint8_t actual_sha[32]{};
  if (!ComputeSha256(body, expected_body, actual_sha)) { return BOOST_ERR_CRYPTO; }

  const bool ok = (actual_crc == hdr.crc64) && ConstantTimeEquals(actual_sha, hdr.sha256, 32);
  std::memcpy(out_info->magic, hdr.magic, sizeof(out_info->magic));
  out_info->version    = hdr.version;
  out_info->node_count = hdr.node_count;
  out_info->screen_w   = hdr.screen_w;
  out_info->screen_h   = hdr.screen_h;
  std::memcpy(out_info->screen_name, hdr.screen_name, sizeof(out_info->screen_name));
  CopyToCBuffer(out_info->sha256_hex, sizeof(out_info->sha256_hex), Sha256BytesToHex(hdr.sha256));
  out_info->verified = ok ? 1u : 0u;
  return ok ? BOOST_OK : BOOST_ERR_CHECKSUM;
}

} // namespace boost_core
