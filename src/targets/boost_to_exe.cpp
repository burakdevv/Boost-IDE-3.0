/**
 * @file    boost_to_exe.cpp
 * @module  Boost.Packaging (Boost-To-EXE.dll)
 * @purpose Transpiler tarafından üretilen C++20 kaynak kodunu yerel MSVC (`cl.exe`) veya
 *          geri dönüş `clang++.exe` araç zinciriyle bağımsız Windows `.exe` ikilisine derler.
 *          Dinamik CRT tutarlılığı (`/MD` / `/MDd`), alt sistem bayrakları (`/SUBSYSTEM:CONSOLE`
 *          ve `/SUBSYSTEM:WINDOWS`), otomatik `vcvarsall.bat x64` keşfi, RAII geçici dosya/handle
 *          yönetimi ve derleme sonrası çalışma zamanı DLL kopyalamasını deterministik uygular.
 *          Bağımlılıklar: boost_bcfmlzu.h, boost_utf.h, Win32 API (`CreateProcessW`).
 */
#ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
  #define NOMINMAX
#endif

#include "boost_bcfmlzu.h"
#include "boost_utf.h"

#include <windows.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace {

namespace fs = std::filesystem;

/// @brief Eşzamanlı derleme çağrılarında geçici dosya adlarının çakışmasını önleyen atomik sayaç.
std::atomic<uint64_t> g_temp_unit_counter{0ull};

/**
 * @brief  Windows `HANDLE` kaynaklarını kapsam çıkışında deterministik kapatan RAII sarmalayıcı.
 * @note   Sahiplik: Tekil sahiplik; kopyalanamaz. İstisna veya erken dönüşte handle sızıntısını önler.
 */
class ScopedHandle {
public:
    explicit ScopedHandle(HANDLE handle = nullptr) noexcept : m_handle(handle) {}
    ~ScopedHandle() noexcept { Reset(); }

    ScopedHandle(const ScopedHandle&) = delete;
    ScopedHandle& operator=(const ScopedHandle&) = delete;

    HANDLE Get() const noexcept { return m_handle; }

    HANDLE* Put() noexcept {
        Reset();
        return &m_handle;
    }

    void Reset(HANDLE new_handle = nullptr) noexcept {
        if (m_handle != nullptr && m_handle != INVALID_HANDLE_VALUE) {
            CloseHandle(m_handle);
        }
        m_handle = new_handle;
    }

private:
    HANDLE m_handle;
};

/**
 * @brief  Derleme sırasında üretilen geçici `.cpp` ve `.obj` dosyalarını kapsam sonunda otomatik siler.
 * @note   Sahiplik: Dosya yolunun yaşam döngüsünü yönetir; hata yollarında bile disk artığı bırakmaz.
 */
class ScopedTempFile {
public:
    explicit ScopedTempFile(fs::path path) noexcept : m_path(std::move(path)) {}
    ~ScopedTempFile() noexcept {
        if (!m_path.empty()) {
            std::error_code ec;
            fs::remove(m_path, ec);
        }
    }

    ScopedTempFile(const ScopedTempFile&) = delete;
    ScopedTempFile& operator=(const ScopedTempFile&) = delete;

    const fs::path& Path() const noexcept { return m_path; }

private:
    fs::path m_path;
};

/// @brief Çıkış tamponuna taşma olmadan ve null-sonlandırmalı UTF-8 metin yazar.
void WriteBufferSafe(char* dst, size_t dst_size, std::string_view text) noexcept {
    if (dst == nullptr || dst_size == 0u) {
        return;
    }
    const size_t copy_len = (text.size() < dst_size - 1u) ? text.size() : (dst_size - 1u);
    if (copy_len > 0u) {
        std::memcpy(dst, text.data(), copy_len);
    }
    dst[copy_len] = '\0';
}

/// @brief UTF.dll kullanarak UTF-8 metni Windows UTF-16 `std::wstring` biçimine çevirir.
bool Utf8ToWide(std::string_view utf8, std::wstring& out_wide) {
    out_wide.clear();
    size_t required = 0u;
    if (boost_utf8_to_utf16(utf8.data(), utf8.size(), nullptr, 0u, &required) != BOOST_UTF_OK) {
        return false;
    }
    std::vector<uint16_t> buf(required + 1u, 0u);
    if (boost_utf8_to_utf16(utf8.data(), utf8.size(), buf.data(), buf.size(), &required) != BOOST_UTF_OK) {
        return false;
    }
    out_wide.assign(reinterpret_cast<const wchar_t*>(buf.data()), required);
    return true;
}

