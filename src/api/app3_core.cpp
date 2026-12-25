/**
 * @file    app3_core.cpp
 * @module  Boost.App3 (_app3.dll)
 * @purpose Uygulama 3. katman çalışma alanı başlatıcısıdır (`boost_app3_bootstrap`):
 *          proje klasörü varlık/izin doğrulamasını, varsayılan Boost proje yapısı
 *          kontrolünü (`src/`, `include/`, `tests/`, `boost.manifest`, kaynak uzantıları)
 *          ve çalışma zamanı ön koşul denetimlerini C-ABI sınırında yürütür.
 *          Bağımlılıklar: boost_shells.h, Win32 API (<windows.h>).
 */
#ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
  #define NOMINMAX
#endif

#include "boost_shells.h"

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace {

namespace fs = std::filesystem;

/**
 * @brief  App3 çalışma alanı başlatma sonucunda kaydedilen doğrulanmış proje özeti.
 * @note   Eşzamanlılık: `g_app3_mutex` altında korunur; çoklu izlekten güvenle güncellenir.
 */
struct App3WorkspaceState {
    bool initialized = false;
    uint64_t bootstrap_count = 0ull;
    fs::path workspace_root;
    bool has_src_dir = false;
    bool has_include_dir = false;
    bool has_tests_dir = false;
    bool has_manifest = false;
    bool has_cmake = false;
    size_t bst_count = 0u;
    size_t bsd_count = 0u;
    size_t bsa_count = 0u;
    size_t bscx_count = 0u;
};

std::mutex g_app3_mutex;
App3WorkspaceState g_app3_state;

/// @brief ASCII karakter dizisini uzantı/klasör karşılaştırması için küçük harfe çevirir.
std::string ToLowerAscii(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return text;
}

/// @brief UTF-8 metni `MB_ERR_INVALID_CHARS` ile katı doğrulayarak Windows UTF-16 biçimine çevirir.
bool Utf8ToWideStrict(std::string_view utf8, std::wstring& out_wide) {
    out_wide.clear();
    if (utf8.empty()) {
        return true;
    }
    if (utf8.size() > static_cast<size_t>(INT_MAX)) {
        return false;
    }
    const int needed = MultiByteToWideChar(
        CP_UTF8,
        MB_ERR_INVALID_CHARS,
        utf8.data(),
        static_cast<int>(utf8.size()),
        nullptr,
        0
    );
    if (needed <= 0) {
        return false;
    }
    out_wide.resize(static_cast<size_t>(needed));
    const int written = MultiByteToWideChar(
        CP_UTF8,
        MB_ERR_INVALID_CHARS,
        utf8.data(),
        static_cast<int>(utf8.size()),
        out_wide.data(),
        needed
    );
    return written == needed;
}

/// @brief Bir bellek bloğunun geçerli UTF-8 kodlamasında olup olmadığını Win32 üzerinden doğrular.
bool IsValidUtf8Buffer(std::string_view data) noexcept {
    if (data.empty()) {
        return true;
    }
    if (data.size() > static_cast<size_t>(INT_MAX)) {
        return false;
    }
    return MultiByteToWideChar(
        CP_UTF8,
        MB_ERR_INVALID_CHARS,
        data.data(),
        static_cast<int>(data.size()),
        nullptr,
        0
    ) > 0;
}

/// @brief Bu DLL/modül dosyasının bulunduğu çalışma dizininin erişilebilir olduğunu doğrular.
bool VerifyCurrentModulePath() {
    HMODULE mod = nullptr;
    const DWORD flags = GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                        GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT;
    if (!GetModuleHandleExW(flags, reinterpret_cast<LPCWSTR>(&VerifyCurrentModulePath), &mod)) {
        return false;
    }
    std::wstring buf(32768u, L'\0');
    const DWORD len = GetModuleFileNameW(mod, buf.data(), static_cast<DWORD>(buf.size()));
    return len > 0u && len < buf.size();
}

/// @brief Belirtilen klasördeki Boost kaynak uzantılarını (.bst/.bsd/.bsa/.bscx) sayar.
void TallyBoostFilesInDirectory(const fs::path& dir_path, App3WorkspaceState& state) {
    std::error_code ec;
    fs::directory_iterator it(dir_path, fs::directory_options::skip_permission_denied, ec);
    const fs::directory_iterator end;
    while (!ec && it != end) {
        if (it->is_regular_file(ec)) {
            const std::string ext = ToLowerAscii(it->path().extension().string());
            if (ext == ".bst") {
                ++state.bst_count;
            } else if (ext == ".bsd") {
                ++state.bsd_count;
            } else if (ext == ".bsa") {
                ++state.bsa_count;
            } else if (ext == ".bscx") {
                ++state.bscx_count;
            }
        }
        it.increment(ec);
    }
}

/// @brief Mevcut `boost.manifest` dosyasının okunabilir ve geçerli UTF-8 olduğunu doğrular.
bool VerifyManifestIntegrity(const fs::path& manifest_path) {
    std::error_code ec;
    if (!fs::is_regular_file(manifest_path, ec)) {
        return false;
    }
    const uint64_t fsize = fs::file_size(manifest_path, ec);
    if (ec || fsize > (4ull * 1024ull * 1024ull)) {
        return false;
    }
    std::ifstream ifs(manifest_path, std::ios::binary);
    if (!ifs.is_open()) {
        return false;
    }
    std::ostringstream ss;
    ss << ifs.rdbuf();
    if (ifs.bad()) {
        return false;
    }
    return IsValidUtf8Buffer(ss.str());
}

} // namespace

