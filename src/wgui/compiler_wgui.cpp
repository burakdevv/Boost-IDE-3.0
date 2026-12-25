/**
 * @file    compiler_wgui.cpp
 * @module  Boost.WGui (compiler-wgui.dll)
 * @purpose .bst (uygulama mantığı) ve .bsd (görsel arayüz tasarımı) kaynak dosyalarını
 *          birleştirerek gerçek 60 FPS Win32 + WindowsBoost.dll + LowWindows11.dll +
 *          LowWindows10.dll + _frameworkboost.dll tabanlı bağımsız C++20 masaüstü GUI
 *          uygulama kaynak koduna derler.
 *          Bağımlılıklar: boost_wgui.h, boost_compiler.h, boost_designer.h, boost_utf.h.
 */
#include "boost_wgui.h"
#include "boost_compiler.h"
#include "boost_designer.h"
#include "boost_utf.h"

#include <cstdio>
#include <cstring>
#include <exception>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace {

/**
 * @brief  BoostDesignerHandle kaynağını kapsam çıkışında deterministik yok eden RAII sarmalayıcı.
 * @note   Sahiplik: Tekil sahiplik; kopyalama yasaktır. Erken dönüş/istisna sızıntısını önler.
 */
class ScopedDesignerDoc {
public:
    ScopedDesignerDoc() noexcept : m_handle(boost_designer_create()) {}
    ~ScopedDesignerDoc() noexcept {
        if (m_handle != nullptr) {
            boost_designer_destroy(m_handle);
            m_handle = nullptr;
        }
    }

    ScopedDesignerDoc(const ScopedDesignerDoc&) = delete;
    ScopedDesignerDoc& operator=(const ScopedDesignerDoc&) = delete;

    BoostDesignerHandle Get() const noexcept { return m_handle; }

private:
    BoostDesignerHandle m_handle;
};

/// @brief Hata mesajını çıkış tamponuna taşma olmadan ve null-sonlandırmalı yazar.
void WriteErrorSafe(char* err_buf, size_t err_cap, std::string_view msg) noexcept {
    if (err_buf == nullptr || err_cap == 0u) {
        return;
    }
    const size_t copy_len = (msg.size() < err_cap - 1u) ? msg.size() : (err_cap - 1u);
    if (copy_len > 0u) {
        std::memcpy(err_buf, msg.data(), copy_len);
    }
    err_buf[copy_len] = '\0';
}

/// @brief C++20 string değişmezi içine yazılacak özel karakterleri güvenli biçimde kaçar.
std::string EscapeCppLiteral(std::string_view text) {
    std::string out;
    out.reserve(text.size() + 8u);
    for (char ch : text) {
        switch (ch) {
            case '\\': out += "\\\\"; break;
            case '"':  out += "\\\""; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:   out.push_back(ch); break;
        }
    }
    return out;
}

/// @brief 24-bit 0xRRGGBB rengini C++20 sabit biçiminde (`0xRRGGBBu`) üretir.
std::string FormatRgbHex(uint32_t rgb) {
    char buf[16]{};
    std::snprintf(buf, sizeof(buf), "0x%06Xu", rgb & 0x00FFFFFFu);
    return std::string(buf);
}

/**
 * @brief  Verilen .bst kaynağını Compiler.dll üzerinden C++20 koduna çevirir; tampon
 *         yetersizse otomatik büyüterek tüm çıktıyı eksiksiz alır.
 */
bool CompileBstToCppDynamic(
    const char* bst_source,
    std::string& out_cpp,
    std::string& out_error
) {
    out_cpp.clear();
    out_error.clear();
    if (bst_source == nullptr || bst_source[0] == '\0') {
        return true;
    }

    size_t cap = 128u * 1024u;
    constexpr size_t kMaxCap = 16u * 1024u * 1024u;
    std::vector<char> err_buf(1024u, '\0');

    while (cap <= kMaxCap) {
        std::vector<char> out_buf(cap, '\0');
        const int32_t rc = boost_compile_to_cpp(
            bst_source,
            "bst",
            out_buf.data(),
            out_buf.size(),
            err_buf.data(),
            err_buf.size()
        );
        if (rc == BOOST_COMPILE_OK) {
            out_cpp.assign(out_buf.data());
            return true;
        }
        if (rc == BOOST_COMPILE_ERR_BUFFER_TOO_SMALL) {
            cap *= 2u;
            continue;
        }
        out_error = (err_buf[0] != '\0')
                        ? std::string(err_buf.data())
                        : "Compiler.dll .bst derlemesi başarısız oldu.";
        return false;
    }

    out_error = "Üretilen .bst C++20 kodu azami tampon sınırını (16 MB) aştı.";
    return false;
}

/**
 * @brief  Compiler.dll tarafından üretilen .bst C++20 kodundaki `int main()` giriş
 *         noktasını `static int __boost_user_main()` olarak yeniden adlandırır.
 * @return Dönüşüm uygulandıysa true (kullanıcı başlangıç mantığı mevcut).
 */
bool RewriteUserMainEntry(std::string& bst_cpp) {
    const std::string target = "\nint main()\n{";
    const size_t pos = bst_cpp.rfind(target);
    if (pos == std::string::npos) {
        return false;
    }
    bst_cpp.replace(pos, target.size(), "\nstatic int __boost_user_main()\n{");
    return true;
}

/**
 * @brief  .bsd ekran meta verisi, bileşen listesi ve derlenmiş .bst mantığını tek bir
 *         bağımsız 60 FPS Win32 + WindowsBoost.dll + LowWindows10/11.dll C++20 dosyasında birleştirir.
 */