/// @brief UTF.dll kullanarak Windows UTF-16 metni UTF-8 `std::string` biçimine çevirir.
bool WideToUtf8(std::wstring_view wide, std::string& out_utf8) {
    out_utf8.clear();
    const auto* u16 = reinterpret_cast<const uint16_t*>(wide.data());
    size_t required = 0u;
    if (boost_utf16_to_utf8(u16, wide.size(), nullptr, 0u, &required) != BOOST_UTF_OK) {
        return false;
    }
    std::string buf(required + 1u, '\0');
    if (boost_utf16_to_utf8(u16, wide.size(), buf.data(), buf.size(), &required) != BOOST_UTF_OK) {
        return false;
    }
    buf.resize(required);
    out_utf8 = std::move(buf);
    return true;
}

/**
 * @brief  Çift tırnak içine girecek yolun sonundaki ters eğik çizgiyi (`\`) kaldırır.
 * @note   Windows CommandLineToArgvW ayrıştırıcısı `\"` dizisini kaçış karakteri sanıp
 *         komut satırı argümanlarını bozduğu için sondaki `\` temizlenir (sürücü kökü hariç).
 */
std::string SanitizeQuotedPath(std::string path) {
    while (path.size() > 3u && (path.back() == '\\' || path.back() == '/')) {
        path.pop_back();
    }
    return path;
}

/// @brief Bu DLL/EXE modülünün bulunduğu dizini `GetModuleHandleExW` ile çözümler.
bool GetCurrentModuleDirectory(fs::path& out_dir) {
    HMODULE mod = nullptr;
    const DWORD flags = GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                        GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT;
    if (!GetModuleHandleExW(flags, reinterpret_cast<LPCWSTR>(&GetCurrentModuleDirectory), &mod)) {
        return false;
    }
    std::wstring buf(32768u, L'\0');
    const DWORD len = GetModuleFileNameW(mod, buf.data(), static_cast<DWORD>(buf.size()));
    if (len == 0u || len >= buf.size()) {
        return false;
    }
    buf.resize(len);
    out_dir = fs::path(buf).parent_path();
    return true;
}

/// @brief Belirtilen ortam değişkeninin dolu olup olmadığını denetler.
bool HasEnvVar(const wchar_t* name) noexcept {
    const DWORD len = GetEnvironmentVariableW(name, nullptr, 0u);
    return len > 1u;
}

/// @brief Verilen yürütülebilirin `PATH` üzerinde bulunduğunu `SearchPathW` ile doğrular.
bool ExistsInPath(const wchar_t* exe_name) noexcept {
    return SearchPathW(nullptr, exe_name, nullptr, 0u, nullptr, nullptr) > 0u;
}

/**
 * @brief  `CreateProcessW` ile alt süreci çalıştırır, birleşik stdout+stderr çıktısını yakalar.
 * @param  command_line  Tam UTF-16 komut satırı.
 * @param  out_exit_code Alt sürecin dönüş kodu.
 * @param  out_output    Yakalanan standart çıktı ve hata akışı metni.
 * @param  out_error     Süreç başlatma/okuma başarısız olursa hata açıklaması.
 */
