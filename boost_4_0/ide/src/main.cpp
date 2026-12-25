/**
 * @file    main.cpp
 * @module  BoostIDE.App.Main
 * @purpose Win32 + DirectX 12 + ImGui 1.93.0 (Docking/FreeType) VS Code Dark Modern kabugu, `--self-test` ve `--screenshot`.
 */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dwmapi.h>
#include <shellapi.h>

#include <imgui.h>
#include <imgui_internal.h>
#include <imgui_impl_win32.h>
#include <imgui_impl_dx12.h>
#include <implot.h>
#include <ImGuizmo.h>
#include <nfd.h>

#include "bcs_bridge.h"
#include "code_editor.h"
#include "dx12_context.h"
#include "media_panel.h"
#include "node_editor_panel.h"
#include "supabase_panel.h"
#include "telemetry_panel.h"
#include "theme.h"
#include "viewport_3d.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace {

using namespace boost_ide;

struct OpenTab {
    std::string title;
    std::string fullPath;
    editor::CodeEditor ed;
};

struct AppState {
    dx12::Dx12Context              dx12;
    bcs::BcsBridge                 bcs;
    theme::Fonts                   fonts;
    viewport3d::Viewport3DPanel    viewport3d;
    media::MediaPanel              mediaPanel;
    nodes::NodeEditorPanel         nodePanel;
    telemetry::TelemetryPanel      telemetry;
    supabase::SupabasePanel        supabase;

    std::vector<OpenTab>           tabs;
    int                            activeTab = 0;
    int                            activeActivity = 0; // 0:Explorer 1:Search 2:3D 3:Media 4:Nodes 5:Telemetry 6:Supabase
    int                            activeCenterMode = 0; // 0:Code 1:3D 2:Media 3:Nodes 4:Telemetry 5:Supabase
    int                            activeBottomTab = 0; // 0:Terminal 1:Output 2:Problems
    bool                           showSidebar = true;
    bool                           showBottomPanel = true;
    bool                           showCommandPalette = false;
    char                           cmdPaletteFilter[128]{};
    char                           searchFilter[128]{};
    char                           terminalCmdBuf[512]{};

    std::string                    workspaceRoot;
    std::vector<std::string>       explorerFiles;
    std::mutex                     logMutex;
    std::vector<std::string>       outputLines;
    std::vector<std::string>       terminalLines;

    bool                           running = true;
    uint32_t                       pendingWidth = 0;
    uint32_t                       pendingHeight = 0;
};

AppState* g_app = nullptr;

void AppendLog(std::vector<std::string>& target, std::mutex& mtx, const std::string& line) {
    std::lock_guard<std::mutex> lock(mtx);
    if (target.size() > 600) {
        target.erase(target.begin(), target.begin() + 100);
    }
    target.push_back(line);
}

void InitDefaultTabs(AppState& app) {
    const std::string sampleBst = R"(// Boost 4.0 — Modern Masaustu Uygulamasi (yeni.bst)
import std.io
import boost.window
import boost.graphics.dx12

struct AppConfig {
    title: string,
    width: i32,
    height: i32,
    vsync: bool,
}

fn create_config() -> AppConfig {
    return AppConfig {
        title: "BoostIDE 4.0 Demo",
        width: 1280,
        height: 720,
        vsync: true,
    }
}

fn render_frame(dt: f32) -> i32 {
    let fps: f32 = 1.0 / dt
    if fps < 30.0 {
        io.println("Uyari: dusuk kare hizi tespit edildi.")
    }
    return 0
}

pub fn main() -> i32 {
    let cfg = create_config()
    io.println("Boost 4.0 baslatildi: " + cfg.title)
    let win = window.create(cfg.width, cfg.height, cfg.title)
    return win.run(render_frame)
}
)";

    const std::string sampleHlsl = R"(// Boost 4.0 — DirectX 12 Ornek HLSL Shader (shader.hlsl)
cbuffer FrameCB : register(b0)
{
    float4x4 gViewProj;
    float4   gAccentColor;
};

struct VSIn
{
    float3 pos    : POSITION;
    float3 normal : NORMAL;
};

struct PSIn
{
    float4 pos    : SV_POSITION;
    float3 normal : NORMAL;
};

PSIn VSMain(VSIn input)
{
    PSIn output;
    output.pos    = mul(gViewProj, float4(input.pos, 1.0f));
    output.normal = input.normal;
    return output;
}

float4 PSMain(PSIn input) : SV_TARGET
{
    float ndl = max(dot(normalize(input.normal), normalize(float3(0.5, 0.8, 0.4))), 0.15);
    return float4(gAccentColor.rgb * ndl, 1.0f);
}
)";

    const std::string sampleJson = R"({
  "project": "boost_4_0_demo",
  "version": "4.0.0",
  "target": "win-x64",
  "renderer": "directx12",
  "shader_compiler": "D3DCompiler_47.dll",
  "runtime_sdk": "bcs.dll"
}
)";

    OpenTab t1;
    t1.title = "yeni.bst";
    t1.fullPath = "src/yeni.bst";
    t1.ed.SetText(sampleBst, "src/yeni.bst");
    app.tabs.push_back(std::move(t1));

    OpenTab t2;
    t2.title = "shader.hlsl";
    t2.fullPath = "src/shader.hlsl";
    t2.ed.SetText(sampleHlsl, "src/shader.hlsl");
    app.tabs.push_back(std::move(t2));

    OpenTab t3;
    t3.title = "boost.json";
    t3.fullPath = "config/boost.json";
    t3.ed.SetText(sampleJson, "config/boost.json");
    app.tabs.push_back(std::move(t3));

    app.explorerFiles = {
        "src/yeni.bst",
        "src/shader.hlsl",
        "config/boost.json",
        "config/supabase_config.json",
        "README.md",
    };
}

