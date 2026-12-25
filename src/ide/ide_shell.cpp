/**
 * @file    ide_shell.cpp
 * @module  Boost.IDE.Shell (GUI-IDE.dll)
 * @purpose VS Code Modern Dark çizgisinde çift tamponlu (double-buffered) Direct2D +
 *          ClearType Win32 Boost IDE v5.5.0 masaüstü kabuğunu uygular:
 *          - 36px Üst Başlık Çubuğu (Boost logosu, 6 dilli File/Edit/Selection/View/Build/Eklenti Yaz
 *            menüleri, orta arama çubuğu, panel geçiş ve vektörel — / □ / × butonları),
 *          - 48px Sol Activity Bar (Explorer, Search, Build/BCFMLZU, Visual Designer, Extensions
 *            + altta 6 dilli TR/EN/ES/RU/DE/AF dil seçici),
 *          - 276px Sol Yan Panel (45 paketlik canlı aramalı Marketplace Extensions görünümü,
 *            Boost Rules AI `rules.txt` tek tık kurulum, özyinelemeli Explorer + Outline,
 *            Search, Build/Cross-Target, Designer araç kutusu),
 *          - Orta Ana Alan (#1F1F1F: Welcome, Release Notes: 5.5.0, Eklenti Yaz (.bpack/.bpackext/.b7zip
 *            üretici ve lokal yükleyici), CodeText.dll renkli kod editörü + alt gri "Tasarım Modu ile
 *            kodsuz tasarım" butonu, BoostDesigner.dll görsel tasarım tuvali + sağ Inspector),
 *          - 24px Alt Durum Çubuğu (#007ACC rozet, hata/uyarı, Start/End seçim, dil kodu, BCFMLZU v5.5),
 *          - `--self-test` uçtan uca doğrulama paketi.
 *          Bağımlılıklar: <windows.h>, <d2d1.h>, <shobjidl.h>, ide_shell.hpp, boost_packages.h,
 *          boost_codetext.h, boost_compiler.h, boost_designer.h, boost_graphics.h, boost_ide.h, boost_utf.h.
 */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <windowsx.h>
#include <shobjidl.h>
#include <shellapi.h>
#include <d2d1.h>

#include "ide_shell.hpp"
#include "boost_codetext.h"
#include "boost_compiler.h"
#include "boost_designer.h"
#include "boost_graphics.h"
#include "boost_ide.h"
#include "boost_packages.h"
#include "boost_utf.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <mutex>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_set>
#include <utility>
#include <vector>

#if defined(_MSC_VER)
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "uuid.lib")
#pragma comment(lib, "d2d1.lib")
#endif

namespace boost::ide {

namespace {

constexpr UINT WM_BOOST_BUILD_DONE = WM_APP + 101u;
constexpr UINT_PTR kCaretTimerId = 1u;
constexpr UINT kCaretBlinkMs = 530u;
constexpr int32_t kLogoResourceId = 101;
constexpr wchar_t kIdeWindowClassName[] = L"BoostIdeV55ShellWindowClass";

// ============================================================================
// RAII Kaynak Sarmalayıcıları (Sıfır GDI / COM / DLL Sızıntısı)
// ============================================================================

template <typename HandleT>
class ScopedGdiObj {
public:
    ScopedGdiObj() noexcept = default;
    explicit ScopedGdiObj(HandleT h) noexcept : m_handle(h) {}
    ~ScopedGdiObj() noexcept { Reset(); }
    ScopedGdiObj(const ScopedGdiObj&) = delete;
    ScopedGdiObj& operator=(const ScopedGdiObj&) = delete;

    void Reset(HandleT next = nullptr) noexcept {
        if (m_handle != nullptr) {
            DeleteObject(m_handle);
        }
        m_handle = next;
    }
    HandleT Get() const noexcept { return m_handle; }
    explicit operator bool() const noexcept { return m_handle != nullptr; }

private:
    HandleT m_handle = nullptr;
};

template <typename ComT>
class ScopedComPtr {
public:
    ScopedComPtr() noexcept = default;
    ~ScopedComPtr() noexcept { Reset(); }
    ScopedComPtr(const ScopedComPtr&) = delete;
    ScopedComPtr& operator=(const ScopedComPtr&) = delete;

    void Reset(ComT* next = nullptr) noexcept {
        if (m_ptr != nullptr) {
            m_ptr->Release();
        }
        m_ptr = next;
    }
    ComT* Get() const noexcept { return m_ptr; }
    ComT* operator->() const noexcept { return m_ptr; }
    ComT** Put() noexcept {
        Reset();
        return &m_ptr;
    }
    explicit operator bool() const noexcept { return m_ptr != nullptr; }

private:
    ComT* m_ptr = nullptr;
};

class ScopedCoInit {
public:
    ScopedCoInit() noexcept {
        const HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        if (hr == S_OK || hr == S_FALSE) {
            m_shouldUninit = true;
            m_ok = true;
        } else if (hr == RPC_E_CHANGED_MODE) {
            m_ok = true;
        }
    }
    ~ScopedCoInit() noexcept {
        if (m_shouldUninit) {
            CoUninitialize();
        }
    }
    ScopedCoInit(const ScopedCoInit&) = delete;
    ScopedCoInit& operator=(const ScopedCoInit&) = delete;
    bool IsOk() const noexcept { return m_ok; }

private:
    bool m_shouldUninit = false;
    bool m_ok = false;
};

class ScopedSurface {
public:
    ScopedSurface() noexcept = default;
    explicit ScopedSurface(BoostSurfaceHandle h) noexcept : m_handle(h) {}
    ~ScopedSurface() noexcept { Reset(); }
    ScopedSurface(const ScopedSurface&) = delete;
    ScopedSurface& operator=(const ScopedSurface&) = delete;

    void Reset(BoostSurfaceHandle next = nullptr) noexcept {
        if (m_handle != nullptr) {
            boost_surface_destroy(m_handle);
        }
        m_handle = next;
    }
    BoostSurfaceHandle Get() const noexcept { return m_handle; }
    explicit operator bool() const noexcept { return m_handle != nullptr; }

private:
    BoostSurfaceHandle m_handle = nullptr;
};

class ScopedDesigner {
public:
    ScopedDesigner() noexcept = default;
    explicit ScopedDesigner(BoostDesignerHandle h) noexcept : m_handle(h) {}
    ~ScopedDesigner() noexcept { Reset(); }
    ScopedDesigner(const ScopedDesigner&) = delete;
    ScopedDesigner& operator=(const ScopedDesigner&) = delete;

    void Reset(BoostDesignerHandle next = nullptr) noexcept {
        if (m_handle != nullptr) {
            boost_designer_destroy(m_handle);
        }
        m_handle = next;
    }
    BoostDesignerHandle Get() const noexcept { return m_handle; }
    explicit operator bool() const noexcept { return m_handle != nullptr; }

private:
    BoostDesignerHandle m_handle = nullptr;
};

/// @brief 32-bit DIB çift tampon (flicker-free WM_PAINT + Direct2D BindDC uyumlu).
class OffscreenBackBuffer {
public:
    OffscreenBackBuffer() noexcept = default;
    ~OffscreenBackBuffer() noexcept { Release(); }
    OffscreenBackBuffer(const OffscreenBackBuffer&) = delete;
    OffscreenBackBuffer& operator=(const OffscreenBackBuffer&) = delete;

    bool EnsureSize(HDC refDc, int32_t width, int32_t height) noexcept {
        if (refDc == nullptr || width <= 0 || height <= 0) {
            return false;
        }
        if (m_dc != nullptr && m_bmp != nullptr && m_w == width && m_h == height) {
            return true;
        }
        Release();
        m_dc = CreateCompatibleDC(refDc);
        if (m_dc == nullptr) {
            return false;
        }
        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = static_cast<DWORD>(sizeof(BITMAPINFOHEADER));
        bmi.bmiHeader.biWidth = static_cast<LONG>(width);
        bmi.bmiHeader.biHeight = -static_cast<LONG>(height);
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
        m_oldBmp = static_cast<HBITMAP>(SelectObject(m_dc, m_bmp));
        m_w = width;
        m_h = height;
        return true;
    }

    void Release() noexcept {
        if (m_dc != nullptr) {
            if (m_oldBmp != nullptr) {
                SelectObject(m_dc, m_oldBmp);
                m_oldBmp = nullptr;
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
    HBITMAP m_oldBmp = nullptr;
    int32_t m_w = 0;
    int32_t m_h = 0;
};

/**
 * @brief  BoostPackages.dll C-ABI köprüsü (çalışma zamanında dinamik yüklenir).
 * @note   CMake link sırasından bağımsız olarak 45 yerleşik paket kataloğu, arama,
 *         kurulum/kaldırma, `rules.txt` üretimi ve `.bpack/.bpackext/.b7zip` üçlü
 *         eklenti işlemlerini deterministik bağlar.
 */
class PackagesBridge {
public:
    using CountFn = size_t (*)(void);
    using GetFn = int32_t (*)(size_t, BoostPackageInfo*);
    using SearchFn = size_t (*)(const char*, size_t*, size_t);
    using InstallFn = int32_t (*)(const char*, const char*, char*, size_t);
    using UninstallFn = int32_t (*)(const char*, char*, size_t);
    using IsInstalledFn = int32_t (*)(const char*);
    using BuildTripletFn = int32_t (*)(const char*, const char*, const char*, const char*, const char*,
                                       char*, size_t, char*, size_t, char*, size_t, char*, size_t);
    using InstallTripletFn = int32_t (*)(const char*, const char*, const char*, char*, size_t);

    PackagesBridge() noexcept = default;
    ~PackagesBridge() noexcept { Release(); }
    PackagesBridge(const PackagesBridge&) = delete;
    PackagesBridge& operator=(const PackagesBridge&) = delete;

    bool EnsureLoaded() noexcept {
        if (m_mod != nullptr) {
            return true;
        }
        if (m_tried) {
            return false;
        }
        m_tried = true;

        wchar_t exeBuf[MAX_PATH] = {};
        std::filesystem::path exeDir;
        const DWORD len = GetModuleFileNameW(nullptr, exeBuf, MAX_PATH);
        if (len > 0u && len < MAX_PATH) {
            exeDir = std::filesystem::path(exeBuf).parent_path();
        }
        const std::array<std::filesystem::path, 3> candidates = {
            exeDir / L"BoostPackages.dll",
            std::filesystem::path(L"C:\\Boost\\build\\BoostPackages.dll"),
            std::filesystem::path(L"BoostPackages.dll")
        };
        for (const auto& p : candidates) {
            if (p.empty()) {
                continue;
            }
            m_mod = LoadLibraryW(p.c_str());
            if (m_mod != nullptr) {
                break;
            }
        }
        if (m_mod == nullptr) {
            return false;
        }
        m_count = reinterpret_cast<CountFn>(GetProcAddress(m_mod, "boost_pkg_count"));
        m_get = reinterpret_cast<GetFn>(GetProcAddress(m_mod, "boost_pkg_get"));
        m_search = reinterpret_cast<SearchFn>(GetProcAddress(m_mod, "boost_pkg_search"));
        m_install = reinterpret_cast<InstallFn>(GetProcAddress(m_mod, "boost_pkg_install"));
        m_uninstall = reinterpret_cast<UninstallFn>(GetProcAddress(m_mod, "boost_pkg_uninstall"));
        m_isInstalled = reinterpret_cast<IsInstalledFn>(GetProcAddress(m_mod, "boost_pkg_is_installed"));
        m_buildTriplet = reinterpret_cast<BuildTripletFn>(GetProcAddress(m_mod, "boost_pkg_build_local_triplet"));
        m_installTriplet = reinterpret_cast<InstallTripletFn>(GetProcAddress(m_mod, "boost_pkg_install_local_triplet"));
        return m_count != nullptr && m_get != nullptr && m_search != nullptr;
    }

    void Release() noexcept {
        if (m_mod != nullptr) {
            FreeLibrary(m_mod);
            m_mod = nullptr;
        }
        m_count = nullptr;
        m_get = nullptr;
        m_search = nullptr;
        m_install = nullptr;
        m_uninstall = nullptr;
        m_isInstalled = nullptr;
        m_buildTriplet = nullptr;
        m_installTriplet = nullptr;
        m_tried = false;
    }

    size_t Count() noexcept { return EnsureLoaded() && m_count ? m_count() : 0u; }
    int32_t Get(size_t idx, BoostPackageInfo* out) noexcept { return EnsureLoaded() && m_get ? m_get(idx, out) : -1; }
    size_t Search(const char* q, size_t* outIdx, size_t cap) noexcept { return EnsureLoaded() && m_search ? m_search(q, outIdx, cap) : 0u; }
    int32_t Install(const char* id, const char* ws, char* msg, size_t cap) noexcept { return EnsureLoaded() && m_install ? m_install(id, ws, msg, cap) : -1; }
    int32_t Uninstall(const char* id, char* msg, size_t cap) noexcept { return EnsureLoaded() && m_uninstall ? m_uninstall(id, msg, cap) : -1; }
    int32_t IsInstalled(const char* id) noexcept { return EnsureLoaded() && m_isInstalled ? m_isInstalled(id) : 0; }
    int32_t BuildTriplet(const char* id, const char* name, const char* cat, const char* src, const char* outDir,
                         char* p1, size_t c1, char* p2, size_t c2, char* p3, size_t c3, char* err, size_t ec) noexcept {
        return EnsureLoaded() && m_buildTriplet
                   ? m_buildTriplet(id, name, cat, src, outDir, p1, c1, p2, c2, p3, c3, err, ec)
                   : -1;
    }
    int32_t InstallTriplet(const char* p1, const char* p2, const char* p3, char* msg, size_t cap) noexcept {
        return EnsureLoaded() && m_installTriplet ? m_installTriplet(p1, p2, p3, msg, cap) : -1;
    }

private:
    HMODULE m_mod = nullptr;
    bool m_tried = false;
    CountFn m_count = nullptr;
    GetFn m_get = nullptr;
    SearchFn m_search = nullptr;
    InstallFn m_install = nullptr;
    UninstallFn m_uninstall = nullptr;
    IsInstalledFn m_isInstalled = nullptr;
    BuildTripletFn m_buildTriplet = nullptr;
    InstallTripletFn m_installTriplet = nullptr;
};

/**
 * @brief  Direct2D (`ID2D1DCRenderTarget`) üzerinden pürüzsüz kenar yumuşatmalı
 *         vektörel ikonlar, yuvarlatılmış buton/kartlar, tik ve Activity Bar simgeleri çizer.
 */
class D2DVectorRenderer {
public:
    D2DVectorRenderer() noexcept = default;
    ~D2DVectorRenderer() noexcept { Release(); }
    D2DVectorRenderer(const D2DVectorRenderer&) = delete;
    D2DVectorRenderer& operator=(const D2DVectorRenderer&) = delete;

    bool EnsureInitialized() noexcept {
        if (m_factory && m_target && m_roundStroke) {
            return true;
        }
        if (m_initFailed) {
            return false;
        }
        if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, m_factory.Put())) || !m_factory) {
            m_initFailed = true;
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
            m_initFailed = true;
            return false;
        }
        const D2D1_STROKE_STYLE_PROPERTIES sp = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
            D2D1_LINE_JOIN_ROUND, 10.0f, D2D1_DASH_STYLE_SOLID, 0.0f
        );
        if (FAILED(m_factory->CreateStrokeStyle(sp, nullptr, 0u, m_roundStroke.Put())) || !m_roundStroke) {
            Release();
            m_initFailed = true;
            return false;
        }
        m_target->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        return true;
    }

    void Release() noexcept {
        m_roundStroke.Reset();
        m_target.Reset();
        m_factory.Reset();
    }

    static D2D1_COLOR_F ToD2DColor(uint32_t rgb, float alpha = 1.0f) noexcept {
        return D2D1::ColorF(
            static_cast<float>((rgb >> 16u) & 0xFFu) / 255.0f,
            static_cast<float>((rgb >> 8u) & 0xFFu) / 255.0f,
            static_cast<float>(rgb & 0xFFu) / 255.0f,
            alpha
        );
    }

    bool DrawRoundedRect(HDC dc, const RECT& r, float radiusPx, uint32_t fillRgb,
                         uint32_t borderRgb, bool hasBorder = true, float strokePx = 1.0f) noexcept {
        const int32_t w = r.right - r.left;
        const int32_t h = r.bottom - r.top;
        if (dc == nullptr || w <= 1 || h <= 1) {
            return false;
        }
        const float rad = std::clamp(radiusPx, 0.0f, std::min(static_cast<float>(w), static_cast<float>(h)) * 0.5f);
        if (EnsureInitialized() && SUCCEEDED(m_target->BindDC(dc, &r))) {
            ScopedComPtr<ID2D1SolidColorBrush> fillB;
            ScopedComPtr<ID2D1SolidColorBrush> borderB;
            const bool fOk = SUCCEEDED(m_target->CreateSolidColorBrush(ToD2DColor(fillRgb), fillB.Put())) && fillB;
            const bool bOk = !hasBorder || (SUCCEEDED(m_target->CreateSolidColorBrush(ToD2DColor(borderRgb), borderB.Put())) && borderB);
            if (fOk && bOk) {
                const float inset = hasBorder ? (strokePx * 0.5f) : 0.0f;
                const D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(
                    D2D1::RectF(inset, inset, static_cast<float>(w) - inset, static_cast<float>(h) - inset),
                    rad, rad
                );
                m_target->BeginDraw();
                m_target->FillRoundedRectangle(rr, fillB.Get());
                if (hasBorder && borderB) {
                    m_target->DrawRoundedRectangle(rr, borderB.Get(), strokePx);
                }
                if (m_target->EndDraw() == D2DERR_RECREATE_TARGET) {
                    Release();
                }
                return true;
            }
        }
        ScopedGdiObj<HBRUSH> br(CreateSolidBrush(RGB((fillRgb >> 16u) & 0xFFu, (fillRgb >> 8u) & 0xFFu, fillRgb & 0xFFu)));
        FillRect(dc, &r, br.Get());
        return false;
    }

    void DrawChevron(HDC dc, const RECT& r, bool expanded, uint32_t rgb, float dpiScale) noexcept {
        const int32_t w = r.right - r.left;
        const int32_t h = r.bottom - r.top;
        if (dc == nullptr || w <= 2 || h <= 2) {
            return;
        }
        const float cx = static_cast<float>(w) * 0.5f;
        const float cy = static_cast<float>(h) * 0.5f;
        const float d = 3.2f * dpiScale;
        D2D1_POINT_2F p0{}, p1{}, p2{};
        if (expanded) {
            p0 = D2D1::Point2F(cx - d, cy - d * 0.45f);
            p1 = D2D1::Point2F(cx,     cy + d * 0.55f);
            p2 = D2D1::Point2F(cx + d, cy - d * 0.45f);
        } else {
            p0 = D2D1::Point2F(cx - d * 0.45f, cy - d);
            p1 = D2D1::Point2F(cx + d * 0.55f, cy);
            p2 = D2D1::Point2F(cx - d * 0.45f, cy + d);
        }
        if (EnsureInitialized() && SUCCEEDED(m_target->BindDC(dc, &r))) {
            ScopedComPtr<ID2D1SolidColorBrush> br;
            if (SUCCEEDED(m_target->CreateSolidColorBrush(ToD2DColor(rgb), br.Put())) && br) {
                m_target->BeginDraw();
                const float sw = std::max(1.3f, 1.4f * dpiScale);
                m_target->DrawLine(p0, p1, br.Get(), sw, m_roundStroke.Get());
                m_target->DrawLine(p1, p2, br.Get(), sw, m_roundStroke.Get());
                if (m_target->EndDraw() == D2DERR_RECREATE_TARGET) {
                    Release();
                }
            }
        }
    }

    void DrawCloseGlyph(HDC dc, const RECT& r, float halfSpan, uint32_t rgb, float strokePx) noexcept {
        const int32_t w = r.right - r.left;
        const int32_t h = r.bottom - r.top;
        if (dc == nullptr || w <= 2 || h <= 2) {
            return;
        }
        const float cx = static_cast<float>(w) * 0.5f;
        const float cy = static_cast<float>(h) * 0.5f;
        if (EnsureInitialized() && SUCCEEDED(m_target->BindDC(dc, &r))) {
            ScopedComPtr<ID2D1SolidColorBrush> br;
            if (SUCCEEDED(m_target->CreateSolidColorBrush(ToD2DColor(rgb), br.Put())) && br) {
                m_target->BeginDraw();
                m_target->DrawLine(D2D1::Point2F(cx - halfSpan, cy - halfSpan), D2D1::Point2F(cx + halfSpan, cy + halfSpan), br.Get(), strokePx, m_roundStroke.Get());
                m_target->DrawLine(D2D1::Point2F(cx + halfSpan, cy - halfSpan), D2D1::Point2F(cx - halfSpan, cy + halfSpan), br.Get(), strokePx, m_roundStroke.Get());
                if (m_target->EndDraw() == D2DERR_RECREATE_TARGET) {
                    Release();
                }
            }
        }
    }

    void DrawCheckmark(HDC dc, const RECT& r, uint32_t rgb, float dpiScale) noexcept {
        const int32_t w = r.right - r.left;
        const int32_t h = r.bottom - r.top;
        if (dc == nullptr || w <= 4 || h <= 4) {
            return;
        }
        const float wf = static_cast<float>(w);
        const float hf = static_cast<float>(h);
        if (EnsureInitialized() && SUCCEEDED(m_target->BindDC(dc, &r))) {
            ScopedComPtr<ID2D1SolidColorBrush> br;
            if (SUCCEEDED(m_target->CreateSolidColorBrush(ToD2DColor(rgb), br.Put())) && br) {
                m_target->BeginDraw();
                const float sw = std::max(1.5f, 1.8f * dpiScale);
                m_target->DrawLine(D2D1::Point2F(wf * 0.22f, hf * 0.52f), D2D1::Point2F(wf * 0.42f, hf * 0.72f), br.Get(), sw, m_roundStroke.Get());
                m_target->DrawLine(D2D1::Point2F(wf * 0.42f, hf * 0.72f), D2D1::Point2F(wf * 0.78f, hf * 0.30f), br.Get(), sw, m_roundStroke.Get());
                if (m_target->EndDraw() == D2DERR_RECREATE_TARGET) {
                    Release();
                }
            }
        }
    }

