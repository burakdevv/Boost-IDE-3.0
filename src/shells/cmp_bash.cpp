/**
 * @file    cmp_bash.cpp
 * @module  Boost.Shells (cmp-bash.dll)
 * @purpose Git Bash (`bash.exe`) kabuğunu izole Win32 alt sürecinde (`CreateProcessW`)
 *          ve RAII boru tutamaçlarıyla (`ScopedHandle`) çalıştırarak birleşik stdout/stderr
 *          çıktısını ve çıkış kodunu C-ABI sınırından güvenli biçimde döndürür.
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

/// @brief Bellek taşmasını önlemek için tek süreçte yakalanacak azami çıktı boyutu (4 MB).
constexpr size_t kMaxCapturedBytes = 4u * 1024u * 1024u;

/// @brief Alt süreç tamamlanma bekleme üst sınırı (60 saniye).
constexpr DWORD kProcessWaitTimeoutMs = 60000u;

/// @brief Geçici betik dosyalarında eşzamanlı isim çakışmasını önleyen atomik sayaç.
std::atomic<uint64_t> g_bash_temp_seq{0ull};

/**
 * @brief  Win32 `HANDLE` kaynağını kapsam çıkışında deterministik kapatan RAII sarmalayıcı.
 * @note   Sahiplik: Tekil sahiplik; kopyalama kapalıdır. Boru ve süreç tutamaç sızıntısını engeller.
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
 * @brief  Büyük Bash betikleri için açılan geçici `.sh` dosyasını kapsam çıkışında otomatik siler.
 * @note   Sahiplik: Dosya yaşam döngüsünü yönetir; istisna/hata yolunda disk artığı bırakmaz.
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

/// @brief Çıkış tamponuna çok baytlı UTF-8 karakterlerini bölmeden güvenli kopyalama yapar.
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

/// @brief UTF-8 metni katı doğrulamayla (`MB_ERR_INVALID_CHARS`) Windows UTF-16 biçimine çevirir.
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

/// @brief Windows `CommandLineToArgvW` kurallarına göre argümanı çift tırnak ve kaçışla korur.
std::wstring QuoteWin32Arg(std::wstring_view arg) {
    std::wstring out;
    out.reserve(arg.size() + 4u);
    out.push_back(L'"');

    size_t backslashes = 0u;
    for (wchar_t ch : arg) {
        if (ch == L'\\') {
            ++backslashes;
        } else if (ch == L'"') {
            // Tırnaktan önceki her ters eğik çizgi çiftlenir ve tırnak kaçırılır.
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
    // Kapanış tırnağı öncesi bekleyen ters eğik çizgiler çiftlenir (`\"` tuzağını önler).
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

/// @brief Bir yolun Windows System32 WSL `bash.exe` köprüsü olup olmadığını denetler.
bool IsWslSystem32Bash(const fs::path& candidate) {
    std::wstring lower = candidate.wstring();
    std::transform(lower.begin(), lower.end(), lower.begin(), [](wchar_t ch) {
        return (ch >= L'A' && ch <= L'Z') ? static_cast<wchar_t>(ch - L'A' + L'a') : ch;
    });
    return lower.find(L"\\system32\\bash.exe") != std::wstring::npos;
}

/**
 * @brief  Sistemde kurulu Git Bash (`bash.exe`) ikilisini öncelik sırasıyla konumlandırır.
 * @note   WSL `System32\bash.exe` başlatıcısı dağıtım yoksa takılabileceği için önce
 *         bilinen Git for Windows ve MSYS2 dizinleri aranır.
 */
bool LocateGitBash(fs::path& out_bash_path) {
    std::error_code ec;
    std::vector<fs::path> candidates = {
        L"C:\\Program Files\\Git\\bin\\bash.exe",
        L"C:\\Program Files\\Git\\usr\\bin\\bash.exe",
        L"C:\\Program Files (x86)\\Git\\bin\\bash.exe",
        L"C:\\Program Files (x86)\\Git\\usr\\bin\\bash.exe",
        L"C:\\msys64\\usr\\bin\\bash.exe"
    };

    std::wstring env_val;
    if (ReadEnvWide(L"LOCALAPPDATA", env_val)) {
        candidates.push_back(fs::path(env_val) / L"Programs" / L"Git" / L"bin" / L"bash.exe");
        candidates.push_back(fs::path(env_val) / L"Programs" / L"Git" / L"usr" / L"bin" / L"bash.exe");
    }
    if (ReadEnvWide(L"ProgramW6432", env_val)) {
        candidates.push_back(fs::path(env_val) / L"Git" / L"bin" / L"bash.exe");
    }

    for (const fs::path& cand : candidates) {
        if (fs::exists(cand, ec) && fs::is_regular_file(cand, ec)) {
            out_bash_path = cand;
            return true;
        }
    }

    std::wstring found(32768u, L'\0');
    const DWORD len = SearchPathW(nullptr, L"bash.exe", nullptr, static_cast<DWORD>(found.size()), found.data(), nullptr);
    if (len > 0u && len < found.size()) {
        found.resize(static_cast<size_t>(len));
        const fs::path path_cand(found);
        if (!IsWslSystem32Bash(path_cand) && fs::exists(path_cand, ec)) {
            out_bash_path = path_cand;
            return true;
        }
    }
    return false;
}

