/**
 * @file    theme.cpp
 * @module  BoostIDE.UI.Theme
 * @purpose VS Code Dark Modern ImGui stil tokenlari ve FreeType tabanli Turkce font yuklemesi.
 */
#include "theme.h"

#include <imgui_freetype.h>
#include <implot.h>
#include <filesystem>

namespace boost_ide::theme {

namespace {

/// @brief Aday font yollarindan diskte bulunan ilk dosyayi dondurur.
const char* FindFirstExistingFont(std::initializer_list<const char*> candidates) noexcept {
    std::error_code ec;
    for (const char* path : candidates) {
        if (std::filesystem::exists(path, ec) && !ec) {
            return path;
        }
        ec.clear();
    }
    return nullptr;
}

} // namespace

void ApplyDarkModernStyle(float dpiScale) noexcept {
    ImGuiStyle& style = ImGui::GetStyle();
    style = ImGuiStyle{};

    // 4px/8px izgara uyumlu bosluklar ve modern yuvarlatilmis koseler (4px-8px).
    style.WindowPadding     = ImVec2(8.0f, 8.0f);
    style.FramePadding      = ImVec2(8.0f, 5.0f);
    style.CellPadding       = ImVec2(8.0f, 4.0f);
    style.ItemSpacing       = ImVec2(8.0f, 6.0f);
    style.ItemInnerSpacing  = ImVec2(6.0f, 4.0f);
    style.IndentSpacing     = 16.0f;
    style.ScrollbarSize     = 12.0f;
    style.GrabMinSize       = 10.0f;

    style.WindowBorderSize  = 1.0f;
    style.ChildBorderSize   = 1.0f;
    style.PopupBorderSize   = 1.0f;
    style.FrameBorderSize   = 0.0f;
    style.TabBorderSize     = 0.0f;
    style.TabBarBorderSize  = 1.0f;

    style.WindowRounding    = 6.0f;
    style.ChildRounding     = 4.0f;
    style.FrameRounding     = 4.0f;
    style.PopupRounding     = 6.0f;
    style.ScrollbarRounding = 6.0f;
    style.GrabRounding      = 4.0f;
    style.TabRounding       = 0.0f;

    style.WindowMenuButtonPosition = ImGuiDir_None;
    style.DockingSeparatorSize     = 1.0f;

    // Renk tablosunu birebir VS Code Dark Modern tokenlariyla doldur.
    ImVec4* c = style.Colors;
    c[ImGuiCol_Text]                  = Palette::TextPrimary;
    c[ImGuiCol_TextDisabled]          = Palette::TextDisabled;
    c[ImGuiCol_WindowBg]              = Palette::BgEditor;
    c[ImGuiCol_ChildBg]               = Palette::BgEditor;
    c[ImGuiCol_PopupBg]               = Palette::BgElevated;
    c[ImGuiCol_Border]                = Palette::Border;
    c[ImGuiCol_BorderShadow]          = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
    c[ImGuiCol_FrameBg]               = Palette::BgInput;
    c[ImGuiCol_FrameBgHovered]        = ImVec4(0.220f, 0.220f, 0.235f, 1.00f);
    c[ImGuiCol_FrameBgActive]         = ImVec4(0.245f, 0.245f, 0.260f, 1.00f);
    c[ImGuiCol_TitleBg]               = Palette::BgChrome;
    c[ImGuiCol_TitleBgActive]         = Palette::BgChrome;
    c[ImGuiCol_TitleBgCollapsed]      = Palette::BgChrome;
    c[ImGuiCol_MenuBarBg]             = Palette::BgChrome;
    c[ImGuiCol_ScrollbarBg]           = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
    c[ImGuiCol_ScrollbarGrab]         = ImVec4(0.32f, 0.32f, 0.34f, 0.55f);
    c[ImGuiCol_ScrollbarGrabHovered]  = ImVec4(0.42f, 0.42f, 0.45f, 0.78f);
    c[ImGuiCol_ScrollbarGrabActive]   = ImVec4(0.50f, 0.50f, 0.54f, 0.90f);
    c[ImGuiCol_CheckMark]             = Palette::Accent;
    c[ImGuiCol_SliderGrab]            = Palette::Accent;
    c[ImGuiCol_SliderGrabActive]      = Palette::AccentHover;
    c[ImGuiCol_Button]                = Palette::BgInput;
    c[ImGuiCol_ButtonHovered]         = ImVec4(0.235f, 0.235f, 0.250f, 1.00f);
    c[ImGuiCol_ButtonActive]          = Palette::AccentActive;
    c[ImGuiCol_Header]                = Palette::BgSelected;
    c[ImGuiCol_HeaderHovered]         = Palette::BgHover;
    c[ImGuiCol_HeaderActive]          = Palette::AccentActive;
    c[ImGuiCol_Separator]             = Palette::Border;
    c[ImGuiCol_SeparatorHovered]      = Palette::Accent;
    c[ImGuiCol_SeparatorActive]       = Palette::AccentHover;
    c[ImGuiCol_ResizeGrip]            = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
    c[ImGuiCol_ResizeGripHovered]     = Palette::Accent;
    c[ImGuiCol_ResizeGripActive]      = Palette::AccentHover;
    c[ImGuiCol_Tab]                   = Palette::BgInactiveTab;
    c[ImGuiCol_TabHovered]            = Palette::BgHover;
    c[ImGuiCol_TabSelected]           = Palette::BgActiveTab;
    c[ImGuiCol_TabSelectedOverline]   = Palette::Accent;
    c[ImGuiCol_TabDimmed]             = Palette::BgInactiveTab;
    c[ImGuiCol_TabDimmedSelected]     = Palette::BgActiveTab;
    c[ImGuiCol_TabDimmedSelectedOverline] = ImVec4(0.0f, 0.471f, 0.831f, 0.45f);
    c[ImGuiCol_DockingPreview]        = ImVec4(0.000f, 0.471f, 0.831f, 0.35f);
    c[ImGuiCol_DockingEmptyBg]        = Palette::BgChrome;
    c[ImGuiCol_PlotLines]             = Palette::Accent;
    c[ImGuiCol_PlotLinesHovered]      = Palette::AccentHover;
    c[ImGuiCol_PlotHistogram]         = Palette::Accent;
    c[ImGuiCol_PlotHistogramHovered]  = Palette::AccentHover;
    c[ImGuiCol_TableHeaderBg]         = Palette::BgChrome;
    c[ImGuiCol_TableBorderStrong]     = Palette::BorderStrong;
    c[ImGuiCol_TableBorderLight]      = Palette::Border;
    c[ImGuiCol_TableRowBg]            = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
    c[ImGuiCol_TableRowBgAlt]         = ImVec4(1.0f, 1.0f, 1.0f, 0.02f);
    c[ImGuiCol_TextLink]              = Palette::AccentHover;
    c[ImGuiCol_TextSelectedBg]        = ImVec4(0.149f, 0.310f, 0.471f, 0.65f);
    c[ImGuiCol_DragDropTarget]        = Palette::Accent;
    c[ImGuiCol_NavCursor]             = Palette::Accent;
    c[ImGuiCol_ModalWindowDimBg]      = ImVec4(0.0f, 0.0f, 0.0f, 0.55f);

    if (dpiScale > 1.01f) {
        style.ScaleAllSizes(dpiScale);
    }

    // ImPlot arka planini VS Code Dark Modern editor tonuna hizala.
    if (ImPlot::GetCurrentContext() != nullptr) {
        ImPlotStyle& ps = ImPlot::GetStyle();
        ps.PlotBorderSize = 1.0f;
        ps.PlotPadding    = ImVec2(8.0f, 6.0f);
        ps.LabelPadding   = ImVec2(4.0f, 4.0f);
        ps.Colors[ImPlotCol_PlotBg]        = Palette::BgChrome;
        ps.Colors[ImPlotCol_PlotBorder]    = Palette::Border;
        ps.Colors[ImPlotCol_FrameBg]       = Palette::BgEditor;
        ps.Colors[ImPlotCol_AxisText]      = Palette::TextMuted;
        ps.Colors[ImPlotCol_AxisGrid]      = ImVec4(1.0f, 1.0f, 1.0f, 0.06f);
        ps.Colors[ImPlotCol_LegendBg]      = Palette::BgElevated;
        ps.Colors[ImPlotCol_LegendBorder]  = Palette::Border;
        ps.Colors[ImPlotCol_LegendText]    = Palette::TextPrimary;
    }
}

Fonts LoadFontsWithFreeType(float dpiScale) {
    ImGuiIO& io = ImGui::GetIO();
    io.Fonts->Clear();

    // ImGui 1.93 dinamik font atlasinda FreeType yukleyicisini acikca sec (net alt-piksel okunabilirlik).
    io.Fonts->SetFontLoader(ImGuiFreeType::GetFontLoader());
    io.Fonts->FontLoaderFlags = ImGuiFreeTypeLoaderFlags_LightHinting;

    // Turkce karakterlerin (c/C, g/G, i/I, o/O, s/S, u/U) ve kutu/ok sembollerinin tamami kapsansin.
    static constexpr ImWchar kTurkishAndSymbols[] = {
        0x0020, 0x00FF, // Temel Latin + Latin-1 Ek
        0x0100, 0x017F, // Latin Genisletilmis-A (g, G, i, I, s, S)
        0x2010, 0x2027, // Tireler, tırnaklar, madde isaretleri
        0x2190, 0x21FF, // Oklar
        0x25A0, 0x25FF, // Geometrik sekiller
        0x2600, 0x27BF, // Yardimci UI simgeleri
        0
    };

    const float scale = (dpiScale > 0.5f && dpiScale < 4.0f) ? dpiScale : 1.0f;

    const char* uiFontPath = FindFirstExistingFont({
        "C:\\Windows\\Fonts\\segoeui.ttf",
        "C:\\Windows\\Fonts\\arial.ttf",
    });
    const char* uiBoldPath = FindFirstExistingFont({
        "C:\\Windows\\Fonts\\segoeuib.ttf",
        "C:\\Windows\\Fonts\\arialbd.ttf",
    });
    const char* codeFontPath = FindFirstExistingFont({
        "C:\\Windows\\Fonts\\CascadiaCode.ttf",
        "C:\\Windows\\Fonts\\CascadiaMono.ttf",
        "C:\\Windows\\Fonts\\consola.ttf",
    });

    ImFontConfig cfg{};
    cfg.OversampleH = 2;
    cfg.OversampleV = 1;
    cfg.FontLoaderFlags = ImGuiFreeTypeLoaderFlags_LightHinting;

    Fonts out{};
    if (uiFontPath != nullptr) {
        out.ui      = io.Fonts->AddFontFromFileTTF(uiFontPath, 14.0f * scale, &cfg, kTurkishAndSymbols);
        out.uiSmall = io.Fonts->AddFontFromFileTTF(uiFontPath, 12.0f * scale, &cfg, kTurkishAndSymbols);
    } else {
        out.ui      = io.Fonts->AddFontDefault();
        out.uiSmall = out.ui;
    }

    if (uiBoldPath != nullptr) {
        out.uiBold = io.Fonts->AddFontFromFileTTF(uiBoldPath, 14.0f * scale, &cfg, kTurkishAndSymbols);
    } else {
        out.uiBold = out.ui;
    }

    if (codeFontPath != nullptr) {
        out.code      = io.Fonts->AddFontFromFileTTF(codeFontPath, 14.0f * scale, &cfg, kTurkishAndSymbols);
        out.codeSmall = io.Fonts->AddFontFromFileTTF(codeFontPath, 12.0f * scale, &cfg, kTurkishAndSymbols);
    } else {
        out.code      = out.ui;
        out.codeSmall = out.uiSmall;
    }

    io.FontDefault = out.ui;
    return out;
}

} // namespace boost_ide::theme