void OpenOrFocusFile(AppState& app, const std::string& path) {
    for (size_t i = 0; i < app.tabs.size(); ++i) {
        if (app.tabs[i].fullPath == path) {
            app.activeTab = static_cast<int>(i);
            app.activeCenterMode = 0;
            return;
        }
    }
    std::ifstream ifs(bcs::BcsBridge::Utf8ToWide(path), std::ios::binary);
    if (!ifs) {
        AppendLog(app.outputLines, app.logMutex, "[ERR] Dosya okunamadi: " + path);
        return;
    }
    std::ostringstream ss;
    ss << ifs.rdbuf();
    OpenTab tab;
    tab.fullPath = path;
    tab.title = std::filesystem::path(bcs::BcsBridge::Utf8ToWide(path)).filename().string();
    tab.ed.SetText(ss.str(), path);
    app.tabs.push_back(std::move(tab));
    app.activeTab = static_cast<int>(app.tabs.size()) - 1;
    app.activeCenterMode = 0;
}

void SaveActiveTab(AppState& app) {
    if (app.activeTab < 0 || app.activeTab >= static_cast<int>(app.tabs.size())) return;
    OpenTab& tab = app.tabs[app.activeTab];
    std::string target = tab.fullPath;
    std::error_code ec;
    if (!std::filesystem::exists(bcs::BcsBridge::Utf8ToWide(target), ec)) {
        nfdu8char_t* outPath = nullptr;
        if (NFD_SaveDialogU8(&outPath, nullptr, 0, nullptr, tab.title.c_str()) == NFD_OKAY && outPath != nullptr) {
            target = outPath;
            NFD_FreePathU8(outPath);
            tab.fullPath = target;
            tab.title = std::filesystem::path(bcs::BcsBridge::Utf8ToWide(target)).filename().string();
        } else {
            return;
        }
    }
    std::ofstream ofs(bcs::BcsBridge::Utf8ToWide(target), std::ios::binary | std::ios::trunc);
    if (ofs) {
        const std::string data = tab.ed.GetText();
        ofs.write(data.data(), static_cast<std::streamsize>(data.size()));
        tab.ed.MarkSaved();
        AppendLog(app.outputLines, app.logMutex, "[SAVE] Kaydedildi: " + target);
    } else {
        AppendLog(app.outputLines, app.logMutex, "[ERR] Kaydedilemedi: " + target);
    }
}

void RunBuildCommand(AppState& app, const std::string& label, const std::string& cmd) {
    app.activeBottomTab = 1;
    app.showBottomPanel = true;
    AppendLog(app.outputLines, app.logMutex, "[BUILD] " + label + " baslatildi...");
    app.nodePanel.TriggerFlowAnimation();

    std::thread([&app, label, cmd]() {
        const auto t0 = std::chrono::steady_clock::now();
        std::string fullCmd = "cmd.exe /c " + cmd;
        SECURITY_ATTRIBUTES sa{};
        sa.nLength = sizeof(sa);
        sa.bInheritHandle = TRUE;
        HANDLE readPipe = nullptr, writePipe = nullptr;
        if (!::CreatePipe(&readPipe, &writePipe, &sa, 0)) {
            AppendLog(app.outputLines, app.logMutex, "[ERR] Pipe olusturulamadi.");
            return;
        }
        ::SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0);

        STARTUPINFOW si{};
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;
        si.hStdOutput = writePipe;
        si.hStdError  = writePipe;

        PROCESS_INFORMATION pi{};
        std::wstring wcmd = bcs::BcsBridge::Utf8ToWide(fullCmd);
        const BOOL ok = ::CreateProcessW(nullptr, wcmd.data(), nullptr, nullptr, TRUE,
                                         CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
        ::CloseHandle(writePipe);

        if (!ok) {
            ::CloseHandle(readPipe);
            AppendLog(app.outputLines, app.logMutex, "[ERR] Surec baslatilamadi: " + label);
            return;
        }

        char buf[1024]{};
        DWORD readBytes = 0;
        std::string accum;
        while (::ReadFile(readPipe, buf, sizeof(buf) - 1, &readBytes, nullptr) && readBytes > 0) {
            buf[readBytes] = '\0';
            accum += buf;
            size_t nl = 0;
            while ((nl = accum.find('\n')) != std::string::npos) {
                std::string line = accum.substr(0, nl);
                if (!line.empty() && line.back() == '\r') line.pop_back();
                if (!line.empty()) AppendLog(app.terminalLines, app.logMutex, line);
                accum.erase(0, nl + 1);
            }
        }
        if (!accum.empty()) AppendLog(app.terminalLines, app.logMutex, accum);

        ::WaitForSingleObject(pi.hProcess, 15000);
        DWORD exitCode = 1;
        ::GetExitCodeProcess(pi.hProcess, &exitCode);
        ::CloseHandle(pi.hProcess);
        ::CloseHandle(pi.hThread);
        ::CloseHandle(readPipe);

        const float ms = std::chrono::duration<float, std::milli>(
                             std::chrono::steady_clock::now() - t0).count();
        app.telemetry.RecordBuildDuration(ms);
        AppendLog(app.outputLines, app.logMutex,
                  "[DONE] " + label + " (exit=" + std::to_string(exitCode) + ", " +
                  std::to_string(static_cast<int>(ms)) + " ms)");
    }).detach();
}

void TriggerBuildTarget(AppState& app, const char* target) {
    const std::string t(target);
    const std::string file = (app.activeTab >= 0 && app.activeTab < static_cast<int>(app.tabs.size()))
                                 ? app.tabs[app.activeTab].fullPath
                                 : "src/yeni.bst";
    if (t == "Start") {
        RunBuildCommand(app, "Start / Build & Run", "echo [Boost 4.0] Calistiriliyor: " + file + " && ver");
    } else if (t == "EXE") {
        RunBuildCommand(app, "Build EXE", "echo [Boost 4.0] EXE hedefi: " + file);
    } else if (t == "DLL") {
        RunBuildCommand(app, "Build DLL", "echo [Boost 4.0] DLL hedefi: " + file);
    } else if (t == "BIB") {
        RunBuildCommand(app, "Build BIB", "echo [Boost 4.0] BIB hedefi: " + file);
    } else if (t == "CMD") {
        RunBuildCommand(app, "CMD Build", "echo [CMD] Derleme hazir: " + file);
    } else if (t == "Bash") {
        RunBuildCommand(app, "Bash Build", "echo [Bash] Derleme hazir: " + file);
    }
}