bool RunProcessAndCapture(
    const std::wstring& command_line,
    DWORD& out_exit_code,
    std::string& out_output,
    std::string& out_error
) {
    out_exit_code = 1u;
    out_output.clear();

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    sa.lpSecurityDescriptor = nullptr;

    ScopedHandle read_pipe;
    ScopedHandle write_pipe;
    if (!CreatePipe(read_pipe.Put(), write_pipe.Put(), &sa, 0u)) {
        out_error = "Alt süreç çıktı borusu (CreatePipe) oluşturulamadı.";
        return false;
    }

    // Okuma ucu alt sürece miras verilmez; aksi durumda alt süreç bitse bile EOF gelmez.
    SetHandleInformation(read_pipe.Get(), HANDLE_FLAG_INHERIT, 0u);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = write_pipe.Get();
    si.hStdError = write_pipe.Get();
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);

    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> mutable_cmd(command_line.begin(), command_line.end());
    mutable_cmd.push_back(L'\0');

    const BOOL ok = CreateProcessW(
        nullptr,
        mutable_cmd.data(),
        nullptr,
        nullptr,
        TRUE,
        CREATE_NO_WINDOW,
        nullptr,
        nullptr,
        &si,
        &pi
    );

    // Yazma ucu ana süreçte derhal kapatılmalı ki borudan okuma döngüsü temiz sonlansın.
    write_pipe.Reset();

    if (!ok) {
        std::ostringstream oss;
        oss << "CreateProcessW başlatılamadı (Win32 hata kodu: " << GetLastError() << ").";
        out_error = oss.str();
        return false;
    }

    ScopedHandle proc_handle(pi.hProcess);
    ScopedHandle thread_handle(pi.hThread);

    std::array<char, 4096u> chunk{};
    DWORD bytes_read = 0u;
    while (ReadFile(read_pipe.Get(), chunk.data(), static_cast<DWORD>(chunk.size()), &bytes_read, nullptr) &&
           bytes_read > 0u) {
        out_output.append(chunk.data(), static_cast<size_t>(bytes_read));
    }

    WaitForSingleObject(proc_handle.Get(), INFINITE);
    if (!GetExitCodeProcess(proc_handle.Get(), &out_exit_code)) {
        out_error = "Alt süreç çıkış kodu (GetExitCodeProcess) okunamadı.";
        return false;
    }
    return true;
}

/// @brief Standart Visual Studio yollarında ve `vswhere.exe` üzerinden `vcvarsall.bat` konumunu bulur.
bool LocateVcVarsAll(fs::path& out_vcvars) {
    const std::array<const wchar_t*, 8u> known_candidates = {
        L"C:\\Program Files (x86)\\Microsoft Visual Studio\\2022\\BuildTools\\VC\\Auxiliary\\Build\\vcvarsall.bat",
        L"C:\\Program Files\\Microsoft Visual Studio\\2022\\Community\\VC\\Auxiliary\\Build\\vcvarsall.bat",
        L"C:\\Program Files\\Microsoft Visual Studio\\2022\\Professional\\VC\\Auxiliary\\Build\\vcvarsall.bat",
        L"C:\\Program Files\\Microsoft Visual Studio\\2022\\Enterprise\\VC\\Auxiliary\\Build\\vcvarsall.bat",
        L"C:\\Program Files\\Microsoft Visual Studio\\2022\\BuildTools\\VC\\Auxiliary\\Build\\vcvarsall.bat",
        L"C:\\Program Files (x86)\\Microsoft Visual Studio\\2019\\BuildTools\\VC\\Auxiliary\\Build\\vcvarsall.bat",
        L"C:\\Program Files (x86)\\Microsoft Visual Studio\\2019\\Community\\VC\\Auxiliary\\Build\\vcvarsall.bat",
        L"C:\\Program Files (x86)\\Microsoft Visual Studio\\2019\\Professional\\VC\\Auxiliary\\Build\\vcvarsall.bat"
    };

    for (const wchar_t* cand : known_candidates) {
        std::error_code ec;
        if (fs::exists(cand, ec)) {
            out_vcvars = fs::path(cand);
            return true;
        }
    }

    // Özel kurulum dizinleri için Visual Studio Installer `vswhere.exe` sorgusu denenir.
    const fs::path vswhere = L"C:\\Program Files (x86)\\Microsoft Visual Studio\\Installer\\vswhere.exe";
    std::error_code ec;
    if (fs::exists(vswhere, ec)) {
        const std::wstring query =
            L"\"" + vswhere.wstring() +
            L"\" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath";
        DWORD exit_code = 1u;
        std::string output;
        std::string err;
        if (RunProcessAndCapture(query, exit_code, output, err) && exit_code == 0u) {
            while (!output.empty() && (output.back() == '\r' || output.back() == '\n' || output.back() == ' ')) {
                output.pop_back();
            }
            std::wstring install_wide;
            if (!output.empty() && Utf8ToWide(output, install_wide)) {
                const fs::path detected = fs::path(install_wide) / L"VC" / L"Auxiliary" / L"Build" / L"vcvarsall.bat";
                if (fs::exists(detected, ec)) {
                    out_vcvars = detected;
                    return true;
                }
            }
        }
    }
    return false;
}

/**
 * @brief  Hedef `.exe` dizini kaynak kütüphane dizininden farklıysa gereken Boost çalışma zamanı
 *         DLL'lerini otomatik kopyalar; böylece üretilen `.exe` çift tıklandığında eksik DLL hatası vermez.
 * @param  source_lib_dir   Derlenmiş Boost `.dll` dosyalarının bulunduğu kaynak dizin.
 * @param  target_exe_dir   Üretilen `.exe` dosyasının bulunduğu hedef dizin.
 * @param  is_gui_subsystem true ise GUI + grafik + Windows OS köprü DLL'leri de kopyalanır.
 */