BOOST_EXTERN_C_BEGIN

int32_t boost_app3_bootstrap(const char* workspace_utf8) {
    try {
        std::error_code ec;
        fs::path target_root;

        // 1. Hedef çalışma alanı yolunun UTF-8 doğrulaması ve çözümlenmesi
        if (workspace_utf8 == nullptr || workspace_utf8[0] == '\0') {
            target_root = fs::current_path(ec);
            if (ec || target_root.empty()) {
                return -1;
            }
        } else {
            std::wstring wide_path;
            if (!Utf8ToWideStrict(std::string_view(workspace_utf8), wide_path)) {
                return -2;
            }
            target_root = fs::path(wide_path);
        }

        // 2. Proje klasörü varlık ve tür doğrulaması (normal dosya veya yok ise reddedilir)
        if (!fs::exists(target_root, ec)) {
            return -4;
        }
        if (!fs::is_directory(target_root, ec)) {
            return -3;
        }

        const fs::path canonical_root = fs::weakly_canonical(target_root, ec);
        if (ec) {
            return -5;
        }

        // 3. Klasör okunabilirlik kontrolü ve varsayılan Boost proje yapısı incelemesi
        fs::directory_iterator probe_it(canonical_root, ec);
        if (ec) {
            return -5;
        }

        App3WorkspaceState next_state{};
        next_state.workspace_root = canonical_root;

        const fs::directory_iterator end;
        while (!ec && probe_it != end) {
            const fs::path entry = probe_it->path();
            const std::string name_lower = ToLowerAscii(entry.filename().string());

            if (probe_it->is_directory(ec)) {
                if (name_lower == "src") {
                    next_state.has_src_dir = true;
                } else if (name_lower == "include") {
                    next_state.has_include_dir = true;
                } else if (name_lower == "tests") {
                    next_state.has_tests_dir = true;
                }
            } else if (probe_it->is_regular_file(ec)) {
                if (name_lower == "boost.manifest") {
                    next_state.has_manifest = true;
                } else if (name_lower == "cmakelists.txt") {
                    next_state.has_cmake = true;
                }
                const std::string ext = ToLowerAscii(entry.extension().string());
                if (ext == ".bst") {
                    ++next_state.bst_count;
                } else if (ext == ".bsd") {
                    ++next_state.bsd_count;
                } else if (ext == ".bsa") {
                    ++next_state.bsa_count;
                } else if (ext == ".bscx") {
                    ++next_state.bscx_count;
                }
            }
            probe_it.increment(ec);
        }

        // Alt proje dizinlerindeki Boost dosyaları sığ tarama ile (derin ağaca takılmadan) sayılır.
        if (next_state.has_src_dir) {
            TallyBoostFilesInDirectory(canonical_root / L"src", next_state);
        }
        if (next_state.has_tests_dir) {
            TallyBoostFilesInDirectory(canonical_root / L"tests", next_state);
        }

        // 4. Varsa boost.manifest bütünlük doğrulaması
        if (next_state.has_manifest && !VerifyManifestIntegrity(canonical_root / L"boost.manifest")) {
            return -6;
        }

        // 5. Çalışma zamanı ön koşulları: geçici derleme dizini ve modül konumu doğrulaması
        const fs::path temp_dir = fs::temp_directory_path(ec);
        if (ec || temp_dir.empty() || !fs::exists(temp_dir, ec) || !fs::is_directory(temp_dir, ec)) {
            return -7;
        }
        if (!VerifyCurrentModulePath()) {
            return -8;
        }

        // 6. Doğrulanan çalışma alanı durumunun süreç içi önbelleğe güvenli kaydı
        {
            std::lock_guard<std::mutex> lock(g_app3_mutex);
            next_state.initialized = true;
            next_state.bootstrap_count = g_app3_state.bootstrap_count + 1ull;
            g_app3_state = std::move(next_state);
        }

        return 0;
    } catch (...) {
        return -99;
    }
}

BOOST_EXTERN_C_END