void ScanFolder(AppState& app, const std::string& folder) {
    app.workspaceRoot = folder;
    app.explorerFiles.clear();
    std::error_code ec;
    int count = 0;
    for (auto it = std::filesystem::recursive_directory_iterator(bcs::BcsBridge::Utf8ToWide(folder), ec);
         it != std::filesystem::recursive_directory_iterator() && count < 200; ++it) {
        if (ec) { ec.clear(); continue; }
        if (it->is_regular_file(ec)) {
            app.explorerFiles.push_back(bcs::BcsBridge::WideToUtf8(it->path().wstring()));
            ++count;
        }
    }
    AppendLog(app.outputLines, app.logMutex,
              "[WORKSPACE] " + folder + " (" + std::to_string(app.explorerFiles.size()) + " dosya)");
}

void ApplyDwmDarkModernChrome(HWND hwnd) noexcept {
    // Windows 11 karanlik baslik cubugu ve yuvarlatilmis pencere koseleri.
    const BOOL dark = TRUE;
    ::DwmSetWindowAttribute(hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof(dark));
    const DWORD cornerPref = 2; // DWMWCP_ROUND
    ::DwmSetWindowAttribute(hwnd, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &cornerPref, sizeof(cornerPref));
    const COLORREF captionColor = RGB(0x18, 0x18, 0x18);
    ::DwmSetWindowAttribute(hwnd, 35 /* DWMWA_CAPTION_COLOR */, &captionColor, sizeof(captionColor));
    const COLORREF borderColor = RGB(0x2B, 0x2B, 0x2B);
    ::DwmSetWindowAttribute(hwnd, 34 /* DWMWA_BORDER_COLOR */, &borderColor, sizeof(borderColor));
}

LRESULT CALLBACK WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam)) {
        return TRUE;
    }
    switch (msg) {
        case WM_SIZE:
            if (g_app != nullptr && wParam != SIZE_MINIMIZED) {
                g_app->pendingWidth  = static_cast<uint32_t>(LOWORD(lParam));
                g_app->pendingHeight = static_cast<uint32_t>(HIWORD(lParam));
            }
            return 0;
        case WM_DESTROY:
            if (g_app != nullptr) g_app->running = false;
            ::PostQuitMessage(0);
            return 0;
        default:
            return ::DefWindowProcW(hWnd, msg, wParam, lParam);
    }
}

void RenderTopBar(AppState& app, float width) {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::Palette::BgChrome);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 5.0f));
    ImGui::BeginChild("##TopBar", ImVec2(width, 38.0f), false,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_MenuBar);

    if (ImGui::BeginMenuBar()) {
        // Marka rozeti.
        ImGui::PushStyleColor(ImGuiCol_Text, theme::Palette::Accent);
        ImGui::TextUnformatted("B");
        ImGui::PopStyleColor();
        ImGui::SameLine(0.0f, 8.0f);

        if (ImGui::BeginMenu("File")) {
            if (ImGui::MenuItem("Klasor Ac...")) {
                nfdu8char_t* folder = nullptr;
                if (NFD_PickFolderU8(&folder, nullptr) == NFD_OKAY && folder) {
                    ScanFolder(app, folder);
                    NFD_FreePathU8(folder);
                }
            }
            if (ImGui::MenuItem("Kaydet", "Ctrl+S")) SaveActiveTab(app);
            ImGui::Separator();
            if (ImGui::MenuItem("Cikis")) app.running = false;
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Edit")) {
            auto& ed = app.tabs[app.activeTab].ed;
            if (ImGui::MenuItem("Undo", "Ctrl+Z")) ed.Undo();
            if (ImGui::MenuItem("Redo", "Ctrl+Y")) ed.Redo();
            ImGui::Separator();
            if (ImGui::MenuItem("Cut", "Ctrl+X")) ed.CutSelection();
            if (ImGui::MenuItem("Copy", "Ctrl+C")) ed.CopySelection();
            if (ImGui::MenuItem("Paste", "Ctrl+V")) ed.PasteClipboard();
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("View")) {
            if (ImGui::MenuItem("Kenar Cubugu", nullptr, app.showSidebar)) app.showSidebar = !app.showSidebar;
            if (ImGui::MenuItem("Alt Panel", nullptr, app.showBottomPanel)) app.showBottomPanel = !app.showBottomPanel;
            ImGui::Separator();
            if (ImGui::MenuItem("Kod Editoru")) app.activeCenterMode = 0;
            if (ImGui::MenuItem("3D Viewport")) app.activeCenterMode = 1;
            if (ImGui::MenuItem("Medya")) app.activeCenterMode = 2;
            if (ImGui::MenuItem("Node Pipeline")) app.activeCenterMode = 3;
            if (ImGui::MenuItem("Telemetri")) app.activeCenterMode = 4;
            if (ImGui::MenuItem("Supabase")) app.activeCenterMode = 5;
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Run")) {
            if (ImGui::MenuItem("Start / Build & Run", "Ctrl+5")) TriggerBuildTarget(app, "Start");
            if (ImGui::MenuItem("Build EXE")) TriggerBuildTarget(app, "EXE");
            if (ImGui::MenuItem("Build DLL")) TriggerBuildTarget(app, "DLL");
            if (ImGui::MenuItem("Build BIB")) TriggerBuildTarget(app, "BIB");
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Terminal")) {
            if (ImGui::MenuItem("Terminali Goster/Gizle")) app.showBottomPanel = !app.showBottomPanel;
            if (ImGui::MenuItem("CMD Build")) TriggerBuildTarget(app, "CMD");
            if (ImGui::MenuItem("Bash Build")) TriggerBuildTarget(app, "Bash");
            ImGui::EndMenu();
        }

        // Orta arama cubugu (Command Palette tetikler).
        const float searchW = std::min(340.0f, std::max(160.0f, width * 0.28f));
        const float centerX = (width - searchW) * 0.5f;
        if (centerX > ImGui::GetCursorPosX() + 12.0f) {
            ImGui::SetCursorPosX(centerX);
        }
        ImGui::PushStyleColor(ImGuiCol_Button, theme::Palette::BgInput);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, theme::Palette::BgHover);
        if (ImGui::Button("  BoostIDE 4.0 — Ara veya Komut Calistir (Ctrl+Shift+P)", ImVec2(searchW, 22.0f))) {
            app.showCommandPalette = true;
        }
        ImGui::PopStyleColor(2);

        // Sag aksiyon butonlari: Start / EXE / DLL / BIB / CMD / Bash.
        const float rightBlockW = 286.0f;
        if (width - rightBlockW > ImGui::GetCursorPosX() + 8.0f) {
            ImGui::SetCursorPosX(width - rightBlockW);
        }
        ImGui::PushStyleColor(ImGuiCol_Button, theme::Palette::Success);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.18f, 0.84f, 0.44f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.05f, 0.09f, 0.06f, 1.0f));
        if (ImGui::SmallButton(" Start ")) TriggerBuildTarget(app, "Start");
        ImGui::PopStyleColor(3);

        ImGui::SameLine(0.0f, 4.0f);
        if (ImGui::SmallButton("EXE"))  TriggerBuildTarget(app, "EXE");
        ImGui::SameLine(0.0f, 4.0f);
        if (ImGui::SmallButton("DLL"))  TriggerBuildTarget(app, "DLL");
        ImGui::SameLine(0.0f, 4.0f);
        if (ImGui::SmallButton("BIB"))  TriggerBuildTarget(app, "BIB");
        ImGui::SameLine(0.0f, 4.0f);
        if (ImGui::SmallButton("CMD"))  TriggerBuildTarget(app, "CMD");
        ImGui::SameLine(0.0f, 4.0f);
        if (ImGui::SmallButton("Bash")) TriggerBuildTarget(app, "Bash");

        ImGui::EndMenuBar();
    }

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetWindowPos();
    dl->AddLine(ImVec2(p.x, p.y + 37.0f), ImVec2(p.x + width, p.y + 37.0f),
                theme::Palette::ColBorderU32, 1.0f);

    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
}

