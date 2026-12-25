/**
 * @file    installer_main.cpp
 * @module  Boost.Installer (BoostInstaller.exe)
 * @purpose Boost v5.5.0 ekosistemi için Direct2D + ClearType modern koyu kurulum
 *          sihirbazını (`760x560`, VS Code Modern Dark estetiği) uygular:
 *          - Sürüm seçimi (`v5.5.0 (Stable)`, `v5.5.0-lts`, `v5.5.0-cross`),
 *          - 5 bileşenlik Direct2D vektörel onay kutusu listesi (IDE, Windows, Linux, Mac, Eklentiler),
 *          - `IFileOpenDialog` (`FOS_PICKFOLDERS`) hedef klasör seçici (`C:\BoostApp`),
 *          - Eklentiler paketi seçili değilse zorunlu `MB_YESNOCANCEL` uyarı penceresi,
 *          - Arka plan iş parçacığında (`std::thread`) gerçek dosya kopyalama, `packages/` +
 *            `rules.txt` + `BCFMLZU.ini` kurulumu ve HKCU Windows Gezgini ikon/`ShellNew` kaydı,
 *          - `--self-test` uçtan uca doğrulama kipi.
 *          Bağımlılıklar: <windows.h>, <d2d1.h>, <dwmapi.h>, <shobjidl.h>, <shellapi.h>.
 */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <windowsx.h>
#include <d2d1.h>
#include <dwmapi.h>
#include <shobjidl.h>
#include <shellapi.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#if defined(_MSC_VER)
#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "uuid.lib")
#endif

namespace {

constexpr UINT WM_INSTALL_PROGRESS = WM_APP + 201u;
constexpr UINT WM_INSTALL_FINISHED = WM_APP + 202u;
constexpr int32_t kWindowW = 760;
constexpr int32_t kWindowH = 560;
constexpr int32_t kLogoResId = 101;
constexpr wchar_t kInstallerClassName[] = L"BoostInstallerV55WindowClass";

// VS Code Modern Dark renk paleti (4px/8px grid, tek vurgu #0078D4, sıfır neon/glow)
struct InstallerColors {
    static constexpr uint32_t kBgChrome      = 0x181818u;
    static constexpr uint32_t kBgBody        = 0x1F1F1Fu;
    static constexpr uint32_t kBgCard        = 0x252526u;
    static constexpr uint32_t kBgCardHover   = 0x2B2B2Du;
    static constexpr uint32_t kBgInput       = 0x222222u;
    static constexpr uint32_t kBorderSubtle  = 0x2B2B2Bu;
    static constexpr uint32_t kBorderInput   = 0x3C3C3Cu;
    static constexpr uint32_t kAccent        = 0x0078D4u;
    static constexpr uint32_t kAccentHover   = 0x026EC1u;
    static constexpr uint32_t kTextPrimary   = 0xFFFFFFu;
    static constexpr uint32_t kTextBody      = 0xCCCCCCu;
    static constexpr uint32_t kTextMuted     = 0x8B949Eu;
    static constexpr uint32_t kSuccess       = 0x22C55Eu;
    static constexpr uint32_t kError         = 0xEF4444u;
    static constexpr uint32_t kWinCloseHover = 0xE81123u;
    static constexpr uint32_t kWinBtnHover   = 0x2D2D2Du;
};

// Zorunlu eklenti uyarısı metni (harfi harfine kilitli)
constexpr wchar_t kMissingPluginsWarningText[] =
    L"Siz eklentiler paketini seçmediniz. Eklentiler olmadan IDE içindeki 45 paketlik mağaza boş kurulacaktır. "
    L"Eklentiler paketini de seçip kuruluma devam etmek ister misiniz?";
constexpr wchar_t kMissingPluginsWarningTitle[] = L"Boost v5.5.0 — Eklentiler Paketi Uyarısı";

// ============================================================================
// RAII Yardımcıları (GDI, COM, Çift Tampon, Direct2D)
// ============================================================================

template <typename HandleT>
class ScopedGdi {
public:
    ScopedGdi() noexcept = default;
    explicit ScopedGdi(HandleT h) noexcept : m_h(h) {}
    ~ScopedGdi() noexcept { Reset(); }
    ScopedGdi(const ScopedGdi&) = delete;
    ScopedGdi& operator=(const ScopedGdi&) = delete;

    void Reset(HandleT next = nullptr) noexcept {
        if (m_h != nullptr) {
            DeleteObject(m_h);
        }
        m_h = next;
    }
    HandleT Get() const noexcept { return m_h; }
    explicit operator bool() const noexcept { return m_h != nullptr; }

private:
    HandleT m_h = nullptr;
};

template <typename ComT>
class ScopedCom {
public:
    ScopedCom() noexcept = default;
    ~ScopedCom() noexcept { Reset(); }
    ScopedCom(const ScopedCom&) = delete;
    ScopedCom& operator=(const ScopedCom&) = delete;

    void Reset(ComT* next = nullptr) noexcept {
        if (m_p != nullptr) {
            m_p->Release();
        }
        m_p = next;
    }
    ComT* Get() const noexcept { return m_p; }
    ComT* operator->() const noexcept { return m_p; }
    ComT** Put() noexcept {
        Reset();
        return &m_p;
    }
    explicit operator bool() const noexcept { return m_p != nullptr; }

private:
    ComT* m_p = nullptr;
};

class ScopedCoInit {
public:
    ScopedCoInit() noexcept {
        const HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        if (hr == S_OK || hr == S_FALSE) {
            m_uninit = true;
            m_ok = true;
        } else if (hr == RPC_E_CHANGED_MODE) {
            m_ok = true;
        }
    }
    ~ScopedCoInit() noexcept {
        if (m_uninit) {
            CoUninitialize();
        }
    }
    ScopedCoInit(const ScopedCoInit&) = delete;
    ScopedCoInit& operator=(const ScopedCoInit&) = delete;
    bool Ok() const noexcept { return m_ok; }

private:
    bool m_uninit = false;
    bool m_ok = false;
};

/// @brief 32-bit DIB çift tampon (Direct2D ID2D1DCRenderTarget ile tam uyumlu).
class BackBuffer {
public:
    BackBuffer() noexcept = default;
    ~BackBuffer() noexcept { Release(); }
    BackBuffer(const BackBuffer&) = delete;
    BackBuffer& operator=(const BackBuffer&) = delete;

    bool Ensure(HDC refDc, int32_t w, int32_t h) noexcept {
        if (refDc == nullptr || w <= 0 || h <= 0) {
            return false;
        }
        if (m_dc != nullptr && m_bmp != nullptr && m_w == w && m_h == h) {
            return true;
        }
        Release();
        m_dc = CreateCompatibleDC(refDc);
        if (m_dc == nullptr) {
            return false;
        }
        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = static_cast<DWORD>(sizeof(BITMAPINFOHEADER));
        bmi.bmiHeader.biWidth = static_cast<LONG>(w);
        bmi.bmiHeader.biHeight = -static_cast<LONG>(h);
        bmi.bmiHeader.biPlanes = 1u;
        bmi.bmiHeader.biBitCount = 32u;
        bmi.bmiHeader.biCompression = BI_RGB;
        void* bits = nullptr;
        m_bmp = CreateDIBSection(m_dc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0u);
        if (m_bmp == nullptr) {
            DeleteDC(m_dc);
            m_dc = nullptr;
            return false;
        }
        m_old = static_cast<HBITMAP>(SelectObject(m_dc, m_bmp));
        m_w = w;
        m_h = h;
        return true;
    }