void CopyRuntimeDllsToTargetDir(
    const fs::path& source_lib_dir,
    const fs::path& target_exe_dir,
    bool is_gui_subsystem
) {
    std::error_code ec;
    const fs::path canon_src = fs::weakly_canonical(source_lib_dir, ec);
    const fs::path canon_dst = fs::weakly_canonical(target_exe_dir, ec);
    if (!ec && canon_src == canon_dst) {
        return;
    }

    const std::array<const char*, 5u> core_dlls = {
        "_frameworkboost.dll",
        "boost_stdlib.dll",
        "boost_c_core.dll",
        "UTF.dll",
        "_mym.dll"
    };
    for (const char* dll_name : core_dlls) {
        const fs::path src = source_lib_dir / dll_name;
        const fs::path dst = target_exe_dir / dll_name;
        if (fs::exists(src, ec)) {
            fs::copy_file(src, dst, fs::copy_options::overwrite_existing, ec);
        }
    }

    if (is_gui_subsystem) {
        // GUI alt sistemi: pencere, DPI, DWM, shader ve D3D11/CPU grafik çalışma zamanı DLL'leri.
        const std::array<const char*, 5u> gui_dlls = {
            "WindowsBoost.dll",
            "LowWindows10.dll",
            "LowWindows11.dll",
            "shader.dll",
            "_d3dcompiler-gpu-cpu-boost-native32.dll"
        };
        for (const char* dll_name : gui_dlls) {
            const fs::path src = source_lib_dir / dll_name;
            const fs::path dst = target_exe_dir / dll_name;
            if (fs::exists(src, ec)) {
                fs::copy_file(src, dst, fs::copy_options::overwrite_existing, ec);
            }
        }
    }
}

/// @brief `include_dir` verilmediyse modül dizini etrafında `boost_framework.h` içeren klasörü arar.
bool ResolveIncludeDir(const char* include_dir_arg, fs::path& out_include) {
    std::error_code ec;
    if (include_dir_arg != nullptr && include_dir_arg[0] != '\0') {
        std::wstring wide;
        if (!Utf8ToWide(include_dir_arg, wide)) {
            return false;
        }
        out_include = fs::weakly_canonical(fs::path(wide), ec);
        return !ec && fs::exists(out_include, ec);
    }

    fs::path mod_dir;
    if (!GetCurrentModuleDirectory(mod_dir)) {
        return false;
    }
    const std::array<fs::path, 4u> candidates = {
        mod_dir / "include",
        mod_dir.parent_path() / "include",
        mod_dir.parent_path().parent_path() / "include",
        fs::current_path(ec) / "include"
    };
    for (const auto& dir : candidates) {
        if (fs::exists(dir / "boost_framework.h", ec)) {
            out_include = fs::weakly_canonical(dir, ec);
            return true;
        }
    }
    return false;
}

/// @brief `lib_dir` verilmediyse aktif modülün bulunduğu dizini bağlama klasörü olarak kullanır.
bool ResolveLibDir(const char* lib_dir_arg, fs::path& out_lib) {
    std::error_code ec;
    if (lib_dir_arg != nullptr && lib_dir_arg[0] != '\0') {
        std::wstring wide;
        if (!Utf8ToWide(lib_dir_arg, wide)) {
            return false;
        }
        out_lib = fs::weakly_canonical(fs::path(wide), ec);
        return !ec && fs::exists(out_lib, ec);
    }
    return GetCurrentModuleDirectory(out_lib);
}

/**
 * @brief  Derlenen her .exe dosyasına resmi Boost logosunu (IDI_BOOST_LOGO = 101)
 *         gömmek için önceden derlenmiş `boost_app.res` veya kaynak `resources\boost_app.rc`
 *         dosyasını deterministik sırayla çözümler.
 * @param  resolved_include Çözümlenmiş Boost include dizini.
 * @param  resolved_lib     Çözümlenmiş Boost kütüphane (.lib) dizini.
 * @param  out_res_path     Önceden derlenmiş .res dosyası bulunduysa yolu.
 * @param  out_rc_path      .res yoksa kaynak .rc dosyasının yolu.
 * @return .res veya .rc kaynaklarından en az biri bulunduysa true.
 */
