/**
 * @file    hybrid_host.cpp
 * @module  Boost.WinHybrid (boostwindowshybrid.dll)
 * @purpose `.bsd` arayüz tanımlarını `BoostDesigner` üzerinden yükleyip gerçek bir
 *          Windows 10/11 DPI-farkında (`LowWindows10`/`LowWindows11`) pencere üzerinde
 *          `WindowsBoost.dll` (D3D11 GPU + CPU fallback) ile çizen, 16 ms (~60 FPS)
 *          `ease-out cubic` animasyon motorunu (`at`/`size`/`fill`), canlı metin
 *          güncellemesini ve buton `hover`/`active`/`press` olaylarını sunan C-ABI
 *          hibrit GUI sunucusunu gerçekleştirir.
 *          Bağımlılıklar: boost_win_hybrid.h, boost_designer.h, boost_graphics.h,
 *                         boost_framework.h, Win32 API, C++20 STL.
 */

#ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
  #define NOMINMAX
#endif

#include "boost_win_hybrid.h"
#include "boost_designer.h"
#include "boost_framework.h"
#include "boost_graphics.h"

#include <windows.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace {

// =============================================================================
// 1. Sabitler, Modern Developer-Tool Renk Token'ları ve Ortak Kuyruklar
// =============================================================================

constexpr const char* kHybridVersionStr = "Boost Windows Hybrid GUI Host 4.5";

/// @brief Gömülü uygulama ikonu kaynak kimliği (`resources/boost_app.rc` ile eşleşir).
constexpr UINT kIconResourceId = 101u;

/// @brief 60 FPS animasyon zamanlayıcı kimliği ve periyodu (16 ms).
constexpr UINT_PTR kAnimTimerId = 1u;
constexpr UINT     kAnimTimerMs = 16u;

/// @brief Animasyon özellik türleri (`vm_native_exec.hpp` ile ortak sözleşme).
constexpr int32_t kPropAt   = 0;
constexpr int32_t kPropSize = 1;
constexpr int32_t kPropFill = 2;

/// @brief Pencere sınıfı adı.
constexpr const wchar_t* kWindowClassName = L"BoostWinHybridHostWindowClass";

/**
 * @struct PendingTextCmd
 * @brief  Pencere açılmadan önce veya olay işleyicisi içinden gelen metin güncelleme komutu.
 */
struct PendingTextCmd {
    std::string widget_id;
    std::string text_utf8;
};

/// @brief Çoklu çağrı ve pencere öncesi kuyruklama için mutex korumalı global komut kuyrukları.
std::mutex                      g_queue_mutex;
std::vector<BoostHybridAnimCmd> g_pending_anims;
std::vector<PendingTextCmd>     g_pending_texts;
HWND                            g_active_hwnd = nullptr;

/**
 * @brief  UTF-8 metni Win32 API çağrıları için UTF-16 `std::wstring` biçimine çevirir.
 */
std::wstring Utf8ToWide(const char* utf8) {
    if (utf8 == nullptr || utf8[0] == '\0') {
        return {};
    }
    const int needed = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, nullptr, 0);
    if (needed <= 1) {
        return {};
    }
    std::wstring out(static_cast<size_t>(needed - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8, -1, out.data(), needed);
    return out;
}

/**
 * @brief  0x00RRGGBB paketli rengi `BoostColor` (RGBA) yapısına dönüştürür.
 */
BoostColor RgbToBoostColor(uint32_t rgb, uint8_t alpha = 255u) noexcept {
    BoostColor c;
    c.r = static_cast<uint8_t>((rgb >> 16u) & 0xFFu);
    c.g = static_cast<uint8_t>((rgb >> 8u) & 0xFFu);
    c.b = static_cast<uint8_t>(rgb & 0xFFu);
    c.a = alpha;
    return c;
}

/**
 * @brief  Renk parlaklığını hover (+delta) veya active (-delta) durumları için ayarlar.
 */
