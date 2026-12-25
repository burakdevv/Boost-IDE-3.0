/**
 * @file    process_runner.cpp
 * @module  Boost.CLI.NativeBuild (cmp.exe)
 * @purpose Windows CreateProcessW ve UTF.dll kullanarak cl.exe / clang++ sürecini
 *          güvenli çalıştırır, RAII handle temizliği yapar ve hedef .exe yanına
 *          gerekli Boost çalışma zamanı DLL'lerini kopyalar.
 */
#ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
  #define NOMINMAX
#endif

#include "process_runner.hpp"
#include "boost_utf.h"

#include <windows.h>

#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace boost::cli {

namespace {

namespace fs = std::filesystem;

/// @brief Windows HANDLE kaynaklarını kapsam sonunda deterministik kapatan RAII sarmalayıcı.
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

/// @brief Derleme sırasında oluşturulan geçici dosyaları kapsam sonunda otomatik siler.
class ScopedTempFile {
public:
    explicit ScopedTempFile(fs::path path) noexcept : m_path(std::move(path)) {}
    ~ScopedTempFile() noexcept {
        std::error_code ec;
        if (!m_path.empty()) {
            fs::remove(m_path, ec);
        }
    }

    ScopedTempFile(const ScopedTempFile&) = delete;
    ScopedTempFile& operator=(const ScopedTempFile&) = delete;

    const fs::path& Path() const noexcept { return m_path; }

private:
    fs::path m_path;
};

/// @brief UTF.dll kullanarak UTF-8 metni Windows UTF-16 std::wstring'e çevirir.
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

/// @brief UTF.dll kullanarak Windows UTF-16 metni UTF-8 std::string'e çevirir.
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

/// @brief Çalışan cmp.exe dosyasının bulunduğu dizini döndürür.
bool GetExecutableDirectory(fs::path& out_dir) {
    std::wstring buffer(32768u, L'\0');
    const DWORD len = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    if (len == 0u || len >= buffer.size()) {
        return false;
    }
    buffer.resize(len);
    out_dir = fs::path(buffer).parent_path();
    return true;
}

/// @brief Boost include/ dizinini (boost_framework.h içeren klasör) cmp.exe etrafında arar.
bool LocateIncludeDirectory(const fs::path& exe_dir, fs::path& out_include) {
    const std::array<fs::path, 4> candidates = {
        exe_dir / "include",
        exe_dir.parent_path() / "include",
        exe_dir.parent_path().parent_path() / "include",
        fs::current_path() / "include"
    };
    for (const auto& dir : candidates) {
        std::error_code ec;
        if (fs::exists(dir / "boost_framework.h", ec)) {
            out_include = fs::weakly_canonical(dir, ec);
            return true;
        }
    }
    return false;
}

/// @brief Ortam değişkeninin dolu olup olmadığını kontrol eder.
bool HasEnvVar(const wchar_t* name) noexcept {
    const DWORD len = GetEnvironmentVariableW(name, nullptr, 0u);
    return len > 1u;
}

/// @brief Bilinen Visual Studio 2022 yollarında vcvarsall.bat dosyasını arar.
bool LocateVcVarsAll(fs::path& out_vcvars) {
    const std::array<const wchar_t*, 6> candidates = {
        L"C:\\Program Files (x86)\\Microsoft Visual Studio\\2022\\BuildTools\\VC\\Auxiliary\\Build\\vcvarsall.bat",
        L"C:\\Program Files\\Microsoft Visual Studio\\2022\\Community\\VC\\Auxiliary\\Build\\vcvarsall.bat",
        L"C:\\Program Files\\Microsoft Visual Studio\\2022\\Professional\\VC\\Auxiliary\\Build\\vcvarsall.bat",
        L"C:\\Program Files\\Microsoft Visual Studio\\2022\\Enterprise\\VC\\Auxiliary\\Build\\vcvarsall.bat",
        L"C:\\Program Files\\Microsoft Visual Studio\\2022\\BuildTools\\VC\\Auxiliary\\Build\\vcvarsall.bat",
        L"C:\\Program Files (x86)\\Microsoft Visual Studio\\2019\\BuildTools\\VC\\Auxiliary\\Build\\vcvarsall.bat"
    };
    for (const wchar_t* cand : candidates) {
        std::error_code ec;
        if (fs::exists(cand, ec)) {
            out_vcvars = fs::path(cand);
            return true;
        }
    }
    return false;
}

/// @brief Verilen yürütülebilirin PATH içinde bulunup bulunmadığını SearchPathW ile doğrular.
bool ExistsInPath(const wchar_t* exe_name) noexcept {
    return SearchPathW(nullptr, exe_name, nullptr, 0u, nullptr, nullptr) > 0u;
}

/// @brief CreateProcessW ile alt süreci çalıştırır ve stdout+stderr çıktısını yakalar.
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

