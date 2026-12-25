/**
 * @file    boost_to_dll.cpp
 * @module  Boost.Packaging (Boost-To-DLL.dll)
 * @purpose Boost C++20 kaynak çıktısından yerel MSVC (`cl.exe /LD` veya `/LDd`) ya da
 *          geri dönüş `clang++.exe -shared` altyapısıyla dinamik CRT uyumlu (`/MD` / `/MDd`)
 *          gerçek Windows `.dll` ve eşlik eden import kütüphanesi (`.lib`) üretir.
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

/// @brief Eşzamanlı DLL derlemelerinde geçici birim adlarının benzersizliğini sağlayan atomik sayaç.
std::atomic<uint64_t> g_dll_temp_counter{0ull};

/**
 * @brief  Windows `HANDLE` kaynaklarını kapsam sonunda deterministik kapatan RAII sarmalayıcı.
 * @note   Sahiplik: Tekil sahiplik; kopyalanamaz.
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
 * @brief  Derleme sırasında açılan geçici `.cpp` ve `.obj` dosyalarını kapsam çıkışında temizler.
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

/// @brief Çıkış tamponuna taşmasız, null-sonlandırmalı UTF-8 metin yazar.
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

/// @brief UTF.dll ile UTF-8 metni Windows UTF-16 `std::wstring` biçimine çevirir.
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

/// @brief UTF.dll ile Windows UTF-16 metni UTF-8 `std::string` biçimine çevirir.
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

/// @brief Çift tırnak içindeki yolda `\"` kaçış hatası oluşmaması için sondaki `\` ayırıcılarını siler.
std::string SanitizeQuotedPath(std::string path) {
    while (path.size() > 3u && (path.back() == '\\' || path.back() == '/')) {
        path.pop_back();
    }
    return path;
}

/// @brief Çalışan modülün bulunduğu klasörü çözümler.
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

/// @brief Ortam değişkeninin tanımlı ve boş olmadığını kontrol eder.
bool HasEnvVar(const wchar_t* name) noexcept {
    return GetEnvironmentVariableW(name, nullptr, 0u) > 1u;
}

/// @brief Verilen yürütülebilir dosyanın `PATH` içinde bulunup bulunmadığını doğrular.
bool ExistsInPath(const wchar_t* exe_name) noexcept {
    return SearchPathW(nullptr, exe_name, nullptr, 0u, nullptr, nullptr) > 0u;
}

/// @brief `CreateProcessW` ile alt süreci çalıştırır ve stdout+stderr çıktısını borudan toplar.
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
        out_error = "Alt süreç çıkış kodu okunamadı.";
        return false;
    }
    return true;
}

/// @brief Visual Studio 2022/2019 yollarında ve `vswhere.exe` üzerinden `vcvarsall.bat` konumunu arar.
bool LocateVcVarsAll(fs::path& out_vcvars) {
    const std::array<const wchar_t*, 8u> candidates = {
        L"C:\\Program Files (x86)\\Microsoft Visual Studio\\2022\\BuildTools\\VC\\Auxiliary\\Build\\vcvarsall.bat",
        L"C:\\Program Files\\Microsoft Visual Studio\\2022\\Community\\VC\\Auxiliary\\Build\\vcvarsall.bat",
        L"C:\\Program Files\\Microsoft Visual Studio\\2022\\Professional\\VC\\Auxiliary\\Build\\vcvarsall.bat",
        L"C:\\Program Files\\Microsoft Visual Studio\\2022\\Enterprise\\VC\\Auxiliary\\Build\\vcvarsall.bat",
        L"C:\\Program Files\\Microsoft Visual Studio\\2022\\BuildTools\\VC\\Auxiliary\\Build\\vcvarsall.bat",
        L"C:\\Program Files (x86)\\Microsoft Visual Studio\\2019\\BuildTools\\VC\\Auxiliary\\Build\\vcvarsall.bat",
        L"C:\\Program Files (x86)\\Microsoft Visual Studio\\2019\\Community\\VC\\Auxiliary\\Build\\vcvarsall.bat",
        L"C:\\Program Files (x86)\\Microsoft Visual Studio\\2019\\Professional\\VC\\Auxiliary\\Build\\vcvarsall.bat"
    };

    for (const wchar_t* cand : candidates) {
        std::error_code ec;
        if (fs::exists(cand, ec)) {
            out_vcvars = fs::path(cand);
            return true;
        }
    }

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

/// @brief Include dizini belirtilmediyse modül etrafında Boost include klasörünü bulur.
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

/// @brief Kütüphane dizini belirtilmediyse mevcut modül dizinini kullanır.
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

/// @brief Üretilen DLL'in bağımlı olduğu çekirdek çalışma zamanı DLL'lerini hedef klasöre kopyalar.
void CopyCoreRuntimeDllsIfNeeded(const fs::path& source_lib_dir, const fs::path& target_dll_dir) {
    std::error_code ec;
    const fs::path canon_src = fs::weakly_canonical(source_lib_dir, ec);
    const fs::path canon_dst = fs::weakly_canonical(target_dll_dir, ec);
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
        const fs::path dst = target_dll_dir / dll_name;
        if (fs::exists(src, ec)) {
            fs::copy_file(src, dst, fs::copy_options::overwrite_existing, ec);
        }
    }
}

} // namespace

/* ============================================================================
 * C-ABI Dışa Aktarılan DLL Paketleyici Fonksiyonu
 * ============================================================================ */