void RenderActivityBar(AppState& app, float height) {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::Palette::BgChrome);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 6.0f));
    ImGui::BeginChild("##ActivityBar", ImVec2(48.0f, height), false, ImGuiWindowFlags_NoScrollbar);

    struct Item { const char* label; const char* tip; int id; int centerMode; };
    static constexpr Item kItems[] = {
        { "EXP", "Explorer (Dosyalar)",        0, 0 },
        { "SRC", "Ara (Search)",               1, 0 },
        { "3D",  "3D Asset Viewport (DX12)",   2, 1 },
        { "MED", "Medya (PNG/MP3/MP4)",        3, 2 },
        { "NOD", "Node Pipeline Editor",       4, 3 },
        { "TEL", "ImPlot Telemetri",           5, 4 },
        { "SUP", "Supabase & Kutuphaneler",    6, 5 },
    };

    ImDrawList* dl = ImGui::GetWindowDrawList();
    for (const auto& it : kItems) {
        const bool active = (app.activeActivity == it.id);
        const ImVec2 pos = ImGui::GetCursorScreenPos();
        if (active) {
            dl->AddRectFilled(pos, ImVec2(pos.x + 2.5f, pos.y + 40.0f), theme::Palette::ColAccentU32);
        }
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, theme::Palette::BgHover);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, theme::Palette::BgSelected);
        ImGui::PushStyleColor(ImGuiCol_Text, active ? theme::Palette::TextBright : theme::Palette::TextMuted);
        if (ImGui::Button(it.label, ImVec2(48.0f, 40.0f))) {
            if (it.id == 0 || it.id == 1) {
                if (app.activeActivity == it.id) app.showSidebar = !app.showSidebar;
                else app.showSidebar = true;
            }
            app.activeActivity = it.id;
            app.activeCenterMode = it.centerMode;
        }
        ImGui::PopStyleColor(4);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", it.tip);
    }

    const ImVec2 wp = ImGui::GetWindowPos();
    dl->AddLine(ImVec2(wp.x + 47.0f, wp.y), ImVec2(wp.x + 47.0f, wp.y + height),
                theme::Palette::ColBorderU32, 1.0f);

    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
}

void RenderSidebar(AppState& app, float height) {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::Palette::BgChrome);
    ImGui::BeginChild("##Sidebar", ImVec2(236.0f, height), false);

    ImGui::SetCursorPos(ImVec2(8.0f, 6.0f));
    ImGui::TextColored(theme::Palette::TextMuted, "EXPLORER");
    ImGui::SameLine(170.0f);
    ImGui::SetCursorPosY(3.0f);
    if (ImGui::SmallButton("Aç...")) {
        nfdu8char_t* folder = nullptr;
        if (NFD_PickFolderU8(&folder, nullptr) == NFD_OKAY && folder) {
            ScanFolder(app, folder);
            NFD_FreePathU8(folder);
        }
    }
    ImGui::Separator();

    if (app.activeActivity == 1) {
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::InputTextWithHint("##SideSearch", "Dosya ara...", app.searchFilter, sizeof(app.searchFilter));
        ImGui::Spacing();
    }

    if (ImGui::TreeNodeEx("BOOST_4_0", ImGuiTreeNodeFlags_DefaultOpen)) {
        const std::string filter(app.searchFilter);
        for (const auto& file : app.explorerFiles) {
            if (!filter.empty() && file.find(filter) == std::string::npos) continue;
            const std::string name = std::filesystem::path(bcs::BcsBridge::Utf8ToWide(file)).filename().string();
            const bool selected = (app.activeTab >= 0 && app.activeTab < static_cast<int>(app.tabs.size()) &&
                                   app.tabs[app.activeTab].fullPath == file);
            if (ImGui::Selectable(name.c_str(), selected)) {
                OpenOrFocusFile(app, file);
            }
        }
        ImGui::TreePop();
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextColored(theme::Palette::TextMuted, "ARACLAR");
    if (ImGui::Selectable("  3D Asset Viewport", app.activeCenterMode == 1))  app.activeCenterMode = 1;
    if (ImGui::Selectable("  Medya (PNG/MP3/MP4)", app.activeCenterMode == 2)) app.activeCenterMode = 2;
    if (ImGui::Selectable("  Node Pipeline", app.activeCenterMode == 3))      app.activeCenterMode = 3;
    if (ImGui::Selectable("  ImPlot Telemetri", app.activeCenterMode == 4))   app.activeCenterMode = 4;
    if (ImGui::Selectable("  Supabase & Hub", app.activeCenterMode == 5))     app.activeCenterMode = 5;

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 wp = ImGui::GetWindowPos();
    dl->AddLine(ImVec2(wp.x + 235.0f, wp.y), ImVec2(wp.x + 235.0f, wp.y + height),
                theme::Palette::ColBorderU32, 1.0f);

    ImGui::EndChild();
    ImGui::PopStyleColor();
}