    // Okuma ucu çocuk sürece miras bırakılmaz; aksi halde EOF algılanmaz.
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

    // Yazma ucunu hemen kapatmak, çocuk süreç kapandığında ReadFile'ın temiz sonlanmasını sağlar.
    write_pipe.Reset();

    if (!ok) {
        std::ostringstream oss;
        oss << "CreateProcessW başlatılamadı (Win32 hata kodu: " << GetLastError() << ").";
        out_error = oss.str();
        return false;
    }

    ScopedHandle proc_handle(pi.hProcess);
    ScopedHandle thread_handle(pi.hThread);

    char chunk[4096];
    DWORD bytes_read = 0u;
    while (ReadFile(read_pipe.Get(), chunk, sizeof(chunk), &bytes_read, nullptr) && bytes_read > 0u) {
        out_output.append(chunk, bytes_read);
    }

    WaitForSingleObject(proc_handle.Get(), INFINITE);
    if (!GetExitCodeProcess(proc_handle.Get(), &out_exit_code)) {
        out_error = "Alt süreç çıkış kodu okunamadı.";
        return false;
    }
    return true;
}

/// @brief Hedef .exe klasörü cmp.exe dizininden farklıysa çalışma zamanı DLL'lerini kopyalar.
void CopyRuntimeDllsIfNeeded(const fs::path& exe_dir, const fs::path& output_dir) {
    std::error_code ec;
    const fs::path canon_src = fs::weakly_canonical(exe_dir, ec);
    const fs::path canon_dst = fs::weakly_canonical(output_dir, ec);
    if (canon_src == canon_dst) {
        return;
    }

    const std::array<const char*, 3> runtime_dlls = {
        "_frameworkboost.dll",
        "UTF.dll",
        "_mym.dll"
    };
    for (const char* dll_name : runtime_dlls) {
        const fs::path src = exe_dir / dll_name;
        const fs::path dst = output_dir / dll_name;
        if (fs::exists(src, ec)) {
            fs::copy_file(src, dst, fs::copy_options::overwrite_existing, ec);
        }
    }
}

} // namespace