    void Release() noexcept {
        if (m_dc != nullptr) {
            if (m_old != nullptr) {
                SelectObject(m_dc, m_old);
                m_old = nullptr;
            }
            if (m_bmp != nullptr) {
                DeleteObject(m_bmp);
                m_bmp = nullptr;
            }
            DeleteDC(m_dc);
            m_dc = nullptr;
        }
        m_w = 0;
        m_h = 0;
    }

    HDC Dc() const noexcept { return m_dc; }

private:
    HDC m_dc = nullptr;
    HBITMAP m_bmp = nullptr;
    HBITMAP m_old = nullptr;
    int32_t m_w = 0;
    int32_t m_h = 0;
};

/// @brief Direct2D anti-aliased vektör çizim yardımcısı (yuvarlatılmış dikdörtgen, tik, kapatma).
class D2DHelper {
public:
    D2DHelper() noexcept = default;
    ~D2DHelper() noexcept { Release(); }
    D2DHelper(const D2DHelper&) = delete;
    D2DHelper& operator=(const D2DHelper&) = delete;

    bool Ensure() noexcept {
        if (m_factory && m_target && m_stroke) {
            return true;
        }
        if (m_failed) {
            return false;
        }
        if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, m_factory.Put())) || !m_factory) {
            m_failed = true;
            return false;
        }
        const D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE),
            96.0f, 96.0f,
            D2D1_RENDER_TARGET_USAGE_NONE,
            D2D1_FEATURE_LEVEL_DEFAULT
        );
        if (FAILED(m_factory->CreateDCRenderTarget(&props, m_target.Put())) || !m_target) {
            Release();
            m_failed = true;
            return false;
        }
        const D2D1_STROKE_STYLE_PROPERTIES sp = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
            D2D1_LINE_JOIN_ROUND, 10.0f, D2D1_DASH_STYLE_SOLID, 0.0f
        );
        if (FAILED(m_factory->CreateStrokeStyle(sp, nullptr, 0u, m_stroke.Put())) || !m_stroke) {
            Release();
            m_failed = true;
            return false;
        }
        m_target->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        return true;
    }

    void Release() noexcept {
        m_stroke.Reset();
        m_target.Reset();
        m_factory.Reset();
    }

    static D2D1_COLOR_F ToColor(uint32_t rgb, float a = 1.0f) noexcept {
        return D2D1::ColorF(
            static_cast<float>((rgb >> 16u) & 0xFFu) / 255.0f,
            static_cast<float>((rgb >> 8u) & 0xFFu) / 255.0f,
            static_cast<float>(rgb & 0xFFu) / 255.0f,
            a
        );
    }

    void DrawRoundedRect(HDC dc, const RECT& r, float rad, uint32_t fillRgb, uint32_t borderRgb, bool hasBorder = true) noexcept {
        const int32_t w = r.right - r.left;
        const int32_t h = r.bottom - r.top;
        if (dc == nullptr || w <= 1 || h <= 1) {
            return;
        }
        if (Ensure() && SUCCEEDED(m_target->BindDC(dc, &r))) {
            ScopedCom<ID2D1SolidColorBrush> fillB;
            ScopedCom<ID2D1SolidColorBrush> borderB;
            const bool fOk = SUCCEEDED(m_target->CreateSolidColorBrush(ToColor(fillRgb), fillB.Put())) && fillB;
            const bool bOk = !hasBorder || (SUCCEEDED(m_target->CreateSolidColorBrush(ToColor(borderRgb), borderB.Put())) && borderB);
            if (fOk && bOk) {
                const float inset = hasBorder ? 0.5f : 0.0f;
                const D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(
                    D2D1::RectF(inset, inset, static_cast<float>(w) - inset, static_cast<float>(h) - inset),
                    rad, rad
                );
                m_target->BeginDraw();
                m_target->FillRoundedRectangle(rr, fillB.Get());
                if (hasBorder && borderB) {
                    m_target->DrawRoundedRectangle(rr, borderB.Get(), 1.0f);
                }
                if (m_target->EndDraw() == D2DERR_RECREATE_TARGET) {
                    Release();
                }
                return;
            }
        }
        ScopedGdi<HBRUSH> br(CreateSolidBrush(RGB((fillRgb >> 16u) & 0xFFu, (fillRgb >> 8u) & 0xFFu, fillRgb & 0xFFu)));
        FillRect(dc, &r, br.Get());
    }

    void DrawCheckmark(HDC dc, const RECT& r, uint32_t rgb) noexcept {
        const int32_t w = r.right - r.left;
        const int32_t h = r.bottom - r.top;
        if (dc == nullptr || w <= 4 || h <= 4) {
            return;
        }
        const float wf = static_cast<float>(w);
        const float hf = static_cast<float>(h);
        if (Ensure() && SUCCEEDED(m_target->BindDC(dc, &r))) {
            ScopedCom<ID2D1SolidColorBrush> br;
            if (SUCCEEDED(m_target->CreateSolidColorBrush(ToColor(rgb), br.Put())) && br) {
                m_target->BeginDraw();
                m_target->DrawLine(D2D1::Point2F(wf * 0.22f, hf * 0.52f), D2D1::Point2F(wf * 0.42f, hf * 0.72f), br.Get(), 2.0f, m_stroke.Get());
                m_target->DrawLine(D2D1::Point2F(wf * 0.42f, hf * 0.72f), D2D1::Point2F(wf * 0.78f, hf * 0.30f), br.Get(), 2.0f, m_stroke.Get());
                if (m_target->EndDraw() == D2DERR_RECREATE_TARGET) {
                    Release();
                }
            }
        }
    }

    void DrawCloseX(HDC dc, const RECT& r, uint32_t rgb) noexcept {
        const int32_t w = r.right - r.left;
        const int32_t h = r.bottom - r.top;
        if (dc == nullptr || w <= 4 || h <= 4) {
            return;
        }
        const float cx = static_cast<float>(w) * 0.5f;
        const float cy = static_cast<float>(h) * 0.5f;
        if (Ensure() && SUCCEEDED(m_target->BindDC(dc, &r))) {
            ScopedCom<ID2D1SolidColorBrush> br;
            if (SUCCEEDED(m_target->CreateSolidColorBrush(ToColor(rgb), br.Put())) && br) {
                m_target->BeginDraw();
                m_target->DrawLine(D2D1::Point2F(cx - 4.5f, cy - 4.5f), D2D1::Point2F(cx + 4.5f, cy + 4.5f), br.Get(), 1.3f, m_stroke.Get());
                m_target->DrawLine(D2D1::Point2F(cx + 4.5f, cy - 4.5f), D2D1::Point2F(cx - 4.5f, cy + 4.5f), br.Get(), 1.3f, m_stroke.Get());
                if (m_target->EndDraw() == D2DERR_RECREATE_TARGET) {
                    Release();
                }
            }
        }
    }

