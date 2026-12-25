/**
 * @file    dll_dll.cpp
 * @module  Compiler.PE64.DLL
 * @purpose Minimal fakat gecerli PE64 .dll basligi, export dizini (.edata) ureticisi
 *          ve boostsecurity.dll uzerinden dogrulayicisi saglar.
 */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "b5_api.h"

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace {

std::wstring utf8_to_wide(const char* s) {
  if (!s || !*s) { return {}; }
  const int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
  if (n <= 1) { return {}; }
  std::wstring w(static_cast<size_t>(n - 1), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s, -1, w.data(), n);
  return w;
}

bool write_file_bytes(const char* path_utf8, const std::vector<uint8_t>& buf) {
  HANDLE fh = CreateFileW(utf8_to_wide(path_utf8).c_str(), GENERIC_WRITE, 0, nullptr,
                          CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (fh == INVALID_HANDLE_VALUE) { return false; }
  DWORD wr = 0;
  const BOOL ok = WriteFile(fh, buf.data(), static_cast<DWORD>(buf.size()), &wr, nullptr);
  CloseHandle(fh);
  return ok && wr == buf.size();
}

bool read_file_bytes(const char* path_utf8, std::vector<uint8_t>& buf) {
  HANDLE fh = CreateFileW(utf8_to_wide(path_utf8).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                          OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (fh == INVALID_HANDLE_VALUE) { return false; }
  LARGE_INTEGER sz{};
  if (!GetFileSizeEx(fh, &sz) || sz.QuadPart <= 0 || sz.QuadPart > 128ll * 1024ll * 1024ll) {
    CloseHandle(fh);
    return false;
  }
  buf.resize(static_cast<size_t>(sz.QuadPart));
  DWORD rd = 0;
  const BOOL ok = ReadFile(fh, buf.data(), static_cast<DWORD>(buf.size()), &rd, nullptr);
  CloseHandle(fh);
  return ok && rd == buf.size();
}

} // namespace

extern "C" {

B5_DLL_API int32_t b5_dll_emit_pe64(const char* out_path_utf8, const char* internal_name, const char* export_symbol) {
  if (!out_path_utf8 || !*out_path_utf8) {
    return B5_ERR_INVALID_ARG;
  }
  const std::string dll_name = (internal_name && *internal_name) ? internal_name : "boost_mod.dll";
  const std::string sym_name = (export_symbol && *export_symbol) ? export_symbol : "b5_entry";

  constexpr uint32_t kFileAlign = 0x200;
  constexpr uint32_t kSectAlign = 0x1000;
  constexpr uint32_t kTextRva   = 0x1000;
  constexpr uint32_t kEdataRva  = 0x2000;
  constexpr uint32_t kTextOff   = 0x200;
  constexpr uint32_t kEdataOff  = 0x400;
  constexpr uint32_t kTotalFile = 0x600;

  std::vector<uint8_t> pe(kTotalFile, 0);

  IMAGE_DOS_HEADER dos{};
  dos.e_magic   = IMAGE_DOS_SIGNATURE;
  dos.e_cblp    = 0x90;
  dos.e_cp      = 0x03;
  dos.e_cparhdr = 0x04;
  dos.e_maxalloc = 0xFFFF;
  dos.e_lfanew  = 0x80;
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
  opt.Subsystem                   = IMAGE_SUBSYSTEM_WINDOWS_GUI;
  opt.DllCharacteristics          = IMAGE_DLLCHARACTERISTICS_DYNAMIC_BASE | IMAGE_DLLCHARACTERISTICS_NX_COMPAT |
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

  // DllMain: mov eax, 1; ret
  pe[kTextOff + 0] = 0xB8;
  pe[kTextOff + 1] = 0x01;
  pe[kTextOff + 5] = 0xC3;
  // Export edilen fonksiyon: mov eax, 42; ret
  pe[kTextOff + 16] = 0xB8;
  pe[kTextOff + 17] = 42;
  pe[kTextOff + 21] = 0xC3;

  // Gercek IMAGE_EXPORT_DIRECTORY yerlesimi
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

  return write_file_bytes(out_path_utf8, pe) ? B5_OK : B5_ERR_IO;
}

B5_DLL_API int32_t b5_dll_verify_pe64(const char* path_utf8, B5Pe64Check* out_info) {
  if (!path_utf8 || !out_info) {
    return B5_ERR_INVALID_ARG;
  }
  std::vector<uint8_t> pe;
  if (!read_file_bytes(path_utf8, pe)) {
    return B5_ERR_IO;
  }
  const int32_t rc = b5_sec_validate_pe64(pe.data(), pe.size(), out_info);
  if (rc != B5_OK) {
    return rc;
  }
  return out_info->is_dll == 1u ? B5_OK : B5_ERR_FORMAT;
}

} // extern "C"