    /**
     * @brief  Sol Activity Bar için 5 keskin VS Code vektörel ikonunu Direct2D ile çizer.
     */
    void DrawActivityIcon(HDC dc, const RECT& r, IdeActivityView view, uint32_t rgb, float dpiScale) noexcept {
        const int32_t w = r.right - r.left;
        const int32_t h = r.bottom - r.top;
        if (dc == nullptr || w <= 8 || h <= 8 || !EnsureInitialized()) {
            return;
        }
        if (FAILED(m_target->BindDC(dc, &r))) {
            return;
        }
        ScopedComPtr<ID2D1SolidColorBrush> br;
        if (FAILED(m_target->CreateSolidColorBrush(ToD2DColor(rgb), br.Put())) || !br) {
            return;
        }
        const float cx = static_cast<float>(w) * 0.5f;
        const float cy = static_cast<float>(h) * 0.5f;
        const float s = 10.0f * dpiScale;
        const float sw = std::max(1.5f, 1.6f * dpiScale);

        m_target->BeginDraw();
        switch (view) {
            case IdeActivityView::Explorer: {
                // İki üst üste sayfa (VS Code Explorer ikonu)
                m_target->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx - s * 0.55f, cy - s * 0.75f, cx + s * 0.45f, cy + s * 0.60f), 1.5f, 1.5f), br.Get(), sw);
                m_target->DrawLine(D2D1::Point2F(cx - s * 0.85f, cy - s * 0.35f), D2D1::Point2F(cx - s * 0.85f, cy + s * 0.85f), br.Get(), sw, m_roundStroke.Get());
                m_target->DrawLine(D2D1::Point2F(cx - s * 0.85f, cy + s * 0.85f), D2D1::Point2F(cx + s * 0.15f, cy + s * 0.85f), br.Get(), sw, m_roundStroke.Get());
                break;
            }
            case IdeActivityView::Search: {
                // Büyüteç (VS Code Search ikonu)
                m_target->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx - s * 0.15f, cy - s * 0.15f), s * 0.58f, s * 0.58f), br.Get(), sw);
                m_target->DrawLine(D2D1::Point2F(cx + s * 0.28f, cy + s * 0.28f), D2D1::Point2F(cx + s * 0.80f, cy + s * 0.80f), br.Get(), sw * 1.15f, m_roundStroke.Get());
                break;
            }
            case IdeActivityView::Build: {
                // Oynat üçgeni + çerçeve (Build / Run / BCFMLZU)
                m_target->DrawLine(D2D1::Point2F(cx - s * 0.45f, cy - s * 0.68f), D2D1::Point2F(cx + s * 0.65f, cy), br.Get(), sw, m_roundStroke.Get());
                m_target->DrawLine(D2D1::Point2F(cx + s * 0.65f, cy), D2D1::Point2F(cx - s * 0.45f, cy + s * 0.68f), br.Get(), sw, m_roundStroke.Get());
                m_target->DrawLine(D2D1::Point2F(cx - s * 0.45f, cy + s * 0.68f), D2D1::Point2F(cx - s * 0.45f, cy - s * 0.68f), br.Get(), sw, m_roundStroke.Get());
                break;
            }
            case IdeActivityView::Designer: {
                // Kodsuz Görsel Tasarımcı (çerçeve + iç bileşen kutuları)
                m_target->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx - s * 0.80f, cy - s * 0.72f, cx + s * 0.80f, cy + s * 0.72f), 2.0f, 2.0f), br.Get(), sw);
                m_target->DrawRectangle(D2D1::RectF(cx - s * 0.45f, cy - s * 0.35f, cx + s * 0.05f, cy + s * 0.15f), br.Get(), sw * 0.85f);
                m_target->DrawLine(D2D1::Point2F(cx + s * 0.22f, cy - s * 0.30f), D2D1::Point2F(cx + s * 0.55f, cy - s * 0.30f), br.Get(), sw * 0.85f);
                m_target->DrawLine(D2D1::Point2F(cx + s * 0.22f, cy + s * 0.05f), D2D1::Point2F(cx + s * 0.55f, cy + s * 0.05f), br.Get(), sw * 0.85f);
                break;
            }
            case IdeActivityView::Extensions: {
                // 4 kare Marketplace ikonu (3 bitişik + 1 sağ-üstte ayrık, VS Code birebir)
                const float q = s * 0.56f;
                const float gap = 2.0f * dpiScale;
                m_target->DrawRectangle(D2D1::RectF(cx - q - gap * 0.5f, cy - q + gap * 0.5f, cx - gap * 0.5f, cy + gap * 0.5f), br.Get(), sw);
                m_target->DrawRectangle(D2D1::RectF(cx - q - gap * 0.5f, cy + gap * 1.5f, cx - gap * 0.5f, cy + q + gap * 1.5f), br.Get(), sw);
                m_target->DrawRectangle(D2D1::RectF(cx + gap * 0.5f, cy + gap * 1.5f, cx + q + gap * 0.5f, cy + q + gap * 1.5f), br.Get(), sw);
                m_target->DrawRectangle(D2D1::RectF(cx + gap * 1.8f, cy - q - gap * 0.8f, cx + q + gap * 1.8f, cy - gap * 0.8f), br.Get(), sw);
                break;
            }
        }
        if (m_target->EndDraw() == D2DERR_RECREATE_TARGET) {
            Release();
        }
    }

    /**
     * @brief  Üst başlık çubuğu sağındaki panel geçiş ikonlarını (Sol Panel / Alt Panel) çizer.
     */
    void DrawLayoutToggleIcon(HDC dc, const RECT& r, bool isBottomPanel, bool active, uint32_t rgb, float dpiScale) noexcept {
        const int32_t w = r.right - r.left;
        const int32_t h = r.bottom - r.top;
        if (dc == nullptr || w <= 8 || h <= 8 || !EnsureInitialized() || FAILED(m_target->BindDC(dc, &r))) {
            return;
        }
        ScopedComPtr<ID2D1SolidColorBrush> br;
        if (FAILED(m_target->CreateSolidColorBrush(ToD2DColor(rgb), br.Put())) || !br) {
            return;
        }
        const float cx = static_cast<float>(w) * 0.5f;
        const float cy = static_cast<float>(h) * 0.5f;
        const float hw = 7.0f * dpiScale;
        const float hh = 5.5f * dpiScale;
        const D2D1_RECT_F outer = D2D1::RectF(cx - hw, cy - hh, cx + hw, cy + hh);
        m_target->BeginDraw();
        m_target->DrawRoundedRectangle(D2D1::RoundedRect(outer, 1.5f, 1.5f), br.Get(), 1.2f);
        if (isBottomPanel) {
            const D2D1_RECT_F sub = D2D1::RectF(cx - hw + 1.0f, cy + hh * 0.25f, cx + hw - 1.0f, cy + hh - 1.0f);
            if (active) {
                m_target->FillRectangle(sub, br.Get());
            } else {
                m_target->DrawLine(D2D1::Point2F(cx - hw, cy + hh * 0.25f), D2D1::Point2F(cx + hw, cy + hh * 0.25f), br.Get(), 1.1f);
            }
        } else {
            const D2D1_RECT_F sub = D2D1::RectF(cx - hw + 1.0f, cy - hh + 1.0f, cx - hw * 0.25f, cy + hh - 1.0f);
            if (active) {
                m_target->FillRectangle(sub, br.Get());
            } else {
                m_target->DrawLine(D2D1::Point2F(cx - hw * 0.25f, cy - hh), D2D1::Point2F(cx - hw * 0.25f, cy + hh), br.Get(), 1.1f);
            }
        }
        if (m_target->EndDraw() == D2DERR_RECREATE_TARGET) {
            Release();
        }
    }

    /**
     * @brief  Doğrulanmış Boost yayıncı mavi onay rozetini (verified checkmark badge) çizer.
     */
    void DrawVerifiedBadge(HDC dc, const RECT& r, uint32_t bgRgb, uint32_t fgRgb) noexcept {
        const int32_t w = r.right - r.left;
        const int32_t h = r.bottom - r.top;
        if (dc == nullptr || w <= 4 || h <= 4 || !EnsureInitialized() || FAILED(m_target->BindDC(dc, &r))) {
            return;
        }
        ScopedComPtr<ID2D1SolidColorBrush> bgB;
        ScopedComPtr<ID2D1SolidColorBrush> fgB;
        if (FAILED(m_target->CreateSolidColorBrush(ToD2DColor(bgRgb), bgB.Put())) ||
            FAILED(m_target->CreateSolidColorBrush(ToD2DColor(fgRgb), fgB.Put()))) {
            return;
        }
        const float cx = static_cast<float>(w) * 0.5f;
        const float cy = static_cast<float>(h) * 0.5f;
        const float rad = std::min(cx, cy) - 0.5f;
        m_target->BeginDraw();
        m_target->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), rad, rad), bgB.Get());
        m_target->DrawLine(D2D1::Point2F(cx - rad * 0.42f, cy + rad * 0.05f), D2D1::Point2F(cx - rad * 0.10f, cy + rad * 0.38f), fgB.Get(), 1.3f, m_roundStroke.Get());
        m_target->DrawLine(D2D1::Point2F(cx - rad * 0.10f, cy + rad * 0.38f), D2D1::Point2F(cx + rad * 0.46f, cy - rad * 0.30f), fgB.Get(), 1.3f, m_roundStroke.Get());
        if (m_target->EndDraw() == D2DERR_RECREATE_TARGET) {
            Release();
        }
    }

private:
    ScopedComPtr<ID2D1Factory> m_factory;
    ScopedComPtr<ID2D1DCRenderTarget> m_target;
    ScopedComPtr<ID2D1StrokeStyle> m_roundStroke;
    bool m_initFailed = false;
};

// ============================================================================
// UTF-8 / Renk / Çizim Yardımcıları
// ============================================================================

inline COLORREF ToColorRef(uint32_t rgb) noexcept {
    return RGB((rgb >> 16u) & 0xFFu, (rgb >> 8u) & 0xFFu, rgb & 0xFFu);
}

inline bool PtInRectSafe(const RECT& r, int32_t x, int32_t y) noexcept {
    return x >= r.left && x < r.right && y >= r.top && y < r.bottom;
}

std::string ToLowerAscii(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (char ch : text) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    }
    return out;
}

bool Utf8ToWide(std::string_view utf8, std::wstring& outWide) {
    outWide.clear();
    if (utf8.empty()) {
        return true;
    }
    size_t required = 0u;
    if (boost_utf8_to_utf16(utf8.data(), utf8.size(), nullptr, 0u, &required) != BOOST_UTF_OK) {
        return false;
    }
    std::vector<uint16_t> buf(required + 1u, 0u);
    if (boost_utf8_to_utf16(utf8.data(), utf8.size(), buf.data(), buf.size(), &required) != BOOST_UTF_OK) {
        return false;
    }
    outWide.assign(reinterpret_cast<const wchar_t*>(buf.data()), required);
    return true;
}

std::wstring ToWide(std::string_view utf8) {
    std::wstring w;
    Utf8ToWide(utf8, w);
    return w;
}

bool WideToUtf8(std::wstring_view wide, std::string& outUtf8) {
    outUtf8.clear();
    if (wide.empty()) {
        return true;
    }
    const auto* raw16 = reinterpret_cast<const uint16_t*>(wide.data());
    size_t required = 0u;
    if (boost_utf16_to_utf8(raw16, wide.size(), nullptr, 0u, &required) != BOOST_UTF_OK) {
        return false;
    }
    std::vector<char> buf(required + 1u, '\0');
    if (boost_utf16_to_utf8(raw16, wide.size(), buf.data(), buf.size(), &required) != BOOST_UTF_OK) {
        return false;
    }
    outUtf8.assign(buf.data(), required);
    return true;
}

void CopyUtf8Bounded(char* dst, size_t dstCap, std::string_view src) noexcept {
    if (dst == nullptr || dstCap == 0u) {
        return;
    }
    size_t len = std::min(src.size(), dstCap - 1u);
    while (len > 0u && len < src.size() &&
           (static_cast<unsigned char>(src[len]) & 0xC0u) == 0x80u) {
        --len;
    }
    if (len > 0u) {
        std::memcpy(dst, src.data(), len);
    }
    dst[len] = '\0';
}

void FillSolidRect(HDC dc, const RECT& r, uint32_t rgb) noexcept {
    if (r.right <= r.left || r.bottom <= r.top) {
        return;
    }
    ScopedGdiObj<HBRUSH> br(CreateSolidBrush(ToColorRef(rgb)));
    if (br) {
        FillRect(dc, &r, br.Get());
    }
}

void DrawTextUtf8(HDC dc, std::string_view utf8, const RECT& r, HFONT font, uint32_t rgb, UINT fmt) {
    std::wstring w;
    Utf8ToWide(utf8, w);
    HGDIOBJ oldF = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, ToColorRef(rgb));
    RECT copy = r;
    DrawTextW(dc, w.c_str(), static_cast<int>(w.size()), &copy, fmt | DT_NOPREFIX);
    SelectObject(dc, oldF);
}

int32_t MeasureTextWidthUtf8(HDC dc, std::string_view utf8, HFONT font) {
    std::wstring w;
    Utf8ToWide(utf8, w);
    HGDIOBJ oldF = SelectObject(dc, font);
    SIZE sz{};
    GetTextExtentPoint32W(dc, w.c_str(), static_cast<int>(w.size()), &sz);
    SelectObject(dc, oldF);
    return static_cast<int32_t>(sz.cx);
}

/// @brief Windows 11 IFileOpenDialog ile klasör seçer.
bool PickFolderDialog(HWND owner, std::string& outFolderUtf8) {
    ScopedCoInit co;
    if (!co.IsOk()) {
        return false;
    }
    ScopedComPtr<IFileOpenDialog> dlg;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(dlg.Put()))) || !dlg) {
        return false;
    }
    DWORD opts = 0u;
    if (SUCCEEDED(dlg->GetOptions(&opts))) {
        dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    }
    dlg->SetTitle(L"Boost Çalışma Alanı Klasörü Seç");
    if (FAILED(dlg->Show(owner))) {
        return false;
    }
    ScopedComPtr<IShellItem> item;
    if (FAILED(dlg->GetResult(item.Put())) || !item) {
        return false;
    }
    PWSTR raw = nullptr;
    if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &raw)) || raw == nullptr) {
        return false;
    }
    WideToUtf8(raw, outFolderUtf8);
    CoTaskMemFree(raw);
    return !outFolderUtf8.empty();
}

/// @brief Windows 11 IFileOpenDialog ile belirtilen uzantıdaki yerel eklenti dosyasını seçer.
bool PickSingleFileDialog(HWND owner, const wchar_t* title, const wchar_t* filterLabel, const wchar_t* filterSpec, std::string& outPathUtf8) {
    ScopedCoInit co;
    if (!co.IsOk()) {
        return false;
    }
    ScopedComPtr<IFileOpenDialog> dlg;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(dlg.Put()))) || !dlg) {
        return false;
    }
    DWORD opts = 0u;
    if (SUCCEEDED(dlg->GetOptions(&opts))) {
        dlg->SetOptions(opts | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST);
    }
    const COMDLG_FILTERSPEC spec[2] = {
        { filterLabel, filterSpec },
        { L"Tüm Dosyalar (*.*)", L"*.*" }
    };
    dlg->SetFileTypes(2u, spec);
    dlg->SetFileTypeIndex(1u);
    dlg->SetTitle(title);
    if (FAILED(dlg->Show(owner))) {
        return false;
    }
    ScopedComPtr<IShellItem> item;
    if (FAILED(dlg->GetResult(item.Put())) || !item) {
        return false;
    }
    PWSTR raw = nullptr;
    if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &raw)) || raw == nullptr) {
        return false;
    }
    WideToUtf8(raw, outPathUtf8);
    CoTaskMemFree(raw);
    return !outPathUtf8.empty();
}

// ============================================================================
// Veri Modelleri (Sekmeler, Dosya Ağacı, Etkileşim Bölgeleri)
// ============================================================================

enum class TabKind : int32_t {
    Welcome      = 0,
    ReleaseNotes = 1,
    File         = 2,
    AuthorPlugin = 3
};

struct OpenTab {
    TabKind kind = TabKind::File;
    std::string title;
    std::string fullPath;
    std::string ext;
    std::vector<std::string> lines;
    bool dirty = false;
    int32_t cursorLine = 0;
    int32_t cursorCol = 0;
    int32_t scrollLine = 0;
};

struct ExplorerNode {
    std::string name;
    std::string fullPath;
    std::string ext;
    bool isDir = false;
    int32_t depth = 0;
};

struct SearchMatch {
    std::string filePath;
    std::string fileName;
    int32_t lineNum = 0;
    std::string preview;
};

enum class HitKind : int32_t {
    None = 0,
    TopMenu,
    TopMenuItem,
    TopSearchBox,
    ToggleSideBar,
    ToggleBottomPanel,
    WinControl,
    ActivityItem,
    LangPickerBtn,
    LangMenuItem,
    TabItem,
    TabClose,
    ExplorerAction,
    ExplorerRow,
    OutlineRow,
    ExtSearchBox,
    ExtRefreshBtn,
    ExtInstallBtn,
    ExtUninstallBtn,
    SearchInputBox,
    SearchResultRow,
    BuildTargetBtn,
    WelcomeActionBtn,
    WelcomeRecentRow,
    WelcomeWalkthroughCard,
    PluginField,
    PluginCategoryPill,
    PluginBuildBtn,
    PluginLocalAddBtn,
    DesignModeToggleBtn,
    DesignerToolBtn,
    DesignerCanvas,
    InspectorField,
    InspectorColorSwatch,
    InspectorZOrderBtn,
    ContextMenuItem,
    ModalOkBtn,
    ModalCancelBtn,
    StatusLangBtn
};

struct HitZone {
    RECT rect{};
    HitKind kind = HitKind::None;
    int32_t a = 0;
    int32_t b = 0;
};

enum class InputFocus : int32_t {
    CodeEditor = 0,
    ExtSearch,
    ProjectSearch,
    PluginId,
    PluginName,
    PluginSource,
    InspectorField,
    ModalInput
};

} // namespace

// ============================================================================
// IdeShellWindow::Impl — Ana Durum ve Çizim Motoru
// ============================================================================

struct IdeShellWindow::Impl {
    HWND hwnd = nullptr;
    bool initialized = false;
    bool selfTestMode = false;
    float dpiScale = 1.0f;
    int32_t clientW = IdeMetrics::kDefaultWindowWidth;
    int32_t clientH = IdeMetrics::kDefaultWindowHeight;
    int32_t paintCount = 0;

    // Kaynaklar
    OffscreenBackBuffer backBuffer;
    D2DVectorRenderer d2d;
    PackagesBridge pkgBridge;
    ScopedDesigner designerDoc;
    ScopedSurface previewSurface;
    HICON logoSmall = nullptr;
    HICON logoBig = nullptr;
    bool logoLoaded = false;

    ScopedGdiObj<HFONT> fontUi;
    ScopedGdiObj<HFONT> fontUiBold;
    ScopedGdiObj<HFONT> fontUiSmall;
    ScopedGdiObj<HFONT> fontTitleLarge;
    ScopedGdiObj<HFONT> fontHeading;
    ScopedGdiObj<HFONT> fontCode;

    // Çalışma alanı ve açık sekmeler
    std::string workspaceDir;
    std::string workspaceName = "Boost";
    std::vector<ExplorerNode> explorerRows;
    std::unordered_set<std::string> collapsedDirs;
    int32_t explorerScroll = 0;
    int32_t selectedExplorerIdx = -1;
    std::vector<BoostSymbolInfo> outlineSymbols;

    std::vector<OpenTab> tabs;
    int32_t activeTabIdx = 0;

    // Görünüm durumları
    IdeActivityView activityView = IdeActivityView::Explorer;
    IdeCenterMode centerMode = IdeCenterMode::Welcome;
    IdeRightPanelMode rightMode = IdeRightPanelMode::Inspector;
    bool sideBarVisible = true;
    bool bottomPanelVisible = false;
    bool rightPanelVisible = false;

    // Menüler ve seçiciler
    int32_t openTopMenuIdx = -1; // 0:File, 1:Edit, 2:Selection, 3:View, 4:Build
    bool langMenuOpen = false;
    IdeContextMenuKind contextMenuKind = IdeContextMenuKind::None;
    int32_t contextMenuX = 0;
    int32_t contextMenuY = 0;
    IdeModalKind modalKind = IdeModalKind::None;
    std::string modalTitle;
    std::string modalInput;

    // Extensions Marketplace durumu
    std::string extQuery;
    std::vector<BoostPackageInfo> extInstalled;
    std::vector<BoostPackageInfo> extMarketplace;
    int32_t extScrollY = 0;
    std::string extToastMsg;

    // Proje içi arama durumu
    std::string searchQuery;
    std::vector<SearchMatch> searchResults;
    int32_t searchScroll = 0;

    // Release Notes içeriği
    std::vector<std::string> releaseNotesLines;
    int32_t releaseNotesScroll = 0;

    // Eklenti Yaz (Author Plugin) durumu
    std::string pluginId = "my_boost_ext";
    std::string pluginDisplayName = "My Boost Extension";
    int32_t pluginCategoryIdx = 0; // 0:Tasarım, 1:Kod, 2:3D, 3:Destek
    std::vector<std::string> pluginSourceLines = {
        "// Boost v5.5.0 Özel Eklenti Kaynağı",
        "!ui_kit",
        "task init_extension() -> int {",
        "    show \"My Boost Extension etkinleştirildi!\"",
        "    give 0",
        "}"
    };
    std::string pluginBuildStatus;

    // Görsel Tasarımcı + Inspector durumu
    uint32_t selectedWidgetId = 0u;
    int32_t dragHandleIdx = -2; // -2: yok, -1: gövde taşıma, 0..7: boyut tutamacı
    POINT dragLastPt{};
    int32_t inspectorEditField = -1; // 0:Name, 1:Text, 2:X, 3:Y, 4:W, 5:H, 6:Radius
    std::string inspectorEditBuf;
    RECT lastCanvasRect{};

    // Derleme / Çıktı Konsolu (Arka plan izlekli)
    std::thread buildThread;
    std::atomic<bool> isBuilding{ false };
    std::mutex buildMtx;
    std::string pendingBuildLog;
    int32_t pendingBuildCode = 0;
    std::vector<std::string> outputLines;
    int32_t errorCount = 0;
    int32_t warnCount = 0;
    std::string statusMessage;

    // Etkileşim ve odak
    std::vector<HitZone> hitZones;
    HitKind hoverKind = HitKind::None;
    int32_t hoverA = -1;
    int32_t hoverB = -1;
    InputFocus inputFocus = InputFocus::CodeEditor;
    bool caretVisible = true;

    int32_t S(int32_t px) const noexcept {
        return std::max<int32_t>(1, static_cast<int32_t>(std::lround(static_cast<float>(px) * dpiScale)));
    }

    void RecreateFonts() noexcept {
        auto mk = [&](int32_t pt, int32_t weight, const wchar_t* face) -> HFONT {
            return CreateFontW(-S(pt), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                               OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                               DEFAULT_PITCH | FF_DONTCARE, face);
        };
        fontUi.Reset(mk(13, FW_NORMAL, L"Segoe UI Variable Text"));
        fontUiBold.Reset(mk(13, FW_SEMIBOLD, L"Segoe UI Variable Text"));
        fontUiSmall.Reset(mk(11, FW_NORMAL, L"Segoe UI Variable Text"));
        fontTitleLarge.Reset(mk(28, FW_LIGHT, L"Segoe UI Variable Display"));
        fontHeading.Reset(mk(16, FW_SEMIBOLD, L"Segoe UI Variable Text"));
        fontCode.Reset(mk(13, FW_NORMAL, L"Cascadia Code"));
    }