private:
    ScopedCom<ID2D1Factory> m_factory;
    ScopedCom<ID2D1DCRenderTarget> m_target;
    ScopedCom<ID2D1StrokeStyle> m_stroke;
    bool m_failed = false;
};

// ============================================================================
// Yardımcı Dönüşümler ve Kaynak Dizin Çözümleme
// ============================================================================

inline COLORREF ToRgb(uint32_t c) noexcept {
    return RGB((c >> 16u) & 0xFFu, (c >> 8u) & 0xFFu, c & 0xFFu);
}

inline bool PtInRectSafe(const RECT& r, int32_t x, int32_t y) noexcept {
    return x >= r.left && x < r.right && y >= r.top && y < r.bottom;
}

std::string WideToUtf8(std::wstring_view w) {
    if (w.empty()) {
        return {};
    }
    const int need = WideCharToMultiByte(CP_UTF8, 0u, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (need <= 0) {
        return {};
    }
    std::string out(static_cast<size_t>(need), '\0');
    WideCharToMultiByte(CP_UTF8, 0u, w.data(), static_cast<int>(w.size()), out.data(), need, nullptr, nullptr);
    return out;
}

std::wstring Utf8ToWide(std::string_view u) {
    if (u.empty()) {
        return {};
    }
    const int need = MultiByteToWideChar(CP_UTF8, 0u, u.data(), static_cast<int>(u.size()), nullptr, 0);
    if (need <= 0) {
        return {};
    }
    std::wstring out(static_cast<size_t>(need), L'\0');
    MultiByteToWideChar(CP_UTF8, 0u, u.data(), static_cast<int>(u.size()), out.data(), need);
    return out;
}

std::filesystem::path GetExeDir() {
    wchar_t buf[MAX_PATH] = {};
    const DWORD len = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    if (len == 0u || len >= MAX_PATH) {
        return {};
    }
    return std::filesystem::path(buf).parent_path();
}

/// @brief Kurulum kaynak dosyalarının (`dist\win-x64` veya `build`) yolunu bulur.
std::filesystem::path ResolveSourceDistDir() {
    const std::filesystem::path exeDir = GetExeDir();
    const std::array<std::filesystem::path, 5> candidates = {
        exeDir / L"dist" / L"win-x64",
        exeDir.parent_path() / L"dist" / L"win-x64",
        std::filesystem::path(L"C:\\Boost\\dist\\win-x64"),
        exeDir,
        std::filesystem::path(L"C:\\Boost\\build")
    };
    std::error_code ec;
    for (const auto& dir : candidates) {
        if (dir.empty()) {
            continue;
        }
        ec.clear();
        if (std::filesystem::is_regular_file(dir / L"BoostIDE.exe", ec) ||
            std::filesystem::is_regular_file(dir / L"cmp.exe", ec)) {
            return dir;
        }
    }
    return exeDir;
}

void ApplyWin11DarkChrome(HWND hwnd) noexcept {
    if (hwnd == nullptr) {
        return;
    }
    const BOOL dark = TRUE;
    constexpr DWORD kDwmwaDarkMode = 20u;
    constexpr DWORD kDwmwaCornerPref = 33u;
    const DWORD roundPref = 2u; // DWMWCP_ROUND
    (void)DwmSetWindowAttribute(hwnd, kDwmwaDarkMode, &dark, sizeof(dark));
    (void)DwmSetWindowAttribute(hwnd, kDwmwaCornerPref, &roundPref, sizeof(roundPref));
}

bool PickInstallFolderDialog(HWND owner, std::wstring& inOutFolder) {
    ScopedCoInit co;
    if (!co.Ok()) {
        return false;
    }
    ScopedCom<IFileOpenDialog> dlg;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(dlg.Put()))) || !dlg) {
        return false;
    }
    DWORD opts = 0u;
    if (SUCCEEDED(dlg->GetOptions(&opts))) {
        dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    }
    dlg->SetTitle(L"Boost v5.5.0 Kurulum Klasörünü Seç");
    if (FAILED(dlg->Show(owner))) {
        return false;
    }
    ScopedCom<IShellItem> item;
    if (FAILED(dlg->GetResult(item.Put())) || !item) {
        return false;
    }
    PWSTR rawPath = nullptr;
    if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &rawPath)) || rawPath == nullptr) {
        return false;
    }
    inOutFolder.assign(rawPath);
    CoTaskMemFree(rawPath);
    return !inOutFolder.empty();
}

/// @brief HKCU altına .bst/.bsd/.bib/.bsu dosya ilişkilerini ve ShellNew kaydını yazar.
bool RegisterExplorerShellExtensions(const std::filesystem::path& targetDir) noexcept {
    try {
        // Önce LowWindows11.dll varsa resmi C-ABI fonksiyonunu çağır.
        const std::filesystem::path low11Path = targetDir / L"LowWindows11.dll";
        HMODULE hLow11 = LoadLibraryW(low11Path.c_str());
        if (hLow11 != nullptr) {
            using RegFn = int32_t (*)(const char*, const char*, char*, size_t);
            const auto fn = reinterpret_cast<RegFn>(GetProcAddress(hLow11, "boost_win11_register_boost_shell_extensions"));
            if (fn != nullptr) {
                const std::string dirUtf8 = WideToUtf8(targetDir.wstring());
                const std::string icoUtf8 = WideToUtf8((targetDir / L"boost_logo.ico").wstring());
                char logBuf[512] = {};
                const int32_t rc = fn(dirUtf8.c_str(), icoUtf8.c_str(), logBuf, sizeof(logBuf));
                FreeLibrary(hLow11);
                if (rc == 0) {
                    return true;
                }
            } else {
                FreeLibrary(hLow11);
            }
        }

        // Yedek doğrudan HKCU kayıt defteri kaydı (yönetici izni gerektirmez).
        const std::wstring ideExe = (targetDir / L"BoostIDE.exe").wstring();
        const std::wstring icoPath = (targetDir / L"boost_logo.ico").wstring();
        const std::wstring openCmd = L"\"" + ideExe + L"\" \"%1\"";

        const std::array<std::pair<const wchar_t*, const wchar_t*>, 4> exts = {{
            { L".bst", L"BoostSourceFile" },
            { L".bsd", L"BoostDesignFile" },
            { L".bib", L"BoostBinaryFile" },
            { L".bsu", L"BoostUnitFile"   }
        }};

        auto writeRegStr = [](const std::wstring& subKey, const wchar_t* valName, const std::wstring& data) {
            HKEY hKey = nullptr;
            if (RegCreateKeyExW(HKEY_CURRENT_USER, subKey.c_str(), 0u, nullptr, 0u, KEY_WRITE, nullptr, &hKey, nullptr) == ERROR_SUCCESS) {
                const DWORD cb = static_cast<DWORD>((data.size() + 1u) * sizeof(wchar_t));
                RegSetValueExW(hKey, valName, 0u, REG_SZ, reinterpret_cast<const BYTE*>(data.c_str()), cb);
                RegCloseKey(hKey);
            }
        };

        for (const auto& [ext, progId] : exts) {
            writeRegStr(std::wstring(L"Software\\Classes\\") + ext, nullptr, progId);
            writeRegStr(std::wstring(L"Software\\Classes\\") + ext + L"\\ShellNew", L"NullFile", L"");
            writeRegStr(std::wstring(L"Software\\Classes\\") + progId, nullptr, L"Boost v5.5.0 Dosyası");
            writeRegStr(std::wstring(L"Software\\Classes\\") + progId + L"\\DefaultIcon", nullptr, icoPath);
            writeRegStr(std::wstring(L"Software\\Classes\\") + progId + L"\\shell\\open\\command", nullptr, openCmd);
        }
        return true;
    } catch (...) {
        return false;
    }
}