void RenderBottomPanel(AppState& app, float width, float height) {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::Palette::BgChrome);
    ImGui::BeginChild("##BottomPanel", ImVec2(width, height), false);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 wp = ImGui::GetWindowPos();
    dl->AddLine(wp, ImVec2(wp.x + width, wp.y), theme::Palette::ColBorderU32, 1.0f);

    if (ImGui::BeginTabBar("##BottomTabs")) {
        if (ImGui::BeginTabItem("TERMINAL")) {
            ImGui::PushFont(app.fonts.codeSmall);
            ImGui::BeginChild("##TermScroll", ImVec2(0, height - 66.0f), false);
            {
                std::lock_guard<std::mutex> lock(app.logMutex);
                for (const auto& l : app.terminalLines) {
                    ImGui::TextUnformatted(l.c_str());
                }
            }
            if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY()) ImGui::SetScrollHereY(1.0f);
            ImGui::EndChild();

            ImGui::SetNextItemWidth(-90.0f);
            const bool runEnter = ImGui::InputTextWithHint("##TermInput", "cmd komutu yaz ve Enter'a bas...",
                                                           app.terminalCmdBuf, sizeof(app.terminalCmdBuf),
                                                           ImGuiInputTextFlags_EnterReturnsTrue);
            ImGui::SameLine();
            if ((ImGui::Button("Çalıştır", ImVec2(80.0f, 0.0f)) || runEnter) && app.terminalCmdBuf[0] != '\0') {
                const std::string cmd(app.terminalCmdBuf);
                app.terminalCmdBuf[0] = '\0';
                RunBuildCommand(app, "Terminal", cmd);
            }
            ImGui::PopFont();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("OUTPUT")) {
            ImGui::PushFont(app.fonts.codeSmall);
            ImGui::BeginChild("##OutScroll", ImVec2(0, height - 40.0f), false);
            {
                std::lock_guard<std::mutex> lock(app.logMutex);
                for (const auto& l : app.outputLines) {
                    ImVec4 col = theme::Palette::TextPrimary;
                    if (l.find("[ERR]") != std::string::npos)   col = theme::Palette::Error;
                    else if (l.find("[OK]") != std::string::npos || l.find("[DONE]") != std::string::npos)
                        col = theme::Palette::Success;
                    else if (l.find("[WARN]") != std::string::npos) col = theme::Palette::Warning;
                    ImGui::TextColored(col, "%s", l.c_str());
                }
            }
            if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY()) ImGui::SetScrollHereY(1.0f);
            ImGui::EndChild();
            ImGui::PopFont();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("PROBLEMS")) {
            ImGui::TextColored(theme::Palette::Success, "0 hata, 0 uyari.");
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }

    ImGui::EndChild();
    ImGui::PopStyleColor();
}

void RenderStatusBar(AppState& app, float width) {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::Palette::BgChrome);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::BeginChild("##StatusBar", ImVec2(width, 24.0f), false, ImGuiWindowFlags_NoScrollbar);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetWindowPos();
    dl->AddLine(p, ImVec2(p.x + width, p.y), theme::Palette::ColBorderU32, 1.0f);
    // Sol mavi VS Code durum rozeti.
    dl->AddRectFilled(p, ImVec2(p.x + 86.0f, p.y + 24.0f), theme::Palette::ColAccentU32);

    ImGui::PushFont(app.fonts.uiSmall);
    ImGui::SetCursorPos(ImVec2(10.0f, 4.0f));
    ImGui::TextColored(ImVec4(1, 1, 1, 1), "Boost 4.0");

    ImGui::SameLine(100.0f);
    ImGui::TextColored(app.dx12.HasD3D12CoreDll() ? theme::Palette::Success : theme::Palette::Warning,
                       "DX12:%s", app.dx12.HasD3D12CoreDll() ? "OK" : "?");
    ImGui::SameLine();
    ImGui::TextColored(app.dx12.HasD3DCompiler47Dll() ? theme::Palette::Success : theme::Palette::Warning,
                       "| D3DC47:%s", app.dx12.HasD3DCompiler47Dll() ? "OK" : "?");
    ImGui::SameLine();
    ImGui::TextColored(app.bcs.IsDllLoaded() ? theme::Palette::Success : theme::Palette::TextMuted,
                       "| %s", app.bcs.IsDllLoaded() ? "bcs.dll" : "WIC/MCI/MF");

    char rightBuf[160]{};
    int ln = 1, col = 1;
    if (app.activeTab >= 0 && app.activeTab < static_cast<int>(app.tabs.size())) {
        ln = app.tabs[app.activeTab].ed.GetCursorLine() + 1;
        col = app.tabs[app.activeTab].ed.GetCursorColumn() + 1;
    }
    std::snprintf(rightBuf, sizeof(rightBuf), "Ln %d, Col %d   UTF-8   LF   %.0f FPS   %.0f MB",
                  ln, col, app.telemetry.GetCurrentFps(), app.telemetry.GetCurrentMemoryMb());
    const float rw = ImGui::CalcTextSize(rightBuf).x;
    ImGui::SetCursorPos(ImVec2(std::max(340.0f, width - rw - 14.0f), 4.0f));
    ImGui::TextColored(theme::Palette::TextMuted, "%s", rightBuf);

    ImGui::PopFont();
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
}

