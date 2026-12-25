/**
 * @file    ide_main.cpp
 * @module  Boost.IDE.Entry (BoostIDE.exe)
 * @purpose Boost masaüstü IDE yürütülebilirinin ince giriş noktasıdır (Thin Entry):
 *          `--self-test`, `--no-splash` ve isteğe bağlı çalışma alanı dizini
 *          argümanlarını UTF-8 olarak ayrıştırır, normal açılışta Windows Media
 *          Foundation açılış animasyonunu (`boost_ide_play_splash_video`) oynatır
 *          ve ardından ana masaüstü IDE döngüsünü (`boost_gui_ide_run`) başlatır.
 *          Sıfır iş mantığı içerir.
 *          Bağımlılıklar: <windows.h>, <shellapi.h>, boost_ide.h.
 */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>

#include "boost_ide.h"

#include <cstdio>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

#if defined(_MSC_VER)
#pragma comment(lib, "shell32.lib")
#endif

namespace {

constexpr char kDefaultSplashVideoUtf8[] = "C:\\Users\\pc\\Downloads\\acilis.mp4";
constexpr int32_t kDefaultSplashMaxDurationMs = 5500;

/**
 * @brief  CommandLineToArgvW ile tahsis edilen geniş argüman dizisini kapsam sonunda
 *         LocalFree ile deterministik serbest bırakan RAII sarmalayıcısı.
 * @note   Sahiplik: Tekil sahiplik; kopyalanamaz.
 */
class ScopedLocalArgv {
public:
    explicit ScopedLocalArgv(LPWSTR* argv) noexcept : m_argv(argv) {}
    ~ScopedLocalArgv() noexcept {
        if (m_argv != nullptr) {
            LocalFree(m_argv);
        }
    }

    ScopedLocalArgv(const ScopedLocalArgv&) = delete;
    ScopedLocalArgv& operator=(const ScopedLocalArgv&) = delete;