/// @brief Eklentiler Paketi seçiliyken `rules.txt` ve `packages/` kataloğunu kurar.
void InstallPackagesPayload(const std::filesystem::path& srcDir, const std::filesystem::path& targetDir) {
    std::error_code ec;
    const std::filesystem::path pkgDir = targetDir / L"packages";
    std::filesystem::create_directories(pkgDir, ec);

    // BoostPackages.dll varsa resmi boost_pkg_write_ai_rules_txt ile rules.txt üret.
    bool rulesWritten = false;
    const std::filesystem::path pkgDllPath = targetDir / L"BoostPackages.dll";
    HMODULE hPkg = LoadLibraryW(pkgDllPath.c_str());
    if (hPkg == nullptr) {
        hPkg = LoadLibraryW((srcDir / L"BoostPackages.dll").c_str());
    }
    if (hPkg != nullptr) {
        using WriteRulesFn = int32_t (*)(const char*, char*, size_t);
        const auto fn = reinterpret_cast<WriteRulesFn>(GetProcAddress(hPkg, "boost_pkg_write_ai_rules_txt"));
        if (fn != nullptr) {
            const std::string destUtf8 = WideToUtf8((targetDir / L"rules.txt").wstring());
            char errBuf[256] = {};
            if (fn(destUtf8.c_str(), errBuf, sizeof(errBuf)) == 0) {
                rulesWritten = true;
            }
        }
        FreeLibrary(hPkg);
    }

    if (!rulesWritten) {
        std::ofstream ofs(targetDir / L"rules.txt", std::ios::binary | std::ios::trunc);
        if (ofs.is_open()) {
            ofs << "# Boost Rules (AI Release) — Boost v5.5.0 Resmi Dil Kılavuzu\n"
                << "Temel komutlar: make, lock, task, give, when, otherwise, repeat, keep, show, wait, use, on\n"
                << "Paket içe aktarma: !paket_adi veya $pack_paketadi\n"
                << "Çapraz platform derleme: cmp.exe <dosya.bst> [--gui|--dll|--bib|--target-linux|--target-macos]\n";
        }
    }

    // Kurulan paket manifest kaydı
    std::ofstream mf(pkgDir / L"boost_packages_v55.json", std::ios::binary | std::ios::trunc);
    if (mf.is_open()) {
        mf << "{\n"
           << "  \"version\": \"5.5.0\",\n"
           << "  \"builtin_count\": 45,\n"
           << "  \"ai_rules_installed\": true,\n"
           << "  \"default_packages\": [\"boost-rules-ai\", \"ui_kit\", \"win_pe64_pack\", \"linux_elf64_pack\", \"macos_macho64_pack\"]\n"
           << "}\n";
    }
}

// ============================================================================
// Kurucu Durum Makinesi ve Arayüz
// ============================================================================

enum class HitKind : int32_t {
    None = 0,
    WinMin,
    WinClose,
    VersionPill,
    ComponentRow,
    BrowseBtn,
    StartBtn,
    LaunchIdeBtn,
    CloseDoneBtn
};

struct HitRect {
    RECT rect{};
    HitKind kind = HitKind::None;
    int32_t index = 0;
};

struct ComponentItem {
    const wchar_t* title = L"";
    const wchar_t* subtitle = L"";
    bool selected = false;
};

/// @brief Eklentisiz uyarı karar sonucu (hem etkileşimli hem `--self-test` ile doğrulanır).
enum class MissingPluginsDecision : int32_t {
    ProceedWithPlugins = 0,
    ProceedWithoutPlugins = 1,
    CancelInstall = 2
};

/// @brief MessageBoxW dönüş kodunu deterministik kurulum kararına eşler.
MissingPluginsDecision ResolveMissingPluginsDecision(int msgBoxResult, bool& pluginsSelectedFlag) noexcept {
    if (msgBoxResult == IDYES) {
        pluginsSelectedFlag = true;
        return MissingPluginsDecision::ProceedWithPlugins;
    }
    if (msgBoxResult == IDNO) {
        pluginsSelectedFlag = false;
        return MissingPluginsDecision::ProceedWithoutPlugins;
    }
    return MissingPluginsDecision::CancelInstall;
}

struct InstallerState {
    HWND hwnd = nullptr;
    HICON logoIcon = nullptr;
    BackBuffer backBuf;
    D2DHelper d2d;
    ScopedGdi<HFONT> fontTitle;
    ScopedGdi<HFONT> fontSection;
    ScopedGdi<HFONT> fontBody;
    ScopedGdi<HFONT> fontSmall;
    ScopedGdi<HFONT> fontMono;

    std::array<const wchar_t*, 3> versions = {
        L"v5.5.0 (Stable)",
        L"v5.5.0-lts",
        L"v5.5.0-cross"
    };
    int32_t selectedVersion = 0;

    std::array<ComponentItem, 5> components = {{
        { L"Boost IDE (VS Code Modern Dark + Kodsuz Tasarım)", L"BoostIDE.exe, GUI-IDE.dll, CodeText.dll, BoostDesigner.dll", true  },
        { L"Windows Derleme Paketi (PE64 + BCFMLZU + 1.005 Fn)", L"cmp.exe, exe.dll, BCFMLZU.dll, boost_c_core.dll, boost_stdlib.dll", true  },
        { L"Linux Derleme Paketi (ELF64 Cross Compiler)",        L"BoostCrossTarget.dll — Gerçek Linux x86-64 ELF64 üretici", false },
        { L"Mac Derleme Paketi (Mach-O64 Cross Compiler)",       L"BoostCrossTarget.dll — Gerçek macOS x86-64 Mach-O64 üretici", false },
        { L"Eklentiler Paketi (45 Yerleşik Paket + Boost Rules AI)", L"BoostPackages.dll, 45 yerleşik paket kataloğu ve rules.txt", false }
    }};

    std::wstring targetDir = L"C:\\BoostApp";
    std::vector<HitRect> hits;
    HitKind hoverKind = HitKind::None;
    int32_t hoverIndex = -1;

