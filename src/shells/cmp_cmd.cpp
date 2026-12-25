/**
 * @file    cmp_cmd.cpp
 * @module  Boost.Shells (cmp-cmd.dll)
 * @purpose Windows Komut İstemi (`cmd.exe`) yürütücüsünü UTF-8 kod sayfası (`chcp 65001`),
 *          `CreateProcessW` ve RAII `ScopedHandle` boru okumasıyla izole çalıştırarak
 *          birleşik çıktıyı ve çıkış kodunu C-ABI üzerinden döndürür.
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

/// @brief Bellek koruması için yakalanabilecek en büyük çıktı boyutu (4 MB).
constexpr size_t kMaxCapturedBytes = 4u * 1024u * 1024u;

/// @brief Alt süreç tamamlanma bekleme üst sınırı (60 saniye).
constexpr DWORD kProcessWaitTimeoutMs = 60000u;

/// @brief Çok satırlı veya uzun CMD betikleri için benzersiz dosya sayacı.
std::atomic<uint64_t> g_cmd_temp_seq{0ull};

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
 * @brief  Geçici `.cmd` betik dosyasını kapsam çıkışında otomatik temizleyen RAII sarmalayıcı.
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

/// @brief Çok baytlı UTF-8 dizisini kesmeden hedef tampona güvenli kopyalar.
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

/// @brief `cmd.exe` yolunu `%ComSpec%`, System32 ve PATH sırasıyla çözümler.
bool LocateCmdExe(fs::path& out_cmd_path) {
    std::error_code ec;
    const DWORD comspec_len = GetEnvironmentVariableW(L"ComSpec", nullptr, 0u);
    if (comspec_len > 1u) {
        std::wstring buf(static_cast<size_t>(comspec_len), L'\0');
        const DWORD written = GetEnvironmentVariableW(L"ComSpec", buf.data(), comspec_len);
        if (written > 0u && written < comspec_len) {
            buf.resize(static_cast<size_t>(written));
            const fs::path cand(buf);
            if (fs::exists(cand, ec) && fs::is_regular_file(cand, ec)) {
                out_cmd_path = cand;
                return true;
            }
        }
    }

    std::wstring sys_dir(MAX_PATH + 1u, L'\0');
    const UINT sys_len = GetSystemDirectoryW(sys_dir.data(), static_cast<UINT>(sys_dir.size()));
    if (sys_len > 0u && sys_len < sys_dir.size()) {
        sys_dir.resize(static_cast<size_t>(sys_len));
        const fs::path cand = fs::path(sys_dir) / L"cmd.exe";
        if (fs::exists(cand, ec) && fs::is_regular_file(cand, ec)) {
            out_cmd_path = cand;
            return true;
        }
    }

    std::wstring found(32768u, L'\0');
    const DWORD len = SearchPathW(nullptr, L"cmd.exe", nullptr, static_cast<DWORD>(found.size()), found.data(), nullptr);
    if (len > 0u && len < found.size()) {
        found.resize(static_cast<size_t>(len));
        out_cmd_path = fs::path(found);
        return true;
    }
    return false;
}

/// @brief `CreateProcessW` ile CMD alt sürecini çalıştırıp stdout+stderr çıktısını toplar.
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
        out_error = "Hata: CMD çıktı borusu (CreatePipe) oluşturulamadı.";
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
        out_error = "Hata: cmd.exe alt süreci başlatılamadı (Win32 kod: " +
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
        out_error = "Hata: CMD komutu 60 saniyelik zaman aşımını aştı ve sonlandırıldı.";
        return -6;
    }

    if (!GetExitCodeProcess(proc_handle.Get(), &out_exit_code)) {
        out_error = "Hata: CMD çıkış kodu (GetExitCodeProcess) okunamadı.";
        return -5;
    }
    return 0;
}

/// @brief Komut metninin yalnızca boşluk içerip içermediğini kontrol eder.
bool IsWhitespaceOnly(std::string_view sv) noexcept {
    for (char ch : sv) {
        if (static_cast<unsigned char>(ch) > 0x20u) {
            return false;
        }
    }
    return true;
}

} // namespace

BOOST_EXTERN_C_BEGIN

int32_t boost_shell_run_cmd(const char* cmd_utf8, char* out_buf, size_t cap) {
    if (out_buf != nullptr && cap > 0u) {
        out_buf[0] = '\0';
    }
    if (cmd_utf8 == nullptr) {
        WriteUtf8Bounded(out_buf, cap, "Hata: cmd_utf8 parametresi nullptr olamaz.");
        return -1;
    }

    try {
        const std::string_view cmd_sv(cmd_utf8);
        std::wstring cmd_wide;
        if (!Utf8ToWideStrict(cmd_sv, cmd_wide)) {
            WriteUtf8Bounded(out_buf, cap, "Hata: CMD komutu geçerli UTF-8 kodlamasında değil.");
            return -2;
        }

        fs::path cmd_path;
        if (!LocateCmdExe(cmd_path)) {
            WriteUtf8Bounded(out_buf, cap, "Hata: Windows komut yorumlayıcısı (cmd.exe) sistemde bulunamadı.");
            return -3;
        }

        const bool has_newline = (cmd_sv.find('\n') != std::string_view::npos) ||
                                 (cmd_sv.find('\r') != std::string_view::npos);

        // CMD'nin 8191 karakter sınırı veya çok satırlı betikler için geçici .cmd dosyası kullanılır.
        if (has_newline || cmd_wide.size() > 7500u) {
            std::error_code ec;
            const fs::path temp_dir = fs::temp_directory_path(ec);
            const uint64_t seq = g_cmd_temp_seq.fetch_add(1ull, std::memory_order_relaxed) + 1ull;
            ScopedTempFile temp_bat(
                temp_dir / ("boost_cmd_" + std::to_string(GetCurrentProcessId()) + "_" + std::to_string(seq) + ".cmd")
            );

            {
                std::ofstream ofs(temp_bat.Path(), std::ios::binary | std::ios::trunc);
                if (!ofs.is_open()) {
                    WriteUtf8Bounded(out_buf, cap, "Hata: Geçici CMD betik dosyası oluşturulamadı.");
                    return -4;
                }
                const std::string body = "@echo off\r\nchcp 65001 >nul\r\n" + std::string(cmd_sv) + "\r\n";
                ofs.write(body.data(), static_cast<std::streamsize>(body.size()));
                ofs.flush();
                if (!ofs.good()) {
                    WriteUtf8Bounded(out_buf, cap, "Hata: Geçici CMD betik dosyasına yazılamadı.");
                    return -4;
                }
            }

            const std::wstring cmd_line =
                L"\"" + cmd_path.wstring() + L"\" /d /s /c \"\"" + temp_bat.Path().wstring() + L"\"\"";

            std::string captured;
            DWORD exit_code = 1u;
            std::string run_err;
            const int32_t launch_rc = RunSubprocessCapture(cmd_path, cmd_line, captured, exit_code, run_err);
            if (launch_rc != 0) {
                WriteUtf8Bounded(out_buf, cap, run_err);
                return launch_rc;
            }
            WriteUtf8Bounded(out_buf, cap, captured);
            return static_cast<int32_t>(exit_code);
        }

        // /d AutoRun betiklerini kapatır; /s dıştaki tek tırnak çiftini deterministik soyar.
        std::wstring cmd_line;
        if (IsWhitespaceOnly(cmd_sv)) {
            cmd_line = L"\"" + cmd_path.wstring() + L"\" /d /s /c \"chcp 65001 >nul\"";
        } else {
            cmd_line = L"\"" + cmd_path.wstring() + L"\" /d /s /c \"chcp 65001 >nul && " + cmd_wide + L"\"";
        }

        std::string captured;
        DWORD exit_code = 1u;
        std::string run_err;
        const int32_t launch_rc = RunSubprocessCapture(cmd_path, cmd_line, captured, exit_code, run_err);
        if (launch_rc != 0) {
            WriteUtf8Bounded(out_buf, cap, run_err);
            return launch_rc;
        }

        WriteUtf8Bounded(out_buf, cap, captured);
        return static_cast<int32_t>(exit_code);
    } catch (const std::exception& ex) {
        WriteUtf8Bounded(out_buf, cap, std::string("Hata (cmp-cmd.dll): ") + ex.what());
        return -99;
    } catch (...) {
        WriteUtf8Bounded(out_buf, cap, "Hata (cmp-cmd.dll): Beklenmeyen iç istisna oluştu.");
        return -99;
    }
}

BOOST_EXTERN_C_END