    LPWSTR* Get() const noexcept { return m_argv; }

private:
    LPWSTR* m_argv = nullptr;
};

/**
 * @brief  Win32 UTF-16 geniş metnini kayıpsız UTF-8 dizisine çevirir (Türkçe dosya yolları korunur).
 */
std::string WideToUtf8(std::wstring_view wide) {
    if (wide.empty()) {
        return {};
    }
    const int needed = WideCharToMultiByte(
        CP_UTF8,
        0u,
        wide.data(),
        static_cast<int>(wide.size()),
        nullptr,
        0,
        nullptr,
        nullptr
    );
    if (needed <= 0) {
        return {};
    }
    std::string out(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(
        CP_UTF8,
        0u,
        wide.data(),
        static_cast<int>(wide.size()),
        out.data(),
        needed,
        nullptr,
        nullptr
    );
    return out;
}

/**
 * @brief  Komut satırını çözümleyip normal kipte açılış videosunu ve ardından
 *         `boost_gui_ide_run` ana IDE kabuğunu başlatır.
 * @param  fromGuiSubsystem true ise `/SUBSYSTEM:WINDOWS` (wWinMain) girişinden gelindiği
 *                          bildirilir ve gerekirse ebeveyn konsola bağlanılır.
 * @return `boost_gui_ide_run` çıkış kodu (başarıda 0).
 */
int RunIdeEntry(bool fromGuiSubsystem) {
    int argc = 0;
    ScopedLocalArgv argv(CommandLineToArgvW(GetCommandLineW(), &argc));

    bool selfTest = false;
    bool noSplash = false;
    std::string workspaceDirUtf8;

    if (argv.Get() != nullptr) {
        for (int i = 1; i < argc; ++i) {
            const std::wstring_view arg(argv.Get()[i]);
            if (arg == L"--self-test" || arg == L"-self-test") {
                selfTest = true;
            } else if (arg == L"--no-splash" || arg == L"-no-splash") {
                noSplash = true;
            } else if (arg == L"--workspace" && i + 1 < argc) {
                workspaceDirUtf8 = WideToUtf8(argv.Get()[++i]);
            } else if (!arg.empty() && arg[0] != L'-' && workspaceDirUtf8.empty()) {
                workspaceDirUtf8 = WideToUtf8(arg);
            }
        }
    }

    // Yönlendirilmiş (pipe/dosya) stdout/stderr tutamaçlarını korumak için dosya tipi kontrol edilir;
    // aksi halde CONOUT$ yeniden açılışı CI/PowerShell çıktı yakalamasını bozar.
    const auto isStdHandleRedirected = [](DWORD stdHandleId) noexcept -> bool {
        const HANDLE h = GetStdHandle(stdHandleId);
        if (h == nullptr || h == INVALID_HANDLE_VALUE) {
            return false;
        }
        const DWORD fileType = GetFileType(h);
        return fileType == FILE_TYPE_PIPE || fileType == FILE_TYPE_DISK;
    };

    const bool stdoutRedirected = isStdHandleRedirected(STD_OUTPUT_HANDLE);
    const bool stderrRedirected = isStdHandleRedirected(STD_ERROR_HANDLE);

    bool attachedParentConsole = false;
    if (fromGuiSubsystem && (!stdoutRedirected || !stderrRedirected)) {
        if (GetConsoleWindow() == nullptr) {
            attachedParentConsole = (AttachConsole(ATTACH_PARENT_PROCESS) != FALSE);
        }
        if (attachedParentConsole || GetConsoleWindow() != nullptr) {
            if (!stdoutRedirected) {
                FILE* dummyOut = nullptr;
                freopen_s(&dummyOut, "CONOUT$", "w", stdout);
            }
            if (!stderrRedirected) {
                FILE* dummyErr = nullptr;
                freopen_s(&dummyErr, "CONOUT$", "w", stderr);
            }
        }
    }

    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);

    // Etkileşimli kullanıcı açılışında önce çerçevesiz Media Foundation açılış animasyonu oynatılır;
    // video bulunamazsa yerel resources/ yedeği denenir, yine yoksa doğrudan ana IDE penceresine geçilir.
    if (!selfTest && !noSplash) {
        std::string splashPathUtf8(kDefaultSplashVideoUtf8);
        std::error_code ec;
        if (!std::filesystem::is_regular_file(L"C:\\Users\\pc\\Downloads\\acilis.mp4", ec)) {
            wchar_t exeBuf[MAX_PATH] = {};
            const DWORD exeLen = GetModuleFileNameW(nullptr, exeBuf, MAX_PATH);
            if (exeLen > 0u && exeLen < MAX_PATH) {
                const std::filesystem::path exeDir = std::filesystem::path(exeBuf).parent_path();
                const std::filesystem::path localCand = exeDir / L"resources" / L"acilis.mp4";
                const std::filesystem::path parentCand = exeDir.parent_path() / L"resources" / L"acilis.mp4";
                ec.clear();
                if (std::filesystem::is_regular_file(localCand, ec)) {
                    splashPathUtf8 = WideToUtf8(localCand.wstring());
                } else {
                    ec.clear();
                    if (std::filesystem::is_regular_file(parentCand, ec)) {
                        splashPathUtf8 = WideToUtf8(parentCand.wstring());
                    }
                }
            }
        }
        (void)boost_ide_play_splash_video(splashPathUtf8.c_str(), kDefaultSplashMaxDurationMs, 0);
    }

    const char* wsPtr = workspaceDirUtf8.empty() ? nullptr : workspaceDirUtf8.c_str();
    const int32_t rc = boost_gui_ide_run(wsPtr, selfTest ? 1 : 0);

    std::fflush(stdout);
    std::fflush(stderr);
    if (attachedParentConsole) {
        FreeConsole();
    }
    return static_cast<int>(rc);
}

} // namespace

/**
 * @brief  Windows `/SUBSYSTEM:WINDOWS` giriş noktası (çift tıklamada konsolsuz açılış).
 */
int WINAPI wWinMain(
    HINSTANCE hInstance,
    HINSTANCE hPrevInstance,
    PWSTR lpCmdLine,
    int nShowCmd
) {
    (void)hInstance;
    (void)hPrevInstance;
    (void)lpCmdLine;
    (void)nShowCmd;
    return RunIdeEntry(true);
}

/**
 * @brief  Konsol alt sistemi (`/SUBSYSTEM:CONSOLE`) uyumlu giriş noktası; her iki
 *         CMake alt sistem yapılandırmasıyla ek bayrak gerektirmeden bağlanır.
 */
int main(int argc, char** argv) {
    (void)argc;
    (void)argv;
    return RunIdeEntry(false);
}