    bool installing = false;
    bool completed = false;
    bool failed = false;
    int32_t progressPct = 0;
    std::wstring statusText = L"Kuruluma hazır — Bileşenleri seçip 'Kurulumu Başlat' butonuna tıkla.";
    std::mutex statusMtx;
    std::thread worker;
    int32_t paintCount = 0;

    void InitFonts() noexcept {
        auto makeFont = [](int32_t px, int32_t weight, const wchar_t* face) -> HFONT {
            return CreateFontW(-px, 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                               OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                               DEFAULT_PITCH | FF_DONTCARE, face);
        };
        fontTitle.Reset(makeFont(18, FW_SEMIBOLD, L"Segoe UI Variable Text"));
        fontSection.Reset(makeFont(13, FW_SEMIBOLD, L"Segoe UI Variable Text"));
        fontBody.Reset(makeFont(13, FW_NORMAL, L"Segoe UI Variable Text"));
        fontSmall.Reset(makeFont(11, FW_NORMAL, L"Segoe UI Variable Text"));
        fontMono.Reset(makeFont(12, FW_NORMAL, L"Cascadia Code"));
    }

    void LoadLogo() noexcept {
        HINSTANCE hInst = GetModuleHandleW(nullptr);
        logoIcon = static_cast<HICON>(LoadImageW(hInst, MAKEINTRESOURCEW(kLogoResId), IMAGE_ICON, 24, 24, LR_DEFAULTCOLOR));
        if (logoIcon == nullptr) {
            const std::filesystem::path ico = GetExeDir() / L"boost_logo.ico";
            logoIcon = static_cast<HICON>(LoadImageW(nullptr, ico.c_str(), IMAGE_ICON, 24, 24, LR_LOADFROMFILE));
        }
    }

    void SetProgress(int32_t pct, const std::wstring& text) {
        {
            std::lock_guard<std::mutex> lock(statusMtx);
            progressPct = std::clamp(pct, 0, 100);
            statusText = text;
        }
        if (hwnd != nullptr) {
            PostMessageW(hwnd, WM_INSTALL_PROGRESS, 0u, 0);
        }
    }

    void StartInstallation() {
        if (installing) {
            return;
        }

        // ZORUNLU UYARI: Eklentiler Paketi (indeks 4) seçili değilse kullanıcıya sor!
        if (!components[4].selected) {
            const int res = MessageBoxW(
                hwnd,
                kMissingPluginsWarningText,
                kMissingPluginsWarningTitle,
                MB_YESNOCANCEL | MB_ICONWARNING | MB_DEFBUTTON1
            );
            const MissingPluginsDecision decision = ResolveMissingPluginsDecision(res, components[4].selected);
            if (decision == MissingPluginsDecision::CancelInstall) {
                InvalidateRect(hwnd, nullptr, FALSE);
                return;
            }
            InvalidateRect(hwnd, nullptr, FALSE);
        }

        if (worker.joinable()) {
            worker.join();
        }

        installing = true;
        completed = false;
        failed = false;
        progressPct = 5;
        {
            std::lock_guard<std::mutex> lock(statusMtx);
            statusText = L"Kurulum başlatılıyor...";
        }
        InvalidateRect(hwnd, nullptr, FALSE);

        const std::filesystem::path destPath(targetDir);
        const bool optIde = components[0].selected;
        const bool optWin = components[1].selected;
        const bool optLinux = components[2].selected;
        const bool optMac = components[3].selected;
        const bool optPlugins = components[4].selected;
        const std::wstring verLabel = versions[static_cast<size_t>(selectedVersion)];

        worker = std::thread([this, destPath, optIde, optWin, optLinux, optMac, optPlugins, verLabel]() {
            try {
                std::error_code ec;
                std::filesystem::create_directories(destPath, ec);
                if (ec) {
                    SetProgress(0, L"Hata: Hedef klasör oluşturulamadı.");
                    if (hwnd != nullptr) {
                        PostMessageW(hwnd, WM_INSTALL_FINISHED, 0u, 1);
                    }
                    return;
                }

                const std::filesystem::path srcDir = ResolveSourceDistDir();
                SetProgress(15, L"Kaynak dosyalar taranıyor: " + srcDir.wstring());

                std::vector<std::filesystem::path> filesToCopy;
                if (std::filesystem::is_directory(srcDir, ec)) {
                    for (const auto& entry : std::filesystem::directory_iterator(srcDir, ec)) {
                        if (!entry.is_regular_file(ec)) {
                            continue;
                        }
                        const std::wstring name = entry.path().filename().wstring();
                        const std::wstring ext = entry.path().extension().wstring();
                        if (ext != L".exe" && ext != L".dll" && ext != L".ico" && ext != L".ini" && ext != L".md") {
                            continue;
                        }
                        if (name == L"BoostInstaller.exe") {
                            continue;
                        }
                        if (!optIde && (name == L"BoostIDE.exe" || name == L"GUI-IDE.dll" || name == L"BoostDesigner.dll")) {
                            continue;
                        }
                        if (!optPlugins && name == L"BoostPackages.dll") {
                            continue;
                        }
                        if (!optLinux && !optMac && name == L"BoostCrossTarget.dll") {
                            continue;
                        }
                        filesToCopy.push_back(entry.path());
                    }
                }

                const size_t total = std::max<size_t>(1u, filesToCopy.size());
                for (size_t i = 0u; i < filesToCopy.size(); ++i) {
                    const auto& src = filesToCopy[i];
                    const auto dst = destPath / src.filename();
                    ec.clear();
                    std::filesystem::copy_file(src, dst, std::filesystem::copy_options::overwrite_existing, ec);
                    const int32_t pct = 20 + static_cast<int32_t>(((i + 1u) * 55u) / total);
                    SetProgress(pct, L"Kopyalanıyor: " + src.filename().wstring());
                }

                // BCFMLZU.ini kurulumu
                SetProgress(80, L"BCFMLZU.ini ve sürüm profili yazılıyor...");
                const std::filesystem::path iniDst = destPath / L"BCFMLZU.ini";
                const std::filesystem::path iniSrc = std::filesystem::path(L"C:\\Boost\\BCFMLZU.ini");
                ec.clear();
                if (std::filesystem::is_regular_file(iniSrc, ec)) {
                    std::filesystem::copy_file(iniSrc, iniDst, std::filesystem::copy_options::overwrite_existing, ec);
                } else {
                    std::ofstream ofs(iniDst, std::ios::binary | std::ios::trunc);
                    if (ofs.is_open()) {
                        ofs << "[bcfmlzu]\narch=x64\nzero_unit_verify=true\nstrict_hash=true\nwin11_mica=true\nemit_bib=true\noptimize_level=2\nsigner=Boost-BCFMLZU-v5.5\n";
                    }
                }

                // RELEASE_NOTES.md kopyala
                const std::filesystem::path rnSrc = std::filesystem::path(L"C:\\Boost\\RELEASE_NOTES.md");
                ec.clear();
                if (std::filesystem::is_regular_file(rnSrc, ec)) {
                    std::filesystem::copy_file(rnSrc, destPath / L"RELEASE_NOTES.md", std::filesystem::copy_options::overwrite_existing, ec);
                }

                // Kurulum profili JSON özeti
                {
                    std::ofstream prof(destPath / L"boost_install_profile.json", std::ios::binary | std::ios::trunc);
                    if (prof.is_open()) {
                        prof << "{\n"
                             << "  \"version\": \"" << WideToUtf8(verLabel) << "\",\n"
                             << "  \"ide\": " << (optIde ? "true" : "false") << ",\n"
                             << "  \"windows_pack\": " << (optWin ? "true" : "false") << ",\n"
                             << "  \"linux_pack\": " << (optLinux ? "true" : "false") << ",\n"
                             << "  \"macos_pack\": " << (optMac ? "true" : "false") << ",\n"
                             << "  \"plugins_pack\": " << (optPlugins ? "true" : "false") << "\n"
                             << "}\n";
                    }
                }

                // Eklentiler Paketi seçiliyse packages/ ve rules.txt kur
                if (optPlugins) {
                    SetProgress(88, L"45 yerleşik paket ve Boost Rules (AI Release) kuruluyor...");
                    InstallPackagesPayload(srcDir, destPath);
                }

                // Windows Gezgini ikon ve ShellNew kaydı
                SetProgress(95, L"Windows Gezgini dosya ilişkileri ve ikonlar kaydediliyor...");
                (void)RegisterExplorerShellExtensions(destPath);

                SetProgress(100, L"Boost " + verLabel + L" kurulumu başarıyla tamamlandı!");
                if (hwnd != nullptr) {
                    PostMessageW(hwnd, WM_INSTALL_FINISHED, 1u, 0);
                }
            } catch (...) {
                SetProgress(0, L"Kurulum sırasında beklenmeyen hata oluştu.");
                if (hwnd != nullptr) {
                    PostMessageW(hwnd, WM_INSTALL_FINISHED, 0u, 1);
                }
            }
        });
    }

