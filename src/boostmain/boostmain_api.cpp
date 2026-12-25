/**
 * @file    boostmain_api.cpp
 * @module  Boost.Runtime.Main (boostmain.dll)
 * @purpose Üretilen yerel PE64 `.exe` stub'larının ve `bwh.exe` çalıştırıcısının
 *          doğrudan çağırdığı `boostmain_entry_exe`, `boostmain_run_bib_memory`,
 *          `boostmain_run_bib_file` ve `boostmain_version` C-ABI giriş noktalarını
 *          istisna kalkanı (`try/catch(...)`) ile dışa aktarır.
 *          Bağımlılıklar: boost_main45.h, vm_native_exec.hpp, Win32 API, C++20 STL.
 */

#ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
  #define NOMINMAX
#endif

#include "boost_main45.h"
#include "vm_native_exec.hpp"

#include <windows.h>

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

/// @brief boostmain.dll sürüm dizesi (süreç boyunca salt okunur).
constexpr const char* kBoostMainVersionStr = "BoostMain Native PE/BIB Runtime 4.5";

/// @brief Diskten tek seferde okunacak .bib dosyası üst sınırı (128 MB RAM güvenliği).
constexpr uintmax_t kMaxBibFileBytes = 128ull * 1024ull * 1024ull;

/**
 * @brief  Komut satırında `--self-test` parametresinin bulunup bulunmadığını denetler.
 * @return `--self-test` geçiyorsa 1, aksi halde 0.
 */
int32_t DetectSelfTestFromCommandLine() noexcept {
    const wchar_t* cmd = GetCommandLineW();
    if (cmd == nullptr) {
        return 0;
    }
    return (wcsstr(cmd, L"--self-test") != nullptr) ? 1 : 0;
}

/**
 * @brief  UTF-8 dosya yolunu Windows yerel UTF-16 `std::wstring` biçimine dönüştürür.
 * @note   Türkçe karakterli yollarda ANSI kod sayfası bozulmasını engellemek için
 *         `MultiByteToWideChar(CP_UTF8, ...)` kullanılır.
 */
bool Utf8ToWide(const char* utf8, std::wstring& out_wide) {
    out_wide.clear();
    if (utf8 == nullptr || utf8[0] == '\0') {
        return false;
    }
    const int needed = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8, -1, nullptr, 0);
    if (needed <= 1) {
        return false;
    }
    out_wide.resize(static_cast<size_t>(needed - 1));
    const int written = MultiByteToWideChar(
        CP_UTF8, MB_ERR_INVALID_CHARS, utf8, -1, out_wide.data(), needed);
    return written == needed;
}

} // namespace

// =============================================================================
// C-ABI Dışa Aktarılan Giriş Noktaları (boostmain.dll)
// =============================================================================

BOOST_EXTERN_C_BEGIN

int32_t boostmain_entry_exe(
    const uint8_t* bib_data,
    uint32_t       bib_size,
    uint32_t       flags) {
    try {
        int32_t self_test_mode = DetectSelfTestFromCommandLine();
        if ((flags & 1u) != 0u) {
            self_test_mode = 1;
        }
        return boostmain_run_bib_memory(bib_data, static_cast<size_t>(bib_size), self_test_mode);
    } catch (...) {
        return -99;
    }
}

int32_t boostmain_run_bib_memory(
    const uint8_t* bib_data,
    size_t         bib_size,
    int32_t        self_test_mode) {
    if (bib_data == nullptr || bib_size == 0u) {
        return -1;
    }
    try {
        return boost_vm::RunBibMemoryInternal(bib_data, bib_size, self_test_mode);
    } catch (...) {
        return -99;
    }
}

int32_t boostmain_run_bib_file(
    const char* bib_path_utf8,
    int32_t     self_test_mode) {
    if (bib_path_utf8 == nullptr || bib_path_utf8[0] == '\0') {
        return -1;
    }
    try {
        std::wstring wide_path;
        if (!Utf8ToWide(bib_path_utf8, wide_path)) {
            return -1;
        }

        std::error_code ec;
        const std::filesystem::path fs_path(wide_path);
        if (!std::filesystem::exists(fs_path, ec) || !std::filesystem::is_regular_file(fs_path, ec)) {
            return -3;
        }

        const uintmax_t file_size = std::filesystem::file_size(fs_path, ec);
        if (ec || file_size == 0u || file_size > kMaxBibFileBytes) {
            return -2;
        }

        std::ifstream ifs(fs_path, std::ios::binary);
        if (!ifs.is_open()) {
            return -3;
        }

        std::vector<uint8_t> buffer(static_cast<size_t>(file_size));
        ifs.read(reinterpret_cast<char*>(buffer.data()), static_cast<std::streamsize>(buffer.size()));
        if (!ifs.good() && !ifs.eof()) {
            return -3;
        }

        return boost_vm::RunBibMemoryInternal(buffer.data(), buffer.size(), self_test_mode);
    } catch (...) {
        return -99;
    }
}

const char* boostmain_version(void) {
    return kBoostMainVersionStr;
}

BOOST_EXTERN_C_END