uint32_t AdjustRgbBrightness(uint32_t rgb, int32_t delta) noexcept {
    const auto clamp_ch = [](int32_t v) noexcept -> uint32_t {
        if (v < 0) return 0u;
        if (v > 255) return 255u;
        return static_cast<uint32_t>(v);
    };
    const uint32_t r = clamp_ch(static_cast<int32_t>((rgb >> 16u) & 0xFFu) + delta);
    const uint32_t g = clamp_ch(static_cast<int32_t>((rgb >> 8u) & 0xFFu) + delta);
    const uint32_t b = clamp_ch(static_cast<int32_t>(rgb & 0xFFu) + delta);
    return (r << 16u) | (g << 8u) | b;
}

/**
 * @brief  Ease-out cubic eğrisi: `1 - (1 - t)^3`, t ∈ [0, 1].
 */
double EaseOutCubic(double t) noexcept {
    if (t <= 0.0) return 0.0;
    if (t >= 1.0) return 1.0;
    const double inv = 1.0 - t;
    return 1.0 - (inv * inv * inv);
}

/**
 * @brief  Gömülü `IDI_BOOST_LOGO = 101` veya diskteki `boost_logo.ico` yedeğini yükler.
 * @param  out_owned_icon Diskten yüklendiyse `DestroyIcon` gerektirdiği için true döner.
 */
HICON LoadBoostAppIcon(int32_t cx, int32_t cy, bool& out_owned_icon) {
    out_owned_icon = false;
    HMODULE exe_mod = GetModuleHandleW(nullptr);
    HICON icon = static_cast<HICON>(LoadImageW(
        exe_mod,
        MAKEINTRESOURCEW(kIconResourceId),
        IMAGE_ICON,
        cx,
        cy,
        LR_DEFAULTCOLOR));
    if (icon != nullptr) {
        return icon;
    }

    // Yedek yollar: yürütülebilir klasördeki `boost_logo.ico` ve `resources/boost_logo.ico`
    wchar_t exe_path[MAX_PATH] = {};
    const DWORD len = GetModuleFileNameW(nullptr, exe_path, MAX_PATH);
    std::vector<std::filesystem::path> candidates;
    if (len > 0u && len < MAX_PATH) {
        const std::filesystem::path dir = std::filesystem::path(exe_path).parent_path();
        candidates.push_back(dir / L"boost_logo.ico");
        candidates.push_back(dir / L"resources" / L"boost_logo.ico");
        candidates.push_back(dir.parent_path() / L"resources" / L"boost_logo.ico");
    }
    candidates.push_back(std::filesystem::path(L"resources") / L"boost_logo.ico");

    for (const auto& path : candidates) {
        std::error_code ec;
        if (!std::filesystem::exists(path, ec)) {
            continue;
        }
        icon = static_cast<HICON>(LoadImageW(
            nullptr,
            path.c_str(),
            IMAGE_ICON,
            cx,
            cy,
            LR_LOADFROMFILE));
        if (icon != nullptr) {
            out_owned_icon = true;
            return icon;
        }
    }
    return nullptr;
}

// =============================================================================
// 2. Canlı Sahne Widget ve Animasyon Durum Yapıları
// =============================================================================

/**
 * @struct ActiveAnim
 * @brief  Bir bileşen üzerinde devam eden `ease-out cubic` animasyon durumu.
 */
struct ActiveAnim {
    size_t   widget_index = 0u;
    int32_t  prop_kind    = kPropAt;
    double   start_x      = 0.0;
    double   start_y      = 0.0;
    double   target_x     = 0.0;
    double   target_y     = 0.0;
    uint32_t start_rgb    = 0u;
    uint32_t target_rgb   = 0u;
    double   elapsed_ms   = 0.0;
    double   duration_ms  = 200.0;
};

/**
 * @struct LiveWidget
 * @brief  `.bsd` belgesinden yüklenen ve çalışma zamanında canlandırılan bileşen kaydı.
 */
struct LiveWidget {
    int32_t     kind      = BOOST_WIDGET_PANEL;
    std::string name;
    std::string text;
    double      x         = 0.0;
    double      y         = 0.0;
    double      w         = 100.0;
    double      h         = 40.0;
    uint32_t    fill_rgb  = 0x1C222Du;
    uint32_t    text_rgb  = 0xF1F5F9u;
    int32_t     radius    = 6;
    int32_t     font_size = 14;
};