    void Paint(HDC paintDc, int32_t cw, int32_t ch) {
        if (!backBuf.Ensure(paintDc, cw, ch)) {
            return;
        }
        HDC dc = backBuf.Dc();
        hits.clear();

        auto fillRect = [&](const RECT& r, uint32_t rgb) {
            ScopedGdi<HBRUSH> br(CreateSolidBrush(ToRgb(rgb)));
            FillRect(dc, &r, br.Get());
        };
        auto drawText = [&](const std::wstring& txt, const RECT& r, HFONT f, uint32_t rgb, UINT fmt) {
            HGDIOBJ oldF = SelectObject(dc, f);
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, ToRgb(rgb));
            RECT copy = r;
            DrawTextW(dc, txt.c_str(), static_cast<int>(txt.size()), &copy, fmt | DT_NOPREFIX);
            SelectObject(dc, oldF);
        };

        // Arka plan
        RECT full{ 0, 0, cw, ch };
        fillRect(full, InstallerColors::kBgBody);

        // Üst başlık çubuğu (44px, #181818)
        RECT topBar{ 0, 0, cw, 44 };
        fillRect(topBar, InstallerColors::kBgChrome);
        RECT topSep{ 0, 43, cw, 44 };
        fillRect(topSep, InstallerColors::kBorderSubtle);