    void LoadLogoIcons() noexcept {
        ReleaseLogoIcons();
        HINSTANCE hInst = GetModuleHandleW(nullptr);
        logoSmall = static_cast<HICON>(LoadImageW(hInst, MAKEINTRESOURCEW(kLogoResourceId), IMAGE_ICON, S(20), S(20), LR_DEFAULTCOLOR));
        logoBig = static_cast<HICON>(LoadImageW(hInst, MAKEINTRESOURCEW(kLogoResourceId), IMAGE_ICON, 32, 32, LR_DEFAULTCOLOR));
        if (logoSmall == nullptr) {
            wchar_t exeBuf[MAX_PATH] = {};
            GetModuleFileNameW(nullptr, exeBuf, MAX_PATH);
            const std::filesystem::path ico = std::filesystem::path(exeBuf).parent_path() / L"boost_logo.ico";
            logoSmall = static_cast<HICON>(LoadImageW(nullptr, ico.c_str(), IMAGE_ICON, S(20), S(20), LR_LOADFROMFILE));
            logoBig = static_cast<HICON>(LoadImageW(nullptr, ico.c_str(), IMAGE_ICON, 32, 32, LR_LOADFROMFILE));
        }
        logoLoaded = (logoSmall != nullptr || logoBig != nullptr);
    }

    void ReleaseLogoIcons() noexcept {
        if (logoSmall != nullptr) {
            DestroyIcon(logoSmall);
            logoSmall = nullptr;
        }
        if (logoBig != nullptr) {
            DestroyIcon(logoBig);
            logoBig = nullptr;
        }
        logoLoaded = false;
    }

    void LoadReleaseNotes() {
        releaseNotesLines.clear();
        wchar_t exeBuf[MAX_PATH] = {};
        GetModuleFileNameW(nullptr, exeBuf, MAX_PATH);
        const std::filesystem::path exeDir = std::filesystem::path(exeBuf).parent_path();
        const std::array<std::filesystem::path, 4> cands = {
            std::filesystem::path(ToWide(workspaceDir)) / L"RELEASE_NOTES.md",
            exeDir / L"RELEASE_NOTES.md",
            exeDir.parent_path() / L"RELEASE_NOTES.md",
            std::filesystem::path(L"C:\\Boost\\RELEASE_NOTES.md")
        };
        for (const auto& p : cands) {
            std::ifstream ifs(p, std::ios::binary);
            if (ifs.is_open()) {
                std::string line;
                while (std::getline(ifs, line)) {
                    if (!line.empty() && line.back() == '\r') {
                        line.pop_back();
                    }
                    releaseNotesLines.push_back(std::move(line));
                }
                break;
            }
        }
        if (releaseNotesLines.empty()) {
            releaseNotesLines = {
                "# Release Notes: 5.5.0",
                "Boost Programming Language & Visual Design Ecosystem — v5.5.0",
                "- 45 yerleşik paketlik BoostPackages.dll ekosistemi + Boost Rules (AI Release)",
                "- Windows PE64, Linux ELF64 ve macOS Mach-O64 gerçek çapraz platform derleme",
                "- 6 tam arayüz dili (TR, EN, ES, RU, DE, AF)",
                "- VS Code Modern Dark IDE + Kodsuz Görsel Tasarımcı + BoostInstaller"
            };
        }
    }

    void RefreshPackages() {
        extInstalled.clear();
        extMarketplace.clear();
        const size_t total = pkgBridge.Count();
        if (total == 0u) {
            return;
        }
        std::vector<size_t> indices(total, 0u);
        const size_t matched = pkgBridge.Search(extQuery.c_str(), indices.data(), indices.size());
        const size_t limit = std::min(matched, indices.size());
        for (size_t i = 0u; i < limit; ++i) {
            BoostPackageInfo info{};
            if (pkgBridge.Get(indices[i], &info) == 0) {
                if (info.installed != 0) {
                    extInstalled.push_back(info);
                } else {
                    extMarketplace.push_back(info);
                }
            }
        }
    }

    void RefreshExplorer() {
        explorerRows.clear();
        std::error_code ec;
        const std::filesystem::path root(ToWide(workspaceDir));
        if (!std::filesystem::is_directory(root, ec)) {
            return;
        }
        WideToUtf8(root.filename().wstring(), workspaceName);
        if (workspaceName.empty()) {
            workspaceName = "Boost";
        }

        auto scanDir = [&](auto&& self, const std::filesystem::path& dir, int32_t depth) -> void {
            if (depth > 4) {
                return;
            }
            std::vector<std::filesystem::directory_entry> entries;
            std::error_code itEc;
            for (const auto& e : std::filesystem::directory_iterator(dir, itEc)) {
                if (itEc) {
                    break;
                }
                const std::wstring fn = e.path().filename().wstring();
                if (fn == L".git" || fn == L"CMakeFiles" || fn == L"build" || fn == L"build-release") {
                    continue;
                }
                entries.push_back(e);
            }
            std::sort(entries.begin(), entries.end(), [](const auto& a, const auto& b) {
                std::error_code e1, e2;
                const bool d1 = a.is_directory(e1);
                const bool d2 = b.is_directory(e2);
                if (d1 != d2) {
                    return d1 > d2;
                }
                return a.path().filename().wstring() < b.path().filename().wstring();
            });
            for (const auto& e : entries) {
                std::error_code fEc;
                const bool isDir = e.is_directory(fEc);
                ExplorerNode node;
                WideToUtf8(e.path().filename().wstring(), node.name);
                WideToUtf8(e.path().wstring(), node.fullPath);
                WideToUtf8(e.path().extension().wstring(), node.ext);
                node.ext = ToLowerAscii(node.ext);
                node.isDir = isDir;
                node.depth = depth;
                explorerRows.push_back(node);
                if (isDir && collapsedDirs.find(node.fullPath) == collapsedDirs.end()) {
                    self(self, e.path(), depth + 1);
                }
            }
        };
        scanDir(scanDir, root, 0);
    }

    OpenTab* ActiveTab() noexcept {
        if (activeTabIdx >= 0 && activeTabIdx < static_cast<int32_t>(tabs.size())) {
            return &tabs[static_cast<size_t>(activeTabIdx)];
        }
        return nullptr;
    }

    void UpdateOutline() {
        outlineSymbols.clear();
        const OpenTab* tab = ActiveTab();
        if (tab == nullptr || tab->kind != TabKind::File) {
            return;
        }
        std::string fullSrc;
        for (const auto& l : tab->lines) {
            fullSrc.append(l);
            fullSrc.push_back('\n');
        }
        const std::string extClean = (!tab->ext.empty() && tab->ext[0] == '.') ? tab->ext.substr(1u) : tab->ext;
        std::array<BoostSymbolInfo, 64> syms{};
        size_t count = 0u;
        if (boost_extract_symbols(fullSrc.c_str(), extClean.c_str(), syms.data(), syms.size(), &count) == BOOST_COMPILE_OK) {
            const size_t n = std::min(count, syms.size());
            outlineSymbols.assign(syms.begin(), syms.begin() + static_cast<std::ptrdiff_t>(n));
        }
    }

    void SyncCenterModeFromActiveTab() {
        const OpenTab* tab = ActiveTab();
        if (tab == nullptr) {
            centerMode = IdeCenterMode::Welcome;
            return;
        }
        switch (tab->kind) {
            case TabKind::Welcome:      centerMode = IdeCenterMode::Welcome; break;
            case TabKind::ReleaseNotes: centerMode = IdeCenterMode::ReleaseNotes; break;
            case TabKind::AuthorPlugin: centerMode = IdeCenterMode::AuthorPlugin; break;
            case TabKind::File:
                if (centerMode != IdeCenterMode::VisualDesigner) {
                    centerMode = IdeCenterMode::CodeEditor;
                }
                break;
        }
        UpdateOutline();
    }

    int32_t OpenOrFocusSpecialTab(TabKind kind) {
        for (int32_t i = 0; i < static_cast<int32_t>(tabs.size()); ++i) {
            if (tabs[static_cast<size_t>(i)].kind == kind) {
                activeTabIdx = i;
                SyncCenterModeFromActiveTab();
                return i;
            }
        }
        OpenTab t;
        t.kind = kind;
        if (kind == TabKind::Welcome) {
            t.title = boost_i18n_tr("tab.welcome");
        } else if (kind == TabKind::ReleaseNotes) {
            t.title = boost_i18n_tr("tab.release_notes");
        } else if (kind == TabKind::AuthorPlugin) {
            t.title = boost_i18n_tr("tab.author_plugin");
        }
        tabs.push_back(std::move(t));
        activeTabIdx = static_cast<int32_t>(tabs.size()) - 1;
        SyncCenterModeFromActiveTab();
        return activeTabIdx;
    }

    void OpenFileTab(const std::string& pathUtf8) {
        for (int32_t i = 0; i < static_cast<int32_t>(tabs.size()); ++i) {
            if (tabs[static_cast<size_t>(i)].kind == TabKind::File && tabs[static_cast<size_t>(i)].fullPath == pathUtf8) {
                activeTabIdx = i;
                centerMode = IdeCenterMode::CodeEditor;
                SyncCenterModeFromActiveTab();
                return;
            }
        }
        const std::filesystem::path p(ToWide(pathUtf8));
        std::ifstream ifs(p, std::ios::binary);
        if (!ifs.is_open()) {
            return;
        }
        OpenTab tab;
        tab.kind = TabKind::File;
        tab.fullPath = pathUtf8;
        WideToUtf8(p.filename().wstring(), tab.title);
        WideToUtf8(p.extension().wstring(), tab.ext);
        tab.ext = ToLowerAscii(tab.ext);
        std::string line;
        while (std::getline(ifs, line)) {
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            tab.lines.push_back(std::move(line));
        }
        if (tab.lines.empty()) {
            tab.lines.push_back("");
        }
        tabs.push_back(std::move(tab));
        activeTabIdx = static_cast<int32_t>(tabs.size()) - 1;
        centerMode = IdeCenterMode::CodeEditor;
        inputFocus = InputFocus::CodeEditor;
        SyncCenterModeFromActiveTab();
    }

    bool SaveActiveFile() {
        OpenTab* tab = ActiveTab();
        if (tab == nullptr || tab->kind != TabKind::File || tab->fullPath.empty()) {
            return false;
        }
        std::ofstream ofs(std::filesystem::path(ToWide(tab->fullPath)), std::ios::binary | std::ios::trunc);
        if (!ofs.is_open()) {
            return false;
        }
        for (size_t i = 0u; i < tab->lines.size(); ++i) {
            ofs << tab->lines[i];
            if (i + 1u < tab->lines.size()) {
                ofs << '\n';
            }
        }
        tab->dirty = false;
        statusMessage = std::string(boost_i18n_tr("status.saved")) + ": " + tab->title;
        UpdateOutline();
        return true;
    }

    void EnsureDesignerDocLoaded() {
        if (!designerDoc) {
            designerDoc.Reset(boost_designer_create());
        }
        if (designerDoc && boost_designer_widget_count(designerDoc.Get()) == 0u) {
            std::string loadedBsd;
            // 1. Açık aktif sekme .bsd ise doğrudan onu yükle
            if (const OpenTab* tab = ActiveTab(); tab != nullptr && tab->kind == TabKind::File && tab->ext == ".bsd") {
                for (const auto& l : tab->lines) {
                    loadedBsd.append(l);
                    loadedBsd.push_back('\n');
                }
            }
            // 2. Değilse çalışma alanındaki ilk .bsd dosyasını yükle
            if (loadedBsd.empty()) {
                for (const auto& row : explorerRows) {
                    if (!row.isDir && row.ext == ".bsd") {
                        std::ifstream ifs(std::filesystem::path(ToWide(row.fullPath)), std::ios::binary);
                        if (ifs.is_open()) {
                            loadedBsd.assign(std::istreambuf_iterator<char>(ifs), std::istreambuf_iterator<char>());
                            if (!loadedBsd.empty()) {
                                break;
                            }
                        }
                    }
                }
            }
            if (!loadedBsd.empty()) {
                (void)boost_designer_load_bsd(designerDoc.Get(), loadedBsd.c_str());
            }
        }
        if (designerDoc && boost_designer_widget_count(designerDoc.Get()) == 0u) {
            const char* defaultBsd =
                "screen MainScreen {\n"
                "    header: \"Boost Studio Uygulaması\"\n"
                "    size: 720x440\n"
                "    theme: #1F1F1F\n"
                "    panel headerCard {\n"
                "        at: (24, 24)\n"
                "        size: 672x64\n"
                "        fill: #252526\n"
                "        radius: 8\n"
                "        text: \"Hoş Geldin — Boost Native v5.5\"\n"
                "    }\n"
                "    button primaryBtn {\n"
                "        at: (24, 112)\n"
                "        size: 192x40\n"
                "        fill: #0078D4\n"
                "        color: #FFFFFF\n"
                "        radius: 6\n"
                "        text: \"Başlat\"\n"
                "    }\n"
                "    input nameBox {\n"
                "        at: (24, 176)\n"
                "        size: 320x36\n"
                "        fill: #222222\n"
                "        color: #E5E7EB\n"
                "        radius: 6\n"
                "        text: \"Proje Adı\"\n"
                "    }\n"
                "}\n";
            (void)boost_designer_load_bsd(designerDoc.Get(), defaultBsd);
        }
        if (designerDoc && selectedWidgetId == 0u && boost_designer_widget_count(designerDoc.Get()) > 0u) {
            BoostDesignerWidget w{};
            if (boost_designer_get_widget(designerDoc.Get(), 0u, &w) == 0) {
                selectedWidgetId = w.id;
            }
        }
    }

    bool GetSelectedWidget(BoostDesignerWidget& outW) const noexcept {
        if (!designerDoc || selectedWidgetId == 0u) {
            return false;
        }
        const size_t n = boost_designer_widget_count(designerDoc.Get());
        for (size_t i = 0u; i < n; ++i) {
            BoostDesignerWidget w{};
            if (boost_designer_get_widget(designerDoc.Get(), i, &w) == 0 && w.id == selectedWidgetId) {
                outW = w;
                return true;
            }
        }
        return false;
    }

    void TriggerBuildTarget(int32_t buildKind) {
        if (isBuilding.load()) {
            return;
        }
        std::string targetFile;
        if (const OpenTab* t = ActiveTab(); t != nullptr && t->kind == TabKind::File) {
            SaveActiveFile();
            targetFile = t->fullPath;
        } else {
            for (const auto& r : explorerRows) {
                if (!r.isDir && r.ext == ".bst") {
                    targetFile = r.fullPath;
                    break;
                }
            }
        }
        if (targetFile.empty()) {
            outputLines.push_back("[Boost IDE] Derlenecek .bst dosyası bulunamadı. Önce bir .bst dosyası açın.");
            bottomPanelVisible = true;
            InvalidateRect(hwnd, nullptr, FALSE);
            return;
        }

        if (buildThread.joinable()) {
            buildThread.join();
        }
        isBuilding.store(true);
        bottomPanelVisible = true;
        statusMessage = boost_i18n_tr("status.building");
        outputLines.clear();
        outputLines.push_back("[Boost IDE] Derleme başlatıldı: " + targetFile);
        InvalidateRect(hwnd, nullptr, FALSE);

        buildThread = std::thread([this, targetFile, buildKind]() {
            std::vector<char> logBuf(65536u, '\0');
            const int32_t rc = boost_ide_build_target(targetFile.c_str(), buildKind, nullptr, logBuf.data(), logBuf.size());
            {
                std::lock_guard<std::mutex> lock(buildMtx);
                pendingBuildLog = logBuf.data();
                pendingBuildCode = rc;
            }
            isBuilding.store(false);
            if (hwnd != nullptr) {
                PostMessageW(hwnd, WM_BOOST_BUILD_DONE, 0u, 0);
            }
        });
    }

    void RunProjectSearch() {
        searchResults.clear();
        if (searchQuery.empty()) {
            return;
        }
        const std::string qLow = ToLowerAscii(searchQuery);
        for (const auto& row : explorerRows) {
            if (row.isDir) {
                continue;
            }
            if (row.ext != ".bst" && row.ext != ".bsd" && row.ext != ".bsa" && row.ext != ".bscx" &&
                row.ext != ".txt" && row.ext != ".md") {
                continue;
            }
            std::ifstream ifs(std::filesystem::path(ToWide(row.fullPath)), std::ios::binary);
            if (!ifs.is_open()) {
                continue;
            }
            std::string line;
            int32_t ln = 0;
            while (std::getline(ifs, line)) {
                ++ln;
                if (ToLowerAscii(line).find(qLow) != std::string::npos) {
                    SearchMatch m;
                    m.filePath = row.fullPath;
                    m.fileName = row.name;
                    m.lineNum = ln;
                    m.preview = line.substr(0u, 80u);
                    searchResults.push_back(std::move(m));
                    if (searchResults.size() >= 120u) {
                        return;
                    }
                }
            }
        }
    }

    void InstallPackageById(const std::string& pkgId) {
        char msg[512] = {};
        const int32_t rc = pkgBridge.Install(pkgId.c_str(), workspaceDir.c_str(), msg, sizeof(msg));
        RefreshPackages();
        if (pkgId == "boost-rules-ai") {
            RefreshExplorer();
        }
        extToastMsg = (msg[0] != '\0') ? std::string(msg) : (rc == 0 ? (pkgId + " kuruldu.") : ("Kurulum hatası: " + pkgId));
        statusMessage = extToastMsg;
        outputLines.push_back("[Boost Marketplace] " + extToastMsg);
        InvalidateRect(hwnd, nullptr, FALSE);
    }

    void UninstallPackageById(const std::string& pkgId) {
        char msg[512] = {};
        const int32_t rc = pkgBridge.Uninstall(pkgId.c_str(), msg, sizeof(msg));
        RefreshPackages();
        extToastMsg = (msg[0] != '\0') ? std::string(msg) : (rc == 0 ? (pkgId + " kaldırıldı.") : ("Kaldırma hatası: " + pkgId));
        statusMessage = extToastMsg;
        InvalidateRect(hwnd, nullptr, FALSE);
    }

    void BuildLocalPluginTriplet() {
        static constexpr std::array<const char*, 4> kCats = { "Tasarım", "Kod", "3D", "Destek" };
        std::string src;
        for (const auto& l : pluginSourceLines) {
            src.append(l);
            src.push_back('\n');
        }
        const std::filesystem::path outDir = std::filesystem::path(ToWide(workspaceDir)) / L"packages";
        std::error_code ec;
        std::filesystem::create_directories(outDir, ec);
        std::string outDirUtf8;
        WideToUtf8(outDir.wstring(), outDirUtf8);

        char p1[512] = {}, p2[512] = {}, p3[512] = {}, err[512] = {};
        const int32_t rc = pkgBridge.BuildTriplet(
            pluginId.c_str(),
            pluginDisplayName.c_str(),
            kCats[static_cast<size_t>(std::clamp(pluginCategoryIdx, 0, 3))],
            src.c_str(),
            outDirUtf8.c_str(),
            p1, sizeof(p1), p2, sizeof(p2), p3, sizeof(p3), err, sizeof(err)
        );
        if (rc == 0) {
            pluginBuildStatus = std::string("Başarılı! Üretildi: ") + p1 + " | " + p2 + " | " + p3;
            RefreshExplorer();
        } else {
            pluginBuildStatus = std::string("Hata: ") + (err[0] != '\0' ? err : "Üçlü paket üretilemedi.");
        }
        statusMessage = pluginBuildStatus;
        InvalidateRect(hwnd, nullptr, FALSE);
    }

    void AddLocalPluginFromDisk() {
        std::string pBpack, pBpackExt, pB7zip;
        if (!PickSingleFileDialog(hwnd, L"1/3 — .bpack Manifest Dosyasını Seç", L"Boost Package (.bpack)", L"*.bpack", pBpack)) {
            return;
        }
        if (!PickSingleFileDialog(hwnd, L"2/3 — .bpackext Kaynak/IR Dosyasını Seç", L"Boost Package Ext (.bpackext)", L"*.bpackext", pBpackExt)) {
            return;
        }
        if (!PickSingleFileDialog(hwnd, L"3/3 — .b7zip Arşiv Dosyasını Seç", L"Boost 7Zip (.b7zip)", L"*.b7zip", pB7zip)) {
            return;
        }
        char msg[512] = {};
        const int32_t rc = pkgBridge.InstallTriplet(pBpack.c_str(), pBpackExt.c_str(), pB7zip.c_str(), msg, sizeof(msg));
        RefreshPackages();
        pluginBuildStatus = (msg[0] != '\0') ? std::string(msg) : (rc == 0 ? "Yerel eklenti Installed listesine eklendi!" : "Doğrulama başarısız.");
        statusMessage = pluginBuildStatus;
        activityView = IdeActivityView::Extensions;
        sideBarVisible = true;
        InvalidateRect(hwnd, nullptr, FALSE);
    }

    void RefreshLocalizedTabTitles() {
        for (auto& t : tabs) {
            if (t.kind == TabKind::Welcome) {
                t.title = boost_i18n_tr("tab.welcome");
            } else if (t.kind == TabKind::ReleaseNotes) {
                t.title = boost_i18n_tr("tab.release_notes");
            } else if (t.kind == TabKind::AuthorPlugin) {
                t.title = boost_i18n_tr("tab.author_plugin");
            }
        }
    }

    // ========================================================================
    // Çizim (Paint) Bölümleri — VS Code Modern Dark
    // ========================================================================