/**
 * @struct HybridHostState
 * @brief  Tek bir hibrit GUI pencere oturumunun tüm çizim, etkileşim ve animasyon durumu.
 *         Sahiplik: `surface`, `ui_font` ve diskten yüklenen ikonlar `Cleanup()` içinde
 *         deterministik olarak serbest bırakılır.
 */
struct HybridHostState {
    HWND                       hwnd           = nullptr;
    BoostSurfaceHandle         surface        = nullptr;
    HFONT                      ui_font        = nullptr;
    HICON                      big_icon       = nullptr;
    HICON                      small_icon     = nullptr;
    bool                       owns_big_icon  = false;
    bool                       owns_small_icon = false;
    int32_t                    width          = 960;
    int32_t                    height         = 600;
    uint32_t                   bg_rgb         = 0x0E1116u;
    int32_t                    hovered_index  = -1;
    int32_t                    pressed_index  = -1;
    int64_t                    last_tick_ms   = 0;
    BoostHybridEventDispatchFn on_event       = nullptr;
    void*                      user_ctx       = nullptr;
    std::vector<LiveWidget>    widgets;
    std::vector<ActiveAnim>    anims;

    void Cleanup() noexcept {
        if (surface != nullptr) {
            boost_surface_destroy(surface);
            surface = nullptr;
        }
        if (ui_font != nullptr) {
            DeleteObject(ui_font);
            ui_font = nullptr;
        }
        if (owns_big_icon && big_icon != nullptr) {
            DestroyIcon(big_icon);
        }
        big_icon      = nullptr;
        owns_big_icon = false;
        if (owns_small_icon && small_icon != nullptr) {
            DestroyIcon(small_icon);
        }
        small_icon      = nullptr;
        owns_small_icon = false;
    }

    int32_t FindWidgetByName(const char* name) const noexcept {
        if (name == nullptr) {
            return -1;
        }
        for (size_t i = 0u; i < widgets.size(); ++i) {
            if (widgets[i].name == name) {
                return static_cast<int32_t>(i);
            }
        }
        return -1;
    }

    int32_t HitTestInteractive(int32_t px, int32_t py) const noexcept {
        for (size_t i = widgets.size(); i > 0u; --i) {
            const size_t idx = i - 1u;
            const LiveWidget& w = widgets[idx];
            if (w.kind != BOOST_WIDGET_BUTTON && w.kind != BOOST_WIDGET_INPUT) {
                continue;
            }
            if (px >= static_cast<int32_t>(w.x) &&
                px <= static_cast<int32_t>(w.x + w.w) &&
                py >= static_cast<int32_t>(w.y) &&
                py <= static_cast<int32_t>(w.y + w.h)) {
                return static_cast<int32_t>(idx);
            }
        }
        return -1;
    }

    void DrainPendingQueues() {
        std::vector<BoostHybridAnimCmd> local_anims;
        std::vector<PendingTextCmd>     local_texts;
        {
            std::lock_guard<std::mutex> lock(g_queue_mutex);
            local_anims.swap(g_pending_anims);
            local_texts.swap(g_pending_texts);
        }

        for (const PendingTextCmd& cmd : local_texts) {
            const int32_t idx = FindWidgetByName(cmd.widget_id.c_str());
            if (idx >= 0) {
                widgets[static_cast<size_t>(idx)].text = cmd.text_utf8;
            }
        }

        for (const BoostHybridAnimCmd& cmd : local_anims) {
            const int32_t idx = FindWidgetByName(cmd.widget_id);
            if (idx < 0) {
                continue;
            }
            LiveWidget& w = widgets[static_cast<size_t>(idx)];
            if (cmd.duration_ms <= 0) {
                if (cmd.prop_kind == kPropAt) {
                    w.x = static_cast<double>(cmd.target_x);
                    w.y = static_cast<double>(cmd.target_y);
                } else if (cmd.prop_kind == kPropSize) {
                    w.w = static_cast<double>(std::max(16, cmd.target_x));
                    w.h = static_cast<double>(std::max(16, cmd.target_y));
                } else if (cmd.prop_kind == kPropFill) {
                    w.fill_rgb = cmd.target_rgb & 0x00FFFFFFu;
                }
                continue;
            }

            // Aynı bileşen ve aynı özellikteki eski animasyonu yenisiyle değiştir
            anims.erase(
                std::remove_if(anims.begin(), anims.end(), [&](const ActiveAnim& a) {
                    return a.widget_index == static_cast<size_t>(idx) && a.prop_kind == cmd.prop_kind;
                }),
                anims.end());

            ActiveAnim a;
            a.widget_index = static_cast<size_t>(idx);
            a.prop_kind    = cmd.prop_kind;
            a.elapsed_ms   = 0.0;
            a.duration_ms  = static_cast<double>(cmd.duration_ms);
            if (cmd.prop_kind == kPropAt) {
                a.start_x  = w.x;
                a.start_y  = w.y;
                a.target_x = static_cast<double>(cmd.target_x);
                a.target_y = static_cast<double>(cmd.target_y);
            } else if (cmd.prop_kind == kPropSize) {
                a.start_x  = w.w;
                a.start_y  = w.h;
                a.target_x = static_cast<double>(std::max(16, cmd.target_x));
                a.target_y = static_cast<double>(std::max(16, cmd.target_y));
            } else if (cmd.prop_kind == kPropFill) {
                a.start_rgb  = w.fill_rgb;
                a.target_rgb = cmd.target_rgb & 0x00FFFFFFu;
            }
            anims.push_back(a);
        }
    }