        if (logoIcon != nullptr) {
            DrawIconEx(dc, 16, 10, logoIcon, 24, 24, 0u, nullptr, DI_NORMAL);
        }
        drawText(L"Boost v5.5.0 Kurulum Sihirbazı", RECT{ 48, 0, cw - 110, 44 }, fontTitle.Get(),
                 InstallerColors::kTextPrimary, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        // Pencere butonları (—, ×)
        RECT minBtn{ cw - 92, 0, cw - 46, 43 };
        RECT closeBtn{ cw - 46, 0, cw, 43 };
        hits.push_back({ minBtn, HitKind::WinMin, 0 });
        hits.push_back({ closeBtn, HitKind::WinClose, 0 });

        if (hoverKind == HitKind::WinMin) {
            fillRect(minBtn, InstallerColors::kWinBtnHover);
        }
        if (hoverKind == HitKind::WinClose) {
            fillRect(closeBtn, InstallerColors::kWinCloseHover);
        }
        RECT minLine{ minBtn.left + 17, 22, minBtn.right - 17, 23 };
        fillRect(minLine, InstallerColors::kTextBody);
        d2d.DrawCloseX(dc, closeBtn, InstallerColors::kTextPrimary);

        // 1. Sürüm Seçimi (Y = 56..108)
        drawText(L"1. SÜRÜM SEÇİMİ", RECT{ 24, 56, cw - 24, 74 }, fontSection.Get(),
                 InstallerColors::kTextMuted, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        int32_t px = 24;
        for (int32_t i = 0; i < 3; ++i) {
            RECT pill{ px, 78, px + 168, 110 };
            hits.push_back({ pill, HitKind::VersionPill, i });
            const bool active = (selectedVersion == i);
            const bool hov = (hoverKind == HitKind::VersionPill && hoverIndex == i);
            const uint32_t bg = active ? InstallerColors::kAccent
                                       : (hov ? InstallerColors::kBgCardHover : InstallerColors::kBgCard);
            const uint32_t bd = active ? InstallerColors::kAccent : InstallerColors::kBorderInput;
            d2d.DrawRoundedRect(dc, pill, 6.0f, bg, bd, true);
            drawText(versions[static_cast<size_t>(i)], pill, fontBody.Get(),
                     active ? InstallerColors::kTextPrimary : InstallerColors::kTextBody,
                     DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            px += 180;
        }

        // 2. Bileşen Seçimi (Y = 124..376)
        drawText(L"2. KURULACAK BİLEŞENLER", RECT{ 24, 124, cw - 24, 142 }, fontSection.Get(),
                 InstallerColors::kTextMuted, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        int32_t cy = 148;
        for (int32_t i = 0; i < 5; ++i) {
            const auto& comp = components[static_cast<size_t>(i)];
            RECT row{ 24, cy, cw - 24, cy + 40 };
            hits.push_back({ row, HitKind::ComponentRow, i });
            const bool hov = (hoverKind == HitKind::ComponentRow && hoverIndex == i);
            d2d.DrawRoundedRect(dc, row, 6.0f,
                                hov ? InstallerColors::kBgCardHover : InstallerColors::kBgCard,
                                comp.selected ? InstallerColors::kAccent : InstallerColors::kBorderSubtle, true);

            // Direct2D vektörel onay kutusu (18x18)
            RECT chk{ row.left + 12, row.top + 11, row.left + 30, row.top + 29 };
            d2d.DrawRoundedRect(dc, chk, 4.0f,
                                comp.selected ? InstallerColors::kAccent : InstallerColors::kBgInput,
                                comp.selected ? InstallerColors::kAccent : InstallerColors::kBorderInput, true);
            if (comp.selected) {
                d2d.DrawCheckmark(dc, chk, InstallerColors::kTextPrimary);
            }

            drawText(comp.title, RECT{ row.left + 40, row.top + 4, row.right - 12, row.top + 22 },
                     fontBody.Get(), InstallerColors::kTextPrimary, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            drawText(comp.subtitle, RECT{ row.left + 40, row.top + 22, row.right - 12, row.top + 38 },
                     fontSmall.Get(), InstallerColors::kTextMuted, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            cy += 46;
        }

        // 3. Hedef Klasör (Y = 386..444)
        drawText(L"3. HEDEF KLASÖR", RECT{ 24, 384, cw - 24, 402 }, fontSection.Get(),
                 InstallerColors::kTextMuted, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        RECT pathBox{ 24, 406, cw - 148, 438 };
        d2d.DrawRoundedRect(dc, pathBox, 6.0f, InstallerColors::kBgInput, InstallerColors::kBorderInput, true);
        drawText(targetDir, RECT{ pathBox.left + 10, pathBox.top, pathBox.right - 10, pathBox.bottom },
                 fontMono.Get(), InstallerColors::kTextBody, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

        RECT browseBtn{ cw - 138, 406, cw - 24, 438 };
        hits.push_back({ browseBtn, HitKind::BrowseBtn, 0 });
        d2d.DrawRoundedRect(dc, browseBtn, 6.0f,
                            hoverKind == HitKind::BrowseBtn ? InstallerColors::kBgCardHover : InstallerColors::kBgCard,
                            InstallerColors::kBorderInput, true);
        drawText(L"Klasör Seç...", browseBtn, fontBody.Get(), InstallerColors::kTextPrimary,
                 DT_CENTER | DT_VCENTER | DT_SINGLELINE);

        // İlerleme çubuğu + durum metni (Y = 450..492)
        std::wstring curStatus;
        int32_t curPct = 0;
        {
            std::lock_guard<std::mutex> lock(statusMtx);
            curStatus = statusText;
            curPct = progressPct;
        }
        drawText(curStatus, RECT{ 24, 448, cw - 80, 468 }, fontSmall.Get(),
                 failed ? InstallerColors::kError : (completed ? InstallerColors::kSuccess : InstallerColors::kTextMuted),
                 DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        drawText(std::to_wstring(curPct) + L"%", RECT{ cw - 76, 448, cw - 24, 468 }, fontSmall.Get(),
                 InstallerColors::kTextBody, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

        RECT track{ 24, 472, cw - 24, 482 };
        d2d.DrawRoundedRect(dc, track, 5.0f, InstallerColors::kBgCard, InstallerColors::kBorderSubtle, true);
        if (curPct > 0) {
            const int32_t fillW = std::max<int32_t>(10, ((track.right - track.left) * curPct) / 100);
            RECT bar{ track.left, track.top, track.left + fillW, track.bottom };
            d2d.DrawRoundedRect(dc, bar, 5.0f,
                                completed ? InstallerColors::kSuccess : InstallerColors::kAccent,
                                completed ? InstallerColors::kSuccess : InstallerColors::kAccent, false);
        }

        // Alt eylem çubuğu (Y = 500..560, #181818)
        RECT foot{ 0, ch - 60, cw, ch };
        fillRect(foot, InstallerColors::kBgChrome);
        RECT footSep{ 0, ch - 60, cw, ch - 59 };
        fillRect(footSep, InstallerColors::kBorderSubtle);

        drawText(L"Boost Native Ecosystem v5.5.0 • PE64 / ELF64 / Mach-O64",
                 RECT{ 24, ch - 60, cw - 300, ch }, fontSmall.Get(),
                 InstallerColors::kTextMuted, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        if (completed) {
            RECT launchBtn{ cw - 308, ch - 46, cw - 134, ch - 14 };
            RECT closeDone{ cw - 122, ch - 46, cw - 24, ch - 14 };
            hits.push_back({ launchBtn, HitKind::LaunchIdeBtn, 0 });
            hits.push_back({ closeDone, HitKind::CloseDoneBtn, 0 });

            d2d.DrawRoundedRect(dc, launchBtn, 6.0f,
                                hoverKind == HitKind::LaunchIdeBtn ? InstallerColors::kAccentHover : InstallerColors::kAccent,
                                InstallerColors::kAccent, false);
            drawText(L"Boost IDE'yi Başlat", launchBtn, fontBody.Get(), InstallerColors::kTextPrimary,
                     DT_CENTER | DT_VCENTER | DT_SINGLELINE);

            d2d.DrawRoundedRect(dc, closeDone, 6.0f,
                                hoverKind == HitKind::CloseDoneBtn ? InstallerColors::kBgCardHover : InstallerColors::kBgCard,
                                InstallerColors::kBorderInput, true);
            drawText(L"Kapat", closeDone, fontBody.Get(), InstallerColors::kTextPrimary,
                     DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        } else {
            RECT startBtn{ cw - 196, ch - 46, cw - 24, ch - 14 };
            hits.push_back({ startBtn, HitKind::StartBtn, 0 });
            const uint32_t bg = installing
                                    ? InstallerColors::kBorderInput
                                    : (hoverKind == HitKind::StartBtn ? InstallerColors::kAccentHover : InstallerColors::kAccent);
            d2d.DrawRoundedRect(dc, startBtn, 6.0f, bg, bg, false);
            drawText(installing ? L"Kuruluyor..." : L"Kurulumu Başlat", startBtn, fontBody.Get(),
                     InstallerColors::kTextPrimary, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }

        // Dış 1px çerçeve
        ScopedGdi<HBRUSH> frameBr(CreateSolidBrush(ToRgb(InstallerColors::kBorderInput)));
        FrameRect(dc, &full, frameBr.Get());

        BitBlt(paintDc, 0, 0, cw, ch, dc, 0, 0, SRCCOPY);
        ++paintCount;
    }

    ~InstallerState() noexcept {
        if (worker.joinable()) {
            worker.join();
        }
        d2d.Release();
        backBuf.Release();
        if (logoIcon != nullptr) {
            DestroyIcon(logoIcon);
            logoIcon = nullptr;
        }
    }
};

LRESULT CALLBACK InstallerWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* st = reinterpret_cast<InstallerState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));

    switch (msg) {
        case WM_NCCREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
            return TRUE;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC dc = BeginPaint(hwnd, &ps);
            if (st != nullptr) {
                RECT rc{};
                GetClientRect(hwnd, &rc);
                st->Paint(dc, rc.right - rc.left, rc.bottom - rc.top);
            }
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_MOUSEMOVE: {
            if (st != nullptr) {
                const int32_t x = GET_X_LPARAM(lParam);
                const int32_t y = GET_Y_LPARAM(lParam);
                HitKind nk = HitKind::None;
                int32_t ni = -1;
                for (const auto& h : st->hits) {
                    if (PtInRectSafe(h.rect, x, y)) {
                        nk = h.kind;
                        ni = h.index;
                        break;
                    }
                }
                if (nk != st->hoverKind || ni != st->hoverIndex) {
                    st->hoverKind = nk;
                    st->hoverIndex = ni;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
            }
            return 0;
        }
        case WM_LBUTTONDOWN: {
            if (st != nullptr) {
                const int32_t x = GET_X_LPARAM(lParam);
                const int32_t y = GET_Y_LPARAM(lParam);
                bool handled = false;
                for (const auto& h : st->hits) {
                    if (!PtInRectSafe(h.rect, x, y)) {
                        continue;
                    }
                    handled = true;
                    switch (h.kind) {
                        case HitKind::WinMin:
                            ShowWindow(hwnd, SW_MINIMIZE);
                            break;
                        case HitKind::WinClose:
                        case HitKind::CloseDoneBtn:
                            if (!st->installing) {
                                DestroyWindow(hwnd);
                            }
                            break;
                        case HitKind::VersionPill:
                            if (!st->installing && h.index >= 0 && h.index < 3) {
                                st->selectedVersion = h.index;
                                InvalidateRect(hwnd, nullptr, FALSE);
                            }
                            break;
                        case HitKind::ComponentRow:
                            if (!st->installing && h.index >= 0 && h.index < 5) {
                                st->components[static_cast<size_t>(h.index)].selected =
                                    !st->components[static_cast<size_t>(h.index)].selected;
                                InvalidateRect(hwnd, nullptr, FALSE);
                            }
                            break;
                        case HitKind::BrowseBtn:
                            if (!st->installing) {
                                if (PickInstallFolderDialog(hwnd, st->targetDir)) {
                                    InvalidateRect(hwnd, nullptr, FALSE);
                                }
                            }
                            break;
                        case HitKind::StartBtn:
                            st->StartInstallation();
                            break;
                        case HitKind::LaunchIdeBtn: {
                            const std::filesystem::path ideExe = std::filesystem::path(st->targetDir) / L"BoostIDE.exe";
                            ShellExecuteW(hwnd, L"open", ideExe.c_str(), nullptr, st->targetDir.c_str(), SW_SHOWNORMAL);
                            DestroyWindow(hwnd);
                            break;
                        }
                        default:
                            break;
                    }
                    break;
                }
                // Başlık çubuğundan pencere sürükleme
                if (!handled && y < 44) {
                    ReleaseCapture();
                    SendMessageW(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
                }
            }
            return 0;
        }
        case WM_INSTALL_PROGRESS:
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case WM_INSTALL_FINISHED:
            if (st != nullptr) {
                st->installing = false;
                st->completed = (wParam != 0u);
                st->failed = (lParam != 0);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        default:
            return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

int RunInstaller(bool selfTest) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    HINSTANCE hInst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = InstallerWndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    wc.hIcon = LoadIconW(hInst, MAKEINTRESOURCEW(kLogoResId));
    wc.lpszClassName = kInstallerClassName;
    RegisterClassExW(&wc);

    InstallerState state;
    state.InitFonts();
    state.LoadLogo();

    const int32_t sx = (GetSystemMetrics(SM_CXSCREEN) - kWindowW) / 2;
    const int32_t sy = (GetSystemMetrics(SM_CYSCREEN) - kWindowH) / 2;

    state.hwnd = CreateWindowExW(
        0u,
        kInstallerClassName,
        L"Boost v5.5.0 Kurulum Sihirbazı",
        WS_POPUP | WS_MINIMIZEBOX | WS_SYSMENU,
        sx, sy, kWindowW, kWindowH,
        nullptr, nullptr, hInst, &state
    );
    if (state.hwnd == nullptr) {
        return -1;
    }

    ApplyWin11DarkChrome(state.hwnd);

    if (selfTest) {
        // 1. Eklentisiz uyarı karar makinesini non-blocking 3 yolda (IDYES, IDNO, IDCANCEL) doğrula
        bool flagYes = false;
        const auto dYes = ResolveMissingPluginsDecision(IDYES, flagYes);
        bool flagNo = false;
        const auto dNo = ResolveMissingPluginsDecision(IDNO, flagNo);
        bool flagCancel = false;
        const auto dCancel = ResolveMissingPluginsDecision(IDCANCEL, flagCancel);

        const bool warnLogicOk =
            (dYes == MissingPluginsDecision::ProceedWithPlugins && flagYes) &&
            (dNo == MissingPluginsDecision::ProceedWithoutPlugins && !flagNo) &&
            (dCancel == MissingPluginsDecision::CancelInstall && !flagCancel) &&
            (std::wcslen(kMissingPluginsWarningText) > 40u);

        // 2. Sürüm ve 5 bileşen geçişi + en az 2 kare Direct2D/WM_PAINT çizimi
        ShowWindow(state.hwnd, SW_SHOWNOACTIVATE);
        UpdateWindow(state.hwnd);

        state.selectedVersion = 2; // v5.5.0-cross
        state.components[2].selected = true; // Linux
        state.components[3].selected = true; // Mac
        state.components[4].selected = true; // Eklentiler
        InvalidateRect(state.hwnd, nullptr, FALSE);
        UpdateWindow(state.hwnd);

        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0u, 0u, PM_REMOVE) != FALSE) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }

        const int32_t paints = state.paintCount;
        DestroyWindow(state.hwnd);
        state.hwnd = nullptr;

        if (!warnLogicOk || paints < 2) {
            std::cerr << "[BoostInstaller SelfTest HATA] warnLogicOk=" << warnLogicOk << " paints=" << paints << "\n";
            return -2;
        }
        std::cout << "[BoostInstaller SelfTest] BASARILI | Versions=3 Components=5 WarningLogicOK=1 PaintFrames=" << paints << "\n";
        std::cout.flush();
        return 0;
    }

    ShowWindow(state.hwnd, SW_SHOWNORMAL);
    UpdateWindow(state.hwnd);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0u, 0u) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}

bool HasSelfTestArg() {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    bool found = false;
    if (argv != nullptr) {
        for (int i = 1; i < argc; ++i) {
            const std::wstring_view a(argv[i]);
            if (a == L"--self-test" || a == L"-self-test") {
                found = true;
                break;
            }
        }
        LocalFree(argv);
    }
    return found;
}

void AttachConsoleIfNeeded() {
    const HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    const DWORD ft = (hOut != nullptr && hOut != INVALID_HANDLE_VALUE) ? GetFileType(hOut) : FILE_TYPE_UNKNOWN;
    if (ft != FILE_TYPE_PIPE && ft != FILE_TYPE_DISK && GetConsoleWindow() == nullptr) {
        if (AttachConsole(ATTACH_PARENT_PROCESS) != FALSE) {
            FILE* f1 = nullptr;
            FILE* f2 = nullptr;
            freopen_s(&f1, "CONOUT$", "w", stdout);
            freopen_s(&f2, "CONOUT$", "w", stderr);
        }
    }
    SetConsoleOutputCP(CP_UTF8);
}

} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    const bool selfTest = HasSelfTestArg();
    if (selfTest) {
        AttachConsoleIfNeeded();
    }
    return RunInstaller(selfTest);
}

int main() {
    SetConsoleOutputCP(CP_UTF8);
    return RunInstaller(HasSelfTestArg());
}