    void PaintTopBar(HDC dc) {
        const int32_t topH = S(IdeMetrics::kTopBarHeight);
        FillSolidRect(dc, RECT{ 0, 0, clientW, topH }, IdePalette::kTitleBarBg);
        FillSolidRect(dc, RECT{ 0, topH - 1, clientW, topH }, IdePalette::kBorderSubtle);

        // Sol: 20x20 Boost logosu
        int32_t x = S(12);
        if (logoSmall != nullptr) {
            DrawIconEx(dc, x, (topH - S(20)) / 2, logoSmall, S(20), S(20), 0u, nullptr, DI_NORMAL);
        }
        x += S(28);

        // 6 üst menü öğesi (6 dilde boost_i18n_tr ile)
        const std::array<const char*, 6> menuKeys = {
            "menu.file", "menu.edit", "menu.selection", "menu.view", "menu.build", "menu.author_plugin"
        };
        for (int32_t i = 0; i < 6; ++i) {
            const char* label = boost_i18n_tr(menuKeys[static_cast<size_t>(i)]);
            const int32_t tw = MeasureTextWidthUtf8(dc, label, fontUi.Get());
            const int32_t bw = tw + S(16);
            RECT r{ x, S(4), x + bw, topH - S(4) };
            hitZones.push_back({ r, HitKind::TopMenu, i, 0 });
            const bool active = (openTopMenuIdx == i) || (i == 5 && centerMode == IdeCenterMode::AuthorPlugin);
            const bool hov = (hoverKind == HitKind::TopMenu && hoverA == i);
            if (active || hov) {
                d2d.DrawRoundedRect(dc, r, 4.0f, active ? IdePalette::kRowHoverBg : IdePalette::kCardBg, IdePalette::kBorderSubtle, false);
            }
            DrawTextUtf8(dc, label, r, fontUi.Get(),
                         (i == 5 && centerMode == IdeCenterMode::AuthorPlugin) ? IdePalette::kAccentPrimary : IdePalette::kTextPrimary,
                         DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            x += bw + S(2);
        }

        // Sağ: Panel geçiş ikonları + 46x36 vektörel —, □, ×
        const int32_t wb = S(IdeMetrics::kWinBtnWidth);
        const int32_t winLeft = clientW - wb * 3;

        RECT sideBtn{ winLeft - S(68), S(6), winLeft - S(40), topH - S(6) };
        RECT botBtn{ winLeft - S(36), S(6), winLeft - S(8), topH - S(6) };
        hitZones.push_back({ sideBtn, HitKind::ToggleSideBar, 0, 0 });
        hitZones.push_back({ botBtn, HitKind::ToggleBottomPanel, 0, 0 });
        if (hoverKind == HitKind::ToggleSideBar) {
            d2d.DrawRoundedRect(dc, sideBtn, 4.0f, IdePalette::kWinBtnHover, IdePalette::kBorderSubtle, false);
        }
        if (hoverKind == HitKind::ToggleBottomPanel) {
            d2d.DrawRoundedRect(dc, botBtn, 4.0f, IdePalette::kWinBtnHover, IdePalette::kBorderSubtle, false);
        }
        d2d.DrawLayoutToggleIcon(dc, sideBtn, false, sideBarVisible, IdePalette::kTextPrimary, dpiScale);
        d2d.DrawLayoutToggleIcon(dc, botBtn, true, bottomPanelVisible, IdePalette::kTextPrimary, dpiScale);

        // Orta: Yuvarlatılmış arama/komut çubuğu (#222222, 1px #3C3C3C)
        const int32_t searchMaxW = S(420);
        const int32_t availLeft = x + S(16);
        const int32_t availRight = sideBtn.left - S(16);
        if (availRight - availLeft > S(140)) {
            const int32_t sw = std::min(searchMaxW, availRight - availLeft);
            const int32_t sx = (availLeft + availRight - sw) / 2;
            RECT sr{ sx, S(6), sx + sw, topH - S(6) };
            hitZones.push_back({ sr, HitKind::TopSearchBox, 0, 0 });
            d2d.DrawRoundedRect(dc, sr, 6.0f, IdePalette::kInputBg, IdePalette::kBorderInput, true);
            DrawTextUtf8(dc, workspaceName + " — Boost v5.5.0", sr, fontUiSmall.Get(),
                         IdePalette::kTextSecondary, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        }

        // Pencere butonları (0: Min, 1: Max, 2: Close)
        for (int32_t i = 0; i < 3; ++i) {
            RECT wr{ winLeft + i * wb, 0, winLeft + (i + 1) * wb, topH - 1 };
            hitZones.push_back({ wr, HitKind::WinControl, i, 0 });
            if (hoverKind == HitKind::WinControl && hoverA == i) {
                FillSolidRect(dc, wr, i == 2 ? IdePalette::kWinCloseHover : IdePalette::kWinBtnHover);
            }
            const int32_t cx = (wr.left + wr.right) / 2;
            const int32_t cy = (wr.top + wr.bottom) / 2;
            if (i == 0) {
                FillSolidRect(dc, RECT{ cx - S(5), cy, cx + S(5), cy + 1 }, IdePalette::kTextPrimary);
            } else if (i == 1) {
                ScopedGdiObj<HBRUSH> br(CreateSolidBrush(ToColorRef(IdePalette::kTextPrimary)));
                RECT sq{ cx - S(5), cy - S(5), cx + S(5), cy + S(5) };
                FrameRect(dc, &sq, br.Get());
            } else {
                d2d.DrawCloseGlyph(dc, wr, 4.5f * dpiScale, IdePalette::kTextWhite, 1.25f * dpiScale);
            }
        }
    }

    void PaintActivityBar(HDC dc, int32_t topY, int32_t botY) {
        const int32_t actW = S(IdeMetrics::kActivityBarWidth);
        FillSolidRect(dc, RECT{ 0, topY, actW, botY }, IdePalette::kActivityBarBg);
        FillSolidRect(dc, RECT{ actW - 1, topY, actW, botY }, IdePalette::kBorderSubtle);

        // 5 üst ikon
        const int32_t itemH = S(48);
        for (int32_t i = 0; i < 5; ++i) {
            RECT ir{ 0, topY + i * itemH, actW - 1, topY + (i + 1) * itemH };
            hitZones.push_back({ ir, HitKind::ActivityItem, i, 0 });
            const bool active = sideBarVisible && (static_cast<int32_t>(activityView) == i);
            const bool hov = (hoverKind == HitKind::ActivityItem && hoverA == i);
            if (active) {
                // Aktif öğenin sol kenarında 2px #0078D4 dikey vurgu çizgisi!
                FillSolidRect(dc, RECT{ 0, ir.top + S(6), S(2), ir.bottom - S(6) }, IdePalette::kAccentPrimary);
            }
            const uint32_t iconRgb = (active || hov) ? IdePalette::kTextWhite : IdePalette::kTextSecondary;
            d2d.DrawActivityIcon(dc, ir, static_cast<IdeActivityView>(i), iconRgb, dpiScale);
        }

        // En altta 6 dilli Dil Seçici Butonu (TR / EN / ES / RU / DE / AF)
        RECT langBtn{ S(6), botY - S(40), actW - S(7), botY - S(8) };
        hitZones.push_back({ langBtn, HitKind::LangPickerBtn, 0, 0 });
        const bool lHov = (hoverKind == HitKind::LangPickerBtn) || langMenuOpen;
        d2d.DrawRoundedRect(dc, langBtn, 5.0f,
                            lHov ? IdePalette::kAccentPrimary : IdePalette::kCardBg,
                            lHov ? IdePalette::kAccentPrimary : IdePalette::kBorderInput, true);
        DrawTextUtf8(dc, boost_i18n_lang_code(boost_i18n_get_lang()), langBtn, fontUiBold.Get(),
                     IdePalette::kTextWhite, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    void PaintExtensionsSidebar(HDC dc, const RECT& panel) {
        // Başlık + Yenile butonu
        RECT hdr{ panel.left + S(12), panel.top + S(8), panel.right - S(36), panel.top + S(28) };
        DrawTextUtf8(dc, boost_i18n_tr("ext.title"), hdr, fontUiSmall.Get(),
                     IdePalette::kTextSecondary, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        RECT refBtn{ panel.right - S(30), panel.top + S(6), panel.right - S(8), panel.top + S(28) };
        hitZones.push_back({ refBtn, HitKind::ExtRefreshBtn, 0, 0 });
        if (hoverKind == HitKind::ExtRefreshBtn) {
            d2d.DrawRoundedRect(dc, refBtn, 4.0f, IdePalette::kRowHoverBg, IdePalette::kBorderSubtle, false);
        }
        DrawTextUtf8(dc, "↻", refBtn, fontUiBold.Get(), IdePalette::kTextPrimary, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

        // Canlı "Search Extensions in Marketplace" arama kutusu
        RECT searchR{ panel.left + S(12), panel.top + S(34), panel.right - S(12), panel.top + S(62) };
        hitZones.push_back({ searchR, HitKind::ExtSearchBox, 0, 0 });
        const bool focused = (inputFocus == InputFocus::ExtSearch);
        d2d.DrawRoundedRect(dc, searchR, 4.0f, IdePalette::kInputBg,
                            focused ? IdePalette::kAccentPrimary : IdePalette::kBorderInput, true);
        RECT searchTextR{ searchR.left + S(8), searchR.top, searchR.right - S(8), searchR.bottom };
        if (extQuery.empty()) {
            DrawTextUtf8(dc, boost_i18n_tr("ext.search_placeholder"), searchTextR, fontUiSmall.Get(),
                         IdePalette::kTextMuted, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        } else {
            DrawTextUtf8(dc, extQuery + (focused && caretVisible ? "|" : ""), searchTextR, fontUiSmall.Get(),
                         IdePalette::kTextWhite, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        }

        // Bildirim şeridi (kurulum/kaldırma geri bildirimi)
        int32_t listTop = searchR.bottom + S(8);
        if (!extToastMsg.empty()) {
            RECT toastR{ panel.left + S(12), listTop, panel.right - S(12), listTop + S(26) };
            d2d.DrawRoundedRect(dc, toastR, 4.0f, IdePalette::kRowSelectedBg, IdePalette::kAccentPrimary, true);
            DrawTextUtf8(dc, extToastMsg, RECT{ toastR.left + S(6), toastR.top, toastR.right - S(6), toastR.bottom },
                         fontUiSmall.Get(), IdePalette::kTextWhite, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            listTop = toastR.bottom + S(6);
        }

        // Kaydırılabilir paket listesi (Installed + Marketplace)
        const int32_t savedDc = SaveDC(dc);
        IntersectClipRect(dc, panel.left, listTop, panel.right - 1, panel.bottom);

        int32_t y = listTop - extScrollY;
        const int32_t cardH = S(IdeMetrics::kExtCardHeight);

        auto drawSection = [&](const std::string& title, const std::vector<BoostPackageInfo>& list, bool isInstalledList) {
            RECT secR{ panel.left + S(8), y, panel.right - S(8), y + S(22) };
            if (secR.bottom >= listTop && secR.top <= panel.bottom) {
                d2d.DrawChevron(dc, RECT{ secR.left, secR.top + S(3), secR.left + S(16), secR.bottom - S(3) },
                                true, IdePalette::kTextSecondary, dpiScale);
                DrawTextUtf8(dc, title, RECT{ secR.left + S(18), secR.top, secR.right, secR.bottom },
                             fontUiSmall.Get(), IdePalette::kTextPrimary, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            }
            y += S(24);

            for (int32_t i = 0; i < static_cast<int32_t>(list.size()); ++i) {
                const auto& pkg = list[static_cast<size_t>(i)];
                RECT card{ panel.left + S(8), y, panel.right - S(8), y + cardH - S(4) };
                if (card.bottom >= listTop && card.top <= panel.bottom) {
                    const bool hov = (hoverKind == (isInstalledList ? HitKind::ExtUninstallBtn : HitKind::ExtInstallBtn) && hoverA == i);
                    d2d.DrawRoundedRect(dc, card, 4.0f, hov ? IdePalette::kCardHoverBg : IdePalette::kSideBarBg, IdePalette::kBorderSubtle, false);

                    // 36x36 renkli yuvarlatılmış paket rozeti
                    RECT badge{ card.left + S(6), card.top + S(10), card.left + S(42), card.top + S(46) };
                    d2d.DrawRoundedRect(dc, badge, 6.0f, pkg.badge_rgb ? pkg.badge_rgb : IdePalette::kAccentPrimary, IdePalette::kBorderSubtle, false);
                    std::string initials;
                    if (pkg.display_name[0] != '\0') {
                        initials.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(pkg.display_name[0]))));
                    }
                    const char* sp = std::strchr(pkg.display_name, ' ');
                    if (sp != nullptr && sp[1] != '\0') {
                        initials.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(sp[1]))));
                    }
                    DrawTextUtf8(dc, initials, badge, fontUiBold.Get(), IdePalette::kTextWhite, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

                    // Kalın paket adı
                    DrawTextUtf8(dc, pkg.display_name, RECT{ badge.right + S(8), card.top + S(4), card.right - S(6), card.top + S(22) },
                                 fontUiBold.Get(), IdePalette::kTextWhite, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
                    // 1 satır açıklama
                    DrawTextUtf8(dc, pkg.description, RECT{ badge.right + S(8), card.top + S(22), card.right - S(6), card.top + S(40) },
                                 fontUiSmall.Get(), IdePalette::kTextSecondary, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

                    // Alt satır: Boost + mavi onay rozeti + sağda Install/Uninstall butonu
                    RECT verBadge{ badge.right + S(8), card.top + S(46), badge.right + S(20), card.top + S(58) };
                    d2d.DrawVerifiedBadge(dc, verBadge, IdePalette::kAccentPrimary, IdePalette::kTextWhite);
                    DrawTextUtf8(dc, pkg.publisher, RECT{ verBadge.right + S(4), card.top + S(43), card.right - S(72), card.top + S(61) },
                                 fontUiSmall.Get(), IdePalette::kTextSecondary, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

                    RECT actBtn{ card.right - S(68), card.top + S(44), card.right - S(4), card.top + S(64) };
                    hitZones.push_back({ actBtn, isInstalledList ? HitKind::ExtUninstallBtn : HitKind::ExtInstallBtn, i, 0 });
                    const uint32_t btnBg = isInstalledList
                                               ? (hov ? IdePalette::kBorderHover : IdePalette::kBorderInput)
                                               : (hov ? IdePalette::kAccentHover : IdePalette::kAccentPrimary);
                    d2d.DrawRoundedRect(dc, actBtn, 3.0f, btnBg, btnBg, false);
                    DrawTextUtf8(dc, boost_i18n_tr(isInstalledList ? "ext.uninstall" : "ext.install"), actBtn,
                                 fontUiSmall.Get(), IdePalette::kTextWhite, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                }
                y += cardH;
            }
        };

        drawSection(std::string(boost_i18n_tr("ext.installed")) + " (" + std::to_string(extInstalled.size()) + ")", extInstalled, true);
        drawSection(std::string(boost_i18n_tr("ext.recommended")) + " (" + std::to_string(extMarketplace.size()) + ")", extMarketplace, false);

        RestoreDC(dc, savedDc);
    }

    void PaintExplorerSidebar(HDC dc, const RECT& panel) {
        RECT hdr{ panel.left + S(12), panel.top + S(8), panel.right - S(12), panel.top + S(28) };
        DrawTextUtf8(dc, boost_i18n_tr("act.explorer"), hdr, fontUiSmall.Get(),
                     IdePalette::kTextSecondary, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        // + Dosya, + Klasör, Klasör Aç butonları
        const std::array<const char*, 3> actLabels = { "+ Dosya", "+ Klasör", "Klasör Aç" };
        const int32_t btnW = (panel.right - panel.left - S(32)) / 3;
        for (int32_t i = 0; i < 3; ++i) {
            RECT br{ panel.left + S(12) + i * (btnW + S(4)), panel.top + S(32), panel.left + S(12) + (i + 1) * btnW + i * S(4), panel.top + S(56) };
            hitZones.push_back({ br, HitKind::ExplorerAction, i, 0 });
            const bool hov = (hoverKind == HitKind::ExplorerAction && hoverA == i);
            d2d.DrawRoundedRect(dc, br, 4.0f, hov ? IdePalette::kCardHoverBg : IdePalette::kCardBg, IdePalette::kBorderSubtle, true);
            DrawTextUtf8(dc, actLabels[static_cast<size_t>(i)], br, fontUiSmall.Get(), IdePalette::kTextPrimary, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }

        const int32_t outlineH = S(156);
        const int32_t treeTop = panel.top + S(64);
        const int32_t treeBot = std::max<int32_t>(treeTop + S(40), static_cast<int32_t>(panel.bottom) - outlineH);
        const int32_t rowH = S(24);

        const int32_t savedDc = SaveDC(dc);
        IntersectClipRect(dc, panel.left, treeTop, panel.right - 1, treeBot);
        int32_t y = treeTop - explorerScroll * rowH;
        for (int32_t i = 0; i < static_cast<int32_t>(explorerRows.size()); ++i) {
            const auto& row = explorerRows[static_cast<size_t>(i)];
            RECT rr{ panel.left, y, panel.right - 1, y + rowH };
            if (rr.bottom >= treeTop && rr.top <= treeBot) {
                hitZones.push_back({ rr, HitKind::ExplorerRow, i, 0 });
                const bool sel = (selectedExplorerIdx == i);
                const bool hov = (hoverKind == HitKind::ExplorerRow && hoverA == i);
                if (sel) {
                    FillSolidRect(dc, rr, IdePalette::kRowSelectedBg);
                } else if (hov) {
                    FillSolidRect(dc, rr, IdePalette::kRowHoverBg);
                }
                const int32_t indent = panel.left + S(12) + row.depth * S(14);
                if (row.isDir) {
                    const bool exp = (collapsedDirs.find(row.fullPath) == collapsedDirs.end());
                    d2d.DrawChevron(dc, RECT{ indent, rr.top + S(4), indent + S(14), rr.bottom - S(4) }, exp, IdePalette::kTextSecondary, dpiScale);
                } else {
                    uint32_t dotRgb = IdePalette::kTextSecondary;
                    if (row.ext == ".bst") dotRgb = IdePalette::kAccentPrimary;
                    else if (row.ext == ".bsd") dotRgb = IdePalette::kStatusSuccess;
                    else if (row.ext == ".txt" || row.ext == ".md") dotRgb = IdePalette::kStatusWarning;
                    FillSolidRect(dc, RECT{ indent + S(4), rr.top + S(9), indent + S(10), rr.top + S(15) }, dotRgb);
                }
                DrawTextUtf8(dc, row.name, RECT{ indent + S(18), rr.top, rr.right - S(8), rr.bottom },
                             fontUiSmall.Get(), sel ? IdePalette::kTextWhite : IdePalette::kTextPrimary,
                             DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            }
            y += rowH;
        }
        RestoreDC(dc, savedDc);

        // Altta OUTLINE sembol haritası
        FillSolidRect(dc, RECT{ panel.left, treeBot, panel.right - 1, treeBot + 1 }, IdePalette::kBorderSubtle);
        DrawTextUtf8(dc, "OUTLINE", RECT{ panel.left + S(12), treeBot + S(4), panel.right - S(12), treeBot + S(24) },
                     fontUiSmall.Get(), IdePalette::kTextSecondary, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        int32_t oy = treeBot + S(26);
        for (int32_t i = 0; i < static_cast<int32_t>(outlineSymbols.size()) && oy + S(20) < panel.bottom; ++i) {
            const auto& sym = outlineSymbols[static_cast<size_t>(i)];
            RECT orr{ panel.left + S(8), oy, panel.right - S(8), oy + S(20) };
            hitZones.push_back({ orr, HitKind::OutlineRow, i, 0 });
            if (hoverKind == HitKind::OutlineRow && hoverA == i) {
                FillSolidRect(dc, orr, IdePalette::kRowHoverBg);
            }
            const std::string lbl = std::string(sym.kind) + "  " + sym.name + "  :" + std::to_string(sym.line);
            DrawTextUtf8(dc, lbl, orr, fontUiSmall.Get(), IdePalette::kTextPrimary, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            oy += S(22);
        }
    }

    void PaintSearchSidebar(HDC dc, const RECT& panel) {
        DrawTextUtf8(dc, boost_i18n_tr("act.search"), RECT{ panel.left + S(12), panel.top + S(8), panel.right - S(12), panel.top + S(28) },
                     fontUiSmall.Get(), IdePalette::kTextSecondary, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        RECT box{ panel.left + S(12), panel.top + S(34), panel.right - S(12), panel.top + S(62) };
        hitZones.push_back({ box, HitKind::SearchInputBox, 0, 0 });
        const bool foc = (inputFocus == InputFocus::ProjectSearch);
        d2d.DrawRoundedRect(dc, box, 4.0f, IdePalette::kInputBg, foc ? IdePalette::kAccentPrimary : IdePalette::kBorderInput, true);
        DrawTextUtf8(dc, searchQuery.empty() ? "Proje içinde ara..." : (searchQuery + (foc && caretVisible ? "|" : "")),
                     RECT{ box.left + S(8), box.top, box.right - S(8), box.bottom }, fontUiSmall.Get(),
                     searchQuery.empty() ? IdePalette::kTextMuted : IdePalette::kTextWhite, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

        int32_t y = box.bottom + S(10);
        for (int32_t i = 0; i < static_cast<int32_t>(searchResults.size()) && y + S(34) < panel.bottom; ++i) {
            const auto& m = searchResults[static_cast<size_t>(i)];
            RECT mr{ panel.left + S(8), y, panel.right - S(8), y + S(34) };
            hitZones.push_back({ mr, HitKind::SearchResultRow, i, 0 });
            if (hoverKind == HitKind::SearchResultRow && hoverA == i) {
                FillSolidRect(dc, mr, IdePalette::kRowHoverBg);
            }
            DrawTextUtf8(dc, m.fileName + ":" + std::to_string(m.lineNum), RECT{ mr.left + S(6), mr.top + S(2), mr.right - S(6), mr.top + S(17) },
                         fontUiSmall.Get(), IdePalette::kAccentPrimary, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            DrawTextUtf8(dc, m.preview, RECT{ mr.left + S(6), mr.top + S(17), mr.right - S(6), mr.bottom },
                         fontUiSmall.Get(), IdePalette::kTextSecondary, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            y += S(36);
        }
    }

    void PaintBuildSidebar(HDC dc, const RECT& panel) {
        DrawTextUtf8(dc, boost_i18n_tr("act.build"), RECT{ panel.left + S(12), panel.top + S(8), panel.right - S(12), panel.top + S(28) },
                     fontUiSmall.Get(), IdePalette::kTextSecondary, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        const std::array<std::pair<const char*, int32_t>, 7> targets = {{
            { "Start — Windows EXE (PE64)", BOOST_IDE_BUILD_EXE },
            { "Windows GUI EXE (.bst + .bsd)", BOOST_IDE_BUILD_GUI_EXE },
            { "Linux ELF64 (x86-64)", kIdeBuildLinuxElf64 },
            { "macOS Mach-O64 (x86-64)", kIdeBuildMacosMacho64 },
            { "Windows DLL", BOOST_IDE_BUILD_DLL },
            { "Boost BIB v2", BOOST_IDE_BUILD_BIB },
            { "BCFMLZU (_bin_ / _hash_ / w11)", BOOST_IDE_BUILD_BCFMLZU }
        }};

        int32_t y = panel.top + S(36);
        for (int32_t i = 0; i < static_cast<int32_t>(targets.size()); ++i) {
            RECT br{ panel.left + S(12), y, panel.right - S(12), y + S(34) };
            hitZones.push_back({ br, HitKind::BuildTargetBtn, targets[static_cast<size_t>(i)].second, 0 });
            const bool primary = (i == 0);
            const bool hov = (hoverKind == HitKind::BuildTargetBtn && hoverA == targets[static_cast<size_t>(i)].second);
            const uint32_t bg = primary ? (hov ? IdePalette::kAccentHover : IdePalette::kAccentPrimary)
                                        : (hov ? IdePalette::kCardHoverBg : IdePalette::kCardBg);
            d2d.DrawRoundedRect(dc, br, 5.0f, bg, primary ? bg : IdePalette::kBorderSubtle, true);
            DrawTextUtf8(dc, targets[static_cast<size_t>(i)].first, RECT{ br.left + S(10), br.top, br.right - S(10), br.bottom },
                         fontUiSmall.Get(), IdePalette::kTextWhite, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            y += S(42);
        }
    }

    void PaintDesignerToolboxSidebar(HDC dc, const RECT& panel) {
        DrawTextUtf8(dc, boost_i18n_tr("act.designer"), RECT{ panel.left + S(12), panel.top + S(8), panel.right - S(12), panel.top + S(28) },
                     fontUiSmall.Get(), IdePalette::kTextSecondary, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        const std::array<const char*, 9> tools = {
            "+ Panel", "+ Button", "+ Label", "+ Input", "+ Box",
            "Geri Al (Undo)", "Yinele (Redo)", "Çoğalt (Duplicate)", "Sil (Delete)"
        };
        int32_t y = panel.top + S(36);
        for (int32_t i = 0; i < static_cast<int32_t>(tools.size()); ++i) {
            RECT br{ panel.left + S(12), y, panel.right - S(12), y + S(32) };
            hitZones.push_back({ br, HitKind::DesignerToolBtn, i, 0 });
            const bool hov = (hoverKind == HitKind::DesignerToolBtn && hoverA == i);
            d2d.DrawRoundedRect(dc, br, 4.0f, hov ? IdePalette::kCardHoverBg : IdePalette::kCardBg, IdePalette::kBorderSubtle, true);
            DrawTextUtf8(dc, tools[static_cast<size_t>(i)], RECT{ br.left + S(10), br.top, br.right - S(10), br.bottom },
                         fontUiSmall.Get(), IdePalette::kTextPrimary, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            y += S(38);
        }
    }

    void PaintSideBar(HDC dc, int32_t topY, int32_t botY) {
        if (!sideBarVisible) {
            return;
        }
        const int32_t leftX = S(IdeMetrics::kActivityBarWidth);
        const int32_t rightX = leftX + S(IdeMetrics::kSideBarWidth);
        RECT panel{ leftX, topY, rightX, botY };
        FillSolidRect(dc, panel, IdePalette::kSideBarBg);
        FillSolidRect(dc, RECT{ rightX - 1, topY, rightX, botY }, IdePalette::kBorderSubtle);

        switch (activityView) {
            case IdeActivityView::Explorer:   PaintExplorerSidebar(dc, panel); break;
            case IdeActivityView::Search:     PaintSearchSidebar(dc, panel); break;
            case IdeActivityView::Build:      PaintBuildSidebar(dc, panel); break;
            case IdeActivityView::Designer:   PaintDesignerToolboxSidebar(dc, panel); break;
            case IdeActivityView::Extensions: PaintExtensionsSidebar(dc, panel); break;
        }
    }

    void PaintTabBar(HDC dc, const RECT& area) {
        FillSolidRect(dc, area, IdePalette::kTabBarBg);
        FillSolidRect(dc, RECT{ area.left, area.bottom - 1, area.right, area.bottom }, IdePalette::kBorderSubtle);

        int32_t x = area.left;
        for (int32_t i = 0; i < static_cast<int32_t>(tabs.size()); ++i) {
            const auto& t = tabs[static_cast<size_t>(i)];
            const std::string title = t.title + (t.dirty ? " •" : "");
            const int32_t w = std::clamp(MeasureTextWidthUtf8(dc, title, fontUiSmall.Get()) + S(44), S(104), S(220));
            if (x + w > area.right) {
                break;
            }
            RECT tr{ x, area.top, x + w, area.bottom };
            const bool active = (i == activeTabIdx);
            const bool hov = (hoverKind == HitKind::TabItem && hoverA == i);
            hitZones.push_back({ tr, HitKind::TabItem, i, 0 });

            FillSolidRect(dc, tr, active ? IdePalette::kTabActiveBg : (hov ? IdePalette::kTabHoverBg : IdePalette::kTabBarBg));
            if (active) {
                // Aktif sekme üstünde 1px #0078D4 vurgu çizgisi
                FillSolidRect(dc, RECT{ tr.left, tr.top, tr.right, tr.top + S(2) }, IdePalette::kAccentPrimary);
            }
            FillSolidRect(dc, RECT{ tr.right - 1, tr.top, tr.right, tr.bottom }, IdePalette::kBorderSubtle);

            DrawTextUtf8(dc, title, RECT{ tr.left + S(10), tr.top, tr.right - S(26), tr.bottom },
                         fontUiSmall.Get(), active ? IdePalette::kTextWhite : IdePalette::kTextSecondary,
                         DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

            RECT cr{ tr.right - S(24), tr.top + S(8), tr.right - S(6), tr.bottom - S(8) };
            hitZones.push_back({ cr, HitKind::TabClose, i, 0 });
            const bool cHov = (hoverKind == HitKind::TabClose && hoverA == i);
            if (cHov) {
                d2d.DrawRoundedRect(dc, cr, 3.0f, IdePalette::kRowHoverBg, IdePalette::kBorderSubtle, false);
            }
            d2d.DrawCloseGlyph(dc, cr, 3.5f * dpiScale, cHov ? IdePalette::kTextWhite : IdePalette::kTextSecondary, 1.2f * dpiScale);
            x += w;
        }
    }

    void PaintWelcomeView(HDC dc, const RECT& area) {
        FillSolidRect(dc, area, IdePalette::kWelcomeBg);
        const int32_t padX = std::max<int32_t>(S(32), (static_cast<int32_t>(area.right - area.left) - S(820)) / 2);
        const int32_t x0 = static_cast<int32_t>(area.left) + padX;
        const int32_t contentW = std::min<int32_t>(S(820), static_cast<int32_t>(area.right - area.left) - S(48));
        int32_t y = area.top + S(32);

        // Büyük "Boost Studio" başlığı
        DrawTextUtf8(dc, "Boost Studio", RECT{ x0, y, x0 + contentW, y + S(38) },
                     fontTitleLarge.Get(), IdePalette::kTextWhite, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        y += S(40);
        DrawTextUtf8(dc, boost_i18n_tr("welcome.subtitle"), RECT{ x0, y, x0 + contentW, y + S(22) },
                     fontUi.Get(), IdePalette::kTextSecondary, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        y += S(34);

        // Öne çıkan koyu kart (#252526)
        RECT hero{ x0, y, x0 + contentW, y + S(96) };
        d2d.DrawRoundedRect(dc, hero, 8.0f, IdePalette::kCardBg, IdePalette::kBorderSubtle, true);
        FillSolidRect(dc, RECT{ hero.left, hero.top + S(8), hero.left + S(3), hero.bottom - S(8) }, IdePalette::kAccentPrimary);

        DrawTextUtf8(dc, "Boost Native 5.5 — 45 Paket & Win/Linux/Mac Derleme",
                     RECT{ hero.left + S(18), hero.top + S(14), hero.right - S(220), hero.top + S(38) },
                     fontHeading.Get(), IdePalette::kTextWhite, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        DrawTextUtf8(dc, "Sıfır cl.exe yerel PE64 / ELF64 / Mach-O64, Boost Rules (AI Release) ve 6 dil desteği.",
                     RECT{ hero.left + S(18), hero.top + S(42), hero.right - S(220), hero.top + S(66) },
                     fontUiSmall.Get(), IdePalette::kTextSecondary, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

        RECT heroBtn{ hero.right - S(204), hero.top + S(30), hero.right - S(18), hero.top + S(66) };
        hitZones.push_back({ heroBtn, HitKind::WelcomeActionBtn, 0, 0 });
        d2d.DrawRoundedRect(dc, heroBtn, 5.0f,
                            (hoverKind == HitKind::WelcomeActionBtn && hoverA == 0) ? IdePalette::kAccentHover : IdePalette::kAccentPrimary,
                            IdePalette::kAccentPrimary, false);
        DrawTextUtf8(dc, "Eklenti Mağazasını Aç", heroBtn, fontUiBold.Get(), IdePalette::kTextWhite, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        y = hero.bottom + S(28);

        // İki sütunlu alt düzen: Sol (Start + Recent), Sağ (Walkthroughs)
        const int32_t colGap = S(32);
        const int32_t colW = (contentW - colGap) / 2;
        const int32_t rightX = x0 + colW + colGap;

        // Sol: Start
        DrawTextUtf8(dc, boost_i18n_tr("welcome.start"), RECT{ x0, y, x0 + colW, y + S(24) },
                     fontHeading.Get(), IdePalette::kTextPrimary, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        const std::array<std::pair<const char*, int32_t>, 4> startItems = {{
            { boost_i18n_tr("welcome.new_file"), 1 },
            { boost_i18n_tr("welcome.open_folder"), 2 },
            { boost_i18n_tr("menu.author_plugin"), 3 },
            { boost_i18n_tr("tab.release_notes"), 4 }
        }};
        int32_t sy = y + S(30);
        for (const auto& [lbl, actId] : startItems) {
            RECT r{ x0, sy, x0 + colW, sy + S(26) };
            hitZones.push_back({ r, HitKind::WelcomeActionBtn, actId, 0 });
            if (hoverKind == HitKind::WelcomeActionBtn && hoverA == actId) {
                FillSolidRect(dc, r, IdePalette::kRowHoverBg);
            }
            DrawTextUtf8(dc, lbl, RECT{ r.left + S(6), r.top, r.right, r.bottom }, fontUi.Get(),
                         IdePalette::kAccentPrimary, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            sy += S(28);
        }

        // Sol: Recent
        sy += S(16);
        DrawTextUtf8(dc, boost_i18n_tr("welcome.recent"), RECT{ x0, sy, x0 + colW, sy + S(24) },
                     fontHeading.Get(), IdePalette::kTextPrimary, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        sy += S(28);
        int32_t recShown = 0;
        for (int32_t i = 0; i < static_cast<int32_t>(explorerRows.size()) && recShown < 5; ++i) {
            if (explorerRows[static_cast<size_t>(i)].isDir) {
                continue;
            }
            RECT r{ x0, sy, x0 + colW, sy + S(24) };
            hitZones.push_back({ r, HitKind::WelcomeRecentRow, i, 0 });
            if (hoverKind == HitKind::WelcomeRecentRow && hoverA == i) {
                FillSolidRect(dc, r, IdePalette::kRowHoverBg);
            }
            DrawTextUtf8(dc, explorerRows[static_cast<size_t>(i)].name, RECT{ r.left + S(6), r.top, r.right, r.bottom },
                         fontUiSmall.Get(), IdePalette::kTextPrimary, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            sy += S(24);
            ++recShown;
        }

        // Sağ: Walkthroughs kartları
        DrawTextUtf8(dc, boost_i18n_tr("welcome.walkthroughs"), RECT{ rightX, y, rightX + colW, y + S(24) },
                     fontHeading.Get(), IdePalette::kTextPrimary, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        const std::array<std::pair<const char*, const char*>, 2> wCards = {{
            { "Get Started with Boost", "İlk .bst projeni yerel PE64 / ELF64 / Mach-O64 olarak derle ve çalıştır." },
            { "Boost Rules AI ile Kod Yaz", "Boost Rules (AI Release) paketini tek tıkla kur ve rules.txt oluştur." }
        }};
        int32_t wy = y + S(32);
        for (int32_t i = 0; i < 2; ++i) {
            RECT wc{ rightX, wy, rightX + colW, wy + S(74) };
            hitZones.push_back({ wc, HitKind::WelcomeWalkthroughCard, i, 0 });
            const bool hov = (hoverKind == HitKind::WelcomeWalkthroughCard && hoverA == i);
            d2d.DrawRoundedRect(dc, wc, 6.0f, hov ? IdePalette::kCardHoverBg : IdePalette::kCardBg, IdePalette::kBorderSubtle, true);
            DrawTextUtf8(dc, wCards[static_cast<size_t>(i)].first, RECT{ wc.left + S(14), wc.top + S(10), wc.right - S(14), wc.top + S(32) },
                         fontUiBold.Get(), IdePalette::kTextWhite, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            DrawTextUtf8(dc, wCards[static_cast<size_t>(i)].second, RECT{ wc.left + S(14), wc.top + S(34), wc.right - S(14), wc.bottom - S(8) },
                         fontUiSmall.Get(), IdePalette::kTextSecondary, DT_LEFT | DT_WORDBREAK);
            wy += S(84);
        }
    }

    void PaintReleaseNotesView(HDC dc, const RECT& area) {
        FillSolidRect(dc, area, IdePalette::kWelcomeBg);
        const int32_t savedDc = SaveDC(dc);
        IntersectClipRect(dc, area.left, area.top, area.right, area.bottom);

        const int32_t x0 = static_cast<int32_t>(area.left) + S(36);
        const int32_t maxW = std::min<int32_t>(S(840), static_cast<int32_t>(area.right - area.left) - S(72));
        int32_t y = area.top + S(24) - releaseNotesScroll * S(24);

        for (const auto& line : releaseNotesLines) {
            if (y > area.bottom) {
                break;
            }
            if (line.rfind("# ", 0u) == 0u) {
                if (y + S(36) >= area.top) {
                    DrawTextUtf8(dc, line.substr(2u), RECT{ x0, y, x0 + maxW, y + S(34) }, fontTitleLarge.Get(), IdePalette::kTextWhite, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
                }
                y += S(40);
            } else if (line.rfind("## ", 0u) == 0u) {
                if (y + S(28) >= area.top) {
                    DrawTextUtf8(dc, line.substr(3u), RECT{ x0, y, x0 + maxW, y + S(26) }, fontHeading.Get(), IdePalette::kAccentPrimary, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
                }
                y += S(30);
            } else if (line.rfind("### ", 0u) == 0u) {
                if (y + S(24) >= area.top) {
                    DrawTextUtf8(dc, line.substr(4u), RECT{ x0, y, x0 + maxW, y + S(22) }, fontUiBold.Get(), IdePalette::kTextWhite, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
                }
                y += S(26);
            } else if (line == "---") {
                if (y + S(12) >= area.top) {
                    FillSolidRect(dc, RECT{ x0, y + S(6), x0 + maxW, y + S(7) }, IdePalette::kBorderSubtle);
                }
                y += S(16);
            } else if (!line.empty()) {
                if (y + S(22) >= area.top) {
                    std::string clean;
                    clean.reserve(line.size());
                    for (size_t ci = 0u; ci < line.size(); ++ci) {
                        if (line[ci] == '*' && ci + 1u < line.size() && line[ci + 1u] == '*') {
                            ++ci;
                            continue;
                        }
                        if (line[ci] == '`') {
                            continue;
                        }
                        clean.push_back(line[ci]);
                    }
                    const bool isBullet = (clean.rfind("- ", 0u) == 0u || clean.rfind("  - ", 0u) == 0u);
                    DrawTextUtf8(dc, clean, RECT{ x0, y, x0 + maxW, y + S(22) }, fontUi.Get(),
                                 isBullet ? IdePalette::kTextPrimary : IdePalette::kTextSecondary,
                                 DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
                }
                y += S(22);
            } else {
                y += S(10);
            }
        }
        RestoreDC(dc, savedDc);
    }

    void PaintAuthorPluginView(HDC dc, const RECT& area) {
        FillSolidRect(dc, area, IdePalette::kWelcomeBg);
        const int32_t x0 = static_cast<int32_t>(area.left) + S(32);
        const int32_t maxW = std::min<int32_t>(S(780), static_cast<int32_t>(area.right - area.left) - S(64));
        int32_t y = area.top + S(24);

        DrawTextUtf8(dc, boost_i18n_tr("plugin.title"), RECT{ x0, y, x0 + maxW, y + S(32) },
                     fontHeading.Get(), IdePalette::kTextWhite, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        y += S(40);

        // Paket Kimliği ve Görünen Ad alanları
        const int32_t halfW = (maxW - S(16)) / 2;
        DrawTextUtf8(dc, boost_i18n_tr("plugin.id"), RECT{ x0, y, x0 + halfW, y + S(18) }, fontUiSmall.Get(), IdePalette::kTextSecondary, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        DrawTextUtf8(dc, boost_i18n_tr("plugin.display_name"), RECT{ x0 + halfW + S(16), y, x0 + maxW, y + S(18) }, fontUiSmall.Get(), IdePalette::kTextSecondary, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        y += S(22);

        RECT idBox{ x0, y, x0 + halfW, y + S(34) };
        RECT nameBox{ x0 + halfW + S(16), y, x0 + maxW, y + S(34) };
        hitZones.push_back({ idBox, HitKind::PluginField, 0, 0 });
        hitZones.push_back({ nameBox, HitKind::PluginField, 1, 0 });
        d2d.DrawRoundedRect(dc, idBox, 4.0f, IdePalette::kInputBg, inputFocus == InputFocus::PluginId ? IdePalette::kAccentPrimary : IdePalette::kBorderInput, true);
        d2d.DrawRoundedRect(dc, nameBox, 4.0f, IdePalette::kInputBg, inputFocus == InputFocus::PluginName ? IdePalette::kAccentPrimary : IdePalette::kBorderInput, true);
        DrawTextUtf8(dc, pluginId + (inputFocus == InputFocus::PluginId && caretVisible ? "|" : ""),
                     RECT{ idBox.left + S(10), idBox.top, idBox.right - S(10), idBox.bottom }, fontCode.Get(), IdePalette::kTextWhite, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        DrawTextUtf8(dc, pluginDisplayName + (inputFocus == InputFocus::PluginName && caretVisible ? "|" : ""),
                     RECT{ nameBox.left + S(10), nameBox.top, nameBox.right - S(10), nameBox.bottom }, fontUi.Get(), IdePalette::kTextWhite, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        y += S(46);

        // Kategori hap seçici (Tasarım, Kod, 3D, Destek)
        DrawTextUtf8(dc, boost_i18n_tr("plugin.category"), RECT{ x0, y, x0 + maxW, y + S(18) }, fontUiSmall.Get(), IdePalette::kTextSecondary, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        y += S(22);
        const std::array<const char*, 4> cats = { "Tasarım", "Kod", "3D", "Destek" };
        int32_t cx = x0;
        for (int32_t i = 0; i < 4; ++i) {
            RECT pill{ cx, y, cx + S(104), y + S(30) };
            hitZones.push_back({ pill, HitKind::PluginCategoryPill, i, 0 });
            const bool act = (pluginCategoryIdx == i);
            d2d.DrawRoundedRect(dc, pill, 5.0f, act ? IdePalette::kAccentPrimary : IdePalette::kCardBg,
                                act ? IdePalette::kAccentPrimary : IdePalette::kBorderInput, true);
            DrawTextUtf8(dc, cats[static_cast<size_t>(i)], pill, fontUiSmall.Get(), IdePalette::kTextWhite, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            cx += S(114);
        }
        y += S(44);

        // Boost Eklenti Kod Editörü
        DrawTextUtf8(dc, boost_i18n_tr("plugin.source"), RECT{ x0, y, x0 + maxW, y + S(18) }, fontUiSmall.Get(), IdePalette::kTextSecondary, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        y += S(22);
        RECT codeBox{ x0, y, x0 + maxW, std::min<int32_t>(static_cast<int32_t>(area.bottom) - S(104), y + S(210)) };
        hitZones.push_back({ codeBox, HitKind::PluginField, 2, 0 });
        d2d.DrawRoundedRect(dc, codeBox, 5.0f, IdePalette::kInputBg, inputFocus == InputFocus::PluginSource ? IdePalette::kAccentPrimary : IdePalette::kBorderInput, true);
        int32_t ly = codeBox.top + S(8);
        for (size_t i = 0u; i < pluginSourceLines.size() && ly + S(20) < codeBox.bottom; ++i) {
            std::string row = pluginSourceLines[i];
            if (inputFocus == InputFocus::PluginSource && i + 1u == pluginSourceLines.size() && caretVisible) {
                row.push_back('|');
            }
            DrawTextUtf8(dc, row, RECT{ codeBox.left + S(12), ly, codeBox.right - S(12), ly + S(20) },
                         fontCode.Get(), IdePalette::kTextPrimary, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            ly += S(20);
        }
        y = codeBox.bottom + S(16);

        // İki ana buton: Mavi Derle (.bpack + .bpackext + .b7zip) ve Benim Bilgisayarım İçin Lokal Ekle
        RECT buildBtn{ x0, y, x0 + S(310), y + S(38) };
        RECT localBtn{ buildBtn.right + S(16), y, buildBtn.right + S(16) + S(290), y + S(38) };
        hitZones.push_back({ buildBtn, HitKind::PluginBuildBtn, 0, 0 });
        hitZones.push_back({ localBtn, HitKind::PluginLocalAddBtn, 0, 0 });

        d2d.DrawRoundedRect(dc, buildBtn, 5.0f,
                            hoverKind == HitKind::PluginBuildBtn ? IdePalette::kAccentHover : IdePalette::kAccentPrimary,
                            IdePalette::kAccentPrimary, false);
        DrawTextUtf8(dc, "Derle (.bpack + .bpackext + .b7zip)", buildBtn, fontUiBold.Get(), IdePalette::kTextWhite, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

        d2d.DrawRoundedRect(dc, localBtn, 5.0f,
                            hoverKind == HitKind::PluginLocalAddBtn ? IdePalette::kDesignBtnHover : IdePalette::kDesignBtnBg,
                            IdePalette::kBorderInput, true);
        DrawTextUtf8(dc, "Benim Bilgisayarım İçin Lokal Ekle", localBtn, fontUiBold.Get(), IdePalette::kTextWhite, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

        if (!pluginBuildStatus.empty()) {
            DrawTextUtf8(dc, pluginBuildStatus, RECT{ x0, buildBtn.bottom + S(12), x0 + maxW, buildBtn.bottom + S(36) },
                         fontUiSmall.Get(), IdePalette::kStatusInfo, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        }
    }

    void PaintCodeEditorView(HDC dc, const RECT& area) {
        const int32_t toggleH = S(IdeMetrics::kDesignToggleHeight);
        RECT edRect{ area.left, area.top, area.right, area.bottom - toggleH };
        FillSolidRect(dc, edRect, IdePalette::kEditorBg);

        const int32_t gutterW = S(56);
        FillSolidRect(dc, RECT{ edRect.left, edRect.top, edRect.left + gutterW, edRect.bottom }, IdePalette::kEditorGutterBg);
        FillSolidRect(dc, RECT{ edRect.left + gutterW - 1, edRect.top, edRect.left + gutterW, edRect.bottom }, IdePalette::kBorderSubtle);

        OpenTab* tab = ActiveTab();
        if (tab != nullptr && tab->kind == TabKind::File) {
            const int32_t lineH = S(20);
            const int32_t savedDc = SaveDC(dc);
            IntersectClipRect(dc, edRect.left, edRect.top, edRect.right, edRect.bottom);
            const std::string extClean = (!tab->ext.empty() && tab->ext[0] == '.') ? tab->ext.substr(1u) : tab->ext;

            int32_t y = edRect.top + S(8);
            for (int32_t ln = tab->scrollLine; ln < static_cast<int32_t>(tab->lines.size()) && y < edRect.bottom; ++ln) {
                const bool isCur = (ln == tab->cursorLine);
                if (isCur) {
                    FillSolidRect(dc, RECT{ edRect.left + gutterW, y, edRect.right, y + lineH }, IdePalette::kEditorLineActive);
                }
                // Satır numarası + katlama işareti
                DrawTextUtf8(dc, std::to_string(ln + 1), RECT{ edRect.left + S(4), y, edRect.left + gutterW - S(16), y + lineH },
                             fontCode.Get(), isCur ? IdePalette::kTextWhite : IdePalette::kTextMuted, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
                const int32_t fold = boost_codetext_line_fold_level(tab->lines[static_cast<size_t>(ln)].c_str());
                if (fold > 0) {
                    DrawTextUtf8(dc, "⌄", RECT{ edRect.left + gutterW - S(14), y, edRect.left + gutterW - S(2), y + lineH },
                                 fontUiSmall.Get(), IdePalette::kTextSecondary, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                }

                // CodeText.dll renklendirilmiş satır çizimi
                const std::string& lineText = tab->lines[static_cast<size_t>(ln)];
                std::array<BoostSyntaxSpan, 128> spans{};
                size_t spanCount = 0u;
                boost_codetext_tokenize_line(lineText.c_str(), extClean.c_str(), spans.data(), spans.size(), &spanCount);

                int32_t tx = edRect.left + gutterW + S(12);
                if (spanCount == 0u) {
                    DrawTextUtf8(dc, lineText, RECT{ tx, y, edRect.right - S(8), y + lineH },
                                 fontCode.Get(), IdePalette::kTextPrimary, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
                } else {
                    size_t pos = 0u;
                    for (size_t sIdx = 0u; sIdx < spanCount && tx < edRect.right; ++sIdx) {
                        const auto& sp = spans[sIdx];
                        if (sp.start_col > pos && sp.start_col <= lineText.size()) {
                            const std::string_view gap(lineText.data() + pos, sp.start_col - pos);
                            DrawTextUtf8(dc, gap, RECT{ tx, y, edRect.right, y + lineH }, fontCode.Get(), IdePalette::kTextPrimary, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
                            tx += MeasureTextWidthUtf8(dc, gap, fontCode.Get());
                            pos = sp.start_col;
                        }
                        if (sp.start_col < lineText.size()) {
                            const size_t len = std::min<size_t>(sp.length, lineText.size() - sp.start_col);
                            const std::string_view tok(lineText.data() + sp.start_col, len);
                            const uint32_t rgb = boost_codetext_get_category_color(static_cast<int32_t>(sp.category));
                            DrawTextUtf8(dc, tok, RECT{ tx, y, edRect.right, y + lineH }, fontCode.Get(), rgb, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
                            tx += MeasureTextWidthUtf8(dc, tok, fontCode.Get());
                            pos = sp.start_col + len;
                        }
                    }
                    if (pos < lineText.size() && tx < edRect.right) {
                        const std::string_view tail(lineText.data() + pos, lineText.size() - pos);
                        DrawTextUtf8(dc, tail, RECT{ tx, y, edRect.right, y + lineH }, fontCode.Get(), IdePalette::kTextPrimary, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
                    }
                }

                // İmleç (caret)
                if (isCur && inputFocus == InputFocus::CodeEditor && caretVisible) {
                    const size_t cCol = std::min<size_t>(static_cast<size_t>(std::max(0, tab->cursorCol)), lineText.size());
                    const int32_t cx = edRect.left + gutterW + S(12) + MeasureTextWidthUtf8(dc, std::string_view(lineText.data(), cCol), fontCode.Get());
                    FillSolidRect(dc, RECT{ cx, y + S(2), cx + S(2), y + lineH - S(2) }, IdePalette::kTextWhite);
                }
                y += lineH;
            }
            RestoreDC(dc, savedDc);
        }

        // Altta belirgin GRİ (#4B5563, hover #6B7280) "Tasarım Modu ile kodsuz tasarım" butonu!
        RECT bar{ area.left, area.bottom - toggleH, area.right, area.bottom };
        FillSolidRect(dc, bar, IdePalette::kChromeBg);
        FillSolidRect(dc, RECT{ bar.left, bar.top, bar.right, bar.top + 1 }, IdePalette::kBorderSubtle);
        RECT btn{ bar.left + S(12), bar.top + S(4), bar.left + S(276), bar.bottom - S(4) };
        hitZones.push_back({ btn, HitKind::DesignModeToggleBtn, 0, 0 });
        const bool hov = (hoverKind == HitKind::DesignModeToggleBtn);
        d2d.DrawRoundedRect(dc, btn, 5.0f, hov ? IdePalette::kDesignBtnHover : IdePalette::kDesignBtnBg, IdePalette::kBorderHover, true);
        DrawTextUtf8(dc, "Tasarım Modu ile kodsuz tasarım", btn, fontUiBold.Get(), IdePalette::kTextWhite, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    void PaintVisualDesignerView(HDC dc, const RECT& area) {
        EnsureDesignerDocLoaded();
        const int32_t toggleH = S(IdeMetrics::kDesignToggleHeight);
        RECT canvasOuter{ area.left, area.top, area.right, area.bottom - toggleH };
        FillSolidRect(dc, canvasOuter, IdePalette::kCanvasBg);

        // 8px ızgara noktaları
        const int32_t step = S(16);
        for (int32_t gx = canvasOuter.left + step; gx < canvasOuter.right; gx += step) {
            for (int32_t gy = canvasOuter.top + step; gy < canvasOuter.bottom; gy += step) {
                SetPixelV(dc, gx, gy, ToColorRef(0x2A2A2Au));
            }
        }

        // Tuval penceresi çerçevesi
        int32_t scW = 720, scH = 440;
        uint32_t themeRgb = IdePalette::kEditorBg;
        boost_designer_get_screen_meta(designerDoc.Get(), nullptr, 0u, nullptr, 0u, &scW, &scH, &themeRgb);
        const int32_t cw = std::min<int32_t>(scW, canvasOuter.right - canvasOuter.left - S(48));
        const int32_t ch = std::min<int32_t>(scH, canvasOuter.bottom - canvasOuter.top - S(48));
        const int32_t cx0 = static_cast<int32_t>(canvasOuter.left) + std::max<int32_t>(S(16), (static_cast<int32_t>(canvasOuter.right - canvasOuter.left) - cw) / 2);
        const int32_t cy0 = static_cast<int32_t>(canvasOuter.top) + std::max<int32_t>(S(16), (static_cast<int32_t>(canvasOuter.bottom - canvasOuter.top) - ch) / 2);
        lastCanvasRect = RECT{ cx0, cy0, cx0 + cw, cy0 + ch };
        hitZones.push_back({ lastCanvasRect, HitKind::DesignerCanvas, 0, 0 });

        d2d.DrawRoundedRect(dc, lastCanvasRect, 8.0f, themeRgb, IdePalette::kBorderInput, true);

        const int32_t savedCanvasDc = SaveDC(dc);
        IntersectClipRect(dc, lastCanvasRect.left + 1, lastCanvasRect.top + 1, lastCanvasRect.right - 1, lastCanvasRect.bottom - 1);
        const size_t count = boost_designer_widget_count(designerDoc.Get());
        for (size_t i = 0u; i < count; ++i) {
            BoostDesignerWidget w{};
            if (boost_designer_get_widget(designerDoc.Get(), i, &w) != 0) {
                continue;
            }
            RECT wr{ cx0 + w.x, cy0 + w.y, cx0 + w.x + w.w, cy0 + w.y + w.h };
            const bool sel = (w.id == selectedWidgetId);
            const bool isLabel = (w.kind == BOOST_WIDGET_LABEL);
            if (!isLabel || w.fill_rgb != 0u) {
                d2d.DrawRoundedRect(dc, wr, static_cast<float>(std::max(0, w.radius)), w.fill_rgb,
                                    sel ? IdePalette::kAccentPrimary : IdePalette::kBorderInput, true, sel ? 2.0f : 1.0f);
            } else if (sel) {
                d2d.DrawRoundedRect(dc, wr, 4.0f, themeRgb, IdePalette::kAccentPrimary, true, 1.5f);
            }
            const bool isPanel = (w.kind == BOOST_WIDGET_PANEL || w.kind == BOOST_WIDGET_BOX);
            const UINT txtFmt = isLabel ? (DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS)
                                        : (isPanel ? (DT_LEFT | DT_TOP | DT_SINGLELINE | DT_END_ELLIPSIS)
                                                   : (DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS));
            RECT txtR = isPanel ? RECT{ wr.left + S(10), wr.top + S(6), wr.right - S(8), wr.bottom - S(4) } : wr;
            const char* dispTxt = (w.text[0] != '\0') ? w.text : (isPanel ? "" : w.name);
            if (dispTxt[0] != '\0') {
                DrawTextUtf8(dc, dispTxt, txtR, fontUi.Get(),
                             w.text_rgb ? w.text_rgb : IdePalette::kTextWhite, txtFmt);
            }
            if (sel) {
                // 8 köşe/kenar tutamacı
                const std::array<POINT, 8> handles = {{
                    { wr.left, wr.top }, { (wr.left + wr.right) / 2, wr.top }, { wr.right, wr.top },
                    { wr.right, (wr.top + wr.bottom) / 2 }, { wr.right, wr.bottom },
                    { (wr.left + wr.right) / 2, wr.bottom }, { wr.left, wr.bottom }, { wr.left, (wr.top + wr.bottom) / 2 }
                }};
                for (const auto& pt : handles) {
                    FillSolidRect(dc, RECT{ pt.x - 3, pt.y - 3, pt.x + 4, pt.y + 4 }, IdePalette::kAccentPrimary);
                }
            }
        }
        RestoreDC(dc, savedCanvasDc);

        // Alt çubuk: Kod Moduna Dön butonu
        RECT bar{ area.left, area.bottom - toggleH, area.right, area.bottom };
        FillSolidRect(dc, bar, IdePalette::kChromeBg);
        FillSolidRect(dc, RECT{ bar.left, bar.top, bar.right, bar.top + 1 }, IdePalette::kBorderSubtle);
        RECT btn{ bar.left + S(12), bar.top + S(4), bar.left + S(210), bar.bottom - S(4) };
        hitZones.push_back({ btn, HitKind::DesignModeToggleBtn, 0, 0 });
        d2d.DrawRoundedRect(dc, btn, 5.0f, hoverKind == HitKind::DesignModeToggleBtn ? IdePalette::kAccentHover : IdePalette::kAccentPrimary, IdePalette::kAccentPrimary, false);
        DrawTextUtf8(dc, boost_i18n_tr("btn.code_mode"), btn, fontUiBold.Get(), IdePalette::kTextWhite, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    void PaintRightInspector(HDC dc, const RECT& panel) {
        FillSolidRect(dc, panel, IdePalette::kSideBarBg);
        FillSolidRect(dc, RECT{ panel.left, panel.top, panel.left + 1, panel.bottom }, IdePalette::kBorderSubtle);

        DrawTextUtf8(dc, "INSPECTOR", RECT{ panel.left + S(12), panel.top + S(8), panel.right - S(12), panel.top + S(28) },
                     fontUiSmall.Get(), IdePalette::kTextSecondary, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        BoostDesignerWidget w{};
        if (!GetSelectedWidget(w)) {
            DrawTextUtf8(dc, "Tuvalden bir bileşen seçin.", RECT{ panel.left + S(12), panel.top + S(40), panel.right - S(12), panel.top + S(64) },
                         fontUiSmall.Get(), IdePalette::kTextMuted, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            return;
        }

        const std::array<std::pair<const char*, std::string>, 7> fields = {{
            { "Ad",     w.name },
            { "Metin",  w.text },
            { "X",      std::to_string(w.x) },
            { "Y",      std::to_string(w.y) },
            { "Genişlik", std::to_string(w.w) },
            { "Yükseklik", std::to_string(w.h) },
            { "Radius", std::to_string(w.radius) }
        }};

        int32_t y = panel.top + S(36);
        for (int32_t i = 0; i < 7; ++i) {
            DrawTextUtf8(dc, fields[static_cast<size_t>(i)].first, RECT{ panel.left + S(12), y, panel.left + S(92), y + S(28) },
                         fontUiSmall.Get(), IdePalette::kTextSecondary, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            RECT fr{ panel.left + S(96), y, panel.right - S(12), y + S(28) };
            hitZones.push_back({ fr, HitKind::InspectorField, i, 0 });
            const bool ed = (inputFocus == InputFocus::InspectorField && inspectorEditField == i);
            d2d.DrawRoundedRect(dc, fr, 4.0f, IdePalette::kInspectorFieldBg, ed ? IdePalette::kAccentPrimary : IdePalette::kBorderInput, true);
            const std::string val = ed ? (inspectorEditBuf + (caretVisible ? "|" : "")) : fields[static_cast<size_t>(i)].second;
            DrawTextUtf8(dc, val, RECT{ fr.left + S(8), fr.top, fr.right - S(8), fr.bottom },
                         fontCode.Get(), IdePalette::kTextWhite, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            y += S(34);
        }

        // 12 renkli hızlı palet
        y += S(8);
        DrawTextUtf8(dc, "Dolgu Rengi", RECT{ panel.left + S(12), y, panel.right - S(12), y + S(18) },
                     fontUiSmall.Get(), IdePalette::kTextSecondary, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        y += S(24);
        static constexpr std::array<uint32_t, 12> kSwatches = {
            0x0078D4u, 0x2563EBu, 0x22C55Eu, 0xF59E0Bu, 0xEF4444u, 0x8B5CF6u,
            0x252526u, 0x1F1F1Fu, 0x374151u, 0x4B5563u, 0x0EA5E9u, 0x10B981u
        };
        const int32_t swSize = S(28);
        for (int32_t i = 0; i < 12; ++i) {
            const int32_t col = i % 6;
            const int32_t row = i / 6;
            RECT sr{ panel.left + S(12) + col * (swSize + S(8)), y + row * (swSize + S(8)),
                     panel.left + S(12) + col * (swSize + S(8)) + swSize, y + row * (swSize + S(8)) + swSize };
            hitZones.push_back({ sr, HitKind::InspectorColorSwatch, static_cast<int32_t>(kSwatches[static_cast<size_t>(i)]), 0 });
            d2d.DrawRoundedRect(dc, sr, 4.0f, kSwatches[static_cast<size_t>(i)],
                                w.fill_rgb == kSwatches[static_cast<size_t>(i)] ? IdePalette::kTextWhite : IdePalette::kBorderInput, true);
        }
        y += (swSize + S(8)) * 2 + S(12);

        // Z-order butonları
        const int32_t halfW = (panel.right - panel.left - S(32)) / 2;
        RECT bFront{ panel.left + S(12), y, panel.left + S(12) + halfW, y + S(30) };
        RECT bBack{ bFront.right + S(8), y, panel.right - S(12), y + S(30) };
        hitZones.push_back({ bFront, HitKind::InspectorZOrderBtn, 1, 0 });
        hitZones.push_back({ bBack, HitKind::InspectorZOrderBtn, 0, 0 });
        d2d.DrawRoundedRect(dc, bFront, 4.0f, IdePalette::kCardBg, IdePalette::kBorderInput, true);
        d2d.DrawRoundedRect(dc, bBack, 4.0f, IdePalette::kCardBg, IdePalette::kBorderInput, true);
        DrawTextUtf8(dc, "Öne Getir", bFront, fontUiSmall.Get(), IdePalette::kTextPrimary, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        DrawTextUtf8(dc, "Arkaya Gönder", bBack, fontUiSmall.Get(), IdePalette::kTextPrimary, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    void PaintBottomPanel(HDC dc, const RECT& panel) {
        FillSolidRect(dc, panel, IdePalette::kBottomPanelBg);
        FillSolidRect(dc, RECT{ panel.left, panel.top, panel.right, panel.top + 1 }, IdePalette::kBorderSubtle);
        DrawTextUtf8(dc, boost_i18n_tr("panel.console"), RECT{ panel.left + S(12), panel.top + S(4), panel.left + S(160), panel.top + S(26) },
                     fontUiSmall.Get(), IdePalette::kTextWhite, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        FillSolidRect(dc, RECT{ panel.left + S(12), panel.top + S(25), panel.left + S(72), panel.top + S(27) }, IdePalette::kAccentPrimary);

        const int32_t savedDc = SaveDC(dc);
        IntersectClipRect(dc, panel.left, panel.top + S(30), panel.right, panel.bottom - S(4));
        int32_t y = panel.top + S(32);
        const size_t start = outputLines.size() > 8u ? (outputLines.size() - 8u) : 0u;
        for (size_t i = start; i < outputLines.size() && y < panel.bottom; ++i) {
            const auto& l = outputLines[i];
            uint32_t rgb = IdePalette::kTextPrimary;
            if (l.find("Hata") != std::string::npos || l.find("Başarısız") != std::string::npos) rgb = IdePalette::kStatusError;
            else if (l.find("Tamamlandı") != std::string::npos || l.find("BASARILI") != std::string::npos) rgb = IdePalette::kStatusSuccess;
            DrawTextUtf8(dc, l, RECT{ panel.left + S(12), y, panel.right - S(12), y + S(18) },
                         fontCode.Get(), rgb, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            y += S(18);
        }
        RestoreDC(dc, savedDc);
    }

    void PaintStatusBar(HDC dc, int32_t topY) {
        const int32_t stH = S(IdeMetrics::kStatusBarHeight);
        RECT bar{ 0, topY, clientW, clientH };
        FillSolidRect(dc, bar, IdePalette::kStatusBarBg);
        FillSolidRect(dc, RECT{ 0, topY, clientW, topY + 1 }, IdePalette::kBorderSubtle);

        // Sol altta #007ACC mavi rozet
        RECT badge{ 0, topY, S(86), clientH };
        FillSolidRect(dc, badge, IdePalette::kStatusBadgeBg);
        DrawTextUtf8(dc, "Boost 5.5", badge, fontUiSmall.Get(), IdePalette::kTextWhite, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

        // Hata/uyarı sayacı + durum mesajı
        const std::string diag = "✕ " + std::to_string(errorCount) + "  ⚠ " + std::to_string(warnCount) + "   " + statusMessage;
        DrawTextUtf8(dc, diag, RECT{ badge.right + S(10), topY, clientW - S(340), clientH },
                     fontUiSmall.Get(), IdePalette::kTextSecondary, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

        // Seçim koordinatı: Start:(r,c) End:(r,c)
        BoostSelectionRange sel{ 1u, 1u, 1u, 1u };
        if (const OpenTab* t = ActiveTab(); t != nullptr && t->kind == TabKind::File) {
            sel.start_line = static_cast<uint32_t>(t->cursorLine + 1);
            sel.start_col = static_cast<uint32_t>(t->cursorCol + 1);
            sel.end_line = sel.start_line;
            sel.end_col = sel.start_col;
        }
        char selBuf[64] = {};
        boost_codetext_format_selection(sel, selBuf, sizeof(selBuf));
        DrawTextUtf8(dc, selBuf, RECT{ clientW - S(340), topY, clientW - S(160), clientH },
                     fontUiSmall.Get(), IdePalette::kTextSecondary, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

        // Sağda tıklanabilir aktif dil kodu + BCFMLZU v5.5
        RECT langR{ clientW - S(150), topY + S(2), clientW - S(112), clientH - S(2) };
        hitZones.push_back({ langR, HitKind::StatusLangBtn, 0, 0 });
        if (hoverKind == HitKind::StatusLangBtn) {
            FillSolidRect(dc, langR, IdePalette::kRowHoverBg);
        }
        DrawTextUtf8(dc, boost_i18n_lang_code(boost_i18n_get_lang()), langR, fontUiBold.Get(), IdePalette::kTextWhite, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

        DrawTextUtf8(dc, "BCFMLZU v5.5", RECT{ clientW - S(108), topY, clientW - S(10), clientH },
                     fontUiSmall.Get(), IdePalette::kTextSecondary, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        (void)stH;
    }

    void PaintOverlays(HDC dc) {
        // 1. Üst Açılır Menü (File / Edit / Selection / View / Build)
        if (openTopMenuIdx >= 0 && openTopMenuIdx <= 4) {
            std::vector<std::string> items;
            if (openTopMenuIdx == 0) {
                items = { boost_i18n_tr("welcome.new_file"), "Yeni Klasör...", boost_i18n_tr("welcome.open_folder"),
                          boost_i18n_tr("common.save"), boost_i18n_tr("tab.welcome"), boost_i18n_tr("tab.release_notes"), "Çıkış" };
            } else if (openTopMenuIdx == 1) {
                items = { "Geri Al", "Yinele", "Kes", "Kopyala", "Yapıştır" };
            } else if (openTopMenuIdx == 2) {
                items = { "Tümünü Seç", "Satır Seç", "Satır Çoğalt" };
            } else if (openTopMenuIdx == 3) {
                items = { boost_i18n_tr("act.explorer"), boost_i18n_tr("act.search"), boost_i18n_tr("act.build"),
                          boost_i18n_tr("act.designer"), boost_i18n_tr("act.extensions"), "Alt Çıktı Paneli" };
            } else {
                items = { "Start (Çalıştır)", "Windows EXE", "Windows GUI EXE", "Linux ELF64", "macOS Mach-O64", "DLL", "BIB", "BCFMLZU" };
            }
            const int32_t mx = S(40) + openTopMenuIdx * S(62);
            const int32_t my = S(IdeMetrics::kTopBarHeight);
            const int32_t mw = S(220);
            const int32_t ih = S(28);
            RECT mr{ mx, my, mx + mw, my + static_cast<int32_t>(items.size()) * ih + S(8) };
            d2d.DrawRoundedRect(dc, mr, 6.0f, IdePalette::kSurfaceElevated, IdePalette::kBorderInput, true);
            for (int32_t i = 0; i < static_cast<int32_t>(items.size()); ++i) {
                RECT ir{ mr.left + S(4), mr.top + S(4) + i * ih, mr.right - S(4), mr.top + S(4) + (i + 1) * ih };
                hitZones.push_back({ ir, HitKind::TopMenuItem, openTopMenuIdx, i });
                if (hoverKind == HitKind::TopMenuItem && hoverA == openTopMenuIdx && hoverB == i) {
                    d2d.DrawRoundedRect(dc, ir, 4.0f, IdePalette::kRowSelectedBg, IdePalette::kRowSelectedBg, false);
                }
                DrawTextUtf8(dc, items[static_cast<size_t>(i)], RECT{ ir.left + S(10), ir.top, ir.right - S(10), ir.bottom },
                             fontUiSmall.Get(), IdePalette::kTextPrimary, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            }
        }

        // 2. 6 Dilli Dil Seçici Menüsü (TR, EN, ES, RU, DE, AF)
        if (langMenuOpen) {
            const int32_t mw = S(180);
            const int32_t ih = S(28);
            const int32_t mh = BOOST_LANG_COUNT * ih + S(8);
            RECT mr{ S(IdeMetrics::kActivityBarWidth) + S(4), clientH - S(IdeMetrics::kStatusBarHeight) - mh - S(4),
                     S(IdeMetrics::kActivityBarWidth) + S(4) + mw, clientH - S(IdeMetrics::kStatusBarHeight) - S(4) };
            d2d.DrawRoundedRect(dc, mr, 6.0f, IdePalette::kSurfaceElevated, IdePalette::kBorderInput, true);
            const int32_t curLang = boost_i18n_get_lang();
            for (int32_t i = 0; i < BOOST_LANG_COUNT; ++i) {
                RECT ir{ mr.left + S(4), mr.top + S(4) + i * ih, mr.right - S(4), mr.top + S(4) + (i + 1) * ih };
                hitZones.push_back({ ir, HitKind::LangMenuItem, i, 0 });
                const bool act = (curLang == i);
                const bool hov = (hoverKind == HitKind::LangMenuItem && hoverA == i);
                if (act || hov) {
                    d2d.DrawRoundedRect(dc, ir, 4.0f, act ? IdePalette::kAccentPrimary : IdePalette::kRowHoverBg, IdePalette::kBorderSubtle, false);
                }
                const std::string lbl = std::string(boost_i18n_lang_code(i)) + "  —  " + boost_i18n_lang_label(i);
                DrawTextUtf8(dc, lbl, RECT{ ir.left + S(10), ir.top, ir.right - S(10), ir.bottom },
                             fontUiSmall.Get(), IdePalette::kTextWhite, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            }
        }

        // 3. Özel Koyu Sağ Tık Bağlam Menüsü
        if (contextMenuKind != IdeContextMenuKind::None) {
            const std::vector<const char*> items = (contextMenuKind == IdeContextMenuKind::Explorer)
                ? std::vector<const char*>{ "Yeni Dosya", "Yeni Klasör", "Yeniden Adlandır", "Sil" }
                : std::vector<const char*>{ "Kes", "Kopyala", "Yapıştır", "Kaydet (Ctrl+S)" };
            const int32_t mw = S(180);
            const int32_t ih = S(28);
            const int32_t mh = static_cast<int32_t>(items.size()) * ih + S(8);
            const int32_t x = std::clamp(contextMenuX, S(8), std::max(S(8), clientW - mw - S(8)));
            const int32_t y = std::clamp(contextMenuY, S(40), std::max(S(40), clientH - mh - S(30)));
            RECT mr{ x, y, x + mw, y + mh };
            d2d.DrawRoundedRect(dc, mr, 6.0f, IdePalette::kSurfaceElevated, IdePalette::kBorderInput, true);
            for (int32_t i = 0; i < static_cast<int32_t>(items.size()); ++i) {
                RECT ir{ mr.left + S(4), mr.top + S(4) + i * ih, mr.right - S(4), mr.top + S(4) + (i + 1) * ih };
                hitZones.push_back({ ir, HitKind::ContextMenuItem, i, 0 });
                if (hoverKind == HitKind::ContextMenuItem && hoverA == i) {
                    d2d.DrawRoundedRect(dc, ir, 4.0f, IdePalette::kRowSelectedBg, IdePalette::kRowSelectedBg, false);
                }
                DrawTextUtf8(dc, items[static_cast<size_t>(i)], RECT{ ir.left + S(10), ir.top, ir.right - S(10), ir.bottom },
                             fontUiSmall.Get(), IdePalette::kTextPrimary, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            }
        }

        // 4. Özel Koyu Modal Giriş Kutusu (Yeni Dosya / Yeni Klasör / Yeniden Adlandır / Sil)
        if (modalKind != IdeModalKind::None) {
            const int32_t mw = S(380);
            const int32_t mh = S(148);
            RECT mr{ (clientW - mw) / 2, (clientH - mh) / 2, (clientW + mw) / 2, (clientH + mh) / 2 };
            d2d.DrawRoundedRect(dc, mr, 8.0f, IdePalette::kSurfaceElevated, IdePalette::kAccentPrimary, true);
            DrawTextUtf8(dc, modalTitle, RECT{ mr.left + S(16), mr.top + S(12), mr.right - S(16), mr.top + S(36) },
                         fontUiBold.Get(), IdePalette::kTextWhite, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            if (modalKind != IdeModalKind::ConfirmDelete) {
                RECT ib{ mr.left + S(16), mr.top + S(46), mr.right - S(16), mr.top + S(80) };
                d2d.DrawRoundedRect(dc, ib, 4.0f, IdePalette::kInputBg, IdePalette::kAccentPrimary, true);
                DrawTextUtf8(dc, modalInput + (caretVisible ? "|" : ""), RECT{ ib.left + S(10), ib.top, ib.right - S(10), ib.bottom },
                             fontCode.Get(), IdePalette::kTextWhite, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            }
            RECT okBtn{ mr.right - S(188), mr.bottom - S(42), mr.right - S(104), mr.bottom - S(12) };
            RECT cancelBtn{ mr.right - S(96), mr.bottom - S(42), mr.right - S(16), mr.bottom - S(12) };
            hitZones.push_back({ okBtn, HitKind::ModalOkBtn, 0, 0 });
            hitZones.push_back({ cancelBtn, HitKind::ModalCancelBtn, 0, 0 });
            d2d.DrawRoundedRect(dc, okBtn, 4.0f, IdePalette::kAccentPrimary, IdePalette::kAccentPrimary, false);
            d2d.DrawRoundedRect(dc, cancelBtn, 4.0f, IdePalette::kCardBg, IdePalette::kBorderInput, true);
            DrawTextUtf8(dc, boost_i18n_tr("common.ok"), okBtn, fontUiSmall.Get(), IdePalette::kTextWhite, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            DrawTextUtf8(dc, boost_i18n_tr("common.cancel"), cancelBtn, fontUiSmall.Get(), IdePalette::kTextPrimary, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
    }

    void Paint(HDC paintDc) {
        if (!backBuffer.EnsureSize(paintDc, clientW, clientH)) {
            return;
        }
        HDC dc = backBuffer.Dc();
        hitZones.clear();

        const int32_t topH = S(IdeMetrics::kTopBarHeight);
        const int32_t statusH = S(IdeMetrics::kStatusBarHeight);
        const int32_t workBot = clientH - statusH;

        FillSolidRect(dc, RECT{ 0, 0, clientW, clientH }, IdePalette::kChromeBg);
        PaintTopBar(dc);
        PaintActivityBar(dc, topH, workBot);
        PaintSideBar(dc, topH, workBot);

        const int32_t centerLeft = S(IdeMetrics::kActivityBarWidth) + (sideBarVisible ? S(IdeMetrics::kSideBarWidth) : 0);
        const bool showRight = rightPanelVisible || (centerMode == IdeCenterMode::VisualDesigner);
        const int32_t centerRight = showRight ? std::max(centerLeft + S(240), clientW - S(IdeMetrics::kRightPanelWidth)) : clientW;
        const int32_t botH = bottomPanelVisible ? S(IdeMetrics::kBottomPanelHeight) : 0;
        const int32_t editorBot = std::max(topH + S(120), workBot - botH);

        const int32_t tabH = S(IdeMetrics::kTabBarHeight);
        PaintTabBar(dc, RECT{ centerLeft, topH, centerRight, topH + tabH });

        RECT mainArea{ centerLeft, topH + tabH, centerRight, editorBot };
        switch (centerMode) {
            case IdeCenterMode::Welcome:        PaintWelcomeView(dc, mainArea); break;
            case IdeCenterMode::ReleaseNotes:   PaintReleaseNotesView(dc, mainArea); break;
            case IdeCenterMode::AuthorPlugin:   PaintAuthorPluginView(dc, mainArea); break;
            case IdeCenterMode::VisualDesigner: PaintVisualDesignerView(dc, mainArea); break;
            case IdeCenterMode::CodeEditor:
            case IdeCenterMode::ManifestEditor: PaintCodeEditorView(dc, mainArea); break;
        }

        if (bottomPanelVisible) {
            PaintBottomPanel(dc, RECT{ centerLeft, editorBot, centerRight, workBot });
        }
        if (showRight) {
            PaintRightInspector(dc, RECT{ centerRight, topH, clientW, workBot });
        }
        PaintStatusBar(dc, workBot);
        PaintOverlays(dc);

        BitBlt(paintDc, 0, 0, clientW, clientH, dc, 0, 0, SRCCOPY);
        ++paintCount;
    }

    // ========================================================================
    // Etkileşim (Fare & Klavye) İşleyicileri
    // ========================================================================

    void CommitModal() {
        const std::filesystem::path root(ToWide(workspaceDir));
        std::error_code ec;
        if (modalKind == IdeModalKind::NewFile && !modalInput.empty()) {
            const auto p = root / ToWide(modalInput);
            std::ofstream ofs(p, std::ios::binary | std::ios::trunc);
            if (ofs.is_open()) {
                ofs << "// Boost v5.5.0\nshow \"Merhaba Boost!\"\n";
            }
            RefreshExplorer();
            std::string u8;
            WideToUtf8(p.wstring(), u8);
            OpenFileTab(u8);
        } else if (modalKind == IdeModalKind::NewFolder && !modalInput.empty()) {
            std::filesystem::create_directories(root / ToWide(modalInput), ec);
            RefreshExplorer();
        } else if (modalKind == IdeModalKind::RenameItem && !modalInput.empty() &&
                   selectedExplorerIdx >= 0 && selectedExplorerIdx < static_cast<int32_t>(explorerRows.size())) {
            const auto oldP = std::filesystem::path(ToWide(explorerRows[static_cast<size_t>(selectedExplorerIdx)].fullPath));
            std::filesystem::rename(oldP, oldP.parent_path() / ToWide(modalInput), ec);
            RefreshExplorer();
        } else if (modalKind == IdeModalKind::ConfirmDelete &&
                   selectedExplorerIdx >= 0 && selectedExplorerIdx < static_cast<int32_t>(explorerRows.size())) {
            std::filesystem::remove_all(std::filesystem::path(ToWide(explorerRows[static_cast<size_t>(selectedExplorerIdx)].fullPath)), ec);
            RefreshExplorer();
        }
        modalKind = IdeModalKind::None;
        inputFocus = InputFocus::CodeEditor;
        InvalidateRect(hwnd, nullptr, FALSE);
    }

    void ExecuteTopMenuItem(int32_t menuIdx, int32_t itemIdx) {
        openTopMenuIdx = -1;
        if (menuIdx == 0) {
            if (itemIdx == 0) { modalKind = IdeModalKind::NewFile; modalTitle = "Yeni Dosya Adı (ör. app.bst)"; modalInput = "yeni.bst"; inputFocus = InputFocus::ModalInput; }
            else if (itemIdx == 1) { modalKind = IdeModalKind::NewFolder; modalTitle = "Yeni Klasör Adı"; modalInput = "src"; inputFocus = InputFocus::ModalInput; }
            else if (itemIdx == 2) { std::string dir; if (PickFolderDialog(hwnd, dir)) { workspaceDir = dir; RefreshExplorer(); } }
            else if (itemIdx == 3) { SaveActiveFile(); }
            else if (itemIdx == 4) { OpenOrFocusSpecialTab(TabKind::Welcome); }
            else if (itemIdx == 5) { OpenOrFocusSpecialTab(TabKind::ReleaseNotes); }
            else if (itemIdx == 6) { DestroyWindow(hwnd); }
        } else if (menuIdx == 3) {
            if (itemIdx >= 0 && itemIdx <= 4) {
                activityView = static_cast<IdeActivityView>(itemIdx);
                sideBarVisible = true;
                if (itemIdx == 3) { centerMode = IdeCenterMode::VisualDesigner; rightPanelVisible = true; EnsureDesignerDocLoaded(); }
                if (itemIdx == 4) { RefreshPackages(); }
            } else if (itemIdx == 5) {
                bottomPanelVisible = !bottomPanelVisible;
            }
        } else if (menuIdx == 4) {
            static constexpr std::array<int32_t, 8> kBuildMap = {
                BOOST_IDE_BUILD_EXE, BOOST_IDE_BUILD_EXE, BOOST_IDE_BUILD_GUI_EXE,
                kIdeBuildLinuxElf64, kIdeBuildMacosMacho64,
                BOOST_IDE_BUILD_DLL, BOOST_IDE_BUILD_BIB, BOOST_IDE_BUILD_BCFMLZU
            };
            if (itemIdx >= 0 && itemIdx < static_cast<int32_t>(kBuildMap.size())) {
                TriggerBuildTarget(kBuildMap[static_cast<size_t>(itemIdx)]);
            }
        }
        InvalidateRect(hwnd, nullptr, FALSE);
    }

    void HandleLeftClick(int32_t x, int32_t y) {
        // Üstteki overlay hitzone'larına ters sırada (en son çizilen en üstte) bakılır.
        for (auto it = hitZones.rbegin(); it != hitZones.rend(); ++it) {
            if (!PtInRectSafe(it->rect, x, y)) {
                continue;
            }
            const HitZone hz = *it;
            if (hz.kind != HitKind::TopMenu && hz.kind != HitKind::TopMenuItem) {
                openTopMenuIdx = -1;
            }
            if (hz.kind != HitKind::LangPickerBtn && hz.kind != HitKind::LangMenuItem && hz.kind != HitKind::StatusLangBtn) {
                langMenuOpen = false;
            }
            if (hz.kind != HitKind::ContextMenuItem) {
                contextMenuKind = IdeContextMenuKind::None;
            }

            switch (hz.kind) {
                case HitKind::TopMenu:
                    if (hz.a == 5) {
                        OpenOrFocusSpecialTab(TabKind::AuthorPlugin);
                    } else {
                        openTopMenuIdx = (openTopMenuIdx == hz.a) ? -1 : hz.a;
                    }
                    break;
                case HitKind::TopMenuItem:
                    ExecuteTopMenuItem(hz.a, hz.b);
                    break;
                case HitKind::ToggleSideBar:
                    sideBarVisible = !sideBarVisible;
                    break;
                case HitKind::ToggleBottomPanel:
                    bottomPanelVisible = !bottomPanelVisible;
                    break;
                case HitKind::WinControl:
                    if (hz.a == 0) ShowWindow(hwnd, SW_MINIMIZE);
                    else if (hz.a == 1) ShowWindow(hwnd, IsZoomed(hwnd) ? SW_RESTORE : SW_MAXIMIZE);
                    else if (hz.a == 2) DestroyWindow(hwnd);
                    return;
                case HitKind::ActivityItem: {
                    const auto nextView = static_cast<IdeActivityView>(hz.a);
                    if (activityView == nextView && sideBarVisible) {
                        sideBarVisible = false;
                    } else {
                        activityView = nextView;
                        sideBarVisible = true;
                        if (nextView == IdeActivityView::Extensions) { RefreshPackages(); }
                        if (nextView == IdeActivityView::Designer) {
                            centerMode = IdeCenterMode::VisualDesigner;
                            rightPanelVisible = true;
                            EnsureDesignerDocLoaded();
                        }
                    }
                    break;
                }
                case HitKind::LangPickerBtn:
                case HitKind::StatusLangBtn:
                    langMenuOpen = !langMenuOpen;
                    break;
                case HitKind::LangMenuItem:
                    boost_i18n_set_lang(hz.a);
                    langMenuOpen = false;
                    RefreshLocalizedTabTitles();
                    statusMessage = std::string(boost_i18n_tr("lang.label")) + ": " + boost_i18n_lang_label(hz.a);
                    break;
                case HitKind::TabItem:
                    activeTabIdx = hz.a;
                    if (tabs[static_cast<size_t>(hz.a)].kind == TabKind::File) {
                        centerMode = IdeCenterMode::CodeEditor;
                        inputFocus = InputFocus::CodeEditor;
                    }
                    SyncCenterModeFromActiveTab();
                    break;
                case HitKind::TabClose:
                    if (hz.a >= 0 && hz.a < static_cast<int32_t>(tabs.size())) {
                        tabs.erase(tabs.begin() + hz.a);
                        if (tabs.empty()) {
                            OpenOrFocusSpecialTab(TabKind::Welcome);
                        } else {
                            activeTabIdx = std::clamp(activeTabIdx, 0, static_cast<int32_t>(tabs.size()) - 1);
                            SyncCenterModeFromActiveTab();
                        }
                    }
                    break;
                case HitKind::ExplorerAction:
                    if (hz.a == 0) { modalKind = IdeModalKind::NewFile; modalTitle = "Yeni Dosya Adı"; modalInput = "yeni.bst"; inputFocus = InputFocus::ModalInput; }
                    else if (hz.a == 1) { modalKind = IdeModalKind::NewFolder; modalTitle = "Yeni Klasör Adı"; modalInput = "yeni_klasor"; inputFocus = InputFocus::ModalInput; }
                    else if (hz.a == 2) { std::string dir; if (PickFolderDialog(hwnd, dir)) { workspaceDir = dir; RefreshExplorer(); } }
                    break;
                case HitKind::ExplorerRow:
                    selectedExplorerIdx = hz.a;
                    if (hz.a >= 0 && hz.a < static_cast<int32_t>(explorerRows.size())) {
                        const auto& row = explorerRows[static_cast<size_t>(hz.a)];
                        if (row.isDir) {
                            if (collapsedDirs.count(row.fullPath) > 0u) collapsedDirs.erase(row.fullPath);
                            else collapsedDirs.insert(row.fullPath);
                            RefreshExplorer();
                        } else {
                            OpenFileTab(row.fullPath);
                        }
                    }
                    break;
                case HitKind::OutlineRow:
                    if (hz.a >= 0 && hz.a < static_cast<int32_t>(outlineSymbols.size())) {
                        if (OpenTab* t = ActiveTab(); t != nullptr && t->kind == TabKind::File) {
                            t->cursorLine = std::max(0, static_cast<int32_t>(outlineSymbols[static_cast<size_t>(hz.a)].line) - 1);
                            t->scrollLine = std::max(0, t->cursorLine - 3);
                        }
                    }
                    break;
                case HitKind::ExtSearchBox:
                    inputFocus = InputFocus::ExtSearch;
                    break;
                case HitKind::ExtRefreshBtn:
                    RefreshPackages();
                    break;
                case HitKind::ExtInstallBtn:
                    if (hz.a >= 0 && hz.a < static_cast<int32_t>(extMarketplace.size())) {
                        InstallPackageById(extMarketplace[static_cast<size_t>(hz.a)].id);
                    }
                    break;
                case HitKind::ExtUninstallBtn:
                    if (hz.a >= 0 && hz.a < static_cast<int32_t>(extInstalled.size())) {
                        UninstallPackageById(extInstalled[static_cast<size_t>(hz.a)].id);
                    }
                    break;
                case HitKind::SearchInputBox:
                    inputFocus = InputFocus::ProjectSearch;
                    break;
                case HitKind::SearchResultRow:
                    if (hz.a >= 0 && hz.a < static_cast<int32_t>(searchResults.size())) {
                        const auto& m = searchResults[static_cast<size_t>(hz.a)];
                        OpenFileTab(m.filePath);
                        if (OpenTab* t = ActiveTab(); t != nullptr) {
                            t->cursorLine = std::max(0, m.lineNum - 1);
                            t->scrollLine = std::max(0, t->cursorLine - 3);
                        }
                    }
                    break;
                case HitKind::BuildTargetBtn:
                    TriggerBuildTarget(hz.a);
                    break;
                case HitKind::WelcomeActionBtn:
                    if (hz.a == 0) { activityView = IdeActivityView::Extensions; sideBarVisible = true; RefreshPackages(); }
                    else if (hz.a == 1) { modalKind = IdeModalKind::NewFile; modalTitle = "Yeni Dosya Adı"; modalInput = "main.bst"; inputFocus = InputFocus::ModalInput; }
                    else if (hz.a == 2) { std::string dir; if (PickFolderDialog(hwnd, dir)) { workspaceDir = dir; RefreshExplorer(); } }
                    else if (hz.a == 3) { OpenOrFocusSpecialTab(TabKind::AuthorPlugin); }
                    else if (hz.a == 4) { OpenOrFocusSpecialTab(TabKind::ReleaseNotes); }
                    break;
                case HitKind::WelcomeRecentRow:
                    if (hz.a >= 0 && hz.a < static_cast<int32_t>(explorerRows.size())) {
                        OpenFileTab(explorerRows[static_cast<size_t>(hz.a)].fullPath);
                    }
                    break;
                case HitKind::WelcomeWalkthroughCard:
                    if (hz.a == 0) { activityView = IdeActivityView::Build; sideBarVisible = true; }
                    else if (hz.a == 1) {
                        activityView = IdeActivityView::Extensions;
                        sideBarVisible = true;
                        extQuery = "Boost Rules";
                        RefreshPackages();
                    }
                    break;
                case HitKind::PluginField:
                    if (hz.a == 0) inputFocus = InputFocus::PluginId;
                    else if (hz.a == 1) inputFocus = InputFocus::PluginName;
                    else inputFocus = InputFocus::PluginSource;
                    break;
                case HitKind::PluginCategoryPill:
                    pluginCategoryIdx = hz.a;
                    break;
                case HitKind::PluginBuildBtn:
                    BuildLocalPluginTriplet();
                    break;
                case HitKind::PluginLocalAddBtn:
                    AddLocalPluginFromDisk();
                    break;
                case HitKind::DesignModeToggleBtn:
                    if (centerMode == IdeCenterMode::VisualDesigner) {
                        centerMode = IdeCenterMode::CodeEditor;
                        rightPanelVisible = false;
                        inputFocus = InputFocus::CodeEditor;
                    } else {
                        centerMode = IdeCenterMode::VisualDesigner;
                        rightPanelVisible = true;
                        EnsureDesignerDocLoaded();
                    }
                    break;
                case HitKind::DesignerToolBtn:
                    EnsureDesignerDocLoaded();
                    if (hz.a >= 0 && hz.a <= 4) {
                        selectedWidgetId = boost_designer_add_widget(designerDoc.Get(), hz.a, nullptr, 48, 48, 160, 40);
                    } else if (hz.a == 5) { boost_designer_undo(designerDoc.Get()); }
                    else if (hz.a == 6) { boost_designer_redo(designerDoc.Get()); }
                    else if (hz.a == 7 && selectedWidgetId != 0u) { selectedWidgetId = boost_designer_duplicate_widget(designerDoc.Get(), selectedWidgetId); }
                    else if (hz.a == 8 && selectedWidgetId != 0u) { boost_designer_remove_widget(designerDoc.Get(), selectedWidgetId); selectedWidgetId = 0u; }
                    break;
                case HitKind::DesignerCanvas: {
                    EnsureDesignerDocLoaded();
                    uint32_t hitId = 0u;
                    int32_t hIdx = -1;
                    if (boost_designer_hit_test(designerDoc.Get(), x - lastCanvasRect.left, y - lastCanvasRect.top, &hitId, &hIdx) == 1) {
                        selectedWidgetId = hitId;
                        dragHandleIdx = hIdx;
                        dragLastPt = POINT{ x, y };
                        SetCapture(hwnd);
                    }
                    break;
                }
                case HitKind::InspectorField: {
                    BoostDesignerWidget w{};
                    if (GetSelectedWidget(w)) {
                        inspectorEditField = hz.a;
                        inputFocus = InputFocus::InspectorField;
                        if (hz.a == 0) inspectorEditBuf = w.name;
                        else if (hz.a == 1) inspectorEditBuf = w.text;
                        else if (hz.a == 2) inspectorEditBuf = std::to_string(w.x);
                        else if (hz.a == 3) inspectorEditBuf = std::to_string(w.y);
                        else if (hz.a == 4) inspectorEditBuf = std::to_string(w.w);
                        else if (hz.a == 5) inspectorEditBuf = std::to_string(w.h);
                        else if (hz.a == 6) inspectorEditBuf = std::to_string(w.radius);
                    }
                    break;
                }
                case HitKind::InspectorColorSwatch: {
                    BoostDesignerWidget w{};
                    if (GetSelectedWidget(w)) {
                        w.fill_rgb = static_cast<uint32_t>(hz.a);
                        boost_designer_update_widget(designerDoc.Get(), &w);
                    }
                    break;
                }
                case HitKind::InspectorZOrderBtn: {
                    BoostDesignerWidget w{};
                    if (GetSelectedWidget(w)) {
                        w.radius = std::clamp(w.radius + (hz.a != 0 ? 2 : -2), 0, 24);
                        boost_designer_update_widget(designerDoc.Get(), &w);
                    }
                    break;
                }
                case HitKind::ContextMenuItem:
                    if (contextMenuKind == IdeContextMenuKind::Explorer) {
                        if (hz.a == 0) { modalKind = IdeModalKind::NewFile; modalTitle = "Yeni Dosya Adı"; modalInput = "yeni.bst"; inputFocus = InputFocus::ModalInput; }
                        else if (hz.a == 1) { modalKind = IdeModalKind::NewFolder; modalTitle = "Yeni Klasör Adı"; modalInput = "yeni_klasor"; inputFocus = InputFocus::ModalInput; }
                        else if (hz.a == 2) { modalKind = IdeModalKind::RenameItem; modalTitle = "Yeni Ad"; modalInput = ""; inputFocus = InputFocus::ModalInput; }
                        else if (hz.a == 3) { modalKind = IdeModalKind::ConfirmDelete; modalTitle = "Seçili öğe silinsin mi?"; inputFocus = InputFocus::ModalInput; }
                    } else if (contextMenuKind == IdeContextMenuKind::Editor && hz.a == 3) {
                        SaveActiveFile();
                    }
                    contextMenuKind = IdeContextMenuKind::None;
                    break;
                case HitKind::ModalOkBtn:
                    CommitModal();
                    break;
                case HitKind::ModalCancelBtn:
                    modalKind = IdeModalKind::None;
                    inputFocus = InputFocus::CodeEditor;
                    break;
                default:
                    break;
            }
            InvalidateRect(hwnd, nullptr, FALSE);
            return;
        }

        // Üst başlık çubuğunun boş alanından pencere sürükleme
        if (y < S(IdeMetrics::kTopBarHeight)) {
            ReleaseCapture();
            SendMessageW(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
        }
    }

    void HandleChar(wchar_t ch) {
        if (ch < 32 && ch != L'\b' && ch != L'\r' && ch != L'\t') {
            return;
        }
        std::string utf8Char;
        if (ch >= 32) {
            WideToUtf8(std::wstring_view(&ch, 1u), utf8Char);
        }

        auto applyToStr = [&](std::string& s) {
            if (ch == L'\b') {
                if (!s.empty()) {
                    s.pop_back();
                    while (!s.empty() && (static_cast<unsigned char>(s.back()) & 0xC0u) == 0x80u) {
                        s.pop_back();
                    }
                }
            } else if (ch >= 32) {
                s.append(utf8Char);
            }
        };

        switch (inputFocus) {
            case InputFocus::ExtSearch:
                applyToStr(extQuery);
                extScrollY = 0;
                RefreshPackages();
                break;
            case InputFocus::ProjectSearch:
                applyToStr(searchQuery);
                RunProjectSearch();
                break;
            case InputFocus::PluginId:
                applyToStr(pluginId);
                break;
            case InputFocus::PluginName:
                applyToStr(pluginDisplayName);
                break;
            case InputFocus::PluginSource:
                if (pluginSourceLines.empty()) pluginSourceLines.push_back("");
                if (ch == L'\r') pluginSourceLines.push_back("");
                else applyToStr(pluginSourceLines.back());
                break;
            case InputFocus::ModalInput:
                if (ch == L'\r') CommitModal();
                else applyToStr(modalInput);
                break;
            case InputFocus::InspectorField:
                if (ch == L'\r') {
                    BoostDesignerWidget w{};
                    if (GetSelectedWidget(w)) {
                        if (inspectorEditField == 0) CopyUtf8Bounded(w.name, sizeof(w.name), inspectorEditBuf);
                        else if (inspectorEditField == 1) CopyUtf8Bounded(w.text, sizeof(w.text), inspectorEditBuf);
                        else {
                            const int32_t v = std::atoi(inspectorEditBuf.c_str());
                            if (inspectorEditField == 2) w.x = v;
                            else if (inspectorEditField == 3) w.y = v;
                            else if (inspectorEditField == 4) w.w = std::max(16, v);
                            else if (inspectorEditField == 5) w.h = std::max(16, v);
                            else if (inspectorEditField == 6) w.radius = std::clamp(v, 0, 32);
                        }
                        boost_designer_update_widget(designerDoc.Get(), &w);
                    }
                    inspectorEditField = -1;
                    inputFocus = InputFocus::CodeEditor;
                } else {
                    applyToStr(inspectorEditBuf);
                }
                break;
            case InputFocus::CodeEditor: {
                OpenTab* t = ActiveTab();
                if (t == nullptr || t->kind != TabKind::File || centerMode != IdeCenterMode::CodeEditor) {
                    return;
                }
                if (t->lines.empty()) t->lines.push_back("");
                t->cursorLine = std::clamp(t->cursorLine, 0, static_cast<int32_t>(t->lines.size()) - 1);
                std::string& line = t->lines[static_cast<size_t>(t->cursorLine)];
                t->cursorCol = std::clamp(t->cursorCol, 0, static_cast<int32_t>(line.size()));
                if (ch == L'\r') {
                    std::string tail = line.substr(static_cast<size_t>(t->cursorCol));
                    line.erase(static_cast<size_t>(t->cursorCol));
                    t->lines.insert(t->lines.begin() + t->cursorLine + 1, std::move(tail));
                    ++t->cursorLine;
                    t->cursorCol = 0;
                    t->dirty = true;
                } else if (ch == L'\b') {
                    if (t->cursorCol > 0) {
                        size_t del = static_cast<size_t>(t->cursorCol) - 1u;
                        while (del > 0u && (static_cast<unsigned char>(line[del]) & 0xC0u) == 0x80u) --del;
                        line.erase(del, static_cast<size_t>(t->cursorCol) - del);
                        t->cursorCol = static_cast<int32_t>(del);
                        t->dirty = true;
                    } else if (t->cursorLine > 0) {
                        const int32_t prevLen = static_cast<int32_t>(t->lines[static_cast<size_t>(t->cursorLine - 1)].size());
                        t->lines[static_cast<size_t>(t->cursorLine - 1)].append(line);
                        t->lines.erase(t->lines.begin() + t->cursorLine);
                        --t->cursorLine;
                        t->cursorCol = prevLen;
                        t->dirty = true;
                    }
                } else if (ch == L'\t') {
                    line.insert(static_cast<size_t>(t->cursorCol), "    ");
                    t->cursorCol += 4;
                    t->dirty = true;
                } else if (ch >= 32) {
                    line.insert(static_cast<size_t>(t->cursorCol), utf8Char);
                    t->cursorCol += static_cast<int32_t>(utf8Char.size());
                    t->dirty = true;
                }
                break;
            }
        }
        InvalidateRect(hwnd, nullptr, FALSE);
    }

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        auto* self = reinterpret_cast<Impl*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        switch (msg) {
            case WM_NCCREATE: {
                auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
                SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
                return TRUE;
            }
            case WM_ERASEBKGND:
                return 1;
            case WM_SIZE:
                if (self != nullptr) {
                    self->clientW = std::max<int32_t>(1, LOWORD(lParam));
                    self->clientH = std::max<int32_t>(1, HIWORD(lParam));
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;
            case WM_PAINT: {
                PAINTSTRUCT ps{};
                HDC dc = BeginPaint(hwnd, &ps);
                if (self != nullptr) {
                    self->Paint(dc);
                }
                EndPaint(hwnd, &ps);
                return 0;
            }
            case WM_TIMER:
                if (self != nullptr && wParam == kCaretTimerId) {
                    self->caretVisible = !self->caretVisible;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;
            case WM_MOUSEMOVE:
                if (self != nullptr) {
                    const int32_t x = GET_X_LPARAM(lParam);
                    const int32_t y = GET_Y_LPARAM(lParam);
                    if (self->dragHandleIdx >= -1 && self->selectedWidgetId != 0u && self->designerDoc) {
                        const int32_t dx = x - self->dragLastPt.x;
                        const int32_t dy = y - self->dragLastPt.y;
                        self->dragLastPt = POINT{ x, y };
                        if (self->dragHandleIdx == -1) {
                            boost_designer_move_widget(self->designerDoc.Get(), self->selectedWidgetId, dx, dy, 8);
                        } else {
                            boost_designer_resize_widget(self->designerDoc.Get(), self->selectedWidgetId, self->dragHandleIdx, dx, dy, 8);
                        }
                        InvalidateRect(hwnd, nullptr, FALSE);
                        return 0;
                    }
                    HitKind nk = HitKind::None;
                    int32_t na = -1, nb = -1;
                    for (auto it = self->hitZones.rbegin(); it != self->hitZones.rend(); ++it) {
                        if (PtInRectSafe(it->rect, x, y)) {
                            nk = it->kind; na = it->a; nb = it->b;
                            break;
                        }
                    }
                    if (nk != self->hoverKind || na != self->hoverA || nb != self->hoverB) {
                        self->hoverKind = nk; self->hoverA = na; self->hoverB = nb;
                        InvalidateRect(hwnd, nullptr, FALSE);
                    }
                }
                return 0;
            case WM_LBUTTONDOWN:
                if (self != nullptr) {
                    self->HandleLeftClick(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
                }
                return 0;
            case WM_LBUTTONUP:
                if (self != nullptr && self->dragHandleIdx >= -1) {
                    self->dragHandleIdx = -2;
                    ReleaseCapture();
                }
                return 0;
            case WM_RBUTTONDOWN:
                if (self != nullptr) {
                    const int32_t x = GET_X_LPARAM(lParam);
                    const int32_t y = GET_Y_LPARAM(lParam);
                    const int32_t sideRight = self->S(IdeMetrics::kActivityBarWidth) + (self->sideBarVisible ? self->S(IdeMetrics::kSideBarWidth) : 0);
                    self->contextMenuX = x;
                    self->contextMenuY = y;
                    self->contextMenuKind = (x < sideRight) ? IdeContextMenuKind::Explorer : IdeContextMenuKind::Editor;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;
            case WM_MOUSEWHEEL:
                if (self != nullptr) {
                    const int32_t delta = GET_WHEEL_DELTA_WPARAM(wParam) > 0 ? -1 : 1;
                    POINT pt{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
                    ScreenToClient(hwnd, &pt);
                    const int32_t sideRight = self->S(IdeMetrics::kActivityBarWidth) + (self->sideBarVisible ? self->S(IdeMetrics::kSideBarWidth) : 0);
                    if (pt.x < sideRight) {
                        if (self->activityView == IdeActivityView::Extensions) {
                            const int32_t totalCards = static_cast<int32_t>(self->extInstalled.size() + self->extMarketplace.size());
                            const int32_t maxScroll = std::max(0, totalCards * self->S(IdeMetrics::kExtCardHeight) - 240);
                            self->extScrollY = std::clamp(self->extScrollY + delta * self->S(48), 0, maxScroll);
                        } else if (self->activityView == IdeActivityView::Explorer) {
                            self->explorerScroll = std::max(0, self->explorerScroll + delta * 2);
                        }
                    } else if (self->centerMode == IdeCenterMode::ReleaseNotes) {
                        self->releaseNotesScroll = std::max(0, self->releaseNotesScroll + delta * 3);
                    } else if (OpenTab* t = self->ActiveTab(); t != nullptr && t->kind == TabKind::File) {
                        t->scrollLine = std::clamp(t->scrollLine + delta * 3, 0, std::max(0, static_cast<int32_t>(t->lines.size()) - 1));
                    }
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;
            case WM_CHAR:
                if (self != nullptr) {
                    self->HandleChar(static_cast<wchar_t>(wParam));
                }
                return 0;
            case WM_KEYDOWN:
                if (self != nullptr) {
                    const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
                    if (ctrl && wParam == 'S') {
                        self->SaveActiveFile();
                        InvalidateRect(hwnd, nullptr, FALSE);
                    } else if (wParam == VK_ESCAPE) {
                        self->openTopMenuIdx = -1;
                        self->langMenuOpen = false;
                        self->contextMenuKind = IdeContextMenuKind::None;
                        self->modalKind = IdeModalKind::None;
                        InvalidateRect(hwnd, nullptr, FALSE);
                    } else if (self->inputFocus == InputFocus::CodeEditor) {
                        if (OpenTab* t = self->ActiveTab(); t != nullptr && t->kind == TabKind::File) {
                            if (wParam == VK_UP) t->cursorLine = std::max(0, t->cursorLine - 1);
                            else if (wParam == VK_DOWN) t->cursorLine = std::min(std::max(0, static_cast<int32_t>(t->lines.size()) - 1), t->cursorLine + 1);
                            else if (wParam == VK_LEFT) t->cursorCol = std::max(0, t->cursorCol - 1);
                            else if (wParam == VK_RIGHT) t->cursorCol = std::min(static_cast<int32_t>(t->lines[static_cast<size_t>(t->cursorLine)].size()), t->cursorCol + 1);
                            InvalidateRect(hwnd, nullptr, FALSE);
                        }
                    }
                }
                return 0;
            case WM_BOOST_BUILD_DONE:
                if (self != nullptr) {
                    std::string log;
                    int32_t rc = 0;
                    {
                        std::lock_guard<std::mutex> lock(self->buildMtx);
                        log = std::move(self->pendingBuildLog);
                        rc = self->pendingBuildCode;
                    }
                    std::istringstream iss(log);
                    std::string ln;
                    while (std::getline(iss, ln)) {
                        self->outputLines.push_back(ln);
                    }
                    self->errorCount = (rc == 0) ? 0 : 1;
                    self->statusMessage = boost_i18n_tr(rc == 0 ? "status.build_ok" : "status.build_failed");
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;
            case WM_DESTROY:
                KillTimer(hwnd, kCaretTimerId);
                PostQuitMessage(0);
                return 0;
            default:
                return DefWindowProcW(hwnd, msg, wParam, lParam);
        }
    }
};

// ============================================================================
// IdeShellWindow Genel Metodları
// ============================================================================

IdeShellWindow::IdeShellWindow() : m_impl(std::make_unique<Impl>()) {}
IdeShellWindow::~IdeShellWindow() noexcept { Shutdown(); }
IdeShellWindow::IdeShellWindow(IdeShellWindow&&) noexcept = default;
IdeShellWindow& IdeShellWindow::operator=(IdeShellWindow&&) noexcept = default;

bool IdeShellWindow::Initialize(const std::string& workspaceDirUtf8, bool selfTestMode) {
    if (!m_impl) {
        m_impl = std::make_unique<Impl>();
    }
    Impl& s = *m_impl;
    s.selfTestMode = selfTestMode;

    (void)boost_win10_enable_dpi_awareness();

    {
        std::string cand = workspaceDirUtf8;
        while (!cand.empty() && (cand.front() == '"' || cand.front() == ' ')) {
            cand.erase(cand.begin());
        }
        while (!cand.empty() && (cand.back() == '"' || cand.back() == ' ')) {
            cand.pop_back();
        }
        std::error_code ec;
        if (!cand.empty() && std::filesystem::is_directory(std::filesystem::path(ToWide(cand)), ec)) {
            s.workspaceDir = cand;
        } else if (std::filesystem::is_directory(L"C:\\Boost\\tests", ec)) {
            s.workspaceDir = "C:\\Boost\\tests";
        } else {
            ec.clear();
            WideToUtf8(std::filesystem::current_path(ec).wstring(), s.workspaceDir);
        }
    }

    HINSTANCE hInst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = &Impl::WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    wc.hIcon = LoadIconW(hInst, MAKEINTRESOURCEW(kLogoResourceId));
    wc.lpszClassName = kIdeWindowClassName;
    RegisterClassExW(&wc);

    const int32_t sx = std::max(0, (GetSystemMetrics(SM_CXSCREEN) - IdeMetrics::kDefaultWindowWidth) / 2);
    const int32_t sy = std::max(0, (GetSystemMetrics(SM_CYSCREEN) - IdeMetrics::kDefaultWindowHeight) / 2);

    s.hwnd = CreateWindowExW(
        0u,
        kIdeWindowClassName,
        L"Boost IDE v5.5.0",
        WS_POPUP | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_SYSMENU,
        sx, sy, IdeMetrics::kDefaultWindowWidth, IdeMetrics::kDefaultWindowHeight,
        nullptr, nullptr, hInst, &s
    );
    if (s.hwnd == nullptr) {
        return false;
    }

    const UINT dpi = GetDpiForWindow(s.hwnd);
    s.dpiScale = (dpi >= 96u) ? (static_cast<float>(dpi) / 96.0f) : 1.0f;
    s.RecreateFonts();
    s.LoadLogoIcons();
    (void)boost_win11_apply_window_chrome(s.hwnd, 1, 1, 0);

    RECT rc{};
    GetClientRect(s.hwnd, &rc);
    s.clientW = std::max<int32_t>(1, rc.right - rc.left);
    s.clientH = std::max<int32_t>(1, rc.bottom - rc.top);

    s.statusMessage = boost_i18n_tr("status.ready");
    s.LoadReleaseNotes();
    s.RefreshExplorer();
    s.RefreshPackages();
    s.OpenOrFocusSpecialTab(TabKind::Welcome);
    s.OpenOrFocusSpecialTab(TabKind::ReleaseNotes);
    s.activeTabIdx = 0; // Açılışta Welcome aktif
    s.SyncCenterModeFromActiveTab();

    // WindowsBoost D3D11/CPU önizleme yüzeyi doğrulama için hazır tutulur
    s.previewSurface.Reset(boost_surface_create(nullptr, 256, 160, BOOST_BACKEND_AUTO));

    SetTimer(s.hwnd, kCaretTimerId, kCaretBlinkMs, nullptr);
    s.initialized = true;
    return true;
}

int32_t IdeShellWindow::RunMessageLoop() {
    if (!m_impl || !m_impl->initialized || m_impl->hwnd == nullptr) {
        return -1;
    }
    ShowWindow(m_impl->hwnd, SW_SHOWNORMAL);
    UpdateWindow(m_impl->hwnd);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0u, 0u) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return static_cast<int32_t>(msg.wParam);
}

int32_t IdeShellWindow::RunSelfTest() {
    if (!m_impl || !m_impl->initialized || m_impl->hwnd == nullptr) {
        return -1;
    }
    Impl& s = *m_impl;

    // 1. Splash video (acilis.mp4) doğrulaması
    int32_t splashOk = (boost_ide_play_splash_video("C:\\Users\\pc\\Downloads\\acilis.mp4", 500, 1) == 0) ? 1 : 0;

    // 2. Logo + DPI + Win11 krom + D3D11/CPU yüzeyi
    const int32_t logoOk = s.logoLoaded ? 1 : 0;
    const int32_t backend = s.previewSurface ? boost_surface_active_backend(s.previewSurface.Get()) : -1;

    // 3. 6 Dil Geçişi Doğrulaması (TR -> EN -> ES -> RU -> DE -> AF -> TR)
    bool langsOk = true;
    for (int32_t l = 0; l < BOOST_LANG_COUNT; ++l) {
        boost_i18n_set_lang(l);
        const char* code = boost_i18n_lang_code(l);
        const char* trTitle = boost_i18n_tr("ext.title");
        if (boost_i18n_get_lang() != l || code == nullptr || code[0] == '\0' || trTitle == nullptr || trTitle[0] == '\0') {
            langsOk = false;
        }
    }
    boost_i18n_set_lang(BOOST_LANG_TR);

    // 4. 45 Paketlik Katalog ve "Boost Rules" Araması Doğrulaması
    const size_t pkgCount = s.pkgBridge.Count();
    std::array<size_t, 64> searchIdx{};
    const size_t rulesHits = s.pkgBridge.Search("Boost Rules", searchIdx.data(), searchIdx.size());
    bool rulesTopOk = false;
    if (rulesHits > 0u) {
        BoostPackageInfo topPkg{};
        if (s.pkgBridge.Get(searchIdx[0], &topPkg) == 0 && std::strcmp(topPkg.id, "boost-rules-ai") == 0) {
            rulesTopOk = true;
        }
    }

    // 5. Tüm VS Code Modern Dark Görünümlerinde Gerçek WM_PAINT + Direct2D Çizimi
    ShowWindow(s.hwnd, SW_SHOWNOACTIVATE);
    auto paintFrame = [&]() {
        InvalidateRect(s.hwnd, nullptr, FALSE);
        UpdateWindow(s.hwnd);
    };

    // Welcome + Explorer
    s.activityView = IdeActivityView::Explorer;
    s.centerMode = IdeCenterMode::Welcome;
    paintFrame();

    // Extensions (45 paket) + "Boost Rules" filtresi
    s.activityView = IdeActivityView::Extensions;
    s.extQuery = "Boost Rules";
    s.RefreshPackages();
    paintFrame();

    // Release Notes: 5.5.0
    s.OpenOrFocusSpecialTab(TabKind::ReleaseNotes);
    paintFrame();

    // Eklenti Yaz (Author Plugin)
    s.OpenOrFocusSpecialTab(TabKind::AuthorPlugin);
    paintFrame();

    // Visual Designer + Inspector
    s.centerMode = IdeCenterMode::VisualDesigner;
    s.rightPanelVisible = true;
    s.EnsureDesignerDocLoaded();
    paintFrame();

    MSG msg{};
    while (PeekMessageW(&msg, nullptr, 0u, 0u, PM_REMOVE) != FALSE) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    const int32_t paintsDone = s.paintCount;
    ShowWindow(s.hwnd, SW_HIDE);

    if (!langsOk || pkgCount < 45u || !rulesTopOk || paintsDone < 4) {
        std::cerr << "[BoostIDE SelfTest HATA] langsOk=" << langsOk
                  << " pkgCount=" << pkgCount
                  << " rulesTopOk=" << rulesTopOk
                  << " paints=" << paintsDone << "\n";
        return -10;
    }

    std::cout << "[BoostIDE SelfTest] BASARILI | LogoLoaded=" << logoOk
              << " SplashVideoOK=" << splashOk
              << " Langs6OK=" << (langsOk ? 1 : 0)
              << " Packages=" << pkgCount
              << " BoostRulesAI_Top=" << (rulesTopOk ? 1 : 0)
              << " SurfaceBackend=" << backend
              << " PaintFrames=" << paintsDone << "\n";
    std::cout.flush();
    return 0;
}

void IdeShellWindow::Shutdown() noexcept {
    if (!m_impl) {
        return;
    }
    Impl& s = *m_impl;
    if (s.buildThread.joinable()) {
        s.buildThread.join();
    }
    s.previewSurface.Reset();
    s.designerDoc.Reset();
    s.pkgBridge.Release();
    s.d2d.Release();
    s.backBuffer.Release();
    s.ReleaseLogoIcons();
    s.fontUi.Reset();
    s.fontUiBold.Reset();
    s.fontUiSmall.Reset();
    s.fontTitleLarge.Reset();
    s.fontHeading.Reset();
    s.fontCode.Reset();

    if (s.hwnd != nullptr && IsWindow(s.hwnd) != FALSE) {
        DestroyWindow(s.hwnd);
    }
    s.hwnd = nullptr;
    s.initialized = false;
}

} // namespace boost::ide

// ============================================================================
// C-ABI DLL Giriş Noktası (GUI-IDE.dll)
// ============================================================================

BOOST_EXTERN_C_BEGIN

BOOST_GUI_IDE_API int32_t boost_gui_ide_run(
    const char* workspace_dir_utf8,
    int32_t self_test_mode
) {
    try {
        boost::ide::IdeShellWindow shell;
        const std::string ws = (workspace_dir_utf8 != nullptr) ? std::string(workspace_dir_utf8) : std::string();
        if (!shell.Initialize(ws, self_test_mode != 0)) {
            return -1;
        }
        const int32_t rc = (self_test_mode != 0) ? shell.RunSelfTest() : shell.RunMessageLoop();
        shell.Shutdown();
        return rc;
    } catch (const std::exception& ex) {
        std::cerr << "[GUI-IDE Hata] " << ex.what() << "\n";
        return -98;
    } catch (...) {
        return -99;
    }
}

BOOST_EXTERN_C_END