std::string EmitWguiCppApplication(
    const std::string& screen_header,
    int32_t screen_w,
    int32_t screen_h,
    uint32_t theme_rgb,
    const std::vector<BoostDesignerWidget>& widgets,
    const std::string& bst_cpp,
    bool has_user_main
) {
    std::ostringstream os;

    os << "// =============================================================================\n";
    os << "// Boost WGUI Derleyicisi (compiler-wgui.dll) tarafından otomatik üretilmiştir.\n";
    os << "// Hedef: Windows 10/11 Native 60 FPS GUI (.bst + .bsd -> C++20 / Win32 / WindowsBoost)\n";
    os << "// =============================================================================\n";
    os << "#ifndef WIN32_LEAN_AND_MEAN\n";
    os << "  #define WIN32_LEAN_AND_MEAN\n";
    os << "#endif\n";
    os << "#ifndef NOMINMAX\n";
    os << "  #define NOMINMAX\n";
    os << "#endif\n";
    os << "#define BOOST_WGUI_RUNTIME 1\n\n";

    os << "#include <windows.h>\n";
    os << "#include <cmath>\n";
    os << "#include <cstddef>\n";
    os << "#include <cstdint>\n";
    os << "#include <cstring>\n";
    os << "#include <string>\n";
    os << "#include <vector>\n\n";

    os << "#include \"boost_framework.h\"\n";
    os << "#include \"boost_graphics.h\"\n";
    os << "#include \"boost_stdlib.h\"\n\n";

    // .bst kodu içindeki `animate` çağrılarının doğrudan bağlanacağı WGUI animasyon ön bildirimleri.
    os << "// 60 FPS Ease-Out Animasyon Motoru Köprü Ön Bildirimleri\n";
    os << "void boost_gui_animate_pos(const char* widget_name, int32_t target_x, int32_t target_y, int64_t duration_ms) noexcept;\n";
    os << "void boost_gui_animate_size(const char* widget_name, int32_t target_w, int32_t target_h, int64_t duration_ms) noexcept;\n";
    os << "void boost_gui_animate_fill(const char* widget_name, uint32_t target_rgb, int64_t duration_ms) noexcept;\n\n";

    // Derlenmiş .bst mantığı (globals, task'lar, on <btn>.press callback'leri ve __boost_user_main)
    if (!bst_cpp.empty()) {
        os << "// ==================== DERLENMİŞ .BST UYGULAMA MANTIĞI ====================\n";
        os << bst_cpp << "\n";
        os << "// =========================================================================\n\n";
    }

    // WGUI Çalışma Zamanı Çekirdeği
    os << "namespace boost_wgui_app {\n\n";

    os << "struct GuiWidget {\n";
    os << "    uint32_t id = 0u;\n";
    os << "    int32_t kind = 0; // 0:panel, 1:button, 2:label, 3:input, 4:box\n";
    os << "    std::string name;\n";
    os << "    std::string text;\n";
    os << "    int32_t x = 0;\n";
    os << "    int32_t y = 0;\n";
    os << "    int32_t w = 120;\n";
    os << "    int32_t h = 36;\n";
    os << "    uint32_t fill_rgb = 0x151A22u;\n";
    os << "    uint32_t text_rgb = 0xE5E7EBu;\n";
    os << "    int32_t radius = 8;\n";
    os << "    int32_t font_size = 14;\n";
    os << "    float hover_t = 0.0f;  // 180ms ease-out hover geçiş katsayısı (0..1)\n";
    os << "    float press_t = 0.0f;  // 120ms ease-out active/basım geçiş katsayısı (0..1)\n";
    os << "};\n\n";

    os << "enum class AnimKind : int32_t {\n";
    os << "    Pos = 0,\n";
    os << "    Size = 1,\n";
    os << "    Fill = 2\n";
    os << "};\n\n";

    os << "struct GuiAnimation {\n";
    os << "    std::string widget_name;\n";
    os << "    AnimKind kind = AnimKind::Pos;\n";
    os << "    int32_t start_x = 0;\n";
    os << "    int32_t start_y = 0;\n";
    os << "    int32_t target_x = 0;\n";
    os << "    int32_t target_y = 0;\n";
    os << "    uint32_t start_rgb = 0u;\n";
    os << "    uint32_t target_rgb = 0u;\n";
    os << "    int64_t start_ms = 0;\n";
    os << "    int64_t duration_ms = 200;\n";
    os << "};\n\n";

    os << "struct AppState {\n";
    os << "    HWND hwnd = nullptr;\n";
    os << "    BoostSurfaceHandle surface = nullptr;\n";
    os << "    int32_t client_w = " << screen_w << ";\n";
    os << "    int32_t client_h = " << screen_h << ";\n";
    os << "    uint32_t theme_rgb = " << FormatRgbHex(theme_rgb) << ";\n";
    os << "    std::vector<GuiWidget> widgets;\n";
    os << "    std::vector<GuiAnimation> animations;\n";
    os << "    uint32_t hovered_id = 0u;\n";
    os << "    uint32_t pressed_id = 0u;\n";
    os << "    uint32_t focused_id = 0u;\n";
    os << "    bool mouse_tracked = false;\n";
    os << "    bool mouse_left_down = false;\n";
    os << "    int32_t mouse_x = 0;\n";
    os << "    int32_t mouse_y = 0;\n";
    os << "    int32_t last_vk = 0;\n";
    os << "    int64_t last_tick_ms = 0;\n";
    os << "    uint32_t frames_rendered = 0u;\n";
    os << "};\n\n";

    os << "static AppState g_app{};\n\n";

    os << "static BoostColor RgbToBoostColor(uint32_t rgb, uint8_t alpha = 255u) noexcept {\n";
    os << "    return BoostColor{\n";
    os << "        static_cast<uint8_t>((rgb >> 16u) & 0xFFu),\n";
    os << "        static_cast<uint8_t>((rgb >> 8u) & 0xFFu),\n";
    os << "        static_cast<uint8_t>(rgb & 0xFFu),\n";
    os << "        alpha\n";
    os << "    };\n";
    os << "}\n\n";

    os << "static uint32_t AdjustRgb(uint32_t rgb, int32_t delta) noexcept {\n";
    os << "    auto clamp_ch = [](int32_t v) noexcept -> uint32_t {\n";
    os << "        if (v < 0) return 0u;\n";
    os << "        if (v > 255) return 255u;\n";
    os << "        return static_cast<uint32_t>(v);\n";
    os << "    };\n";
    os << "    const uint32_t r = clamp_ch(static_cast<int32_t>((rgb >> 16u) & 0xFFu) + delta);\n";
    os << "    const uint32_t g = clamp_ch(static_cast<int32_t>((rgb >> 8u) & 0xFFu) + delta);\n";
    os << "    const uint32_t b = clamp_ch(static_cast<int32_t>(rgb & 0xFFu) + delta);\n";
    os << "    return (r << 16u) | (g << 8u) | b;\n";
    os << "}\n\n";

    os << "static uint32_t BlendRgb(uint32_t a, uint32_t b, float t) noexcept {\n";
    os << "    if (t <= 0.0f) return a & 0x00FFFFFFu;\n";
    os << "    if (t >= 1.0f) return b & 0x00FFFFFFu;\n";
    os << "    const float ar = static_cast<float>((a >> 16u) & 0xFFu);\n";
    os << "    const float ag = static_cast<float>((a >> 8u) & 0xFFu);\n";
    os << "    const float ab = static_cast<float>(a & 0xFFu);\n";
    os << "    const float br = static_cast<float>((b >> 16u) & 0xFFu);\n";
    os << "    const float bg = static_cast<float>((b >> 8u) & 0xFFu);\n";
    os << "    const float bb = static_cast<float>(b & 0xFFu);\n";
    os << "    const uint32_t r = static_cast<uint32_t>(std::lround(ar + (br - ar) * t)) & 0xFFu;\n";
    os << "    const uint32_t g = static_cast<uint32_t>(std::lround(ag + (bg - ag) * t)) & 0xFFu;\n";
    os << "    const uint32_t bl = static_cast<uint32_t>(std::lround(ab + (bb - ab) * t)) & 0xFFu;\n";
    os << "    return (r << 16u) | (g << 8u) | bl;\n";
    os << "}\n\n";

    os << "static COLORREF RgbToColorRef(uint32_t rgb) noexcept {\n";
    os << "    return RGB((rgb >> 16u) & 0xFFu, (rgb >> 8u) & 0xFFu, rgb & 0xFFu);\n";
    os << "}\n\n";

    os << "static std::wstring Utf8ToWide(const std::string& utf8) {\n";
    os << "    if (utf8.empty()) return {};\n";
    os << "    const int needed = MultiByteToWideChar(CP_UTF8, 0u, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);\n";
    os << "    if (needed <= 0) return {};\n";
    os << "    std::wstring out(static_cast<size_t>(needed), L'\\0');\n";
    os << "    MultiByteToWideChar(CP_UTF8, 0u, utf8.data(), static_cast<int>(utf8.size()), out.data(), needed);\n";
    os << "    return out;\n";
    os << "}\n\n";

    os << "static std::string WideCharToUtf8(wchar_t ch) {\n";
    os << "    wchar_t src[2]{ch, L'\\0'};\n";
    os << "    const int needed = WideCharToMultiByte(CP_UTF8, 0u, src, 1, nullptr, 0, nullptr, nullptr);\n";
    os << "    if (needed <= 0) return {};\n";
    os << "    std::string out(static_cast<size_t>(needed), '\\0');\n";
    os << "    WideCharToMultiByte(CP_UTF8, 0u, src, 1, out.data(), needed, nullptr, nullptr);\n";
    os << "    return out;\n";
    os << "}\n\n";

    os << "static void PopUtf8Char(std::string& s) noexcept {\n";
    os << "    while (!s.empty()) {\n";
    os << "        const unsigned char last = static_cast<unsigned char>(s.back());\n";
    os << "        s.pop_back();\n";
    os << "        if ((last & 0xC0u) != 0x80u) break;\n";
    os << "    }\n";
    os << "}\n\n";

    os << "static GuiWidget* FindWidgetByName(const char* name) noexcept {\n";
    os << "    if (name == nullptr) return nullptr;\n";
    os << "    for (auto& w : g_app.widgets) {\n";
    os << "        if (w.name == name) return &w;\n";
    os << "    }\n";
    os << "    return nullptr;\n";
    os << "}\n\n";

    os << "static GuiWidget* FindWidgetById(uint32_t id) noexcept {\n";
    os << "    if (id == 0u) return nullptr;\n";
    os << "    for (auto& w : g_app.widgets) {\n";
    os << "        if (w.id == id) return &w;\n";
    os << "    }\n";
    os << "    return nullptr;\n";
    os << "}\n\n";

    os << "static GuiWidget* HitTestInteractive(int32_t px, int32_t py) noexcept {\n";
    os << "    for (size_t i = g_app.widgets.size(); i > 0u; --i) {\n";
    os << "        GuiWidget& w = g_app.widgets[i - 1u];\n";
    os << "        if (w.kind != 1 && w.kind != 3) continue; // button veya input\n";
    os << "        if (px >= w.x && px < (w.x + w.w) && py >= w.y && py < (w.y + w.h)) {\n";
    os << "            return &w;\n";
    os << "        }\n";
    os << "    }\n";
    os << "    return nullptr;\n";
    os << "}\n\n";

    // _frameworkboost.dll UI metin tablosundan hem label hem button hem input dahil tüm
    // bileşenlerin metinlerini canlı okur; en az bir metin değiştiyse true döndürür.
    os << "static bool SyncWidgetTextsFromRuntime() noexcept {\n";
    os << "    bool changed = false;\n";
    os << "    char buf[1024]{};\n";
    os << "    for (auto& w : g_app.widgets) {\n";
    os << "        if (boost_runtime_get_ui_text(w.name.c_str(), buf, sizeof(buf)) == 0) {\n";
    os << "            if (w.text != buf) {\n";
    os << "                w.text.assign(buf);\n";
    os << "                changed = true;\n";
    os << "            }\n";
    os << "        }\n";
    os << "    }\n";
    os << "    return changed;\n";
    os << "}\n\n";

    // Buton hover (180ms ease-out) ve active/press (120ms ease-out) pürüzsüz geçiş motoru.
    os << "static bool StepWidgetTransitions(float dt_sec) noexcept {\n";
    os << "    bool any_changed = false;\n";
    os << "    const float hover_step = (dt_sec > 0.0f) ? (dt_sec / 0.18f) : 0.1f;\n";
    os << "    const float press_step = (dt_sec > 0.0f) ? (dt_sec / 0.12f) : 0.15f;\n";
    os << "    for (auto& w : g_app.widgets) {\n";
    os << "        if (w.kind != 1) continue;\n";
    os << "        const float target_hover = (g_app.hovered_id == w.id) ? 1.0f : 0.0f;\n";
    os << "        const float target_press = (g_app.pressed_id == w.id) ? 1.0f : 0.0f;\n";
    os << "        if (std::fabs(w.hover_t - target_hover) > 0.001f) {\n";
    os << "            if (w.hover_t < target_hover) {\n";
    os << "                w.hover_t = (w.hover_t + hover_step < target_hover) ? (w.hover_t + hover_step) : target_hover;\n";
    os << "            } else {\n";
    os << "                w.hover_t = (w.hover_t - hover_step > target_hover) ? (w.hover_t - hover_step) : target_hover;\n";
    os << "            }\n";
    os << "            any_changed = true;\n";
    os << "        }\n";
    os << "        if (std::fabs(w.press_t - target_press) > 0.001f) {\n";
    os << "            if (w.press_t < target_press) {\n";
    os << "                w.press_t = (w.press_t + press_step < target_press) ? (w.press_t + press_step) : target_press;\n";
    os << "            } else {\n";
    os << "                w.press_t = (w.press_t - press_step > target_press) ? (w.press_t - press_step) : target_press;\n";
    os << "            }\n";
    os << "            any_changed = true;\n";
    os << "        }\n";
    os << "    }\n";
    os << "    return any_changed;\n";
    os << "}\n\n";

    // Kübik ease-out (1 - (1 - t)^3) ile 60 FPS pürüzsüz konum, boyut ve renk interpolasyonu.
    os << "static bool StepAnimations(int64_t now_ms) noexcept {\n";
    os << "    if (g_app.animations.empty()) return false;\n";
    os << "    bool any_updated = false;\n";
    os << "    size_t write_idx = 0u;\n";
    os << "    for (size_t i = 0u; i < g_app.animations.size(); ++i) {\n";
    os << "        GuiAnimation& anim = g_app.animations[i];\n";
    os << "        const double dur = (anim.duration_ms > 0) ? static_cast<double>(anim.duration_ms) : 1.0;\n";
    os << "        double t = static_cast<double>(now_ms - anim.start_ms) / dur;\n";
    os << "        if (t < 0.0) t = 0.0;\n";
    os << "        if (t > 1.0) t = 1.0;\n";
    os << "        const double inv = 1.0 - t;\n";
    os << "        const double eased = 1.0 - (inv * inv * inv);\n";
    os << "        GuiWidget* w = FindWidgetByName(anim.widget_name.c_str());\n";
    os << "        if (w != nullptr) {\n";
    os << "            if (anim.kind == AnimKind::Pos) {\n";
    os << "                w->x = static_cast<int32_t>(std::lround(static_cast<double>(anim.start_x) + (static_cast<double>(anim.target_x - anim.start_x) * eased)));\n";
    os << "                w->y = static_cast<int32_t>(std::lround(static_cast<double>(anim.start_y) + (static_cast<double>(anim.target_y - anim.start_y) * eased)));\n";
    os << "            } else if (anim.kind == AnimKind::Size) {\n";
    os << "                w->w = static_cast<int32_t>(std::lround(static_cast<double>(anim.start_x) + (static_cast<double>(anim.target_x - anim.start_x) * eased)));\n";
    os << "                w->h = static_cast<int32_t>(std::lround(static_cast<double>(anim.start_y) + (static_cast<double>(anim.target_y - anim.start_y) * eased)));\n";
    os << "            } else if (anim.kind == AnimKind::Fill) {\n";
    os << "                const double sr = static_cast<double>((anim.start_rgb >> 16u) & 0xFFu);\n";
    os << "                const double sg = static_cast<double>((anim.start_rgb >> 8u) & 0xFFu);\n";
    os << "                const double sb = static_cast<double>(anim.start_rgb & 0xFFu);\n";
    os << "                const double er = static_cast<double>((anim.target_rgb >> 16u) & 0xFFu);\n";
    os << "                const double eg = static_cast<double>((anim.target_rgb >> 8u) & 0xFFu);\n";
    os << "                const double eb = static_cast<double>(anim.target_rgb & 0xFFu);\n";
    os << "                const uint32_t r = static_cast<uint32_t>(std::lround(sr + (er - sr) * eased)) & 0xFFu;\n";
    os << "                const uint32_t g = static_cast<uint32_t>(std::lround(sg + (eg - sg) * eased)) & 0xFFu;\n";
    os << "                const uint32_t b = static_cast<uint32_t>(std::lround(sb + (eb - sb) * eased)) & 0xFFu;\n";
    os << "                w->fill_rgb = (r << 16u) | (g << 8u) | b;\n";
    os << "            }\n";
    os << "            any_updated = true;\n";
    os << "        }\n";
    os << "        if (t < 1.0) {\n";
    os << "            if (write_idx != i) {\n";
    os << "                g_app.animations[write_idx] = std::move(anim);\n";
    os << "            }\n";
    os << "            ++write_idx;\n";
    os << "        }\n";
    os << "    }\n";
    os << "    g_app.animations.resize(write_idx);\n";
    os << "    return any_updated;\n";
    os << "}\n\n";

    os << "static void FireButtonPress(const GuiWidget& btn) noexcept {\n";
    os << "    const int32_t fired = boost_runtime_trigger_event(btn.name.c_str(), \"press\");\n";
    os << "    if (fired <= 0) {\n";
    os << "        boost_runtime_trigger_event(btn.name.c_str(), \"click\");\n";
    os << "    }\n";
    os << "    (void)SyncWidgetTextsFromRuntime();\n";
    os << "    if (g_app.hwnd != nullptr) {\n";
    os << "        InvalidateRect(g_app.hwnd, nullptr, FALSE);\n";
    os << "    }\n";
    os << "}\n\n";

    // Gerçek klavye olaylarını (WM_KEYDOWN / WM_KEYUP) hem boost_input_poll hem .bst on_key
    // olay dinleyicilerine aktarır ve canlı UI metin güncellemelerini tetikler.
    os << "static void FireKeyEvent(int32_t vk, bool is_down) noexcept {\n";
    os << "    boost_input_poll();\n";
    os << "    g_app.last_vk = vk;\n";
    os << "    char key_buf[64]{};\n";
    os << "    const size_t klen = boost_key_name(vk, key_buf, sizeof(key_buf));\n";
    os << "    if (klen > 0u) {\n";
    os << "        boost_runtime_set_ui_text(\"__last_key\", key_buf);\n";
    os << "    }\n";
    os << "    if (is_down) {\n";
    os << "        (void)boost_runtime_trigger_event(\"app\", \"on_key\");\n";
    os << "        (void)boost_runtime_trigger_event(\"keyboard\", \"keydown\");\n";
    os << "        (void)boost_runtime_trigger_event(\"window\", \"key\");\n";
    os << "        if (klen > 0u) {\n";
    os << "            (void)boost_runtime_trigger_event(\"key\", key_buf);\n";
    os << "        }\n";
    os << "    } else {\n";
    os << "        (void)boost_runtime_trigger_event(\"app\", \"on_key_up\");\n";
    os << "        (void)boost_runtime_trigger_event(\"keyboard\", \"keyup\");\n";
    os << "    }\n";
    os << "    if (SyncWidgetTextsFromRuntime() && g_app.hwnd != nullptr) {\n";
    os << "        InvalidateRect(g_app.hwnd, nullptr, FALSE);\n";
    os << "    }\n";
    os << "}\n\n";

    // Çift tamponlu (flicker-free) anti-aliased WindowsBoost.dll + GDI ClearType DrawTextW çizim hattı
    os << "static void PaintScene(HDC target_dc) noexcept {\n";
    os << "    if (g_app.surface == nullptr || g_app.client_w <= 0 || g_app.client_h <= 0) return;\n";
    os << "    (void)SyncWidgetTextsFromRuntime();\n\n";
    os << "    // 1. WindowsBoost.dll yüzeyi üzerinde katmanlı modern developer-tool yüzeyleri çizilir.\n";
    os << "    boost_surface_clear(g_app.surface, RgbToBoostColor(g_app.theme_rgb));\n";
    os << "    for (const auto& w : g_app.widgets) {\n";
    os << "        const BoostRect rc{w.x, w.y, w.w, w.h};\n";
    os << "        if (w.kind == 0 || w.kind == 4) { // panel / kart / box\n";
    os << "            const uint32_t fill = (w.fill_rgb != 0u) ? w.fill_rgb : 0x151A22u;\n";
    os << "            const int32_t rad = (w.radius > 0) ? w.radius : 8;\n";
    os << "            boost_surface_fill_round_rect(g_app.surface, rc, rad, RgbToBoostColor(fill));\n";
    os << "            boost_surface_draw_rect_outline(g_app.surface, rc, 1, RgbToBoostColor(0x242B38u));\n";
    os << "            // Üst kenarda 1px ince yüzey ayrımı (neon/glow olmadan katman derinliği)\n";
    os << "            if (w.w > rad * 2 + 4) {\n";
    os << "                boost_surface_draw_line(g_app.surface, w.x + rad, w.y + 1, w.x + w.w - rad - 1, w.y + 1, RgbToBoostColor(AdjustRgb(fill, 10), 160u));\n";
    os << "            }\n";
    os << "        } else if (w.kind == 1) { // button (180ms ease-out hover / 120ms active geçişli)\n";
    os << "            const uint32_t base_fill = (w.fill_rgb != 0u) ? w.fill_rgb : 0x2563EBu;\n";
    os << "            const uint32_t hover_fill = AdjustRgb(base_fill, 18);\n";
    os << "            const uint32_t press_fill = AdjustRgb(base_fill, -22);\n";
    os << "            const float inv_h = 1.0f - w.hover_t;\n";
    os << "            const float eased_h = 1.0f - (inv_h * inv_h * inv_h);\n";
    os << "            uint32_t fill = BlendRgb(base_fill, hover_fill, eased_h);\n";
    os << "            fill = BlendRgb(fill, press_fill, w.press_t);\n";
    os << "            const uint32_t base_border = AdjustRgb(base_fill, 24);\n";
    os << "            const uint32_t hover_border = AdjustRgb(base_fill, 42);\n";
    os << "            uint32_t border = BlendRgb(base_border, hover_border, eased_h);\n";
    os << "            if (w.press_t > 0.5f) border = AdjustRgb(press_fill, 14);\n";
    os << "            const int32_t rad = (w.radius > 0) ? w.radius : 6;\n";
    os << "            boost_surface_fill_round_rect(g_app.surface, rc, rad, RgbToBoostColor(fill));\n";
    os << "            boost_surface_draw_rect_outline(g_app.surface, rc, 1, RgbToBoostColor(border));\n";
    os << "            if (w.w > rad * 2 + 4 && w.press_t < 0.5f) {\n";
    os << "                boost_surface_draw_line(g_app.surface, w.x + rad, w.y + 1, w.x + w.w - rad - 1, w.y + 1, RgbToBoostColor(AdjustRgb(fill, 26), 140u));\n";
    os << "            }\n";
    os << "        } else if (w.kind == 3) { // input (default / focus-visible)\n";
    os << "            const uint32_t fill = (w.fill_rgb != 0u) ? w.fill_rgb : 0x0B0E14u;\n";
    os << "            const bool is_focused = (g_app.focused_id == w.id);\n";
    os << "            const uint32_t border = is_focused ? 0x3B82F6u : 0x2A3241u;\n";
    os << "            const int32_t rad = (w.radius > 0) ? w.radius : 6;\n";
    os << "            boost_surface_fill_round_rect(g_app.surface, rc, rad, RgbToBoostColor(fill));\n";
    os << "            boost_surface_draw_rect_outline(g_app.surface, rc, is_focused ? 2 : 1, RgbToBoostColor(border));\n";
    os << "        } else if (w.kind == 2 && w.fill_rgb != 0u) { // arka plan dolgulu label\n";
    os << "            boost_surface_fill_round_rect(g_app.surface, rc, w.radius, RgbToBoostColor(w.fill_rgb));\n";
    os << "        }\n";
    os << "    }\n\n";

    os << "    // 2. Titreşimsiz (flicker-free) sunum için bellek DC üzerinde yüzey + ClearType metin birleştirilir.\n";
    os << "    HDC mem_dc = CreateCompatibleDC(target_dc);\n";
    os << "    HBITMAP mem_bmp = CreateCompatibleBitmap(target_dc, g_app.client_w, g_app.client_h);\n";
    os << "    HGDIOBJ old_bmp = (mem_dc != nullptr && mem_bmp != nullptr) ? SelectObject(mem_dc, mem_bmp) : nullptr;\n";
    os << "    HDC draw_dc = (mem_dc != nullptr && mem_bmp != nullptr) ? mem_dc : target_dc;\n\n";

    os << "    boost_surface_present(g_app.surface, draw_dc);\n\n";

    os << "    SetBkMode(draw_dc, TRANSPARENT);\n";
    os << "    for (const auto& w : g_app.widgets) {\n";
    os << "        if (w.text.empty()) continue;\n";
    os << "        const std::wstring wtext = Utf8ToWide(w.text);\n";
    os << "        if (wtext.empty()) continue;\n";
    os << "        const int32_t fsize = (w.font_size >= 10 && w.font_size <= 72) ? w.font_size : 14;\n";
    os << "        const int weight = (w.kind == 1) ? FW_SEMIBOLD : FW_NORMAL;\n";
    os << "        HFONT font = CreateFontW(-fsize, 0, 0, 0, weight, FALSE, FALSE, FALSE,\n";
    os << "                                 DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,\n";
    os << "                                 CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L\"Segoe UI\");\n";
    os << "        HGDIOBJ old_font = (font != nullptr) ? SelectObject(draw_dc, font) : nullptr;\n";
    os << "        const uint32_t tc = (w.text_rgb != 0u) ? w.text_rgb : 0xE5E7EBu;\n";
    os << "        SetTextColor(draw_dc, RgbToColorRef(tc));\n";
    os << "        RECT tr{};\n";
    os << "        tr.left = w.x + ((w.kind == 3 || w.kind == 0 || w.kind == 4) ? 12 : 4);\n";
    os << "        tr.top = w.y + ((w.kind == 1 && g_app.pressed_id == w.id) ? 1 : 0);\n";
    os << "        tr.right = w.x + w.w - ((w.kind == 3 || w.kind == 0 || w.kind == 4) ? 12 : 4);\n";
    os << "        tr.bottom = w.y + w.h;\n";
    os << "        UINT fmt = DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS;\n";
    os << "        if (w.kind == 1) {\n";
    os << "            fmt |= DT_CENTER;\n";
    os << "        } else {\n";
    os << "            fmt |= DT_LEFT;\n";
    os << "        }\n";
    os << "        DrawTextW(draw_dc, wtext.c_str(), static_cast<int>(wtext.size()), &tr, fmt);\n";
    os << "        if (old_font != nullptr) SelectObject(draw_dc, old_font);\n";
    os << "        if (font != nullptr) DeleteObject(font);\n";
    os << "    }\n\n";

    os << "    if (mem_dc != nullptr && mem_bmp != nullptr) {\n";
    os << "        BitBlt(target_dc, 0, 0, g_app.client_w, g_app.client_h, mem_dc, 0, 0, SRCCOPY);\n";
    os << "        SelectObject(mem_dc, old_bmp);\n";
    os << "        DeleteObject(mem_bmp);\n";
    os << "        DeleteDC(mem_dc);\n";
    os << "    }\n";
    os << "    ++g_app.frames_rendered;\n";
    os << "}\n\n";

    os << "static LRESULT CALLBACK WguiWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {\n";
    os << "    switch (msg) {\n";
    os << "        case WM_ERASEBKGND:\n";
    os << "            return 1;\n";
    os << "        case WM_SIZE: {\n";
    os << "            const int32_t nw = static_cast<int32_t>(LOWORD(lp));\n";
    os << "            const int32_t nh = static_cast<int32_t>(HIWORD(lp));\n";
    os << "            if (nw > 0 && nh > 0) {\n";
    os << "                g_app.client_w = nw;\n";
    os << "                g_app.client_h = nh;\n";
    os << "                if (g_app.surface != nullptr) {\n";
    os << "                    boost_surface_resize(g_app.surface, nw, nh);\n";
    os << "                }\n";
    os << "                InvalidateRect(hwnd, nullptr, FALSE);\n";
    os << "            }\n";
    os << "            return 0;\n";
    os << "        }\n";
    os << "        case WM_TIMER:\n";
    os << "            if (wp == 1u) {\n";
    os << "                const int64_t now_ms = boost_runtime_time_ms();\n";
    os << "                const float dt_sec = (g_app.last_tick_ms > 0)\n";
    os << "                    ? static_cast<float>(now_ms - g_app.last_tick_ms) * 0.001f\n";
    os << "                    : 0.016f;\n";
    os << "                g_app.last_tick_ms = now_ms;\n";
    os << "                boost_input_poll();\n";
    os << "                (void)boost_runtime_trigger_event(\"app\", \"tick\");\n";
    os << "                bool need_paint = StepAnimations(now_ms);\n";
    os << "                if (StepWidgetTransitions(dt_sec)) need_paint = true;\n";
    os << "                if (SyncWidgetTextsFromRuntime()) need_paint = true;\n";
    os << "                if (need_paint) {\n";
    os << "                    InvalidateRect(hwnd, nullptr, FALSE);\n";
    os << "                }\n";
    os << "            }\n";
    os << "            return 0;\n";
    os << "        case WM_KEYDOWN: {\n";
    os << "            const int32_t vk = static_cast<int32_t>(wp);\n";
    os << "            if (g_app.focused_id != 0u) {\n";
    os << "                GuiWidget* fw = FindWidgetById(g_app.focused_id);\n";
    os << "                if (fw != nullptr && fw->kind == 3) {\n";
    os << "                    if (vk == VK_BACK && !fw->text.empty()) {\n";
    os << "                        PopUtf8Char(fw->text);\n";
    os << "                        boost_runtime_set_ui_text(fw->name.c_str(), fw->text.c_str());\n";
    os << "                        (void)boost_runtime_trigger_event(fw->name.c_str(), \"change\");\n";
    os << "                        InvalidateRect(hwnd, nullptr, FALSE);\n";
    os << "                    } else if (vk == VK_RETURN) {\n";
    os << "                        (void)boost_runtime_trigger_event(fw->name.c_str(), \"submit\");\n";
    os << "                        InvalidateRect(hwnd, nullptr, FALSE);\n";
    os << "                    }\n";
    os << "                }\n";
    os << "            }\n";
    os << "            FireKeyEvent(vk, true);\n";
    os << "            return 0;\n";
    os << "        }\n";
    os << "        case WM_KEYUP:\n";
    os << "            FireKeyEvent(static_cast<int32_t>(wp), false);\n";
    os << "            return 0;\n";
    os << "        case WM_CHAR: {\n";
    os << "            if (g_app.focused_id != 0u && wp >= 32u && wp != 127u) {\n";
    os << "                GuiWidget* fw = FindWidgetById(g_app.focused_id);\n";
    os << "                if (fw != nullptr && fw->kind == 3) {\n";
    os << "                    fw->text += WideCharToUtf8(static_cast<wchar_t>(wp));\n";
    os << "                    boost_runtime_set_ui_text(fw->name.c_str(), fw->text.c_str());\n";
    os << "                    (void)boost_runtime_trigger_event(fw->name.c_str(), \"change\");\n";
    os << "                    InvalidateRect(hwnd, nullptr, FALSE);\n";
    os << "                }\n";
    os << "            }\n";
    os << "            return 0;\n";
    os << "        }\n";
    os << "        case WM_MOUSEMOVE: {\n";
    os << "            if (!g_app.mouse_tracked) {\n";
    os << "                TRACKMOUSEEVENT tme{};\n";
    os << "                tme.cbSize = sizeof(tme);\n";
    os << "                tme.dwFlags = TME_LEAVE;\n";
    os << "                tme.hwndTrack = hwnd;\n";
    os << "                TrackMouseEvent(&tme);\n";
    os << "                g_app.mouse_tracked = true;\n";
    os << "            }\n";
    os << "            const int32_t mx = static_cast<int32_t>(static_cast<int16_t>(LOWORD(lp)));\n";
    os << "            const int32_t my = static_cast<int32_t>(static_cast<int16_t>(HIWORD(lp)));\n";
    os << "            g_app.mouse_x = mx;\n";
    os << "            g_app.mouse_y = my;\n";
    os << "            boost_input_poll();\n";
    os << "            const GuiWidget* hit = HitTestInteractive(mx, my);\n";
    os << "            if (hit != nullptr && hit->kind == 1) {\n";
    os << "                SetCursor(LoadCursorW(nullptr, MAKEINTRESOURCEW(32649))); // IDC_HAND\n";
    os << "            } else if (hit != nullptr && hit->kind == 3) {\n";
    os << "                SetCursor(LoadCursorW(nullptr, MAKEINTRESOURCEW(32513))); // IDC_IBEAM\n";
    os << "            } else {\n";
    os << "                SetCursor(LoadCursorW(nullptr, MAKEINTRESOURCEW(32512))); // IDC_ARROW\n";
    os << "            }\n";
    os << "            const uint32_t new_hover = (hit != nullptr && hit->kind == 1) ? hit->id : 0u;\n";
    os << "            bool need_paint = false;\n";
    os << "            if (new_hover != g_app.hovered_id) {\n";
    os << "                g_app.hovered_id = new_hover;\n";
    os << "                need_paint = true;\n";
    os << "            }\n";
    os << "            (void)boost_runtime_trigger_event(\"mouse\", \"move\");\n";
    os << "            if (SyncWidgetTextsFromRuntime()) need_paint = true;\n";
    os << "            if (need_paint) {\n";
    os << "                InvalidateRect(hwnd, nullptr, FALSE);\n";
    os << "            }\n";
    os << "            return 0;\n";
    os << "        }\n";
    os << "        case WM_MOUSELEAVE:\n";
    os << "            g_app.mouse_tracked = false;\n";
    os << "            if (g_app.hovered_id != 0u) {\n";
    os << "                g_app.hovered_id = 0u;\n";
    os << "                InvalidateRect(hwnd, nullptr, FALSE);\n";
    os << "            }\n";
    os << "            return 0;\n";
    os << "        case WM_LBUTTONDOWN: {\n";
    os << "            const int32_t mx = static_cast<int32_t>(static_cast<int16_t>(LOWORD(lp)));\n";
    os << "            const int32_t my = static_cast<int32_t>(static_cast<int16_t>(HIWORD(lp)));\n";
    os << "            g_app.mouse_x = mx;\n";
    os << "            g_app.mouse_y = my;\n";
    os << "            g_app.mouse_left_down = true;\n";
    os << "            boost_input_poll();\n";
    os << "            const GuiWidget* hit = HitTestInteractive(mx, my);\n";
    os << "            if (hit != nullptr) {\n";
    os << "                g_app.focused_id = hit->id;\n";
    os << "                if (hit->kind == 1) {\n";
    os << "                    g_app.pressed_id = hit->id;\n";
    os << "                    SetCapture(hwnd);\n";
    os << "                }\n";
    os << "                InvalidateRect(hwnd, nullptr, FALSE);\n";
    os << "            } else if (g_app.focused_id != 0u) {\n";
    os << "                g_app.focused_id = 0u;\n";
    os << "                InvalidateRect(hwnd, nullptr, FALSE);\n";
    os << "            }\n";
    os << "            (void)boost_runtime_trigger_event(\"mouse\", \"down\");\n";
    os << "            if (SyncWidgetTextsFromRuntime()) {\n";
    os << "                InvalidateRect(hwnd, nullptr, FALSE);\n";
    os << "            }\n";
    os << "            return 0;\n";
    os << "        }\n";
    os << "        case WM_LBUTTONUP: {\n";
    os << "            const int32_t mx = static_cast<int32_t>(static_cast<int16_t>(LOWORD(lp)));\n";
    os << "            const int32_t my = static_cast<int32_t>(static_cast<int16_t>(HIWORD(lp)));\n";
    os << "            g_app.mouse_x = mx;\n";
    os << "            g_app.mouse_y = my;\n";
    os << "            g_app.mouse_left_down = false;\n";
    os << "            boost_input_poll();\n";
    os << "            const uint32_t prev_pressed = g_app.pressed_id;\n";
    os << "            if (prev_pressed != 0u) {\n";
    os << "                g_app.pressed_id = 0u;\n";
    os << "                ReleaseCapture();\n";
    os << "                const GuiWidget* hit = HitTestInteractive(mx, my);\n";
    os << "                if (hit != nullptr && hit->kind == 1 && hit->id == prev_pressed) {\n";
    os << "                    FireButtonPress(*hit);\n";
    os << "                } else {\n";
    os << "                    InvalidateRect(hwnd, nullptr, FALSE);\n";
    os << "                }\n";
    os << "            }\n";
    os << "            (void)boost_runtime_trigger_event(\"mouse\", \"up\");\n";
    os << "            if (SyncWidgetTextsFromRuntime()) {\n";
    os << "                InvalidateRect(hwnd, nullptr, FALSE);\n";
    os << "            }\n";
    os << "            return 0;\n";
    os << "        }\n";
    os << "        case WM_PAINT: {\n";
    os << "            PAINTSTRUCT ps{};\n";
    os << "            HDC hdc = BeginPaint(hwnd, &ps);\n";
    os << "            if (hdc != nullptr) {\n";
    os << "                PaintScene(hdc);\n";
    os << "            }\n";
    os << "            EndPaint(hwnd, &ps);\n";
    os << "            return 0;\n";
    os << "        }\n";
    os << "        case WM_CLOSE:\n";
    os << "            DestroyWindow(hwnd);\n";
    os << "            return 0;\n";
    os << "        case WM_DESTROY:\n";
    os << "            KillTimer(hwnd, 1u);\n";
    os << "            PostQuitMessage(0);\n";
    os << "            return 0;\n";
    os << "        default:\n";
    os << "            return DefWindowProcW(hwnd, msg, wp, lp);\n";
    os << "    }\n";
    os << "}\n\n";

    // .bsd bileşenlerinin başlangıç listesini dolduran kurulum fonksiyonu
    os << "static void InitWidgetsFromBsd() {\n";
    os << "    g_app.widgets.clear();\n";
    os << "    g_app.widgets.reserve(" << widgets.size() << "u);\n";
    for (const auto& w : widgets) {
        os << "    g_app.widgets.push_back(GuiWidget{"
           << w.id << "u, "
           << w.kind << ", "
           << "\"" << EscapeCppLiteral(w.name) << "\", "
           << "\"" << EscapeCppLiteral(w.text) << "\", "
           << w.x << ", " << w.y << ", " << w.w << ", " << w.h << ", "
           << FormatRgbHex(w.fill_rgb) << ", "
           << FormatRgbHex(w.text_rgb) << ", "
           << w.radius << ", " << w.font_size << ", 0.0f, 0.0f});\n";
    }
    os << "    for (const auto& w : g_app.widgets) {\n";
    os << "        boost_runtime_set_ui_text(w.name.c_str(), w.text.c_str());\n";
    os << "    }\n";
    os << "}\n\n";

    os << "} // namespace boost_wgui_app\n\n";

    // 60 FPS animasyon kuyruğu fonksiyon tanımları
    os << "void boost_gui_animate_pos(const char* widget_name, int32_t target_x, int32_t target_y, int64_t duration_ms) noexcept {\n";
    os << "    auto* w = boost_wgui_app::FindWidgetByName(widget_name);\n";
    os << "    if (w == nullptr) return;\n";
    os << "    boost_wgui_app::GuiAnimation anim{};\n";
    os << "    anim.widget_name = widget_name;\n";
    os << "    anim.kind = boost_wgui_app::AnimKind::Pos;\n";
    os << "    anim.start_x = w->x;\n";
    os << "    anim.start_y = w->y;\n";
    os << "    anim.target_x = target_x;\n";
    os << "    anim.target_y = target_y;\n";
    os << "    anim.start_ms = boost_runtime_time_ms();\n";
    os << "    anim.duration_ms = (duration_ms > 0) ? duration_ms : 1;\n";
    os << "    boost_wgui_app::g_app.animations.push_back(std::move(anim));\n";
    os << "}\n\n";

    os << "void boost_gui_animate_size(const char* widget_name, int32_t target_w, int32_t target_h, int64_t duration_ms) noexcept {\n";
    os << "    auto* w = boost_wgui_app::FindWidgetByName(widget_name);\n";
    os << "    if (w == nullptr) return;\n";
    os << "    boost_wgui_app::GuiAnimation anim{};\n";
    os << "    anim.widget_name = widget_name;\n";
    os << "    anim.kind = boost_wgui_app::AnimKind::Size;\n";
    os << "    anim.start_x = w->w;\n";
    os << "    anim.start_y = w->h;\n";
    os << "    anim.target_x = target_w;\n";
    os << "    anim.target_y = target_h;\n";
    os << "    anim.start_ms = boost_runtime_time_ms();\n";
    os << "    anim.duration_ms = (duration_ms > 0) ? duration_ms : 1;\n";
    os << "    boost_wgui_app::g_app.animations.push_back(std::move(anim));\n";
    os << "}\n\n";

    os << "void boost_gui_animate_fill(const char* widget_name, uint32_t target_rgb, int64_t duration_ms) noexcept {\n";
    os << "    auto* w = boost_wgui_app::FindWidgetByName(widget_name);\n";
    os << "    if (w == nullptr) return;\n";
    os << "    boost_wgui_app::GuiAnimation anim{};\n";
    os << "    anim.widget_name = widget_name;\n";
    os << "    anim.kind = boost_wgui_app::AnimKind::Fill;\n";
    os << "    anim.start_rgb = w->fill_rgb;\n";
    os << "    anim.target_rgb = target_rgb & 0x00FFFFFFu;\n";
    os << "    anim.start_ms = boost_runtime_time_ms();\n";
    os << "    anim.duration_ms = (duration_ms > 0) ? duration_ms : 1;\n";
    os << "    boost_wgui_app::g_app.animations.push_back(std::move(anim));\n";
    os << "}\n\n";

    // Ana giriş noktası (`--self-test` ve normal etkileşimli pencere modu)
    os << "int main(int argc, char** argv)\n{\n";
    os << "    boost_runtime_init_utf8();\n";
    os << "    boost_win10_enable_dpi_awareness();\n\n";

    os << "    bool self_test = false;\n";
    os << "    for (int i = 1; i < argc; ++i) {\n";
    os << "        if (argv[i] != nullptr && std::strcmp(argv[i], \"--self-test\") == 0) {\n";
    os << "            self_test = true;\n";
    os << "        }\n";
    os << "    }\n\n";

    os << "    boost_wgui_app::InitWidgetsFromBsd();\n";
    if (has_user_main) {
        os << "    (void)__boost_user_main();\n";
        os << "    boost_wgui_app::SyncWidgetTextsFromRuntime();\n";
    }
    os << "\n";

    os << "    HINSTANCE hinst = GetModuleHandleW(nullptr);\n";
    os << "    // Resmi Boost uygulama ve görev çubuğu ikonu (resources/boost_logo.ico -> IDI_BOOST_LOGO = 101)\n";
    os << "    HICON hicon_big = static_cast<HICON>(LoadImageW(\n";
    os << "        hinst, MAKEINTRESOURCEW(101), IMAGE_ICON,\n";
    os << "        GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR | LR_SHARED));\n";
    os << "    if (hicon_big == nullptr) {\n";
    os << "        hicon_big = LoadIconW(hinst, MAKEINTRESOURCEW(101));\n";
    os << "    }\n";
    os << "    HICON hicon_small = static_cast<HICON>(LoadImageW(\n";
    os << "        hinst, MAKEINTRESOURCEW(101), IMAGE_ICON,\n";
    os << "        GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR | LR_SHARED));\n";
    os << "    if (hicon_small == nullptr) {\n";
    os << "        hicon_small = hicon_big;\n";
    os << "    }\n\n";
    os << "    const wchar_t* kClassName = L\"BoostWguiAppWindowClass\";\n";
    os << "    WNDCLASSEXW wc{};\n";
    os << "    wc.cbSize = sizeof(wc);\n";
    os << "    wc.style = CS_HREDRAW | CS_VREDRAW;\n";
    os << "    wc.lpfnWndProc = &boost_wgui_app::WguiWndProc;\n";
    os << "    wc.hInstance = hinst;\n";
    os << "    wc.hIcon = hicon_big;\n";
    os << "    wc.hIconSm = hicon_small;\n";
    os << "    wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));\n";
    os << "    wc.lpszClassName = kClassName;\n";
    os << "    RegisterClassExW(&wc);\n\n";

    os << "    RECT win_rc{0, 0, boost_wgui_app::g_app.client_w, boost_wgui_app::g_app.client_h};\n";
    os << "    AdjustWindowRectEx(&win_rc, WS_OVERLAPPEDWINDOW, FALSE, 0u);\n";
    os << "    const std::wstring title_w = boost_wgui_app::Utf8ToWide(\"" << EscapeCppLiteral(screen_header) << "\");\n";
    os << "    HWND hwnd = CreateWindowExW(\n";
    os << "        0u, kClassName, title_w.empty() ? L\"Boost WGUI App\" : title_w.c_str(),\n";
    os << "        WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,\n";
    os << "        win_rc.right - win_rc.left, win_rc.bottom - win_rc.top,\n";
    os << "        nullptr, nullptr, hinst, nullptr);\n";
    os << "    if (hwnd == nullptr) {\n";
    os << "        boost_runtime_clear_events();\n";
    os << "        return 1;\n";
    os << "    }\n\n";

    os << "    if (hicon_big != nullptr) {\n";
    os << "        SendMessageW(hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(hicon_big));\n";
    os << "    }\n";
    os << "    if (hicon_small != nullptr) {\n";
    os << "        SendMessageW(hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(hicon_small));\n";
    os << "    }\n\n";

    os << "    boost_wgui_app::g_app.hwnd = hwnd;\n";
    os << "    boost_wgui_app::g_app.last_tick_ms = boost_runtime_time_ms();\n";
    os << "    boost_input_poll();\n";
    os << "    boost_win11_apply_window_chrome(hwnd, 1, 1, 0);\n";
    os << "    boost_wgui_app::g_app.surface = boost_surface_create(\n";
    os << "        hwnd, boost_wgui_app::g_app.client_w, boost_wgui_app::g_app.client_h, BOOST_BACKEND_CPU_SOFTWARE);\n";
    os << "    if (boost_wgui_app::g_app.surface == nullptr) {\n";
    os << "        DestroyWindow(hwnd);\n";
    os << "        boost_runtime_clear_events();\n";
    os << "        return 2;\n";
    os << "    }\n\n";

    os << "    // ~60 FPS ease-out animasyon zamanlayıcısı (16 ms)\n";
    os << "    SetTimer(hwnd, 1u, 16u, nullptr);\n\n";

    os << "    if (self_test) {\n";
    os << "        ShowWindow(hwnd, SW_SHOWNOACTIVATE);\n";
    os << "        UpdateWindow(hwnd);\n\n";
    os << "        // 1) İlk buton bileşeni üzerinde gerçek tıklama (press) olayını tetikle.\n";
    os << "        for (const auto& w : boost_wgui_app::g_app.widgets) {\n";
    os << "            if (w.kind == 1) {\n";
    os << "                boost_wgui_app::FireButtonPress(w);\n";
    os << "                break;\n";
    os << "            }\n";
    os << "        }\n\n";
    os << "        // 2) En az 1 ease-out animasyon adımını fiilen yürüt.\n";
    os << "        if (boost_wgui_app::g_app.animations.empty() && !boost_wgui_app::g_app.widgets.empty()) {\n";
    os << "            const auto& first_w = boost_wgui_app::g_app.widgets[0];\n";
    os << "            boost_gui_animate_pos(first_w.name.c_str(), first_w.x + 8, first_w.y, 160);\n";
    os << "        }\n";
    os << "        boost_wgui_app::StepAnimations(boost_runtime_time_ms() + 32);\n\n";
    os << "        // 3) 3 gerçek kare çiz ve mesaj kuyruğunu işle.\n";
    os << "        for (int frame = 0; frame < 3; ++frame) {\n";
    os << "            HDC dc = GetDC(hwnd);\n";
    os << "            if (dc != nullptr) {\n";
    os << "                boost_wgui_app::PaintScene(dc);\n";
    os << "                ReleaseDC(hwnd, dc);\n";
    os << "            }\n";
    os << "            MSG msg{};\n";
    os << "            while (PeekMessageW(&msg, nullptr, 0u, 0u, PM_REMOVE)) {\n";
    os << "                TranslateMessage(&msg);\n";
    os << "                DispatchMessageW(&msg);\n";
    os << "            }\n";
    os << "        }\n\n";
    os << "        KillTimer(hwnd, 1u);\n";
    os << "        boost_surface_destroy(boost_wgui_app::g_app.surface);\n";
    os << "        boost_wgui_app::g_app.surface = nullptr;\n";
    os << "        DestroyWindow(hwnd);\n";
    os << "        boost_runtime_clear_events();\n";
    os << "        return (boost_wgui_app::g_app.frames_rendered >= 3u) ? 0 : 3;\n";
    os << "    }\n\n";

    os << "    ShowWindow(hwnd, SW_SHOW);\n";
    os << "    UpdateWindow(hwnd);\n";
    os << "    MSG msg{};\n";
    os << "    while (GetMessageW(&msg, nullptr, 0u, 0u) > 0) {\n";
    os << "        TranslateMessage(&msg);\n";
    os << "        DispatchMessageW(&msg);\n";
    os << "    }\n\n";

    os << "    boost_surface_destroy(boost_wgui_app::g_app.surface);\n";
    os << "    boost_wgui_app::g_app.surface = nullptr;\n";
    os << "    boost_runtime_clear_events();\n";
    os << "    return static_cast<int>(msg.wParam);\n";
    os << "}\n";

    return os.str();
}

} // namespace

