/**
 * @file    bwh_main.cpp
 * @module  Boost.WinHybrid.Runner (bwh.exe)
 * @purpose Boost Windows Hybrid ince çalıştırıcısı (`bwh.exe`):
 *          - `bwh.exe <boostcode.bib> [--self-test]` -> `boostmain_run_bib_file` ile
 *            `.bib` paketini doğrudan yürütür.
 *          - `bwh.exe <dosya.bst> [--self-test]` -> `exe.dll` (`boost_native_emit_bib`)
 *            ile geçici `.bib` paketi üretip (varsa aynı addaki `.bsd` dosyasını da
 *            ekleyerek) doğrudan çalıştırır ve çıkışta geçici dosyayı temizler.
 *          Bağımlılıklar: boost_main45.h, boost_native_pe.h, boost_framework.h, Win32 API.
 */

#ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
  #define NOMINMAX
#endif

#include "boost_framework.h"
#include "boost_main45.h"
#include "boost_native_pe.h"

#include <windows.h>
#include <shellapi.h>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace {

namespace fs = std::filesystem;

/**
 * @brief  UTF-16 geniş karakter dizesini UTF-8 `std::string` biçimine dönüştürür.
 */
std::string WideToUtf8(const wchar_t* wstr) {
    if (wstr == nullptr || wstr[0] == L'\0') {
        return {};
    }
    const int needed = WideCharToMultiByte(CP_UTF8, 0, wstr, -1, nullptr, 0, nullptr, nullptr);
    if (needed <= 1) {
        return {};
    }
    std::string out(static_cast<size_t>(needed - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wstr, -1, out.data(), needed, nullptr, nullptr);
    return out;
}

/**
 * @brief  UTF-8 metni UTF-16 `std::wstring` biçimine dönüştürür.
 */
std::wstring Utf8ToWide(const std::string& utf8) {
    if (utf8.empty()) {
        return {};
    }
    const int needed = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, nullptr, 0);
    if (needed <= 1) {
        return {};
    }
    std::wstring out(static_cast<size_t>(needed - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, out.data(), needed);
    return out;
}

/**
 * @brief  Dosya uzantısını küçük harfe çevirir (ör. ".BST" -> ".bst").
 */
std::string LowerExt(const fs::path& p) {
    std::string ext = WideToUtf8(p.extension().c_str());
    for (char& c : ext) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return ext;
}

/**
 * @brief  Bir metin dosyasını UTF-8 olarak belleğe okur.
 */
bool ReadTextFile(const fs::path& path, std::string& out_text) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs.is_open()) {
        return false;
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    out_text = oss.str();
    return true;
}

/**
 * @brief  Geçici `.bib` dosyasını kapsam çıkışında deterministik silen RAII koruyucusu.
 */
struct TempFileGuard {
    fs::path path;
    ~TempFileGuard() noexcept {
        if (!path.empty()) {
            std::error_code ec;
            fs::remove(path, ec);
        }
    }
};

} // namespace

int main() {
    boost_runtime_init_utf8();

    int argc_w = 0;
    LPWSTR* argv_w = CommandLineToArgvW(GetCommandLineW(), &argc_w);
    if (argv_w == nullptr) {
        std::fprintf(stderr, "bwh: Komut satiri argumanlari okunamadi.\n");
        return 1;
    }

    struct ArgvGuard {
        LPWSTR* ptr;
        ~ArgvGuard() noexcept {
            if (ptr != nullptr) {
                LocalFree(ptr);
            }
        }
    } argv_guard{argv_w};

    std::string target_utf8;
    int32_t     self_test_mode = 0;

    for (int i = 1; i < argc_w; ++i) {
        const std::string arg = WideToUtf8(argv_w[i]);
        if (arg == "--self-test") {
            self_test_mode = 1;
        } else if (arg == "--version" || arg == "-v") {
            std::printf("bwh.exe — %s\n", boostmain_version());
            return 0;
        } else if (target_utf8.empty()) {
            target_utf8 = arg;
        }
    }

    if (target_utf8.empty()) {
        std::fprintf(stderr, "Kullanim: bwh.exe <dosya.bib | dosya.bst> [--self-test]\n");
        return 1;
    }

    const fs::path target_path(Utf8ToWide(target_utf8));
    const std::string ext = LowerExt(target_path);

    // 1. Doğrudan `.bib` paketi çalıştırma yolu
    if (ext == ".bib") {
        const int32_t rc = boostmain_run_bib_file(target_utf8.c_str(), self_test_mode);
        if (rc != 0) {
            std::fprintf(stderr, "bwh: .bib yurutme hatasi (kod=%d): %s\n", rc, target_utf8.c_str());
        }
        return static_cast<int>(rc);
    }

    // 2. `.bst` kaynak dosyasını `exe.dll` ile geçici `.bib` paketine derleyip doğrudan yürütme
    if (ext == ".bst") {
        std::string bst_source;
        if (!ReadTextFile(target_path, bst_source)) {
            std::fprintf(stderr, "bwh: .bst dosyasi okunamadi: %s\n", target_utf8.c_str());
            return 2;
        }

        // Aynı dizinde aynı taban adlı `.bsd` dosyası varsa GUI olarak paketle
        std::string bsd_source;
        int32_t     is_gui = 0;
        fs::path    bsd_path = target_path;
        bsd_path.replace_extension(L".bsd");
        std::error_code ec;
        if (fs::exists(bsd_path, ec) && ReadTextFile(bsd_path, bsd_source) && !bsd_source.empty()) {
            is_gui = 1;
        }

        wchar_t temp_dir[MAX_PATH] = {};
        const DWORD tlen = GetTempPathW(MAX_PATH, temp_dir);
        fs::path temp_bib = (tlen > 0u && tlen < MAX_PATH) ? fs::path(temp_dir) : fs::temp_directory_path(ec);
        const std::wstring fname = L"boost_bwh_" + std::to_wstring(GetCurrentProcessId()) +
                                   L"_" + std::to_wstring(GetTickCount64()) + L".bib";
        temp_bib /= fname;
        TempFileGuard temp_guard{temp_bib};

        const std::string temp_bib_utf8 = WideToUtf8(temp_bib.c_str());
        char err_buf[512] = {};
        const int32_t emit_rc = boost_native_emit_bib(
            bst_source.c_str(),
            is_gui != 0 ? bsd_source.c_str() : nullptr,
            "",
            is_gui,
            temp_bib_utf8.c_str(),
            err_buf,
            sizeof(err_buf));
        if (emit_rc != 0) {
            std::fprintf(stderr, "bwh: .bib paketleme hatasi (kod=%d): %s\n", emit_rc, err_buf);
            return static_cast<int>(emit_rc);
        }

        const int32_t run_rc = boostmain_run_bib_file(temp_bib_utf8.c_str(), self_test_mode);
        if (run_rc != 0) {
            std::fprintf(stderr, "bwh: .bst yurutme hatasi (kod=%d): %s\n", run_rc, target_utf8.c_str());
        }
        return static_cast<int>(run_rc);
    }

    std::fprintf(stderr, "bwh: Desteklenmeyen dosya uzantisi (yalnizca .bib veya .bst): %s\n", target_utf8.c_str());
    return 1;
}