bool ResolveAppIconResource(
    const fs::path& resolved_include,
    const fs::path& resolved_lib,
    fs::path& out_res_path,
    fs::path& out_rc_path
) {
    out_res_path.clear();
    out_rc_path.clear();

    std::error_code ec;
    fs::path mod_dir;
    (void)GetCurrentModuleDirectory(mod_dir);
    const fs::path cwd = fs::current_path(ec);

    // 1. Öncelik: Önceden derlenmiş boost_app.res varsa rc.exe çağrısına gerek kalmadan bağla.
    const std::array<fs::path, 6u> res_candidates = {
        resolved_lib / "boost_app.res",
        resolved_lib / "resources" / "boost_app.res",
        resolved_include.parent_path() / "resources" / "boost_app.res",
        mod_dir / "boost_app.res",
        mod_dir / "resources" / "boost_app.res",
        cwd / "resources" / "boost_app.res"
    };
    for (const auto& cand : res_candidates) {
        if (!cand.empty() && fs::exists(cand, ec)) {
            out_res_path = fs::weakly_canonical(cand, ec);
            if (!ec) {
                return true;
            }
        }
    }

    // 2. Öncelik: resources\boost_app.rc kaynak dosyasını bul (boost_logo.ico ile birlikte).
    const std::array<fs::path, 7u> rc_candidates = {
        resolved_include.parent_path() / "resources" / "boost_app.rc",
        resolved_lib / "resources" / "boost_app.rc",
        resolved_lib.parent_path() / "resources" / "boost_app.rc",
        resolved_lib.parent_path().parent_path() / "resources" / "boost_app.rc",
        mod_dir / "resources" / "boost_app.rc",
        mod_dir.parent_path() / "resources" / "boost_app.rc",
        cwd / "resources" / "boost_app.rc"
    };
    for (const auto& cand : rc_candidates) {
        if (!cand.empty() && fs::exists(cand, ec)) {
            out_rc_path = fs::weakly_canonical(cand, ec);
            if (!ec) {
                return true;
            }
        }
    }

    return false;
}

} // namespace

/* ============================================================================
 * C-ABI Dışa Aktarılan EXE Paketleyici Fonksiyonu
 * ============================================================================ */

BOOST_EXTERN_C_BEGIN