    bool StepAnimations(double dt_ms) {
        DrainPendingQueues();
        if (anims.empty()) {
            return false;
        }
        for (size_t i = 0u; i < anims.size();) {
            ActiveAnim& a = anims[i];
            a.elapsed_ms += dt_ms;
            const double raw_t = (a.duration_ms > 0.0) ? (a.elapsed_ms / a.duration_ms) : 1.0;
            const double eased = EaseOutCubic(raw_t);

            if (a.widget_index < widgets.size()) {
                LiveWidget& w = widgets[a.widget_index];
                if (a.prop_kind == kPropAt) {
                    w.x = a.start_x + (a.target_x - a.start_x) * eased;
                    w.y = a.start_y + (a.target_y - a.start_y) * eased;
                } else if (a.prop_kind == kPropSize) {
                    w.w = a.start_x + (a.target_x - a.start_x) * eased;
                    w.h = a.start_y + (a.target_y - a.start_y) * eased;
                } else if (a.prop_kind == kPropFill) {
                    const double sr = static_cast<double>((a.start_rgb >> 16u) & 0xFFu);
                    const double sg = static_cast<double>((a.start_rgb >> 8u) & 0xFFu);
                    const double sb = static_cast<double>(a.start_rgb & 0xFFu);
                    const double tr = static_cast<double>((a.target_rgb >> 16u) & 0xFFu);
                    const double tg = static_cast<double>((a.target_rgb >> 8u) & 0xFFu);
                    const double tb = static_cast<double>(a.target_rgb & 0xFFu);
                    const auto r = static_cast<uint32_t>(std::clamp(std::lround(sr + (tr - sr) * eased), 0l, 255l));
                    const auto g = static_cast<uint32_t>(std::clamp(std::lround(sg + (tg - sg) * eased), 0l, 255l));
                    const auto b = static_cast<uint32_t>(std::clamp(std::lround(sb + (tb - sb) * eased), 0l, 255l));
                    w.fill_rgb = (r << 16u) | (g << 8u) | b;
                }
            }

            if (raw_t >= 1.0) {
                anims.erase(anims.begin() + static_cast<std::ptrdiff_t>(i));
            } else {
                ++i;
            }
        }
        return true;
    }

