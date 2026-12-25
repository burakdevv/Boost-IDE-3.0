/**
 * @file    theme.h
 * @module  BoostIDE.UI.Theme
 * @purpose VS Code Dark Modern renk paleti, ImGui stil ayarlari ve FreeType font yukleyici arayuzu.
 */
#pragma once

#include <imgui.h>

namespace boost_ide::theme {

/// @brief VS Code Dark Modern sabit renk tokenlari (4px/8px grid, sifir neon/cyberpunk).
struct Palette {
    static constexpr ImVec4 BgChrome       { 0.094f, 0.094f, 0.094f, 1.00f }; // #181818 Activity/Sidebar/Title/Status
    static constexpr ImVec4 BgEditor       { 0.122f, 0.122f, 0.122f, 1.00f }; // #1F1F1F Editor/Tab/Canvas
    static constexpr ImVec4 BgElevated     { 0.145f, 0.145f, 0.149f, 1.00f }; // #252526 Popup/Context Menu/Card
    static constexpr ImVec4 BgInput        { 0.180f, 0.180f, 0.188f, 1.00f }; // #2E2E30 Input/Search Bar
    static constexpr ImVec4 BgHover        { 0.165f, 0.176f, 0.180f, 1.00f }; // #2A2D2E Satir/Buton hover
    static constexpr ImVec4 BgSelected     { 0.016f, 0.224f, 0.369f, 1.00f }; // #04395E Secili satir
    static constexpr ImVec4 BgActiveTab    { 0.122f, 0.122f, 0.122f, 1.00f }; // #1F1F1F Aktif sekme
    static constexpr ImVec4 BgInactiveTab  { 0.094f, 0.094f, 0.094f, 1.00f }; // #181818 Pasif sekme
    static constexpr ImVec4 Border         { 0.169f, 0.169f, 0.169f, 1.00f }; // #2B2B2B 1px kenarlik
    static constexpr ImVec4 BorderStrong   { 0.235f, 0.235f, 0.247f, 1.00f }; // #3C3C3F Belirgin ayirici
    static constexpr ImVec4 Accent         { 0.000f, 0.471f, 0.831f, 1.00f }; // #0078D4 VS Code Blue
    static constexpr ImVec4 AccentHover    { 0.110f, 0.545f, 0.878f, 1.00f }; // #1C8BE0 Hover mavi
    static constexpr ImVec4 AccentActive   { 0.000f, 0.380f, 0.690f, 1.00f }; // #0061B0 Basili mavi
    static constexpr ImVec4 Success        { 0.133f, 0.773f, 0.369f, 1.00f }; // #22C55E Basarili / Start
    static constexpr ImVec4 Warning        { 0.961f, 0.620f, 0.043f, 1.00f }; // #F59E0B Uyari
    static constexpr ImVec4 Error          { 0.937f, 0.267f, 0.267f, 1.00f }; // #EF4444 Hata
    static constexpr ImVec4 TextPrimary    { 0.800f, 0.800f, 0.800f, 1.00f }; // #CCCCCC Ana metin
    static constexpr ImVec4 TextBright     { 0.950f, 0.950f, 0.960f, 1.00f }; // #F2F2F5 Vurgulu metin
    static constexpr ImVec4 TextMuted      { 0.549f, 0.549f, 0.569f, 1.00f }; // #8C8C91 Ikincil metin
    static constexpr ImVec4 TextDisabled   { 0.410f, 0.410f, 0.425f, 1.00f }; // #69696C Devre disi

    // ImU32 yardimci renkleri (DrawList icin sifir donusum maliyeti).
    static constexpr ImU32 ColChromeU32    = IM_COL32(0x18, 0x18, 0x18, 0xFF);
    static constexpr ImU32 ColEditorU32    = IM_COL32(0x1F, 0x1F, 0x1F, 0xFF);
    static constexpr ImU32 ColElevatedU32  = IM_COL32(0x25, 0x25, 0x26, 0xFF);
    static constexpr ImU32 ColBorderU32    = IM_COL32(0x2B, 0x2B, 0x2B, 0xFF);
    static constexpr ImU32 ColAccentU32    = IM_COL32(0x00, 0x78, 0xD4, 0xFF);
    static constexpr ImU32 ColSuccessU32   = IM_COL32(0x22, 0xC5, 0x5E, 0xFF);
    static constexpr ImU32 ColWarningU32   = IM_COL32(0xF5, 0x9E, 0x0B, 0xFF);
    static constexpr ImU32 ColErrorU32     = IM_COL32(0xEF, 0x44, 0x44, 0xFF);
    static constexpr ImU32 ColTextU32      = IM_COL32(0xCC, 0xCC, 0xCC, 0xFF);
    static constexpr ImU32 ColMutedU32     = IM_COL32(0x8C, 0x8C, 0x91, 0xFF);
};

/// @brief Yuklenen arayuz ve kod yazi tipi isaretcileri (ImFontAtlas tarafindan sahiplenilir).
struct Fonts {
    ImFont* ui = nullptr;          ///< Ana arayuz fontu (Segoe UI, 14px)
    ImFont* uiBold = nullptr;      ///< Vurgulu baslik fontu (Segoe UI Bold, 14px)
    ImFont* uiSmall = nullptr;     ///< Durum cubugu / etiket fontu (Segoe UI, 12px)
    ImFont* code = nullptr;        ///< Kod editoru monospace fontu (Cascadia Code / Consolas, 14px)
    ImFont* codeSmall = nullptr;   ///< Terminal / minimap yardimci monospace fontu (12px)
};

/**
 * @brief  VS Code Dark Modern renk ve bosluk kurallarini aktif ImGui baglamina uygular.
 * @param  dpiScale Windows PerMonitorV2 DPI olcek carpani (orn. 1.0f, 1.25f, 1.5f).
 */
void ApplyDarkModernStyle(float dpiScale) noexcept;

/**
 * @brief  FreeType rasterizer ile Turkce glif destekli Segoe UI ve Cascadia Code/Consolas yukler.
 * @param  dpiScale DPI olcek carpani.
 * @return Yuklenen ImFont isaretcileri; sistem fontu bulunamazsa varsayilan font kullanilir.
 */
Fonts LoadFontsWithFreeType(float dpiScale);

} // namespace boost_ide::theme