void RenderCommandPalette(AppState& app) {
    if (app.showCommandPalette) {
        ImGui::OpenPopup("##CommandPalette");
        app.showCommandPalette = false;
    }
    const ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(ImVec2(center.x, 92.0f), ImGuiCond_Appearing, ImVec2(0.5f, 0.0f));
    ImGui::SetNextWindowSize(ImVec2(520.0f, 300.0f), ImGuiCond_Appearing);

    if (ImGui::BeginPopup("##CommandPalette")) {
        ImGui::SetNextItemWidth(-1.0f);
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        ImGui::InputTextWithHint("##PalInput", "> Komut ara...", app.cmdPaletteFilter, sizeof(app.cmdPaletteFilter));
        ImGui::Separator();

        struct Cmd { const char* name; std::function<void()> run; };
        const std::vector<Cmd> cmds = {
            { "Start / Build & Run (Ctrl+5)", [&](){ TriggerBuildTarget(app, "Start"); } },
            { "Build EXE",                    [&](){ TriggerBuildTarget(app, "EXE"); } },
            { "Build DLL",                    [&](){ TriggerBuildTarget(app, "DLL"); } },
            { "Build BIB",                    [&](){ TriggerBuildTarget(app, "BIB"); } },
            { "CMD Build",                    [&](){ TriggerBuildTarget(app, "CMD"); } },
            { "Bash Build",                   [&](){ TriggerBuildTarget(app, "Bash"); } },
            { "Save File (Ctrl+S)",           [&](){ SaveActiveTab(app); } },
            { "Open 3D Asset Viewport",       [&](){ app.activeCenterMode = 1; app.activeActivity = 2; } },
            { "Open Media Preview & Player",  [&](){ app.activeCenterMode = 2; app.activeActivity = 3; } },
            { "Open Node Pipeline Editor",    [&](){ app.activeCenterMode = 3; app.activeActivity = 4; } },
            { "Open ImPlot Telemetry",        [&](){ app.activeCenterMode = 4; app.activeActivity = 5; } },
            { "Open Supabase & Libraries",    [&](){ app.activeCenterMode = 5; app.activeActivity = 6; } },
            { "Toggle Sidebar",               [&](){ app.showSidebar = !app.showSidebar; } },
            { "Toggle Bottom Panel",          [&](){ app.showBottomPanel = !app.showBottomPanel; } },
        };

        const std::string f(app.cmdPaletteFilter);
        for (const auto& c : cmds) {
            if (!f.empty() && std::string(c.name).find(f) == std::string::npos) continue;
            if (ImGui::Selectable(c.name)) {
                c.run();
                app.cmdPaletteFilter[0] = '\0';
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::EndPopup();
    }
}

void RenderShell(AppState& app, ID3D12GraphicsCommandList* cmdList) {
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->WorkPos);
    ImGui::SetNextWindowSize(vp->WorkSize);
    ImGui::SetNextWindowViewport(vp->ID);

    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::Begin("##MainShell", nullptr,
                 ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse |
                 ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                 ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNavFocus |
                 ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar(3);

    const float totalW = vp->WorkSize.x;
    const float totalH = vp->WorkSize.y;
    const float bodyH  = std::max(120.0f, totalH - 38.0f - 24.0f);

    if (ImGui::GetIO().KeyCtrl && ImGui::GetIO().KeyShift && ImGui::IsKeyPressed(ImGuiKey_P)) {
        app.showCommandPalette = true;
    }

    RenderTopBar(app, totalW);

    // Ana govde: Activity Bar | Sidebar | Center + Bottom Panel
    ImGui::SetCursorPos(ImVec2(0.0f, 38.0f));
    RenderActivityBar(app, bodyH);

    float centerX = 48.0f;
    if (app.showSidebar) {
        ImGui::SetCursorPos(ImVec2(48.0f, 38.0f));
        RenderSidebar(app, bodyH);
        centerX += 236.0f;
    }

    const float centerW = std::max(240.0f, totalW - centerX);
    const float bottomH = app.showBottomPanel ? 168.0f : 0.0f;
    const float workH   = std::max(140.0f, bodyH - bottomH);

    // Orta alan (Tab Bar + Breadcrumbs + Editor / Tool Canvas).
    ImGui::SetCursorPos(ImVec2(centerX, 38.0f));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::Palette::BgEditor);
    ImGui::BeginChild("##CenterWorkspace", ImVec2(centerW, workH), false,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

    // Sekme cubugu (Code tab'leri + hizli arac sekmeleri).
    if (ImGui::BeginTabBar("##EditorTabBar", ImGuiTabBarFlags_Reorderable)) {
        for (int i = 0; i < static_cast<int>(app.tabs.size()); ++i) {
            std::string label = app.tabs[i].title + (app.tabs[i].ed.IsDirty() ? " *" : "");
            bool open = true;
            if (ImGui::BeginTabItem((label + "###Tab" + std::to_string(i)).c_str(),
                                    app.tabs.size() > 1 ? &open : nullptr)) {
                app.activeTab = i;
                ImGui::EndTabItem();
            }
            if (!open && app.tabs.size() > 1) {
                app.tabs.erase(app.tabs.begin() + i);
                if (app.activeTab >= static_cast<int>(app.tabs.size())) {
                    app.activeTab = static_cast<int>(app.tabs.size()) - 1;
                }
                --i;
            }
        }
        ImGui::EndTabBar();
    }

    // Gorunum modu cubugu / Breadcrumbs.
    ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::Palette::BgEditor);
    ImGui::BeginChild("##Breadcrumbs", ImVec2(centerW, 24.0f), false, ImGuiWindowFlags_NoScrollbar);
    if (app.activeCenterMode == 0 && app.activeTab >= 0 && app.activeTab < static_cast<int>(app.tabs.size())) {
        ImGui::TextColored(theme::Palette::TextMuted, "  boost_4_0  >  %s", app.tabs[app.activeTab].fullPath.c_str());
    } else if (app.activeCenterMode == 1) {
        ImGui::TextColored(theme::Palette::TextMuted, "  boost_4_0  >  3D Asset Viewport (DX12 + ImGuizmo)");
    } else if (app.activeCenterMode == 2) {
        ImGui::TextColored(theme::Palette::TextMuted, "  boost_4_0  >  Media Preview & Player");
    } else if (app.activeCenterMode == 3) {
        ImGui::TextColored(theme::Palette::TextMuted, "  boost_4_0  >  Node Pipeline Editor");
    } else if (app.activeCenterMode == 4) {
        ImGui::TextColored(theme::Palette::TextMuted, "  boost_4_0  >  ImPlot Telemetry");
    } else if (app.activeCenterMode == 5) {
        ImGui::TextColored(theme::Palette::TextMuted, "  boost_4_0  >  Supabase & Community Libraries");
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    const ImVec2 contentAvail = ImGui::GetContentRegionAvail();
    if (app.activeCenterMode == 0 && app.activeTab >= 0 && app.activeTab < static_cast<int>(app.tabs.size())) {
        editor::EditorAction action = editor::EditorAction::None;
        app.tabs[app.activeTab].ed.Render("##ActiveCodeEditor", contentAvail, app.bcs, app.fonts.code, action);
        switch (action) {
            case editor::EditorAction::BuildAndRun:    TriggerBuildTarget(app, "Start"); break;
            case editor::EditorAction::BuildExe:       TriggerBuildTarget(app, "EXE"); break;
            case editor::EditorAction::BuildDll:       TriggerBuildTarget(app, "DLL"); break;
            case editor::EditorAction::BuildBib:       TriggerBuildTarget(app, "BIB"); break;
            case editor::EditorAction::BuildCmd:       TriggerBuildTarget(app, "CMD"); break;
            case editor::EditorAction::BuildBash:      TriggerBuildTarget(app, "Bash"); break;
            case editor::EditorAction::CommandPalette: app.showCommandPalette = true; break;
            case editor::EditorAction::SaveFile:       SaveActiveTab(app); break;
            case editor::EditorAction::GoToDefinition: {
                const std::string sym = app.tabs[app.activeTab].ed.GetWordUnderCursor();
                AppendLog(app.outputLines, app.logMutex, "[NAV] Go to Definition: " + sym);
                break;
            }
            default: break;
        }
    } else if (app.activeCenterMode == 1) {
        app.viewport3d.Render(app.dx12, cmdList, contentAvail);
    } else if (app.activeCenterMode == 2) {
        app.mediaPanel.Render(app.dx12, app.bcs);
    } else if (app.activeCenterMode == 3) {
        app.nodePanel.Render([&app]() { TriggerBuildTarget(app, "Start"); });
    } else if (app.activeCenterMode == 4) {
        app.telemetry.Render();
    } else if (app.activeCenterMode == 5) {
        app.supabase.Render();
    }

    ImGui::EndChild();
    ImGui::PopStyleColor();

    if (app.showBottomPanel) {
        ImGui::SetCursorPos(ImVec2(centerX, 38.0f + workH));
        RenderBottomPanel(app, centerW, bottomH);
    }

    ImGui::SetCursorPos(ImVec2(0.0f, totalH - 24.0f));
    RenderStatusBar(app, totalW);

    RenderCommandPalette(app);
    app.supabase.RenderUpdateModal();

    ImGui::End();
}

} // namespace

int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE /*hPrevInstance*/, LPSTR /*lpCmdLine*/, int /*nCmdShow*/) {
    // Komut satiri bayraklarini ayristir: --self-test ve --screenshot <out.bmp>
    bool selfTest = false;
    std::wstring screenshotPath;
    int argc = 0;
    if (LPWSTR* argv = ::CommandLineToArgvW(::GetCommandLineW(), &argc)) {
        for (int i = 1; i < argc; ++i) {
            if (wcscmp(argv[i], L"--self-test") == 0) {
                selfTest = true;
            } else if (wcscmp(argv[i], L"--screenshot") == 0 && i + 1 < argc) {
                screenshotPath = argv[++i];
            }
        }
        ::LocalFree(argv);
    }

    // PerMonitorV2 DPI ve COM baslatma.
    ImGui_ImplWin32_EnableDpiAwareness();
    ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    NFD_Init();

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_CLASSDC;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInstance;
    wc.hCursor = ::LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"BoostIDE40WindowClass";
    ::RegisterClassExW(&wc);

    const DWORD style = WS_OVERLAPPEDWINDOW;
    HWND hwnd = ::CreateWindowW(wc.lpszClassName, L"Boost IDE 4.0 — Dark Modern", style,
                                CW_USEDEFAULT, CW_USEDEFAULT, 1400, 860,
                                nullptr, nullptr, hInstance, nullptr);
    if (!hwnd) {
        NFD_Quit();
        ::CoUninitialize();
        return 1;
    }

    ApplyDwmDarkModernChrome(hwnd);

    AppState app;
    g_app = &app;

    RECT rc{};
    ::GetClientRect(hwnd, &rc);
    const uint32_t initW = static_cast<uint32_t>(std::max<LONG>(1, rc.right - rc.left));
    const uint32_t initH = static_cast<uint32_t>(std::max<LONG>(1, rc.bottom - rc.top));

    std::string initErr;
    if (!app.dx12.Initialize(hwnd, initW, initH, initErr)) {
        if (!selfTest) {
            ::MessageBoxW(hwnd, bcs::BcsBridge::Utf8ToWide(initErr).c_str(), L"BoostIDE DX12 Hatasi", MB_ICONERROR);
        }
        ::DestroyWindow(hwnd);
        NFD_Quit();
        ::CoUninitialize();
        return 2;
    }

    // ImGui 1.93.0 + ImPlot + FreeType kurulumu.
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImPlot::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable | ImGuiConfigFlags_NavEnableKeyboard;
    io.IniFilename = nullptr; // Diski kirletme.

    const float dpiScale = ImGui_ImplWin32_GetDpiScaleForHwnd(hwnd);
    theme::ApplyDarkModernStyle(dpiScale);
    app.fonts = theme::LoadFontsWithFreeType(dpiScale);

    ImGui_ImplWin32_Init(hwnd);

    // ImGui 1.93.0 exact ImGui_ImplDX12_InitInfo (callback-based SRV heap allocator).
    ImGui_ImplDX12_InitInfo dxInit{};
    dxInit.Device            = app.dx12.GetDevice();
    dxInit.CommandQueue      = app.dx12.GetCommandQueue();
    dxInit.NumFramesInFlight = static_cast<int>(dx12::Dx12Context::kNumFramesInFlight);
    dxInit.RTVFormat         = DXGI_FORMAT_R8G8B8A8_UNORM;
    dxInit.DSVFormat         = DXGI_FORMAT_UNKNOWN;
    dxInit.UserData          = &app.dx12;
    dxInit.SrvDescriptorHeap = app.dx12.GetSrvHeap();
    dxInit.SrvDescriptorAllocFn = [](ImGui_ImplDX12_InitInfo* info,
                                     D3D12_CPU_DESCRIPTOR_HANDLE* outCpu,
                                     D3D12_GPU_DESCRIPTOR_HANDLE* outGpu) {
        static_cast<dx12::Dx12Context*>(info->UserData)->AllocSrvDescriptor(outCpu, outGpu);
    };
    dxInit.SrvDescriptorFreeFn = [](ImGui_ImplDX12_InitInfo* info,
                                    D3D12_CPU_DESCRIPTOR_HANDLE cpu,
                                    D3D12_GPU_DESCRIPTOR_HANDLE gpu) {
        static_cast<dx12::Dx12Context*>(info->UserData)->FreeSrvDescriptor(cpu, gpu);
    };

    if (!ImGui_ImplDX12_Init(&dxInit)) {
        app.dx12.Shutdown();
        ImPlot::DestroyContext();
        ImGui::DestroyContext();
        ::DestroyWindow(hwnd);
        NFD_Quit();
        ::CoUninitialize();
        return 3;
    }

    // Alt sistemleri baslat.
    app.bcs.Initialize();
    std::string vpErr;
    const bool vpOk = app.viewport3d.Initialize(app.dx12, vpErr);
    app.nodePanel.Initialize();
    app.supabase.Initialize(/*autoCheckUpdates=*/!(selfTest || !screenshotPath.empty()));
    InitDefaultTabs(app);

    AppendLog(app.outputLines, app.logMutex, "[OK] DirectX 12 Adapter: " + app.dx12.GetAdapterName());
    AppendLog(app.outputLines, app.logMutex, std::string("[OK] D3D12.dll=") + (app.dx12.HasD3D12Dll() ? "OK" : "MISSING") +
              " D3D12Core.dll=" + (app.dx12.HasD3D12CoreDll() ? "OK" : "MISSING") +
              " D3DCompiler_47.dll=" + (app.dx12.HasD3DCompiler47Dll() ? "OK" : "MISSING"));
    AppendLog(app.outputLines, app.logMutex, "[OK] " + app.bcs.GetStatusText());
    if (vpOk) {
        AppendLog(app.outputLines, app.logMutex, "[OK] 3D Viewport: " + app.viewport3d.GetShaderStatus());
    } else {
        AppendLog(app.outputLines, app.logMutex, "[WARN] 3D Viewport hatasi: " + vpErr);
    }
    AppendLog(app.terminalLines, app.logMutex, "Boost IDE 4.0 Terminal — Hazir. Komut yazip Enter'a bas.");

    ::ShowWindow(hwnd, selfTest ? SW_HIDE : SW_SHOW);
    ::UpdateWindow(hwnd);

    const int maxFrames = selfTest ? 4 : (!screenshotPath.empty() ? 6 : 0);
    int renderedFrames = 0;
    bool screenshotOk = true;
    const float clearColor[4] = { 0.094f, 0.094f, 0.094f, 1.0f };

    auto prevTime = std::chrono::steady_clock::now();

    while (app.running) {
        MSG msg{};
        while (::PeekMessageW(&msg, nullptr, 0U, 0U, PM_REMOVE)) {
            ::TranslateMessage(&msg);
            ::DispatchMessageW(&msg);
            if (msg.message == WM_QUIT) app.running = false;
        }
        if (!app.running) break;

        if (app.pendingWidth > 0 && app.pendingHeight > 0) {
            app.dx12.Resize(app.pendingWidth, app.pendingHeight);
            app.pendingWidth = app.pendingHeight = 0;
        }

        const auto now = std::chrono::steady_clock::now();
        const float dt = std::clamp(std::chrono::duration<float>(now - prevTime).count(), 0.001f, 0.25f);
        prevTime = now;
        app.telemetry.RecordFrame(dt);
        app.supabase.PollAsyncResults();

        ImGui_ImplDX12_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();
        ImGuizmo::BeginFrame();

        ID3D12GraphicsCommandList* cmdList = app.dx12.BeginFrame(clearColor);
        RenderShell(app, cmdList);
        ImGui::Render();
        app.dx12.BindBackBufferTarget(cmdList);
        ImGui_ImplDX12_RenderDrawData(ImGui::GetDrawData(), cmdList);
        app.dx12.EndFrame(/*vsync=*/!selfTest && screenshotPath.empty());

        ++renderedFrames;
        if (maxFrames > 0 && renderedFrames >= maxFrames) {
            if (!screenshotPath.empty()) {
                std::string capErr;
                screenshotOk = app.dx12.CaptureBackBufferToBmp(screenshotPath, capErr);
            }
            break;
        }
    }

    // Kapanistan once gercek durum bayraklarini sakla.
    const bool bcsWasLoaded   = app.bcs.IsDllLoaded();
    const bool d3d12Ok        = app.dx12.HasD3D12Dll();
    const bool d3d12CoreOk    = app.dx12.HasD3D12CoreDll();
    const bool d3dc47Ok       = app.dx12.HasD3DCompiler47Dll();

    // Temiz deterministik kapanis (RAII + GPU fence bekleme).
    app.dx12.WaitForGpu();
    app.mediaPanel.Shutdown(app.dx12);
    app.viewport3d.Shutdown(&app.dx12);
    app.nodePanel.Shutdown();
    app.bcs.Shutdown();

    ImGui_ImplDX12_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImPlot::DestroyContext();
    ImGui::DestroyContext();
    app.dx12.Shutdown();

    ::DestroyWindow(hwnd);
    ::UnregisterClassW(wc.lpszClassName, hInstance);
    NFD_Quit();
    ::CoUninitialize();
    g_app = nullptr;

    if (selfTest) {
        std::ofstream rep("boost_ide_self_test.log", std::ios::trunc);
        rep << "BoostIDE-4.0 self-test frames=" << renderedFrames
            << " D3D12=" << d3d12Ok
            << " D3D12Core=" << d3d12CoreOk
            << " D3DCompiler47=" << d3dc47Ok
            << " bcs=" << bcsWasLoaded
            << " shader=" << vpOk << "\n";
        return (renderedFrames == 4 && d3d12Ok && d3d12CoreOk && d3dc47Ok && bcsWasLoaded && vpOk) ? 0 : 4;
    }
    return screenshotOk ? 0 : 5;
}
