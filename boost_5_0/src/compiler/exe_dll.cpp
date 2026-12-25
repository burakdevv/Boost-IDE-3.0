/**
 * @file    exe_dll.cpp
 * @module  Compiler.PE64.EXE
 * @purpose Minimal fakat gecerli PE64 .exe basligi, x86_64 giris kodu (entry stub) ureticisi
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

B5_EXE_API int32_t b5_exe_emit_pe64(const char* out_path_utf8, uint32_t exit_code, uint32_t subsystem) {
  if (!out_path_utf8 || !*out_path_utf8) {
    return B5_ERR_INVALID_ARG;
  }
  constexpr uint32_t kFileAlign = 0x200;
  constexpr uint32_t kSectAlign = 0x1000;
  constexpr uint32_t kImageSize = 0x2000;
  constexpr uint32_t kTotalFile = 0x400; // 0x200 headers + 0x200 .text

  std::vector<uint8_t> pe(kTotalFile, 0);

  IMAGE_DOS_HEADER dos{};
  dos.e_magic  = IMAGE_DOS_SIGNATURE;
  dos.e_cblp   = 0x90;
  dos.e_cp     = 0x03;
  dos.e_cparhdr = 0x04;
  dos.e_maxalloc = 0xFFFF;
  dos.e_lfanew = 0x80;
  std::memcpy(pe.data(), &dos, sizeof(dos));

  IMAGE_NT_HEADERS64 nt{};
  nt.Signature                            = IMAGE_NT_SIGNATURE;
  nt.FileHeader.Machine                   = IMAGE_FILE_MACHINE_AMD64;
  nt.FileHeader.NumberOfSections          = 1;
  nt.FileHeader.SizeOfOptionalHeader      = sizeof(IMAGE_OPTIONAL_HEADER64);
  nt.FileHeader.Characteristics           = IMAGE_FILE_EXECUTABLE_IMAGE | IMAGE_FILE_LARGE_ADDRESS_AWARE;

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
  opt.DllCharacteristics          = IMAGE_DLLCHARACTERISTICS_DYNAMIC_BASE | IMAGE_DLLCHARACTERISTICS_NX_COMPAT |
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

  // Gercek x86_64 giris komutu: mov eax, exit_code; ret
  pe[kFileAlign + 0] = 0xB8;
  std::memcpy(pe.data() + kFileAlign + 1, &exit_code, 4);
  pe[kFileAlign + 5] = 0xC3;

  return write_file_bytes(out_path_utf8, pe) ? B5_OK : B5_ERR_IO;
}

B5_EXE_API int32_t b5_exe_verify_pe64(const char* path_utf8, B5Pe64Check* out_info) {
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
  return out_info->is_dll == 0u ? B5_OK : B5_ERR_FORMAT;
}

} // extern "C"
