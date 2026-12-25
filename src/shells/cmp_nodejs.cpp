/**
 * @file    cmp_nodejs.cpp
 * @module  Boost.Shells (cmp-nodejs.dll)
 * @purpose Node.js (`node.exe`) çalışma zamanını `CreateProcessW` + `ScopedHandle` boru
 *          okuma ile izole çalıştırarak verilen JavaScript kodunun birleşik stdout/stderr
 *          çıktısını ve çıkış kodunu C-ABI üzerinden döndürür; `node.exe` bulunamazsa
 *          çökmeden açık hata kodu ve mesajı üretir.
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

#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

namespace {

namespace fs = std::filesystem;

/// @brief Bellek koruması için tek süreçte yakalanacak azami çıktı boyutu (4 MB).
constexpr size_t kMaxCapturedBytes = 4u * 1024u * 1024u;

/// @brief Alt süreç tamamlanma bekleme üst sınırı (60 saniye).
constexpr DWORD kProcessWaitTimeoutMs = 60000u;

/// @brief Büyük JavaScript dosyaları için benzersiz geçici dosya sayacı.
std::atomic<uint64_t> g_node_temp_seq{0ull};

/**
 * @brief  Win32 `HANDLE` kaynağını kapsam çıkışında deterministik kapatan RAII sarmalayıcı.
 * @note   Sahiplik: Tekil sahiplik; kopyalama yasaktır.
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
 * @brief  Geçici `.js` betik dosyasını kapsam çıkışında otomatik temizleyen RAII sarmalayıcı.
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

/// @brief Çok baytlı UTF-8 karakteri kesmeden çıkış tamponuna güvenli kopyalar.
void WriteUtf8Bounded(char* dst, size_t cap, std::string_view src) noexcept {
    if (dst == nullptr || cap == 0u) {
        return;
    }
    size_t len = (src.size() < cap - 1u) ? src.size() : (cap - 1u);
    while (len > 0u && len < src.size() &&
           (static_cast<unsigned char>(src[len]) & 0xC0u) == 0x80u) {
        --len;
    }
    if (len > 0u) {
        std::memcpy(dst, src.data(), len);
    }
    dst[len] = '\0';
}

/// @brief UTF-8 metni katı doğrulamayla UTF-16 `std::wstring` biçimine dönüştürür.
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

/// @brief Windows `CommandLineToArgvW` kurallarına uygun argüman tırnaklama/kaçış işlemi.
std::wstring QuoteWin32Arg(std::wstring_view arg) {
    std::wstring out;
    out.reserve(arg.size() + 4u);
    out.push_back(L'"');

    size_t backslashes = 0u;
    for (wchar_t ch : arg) {
        if (ch == L'\\') {
            ++backslashes;
        } else if (ch == L'"') {
            out.append((backslashes * 2u) + 1u, L'\\');
            out.push_back(L'"');
            backslashes = 0u;
        } else {
            if (backslashes > 0u) {
                out.append(backslashes, L'\\');
                backslashes = 0u;
            }
            out.push_back(ch);
        }
    }
    if (backslashes > 0u) {
        out.append(backslashes * 2u, L'\\');
    }
    out.push_back(L'"');
    return out;
}

/// @brief Ortam değişkenini UTF-16 `std::wstring` olarak güvenli okur.
bool ReadEnvWide(const wchar_t* name, std::wstring& out_val) {
    out_val.clear();
    const DWORD needed = GetEnvironmentVariableW(name, nullptr, 0u);
    if (needed <= 1u) {
        return false;
    }
    std::wstring buf(static_cast<size_t>(needed), L'\0');
    const DWORD written = GetEnvironmentVariableW(name, buf.data(), needed);
    if (written == 0u || written >= needed) {
        return false;
    }
    buf.resize(static_cast<size_t>(written));
    out_val = std::move(buf);
    return true;
}

/// @brief `node.exe` ikilisini PATH ve yaygın Windows kurulum klasörlerinde arar.
bool LocateNodeExe(fs::path& out_node_path) {
    std::error_code ec;
    std::wstring found(32768u, L'\0');
    const DWORD len = SearchPathW(nullptr, L"node.exe", nullptr, static_cast<DWORD>(found.size()), found.data(), nullptr);
    if (len > 0u && len < found.size()) {
        found.resize(static_cast<size_t>(len));
        const fs::path cand(found);
        if (fs::exists(cand, ec) && fs::is_regular_file(cand, ec)) {
            out_node_path = cand;
            return true;
        }
    }

    std::vector<fs::path> candidates = {
        L"C:\\Program Files\\nodejs\\node.exe",
        L"C:\\Program Files (x86)\\nodejs\\node.exe"
    };

    std::wstring env_val;
    if (ReadEnvWide(L"LOCALAPPDATA", env_val)) {
        candidates.push_back(fs::path(env_val) / L"Programs" / L"nodejs" / L"node.exe");
    }
    if (ReadEnvWide(L"NVM_SYMLINK", env_val)) {
        candidates.push_back(fs::path(env_val) / L"node.exe");
    }

    for (const fs::path& cand : candidates) {
        if (fs::exists(cand, ec) && fs::is_regular_file(cand, ec)) {
            out_node_path = cand;
            return true;
        }
    }
    return false;
}

/// @brief `CreateProcessW` ile Node.js alt sürecini çalıştırıp stdout+stderr çıktısını yakalar.
int32_t RunSubprocessCapture(
    const fs::path& app_path,
    const std::wstring& command_line,
    std::string& out_output,
    DWORD& out_exit_code,
    std::string& out_error
) {
    out_output.clear();
    out_exit_code = 1u;

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    sa.lpSecurityDescriptor = nullptr;

    ScopedHandle read_pipe;
    ScopedHandle write_pipe;
    if (!CreatePipe(read_pipe.Put(), write_pipe.Put(), &sa, 0u)) {
        out_error = "Hata: Node.js çıktı borusu (CreatePipe) oluşturulamadı.";
        return -4;
    }

    SetHandleInformation(read_pipe.Get(), HANDLE_FLAG_INHERIT, 0u);

    ScopedHandle nul_in(CreateFileW(
        L"NUL",
        GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        &sa,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr
    ));

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = write_pipe.Get();
    si.hStdError = write_pipe.Get();
    si.hStdInput = (nul_in.Get() != INVALID_HANDLE_VALUE) ? nul_in.Get() : nullptr;

    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> mutable_cmd(command_line.begin(), command_line.end());
    mutable_cmd.push_back(L'\0');

    const std::wstring app_wide = app_path.wstring();
    const BOOL started = CreateProcessW(
        app_wide.c_str(),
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
    nul_in.Reset();

    if (!started) {
        out_error = "Hata: node.exe alt süreci başlatılamadı (Win32 kod: " +
                    std::to_string(GetLastError()) + ").";
        return -4;
    }

    ScopedHandle proc_handle(pi.hProcess);
    ScopedHandle thread_handle(pi.hThread);

    std::array<char, 4096u> chunk{};
    DWORD bytes_read = 0u;
    while (ReadFile(read_pipe.Get(), chunk.data(), static_cast<DWORD>(chunk.size()), &bytes_read, nullptr) &&
           bytes_read > 0u) {
        if (out_output.size() < kMaxCapturedBytes) {
            const size_t remaining = kMaxCapturedBytes - out_output.size();
            const size_t to_append = (static_cast<size_t>(bytes_read) < remaining)
                                         ? static_cast<size_t>(bytes_read)
                                         : remaining;
            out_output.append(chunk.data(), to_append);
        }
    }

    const DWORD wait_rc = WaitForSingleObject(proc_handle.Get(), kProcessWaitTimeoutMs);
    if (wait_rc == WAIT_TIMEOUT) {
        TerminateProcess(proc_handle.Get(), 124u);
        out_error = "Hata: Node.js betiği 60 saniyelik zaman aşımını aştı ve sonlandırıldı.";
        return -6;
    }

    if (!GetExitCodeProcess(proc_handle.Get(), &out_exit_code)) {
        out_error = "Hata: Node.js çıkış kodu (GetExitCodeProcess) okunamadı.";
        return -5;
    }
    return 0;
}

} // namespace

BOOST_EXTERN_C_BEGIN

int32_t boost_shell_run_node(const char* js_utf8, char* out_buf, size_t cap) {
    if (out_buf != nullptr && cap > 0u) {
        out_buf[0] = '\0';
    }
    if (js_utf8 == nullptr) {
        WriteUtf8Bounded(out_buf, cap, "Hata: js_utf8 parametresi nullptr olamaz.");
        return -1;
    }

    try {
        const std::string_view js_sv(js_utf8);
        std::wstring js_wide;
        if (!Utf8ToWideStrict(js_sv, js_wide)) {
            WriteUtf8Bounded(out_buf, cap, "Hata: JavaScript kodu geçerli UTF-8 kodlamasında değil.");
            return -2;
        }

        fs::path node_path;
        if (!LocateNodeExe(node_path)) {
            WriteUtf8Bounded(
                out_buf,
                cap,
                "Hata: Node.js (node.exe) sistemde bulunamadı. Node.js kurulu ve PATH üzerinde olduğundan emin olun."
            );
            return -3;
        }

        // Uzun betiklerde 32 KB komut satırı sınırını aşmamak için geçici .js dosyası kullanılır.
        if (js_wide.size() > 24000u) {
            std::error_code ec;
            const fs::path temp_dir = fs::temp_directory_path(ec);
            const uint64_t seq = g_node_temp_seq.fetch_add(1ull, std::memory_order_relaxed) + 1ull;
            ScopedTempFile temp_js(
                temp_dir / ("boost_node_" + std::to_string(GetCurrentProcessId()) + "_" + std::to_string(seq) + ".js")
            );

            {
                std::ofstream ofs(temp_js.Path(), std::ios::binary | std::ios::trunc);
                if (!ofs.is_open()) {
                    WriteUtf8Bounded(out_buf, cap, "Hata: Geçici JavaScript (.js) dosyası oluşturulamadı.");
                    return -4;
                }
                ofs.write(js_sv.data(), static_cast<std::streamsize>(js_sv.size()));
                ofs.flush();
                if (!ofs.good()) {
                    WriteUtf8Bounded(out_buf, cap, "Hata: Geçici JavaScript (.js) dosyasına yazılamadı.");
                    return -4;
                }
            }

            const std::wstring cmd_line =
                QuoteWin32Arg(node_path.wstring()) + L" " + QuoteWin32Arg(temp_js.Path().wstring());

            std::string captured;
            DWORD exit_code = 1u;
            std::string run_err;
            const int32_t launch_rc = RunSubprocessCapture(node_path, cmd_line, captured, exit_code, run_err);
            if (launch_rc != 0) {
                WriteUtf8Bounded(out_buf, cap, run_err);
                return launch_rc;
            }
            WriteUtf8Bounded(out_buf, cap, captured);
            return static_cast<int32_t>(exit_code);
        }

        const std::wstring cmd_line =
            QuoteWin32Arg(node_path.wstring()) + L" -e " + QuoteWin32Arg(js_wide);

        std::string captured;
        DWORD exit_code = 1u;
        std::string run_err;
        const int32_t launch_rc = RunSubprocessCapture(node_path, cmd_line, captured, exit_code, run_err);
        if (launch_rc != 0) {
            WriteUtf8Bounded(out_buf, cap, run_err);
            return launch_rc;
        }

        WriteUtf8Bounded(out_buf, cap, captured);
        return static_cast<int32_t>(exit_code);
    } catch (const std::exception& ex) {
        WriteUtf8Bounded(out_buf, cap, std::string("Hata (cmp-nodejs.dll): ") + ex.what());
        return -99;
    } catch (...) {
        WriteUtf8Bounded(out_buf, cap, "Hata (cmp-nodejs.dll): Beklenmeyen iç istisna oluştu.");
        return -99;
    }
}

BOOST_EXTERN_C_END