bool CompileCppToExecutable(
    const NativeBuildRequest& request,
    std::string& out_log,
    std::string& out_error
) {
    out_log.clear();
    out_error.clear();

    fs::path exe_dir;
    if (!GetExecutableDirectory(exe_dir)) {
        out_error = "cmp.exe yürütülebilir dizini çözümlenemedi.";
        return false;
    }

    fs::path include_dir;
    if (!LocateIncludeDirectory(exe_dir, include_dir)) {
        out_error = "boost_framework.h içeren Boost include/ klasörü bulunamadı.";
        return false;
    }

    std::error_code ec;
    const fs::path framework_lib = exe_dir / "_frameworkboost.lib";
    if (!fs::exists(framework_lib, ec)) {
        out_error = "_frameworkboost.lib bulunamadı: " + framework_lib.string();
        return false;
    }

    std::wstring out_exe_wide;
    fs::path out_exe_path = Utf8ToWide(request.output_exe_path, out_exe_wide)
                                ? fs::absolute(fs::path(out_exe_wide), ec)
                                : fs::absolute(fs::path(request.output_exe_path), ec);
    if (out_exe_path.has_parent_path()) {
        fs::create_directories(out_exe_path.parent_path(), ec);
    }

    // Benzersiz geçici .cpp ve .obj dosyaları hedef dizinde değil sistem TEMP dizininde tutulur.
    const fs::path temp_dir = fs::temp_directory_path(ec);
    const std::string stamp = std::to_string(GetCurrentProcessId());
    ScopedTempFile temp_cpp(temp_dir / ("boost_unit_" + stamp + ".cpp"));
    ScopedTempFile temp_obj(temp_dir / ("boost_unit_" + stamp + ".obj"));

    {
        std::ofstream ofs(temp_cpp.Path(), std::ios::binary | std::ios::trunc);
        if (!ofs.is_open()) {
            out_error = "Geçici C++20 dosyası oluşturulamadı: " + temp_cpp.Path().string();
            return false;
        }
        ofs.write(request.cpp_source.data(), static_cast<std::streamsize>(request.cpp_source.size()));
        if (!ofs.good()) {
            out_error = "Geçici C++20 dosyasına yazılamadı.";
            return false;
        }
    }

    std::string include_utf8;
    std::string libdir_utf8;
    std::string cpp_utf8;
    std::string obj_utf8;
    std::string exe_utf8;
    if (!WideToUtf8(include_dir.wstring(), include_utf8) ||
        !WideToUtf8(exe_dir.wstring(), libdir_utf8) ||
        !WideToUtf8(temp_cpp.Path().wstring(), cpp_utf8) ||
        !WideToUtf8(temp_obj.Path().wstring(), obj_utf8) ||
        !WideToUtf8(out_exe_path.wstring(), exe_utf8)) {
        out_error = "Dosya yolları UTF.dll üzerinden UTF-8 biçimine dönüştürülemedi.";
        return false;
    }

    std::string cmd_utf8;
    const bool msvc_env_ready = HasEnvVar(L"INCLUDE") && HasEnvVar(L"LIB") && ExistsInPath(L"cl.exe");
    fs::path vcvars_path;

    if (msvc_env_ready) {
        cmd_utf8 =
            "cl.exe /nologo /std:c++20 /EHsc /utf-8 /O2 /W3 "
            "/I\"" + include_utf8 + "\" "
            "\"" + cpp_utf8 + "\" "
            "/Fo:\"" + obj_utf8 + "\" "
            "/Fe:\"" + exe_utf8 + "\" "
            "/link /LIBPATH:\"" + libdir_utf8 + "\" _frameworkboost.lib";
    } else if (LocateVcVarsAll(vcvars_path)) {
        std::string vcvars_utf8;
        if (!WideToUtf8(vcvars_path.wstring(), vcvars_utf8)) {
            out_error = "vcvarsall.bat yolu dönüştürülemedi.";
            return false;
        }
        cmd_utf8 =
            "cmd.exe /d /s /c \"chcp 65001 >nul && call \"" + vcvars_utf8 + "\" x64 >nul && "
            "cl.exe /nologo /std:c++20 /EHsc /utf-8 /O2 /W3 "
            "/I\"" + include_utf8 + "\" "
            "\"" + cpp_utf8 + "\" "
            "/Fo:\"" + obj_utf8 + "\" "
            "/Fe:\"" + exe_utf8 + "\" "
            "/link /LIBPATH:\"" + libdir_utf8 + "\" _frameworkboost.lib\"";
    } else if (ExistsInPath(L"clang++.exe")) {
        cmd_utf8 =
            "clang++.exe -std=c++20 -O2 "
            "-I\"" + include_utf8 + "\" "
            "\"" + cpp_utf8 + "\" "
            "-L\"" + libdir_utf8 + "\" -l_frameworkboost "
            "-o \"" + exe_utf8 + "\"";
    } else {
        out_error = "Sistemde ne MSVC (cl.exe / vcvarsall.bat) ne de clang++.exe bulunamadı.";
        return false;
    }

    std::wstring cmd_wide;
    if (!Utf8ToWide(cmd_utf8, cmd_wide)) {
        out_error = "Derleme komutu UTF-16 biçimine dönüştürülemedi.";
        return false;
    }

    DWORD exit_code = 1u;
    if (!RunProcessAndCapture(cmd_wide, exit_code, out_log, out_error)) {
        return false;
    }

    if (exit_code != 0u) {
        std::ostringstream oss;
        oss << "Native C++20 derleyici başarısız oldu (çıkış kodu: " << exit_code << ").";
        if (!out_log.empty()) {
            oss << "\n" << out_log;
        }
        out_error = oss.str();
        return false;
    }

    if (out_exe_path.has_parent_path()) {
        CopyRuntimeDllsIfNeeded(exe_dir, out_exe_path.parent_path());
    }
    return true;
}

} // namespace boost::cli