    void RenderFrame(HDC hdc) {
        if (surface == nullptr) {
            return;
        }
        DrainPendingQueues();

        // 1. Arka plan temizleme (modern developer-tool koyu nötr yüzey)
        boost_surface_clear(surface, RgbToBoostColor(bg_rgb, 255u));

        // 2. Tüm bileşen geometrilerini WindowsBoost yüzeyi üzerine çiz
        for (size_t i = 0u; i < widgets.size(); ++i) {
            const LiveWidget& w = widgets[i];
            const BoostRect rc{
                static_cast<int32_t>(std::lround(w.x)),
                static_cast<int32_t>(std::lround(w.y)),
                std::max(1, static_cast<int32_t>(std::lround(w.w))),
                std::max(1, static_cast<int32_t>(std::lround(w.h)))
            };

            if (w.kind == BOOST_WIDGET_LABEL) {
                // Etiketler şeffaf arka planlıdır (yalnızca GDI metin katmanında çizilir).
                continue;
            }

            uint32_t draw_rgb = w.fill_rgb;
            if (w.kind == BOOST_WIDGET_BUTTON) {
                if (static_cast<int32_t>(i) == pressed_index) {
                    draw_rgb = AdjustRgbBrightness(draw_rgb, -24);
                } else if (static_cast<int32_t>(i) == hovered_index) {
                    draw_rgb = AdjustRgbBrightness(draw_rgb, 20);
                }
            }

            if (w.radius > 0) {
                boost_surface_fill_round_rect(surface, rc, w.radius, RgbToBoostColor(draw_rgb, 255u));
            } else {
                boost_surface_fill_rect(surface, rc, RgbToBoostColor(draw_rgb, 255u));
            }

            // 1px ince nötr kenarlık (hover durumunda vurgu tonu)
            uint32_t border_rgb = 0x2A3241u;
            if (w.kind == BOOST_WIDGET_BUTTON && static_cast<int32_t>(i) == hovered_index) {
                border_rgb = 0x60A5FAu;
            } else if (w.kind == BOOST_WIDGET_INPUT) {
                border_rgb = 0x334155u;
            }
            boost_surface_draw_rect_outline(surface, rc, 1, RgbToBoostColor(border_rgb, 255u));
        }

        // 3. Yüzeyi ekrana sun (D3D11 Present veya CPU DIB BitBlt)
        boost_surface_present(surface, hdc);

        // 4. Keskin UTF-8 ClearType metin katmanını çiz
        if (hdc != nullptr) {
            const int saved = SaveDC(hdc);
            SetBkMode(hdc, TRANSPARENT);
            if (ui_font != nullptr) {
                SelectObject(hdc, ui_font);
            }
            for (const LiveWidget& w : widgets) {
                if (w.text.empty()) {
                    continue;
                }
                const std::wstring wtext = Utf8ToWide(w.text.c_str());
                if (wtext.empty()) {
                    continue;
                }
                const COLORREF cr = RGB(
                    (w.text_rgb >> 16u) & 0xFFu,
                    (w.text_rgb >> 8u) & 0xFFu,
                    w.text_rgb & 0xFFu);
                SetTextColor(hdc, cr);

                RECT tr{};
                tr.left   = static_cast<LONG>(std::lround(w.x)) + (w.kind == BOOST_WIDGET_INPUT ? 12 : 4);
                tr.top    = static_cast<LONG>(std::lround(w.y));
                tr.right  = static_cast<LONG>(std::lround(w.x + w.w)) - 4;
                tr.bottom = static_cast<LONG>(std::lround(w.y + w.h));

                UINT fmt = DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX;
                if (w.kind == BOOST_WIDGET_BUTTON) {
                    fmt |= DT_CENTER;
                } else {
                    fmt |= DT_LEFT;
                }
                DrawTextW(hdc, wtext.c_str(), static_cast<int>(wtext.size()), &tr, fmt);
            }
            RestoreDC(hdc, saved);
        }
    }
};

// =============================================================================
// 3. Win32 Pencere Yordamı (Window Procedure)
// =============================================================================