BOOST_EXTERN_C_BEGIN

int32_t boost_to_dll_build(
    const char* cpp_source,
    const char* output_dll_path,
    const char* include_dir,
    const char* lib_dir,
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
        output_dll_path == nullptr || output_dll_path[0] == '\0') {
        WriteBufferSafe(err_buf, err_size, "Geçersiz argüman: cpp_source ve output_dll_path boş olamaz.");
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

        std::wstring out_dll_wide;
        if (!Utf8ToWide(output_dll_path, out_dll_wide)) {
            WriteBufferSafe(err_buf, err_size, "output_dll_path geçerli UTF-8 kodlamasında değil.");
            return -2;
        }

        std::error_code ec;
        const fs::path out_dll_fs = fs::absolute(fs::path(out_dll_wide), ec);
        if (out_dll_fs.has_parent_path()) {
            fs::create_directories(out_dll_fs.parent_path(), ec);
            if (ec) {
                WriteBufferSafe(err_buf, err_size, "Hedef .dll dizini oluşturulamadı: " + ec.message());
                return -4;
            }
        }

        // Import kütüphanesi (.lib), hedef .dll ile aynı taban adla ve aynı dizinde üretilir.
        fs::path out_lib_fs = out_dll_fs;
        out_lib_fs.replace_extension(L".lib");

        const fs::path temp_dir = fs::temp_directory_path(ec);
        const uint64_t seq = g_dll_temp_counter.fetch_add(1ull, std::memory_order_relaxed) + 1ull;
        const std::string stamp = std::to_string(GetCurrentProcessId()) + "_" + std::to_string(seq);
        ScopedTempFile temp_cpp(temp_dir / ("boost_dll_unit_" + stamp + ".cpp"));
        ScopedTempFile temp_obj(temp_dir / ("boost_dll_unit_" + stamp + ".obj"));

        {
            std::ofstream ofs(temp_cpp.Path(), std::ios::binary | std::ios::trunc);
            if (!ofs.is_open()) {
                WriteBufferSafe(err_buf, err_size, "Geçici C++20 DLL kaynak dosyası oluşturulamadı.");
                return -5;
            }
            ofs.write(cpp_source, static_cast<std::streamsize>(source_len));
            ofs.flush();
            if (!ofs.good()) {
                WriteBufferSafe(err_buf, err_size, "Geçici C++20 DLL kaynak dosyasına yazılamadı.");
                return -5;
            }
        }

        std::string include_utf8;
        std::string libdir_utf8;
        std::string cpp_utf8;
        std::string obj_utf8;
        std::string dll_utf8;
        std::string implib_utf8;
        if (!WideToUtf8(resolved_include.wstring(), include_utf8) ||
            !WideToUtf8(resolved_lib.wstring(), libdir_utf8) ||
            !WideToUtf8(temp_cpp.Path().wstring(), cpp_utf8) ||
            !WideToUtf8(temp_obj.Path().wstring(), obj_utf8) ||
            !WideToUtf8(out_dll_fs.wstring(), dll_utf8) ||
            !WideToUtf8(out_lib_fs.wstring(), implib_utf8)) {
            WriteBufferSafe(err_buf, err_size, "Derleme yolları UTF.dll üzerinden UTF-8'e çevrilemedi.");
            return -6;
        }

        include_utf8 = SanitizeQuotedPath(std::move(include_utf8));
        libdir_utf8 = SanitizeQuotedPath(std::move(libdir_utf8));
        cpp_utf8 = SanitizeQuotedPath(std::move(cpp_utf8));
        obj_utf8 = SanitizeQuotedPath(std::move(obj_utf8));
        dll_utf8 = SanitizeQuotedPath(std::move(dll_utf8));
        implib_utf8 = SanitizeQuotedPath(std::move(implib_utf8));

        const bool debug_crt = (is_debug_crt != 0);
        const bool has_framework_lib = fs::exists(resolved_lib / "_frameworkboost.lib", ec);
        const bool has_stdlib_lib = fs::exists(resolved_lib / "boost_stdlib.lib", ec);
        const bool has_ccore_lib = fs::exists(resolved_lib / "boost_c_core.lib", ec);

        // /LD (veya Debug'da /LDd) ile dinamik CRT (/MD veya /MDd) tutarlılığı zorlanır.
        const std::string dll_and_crt = debug_crt ? "/LDd /MDd /Od" : "/LD /MD /O2 /DNDEBUG";
        std::string msvc_link =
            "/link /DLL /INCREMENTAL:NO /IMPLIB:\"" + implib_utf8 + "\" "
            "/LIBPATH:\"" + libdir_utf8 + "\"";
        if (has_framework_lib) {
            msvc_link += " _frameworkboost.lib";
        }
        if (has_stdlib_lib) {
            msvc_link += " boost_stdlib.lib";
        }
        if (has_ccore_lib) {
            msvc_link += " boost_c_core.lib";
        }

        const std::string msvc_cl_cmd =
            "cl.exe /nologo /std:c++20 /EHsc /utf-8 /W3 " + dll_and_crt + " "
            "/I\"" + include_utf8 + "\" "
            "\"" + cpp_utf8 + "\" "
            "/Fo\"" + obj_utf8 + "\" "
            "/Fe\"" + dll_utf8 + "\" " +
            msvc_link;

        std::string cmd_utf8;
        const bool msvc_env_ready = HasEnvVar(L"INCLUDE") && HasEnvVar(L"LIB") && ExistsInPath(L"cl.exe");
        fs::path vcvars_path;

        if (msvc_env_ready) {
            cmd_utf8 = msvc_cl_cmd;
        } else if (LocateVcVarsAll(vcvars_path)) {
            std::string vcvars_utf8;
            if (!WideToUtf8(vcvars_path.wstring(), vcvars_utf8)) {
                WriteBufferSafe(err_buf, err_size, "vcvarsall.bat yolu UTF-8'e çevrilemedi.");
                return -6;
            }
            vcvars_utf8 = SanitizeQuotedPath(std::move(vcvars_utf8));
            cmd_utf8 =
                "cmd.exe /d /s /c \"chcp 65001 >nul && call \"" + vcvars_utf8 + "\" x64 >nul && " +
                msvc_cl_cmd + "\"";
        } else if (ExistsInPath(L"clang++.exe")) {
            std::string clang_cmd =
                "clang++.exe -std=c++20 -shared " +
                std::string(debug_crt ? "-O0 -D_DEBUG" : "-O2 -DNDEBUG") +
                " -I\"" + include_utf8 + "\" \"" + cpp_utf8 + "\" "
                "-L\"" + libdir_utf8 + "\" ";
            if (has_framework_lib) {
                clang_cmd += "-l_frameworkboost ";
            }
            if (has_stdlib_lib) {
                clang_cmd += "-lboost_stdlib ";
            }
            if (has_ccore_lib) {
                clang_cmd += "-lboost_c_core ";
            }
            clang_cmd += debug_crt ? "-lmsvcrtd " : "-lmsvcrt ";
            clang_cmd += "-Wl,/IMPLIB:\"" + implib_utf8 + "\" -o \"" + dll_utf8 + "\"";
            cmd_utf8 = std::move(clang_cmd);
        } else {
            WriteBufferSafe(
                err_buf,
                err_size,
                "Sistemde ne MSVC (cl.exe / vcvarsall.bat) ne de clang++.exe derleyicisi bulunamadı."
            );
            return -7;
        }

        std::wstring cmd_wide;
        if (!Utf8ToWide(cmd_utf8, cmd_wide)) {
            WriteBufferSafe(err_buf, err_size, "DLL derleme komutu UTF-16 biçimine çevrilemedi.");
            return -6;
        }

        DWORD exit_code = 1u;
        std::string compiler_log;
        std::string launch_error;
        if (!RunProcessAndCapture(cmd_wide, exit_code, compiler_log, launch_error)) {
            WriteBufferSafe(out_log, log_size, compiler_log);
            WriteBufferSafe(err_buf, err_size, launch_error);
            return -8;
        }

        WriteBufferSafe(out_log, log_size, compiler_log);
        if (exit_code != 0u) {
            std::ostringstream oss;
            oss << "Native DLL derleyici başarısız oldu (çıkış kodu: " << exit_code << ").";
            if (!compiler_log.empty()) {
                oss << " " << compiler_log.substr(0u, 512u);
            }
            WriteBufferSafe(err_buf, err_size, oss.str());
            return -9;
        }

        if ((has_framework_lib || has_stdlib_lib || has_ccore_lib) && out_dll_fs.has_parent_path()) {
            CopyCoreRuntimeDllsIfNeeded(resolved_lib, out_dll_fs.parent_path());
        }
        return 0;
    } catch (const std::exception& ex) {
        WriteBufferSafe(err_buf, err_size, ex.what());
        return -99;
    } catch (...) {
        WriteBufferSafe(err_buf, err_size, "Boost-To-DLL.dll içinde beklenmeyen iç hata oluştu.");
        return -99;
    }
}

BOOST_EXTERN_C_END