BOOST_EXTERN_C_BEGIN

int32_t boost_wgui_compile_app(
    const char* bst_source,
    const char* bsd_source,
    char* out_cpp,
    size_t cpp_cap,
    char* err_buf,
    size_t err_cap
) {
    if (err_buf != nullptr && err_cap > 0u) {
        err_buf[0] = '\0';
    }
    if (out_cpp != nullptr && cpp_cap > 0u) {
        out_cpp[0] = '\0';
    }

    if (bsd_source == nullptr || bsd_source[0] == '\0' || out_cpp == nullptr || cpp_cap == 0u) {
        WriteErrorSafe(err_buf, err_cap, "Geçersiz argüman: bsd_source ve out_cpp boş olamaz.");
        return -1;
    }

    try {
        // 1. UTF-8 doğrulaması
        const size_t bsd_len = std::strlen(bsd_source);
        if (boost_utf8_validate(bsd_source, bsd_len) == 0) {
            WriteErrorSafe(err_buf, err_cap, "bsd_source geçerli UTF-8 kodlamasında değil.");
            return -2;
        }
        if (bst_source != nullptr && bst_source[0] != '\0') {
            if (boost_utf8_validate(bst_source, std::strlen(bst_source)) == 0) {
                WriteErrorSafe(err_buf, err_cap, "bst_source geçerli UTF-8 kodlamasında değil.");
                return -2;
            }
        }

        // 2. BoostDesigner ile .bsd görsel belgesini ayrıştır ve bileşen listesini çıkar.
        ScopedDesignerDoc doc;
        if (doc.Get() == nullptr) {
            WriteErrorSafe(err_buf, err_cap, "BoostDesigner belgesi oluşturulamadı.");
            return -3;
        }

        if (boost_designer_load_bsd(doc.Get(), bsd_source) != 0) {
            WriteErrorSafe(err_buf, err_cap, ".bsd arayüz kaynağı ayrıştırılamadı (sözdizimi hatası).");
            return -4;
        }

        char screen_name[64]{};
        char screen_header[128]{};
        int32_t screen_w = 960;
        int32_t screen_h = 600;
        uint32_t theme_rgb = 0x0E1116u;
        (void)boost_designer_get_screen_meta(
            doc.Get(),
            screen_name, sizeof(screen_name),
            screen_header, sizeof(screen_header),
            &screen_w, &screen_h, &theme_rgb
        );
        if (screen_w <= 0) screen_w = 960;
        if (screen_h <= 0) screen_h = 600;
        if (theme_rgb == 0u) theme_rgb = 0x0E1116u;

        std::string title_str = (screen_header[0] != '\0')
                                    ? std::string(screen_header)
                                    : ((screen_name[0] != '\0') ? std::string(screen_name) : std::string("Boost WGUI App"));

        const size_t widget_count = boost_designer_widget_count(doc.Get());
        std::vector<BoostDesignerWidget> widgets;
        widgets.reserve(widget_count);
        for (size_t i = 0u; i < widget_count; ++i) {
            BoostDesignerWidget w{};
            if (boost_designer_get_widget(doc.Get(), i, &w) == 0) {
                widgets.push_back(w);
            }
        }

        // 3. .bst mantık kaynağını (varsa) Compiler.dll üzerinden C++20'ye çevir.
        std::string bst_cpp;
        std::string bst_err;
        if (!CompileBstToCppDynamic(bst_source, bst_cpp, bst_err)) {
            WriteErrorSafe(err_buf, err_cap, bst_err);
            return -5;
        }
        const bool has_user_main = RewriteUserMainEntry(bst_cpp);

        // 4. Birleşik 60 FPS Win32 WGUI C++20 uygulamasını üret ve çıktı tamponuna kopyala.
        const std::string generated = EmitWguiCppApplication(
            title_str,
            screen_w,
            screen_h,
            theme_rgb,
            widgets,
            bst_cpp,
            has_user_main
        );

        if (generated.size() + 1u > cpp_cap) {
            WriteErrorSafe(err_buf, err_cap, "Çıktı tamponu (out_cpp) üretilen WGUI C++20 kodu için yetersiz.");
            return -6;
        }

        std::memcpy(out_cpp, generated.data(), generated.size());
        out_cpp[generated.size()] = '\0';
        return 0;
    } catch (const std::exception& ex) {
        WriteErrorSafe(err_buf, err_cap, ex.what());
        return -7;
    } catch (...) {
        WriteErrorSafe(err_buf, err_cap, "compiler-wgui.dll içinde beklenmeyen iç hata oluştu.");
        return -7;
    }
}

const char* boost_wgui_version(void) {
    return "Boost WGUI Compiler v1.0.0 (Win32 / WindowsBoost / 60 FPS Ease-Out)";
}

BOOST_EXTERN_C_END