LRESULT CALLBACK HybridWndProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    auto* state = reinterpret_cast<HybridHostState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));

    switch (msg) {
        case WM_NCCREATE: {
            const auto* cs = reinterpret_cast<const CREATESTRUCTW*>(lparam);
            if (cs != nullptr && cs->lpCreateParams != nullptr) {
                SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
            }
            return DefWindowProcW(hwnd, msg, wparam, lparam);
        }

        case WM_SIZE: {
            if (state != nullptr && state->surface != nullptr) {
                const int32_t nw = std::max(1, static_cast<int32_t>(LOWORD(lparam)));
                const int32_t nh = std::max(1, static_cast<int32_t>(HIWORD(lparam)));
                state->width  = nw;
                state->height = nh;
                (void)boost_surface_resize(state->surface, nw, nh);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }

        case WM_TIMER: {
            if (state != nullptr && wparam == kAnimTimerId) {
                const int64_t now_ms = boost_runtime_time_ms();
                double dt_ms = static_cast<double>(now_ms - state->last_tick_ms);
                state->last_tick_ms = now_ms;
                if (dt_ms <= 0.0 || dt_ms > 100.0) {
                    dt_ms = 16.666;
                }
                if (state->StepAnimations(dt_ms)) {
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
            }
            return 0;
        }

        case WM_MOUSEMOVE: {
            if (state != nullptr) {
                const int32_t mx = GET_X_LPARAM(lparam);
                const int32_t my = GET_Y_LPARAM(lparam);
                const int32_t hit = state->HitTestInteractive(mx, my);
                if (hit != state->hovered_index) {
                    state->hovered_index = hit;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
            }
            return 0;
        }

        case WM_LBUTTONDOWN: {
            if (state != nullptr) {
                const int32_t mx = GET_X_LPARAM(lparam);
                const int32_t my = GET_Y_LPARAM(lparam);
                const int32_t hit = state->HitTestInteractive(mx, my);
                state->pressed_index = hit;
                if (hit >= 0) {
                    SetCapture(hwnd);
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
            }
            return 0;
        }

        case WM_LBUTTONUP: {
            if (state != nullptr) {
                const int32_t mx = GET_X_LPARAM(lparam);
                const int32_t my = GET_Y_LPARAM(lparam);
                const int32_t was_pressed = state->pressed_index;
                state->pressed_index = -1;
                if (GetCapture() == hwnd) {
                    ReleaseCapture();
                }
                const int32_t hit = state->HitTestInteractive(mx, my);
                if (was_pressed >= 0 && was_pressed == hit &&
                    static_cast<size_t>(hit) < state->widgets.size()) {
                    const std::string wname = state->widgets[static_cast<size_t>(hit)].name;
                    if (state->on_event != nullptr) {
                        state->on_event(wname.c_str(), "press", state->user_ctx);
                    }
                    state->DrainPendingQueues();
                }
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }

        case WM_ERASEBKGND:
            // Çift tamponlu WindowsBoost yüzeyi tüm alanı çizdiği için titreşim (flicker) önlenir.
            return 1;

        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd, &ps);
            if (state != nullptr) {
                state->RenderFrame(hdc);
            }
            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_DESTROY:
            KillTimer(hwnd, kAnimTimerId);
            PostQuitMessage(0);
            return 0;

        default:
            return DefWindowProcW(hwnd, msg, wparam, lparam);
    }
}

/**
 * @brief  Pencere sınıfını süreç başına yalnızca bir kez kaydeder.
 */
bool EnsureWindowClassRegistered(HINSTANCE hinst) noexcept {
    WNDCLASSEXW existing{};
    if (GetClassInfoExW(hinst, kWindowClassName, &existing) != 0) {
        return true;
    }
    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(WNDCLASSEXW);
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = &HybridWndProc;
    wc.hInstance     = hinst;
    wc.hCursor       = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    wc.hbrBackground = nullptr;
    wc.lpszClassName = kWindowClassName;
    return RegisterClassExW(&wc) != 0;
}

} // namespace

// =============================================================================
// 4. Dışa Aktarılan Saf C-ABI Fonksiyonları (boostwindowshybrid.dll)
// =============================================================================

BOOST_EXTERN_C_BEGIN

int32_t boost_hybrid_run_gui(
    const char*                bsd_source,
    BoostHybridEventDispatchFn on_event,
    void*                      user_ctx,
    int32_t                    self_test_mode) {
    if (bsd_source == nullptr || bsd_source[0] == '\0') {
        return -1;
    }

    try {
        (void)boost_win10_enable_dpi_awareness();

        // 1. `.bsd` kaynağını BoostDesigner ile ayrıştır
        BoostDesignerHandle doc = boost_designer_create();
        if (doc == nullptr) {
            return -2;
        }

        struct DesignerGuard {
            BoostDesignerHandle h;
            ~DesignerGuard() noexcept {
                if (h != nullptr) {
                    boost_designer_destroy(h);
                }
            }
        } doc_guard{doc};

        if (boost_designer_load_bsd(doc, bsd_source) != 0) {
            return -3;
        }

        HybridHostState state;
        state.on_event = on_event;
        state.user_ctx = user_ctx;

        char screen_name[128]   = {};
        char screen_header[256] = {};
        int32_t  screen_w       = 960;
        int32_t  screen_h       = 600;
        uint32_t theme_rgb      = 0x0E1116u;
        (void)boost_designer_get_screen_meta(
            doc,
            screen_name, sizeof(screen_name),
            screen_header, sizeof(screen_header),
            &screen_w, &screen_h, &theme_rgb);

        state.width  = std::clamp(screen_w, 320, 3840);
        state.height = std::clamp(screen_h, 240, 2160);
        state.bg_rgb = (theme_rgb != 0u) ? (theme_rgb & 0x00FFFFFFu) : 0x0E1116u;

        const size_t wcount = boost_designer_widget_count(doc);
        state.widgets.reserve(wcount);
        for (size_t i = 0u; i < wcount; ++i) {
            BoostDesignerWidget dw{};
            if (boost_designer_get_widget(doc, i, &dw) == 0) {
                LiveWidget lw;
                lw.kind      = dw.kind;
                lw.name      = dw.name;
                lw.text      = dw.text;
                lw.x         = static_cast<double>(dw.x);
                lw.y         = static_cast<double>(dw.y);
                lw.w         = static_cast<double>(std::max(16, dw.w));
                lw.h         = static_cast<double>(std::max(16, dw.h));
                lw.fill_rgb  = dw.fill_rgb & 0x00FFFFFFu;
                lw.text_rgb  = dw.text_rgb & 0x00FFFFFFu;
                lw.radius    = dw.radius;
                lw.font_size = dw.font_size > 0 ? dw.font_size : 14;
                state.widgets.push_back(std::move(lw));
            }
        }

        // 2. Win32 penceresini oluştur
        HINSTANCE hinst = GetModuleHandleW(nullptr);
        if (!EnsureWindowClassRegistered(hinst)) {
            return -4;
        }

        RECT wr{0, 0, state.width, state.height};
        const DWORD style = WS_OVERLAPPEDWINDOW;
        AdjustWindowRectEx(&wr, style, FALSE, 0);

        const std::wstring title = Utf8ToWide(
            screen_header[0] != '\0' ? screen_header : (screen_name[0] != '\0' ? screen_name : "Boost App"));

        HWND hwnd = CreateWindowExW(
            0,
            kWindowClassName,
            title.c_str(),
            style,
            CW_USEDEFAULT,
            CW_USEDEFAULT,
            wr.right - wr.left,
            wr.bottom - wr.top,
            nullptr,
            nullptr,
            hinst,
            &state);
        if (hwnd == nullptr) {
            return -5;
        }

        state.hwnd = hwnd;

        // RAII: pencere ve aktif HWND kaydının deterministik temizliği
        struct WindowGuard {
            HybridHostState* st;
            ~WindowGuard() noexcept {
                {
                    std::lock_guard<std::mutex> lock(g_queue_mutex);
                    if (g_active_hwnd == st->hwnd) {
                        g_active_hwnd = nullptr;
                    }
                }
                if (st->hwnd != nullptr && IsWindow(st->hwnd)) {
                    DestroyWindow(st->hwnd);
                }
                st->hwnd = nullptr;
                st->Cleanup();
            }
        } win_guard{&state};

        {
            std::lock_guard<std::mutex> lock(g_queue_mutex);
            g_active_hwnd = hwnd;
        }

        // 3. Uygulama ikonu (`IDI_BOOST_LOGO = 101` + `boost_logo.ico` yedeği) ve Win11 DWM çerçevesi
        state.big_icon   = LoadBoostAppIcon(32, 32, state.owns_big_icon);
        state.small_icon = LoadBoostAppIcon(16, 16, state.owns_small_icon);
        if (state.big_icon != nullptr) {
            SendMessageW(hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(state.big_icon));
        }
        if (state.small_icon != nullptr) {
            SendMessageW(hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(state.small_icon));
        }
        (void)boost_win11_apply_window_chrome(hwnd, 1, 1, 1);

        // 4. WindowsBoost.dll çizim yüzeyi (D3D11 GPU + CPU fallback) ve ClearType font
        state.surface = boost_surface_create(hwnd, state.width, state.height, BOOST_BACKEND_AUTO);
        if (state.surface == nullptr) {
            return -6;
        }

        state.ui_font = CreateFontW(
            -15, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");

        // Pencere açılmadan önce sıraya alınmış animasyon/metin komutlarını çek
        state.DrainPendingQueues();
        state.last_tick_ms = boost_runtime_time_ms();

        ShowWindow(hwnd, self_test_mode != 0 ? SW_SHOWNOACTIVATE : SW_SHOW);
        UpdateWindow(hwnd);

        // 5. Self-test modu: 2 kare çiz -> ilk buton `press` tetikle -> 2 animasyon karesi çiz -> temiz kapat
        if (self_test_mode != 0) {
            HDC hdc = GetDC(hwnd);
            state.RenderFrame(hdc);
            state.StepAnimations(16.666);
            state.RenderFrame(hdc);

            // İlk butonun `press` olayını tetikle
            std::string first_btn;
            for (const LiveWidget& w : state.widgets) {
                if (w.kind == BOOST_WIDGET_BUTTON) {
                    first_btn = w.name;
                    break;
                }
            }
            if (first_btn.empty() && !state.widgets.empty()) {
                first_btn = state.widgets.front().name;
            }
            if (!first_btn.empty() && state.on_event != nullptr) {
                state.on_event(first_btn.c_str(), "press", state.user_ctx);
            }

            state.StepAnimations(60.0);
            state.RenderFrame(hdc);
            state.StepAnimations(250.0);
            state.RenderFrame(hdc);

            if (hdc != nullptr) {
                ReleaseDC(hwnd, hdc);
            }
            return 0;
        }

        // 6. Etkileşimli 60 FPS zamanlayıcı ve Win32 mesaj döngüsü
        SetTimer(hwnd, kAnimTimerId, kAnimTimerMs, nullptr);

        MSG msg{};
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }

        return 0;
    } catch (...) {
        return -99;
    }
}

void boost_hybrid_queue_anim(
    const char* widget_id,
    int32_t     prop_kind,
    int32_t     target_x,
    int32_t     target_y,
    uint32_t    target_rgb,
    int32_t     duration_ms) {
    if (widget_id == nullptr || widget_id[0] == '\0') {
        return;
    }
    try {
        BoostHybridAnimCmd cmd{};
        const size_t len = std::strlen(widget_id);
        const size_t copy_len = (len < sizeof(cmd.widget_id) - 1u) ? len : (sizeof(cmd.widget_id) - 1u);
        std::memcpy(cmd.widget_id, widget_id, copy_len);
        cmd.widget_id[copy_len] = '\0';
        cmd.prop_kind   = prop_kind;
        cmd.target_x    = target_x;
        cmd.target_y    = target_y;
        cmd.target_rgb  = target_rgb & 0x00FFFFFFu;
        cmd.duration_ms = duration_ms;

        HWND notify_hwnd = nullptr;
        {
            std::lock_guard<std::mutex> lock(g_queue_mutex);
            g_pending_anims.push_back(cmd);
            notify_hwnd = g_active_hwnd;
        }
        if (notify_hwnd != nullptr && IsWindow(notify_hwnd)) {
            InvalidateRect(notify_hwnd, nullptr, FALSE);
        }
    } catch (...) {
        // C-ABI sınırında istisna asla dışarı sızmaz.
    }
}

void boost_hybrid_set_widget_text(
    const char* widget_id,
    const char* text_utf8) {
    if (widget_id == nullptr || widget_id[0] == '\0') {
        return;
    }
    try {
        PendingTextCmd cmd;
        cmd.widget_id = widget_id;
        cmd.text_utf8 = (text_utf8 != nullptr) ? text_utf8 : "";

        HWND notify_hwnd = nullptr;
        {
            std::lock_guard<std::mutex> lock(g_queue_mutex);
            g_pending_texts.push_back(std::move(cmd));
            notify_hwnd = g_active_hwnd;
        }
        if (notify_hwnd != nullptr && IsWindow(notify_hwnd)) {
            InvalidateRect(notify_hwnd, nullptr, FALSE);
        }
    } catch (...) {
        // C-ABI sınırında istisna asla dışarı sızmaz.
    }
}

const char* boost_hybrid_version(void) {
    return kHybridVersionStr;
}

BOOST_EXTERN_C_END
