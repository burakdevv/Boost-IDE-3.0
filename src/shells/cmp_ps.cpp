/**
 * @file    cmp_ps.cpp
 * @module  Boost.Shells (cmp-ps.dll)
 * @purpose Windows PowerShell (`powershell.exe`) betiklerini `-NoProfile -NonInteractive`
 *          ve UTF-16LE Base64 `-EncodedCommand` (veya büyük betiklerde geçici `.ps1`) ile
 *          kaçış hatası olmadan `CreateProcessW` + `ScopedHandle` üzerinden çalıştırır.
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

/// @brief Geçici `.ps1` betikleri için benzersiz dosya sayacı.
std::atomic<uint64_t> g_ps_temp_seq{0ull};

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
 * @brief  Büyük PowerShell betikleri için oluşturulan geçici `.ps1` dosyasını otomatik siler.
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

/**
 * @brief  PowerShell `-EncodedCommand` parametresi için UTF-16LE baytlarını RFC 4648 Base64'e kodlar.
 * @note   Bu yöntem tırnak, dolar (`$`) ve yeni satır kaçış hatalarını tamamen ortadan kaldırır.
 */
std::wstring EncodeUtf16LeToBase64Wide(std::wstring_view wide_text) {
    static constexpr wchar_t kBase64Table[65] =
        L"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

    const auto* bytes = reinterpret_cast<const uint8_t*>(wide_text.data());
    const size_t byte_len = wide_text.size() * sizeof(wchar_t);

    std::wstring out;
    out.reserve(((byte_len + 2u) / 3u) * 4u);

    size_t i = 0u;
    while (i + 3u <= byte_len) {
        const uint32_t triple = (static_cast<uint32_t>(bytes[i]) << 16u) |
                                (static_cast<uint32_t>(bytes[i + 1u]) << 8u) |
                                static_cast<uint32_t>(bytes[i + 2u]);
        out.push_back(kBase64Table[(triple >> 18u) & 0x3Fu]);
        out.push_back(kBase64Table[(triple >> 12u) & 0x3Fu]);
        out.push_back(kBase64Table[(triple >> 6u) & 0x3Fu]);
        out.push_back(kBase64Table[triple & 0x3Fu]);
        i += 3u;
    }

    const size_t rem = byte_len - i;
    if (rem == 1u) {
        const uint32_t triple = static_cast<uint32_t>(bytes[i]) << 16u;
        out.push_back(kBase64Table[(triple >> 18u) & 0x3Fu]);
        out.push_back(kBase64Table[(triple >> 12u) & 0x3Fu]);
        out.push_back(L'=');
        out.push_back(L'=');
    } else if (rem == 2u) {
        const uint32_t triple = (static_cast<uint32_t>(bytes[i]) << 16u) |
                                (static_cast<uint32_t>(bytes[i + 1u]) << 8u);
        out.push_back(kBase64Table[(triple >> 18u) & 0x3Fu]);
        out.push_back(kBase64Table[(triple >> 12u) & 0x3Fu]);
        out.push_back(kBase64Table[(triple >> 6u) & 0x3Fu]);
        out.push_back(L'=');
    }
    return out;
}

/// @brief Sistemde `powershell.exe` (veya geri dönüş olarak `pwsh.exe`) yolunu bulur.
bool LocatePowerShellExe(fs::path& out_ps_path) {
    std::error_code ec;
    std::wstring sys_dir(MAX_PATH + 1u, L'\0');
    const UINT sys_len = GetSystemDirectoryW(sys_dir.data(), static_cast<UINT>(sys_dir.size()));
    if (sys_len > 0u && sys_len < sys_dir.size()) {
        sys_dir.resize(static_cast<size_t>(sys_len));
        const fs::path win_ps = fs::path(sys_dir) / L"WindowsPowerShell" / L"v1.0" / L"powershell.exe";
        if (fs::exists(win_ps, ec) && fs::is_regular_file(win_ps, ec)) {
            out_ps_path = win_ps;
            return true;
        }
    }

    const std::array<const wchar_t*, 2u> exe_names = {L"powershell.exe", L"pwsh.exe"};
    for (const wchar_t* name : exe_names) {
        std::wstring found(32768u, L'\0');
        const DWORD len = SearchPathW(nullptr, name, nullptr, static_cast<DWORD>(found.size()), found.data(), nullptr);
        if (len > 0u && len < found.size()) {
            found.resize(static_cast<size_t>(len));
            out_ps_path = fs::path(found);
            return true;
        }
    }
    return false;
}

/// @brief `CreateProcessW` ile PowerShell alt sürecini çalıştırır ve çıktıyı yakalar.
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
        out_error = "Hata: PowerShell çıktı borusu (CreatePipe) oluşturulamadı.";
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
        out_error = "Hata: powershell.exe alt süreci başlatılamadı (Win32 kod: " +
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
        out_error = "Hata: PowerShell betiği 60 saniyelik zaman aşımını aştı ve sonlandırıldı.";
        return -6;
    }

    if (!GetExitCodeProcess(proc_handle.Get(), &out_exit_code)) {
        out_error = "Hata: PowerShell çıkış kodu (GetExitCodeProcess) okunamadı.";
        return -5;
    }
    return 0;
}

} // namespace

BOOST_EXTERN_C_BEGIN