/**
 * @brief  `CreateProcessW` + `ScopedHandle` boru okuma ile Bash alt sürecini çalıştırır.
 * @param  app_path      Çalıştırılacak `bash.exe` tam yolu.
 * @param  command_line  Tam UTF-16 komut satırı.
 * @param  out_output    Yakalanan birleşik stdout/stderr çıktısı.
 * @param  out_exit_code Alt sürecin dönüş kodu.
 * @param  out_error     Süreç başlatma/zaman aşımı hata açıklaması.
 */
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
        out_error = "Hata: Bash çıktı borusu (CreatePipe) oluşturulamadı.";
        return -4;
    }

    // Okuma ucu miras bırakılmaz; aksi halde alt süreç bitse bile ReadFile EOF almaz.
    SetHandleInformation(read_pipe.Get(), HANDLE_FLAG_INHERIT, 0u);

    // Etkileşimsiz çalışmada stdin kilitlenmesini önlemek için NUL aygıtı bağlanır.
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

    // Ebeveyn yazma ve NUL tutamaçları derhal kapatılarak boru yaşam döngüsü alt sürece devredilir.
    write_pipe.Reset();
    nul_in.Reset();

    if (!started) {
        out_error = "Hata: Git Bash alt süreci başlatılamadı (Win32 kod: " +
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
        // Limit aşılırsa boru boşaltılmaya devam edilerek alt sürecin kilitlenmesi engellenir.
    }

    const DWORD wait_rc = WaitForSingleObject(proc_handle.Get(), kProcessWaitTimeoutMs);
    if (wait_rc == WAIT_TIMEOUT) {
        TerminateProcess(proc_handle.Get(), 124u);
        out_error = "Hata: Git Bash komutu 60 saniyelik zaman aşımını aştı ve sonlandırıldı.";
        return -6;
    }

    if (!GetExitCodeProcess(proc_handle.Get(), &out_exit_code)) {
        out_error = "Hata: Git Bash çıkış kodu (GetExitCodeProcess) okunamadı.";
        return -5;
    }
    return 0;
}

} // namespace

BOOST_EXTERN_C_BEGIN

int32_t boost_shell_run_bash(const char* script_utf8, char* out_buf, size_t cap) {
    if (out_buf != nullptr && cap > 0u) {
        out_buf[0] = '\0';
    }
    if (script_utf8 == nullptr) {
        WriteUtf8Bounded(out_buf, cap, "Hata: script_utf8 parametresi nullptr olamaz.");
        return -1;
    }

    try {
        const std::string_view script_sv(script_utf8);
        std::wstring script_wide;
        if (!Utf8ToWideStrict(script_sv, script_wide)) {
            WriteUtf8Bounded(out_buf, cap, "Hata: Bash betiği geçerli UTF-8 kodlamasında değil.");
            return -2;
        }

        fs::path bash_path;
        if (!LocateGitBash(bash_path)) {
            WriteUtf8Bounded(
                out_buf,
                cap,
                "Hata: Git Bash (bash.exe) sistemde bulunamadı. Git for Windows kurulu olduğundan emin olun."
            );
            return -3;
        }

        std::wstring cmd_line;

        // Komut satırı sınırı (32 KB) yaklaşan büyük betikler güvenli geçici .sh dosyasından çalıştırılır.
        if (script_wide.size() > 24000u) {
            std::error_code ec;
            const fs::path temp_dir = fs::temp_directory_path(ec);
            const uint64_t seq = g_bash_temp_seq.fetch_add(1ull, std::memory_order_relaxed) + 1ull;
            ScopedTempFile temp_script(
                temp_dir / ("boost_bash_" + std::to_string(GetCurrentProcessId()) + "_" + std::to_string(seq) + ".sh")
            );
            {
                std::ofstream ofs(temp_script.Path(), std::ios::binary | std::ios::trunc);
                if (!ofs.is_open()) {
                    WriteUtf8Bounded(out_buf, cap, "Hata: Geçici Bash betik dosyası oluşturulamadı.");
                    return -4;
                }
                ofs.write(script_sv.data(), static_cast<std::streamsize>(script_sv.size()));
                ofs.flush();
                if (!ofs.good()) {
                    WriteUtf8Bounded(out_buf, cap, "Hata: Geçici Bash betik dosyasına yazılamadı.");
                    return -4;
                }
            }
            // MSYS/Git Bash yol ayrıştırıcısı için ileri eğik çizgi kullanılır.
            std::wstring posix_friendly = temp_script.Path().wstring();
            std::replace(posix_friendly.begin(), posix_friendly.end(), L'\\', L'/');
            cmd_line = QuoteWin32Arg(bash_path.wstring()) + L" " + QuoteWin32Arg(posix_friendly);

            std::string captured;
            DWORD exit_code = 1u;
            std::string run_err;
            const int32_t launch_rc = RunSubprocessCapture(bash_path, cmd_line, captured, exit_code, run_err);
            if (launch_rc != 0) {
                WriteUtf8Bounded(out_buf, cap, run_err);
                return launch_rc;
            }
            WriteUtf8Bounded(out_buf, cap, captured);
            return static_cast<int32_t>(exit_code);
        }

        cmd_line = QuoteWin32Arg(bash_path.wstring()) + L" -c " + QuoteWin32Arg(script_wide);

        std::string captured;
        DWORD exit_code = 1u;
        std::string run_err;
        const int32_t launch_rc = RunSubprocessCapture(bash_path, cmd_line, captured, exit_code, run_err);
        if (launch_rc != 0) {
            WriteUtf8Bounded(out_buf, cap, run_err);
            return launch_rc;
        }

        WriteUtf8Bounded(out_buf, cap, captured);
        return static_cast<int32_t>(exit_code);
    } catch (const std::exception& ex) {
        WriteUtf8Bounded(out_buf, cap, std::string("Hata (cmp-bash.dll): ") + ex.what());
        return -99;
    } catch (...) {
        WriteUtf8Bounded(out_buf, cap, "Hata (cmp-bash.dll): Beklenmeyen iç istisna oluştu.");
        return -99;
    }
}

BOOST_EXTERN_C_END