int32_t boost_to_exe_build(
    const char* cpp_source,
    const char* output_exe_path,
    const char* include_dir,
    const char* lib_dir,
    int32_t is_gui_subsystem,
    int32_t is_debug_crt,
    char* out_log,
    size_t log_size,
    char* err_buf,
    size_t err_size
) {
    if (out_log != nullptr && log_size > 0u) {
        out_log[0] = '\0';
    }
    if (err_buf != nullptr && err_size > 0u) {
        err_buf[0] = '\0';
    }

    if (cpp_source == nullptr || cpp_source[0] == '\0' ||
        output_exe_path == nullptr || output_exe_path[0] == '\0') {
        WriteBufferSafe(err_buf, err_size, "Geçersiz argüman: cpp_source ve output_exe_path boş olamaz.");
        return -1;
    }

    try {
        const size_t source_len = std::strlen(cpp_source);
        if (boost_utf8_validate(cpp_source, source_len) == 0) {
            WriteBufferSafe(err_buf, err_size, "C++20 kaynak metni geçerli UTF-8 kodlamasında değil.");
            return -2;
        }

        fs::path resolved_include;
        if (!ResolveIncludeDir(include_dir, resolved_include)) {
            WriteBufferSafe(err_buf, err_size, "Boost include dizini bulunamadı veya geçersiz.");
            return -3;
        }

        fs::path resolved_lib;
        if (!ResolveLibDir(lib_dir, resolved_lib)) {
            WriteBufferSafe(err_buf, err_size, "Boost kütüphane (.lib) dizini bulunamadı veya geçersiz.");
            return -3;
        }

        std::error_code ec;
        if (!fs::exists(resolved_lib / "_frameworkboost.lib", ec)) {
            WriteBufferSafe(err_buf, err_size, "Kütüphane dizininde _frameworkboost.lib bulunamadı.");
            return -4;
        }

        const bool gui_mode = (is_gui_subsystem != 0);
        if (gui_mode && !fs::exists(resolved_lib / "WindowsBoost.lib", ec)) {
            WriteBufferSafe(err_buf, err_size, "GUI alt sistemi için WindowsBoost.lib bulunamadı.");
            return -4;
        }

        std::wstring out_exe_wide;
        if (!Utf8ToWide(output_exe_path, out_exe_wide)) {
            WriteBufferSafe(err_buf, err_size, "output_exe_path geçerli UTF-8 kodlamasında değil.");
            return -2;
        }
        const fs::path out_exe_fs = fs::absolute(fs::path(out_exe_wide), ec);
        if (out_exe_fs.has_parent_path()) {
            fs::create_directories(out_exe_fs.parent_path(), ec);
            if (ec) {
                WriteBufferSafe(err_buf, err_size, "Hedef .exe dizini oluşturulamadı: " + ec.message());
                return -5;
            }
        }

        // Geçici .cpp, .obj ve (gerekirse) .res dosyaları benzersiz PID+sayaç ekiyle TEMP dizininde yönetilir.
        const fs::path temp_dir = fs::temp_directory_path(ec);
        const uint64_t seq = g_temp_unit_counter.fetch_add(1ull, std::memory_order_relaxed) + 1ull;
        const std::string stamp = std::to_string(GetCurrentProcessId()) + "_" + std::to_string(seq);
        ScopedTempFile temp_cpp(temp_dir / ("boost_exe_unit_" + stamp + ".cpp"));
        ScopedTempFile temp_obj(temp_dir / ("boost_exe_unit_" + stamp + ".obj"));
        ScopedTempFile temp_res(temp_dir / ("boost_exe_res_" + stamp + ".res"));

        // Resmi Boost uygulama ikonu (resources\boost_app.rc veya boost_app.res) tespiti.
        fs::path prebuilt_res_fs;
        fs::path rc_source_fs;
        const bool has_icon_resource =
            ResolveAppIconResource(resolved_include, resolved_lib, prebuilt_res_fs, rc_source_fs);

        {
            std::ofstream ofs(temp_cpp.Path(), std::ios::binary | std::ios::trunc);
            if (!ofs.is_open()) {
                WriteBufferSafe(err_buf, err_size, "Geçici C++20 kaynak dosyası oluşturulamadı.");
                return -6;
            }
            ofs.write(cpp_source, static_cast<std::streamsize>(source_len));
            ofs.flush();
            if (!ofs.good()) {
                WriteBufferSafe(err_buf, err_size, "Geçici C++20 kaynak dosyasına yazılamadı.");
                return -6;
            }
        }

        std::string include_utf8;
        std::string libdir_utf8;
        std::string cpp_utf8;
        std::string obj_utf8;
        std::string exe_utf8;
        if (!WideToUtf8(resolved_include.wstring(), include_utf8) ||
            !WideToUtf8(resolved_lib.wstring(), libdir_utf8) ||
            !WideToUtf8(temp_cpp.Path().wstring(), cpp_utf8) ||
            !WideToUtf8(temp_obj.Path().wstring(), obj_utf8) ||
            !WideToUtf8(out_exe_fs.wstring(), exe_utf8)) {
            WriteBufferSafe(err_buf, err_size, "Derleme yolları UTF.dll üzerinden UTF-8'e çevrilemedi.");
            return -7;
        }

        include_utf8 = SanitizeQuotedPath(std::move(include_utf8));
        libdir_utf8 = SanitizeQuotedPath(std::move(libdir_utf8));
        cpp_utf8 = SanitizeQuotedPath(std::move(cpp_utf8));
        obj_utf8 = SanitizeQuotedPath(std::move(obj_utf8));
        exe_utf8 = SanitizeQuotedPath(std::move(exe_utf8));

        // İkon kaynağı (.res) yolunu ve gerekiyorsa rc.exe derleme komutunu hazırla.
        std::string link_res_utf8;
        std::string rc_compile_cmd_utf8;
        if (has_icon_resource) {
            if (!prebuilt_res_fs.empty()) {
                if (WideToUtf8(prebuilt_res_fs.wstring(), link_res_utf8)) {
                    link_res_utf8 = SanitizeQuotedPath(std::move(link_res_utf8));
                }
            } else if (!rc_source_fs.empty()) {
                std::string rc_file_utf8;
                std::string rc_dir_utf8;
                std::string temp_res_utf8;
                if (WideToUtf8(rc_source_fs.wstring(), rc_file_utf8) &&
                    WideToUtf8(rc_source_fs.parent_path().wstring(), rc_dir_utf8) &&
                    WideToUtf8(temp_res.Path().wstring(), temp_res_utf8)) {
                    rc_file_utf8 = SanitizeQuotedPath(std::move(rc_file_utf8));
                    rc_dir_utf8 = SanitizeQuotedPath(std::move(rc_dir_utf8));
                    temp_res_utf8 = SanitizeQuotedPath(std::move(temp_res_utf8));
                    rc_compile_cmd_utf8 =
                        "rc.exe /nologo /i \"" + rc_dir_utf8 + "\" /fo \"" + temp_res_utf8 + "\" \"" + rc_file_utf8 + "\"";
                    link_res_utf8 = std::move(temp_res_utf8);
                }
            }
        }

        // boost_stdlib.lib ve boost_c_core.lib tüm üretilen .exe hedeflerine bağlanır.
        const bool has_stdlib_lib = fs::exists(resolved_lib / "boost_stdlib.lib", ec);
        const bool has_ccore_lib = fs::exists(resolved_lib / "boost_c_core.lib", ec);

        // CRT tutarlılığı: _frameworkboost.dll ile %100 aynı dinamik çalışma zamanı (Debug:/MDd, Release:/MD).
        const bool debug_crt = (is_debug_crt != 0);
        const std::string crt_and_opt = debug_crt ? "/MDd /Od" : "/MD /O2 /DNDEBUG";

        const bool msvc_env_ready = HasEnvVar(L"INCLUDE") && HasEnvVar(L"LIB") && ExistsInPath(L"cl.exe");
        fs::path vcvars_path;
        bool use_msvc_direct = false;
        bool use_msvc_vcvars = false;

        if (msvc_env_ready) {
            use_msvc_direct = true;
            // Doğrudan MSVC ortamında rc.exe varsa .rc -> .res derlemesini önceden tamamla.
            if (!rc_compile_cmd_utf8.empty()) {
                if (ExistsInPath(L"rc.exe")) {
                    std::wstring rc_cmd_wide;
                    DWORD rc_exit = 1u;
                    std::string rc_out;
                    std::string rc_err;
                    if (!Utf8ToWide(rc_compile_cmd_utf8, rc_cmd_wide) ||
                        !RunProcessAndCapture(rc_cmd_wide, rc_exit, rc_out, rc_err) ||
                        rc_exit != 0u ||
                        !fs::exists(temp_res.Path(), ec)) {
                        link_res_utf8.clear();
                    }
                } else {
                    link_res_utf8.clear();
                }
            }
        } else if (LocateVcVarsAll(vcvars_path)) {
            use_msvc_vcvars = true;
        }

        // Alt sistem ve kütüphane bağlama bayrakları (LNK2019 / CRT uyumsuzluğunu kökten giderir).
        // Üretilen GUI C++20 kodu int main(int argc, char** argv) kullandığı için
        // /SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup ile konsolsuz açılır ve argc/argv korunur.
        std::string msvc_link_flags;
        if (!gui_mode) {
            msvc_link_flags =
                "/link /INCREMENTAL:NO /SUBSYSTEM:CONSOLE /ENTRY:mainCRTStartup "
                "/LIBPATH:\"" + libdir_utf8 + "\" _frameworkboost.lib";
            if (has_stdlib_lib) msvc_link_flags += " boost_stdlib.lib";
            if (has_ccore_lib) msvc_link_flags += " boost_c_core.lib";
        } else {
            msvc_link_flags =
                "/link /INCREMENTAL:NO /SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup "
                "/LIBPATH:\"" + libdir_utf8 + "\" "
                "_frameworkboost.lib";
            if (has_stdlib_lib) msvc_link_flags += " boost_stdlib.lib";
            if (has_ccore_lib) msvc_link_flags += " boost_c_core.lib";
            msvc_link_flags +=
                " WindowsBoost.lib LowWindows10.lib LowWindows11.lib "
                "UTF.lib _mym.lib user32.lib gdi32.lib";
        }
        if (!link_res_utf8.empty()) {
            msvc_link_flags += " \"" + link_res_utf8 + "\"";
        }

        const std::string msvc_cl_cmd =
            "cl.exe /nologo /std:c++20 /EHsc /utf-8 /W3 " + crt_and_opt + " "
            "/I\"" + include_utf8 + "\" "
            "\"" + cpp_utf8 + "\" "
            "/Fo\"" + obj_utf8 + "\" "
            "/Fe\"" + exe_utf8 + "\" " +
            msvc_link_flags;

        std::string cmd_utf8;

        if (use_msvc_direct) {
            cmd_utf8 = msvc_cl_cmd;
        } else if (use_msvc_vcvars) {
            std::string vcvars_utf8;
            if (!WideToUtf8(vcvars_path.wstring(), vcvars_utf8)) {
                WriteBufferSafe(err_buf, err_size, "vcvarsall.bat yolu UTF-8'e çevrilemedi.");
                return -7;
            }
            vcvars_utf8 = SanitizeQuotedPath(std::move(vcvars_utf8));
            // vcvarsall.bat tek sefer çağrılır; gerekiyorsa aynı oturumda rc.exe ile .res derlenip cl.exe bağlar.
            const std::string rc_prefix =
                !rc_compile_cmd_utf8.empty() ? (rc_compile_cmd_utf8 + " && ") : std::string{};
            cmd_utf8 =
                "cmd.exe /d /s /c \"chcp 65001 >nul && call \"" + vcvars_utf8 + "\" x64 >nul && " +
                rc_prefix + msvc_cl_cmd + "\"";
        } else if (ExistsInPath(L"clang++.exe")) {
            std::string clang_cmd =
                "clang++.exe -std=c++20 " + std::string(debug_crt ? "-O0 -D_DEBUG" : "-O2 -DNDEBUG") +
                " -I\"" + include_utf8 + "\" \"" + cpp_utf8 + "\" ";
            if (!prebuilt_res_fs.empty() && !link_res_utf8.empty()) {
                clang_cmd += "\"" + link_res_utf8 + "\" ";
            }
            clang_cmd += "-L\"" + libdir_utf8 + "\" -l_frameworkboost ";
            if (has_stdlib_lib) clang_cmd += "-lboost_stdlib ";
            if (has_ccore_lib) clang_cmd += "-lboost_c_core ";
            if (gui_mode) {
                clang_cmd +=
                    "-lWindowsBoost -lLowWindows10 -lLowWindows11 -lUTF -l_mym -luser32 -lgdi32 "
                    "-Wl,/SUBSYSTEM:WINDOWS,/ENTRY:mainCRTStartup ";
            } else {
                clang_cmd += "-Wl,/SUBSYSTEM:CONSOLE,/ENTRY:mainCRTStartup ";
            }
            clang_cmd += debug_crt ? "-lmsvcrtd " : "-lmsvcrt ";
            clang_cmd += "-o \"" + exe_utf8 + "\"";
            cmd_utf8 = std::move(clang_cmd);
        } else {
            WriteBufferSafe(
                err_buf,
                err_size,
                "Sistemde ne MSVC (cl.exe / vcvarsall.bat) ne de clang++.exe derleyicisi bulunamadı."
            );
            return -8;
        }

        std::wstring cmd_wide;
        if (!Utf8ToWide(cmd_utf8, cmd_wide)) {
            WriteBufferSafe(err_buf, err_size, "Derleyici komutu UTF-16 biçimine çevrilemedi.");
            return -7;
        }

        DWORD exit_code = 1u;
        std::string compiler_log;
        std::string launch_error;
        if (!RunProcessAndCapture(cmd_wide, exit_code, compiler_log, launch_error)) {
            WriteBufferSafe(out_log, log_size, compiler_log);
            WriteBufferSafe(err_buf, err_size, launch_error);
            return -9;
        }

        WriteBufferSafe(out_log, log_size, compiler_log);
        if (exit_code != 0u) {
            std::ostringstream oss;
            oss << "Native EXE derleyici başarısız oldu (çıkış kodu: " << exit_code << ").";
            if (!compiler_log.empty()) {
                oss << " " << compiler_log.substr(0u, 512u);
            }
            WriteBufferSafe(err_buf, err_size, oss.str());
            return -10;
        }

        // Derleme başarılı: hedef .exe klasörüne bağımlı Boost çalışma zamanı DLL'leri otomatik kopyalanır.
        if (out_exe_fs.has_parent_path()) {
            CopyRuntimeDllsToTargetDir(resolved_lib, out_exe_fs.parent_path(), gui_mode);
        }
        return 0;
    } catch (const std::exception& ex) {
        WriteBufferSafe(err_buf, err_size, ex.what());
        return -99;
    } catch (...) {
        WriteBufferSafe(err_buf, err_size, "Boost-To-EXE.dll içinde beklenmeyen iç hata oluştu.");
        return -99;
    }
}

BOOST_EXTERN_C_END