int32_t boost_shell_run_ps(const char* ps_utf8, char* out_buf, size_t cap) {
    if (out_buf != nullptr && cap > 0u) {
        out_buf[0] = '\0';
    }
    if (ps_utf8 == nullptr) {
        WriteUtf8Bounded(out_buf, cap, "Hata: ps_utf8 parametresi nullptr olamaz.");
        return -1;
    }

    try {
        const std::string_view ps_sv(ps_utf8);
        std::wstring ps_wide;
        if (!Utf8ToWideStrict(ps_sv, ps_wide)) {
            WriteUtf8Bounded(out_buf, cap, "Hata: PowerShell betiği geçerli UTF-8 kodlamasında değil.");
            return -2;
        }

        fs::path ps_path;
        if (!LocatePowerShellExe(ps_path)) {
            WriteUtf8Bounded(out_buf, cap, "Hata: PowerShell (powershell.exe / pwsh.exe) sistemde bulunamadı.");
            return -3;
        }

        // Türkçe karakterlerin bozulmaması ve PowerShell 5.1 CLIXML ilerleme gürültüsünün bastırılması sağlanır.
        const std::wstring utf8_prologue =
            L"$ProgressPreference = 'SilentlyContinue'; "
            L"[Console]::OutputEncoding = [System.Text.UTF8Encoding]::new($false); "
            L"$OutputEncoding = [System.Text.UTF8Encoding]::new($false);\r\n";
        const std::wstring full_script_wide = utf8_prologue + ps_wide;
        const std::wstring encoded = EncodeUtf16LeToBase64Wide(full_script_wide);

        // Base64 metni 32 KB komut satırı sınırına yaklaşırsa geçici UTF-8 BOM'lu .ps1 dosyası kullanılır.
        if (encoded.size() > 24000u) {
            std::error_code ec;
            const fs::path temp_dir = fs::temp_directory_path(ec);
            const uint64_t seq = g_ps_temp_seq.fetch_add(1ull, std::memory_order_relaxed) + 1ull;
            ScopedTempFile temp_ps1(
                temp_dir / ("boost_ps_" + std::to_string(GetCurrentProcessId()) + "_" + std::to_string(seq) + ".ps1")
            );

            {
                std::ofstream ofs(temp_ps1.Path(), std::ios::binary | std::ios::trunc);
                if (!ofs.is_open()) {
                    WriteUtf8Bounded(out_buf, cap, "Hata: Geçici PowerShell (.ps1) dosyası oluşturulamadı.");
                    return -4;
                }
                // PowerShell 5.1 .ps1 dosyalarını UTF-8 olarak okumak için BOM (EF BB BF) bekler.
                const unsigned char bom[3] = {0xEFu, 0xBBu, 0xBFu};
                ofs.write(reinterpret_cast<const char*>(bom), 3);
                const std::string prologue_utf8 =
                    "$ProgressPreference = 'SilentlyContinue'; "
                    "[Console]::OutputEncoding = [System.Text.UTF8Encoding]::new($false); "
                    "$OutputEncoding = [System.Text.UTF8Encoding]::new($false);\r\n";
                ofs.write(prologue_utf8.data(), static_cast<std::streamsize>(prologue_utf8.size()));
                ofs.write(ps_sv.data(), static_cast<std::streamsize>(ps_sv.size()));
                ofs.flush();
                if (!ofs.good()) {
                    WriteUtf8Bounded(out_buf, cap, "Hata: Geçici PowerShell (.ps1) dosyasına yazılamadı.");
                    return -4;
                }
            }

            const std::wstring cmd_line =
                L"\"" + ps_path.wstring() +
                L"\" -NoProfile -NonInteractive -OutputFormat Text -ExecutionPolicy Bypass -File \"" +
                temp_ps1.Path().wstring() + L"\"";

            std::string captured;
            DWORD exit_code = 1u;
            std::string run_err;
            const int32_t launch_rc = RunSubprocessCapture(ps_path, cmd_line, captured, exit_code, run_err);
            if (launch_rc != 0) {
                WriteUtf8Bounded(out_buf, cap, run_err);
                return launch_rc;
            }
            WriteUtf8Bounded(out_buf, cap, captured);
            return static_cast<int32_t>(exit_code);
        }

        const std::wstring cmd_line =
            L"\"" + ps_path.wstring() +
            L"\" -NoProfile -NonInteractive -OutputFormat Text -ExecutionPolicy Bypass -EncodedCommand " + encoded;

        std::string captured;
        DWORD exit_code = 1u;
        std::string run_err;
        const int32_t launch_rc = RunSubprocessCapture(ps_path, cmd_line, captured, exit_code, run_err);
        if (launch_rc != 0) {
            WriteUtf8Bounded(out_buf, cap, run_err);
            return launch_rc;
        }

        WriteUtf8Bounded(out_buf, cap, captured);
        return static_cast<int32_t>(exit_code);
    } catch (const std::exception& ex) {
        WriteUtf8Bounded(out_buf, cap, std::string("Hata (cmp-ps.dll): ") + ex.what());
        return -99;
    } catch (...) {
        WriteUtf8Bounded(out_buf, cap, "Hata (cmp-ps.dll): Beklenmeyen iç istisna oluştu.");
        return -99;
    }
}

BOOST_EXTERN_C_END
