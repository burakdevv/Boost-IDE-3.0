/**
 * @file    ide_main.cpp
 * @module  BoostIDE.App
 * @purpose Boost 5.0 icin VS Code Dark Modern tasarimli, DirectX 12 + Dear ImGui 1.93.0
 *          (Docking + FreeType) tabanli masaustu gelistirme ortami.
 *          AMD Ryzen 5 5600 + Radeon RX 580 (8 GB VRAM, CUDA YOK) hedeflidir.
 * @note    Yalnizca E-posta + Parola Supabase kimlik dogrulamasi (packs.dll) icerir.
 */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dwmapi.h>
#include <psapi.h>
#include <shellapi.h>
#include <d3d12.h>
#include <dxgi1_5.h>
#include <wrl/client.h>

#include <imgui.h>
#include <imgui_freetype.h>
#include <implot.h>
#include <ImGuizmo.h>
#include <imgui-node-editor/imgui_node_editor.h>
#include <nfd.h>
#include <nlohmann/json.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include "imgui_impl_win32.h"
#include "imgui_impl_dx12.h"
#include "b5_api.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace {

using Microsoft::WRL::ComPtr;
using nlohmann::json;
namespace ed = ax::NodeEditor;

// ============================================================================
// 0. Yardimci Metin ve Dosya Islemleri
// ============================================================================

/// @brief WIN32 alt sisteminde --self-test / --screenshot cikti mesajlarini stdout'a yazar.
void PrintStdout(const char* fmt, ...) {
    char buf[2048]{};
    va_list args;
    va_start(args, fmt);
    const int n = std::vsnprintf(buf, sizeof(buf) - 1, fmt, args);
    va_end(args);
    if (n <= 0) {
        return;
    }
    HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    if (hOut && hOut != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(hOut, buf, static_cast<DWORD>(n), &written, nullptr);
    } else {
        OutputDebugStringA(buf);
    }
}

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) { return {}; }
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    if (n <= 1) { return {}; }
    std::wstring w(static_cast<size_t>(n - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
    return w;
}

std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) { return {}; }
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (n <= 1) { return {}; }
    std::string s(static_cast<size_t>(n - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, s.data(), n, nullptr, nullptr);
    return s;
}

std::filesystem::path GetExeDir() {
    wchar_t buf[MAX_PATH]{};
    GetModuleFileNameW(nullptr, buf, MAX_PATH);
    return std::filesystem::path(buf).parent_path();
}

std::string ResolveConfigPath() {
    const auto exeDir = GetExeDir();
    const std::array<std::filesystem::path, 4> candidates = {
        exeDir / "cli-wenitor.config",
        exeDir / "config" / "cli-wenitor.config",
        exeDir.parent_path() / "config" / "cli-wenitor.config",
        std::filesystem::path("C:/Boost/boost_5_0/config/cli-wenitor.config")
    };
    for (const auto& c : candidates) {
        if (std::filesystem::exists(c)) {
            return WideToUtf8(c.wstring());
        }
    }
    return "cli-wenitor.config";
}

std::string ReadTextFile(const std::filesystem::path& p) {
    std::ifstream ifs(p, std::ios::binary);
    if (!ifs) { return {}; }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return oss.str();
}

bool WriteTextFile(const std::filesystem::path& p, const std::string& content) {
    std::error_code ec;
    if (p.has_parent_path()) {
        std::filesystem::create_directories(p.parent_path(), ec);
    }
    std::ofstream ofs(p, std::ios::binary | std::ios::trunc);
    if (!ofs) { return false; }
    ofs.write(content.data(), static_cast<std::streamsize>(content.size()));
    return static_cast<bool>(ofs);
}

double QueryProcessMemoryMB() {
    PROCESS_MEMORY_COUNTERS_EX pmc{};
    pmc.cb = sizeof(pmc);
    if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof(pmc))) {
        return static_cast<double>(pmc.WorkingSetSize) / (1024.0 * 1024.0);
    }
    return 0.0;
}

std::string LowerAscii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

// ============================================================================
// 1. VS Code Dark Modern Renk Paleti ve Tema (Sifir Neon / Sifir Glow)
// ============================================================================
namespace Theme {

static constexpr ImU32 kColTitleBar     = IM_COL32(0x18, 0x18, 0x18, 0xFF);
static constexpr ImU32 kColActivityBar  = IM_COL32(0x18, 0x18, 0x18, 0xFF);
static constexpr ImU32 kColSideBar      = IM_COL32(0x18, 0x18, 0x18, 0xFF);
static constexpr ImU32 kColEditorBg     = IM_COL32(0x1F, 0x1F, 0x1F, 0xFF);
static constexpr ImU32 kColMinimapBg    = IM_COL32(0x1B, 0x1B, 0x1B, 0xFF);
static constexpr ImU32 kColPanelBg      = IM_COL32(0x18, 0x18, 0x18, 0xFF);
static constexpr ImU32 kColElevated     = IM_COL32(0x25, 0x25, 0x26, 0xFF);
static constexpr ImU32 kColActiveLine   = IM_COL32(0x28, 0x28, 0x28, 0xFF);
static constexpr ImU32 kColHover        = IM_COL32(0x2A, 0x2D, 0x2E, 0xFF);
static constexpr ImU32 kColBorder       = IM_COL32(0x2B, 0x2B, 0x2B, 0xFF);
static constexpr ImU32 kColBorderStrong = IM_COL32(0x3C, 0x3C, 0x3C, 0xFF);
static constexpr ImU32 kColAccent       = IM_COL32(0x00, 0x78, 0xD4, 0xFF);
static constexpr ImU32 kColAccentHover  = IM_COL32(0x1C, 0x8A, 0xE6, 0xFF);
static constexpr ImU32 kColText         = IM_COL32(0xCC, 0xCC, 0xCC, 0xFF);
static constexpr ImU32 kColTextBright   = IM_COL32(0xE8, 0xE8, 0xE8, 0xFF);
static constexpr ImU32 kColTextMuted    = IM_COL32(0x8B, 0x94, 0x9E, 0xFF);
static constexpr ImU32 kColLineNum      = IM_COL32(0x6E, 0x76, 0x81, 0xFF);
static constexpr ImU32 kColSuccess      = IM_COL32(0x3F, 0xB9, 0x50, 0xFF);
static constexpr ImU32 kColWarning      = IM_COL32(0xD2, 0x99, 0x22, 0xFF);
static constexpr ImU32 kColError        = IM_COL32(0xF8, 0x51, 0x49, 0xFF);

ImVec4 HexVec4(uint32_t rgb, float a = 1.0f) {
    return ImVec4(
        static_cast<float>((rgb >> 16) & 0xFF) / 255.0f,
        static_cast<float>((rgb >> 8) & 0xFF) / 255.0f,
        static_cast<float>(rgb & 0xFF) / 255.0f,
        a
    );
}

ImU32 TokenColor(uint32_t kind) {
    switch (static_cast<B5TokenKind>(kind)) {
        case B5_TOK_COMMAND: return IM_COL32(0x56, 0x9C, 0xD6, 0xFF); // Mavi komut
        case B5_TOK_FN:      return IM_COL32(0xDC, 0xDC, 0xAA, 0xFF); // Yumusak sari fonksiyon
        case B5_TOK_STR:     return IM_COL32(0xCE, 0x91, 0x78, 0xFF); // Terracotta metin
        case B5_TOK_NUM:     return IM_COL32(0xB5, 0xCE, 0xA8, 0xFF); // Yesilimsi sayi
        case B5_TOK_COMMENT: return IM_COL32(0x6A, 0x99, 0x55, 0xFF); // Yorum yesili
        case B5_TOK_UI:      return IM_COL32(0x4E, 0xC9, 0xB0, 0xFF); // Turkuaz UI/3D
        case B5_TOK_SPECIAL: return IM_COL32(0xC5, 0x86, 0xC0, 0xFF); // Yumusak mor ozel
        case B5_TOK_COLOR:   return IM_COL32(0x9C, 0xDC, 0xFE, 0xFF); // Hex renk literali
        case B5_TOK_IDENT:   return IM_COL32(0xD4, 0xD4, 0xD4, 0xFF); // Tanimlayici
        case B5_TOK_PUNCT:   return IM_COL32(0x9C, 0xA3, 0xAF, 0xFF); // Noktalama
        default:             return kColText;
    }
}

bool TryParseHexColor(std::string_view tok, ImU32& outCol) {
    if (tok.size() < 4 || tok[0] != '#') { return false; }
    auto hexVal = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    const std::string_view h = tok.substr(1);
    if (h.size() == 3) {
        int r = hexVal(h[0]), g = hexVal(h[1]), b = hexVal(h[2]);
        if (r < 0 || g < 0 || b < 0) return false;
        outCol = IM_COL32(r * 17, g * 17, b * 17, 255);
        return true;
    }
    if (h.size() == 6 || h.size() == 8) {
        uint32_t vals[8]{};
        for (size_t i = 0; i < h.size(); ++i) {
            int v = hexVal(h[i]);
            if (v < 0) return false;
            vals[i] = static_cast<uint32_t>(v);
        }
        uint32_t r = (vals[0] << 4) | vals[1];
        uint32_t g = (vals[2] << 4) | vals[3];
        uint32_t b = (vals[4] << 4) | vals[5];
        uint32_t a = (h.size() == 8) ? ((vals[6] << 4) | vals[7]) : 255u;
        outCol = IM_COL32(r, g, b, a);
        return true;
    }
    return false;
}

void ApplyVsCodeDarkModern() {
    ImGuiStyle& s = ImGui::GetStyle();
    s.WindowRounding    = 0.0f;
    s.ChildRounding     = 4.0f;
    s.FrameRounding     = 4.0f;
    s.PopupRounding     = 6.0f;
    s.ScrollbarRounding = 4.0f;
    s.GrabRounding      = 4.0f;
    s.TabRounding       = 0.0f;
    s.WindowBorderSize  = 1.0f;
    s.ChildBorderSize   = 0.0f;
    s.PopupBorderSize   = 1.0f;
    s.FrameBorderSize   = 0.0f;
    s.WindowPadding     = ImVec2(8.0f, 8.0f);
    s.FramePadding      = ImVec2(8.0f, 5.0f);
    s.ItemSpacing       = ImVec2(8.0f, 6.0f);
    s.ItemInnerSpacing  = ImVec2(6.0f, 4.0f);
    s.ScrollbarSize     = 11.0f;
    s.IndentSpacing     = 16.0f;

    ImVec4* c = s.Colors;
    c[ImGuiCol_Text]                  = HexVec4(0xCCCCCC);
    c[ImGuiCol_TextDisabled]          = HexVec4(0x6E7681);
    c[ImGuiCol_WindowBg]              = HexVec4(0x1F1F1F);
    c[ImGuiCol_ChildBg]               = HexVec4(0x181818);
    c[ImGuiCol_PopupBg]               = HexVec4(0x252526, 0.99f);
    c[ImGuiCol_Border]                = HexVec4(0x2B2B2B);
    c[ImGuiCol_BorderShadow]          = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_FrameBg]               = HexVec4(0x2A2A2A);
    c[ImGuiCol_FrameBgHovered]        = HexVec4(0x323232);
    c[ImGuiCol_FrameBgActive]         = HexVec4(0x383838);
    c[ImGuiCol_TitleBg]               = HexVec4(0x181818);
    c[ImGuiCol_TitleBgActive]         = HexVec4(0x181818);
    c[ImGuiCol_TitleBgCollapsed]      = HexVec4(0x181818);
    c[ImGuiCol_MenuBarBg]             = HexVec4(0x181818);
    c[ImGuiCol_ScrollbarBg]           = HexVec4(0x181818, 0.6f);
    c[ImGuiCol_ScrollbarGrab]         = HexVec4(0x424242, 0.8f);
    c[ImGuiCol_ScrollbarGrabHovered]  = HexVec4(0x555555);
    c[ImGuiCol_ScrollbarGrabActive]   = HexVec4(0x686868);
    c[ImGuiCol_CheckMark]             = HexVec4(0x0078D4);
    c[ImGuiCol_SliderGrab]            = HexVec4(0x0078D4);
    c[ImGuiCol_SliderGrabActive]      = HexVec4(0x1C8AE6);
    c[ImGuiCol_Button]                = HexVec4(0x2B2D30);
    c[ImGuiCol_ButtonHovered]         = HexVec4(0x383B40);
    c[ImGuiCol_ButtonActive]          = HexVec4(0x0078D4);
    c[ImGuiCol_Header]                = HexVec4(0x2A2D2E);
    c[ImGuiCol_HeaderHovered]         = HexVec4(0x323639);
    c[ImGuiCol_HeaderActive]          = HexVec4(0x04395E);
    c[ImGuiCol_Separator]             = HexVec4(0x2B2B2B);
    c[ImGuiCol_SeparatorHovered]      = HexVec4(0x0078D4);
    c[ImGuiCol_SeparatorActive]       = HexVec4(0x0078D4);
    c[ImGuiCol_ResizeGrip]            = HexVec4(0x2B2B2B, 0.4f);
    c[ImGuiCol_ResizeGripHovered]     = HexVec4(0x0078D4, 0.7f);
    c[ImGuiCol_ResizeGripActive]      = HexVec4(0x0078D4);
    c[ImGuiCol_Tab]                   = HexVec4(0x181818);
    c[ImGuiCol_TabHovered]            = HexVec4(0x252526);
    c[ImGuiCol_TabSelected]           = HexVec4(0x1F1F1F);
    c[ImGuiCol_TabDimmed]             = HexVec4(0x181818);
    c[ImGuiCol_TabDimmedSelected]     = HexVec4(0x1F1F1F);
    c[ImGuiCol_TextSelectedBg]        = HexVec4(0x264F78, 0.75f);
    c[ImGuiCol_NavHighlight]          = HexVec4(0x0078D4);
    c[ImGuiCol_TableHeaderBg]         = HexVec4(0x202022);
    c[ImGuiCol_TableBorderStrong]     = HexVec4(0x2B2B2B);
    c[ImGuiCol_TableBorderLight]      = HexVec4(0x252527);
    c[ImGuiCol_TableRowBg]            = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_TableRowBgAlt]         = HexVec4(0xFFFFFF, 0.025f);
}

} // namespace Theme

// ============================================================================
// 2. DirectX 12 Renderer + Descriptor Allocator + Backbuffer BMP Yakalayici
// ============================================================================
namespace Dx12 {

static constexpr int kNumFramesInFlight = 3;
static constexpr int kNumBackBuffers    = 3;
static constexpr int kSrvHeapSize       = 128;

struct FrameContext {
    ComPtr<ID3D12CommandAllocator> allocator;
    UINT64                         fence_value = 0;
};

struct SrvAllocator {
    ComPtr<ID3D12DescriptorHeap> heap;
    D3D12_CPU_DESCRIPTOR_HANDLE  cpu_start{};
    D3D12_GPU_DESCRIPTOR_HANDLE  gpu_start{};
    UINT                         increment = 0;
    std::vector<int>             free_list;
    std::mutex                   mtx;

    bool Init(ID3D12Device* dev, UINT capacity) {
        D3D12_DESCRIPTOR_HEAP_DESC desc{};
        desc.Type           = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        desc.NumDescriptors = capacity;
        desc.Flags          = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        if (FAILED(dev->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&heap)))) {
            return false;
        }
        cpu_start = heap->GetCPUDescriptorHandleForHeapStart();
        gpu_start = heap->GetGPUDescriptorHandleForHeapStart();
        increment = dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        free_list.clear();
        free_list.reserve(capacity);
        for (int i = static_cast<int>(capacity) - 1; i >= 0; --i) {
            free_list.push_back(i);
        }
        return true;
    }

    void Alloc(D3D12_CPU_DESCRIPTOR_HANDLE* out_cpu, D3D12_GPU_DESCRIPTOR_HANDLE* out_gpu) {
        std::lock_guard<std::mutex> lk(mtx);
        if (free_list.empty()) {
            out_cpu->ptr = 0;
            out_gpu->ptr = 0;
            return;
        }
        const int idx = free_list.back();
        free_list.pop_back();
        out_cpu->ptr = cpu_start.ptr + static_cast<SIZE_T>(idx) * increment;
        out_gpu->ptr = gpu_start.ptr + static_cast<UINT64>(idx) * increment;
    }

    void Free(D3D12_CPU_DESCRIPTOR_HANDLE cpu_h, D3D12_GPU_DESCRIPTOR_HANDLE /*gpu_h*/) {
        std::lock_guard<std::mutex> lk(mtx);
        if (cpu_h.ptr < cpu_start.ptr || increment == 0) { return; }
        const int idx = static_cast<int>((cpu_h.ptr - cpu_start.ptr) / increment);
        free_list.push_back(idx);
    }

    void Reset() {
        heap.Reset();
        free_list.clear();
    }
};

struct UploadedTexture {
    ComPtr<ID3D12Resource>       resource;
    D3D12_CPU_DESCRIPTOR_HANDLE  cpu_srv{};
    D3D12_GPU_DESCRIPTOR_HANDLE  gpu_srv{};
    int                          width  = 0;
    int                          height = 0;
    bool                         valid  = false;
};

struct Context {
    ComPtr<ID3D12Device>              device;
    ComPtr<ID3D12DescriptorHeap>      rtv_heap;
    SrvAllocator                      srv_alloc;
    ComPtr<ID3D12CommandQueue>        cmd_queue;
    ComPtr<ID3D12GraphicsCommandList> cmd_list;
    ComPtr<ID3D12Fence>               fence;
    HANDLE                            fence_event = nullptr;
    UINT64                            fence_last_signaled = 0;
    HANDLE                            swap_waitable = nullptr;
    ComPtr<IDXGISwapChain3>           swap_chain;
    std::array<FrameContext, kNumFramesInFlight> frames{};
    std::array<ComPtr<ID3D12Resource>, kNumBackBuffers> rt_resources{};
    std::array<D3D12_CPU_DESCRIPTOR_HANDLE, kNumBackBuffers> rt_descriptors{};
    UINT                              frame_index = 0;
    UINT                              width  = 1440;
    UINT                              height = 900;
    bool                              swap_occluded = false;
    std::string                       adapter_name = "AMD Radeon RX 580";
    uint64_t                          vram_mb = 0;

    void WaitForLastSubmittedFrame() {
        if (!fence || !fence_event || !cmd_queue) { return; }
        FrameContext& fc = frames[frame_index % kNumFramesInFlight];
        UINT64 fv = fc.fence_value;
        if (fv == 0) { return; }
        fc.fence_value = 0;
        if (fence->GetCompletedValue() >= fv) { return; }
        fence->SetEventOnCompletion(fv, fence_event);
        WaitForSingleObject(fence_event, 5000);
    }

    void FlushGpu() {
        if (!cmd_queue || !fence || !fence_event) { return; }
        const UINT64 fv = ++fence_last_signaled;
        if (SUCCEEDED(cmd_queue->Signal(fence.Get(), fv))) {
            if (fence->GetCompletedValue() < fv) {
                fence->SetEventOnCompletion(fv, fence_event);
                WaitForSingleObject(fence_event, 5000);
            }
        }
    }

    void CreateRenderTargets() {
        const UINT rtv_inc = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        D3D12_CPU_DESCRIPTOR_HANDLE h = rtv_heap->GetCPUDescriptorHandleForHeapStart();
        for (UINT i = 0; i < kNumBackBuffers; ++i) {
            ComPtr<ID3D12Resource> bb;
            if (SUCCEEDED(swap_chain->GetBuffer(i, IID_PPV_ARGS(&bb)))) {
                device->CreateRenderTargetView(bb.Get(), nullptr, h);
                rt_resources[i] = bb;
                rt_descriptors[i] = h;
            }
            h.ptr += rtv_inc;
        }
    }

    void CleanupRenderTargets() {
        FlushGpu();
        for (auto& r : rt_resources) {
            r.Reset();
        }
    }

    bool Resize(UINT w, UINT h) {
        if (!swap_chain || w == 0 || h == 0) { return false; }
        width = w;
        height = h;
        CleanupRenderTargets();
        const HRESULT hr = swap_chain->ResizeBuffers(
            0, w, h, DXGI_FORMAT_UNKNOWN,
            DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT
        );
        if (FAILED(hr)) { return false; }
        CreateRenderTargets();
        return true;
    }

    bool Init(HWND hwnd, UINT init_w, UINT init_h) {
        width = init_w;
        height = init_h;

        ComPtr<IDXGIFactory4> factory;
        if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) {
            return false;
        }

        // Donanim adaptor sec (CUDA YOK; RX 580 gibi birincil donanim DX12 GPU tercih edilir)
        ComPtr<IDXGIAdapter1> chosen;
        for (UINT i = 0; ; ++i) {
            ComPtr<IDXGIAdapter1> ad;
            if (factory->EnumAdapters1(i, &ad) == DXGI_ERROR_NOT_FOUND) { break; }
            DXGI_ADAPTER_DESC1 desc{};
            ad->GetDesc1(&desc);
            if (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) { continue; }
            if (SUCCEEDED(D3D12CreateDevice(ad.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device)))) {
                chosen = ad;
                adapter_name = WideToUtf8(desc.Description);
                vram_mb = static_cast<uint64_t>(desc.DedicatedVideoMemory) / (1024ull * 1024ull);
                break;
            }
        }
        if (!device) {
            ComPtr<IDXGIAdapter> warp;
            if (FAILED(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp))) ||
                FAILED(D3D12CreateDevice(warp.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device)))) {
                return false;
            }
            adapter_name = "WARP Software DX12";
            vram_mb = 0;
        }

        D3D12_DESCRIPTOR_HEAP_DESC rtv_desc{};
        rtv_desc.Type           = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        rtv_desc.NumDescriptors = kNumBackBuffers;
        rtv_desc.Flags          = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
        if (FAILED(device->CreateDescriptorHeap(&rtv_desc, IID_PPV_ARGS(&rtv_heap)))) {
            return false;
        }

        if (!srv_alloc.Init(device.Get(), kSrvHeapSize)) {
            return false;
        }

        D3D12_COMMAND_QUEUE_DESC qdesc{};
        qdesc.Type  = D3D12_COMMAND_LIST_TYPE_DIRECT;
        qdesc.Flags = D3D12_COMMAND_QUEUE_FLAG_NONE;
        if (FAILED(device->CreateCommandQueue(&qdesc, IID_PPV_ARGS(&cmd_queue)))) {
            return false;
        }

        for (int i = 0; i < kNumFramesInFlight; ++i) {
            if (FAILED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
                                                      IID_PPV_ARGS(&frames[i].allocator)))) {
                return false;
            }
        }

        if (FAILED(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT,
                                             frames[0].allocator.Get(), nullptr,
                                             IID_PPV_ARGS(&cmd_list))) ||
            FAILED(cmd_list->Close())) {
            return false;
        }

        if (FAILED(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)))) {
            return false;
        }
        fence_event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (!fence_event) { return false; }

        DXGI_SWAP_CHAIN_DESC1 sd{};
        sd.BufferCount        = kNumBackBuffers;
        sd.Width              = init_w;
        sd.Height             = init_h;
        sd.Format             = DXGI_FORMAT_R8G8B8A8_UNORM;
        sd.Flags              = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;
        sd.BufferUsage        = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        sd.SampleDesc.Count   = 1;
        sd.SampleDesc.Quality = 0;
        sd.SwapEffect         = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        sd.AlphaMode          = DXGI_ALPHA_MODE_UNSPECIFIED;
        sd.Scaling            = DXGI_SCALING_STRETCH;
        sd.Stereo             = FALSE;

        ComPtr<IDXGISwapChain1> sc1;
        if (FAILED(factory->CreateSwapChainForHwnd(cmd_queue.Get(), hwnd, &sd, nullptr, nullptr, &sc1))) {
            return false;
        }
        if (FAILED(sc1.As(&swap_chain))) {
            return false;
        }
        swap_chain->SetMaximumFrameLatency(kNumFramesInFlight);
        swap_waitable = swap_chain->GetFrameLatencyWaitableObject();

        CreateRenderTargets();
        return true;
    }

    /// @brief RGBA8 piksel tamponunu gercek bir DX12 SRV dokusuna yukler (assets2d / assetsvideo onizleme).
    bool UploadTextureRgba8(const uint8_t* rgba, int w, int h, UploadedTexture& tex) {
        ReleaseTexture(tex);
        if (!rgba || w <= 0 || h <= 0 || !device || !cmd_queue) { return false; }

        D3D12_RESOURCE_DESC tdesc{};
        tdesc.Dimension        = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        tdesc.Width            = static_cast<UINT64>(w);
        tdesc.Height           = static_cast<UINT>(h);
        tdesc.DepthOrArraySize = 1;
        tdesc.MipLevels        = 1;
        tdesc.Format           = DXGI_FORMAT_R8G8B8A8_UNORM;
        tdesc.SampleDesc.Count = 1;
        tdesc.Layout           = D3D12_TEXTURE_LAYOUT_UNKNOWN;

        D3D12_HEAP_PROPERTIES default_hp{};
        default_hp.Type = D3D12_HEAP_TYPE_DEFAULT;
        if (FAILED(device->CreateCommittedResource(&default_hp, D3D12_HEAP_FLAG_NONE, &tdesc,
                                                   D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                   IID_PPV_ARGS(&tex.resource)))) {
            return false;
        }

        const UINT64 upload_pitch = (static_cast<UINT64>(w) * 4u + 255u) & ~255ull;
        const UINT64 upload_size  = upload_pitch * static_cast<UINT64>(h);

        D3D12_HEAP_PROPERTIES upload_hp{};
        upload_hp.Type = D3D12_HEAP_TYPE_UPLOAD;
        D3D12_RESOURCE_DESC udesc{};
        udesc.Dimension        = D3D12_RESOURCE_DIMENSION_BUFFER;
        udesc.Width            = upload_size;
        udesc.Height           = 1;
        udesc.DepthOrArraySize = 1;
        udesc.MipLevels        = 1;
        udesc.Format           = DXGI_FORMAT_UNKNOWN;
        udesc.SampleDesc.Count = 1;
        udesc.Layout           = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

        ComPtr<ID3D12Resource> upload_buf;
        if (FAILED(device->CreateCommittedResource(&upload_hp, D3D12_HEAP_FLAG_NONE, &udesc,
                                                   D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                   IID_PPV_ARGS(&upload_buf)))) {
            tex.resource.Reset();
            return false;
        }

        void* mapped = nullptr;
        D3D12_RANGE range{ 0, 0 };
        if (FAILED(upload_buf->Map(0, &range, &mapped))) {
            tex.resource.Reset();
            return false;
        }
        auto* dst = static_cast<uint8_t*>(mapped);
        for (int y = 0; y < h; ++y) {
            std::memcpy(dst + static_cast<size_t>(y) * upload_pitch,
                        rgba + static_cast<size_t>(y) * static_cast<size_t>(w) * 4u,
                        static_cast<size_t>(w) * 4u);
        }
        upload_buf->Unmap(0, nullptr);

        ComPtr<ID3D12CommandAllocator> tmp_alloc;
        ComPtr<ID3D12GraphicsCommandList> tmp_cl;
        if (FAILED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&tmp_alloc))) ||
            FAILED(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, tmp_alloc.Get(), nullptr, IID_PPV_ARGS(&tmp_cl)))) {
            tex.resource.Reset();
            return false;
        }

        D3D12_TEXTURE_COPY_LOCATION dst_loc{};
        dst_loc.pResource = tex.resource.Get();
        dst_loc.Type      = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        D3D12_TEXTURE_COPY_LOCATION src_loc{};
        src_loc.pResource                          = upload_buf.Get();
        src_loc.Type                               = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        src_loc.PlacedFootprint.Footprint.Format   = DXGI_FORMAT_R8G8B8A8_UNORM;
        src_loc.PlacedFootprint.Footprint.Width    = static_cast<UINT>(w);
        src_loc.PlacedFootprint.Footprint.Height   = static_cast<UINT>(h);
        src_loc.PlacedFootprint.Footprint.Depth    = 1;
        src_loc.PlacedFootprint.Footprint.RowPitch = static_cast<UINT>(upload_pitch);

        tmp_cl->CopyTextureRegion(&dst_loc, 0, 0, 0, &src_loc, nullptr);

        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type                   = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource   = tex.resource.Get();
        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
        barrier.Transition.StateAfter  = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        tmp_cl->ResourceBarrier(1, &barrier);
        tmp_cl->Close();

        ID3D12CommandList* lists[] = { tmp_cl.Get() };
        cmd_queue->ExecuteCommandLists(1, lists);
        FlushGpu();

        srv_alloc.Alloc(&tex.cpu_srv, &tex.gpu_srv);
        D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
        srv.Format                    = DXGI_FORMAT_R8G8B8A8_UNORM;
        srv.ViewDimension             = D3D12_SRV_DIMENSION_TEXTURE2D;
        srv.Shader4ComponentMapping   = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srv.Texture2D.MipLevels       = 1;
        device->CreateShaderResourceView(tex.resource.Get(), &srv, tex.cpu_srv);

        tex.width  = w;
        tex.height = h;
        tex.valid  = true;
        return true;
    }

    void ReleaseTexture(UploadedTexture& tex) {
        if (!tex.valid && !tex.resource) { return; }
        FlushGpu();
        if (tex.cpu_srv.ptr != 0) {
            srv_alloc.Free(tex.cpu_srv, tex.gpu_srv);
        }
        tex.resource.Reset();
        tex = UploadedTexture{};
    }

    /// @brief Gercek DX12 backbuffer icerigini 24-bit sikistirilmamis BMP olarak diske yazar.
    bool SaveBackBufferBmp(ID3D12Resource* bb, const std::string& out_path_utf8) {
        if (!bb || !device || !cmd_queue) { return false; }
        const D3D12_RESOURCE_DESC desc = bb->GetDesc();
        const UINT w = static_cast<UINT>(desc.Width);
        const UINT h = desc.Height;

        D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp{};
        UINT num_rows = 0;
        UINT64 row_bytes = 0;
        UINT64 total_bytes = 0;
        device->GetCopyableFootprints(&desc, 0, 1, 0, &fp, &num_rows, &row_bytes, &total_bytes);

        D3D12_HEAP_PROPERTIES rb_hp{};
        rb_hp.Type = D3D12_HEAP_TYPE_READBACK;
        D3D12_RESOURCE_DESC rb_desc{};
        rb_desc.Dimension        = D3D12_RESOURCE_DIMENSION_BUFFER;
        rb_desc.Width            = total_bytes;
        rb_desc.Height           = 1;
        rb_desc.DepthOrArraySize = 1;
        rb_desc.MipLevels        = 1;
        rb_desc.Format           = DXGI_FORMAT_UNKNOWN;
        rb_desc.SampleDesc.Count = 1;
        rb_desc.Layout           = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

        ComPtr<ID3D12Resource> rb;
        if (FAILED(device->CreateCommittedResource(&rb_hp, D3D12_HEAP_FLAG_NONE, &rb_desc,
                                                   D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                   IID_PPV_ARGS(&rb)))) {
            return false;
        }

        ComPtr<ID3D12CommandAllocator> ca;
        ComPtr<ID3D12GraphicsCommandList> cl;
        if (FAILED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&ca))) ||
            FAILED(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, ca.Get(), nullptr, IID_PPV_ARGS(&cl)))) {
            return false;
        }

        D3D12_RESOURCE_BARRIER b1{};
        b1.Type                   = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b1.Transition.pResource   = bb;
        b1.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
        b1.Transition.StateAfter  = D3D12_RESOURCE_STATE_COPY_SOURCE;
        b1.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        cl->ResourceBarrier(1, &b1);

        D3D12_TEXTURE_COPY_LOCATION src_loc{};
        src_loc.pResource = bb;
        src_loc.Type      = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        D3D12_TEXTURE_COPY_LOCATION dst_loc{};
        dst_loc.pResource       = rb.Get();
        dst_loc.Type            = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        dst_loc.PlacedFootprint = fp;
        cl->CopyTextureRegion(&dst_loc, 0, 0, 0, &src_loc, nullptr);

        D3D12_RESOURCE_BARRIER b2 = b1;
        b2.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
        b2.Transition.StateAfter  = D3D12_RESOURCE_STATE_PRESENT;
        cl->ResourceBarrier(1, &b2);
        cl->Close();

        ID3D12CommandList* lists[] = { cl.Get() };
        cmd_queue->ExecuteCommandLists(1, lists);
        FlushGpu();

        void* mapped = nullptr;
        D3D12_RANGE rd{ 0, static_cast<SIZE_T>(total_bytes) };
        if (FAILED(rb->Map(0, &rd, &mapped))) { return false; }

        const auto* src_base = static_cast<const uint8_t*>(mapped) + fp.Offset;
        const uint32_t bmp_row_bytes = (w * 3u + 3u) & ~3u;
        const uint32_t pixel_bytes = bmp_row_bytes * h;

        std::filesystem::path out_p(Utf8ToWide(out_path_utf8));
        std::error_code ec;
        if (out_p.has_parent_path()) {
            std::filesystem::create_directories(out_p.parent_path(), ec);
        }
        std::ofstream ofs(out_p, std::ios::binary | std::ios::trunc);
        if (!ofs) {
            D3D12_RANGE wr{ 0, 0 };
            rb->Unmap(0, &wr);
            return false;
        }

        BITMAPFILEHEADER bfh{};
        bfh.bfType    = 0x4D42;
        bfh.bfOffBits = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER);
        bfh.bfSize    = bfh.bfOffBits + pixel_bytes;

        BITMAPINFOHEADER bih{};
        bih.biSize        = sizeof(BITMAPINFOHEADER);
        bih.biWidth       = static_cast<LONG>(w);
        bih.biHeight      = static_cast<LONG>(h); // Pozitif: bottom-up BMP
        bih.biPlanes      = 1;
        bih.biBitCount    = 24;
        bih.biCompression = BI_RGB;
        bih.biSizeImage   = pixel_bytes;

        ofs.write(reinterpret_cast<const char*>(&bfh), sizeof(bfh));
        ofs.write(reinterpret_cast<const char*>(&bih), sizeof(bih));

        std::vector<uint8_t> row(bmp_row_bytes, 0);
        for (int y = static_cast<int>(h) - 1; y >= 0; --y) {
            const auto* srow = src_base + static_cast<size_t>(y) * fp.Footprint.RowPitch;
            for (UINT x = 0; x < w; ++x) {
                // Swapchain R8G8B8A8_UNORM -> BMP BGR
                row[x * 3 + 0] = srow[x * 4 + 2];
                row[x * 3 + 1] = srow[x * 4 + 1];
                row[x * 3 + 2] = srow[x * 4 + 0];
            }
            ofs.write(reinterpret_cast<const char*>(row.data()), static_cast<std::streamsize>(bmp_row_bytes));
        }

        D3D12_RANGE wr{ 0, 0 };
        rb->Unmap(0, &wr);
        return static_cast<bool>(ofs);
    }

    void Shutdown() {
        FlushGpu();
        if (swap_waitable) {
            CloseHandle(swap_waitable);
            swap_waitable = nullptr;
        }
        if (fence_event) {
            CloseHandle(fence_event);
            fence_event = nullptr;
        }
        for (auto& r : rt_resources) { r.Reset(); }
        swap_chain.Reset();
        fence.Reset();
        cmd_list.Reset();
        for (auto& f : frames) { f.allocator.Reset(); }
        cmd_queue.Reset();
        srv_alloc.Reset();
        rtv_heap.Reset();
        device.Reset();
    }
};

Context* g_dx_for_callbacks = nullptr;

void SrvAllocCallback(ImGui_ImplDX12_InitInfo* /*info*/,
                      D3D12_CPU_DESCRIPTOR_HANDLE* out_cpu,
                      D3D12_GPU_DESCRIPTOR_HANDLE* out_gpu) {
    if (g_dx_for_callbacks) {
        g_dx_for_callbacks->srv_alloc.Alloc(out_cpu, out_gpu);
    }
}

void SrvFreeCallback(ImGui_ImplDX12_InitInfo* /*info*/,
                     D3D12_CPU_DESCRIPTOR_HANDLE cpu_h,
                     D3D12_GPU_DESCRIPTOR_HANDLE gpu_h) {
    if (g_dx_for_callbacks) {
        g_dx_for_callbacks->srv_alloc.Free(cpu_h, gpu_h);
    }
}

} // namespace Dx12

// ============================================================================
// 3. Uygulama Veri Yapilari ve Varsayilan Dosyalar
// ============================================================================

enum class ActivityTab {
    Explorer  = 0,
    Physics3D = 1,
    Media     = 2,
    Nodes     = 3,
    Packs     = 4,
    Telemetry = 5
};

enum class BottomTab {
    Terminal = 0,
    Output   = 1,
    Problems = 2
};

struct EditorDocument {
    std::string                  name;
    std::string                  path;
    std::string                  text;
    bool                         dirty = false;
    bool                         tokens_dirty = true;
    int                          cursor_pos = 0;
    int                          cursor_line = 1;
    int                          cursor_col = 1;
    std::vector<B5SyntaxToken>   tokens;
    std::vector<B5OutlineSymbol> outline;
    B5CompileStats               compile_stats{};
};

struct PackItem {
    std::string name;
    std::string version;
    std::string category;
    std::string description;
    std::string download_url;
    std::string sha256;
};

struct LogEntry {
    std::string text;
    ImU32       color;
};

static const char* kDefaultYeniBst =
R"(// Boost 5.0 — Varsayilan Baslangic Modulu
// Derleme: EXE | DLL | BIB (cmd-runner-sdk.dll)

use core.runtime
use engine.dx12

set title = "Boost 5.0 IDE"
set accent = #0078D4
set fps_target = 60

screen MainWorkspace
    panel HeaderBar
        button BuildExe "EXE Olustur"
        button BuildDll "DLL Olustur"
        button BuildBib "BIB Olustur"

task bootstrap
    // RX 580 uzerinde dogrudan DirectX 12 kullanilir (CUDA YOK)
    let backend = dx12
    let gpu_ready = true
    show "Boost 5.0 calisma zamani hazir!"
    return 0

when BuildExe
    call bootstrap
    emit "dist_v5/win-x64/app.exe"
)";

static const char* kDefaultKup3dBst =
R"(// Boost 5.0 — 3B Fizik ve Kup Isin Izleme (Raycast) Ornegi
// Modul: boostide-physics.dll + 3d-frameworks-2d-frameworks.dll

use engine.physics
use engine.fw3d2d

set gravity = -9.81
set cube_color = #0078D4
set hit_color = #3FB950

buffer CubeMesh
    let kind = 0
    let segments = 1

shader SolidLit
    let target = dx12
    let cuda = false

task on_ray_hit
    show "Aferin! Kup isinla vuruldu."
    emit "impulse_bounce"
    return 1

when ViewportClick
    call on_ray_hit
)";

// ImGui InputText yeniden boyutlandirma ve imlec takip geri cagrisi
struct InputTextCbUserData {
    std::string* str = nullptr;
    int          cursor_pos = 0;
};

int EditorInputCallback(ImGuiInputTextCallbackData* data) {
    auto* ud = static_cast<InputTextCbUserData*>(data->UserData);
    if (data->EventFlag == ImGuiInputTextFlags_CallbackResize && ud && ud->str) {
        ud->str->resize(static_cast<size_t>(data->BufTextLen));
        data->Buf = ud->str->data();
    } else if (data->EventFlag == ImGuiInputTextFlags_CallbackAlways && ud) {
        ud->cursor_pos = data->CursorPos;
    }
    return 0;
}

// ============================================================================
// 4. Ana IDE Uygulamasi
// ============================================================================
struct IdeApp {
    Dx12::Context dx{};
    HWND          hwnd = nullptr;
    ImFont*       font_ui   = nullptr;
    ImFont*       font_bold = nullptr;
    ImFont*       font_code = nullptr;

    ActivityTab   active_tab  = ActivityTab::Explorer;
    BottomTab     bottom_tab  = BottomTab::Terminal;
    bool          show_bottom = true;
    bool          show_side   = true;
    bool          show_palette = false;
    bool          focus_palette_input = false;
    bool          is_turkish  = true;
    bool          running     = true;
    bool          ctx_menu_pending = false;

    std::string   config_path;
    std::string   status_toast = "Ready";
    float         toast_timer  = 0.0f;
    bool          nfd_initialized = false;

    // Belgeler
    std::vector<EditorDocument> docs;
    int                         active_doc = 0;
    float                       editor_scroll_y = 0.0f;
    bool                        request_select_all = false;
    bool                        minimap_dragging = false;

    // Komut Paleti
    char          palette_filter[128]{};
    int           palette_selected = 0;

    // Terminal / Output / Problems
    std::vector<LogEntry> terminal_log;
    std::vector<LogEntry> output_log;
    char                  terminal_cmd[512]{};
    bool                  shell_bash = false;
    std::atomic<bool>     cmd_busy{false};
    std::thread           cmd_thread;
    std::mutex            log_mtx;

    // 3B Fizik ve Kup Raycast Sandbox
    B5PhysWorldHandle     phys_world = nullptr;
    uint32_t              cube_body_id = 0;
    uint32_t              cube2_body_id = 0;
    glm::mat4             cube_model = glm::mat4(1.0f);
    ImGuizmo::OPERATION   gizmo_op = ImGuizmo::TRANSLATE;
    float                 cam_yaw   = 0.65f;
    float                 cam_pitch = 0.42f;
    float                 cam_dist  = 5.6f;
    float                 hit_banner_timer = 0.0f;
    int                   hit_count = 0;
    B5RayHit              last_hit{};
    bool                  phys_paused = false;
    std::vector<B5Vertex3D> mesh_verts;
    std::vector<uint32_t>   mesh_indices;

    // Medya Goruntuleyici (assets2d.dll + assetsvideo.dll)
    std::string           media_path;
    std::string           media_status = "No file loaded";
    B5ImageInfo           img_info{};
    B5MediaInfo           av_info{};
    Dx12::UploadedTexture media_tex{};
    bool                  media_is_video = false;
    bool                  media_is_audio = false;

    // Dugum Editoru (imgui-node-editor)
    ed::EditorContext*    node_ctx = nullptr;
    bool                  nodes_initialized = false;
    int                   node_preset = 0;

    // Supabase Paket Magazasi (packs.dll — E-posta + Parola ONLY)
    std::string           packs_status = "packs.dll idle";
    std::string           latest_release_ver;
    std::string           raw_packs_json;
    std::string           auth_email_signed_in;
    int32_t               last_http_status = 0;
    bool                  show_raw_json = false;
    char                  auth_email[160]{};
    char                  auth_pass[160]{};
    std::string           auth_message;
    bool                  auth_ok = false;
    std::vector<PackItem> pack_items;
    std::atomic<bool>     packs_busy{false};
    std::thread           packs_thread;
    std::mutex            packs_mtx;
    bool                  packs_auto_fetched = false;
    B5PackConfig          pack_cfg{};
    bool                  pack_cfg_ok = false;

    // Telemetri (ImPlot 1.1)
    static constexpr int  kHistLen = 120;
    std::array<float, kHistLen> hist_x{};
    std::array<float, kHistLen> hist_fps{};
    std::array<float, kHistLen> hist_ms{};
    std::array<float, kHistLen> hist_mb{};
    int                   hist_cursor = 0;
    float                 hist_accum = 0.0f;
    B5CpuFeatures         cpu_info{};
    B5D3D12Info           d3d12_probe{};
    B5MemoryStats         mem_stats{};
    float                 current_fps = 60.0f;
    double                current_mb  = 0.0;

    // ========================================================================
    // Baslatma ve Kapatma
    // ========================================================================
    void Init(HWND w, bool headless_mode) {
        hwnd = w;
        config_path = ResolveConfigPath();

        // Boost 5.0 cekirdek ve dil baslatma
        b5_boost_init();
        b5_langs_set("tr-TR");
        is_turkish = true;

        b5_arch64_detect_cpu(&cpu_info);
        b5_fw_probe_d3d12(&d3d12_probe);
        b5_mem_get_stats(&mem_stats);
        pack_cfg_ok = (b5_packs_load_config(config_path.c_str(), &pack_cfg) == B5_OK);

        // NFD diyalog altyapisi
        if (!headless_mode) {
            nfd_initialized = (NFD_Init() == NFD_OKAY);
        }

        // Varsayilan calisma alani dosyalari
        EditorDocument d1{};
        d1.name = "yeni.bst";
        d1.path = WideToUtf8((GetExeDir() / "yeni.bst").wstring());
        d1.text = kDefaultYeniBst;
        RefreshDocAnalysis(d1);

        EditorDocument d2{};
        d2.name = "kup_3d.bst";
        d2.path = WideToUtf8((GetExeDir() / "kup_3d.bst").wstring());
        d2.text = kDefaultKup3dBst;
        RefreshDocAnalysis(d2);

        EditorDocument d3{};
        d3.name = "cli-wenitor.config";
        d3.path = config_path;
        d3.text = ReadTextFile(std::filesystem::path(Utf8ToWide(config_path)));
        if (d3.text.empty()) {
            d3.text = "{\n  \"version\": \"5.0.0\",\n  \"default_lang\": \"tr-TR\"\n}\n";
        }
        RefreshDocAnalysis(d3);

        docs.push_back(std::move(d1));
        docs.push_back(std::move(d2));
        docs.push_back(std::move(d3));

        // 3B Fizik dunyasi (boostide-physics.dll) ve kup meshi (3d-frameworks-2d-frameworks.dll)
        InitPhysicsWorld();
        mesh_verts.resize(64);
        mesh_indices.resize(64);
        B5MeshInfo minfo{};
        if (b5_fw_gen_mesh(0, 1, mesh_verts.data(), static_cast<uint32_t>(mesh_verts.size()),
                           mesh_indices.data(), static_cast<uint32_t>(mesh_indices.size()), &minfo) == B5_OK) {
            mesh_verts.resize(minfo.vertex_count);
            mesh_indices.resize(minfo.index_count);
        }

        // Node Editor baglami (NodeEditor.json diske yazilmasin)
        ed::Config ncfg{};
        ncfg.SettingsFile = nullptr;
        node_ctx = ed::CreateEditor(&ncfg);

        // Telemetri gecmisini gercek ilk olcumlerle doldur
        current_mb = QueryProcessMemoryMB();
        for (int i = 0; i < kHistLen; ++i) {
            hist_x[i]   = static_cast<float>(i);
            hist_fps[i] = 60.0f;
            hist_ms[i]  = 16.67f;
            hist_mb[i]  = static_cast<float>(current_mb);
        }

        // Acilis loglari (gercek DLL ve donanim verileri)
        AppendTerminal("Boost 5.0 IDE initialized — DX12 hardware backend active (CUDA: OFF)", Theme::kColAccentHover);
        AppendTerminal("Adapter: " + dx.adapter_name + " (" + std::to_string(dx.vram_mb) + " MB VRAM)", Theme::kColText);
        if (cpu_info.brand[0]) {
            std::string brand(cpu_info.brand);
            while (!brand.empty() && (brand.back() == ' ' || brand.back() == '\t')) { brand.pop_back(); }
            AppendTerminal("CPU: " + brand + " | AVX2=" + (cpu_info.has_avx2 ? "YES" : "NO"), Theme::kColTextMuted);
        }
        AppendTerminal(pack_cfg_ok
            ? ("packs.dll config loaded: " + std::string(pack_cfg.supabase_url))
            : "packs.dll config not found",
            pack_cfg_ok ? Theme::kColSuccess : Theme::kColWarning);
        AppendOutput("[OK] All Boost 5.0 IDE modules ready.", Theme::kColSuccess);
        AppendOutput("[INFO] Language: " + std::string(b5_langs_current()) + " (" + std::to_string(b5_langs_count()) + " keys)", Theme::kColTextMuted);

        packs_status = pack_cfg_ok ? "Ready (cli-wenitor.config loaded)" : "Config missing";
    }

    void InitPhysicsWorld() {
        if (phys_world) {
            b5_phys_destroy(phys_world);
            phys_world = nullptr;
        }
        phys_world = b5_phys_create(-9.81f, 0.0f);
        // Statik zemin
        b5_phys_add_box(phys_world, { 0.0f, -0.5f, 0.0f }, { 8.0f, 0.5f, 8.0f }, 0.0f, 0.5f, 1u);
        // Ana dinamik kup
        cube_body_id = b5_phys_add_box(phys_world, { 0.0f, 1.35f, 0.0f }, { 0.65f, 0.65f, 0.65f }, 2.0f, 0.62f, 0u);
        // Ikincil hedef kup
        cube2_body_id = b5_phys_add_box(phys_world, { 2.0f, 0.9f, -1.2f }, { 0.45f, 0.45f, 0.45f }, 1.2f, 0.55f, 0u);
        cube_model = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 1.35f, 0.0f));
        last_hit = B5RayHit{};
        hit_banner_timer = 0.0f;
    }

    void Shutdown() {
        if (cmd_thread.joinable()) { cmd_thread.join(); }
        if (packs_thread.joinable()) { packs_thread.join(); }
        dx.ReleaseTexture(media_tex);
        b5_audio_stop();
        if (node_ctx) {
            ed::DestroyEditor(node_ctx);
            node_ctx = nullptr;
        }
        if (phys_world) {
            b5_phys_destroy(phys_world);
            phys_world = nullptr;
        }
        if (nfd_initialized) {
            NFD_Quit();
            nfd_initialized = false;
        }
        b5_boost_shutdown();
    }

    const char* Tr(const char* key, const char* fallback) const {
        const char* v = b5_langs_tr(key);
        if (v && v[0] && std::strcmp(v, key) != 0) {
            return v;
        }
        return fallback;
    }

    void ToggleLanguage() {
        is_turkish = !is_turkish;
        b5_langs_set(is_turkish ? "tr-TR" : "en-EN");
        SetToast(is_turkish ? "Dil: Türkçe (tr-TR.dll)" : "Language: English (en-EN.dll)");
        AppendOutput(std::string("[i18n] Active locale -> ") + b5_langs_current(), Theme::kColAccentHover);
    }

    void SetToast(const std::string& msg) {
        status_toast = msg;
        toast_timer = 3.5f;
    }

    void AppendTerminal(const std::string& line, ImU32 col = Theme::kColText) {
        std::lock_guard<std::mutex> lk(log_mtx);
        terminal_log.push_back({ line, col });
        if (terminal_log.size() > 400) {
            terminal_log.erase(terminal_log.begin(), terminal_log.begin() + 100);
        }
    }

    void AppendOutput(const std::string& line, ImU32 col = Theme::kColText) {
        std::lock_guard<std::mutex> lk(log_mtx);
        output_log.push_back({ line, col });
        if (output_log.size() > 400) {
            output_log.erase(output_log.begin(), output_log.begin() + 100);
        }
    }

    void RefreshDocAnalysis(EditorDocument& doc) {
        doc.tokens.resize(4096);
        const int32_t tcnt = b5_codes_tokenize(doc.text.data(), doc.text.size(),
                                               doc.tokens.data(), static_cast<int32_t>(doc.tokens.size()));
        if (tcnt >= 0) {
            doc.tokens.resize(static_cast<size_t>(tcnt));
        } else {
            doc.tokens.clear();
        }

        doc.outline.resize(128);
        const int32_t ocnt = b5_codes_extract_outline(doc.text.data(), doc.text.size(),
                                                      doc.outline.data(), static_cast<int32_t>(doc.outline.size()));
        if (ocnt >= 0) {
            doc.outline.resize(static_cast<size_t>(ocnt));
        } else {
            doc.outline.clear();
        }

        doc.compile_stats = B5CompileStats{};
        if (b5_codes_is_boost_ext(doc.name.c_str())) {
            b5_comp_analyze(doc.text.data(), doc.text.size(), &doc.compile_stats);
        }
        doc.tokens_dirty = false;
    }

    void UpdateCursorLineCol(EditorDocument& doc) {
        int line = 1, col = 1;
        const int lim = std::clamp(doc.cursor_pos, 0, static_cast<int>(doc.text.size()));
        for (int i = 0; i < lim; ++i) {
            if (doc.text[static_cast<size_t>(i)] == '\n') {
                ++line;
                col = 1;
            } else {
                ++col;
            }
        }
        doc.cursor_line = line;
        doc.cursor_col  = col;
    }

    // ========================================================================
    // Asenkron CMD / Bash Calistirici (compiler-cmd-runner.dll)
    // ========================================================================
    void RunCommandAsync(const std::string& cmd, bool use_bash) {
        if (cmd.empty() || cmd_busy.load()) { return; }
        if (cmd_thread.joinable()) { cmd_thread.join(); }
        cmd_busy.store(true);
        const std::string cwd = WideToUtf8(GetExeDir().wstring());
        AppendTerminal(std::string(use_bash ? "[bash] $ " : "[cmd] > ") + cmd, Theme::kColAccentHover);
        cmd_thread = std::thread([this, cmd, cwd, use_bash]() {
            std::string out_buf(32768, '\0');
            std::string err_buf(16384, '\0');
            B5CmdResult cr{};
            const int32_t rc = use_bash
                ? b5_cmd_run_bash(cmd.c_str(), cwd.c_str(), 15000u,
                                  out_buf.data(), out_buf.size(), err_buf.data(), err_buf.size(), &cr)
                : b5_cmd_run_shell(cmd.c_str(), cwd.c_str(), 15000u,
                                   out_buf.data(), out_buf.size(), err_buf.data(), err_buf.size(), &cr);
            auto emit_lines = [&](const std::string& s, ImU32 col) {
                std::istringstream iss(s);
                std::string ln;
                while (std::getline(iss, ln)) {
                    if (!ln.empty() && ln.back() == '\r') { ln.pop_back(); }
                    if (!ln.empty()) { AppendTerminal(ln, col); }
                }
            };
            if (rc == B5_OK) {
                if (cr.stdout_len > 0) {
                    out_buf.resize(cr.stdout_len);
                    emit_lines(out_buf, Theme::kColText);
                }
                if (cr.stderr_len > 0) {
                    err_buf.resize(cr.stderr_len);
                    emit_lines(err_buf, Theme::kColError);
                }
                AppendTerminal("[exit " + std::to_string(cr.exit_code) + " | " + std::to_string(cr.elapsed_ms) + " ms]",
                               cr.exit_code == 0 ? Theme::kColSuccess : Theme::kColWarning);
            } else {
                AppendTerminal("[error] b5_cmd_run failed (rc=" + std::to_string(rc) + ")", Theme::kColError);
            }
            cmd_busy.store(false);
        });
    }

    // ========================================================================
    // Derleme Aksiyonlari (cmd-runner-sdk.dll)
    // ========================================================================
    void TriggerBuild(const char* kind) {
        if (docs.empty()) { return; }
        EditorDocument& doc = docs[active_doc];
        const auto out_dir = GetExeDir() / "build_out";
        std::error_code ec;
        std::filesystem::create_directories(out_dir, ec);

        const std::filesystem::path src_p = out_dir / doc.name;
        if (!WriteTextFile(src_p, doc.text)) {
            AppendOutput("[ERROR] Could not write temp source: " + WideToUtf8(src_p.wstring()), Theme::kColError);
            SetToast("Build failed (I/O)");
            return;
        }
        const std::string stem = WideToUtf8(std::filesystem::path(Utf8ToWide(doc.name)).stem().wstring());
        const std::string src_u8 = WideToUtf8(src_p.wstring());
        int32_t rc = B5_ERR_UNSUPPORTED;
        std::string target_path;

        if (std::strcmp(kind, "EXE") == 0) {
            target_path = WideToUtf8((out_dir / (stem + ".exe")).wstring());
            rc = b5_sdk_build_exe(src_u8.c_str(), target_path.c_str());
        } else if (std::strcmp(kind, "DLL") == 0) {
            target_path = WideToUtf8((out_dir / (stem + ".dll")).wstring());
            rc = b5_sdk_build_dll(src_u8.c_str(), target_path.c_str());
        } else if (std::strcmp(kind, "BIB") == 0) {
            target_path = WideToUtf8((out_dir / (stem + ".bib")).wstring());
            rc = b5_sdk_build_bib(src_u8.c_str(), target_path.c_str());
        }
        bottom_tab = BottomTab::Output;
        show_bottom = true;
        if (rc == B5_OK) {
            AppendOutput("[BUILD " + std::string(kind) + " OK] " + target_path, Theme::kColSuccess);
            SetToast(std::string(kind) + " build completed");
        } else {
            AppendOutput("[BUILD " + std::string(kind) + " FAILED] rc=" + std::to_string(rc), Theme::kColError);
            SetToast(std::string(kind) + " build failed");
        }
    }

    // ========================================================================
    // NFD Dosya Ac / Kaydet
    // ========================================================================
    void OpenFileWithNfd() {
        nfdu8char_t* path = nullptr;
        const nfdfilteritem_t filters[] = {
            { "Boost Source", "bst,bsd,bsa,bscx,config,json,txt" }
        };
        if (NFD_OpenDialogU8(&path, filters, 1, nullptr) == NFD_OKAY && path) {
            const std::filesystem::path p(Utf8ToWide(path));
            const std::string content = ReadTextFile(p);
            EditorDocument d{};
            d.name = WideToUtf8(p.filename().wstring());
            d.path = WideToUtf8(p.wstring());
            d.text = content;
            RefreshDocAnalysis(d);
            docs.push_back(std::move(d));
            active_doc = static_cast<int>(docs.size()) - 1;
            active_tab = ActivityTab::Explorer;
            SetToast("Opened " + docs[active_doc].name);
            NFD_FreePathU8(path);
        }
    }

    void SaveActiveDoc() {
        if (docs.empty()) { return; }
        EditorDocument& d = docs[active_doc];
        if (WriteTextFile(std::filesystem::path(Utf8ToWide(d.path)), d.text)) {
            d.dirty = false;
            SetToast("Saved " + d.name);
            AppendOutput("[FILE] Saved " + d.path, Theme::kColSuccess);
        } else {
            nfdu8char_t* path = nullptr;
            if (NFD_SaveDialogU8(&path, nullptr, 0, nullptr, d.name.c_str()) == NFD_OKAY && path) {
                d.path = path;
                d.name = WideToUtf8(std::filesystem::path(Utf8ToWide(path)).filename().wstring());
                if (WriteTextFile(std::filesystem::path(Utf8ToWide(d.path)), d.text)) {
                    d.dirty = false;
                    SetToast("Saved " + d.name);
                }
                NFD_FreePathU8(path);
            }
        }
    }

    void OpenMediaWithNfd(int kind /* 0=img, 1=audio, 2=video */) {
        nfdu8char_t* path = nullptr;
        const nfdfilteritem_t img_f[] = { { "Images", "png,jpg,jpeg,bmp" } };
        const nfdfilteritem_t aud_f[] = { { "Audio", "mp3,wav,flac" } };
        const nfdfilteritem_t vid_f[] = { { "Video", "mp4,mkv,mov" } };
        const nfdfilteritem_t* flt = (kind == 0) ? img_f : ((kind == 1) ? aud_f : vid_f);
        if (NFD_OpenDialogU8(&path, flt, 1, nullptr) != NFD_OKAY || !path) { return; }
        media_path = path;
        NFD_FreePathU8(path);
        media_is_video = (kind == 2);
        media_is_audio = (kind == 1);

        if (kind == 0) {
            B5ImageInfo info{};
            uint8_t* px = b5_img_decode_rgba8_file(media_path.c_str(), &info);
            if (px) {
                img_info = info;
                dx.UploadTextureRgba8(px, info.width, info.height, media_tex);
                b5_img_free(px);
                media_status = "Image decoded (" + std::to_string(info.width) + "x" + std::to_string(info.height) + ")";
            } else {
                media_status = "Image decode failed";
            }
        } else if (kind == 1) {
            av_info = B5MediaInfo{};
            if (b5_audio_probe_file(media_path.c_str(), &av_info) == B5_OK) {
                media_status = "Audio loaded: " + std::to_string(av_info.sample_rate) + " Hz, " + std::to_string(av_info.channels) + " ch";
            } else {
                media_status = "Audio probe failed";
            }
        } else {
            av_info = B5MediaInfo{};
            if (b5_video_probe_mp4(media_path.c_str(), &av_info) == B5_OK) {
                uint32_t vw = 0, vh = 0;
                uint8_t* px = b5_video_extract_first_frame_rgba8(media_path.c_str(), &vw, &vh);
                if (px && vw > 0 && vh > 0) {
                    dx.UploadTextureRgba8(px, static_cast<int>(vw), static_cast<int>(vh), media_tex);
                    b5_video_free(px);
                }
                media_status = "Video loaded: " + std::to_string(av_info.width) + "x" + std::to_string(av_info.height);
            } else {
                media_status = "Video probe failed";
            }
        }
    }

    // ========================================================================
    // Asenkron Supabase Paket Magazasi ve E-posta Auth (packs.dll)
    // ========================================================================
    void FetchPacksAsync() {
        if (packs_busy.load()) { return; }
        if (packs_thread.joinable()) { packs_thread.join(); }
        packs_busy.store(true);
        packs_auto_fetched = true;
        {
            std::lock_guard<std::mutex> lk(packs_mtx);
            packs_status = "Connecting to Supabase HTTPS via packs.dll...";
        }
        const std::string cfg_p = config_path;
        packs_thread = std::thread([this, cfg_p]() {
            std::string lib_json(131072, '\0');
            int32_t lib_http = 0;
            const int32_t lrc = b5_packs_fetch_libraries(cfg_p.c_str(), lib_json.data(), lib_json.size(), &lib_http);

            std::string upd_json(32768, '\0');
            char ver_buf[64]{};
            int32_t upd_http = 0;
            const int32_t urc = b5_packs_check_update(cfg_p.c_str(), upd_json.data(), upd_json.size(),
                                                      ver_buf, sizeof(ver_buf), &upd_http);

            std::vector<PackItem> parsed_items;
            std::string trimmed = lib_json.c_str();
            if (lrc == B5_OK && !trimmed.empty()) {
                try {
                    const json arr = json::parse(trimmed);
                    if (arr.is_array()) {
                        for (const auto& el : arr) {
                            if (!el.is_object()) { continue; }
                            PackItem pi{};
                            pi.name        = el.value("name", el.value("slug", "package"));
                            pi.version     = el.value("version", "1.0.0");
                            pi.category    = el.value("category", "library");
                            pi.description = el.value("description", "");
                            pi.download_url = el.value("download_url", "");
                            pi.sha256      = el.value("sha256", "");
                            parsed_items.push_back(std::move(pi));
                        }
                    }
                } catch (...) {
                }
            }

            {
                std::lock_guard<std::mutex> lk(packs_mtx);
                raw_packs_json = trimmed;
                last_http_status = lib_http != 0 ? lib_http : upd_http;
                pack_items = std::move(parsed_items);
                if (urc == B5_OK && ver_buf[0]) {
                    latest_release_ver = ver_buf;
                }
                if (lrc == B5_OK || urc == B5_OK) {
                    packs_status = "Synced HTTP " + std::to_string(last_http_status) +
                                   " (" + std::to_string(pack_items.size()) + " packages)";
                } else {
                    packs_status = "Supabase request returned HTTP " + std::to_string(last_http_status) +
                                   " (rc=" + std::to_string(lrc) + ")";
                }
            }
            AppendOutput("[packs.dll] Fetch complete — HTTP " + std::to_string(lib_http) +
                         ", update HTTP " + std::to_string(upd_http), Theme::kColAccentHover);
            packs_busy.store(false);
        });
    }

    void AuthPasswordAsync(bool is_signup) {
        if (packs_busy.load()) { return; }
        const std::string em(auth_email);
        const std::string pw(auth_pass);
        if (em.empty() || pw.empty()) {
            std::lock_guard<std::mutex> lk(packs_mtx);
            auth_message = "Enter email and password.";
            auth_ok = false;
            return;
        }
        if (packs_thread.joinable()) { packs_thread.join(); }
        packs_busy.store(true);
        const std::string cfg_p = config_path;
        packs_thread = std::thread([this, cfg_p, em, pw, is_signup]() {
            std::string resp(16384, '\0');
            int32_t http = 0;
            const int32_t rc = is_signup
                ? b5_packs_auth_signup(cfg_p.c_str(), em.c_str(), pw.c_str(), resp.data(), resp.size(), &http)
                : b5_packs_auth_password(cfg_p.c_str(), em.c_str(), pw.c_str(), resp.data(), resp.size(), &http);

            std::lock_guard<std::mutex> lk(packs_mtx);
            last_http_status = http;
            if (rc == B5_OK && http >= 200 && http < 300) {
                auth_ok = true;
                auth_email_signed_in = em;
                auth_message = is_signup
                    ? ("Account created (HTTP " + std::to_string(http) + ")")
                    : ("Signed in as " + em);
            } else {
                auth_ok = false;
                std::string detail = "HTTP " + std::to_string(http);
                try {
                    const json j = json::parse(resp.c_str());
                    if (j.contains("error_description") && j["error_description"].is_string()) {
                        detail = j["error_description"].get<std::string>();
                    } else if (j.contains("msg") && j["msg"].is_string()) {
                        detail = j["msg"].get<std::string>();
                    }
                } catch (...) {}
                auth_message = (is_signup ? "Sign up failed: " : "Sign in failed: ") + detail;
            }
            packs_busy.store(false);
        });
    }

    // ========================================================================
    // Kare Guncelleme (Fizik + Telemetri + Zamanlayicilar)
    // ========================================================================
    void Tick(float dt) {
        dt = std::clamp(dt, 0.001f, 0.05f);
        if (toast_timer > 0.0f) { toast_timer -= dt; }
        if (hit_banner_timer > 0.0f) { hit_banner_timer -= dt; }

        if (phys_world && !phys_paused) {
            b5_phys_step(phys_world, dt);
            B5RigidBody body{};
            if (b5_phys_get_body(phys_world, cube_body_id, &body) == B5_OK) {
                glm::vec3 scale(1.0f), trans(0.0f), rot(0.0f);
                ImGuizmo::DecomposeMatrixToComponents(glm::value_ptr(cube_model),
                                                      glm::value_ptr(trans), glm::value_ptr(rot), glm::value_ptr(scale));
                trans = glm::vec3(body.position.x, body.position.y, body.position.z);
                ImGuizmo::RecomposeMatrixFromComponents(glm::value_ptr(trans), glm::value_ptr(rot), glm::value_ptr(scale),
                                                        glm::value_ptr(cube_model));
            }
        }

        // Telemetri ring buffer guncellemesi (saniyede ~10 ornek)
        hist_accum += dt;
        current_fps = (dt > 0.0001f) ? (0.85f * current_fps + 0.15f * (1.0f / dt)) : current_fps;
        if (hist_accum >= 0.10f) {
            hist_accum = 0.0f;
            current_mb = QueryProcessMemoryMB();
            b5_mem_get_stats(&mem_stats);
            std::memmove(hist_fps.data(), hist_fps.data() + 1, sizeof(float) * (kHistLen - 1));
            std::memmove(hist_ms.data(),  hist_ms.data() + 1,  sizeof(float) * (kHistLen - 1));
            std::memmove(hist_mb.data(),  hist_mb.data() + 1,  sizeof(float) * (kHistLen - 1));
            hist_fps[kHistLen - 1] = current_fps;
            hist_ms[kHistLen - 1]  = dt * 1000.0f;
            hist_mb[kHistLen - 1]  = static_cast<float>(current_mb);
        }

        // Ctrl+Shift+P komut paleti, Ctrl+S kaydet
        ImGuiIO& io = ImGui::GetIO();
        if (io.KeyCtrl && io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_P, false)) {
            show_palette = !show_palette;
            focus_palette_input = show_palette;
            palette_selected = 0;
        }
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S, false)) {
            SaveActiveDoc();
        }
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_O, false)) {
            OpenFileWithNfd();
        }
    }

    // ========================================================================
    // UI Cizim Bilesenleri
    // ========================================================================
    void RenderFrame() {
        ImGuiIO& io = ImGui::GetIO();
        const float W = io.DisplaySize.x;
        const float H = io.DisplaySize.y;
        const float top_h = 40.0f;
        const float status_h = 24.0f;
        const float act_w = 48.0f;
        const float side_w = show_side ? 248.0f : 0.0f;
        const float main_y = top_h;
        const float main_h = std::max(100.0f, H - top_h - status_h);
        const float bottom_h = show_bottom ? std::min(210.0f, main_h * 0.34f) : 0.0f;
        const float work_x = act_w + side_w;
        const float work_w = std::max(200.0f, W - work_x);
        const float work_h = std::max(120.0f, main_h - bottom_h);

        // 1. Ust Bar
        RenderTopBar(W, top_h);
        // 2. Sol 48px Aktivite Bari
        RenderActivityBar(0.0f, main_y, act_w, main_h);
        // 3. Baglamsal Yan Panel
        if (show_side) {
            RenderSideBar(act_w, main_y, side_w, main_h);
        }
        // 4. Ana Calisma Alani
        ImGui::SetNextWindowPos(ImVec2(work_x, main_y));
        ImGui::SetNextWindowSize(ImVec2(work_w, work_h));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        ImGui::PushStyleColor(ImGuiCol_WindowBg, Theme::HexVec4(0x1F1F1F));
        if (ImGui::Begin("##MainWorkspace", nullptr,
                         ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                         ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoBringToFrontOnFocus |
                         ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
            switch (active_tab) {
                case ActivityTab::Explorer:  RenderCodeEditor(work_w, work_h); break;
                case ActivityTab::Physics3D: RenderPhysics3D(work_w, work_h); break;
                case ActivityTab::Media:     RenderMediaViewer(work_w, work_h); break;
                case ActivityTab::Nodes:     RenderNodeEditor(work_w, work_h); break;
                case ActivityTab::Packs:     RenderPackStore(work_w, work_h); break;
                case ActivityTab::Telemetry: RenderTelemetry(work_w, work_h); break;
            }
        }
        ImGui::End();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(2);

        // 5. Alt Panel (TERMINAL | OUTPUT | PROBLEMS)
        if (show_bottom) {
            RenderBottomPanel(work_x, main_y + work_h, work_w, bottom_h);
        }
        // 6. Durum Bari
        RenderStatusBar(0.0f, H - status_h, W, status_h);
        // 7. Komut Paleti Modali
        if (show_palette) {
            RenderCommandPalette(W, H);
        }
    }

    void RenderTopBar(float W, float top_h) {
        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(ImVec2(W, top_h));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10, 6));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        ImGui::PushStyleColor(ImGuiCol_WindowBg, Theme::HexVec4(0x181818));
        if (ImGui::Begin("##TopBar", nullptr,
                         ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                         ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
            ImDrawList* dl = ImGui::GetWindowDrawList();

            // Mavi B rozeti
            const ImVec2 bp(10.0f, 7.0f);
            dl->AddRectFilled(bp, ImVec2(bp.x + 26.0f, bp.y + 26.0f), Theme::kColAccent, 5.0f);
            ImGui::PushFont(font_bold);
            const ImVec2 bsz = ImGui::CalcTextSize("B");
            dl->AddText(ImVec2(bp.x + (26.0f - bsz.x) * 0.5f, bp.y + (26.0f - bsz.y) * 0.5f - 0.5f),
                        IM_COL32(255, 255, 255, 255), "B");
            ImGui::PopFont();

            ImGui::SetCursorPos(ImVec2(44.0f, 7.0f));
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, Theme::HexVec4(0x2A2D2E));
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(8, 4));
            if (ImGui::Button(Tr("menu.file", "File"))) { ImGui::OpenPopup("##menu_file"); }
            ImGui::SameLine(0, 2);
            if (ImGui::Button(Tr("menu.edit", "Edit"))) { ImGui::OpenPopup("##menu_edit"); }
            ImGui::SameLine(0, 2);
            if (ImGui::Button(is_turkish ? "Görünüm" : "View")) { ImGui::OpenPopup("##menu_view"); }
            ImGui::SameLine(0, 2);
            if (ImGui::Button(Tr("menu.run", "Run"))) { ImGui::OpenPopup("##menu_run"); }
            ImGui::SameLine(0, 4);
            const char* lang_lbl = is_turkish ? "Lang: TR" : "Lang: EN";
            if (ImGui::Button(lang_lbl)) { ToggleLanguage(); }

            if (ImGui::BeginPopup("##menu_file")) {
                if (ImGui::MenuItem(Tr("action.new", "New File"))) {
                    EditorDocument d{};
                    d.name = "untitled_" + std::to_string(docs.size() + 1) + ".bst";
                    d.path = WideToUtf8((GetExeDir() / d.name).wstring());
                    d.text = "// Boost 5.0\nset msg = \"Merhaba Boost!\"\nshow msg\n";
                    RefreshDocAnalysis(d);
                    docs.push_back(std::move(d));
                    active_doc = static_cast<int>(docs.size()) - 1;
                    active_tab = ActivityTab::Explorer;
                }
                if (ImGui::MenuItem(Tr("action.open", "Open..."), "Ctrl+O")) { OpenFileWithNfd(); }
                if (ImGui::MenuItem(Tr("action.save", "Save"), "Ctrl+S")) { SaveActiveDoc(); }
                ImGui::Separator();
                if (ImGui::MenuItem("Exit")) { PostQuitMessage(0); }
                ImGui::EndPopup();
            }
            if (ImGui::BeginPopup("##menu_edit")) {
                if (ImGui::MenuItem("Select All", "Ctrl+A")) { request_select_all = true; }
                if (ImGui::MenuItem("Command Palette", "Ctrl+Shift+P")) { show_palette = true; focus_palette_input = true; }
                ImGui::EndPopup();
            }
            if (ImGui::BeginPopup("##menu_view")) {
                if (ImGui::MenuItem("Explorer", nullptr, active_tab == ActivityTab::Explorer)) { active_tab = ActivityTab::Explorer; }
                if (ImGui::MenuItem("3D Physics Sandbox", nullptr, active_tab == ActivityTab::Physics3D)) { active_tab = ActivityTab::Physics3D; }
                if (ImGui::MenuItem("Media Viewer", nullptr, active_tab == ActivityTab::Media)) { active_tab = ActivityTab::Media; }
                if (ImGui::MenuItem("Pipeline Nodes", nullptr, active_tab == ActivityTab::Nodes)) { active_tab = ActivityTab::Nodes; }
                if (ImGui::MenuItem("Pack Store", nullptr, active_tab == ActivityTab::Packs)) { active_tab = ActivityTab::Packs; }
                if (ImGui::MenuItem("Telemetry", nullptr, active_tab == ActivityTab::Telemetry)) { active_tab = ActivityTab::Telemetry; }
                ImGui::Separator();
                ImGui::MenuItem("Sidebar", nullptr, &show_side);
                ImGui::MenuItem("Bottom Panel", nullptr, &show_bottom);
                ImGui::EndPopup();
            }
            if (ImGui::BeginPopup("##menu_run")) {
                if (ImGui::MenuItem(Tr("action.build_exe", "Build EXE"))) { TriggerBuild("EXE"); }
                if (ImGui::MenuItem(Tr("action.build_dll", "Build DLL"))) { TriggerBuild("DLL"); }
                if (ImGui::MenuItem(Tr("action.build_bib", "Build BIB"))) { TriggerBuild("BIB"); }
                ImGui::Separator();
                if (ImGui::MenuItem("Verify SDK Stack")) {
                    B5SdkStackReport rep{};
                    b5_sdk_verify_stack(&rep);
                    AppendOutput(std::string("[SDK] ") + rep.summary,
                                 rep.ok_count == rep.total_count ? Theme::kColSuccess : Theme::kColWarning);
                    bottom_tab = BottomTab::Output;
                    show_bottom = true;
                }
                ImGui::EndPopup();
            }
            ImGui::PopStyleVar();
            ImGui::PopStyleColor(2);

            // Ortalanmis Komut Paleti Arama Kutusu (Ctrl+Shift+P)
            const float search_w = std::clamp(W * 0.30f, 240.0f, 420.0f);
            const float search_x = (W - search_w) * 0.5f;
            ImGui::SetCursorPos(ImVec2(search_x, 7.0f));
            ImGui::PushStyleColor(ImGuiCol_Button, Theme::HexVec4(0x222222));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, Theme::HexVec4(0x2A2D2E));
            ImGui::PushStyleColor(ImGuiCol_Border, Theme::HexVec4(0x3A3A3A));
            ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
            ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 5.0f);
            if (ImGui::Button("Boost 5.0  —  Command Palette   (Ctrl+Shift+P)", ImVec2(search_w, 26.0f))) {
                show_palette = true;
                focus_palette_input = true;
                palette_selected = 0;
            }
            ImGui::PopStyleVar(2);
            ImGui::PopStyleColor(3);

            // Sag hizli aksiyon butonlari: Start | EXE | DLL | BIB | CMD | Bash
            const float btn_y = 7.0f;
            const float right_group_w = 340.0f;
            ImGui::SetCursorPos(ImVec2(W - right_group_w - 10.0f, btn_y));
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(10, 4));
            ImGui::PushStyleColor(ImGuiCol_Button, Theme::HexVec4(0x0078D4));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, Theme::HexVec4(0x1C8AE6));
            if (ImGui::Button("Start", ImVec2(56, 26))) {
                if (!docs.empty()) {
                    RefreshDocAnalysis(docs[active_doc]);
                    AppendOutput("[RUN] Analyzed " + docs[active_doc].name +
                                 " (tokens=" + std::to_string(docs[active_doc].compile_stats.token_count) +
                                 ", errors=" + std::to_string(docs[active_doc].compile_stats.error_count) + ")",
                                 Theme::kColSuccess);
                }
                RunCommandAsync("echo Boost 5.0 Runtime Ready", false);
                show_bottom = true;
                bottom_tab = BottomTab::Terminal;
            }
            ImGui::PopStyleColor(2);

            ImGui::SameLine(0, 4);
            if (ImGui::Button("EXE", ImVec2(48, 26))) { TriggerBuild("EXE"); }
            ImGui::SameLine(0, 4);
            if (ImGui::Button("DLL", ImVec2(48, 26))) { TriggerBuild("DLL"); }
            ImGui::SameLine(0, 4);
            if (ImGui::Button("BIB", ImVec2(48, 26))) { TriggerBuild("BIB"); }
            ImGui::SameLine(0, 4);
            if (ImGui::Button("CMD", ImVec2(50, 26))) {
                shell_bash = false;
                show_bottom = true;
                bottom_tab = BottomTab::Terminal;
                SetToast("Terminal switched to CMD");
            }
            ImGui::SameLine(0, 4);
            if (ImGui::Button("Bash", ImVec2(54, 26))) {
                shell_bash = true;
                show_bottom = true;
                bottom_tab = BottomTab::Terminal;
                SetToast("Terminal switched to Bash");
            }
            ImGui::PopStyleVar();

            // Alt 1px ayirici cizgi
            dl->AddLine(ImVec2(0, top_h - 1.0f), ImVec2(W, top_h - 1.0f), Theme::kColBorder, 1.0f);
        }
        ImGui::End();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(2);
    }

    void RenderActivityBar(float x, float y, float w, float h) {
        ImGui::SetNextWindowPos(ImVec2(x, y));
        ImGui::SetNextWindowSize(ImVec2(w, h));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 6));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        ImGui::PushStyleColor(ImGuiCol_WindowBg, Theme::HexVec4(0x181818));
        if (ImGui::Begin("##ActivityBar", nullptr,
                         ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                         ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            struct ActItem { ActivityTab tab; const char* code; const char* tip; };
            const ActItem items[] = {
                { ActivityTab::Explorer,  "EXP", "Explorer & Code Editor" },
                { ActivityTab::Physics3D, "3D",  "Physics & 3D Cube Raycast Sandbox" },
                { ActivityTab::Media,     "MED", "Media Viewer (PNG/JPG/MP3/MP4)" },
                { ActivityTab::Nodes,     "NOD", "Pipeline Node Editor" },
                { ActivityTab::Packs,     "PCK", "Supabase Pack Store (packs.dll)" },
                { ActivityTab::Telemetry, "TEL", "Telemetry (ImPlot FPS / Memory)" }
            };

            ImGui::PushFont(font_bold);
            for (int i = 0; i < 6; ++i) {
                const bool active = (active_tab == items[i].tab);
                const ImVec2 p0(x, y + 8.0f + i * 50.0f);
                const ImVec2 p1(x + w, p0.y + 44.0f);
                ImGui::SetCursorPos(ImVec2(0, 8.0f + i * 50.0f));
                ImGui::InvisibleButton(items[i].code, ImVec2(w, 44.0f));
                const bool hovered = ImGui::IsItemHovered();
                if (ImGui::IsItemClicked()) {
                    if (active_tab == items[i].tab) {
                        show_side = !show_side;
                    } else {
                        active_tab = items[i].tab;
                        show_side = true;
                        if (active_tab == ActivityTab::Packs && !packs_auto_fetched) {
                            FetchPacksAsync();
                        }
                    }
                }
                if (hovered) {
                    dl->AddRectFilled(ImVec2(p0.x + 4, p0.y + 2), ImVec2(p1.x - 4, p1.y - 2), Theme::kColHover, 4.0f);
                    ImGui::SetTooltip("%s", items[i].tip);
                }
                if (active) {
                    dl->AddRectFilled(ImVec2(p0.x, p0.y + 6), ImVec2(p0.x + 3.0f, p1.y - 6), Theme::kColAccent);
                    dl->AddRectFilled(ImVec2(p0.x + 5, p0.y + 3), ImVec2(p1.x - 5, p1.y - 3), IM_COL32(0x00, 0x78, 0xD4, 0x26), 4.0f);
                }
                const ImVec2 tsz = ImGui::CalcTextSize(items[i].code);
                dl->AddText(ImVec2(p0.x + (w - tsz.x) * 0.5f, p0.y + (44.0f - tsz.y) * 0.5f),
                            active ? Theme::kColTextBright : (hovered ? Theme::kColText : Theme::kColTextMuted),
                            items[i].code);
            }
            ImGui::PopFont();
            dl->AddLine(ImVec2(x + w - 1.0f, y), ImVec2(x + w - 1.0f, y + h), Theme::kColBorder, 1.0f);
        }
        ImGui::End();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(2);
    }

    void RenderSideBar(float x, float y, float w, float h) {
        ImGui::SetNextWindowPos(ImVec2(x, y));
        ImGui::SetNextWindowSize(ImVec2(w, h));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12, 10));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        ImGui::PushStyleColor(ImGuiCol_WindowBg, Theme::HexVec4(0x181818));
        if (ImGui::Begin("##SideBar", nullptr,
                         ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                         ImGuiWindowFlags_NoCollapse)) {
            ImDrawList* dl = ImGui::GetWindowDrawList();

            auto section_title = [&](const char* title) {
                ImGui::PushFont(font_bold);
                ImGui::TextColored(Theme::HexVec4(0x9CA3AF), "%s", title);
                ImGui::PopFont();
                ImGui::Spacing();
            };

            if (active_tab == ActivityTab::Explorer) {
                section_title(Tr("panel.explorer", "EXPLORER"));
                if (ImGui::Button(is_turkish ? "+ Yeni" : "+ New", ImVec2(68, 26))) {
                    EditorDocument d{};
                    d.name = "script_" + std::to_string(docs.size() + 1) + ".bst";
                    d.path = WideToUtf8((GetExeDir() / d.name).wstring());
                    d.text = "// Boost 5.0\nset count = 42\nshow \"Hazir\"\n";
                    RefreshDocAnalysis(d);
                    docs.push_back(std::move(d));
                    active_doc = static_cast<int>(docs.size()) - 1;
                }
                ImGui::SameLine(0, 6);
                if (ImGui::Button(Tr("action.open", "Open"), ImVec2(68, 26))) { OpenFileWithNfd(); }
                ImGui::SameLine(0, 6);
                if (ImGui::Button(Tr("action.save", "Save"), ImVec2(68, 26))) { SaveActiveDoc(); }
                ImGui::Spacing();
                ImGui::Separator();
                ImGui::Spacing();

                ImGui::TextColored(Theme::HexVec4(0x8B949E), "BOOST 5.0 WORKSPACE");
                for (int i = 0; i < static_cast<int>(docs.size()); ++i) {
                    const bool sel = (i == active_doc);
                    std::string label = (docs[i].dirty ? "* " : "  ") + docs[i].name;
                    if (ImGui::Selectable(label.c_str(), sel, 0, ImVec2(0, 24))) {
                        active_doc = i;
                    }
                }

                ImGui::Spacing();
                ImGui::Separator();
                ImGui::Spacing();
                section_title(Tr("panel.outline", "OUTLINE"));
                if (!docs.empty()) {
                    const auto& outl = docs[active_doc].outline;
                    if (outl.empty()) {
                        ImGui::TextColored(Theme::HexVec4(0x6E7681), "No symbols");
                    } else {
                        for (const auto& sym : outl) {
                            ImGui::TextColored(Theme::HexVec4(0x4EC9B0), "%-6s", sym.kind);
                            ImGui::SameLine(0, 6);
                            ImGui::Text("%s", sym.name);
                            ImGui::SameLine(w - 48.0f);
                            ImGui::TextColored(Theme::HexVec4(0x6E7681), ":%u", sym.line);
                        }
                    }
                }
            } else if (active_tab == ActivityTab::Physics3D) {
                section_title("3D PHYSICS SANDBOX");
                ImGui::TextColored(Theme::HexVec4(0x8B949E), "boostide-physics.dll");
                ImGui::Spacing();
                if (ImGui::Button(phys_paused ? "Resume Sim" : "Pause Sim", ImVec2(-1, 28))) {
                    phys_paused = !phys_paused;
                }
                if (ImGui::Button("Bounce Cube (+Y Impulse)", ImVec2(-1, 28))) {
                    b5_phys_apply_impulse(phys_world, cube_body_id, { 0.0f, 11.5f, 0.0f });
                }
                if (ImGui::Button("Reset World", ImVec2(-1, 28))) { InitPhysicsWorld(); }
                ImGui::Spacing();
                ImGui::Separator();
                ImGui::Spacing();
                ImGui::TextColored(Theme::HexVec4(0x8B949E), "GIZMO MODE");
                if (ImGui::RadioButton("Translate", gizmo_op == ImGuizmo::TRANSLATE)) { gizmo_op = ImGuizmo::TRANSLATE; }
                if (ImGui::RadioButton("Rotate",    gizmo_op == ImGuizmo::ROTATE))    { gizmo_op = ImGuizmo::ROTATE; }
                if (ImGui::RadioButton("Scale",     gizmo_op == ImGuizmo::SCALE))     { gizmo_op = ImGuizmo::SCALE; }
                ImGui::Spacing();
                ImGui::Separator();
                ImGui::Spacing();
                ImGui::Text("Hits: %d", hit_count);
                if (last_hit.hit) {
                    ImGui::TextColored(Theme::HexVec4(0x3FB950), "Last hit: body #%u", last_hit.body_id);
                    ImGui::Text("Dist: %.2f m", last_hit.distance);
                    ImGui::Text("Pt: %.2f, %.2f, %.2f", last_hit.point.x, last_hit.point.y, last_hit.point.z);
                } else {
                    ImGui::TextColored(Theme::HexVec4(0x8B949E), "Click cube in viewport");
                }
            } else if (active_tab == ActivityTab::Media) {
                section_title("MEDIA VIEWER");
                ImGui::TextColored(Theme::HexVec4(0x8B949E), "assets2d / assetsvideo");
                ImGui::Spacing();
                if (ImGui::Button("Open PNG / JPG", ImVec2(-1, 28))) { OpenMediaWithNfd(0); }
                if (ImGui::Button("Open MP3 / WAV", ImVec2(-1, 28))) { OpenMediaWithNfd(1); }
                if (ImGui::Button("Open MP4 Video", ImVec2(-1, 28))) { OpenMediaWithNfd(2); }
                if (media_is_audio && !media_path.empty()) {
                    ImGui::Spacing();
                    if (ImGui::Button("Play Audio", ImVec2(106, 26))) { b5_audio_play_file(media_path.c_str()); }
                    ImGui::SameLine();
                    if (ImGui::Button("Stop", ImVec2(106, 26))) { b5_audio_stop(); }
                }
                ImGui::Spacing();
                ImGui::Separator();
                ImGui::Spacing();
                ImGui::TextWrapped("%s", media_status.c_str());
                if (media_tex.valid) {
                    ImGui::Text("Size: %dx%d px", media_tex.width, media_tex.height);
                }
            } else if (active_tab == ActivityTab::Nodes) {
                section_title("PIPELINE NODES");
                ImGui::TextColored(Theme::HexVec4(0x8B949E), "imgui-node-editor");
                ImGui::Spacing();
                if (ImGui::Selectable("Build Pipeline (EXE/DLL/BIB)", node_preset == 0)) { node_preset = 0; }
                if (ImGui::Selectable("Runtime VM Pipeline", node_preset == 1)) { node_preset = 1; }
                ImGui::Spacing();
                if (ImGui::Button("Run Active Build (BIB)", ImVec2(-1, 28))) { TriggerBuild("BIB"); }
            } else if (active_tab == ActivityTab::Packs) {
                section_title(Tr("panel.packs", "PACK STORE"));
                ImGui::TextColored(Theme::HexVec4(0x8B949E), "packs.dll -> Supabase HTTPS");
                ImGui::Spacing();

                // Yalnizca E-posta + Parola Supabase kimlik dogrulamasi
                ImGui::Text("%s", Tr("auth.email", "Email"));
                ImGui::SetNextItemWidth(-1);
                ImGui::InputText("##auth_email", auth_email, sizeof(auth_email));
                ImGui::Text("%s", Tr("auth.password", "Password"));
                ImGui::SetNextItemWidth(-1);
                ImGui::InputText("##auth_pass", auth_pass, sizeof(auth_pass), ImGuiInputTextFlags_Password);
                ImGui::Spacing();
                const bool busy = packs_busy.load();
                ImGui::BeginDisabled(busy);
                if (ImGui::Button(Tr("auth.login", "Sign In"), ImVec2(108, 28))) { AuthPasswordAsync(false); }
                ImGui::SameLine(0, 6);
                if (ImGui::Button(Tr("auth.signup", "Sign Up"), ImVec2(108, 28))) { AuthPasswordAsync(true); }
                ImGui::Spacing();
                ImGui::Separator();
                ImGui::Spacing();
                if (ImGui::Button("Refresh Packages", ImVec2(-1, 28))) { FetchPacksAsync(); }
                if (ImGui::Button(Tr("action.update", "Check Updates"), ImVec2(-1, 28))) { FetchPacksAsync(); }
                ImGui::EndDisabled();

                ImGui::Spacing();
                std::lock_guard<std::mutex> lk(packs_mtx);
                if (!auth_message.empty()) {
                    ImGui::TextColored(auth_ok ? Theme::HexVec4(0x3FB950) : Theme::HexVec4(0xF85149),
                                       "%s", auth_message.c_str());
                }
                if (!auth_email_signed_in.empty()) {
                    ImGui::TextColored(Theme::HexVec4(0x4EC9B0), "Signed in: %s", auth_email_signed_in.c_str());
                }
                ImGui::Spacing();
                ImGui::Checkbox("Show raw JSON", &show_raw_json);
            } else if (active_tab == ActivityTab::Telemetry) {
                section_title("SYSTEM & TELEMETRY");
                ImGui::TextColored(Theme::HexVec4(0x8B949E), "Hardware Profile");
                ImGui::Spacing();
                ImGui::TextWrapped("%s", cpu_info.brand[0] ? cpu_info.brand : "AMD Ryzen x86_64");
                ImGui::Text("Threads: %u | AVX2: %s", cpu_info.logical_threads, cpu_info.has_avx2 ? "YES" : "NO");
                ImGui::Separator();
                ImGui::TextWrapped("GPU: %s", dx.adapter_name.c_str());
                ImGui::Text("VRAM: %llu MB | DX12: OK", static_cast<unsigned long long>(dx.vram_mb));
                ImGui::TextColored(Theme::HexVec4(0x3FB950), "CUDA: OFF (Zero CUDA)");
                ImGui::Separator();
                ImGui::Text("RSS: %.1f MB", current_mb);
                ImGui::Text("FPS: %.1f", current_fps);
                ImGui::Text("mem live: %lld", static_cast<long long>(mem_stats.live_allocs));
            }

            dl->AddLine(ImVec2(x + w - 1.0f, y), ImVec2(x + w - 1.0f, y + h), Theme::kColBorder, 1.0f);
        }
        ImGui::End();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(2);
    }

    // ========================================================================
    // VS Code Dark Modern Kod Editoru (codesboost.dll + Canli Minimap + Context Menu)
    // ========================================================================
    void RenderCodeEditor(float w, float h) {
        if (docs.empty()) { return; }
        EditorDocument& doc = docs[active_doc];
        if (doc.tokens_dirty) {
            RefreshDocAnalysis(doc);
        }

        ImDrawList* parent_dl = ImGui::GetWindowDrawList();
        const ImVec2 base = ImGui::GetWindowPos();

        // 1. Sekme Cubugu (34px)
        const float tab_h = 34.0f;
        parent_dl->AddRectFilled(base, ImVec2(base.x + w, base.y + tab_h), Theme::kColTitleBar);
        parent_dl->AddLine(ImVec2(base.x, base.y + tab_h - 1), ImVec2(base.x + w, base.y + tab_h - 1), Theme::kColBorder);

        float tx = 0.0f;
        for (int i = 0; i < static_cast<int>(docs.size()); ++i) {
            const bool active = (i == active_doc);
            const std::string tlabel = (docs[i].dirty ? "* " : "") + docs[i].name;
            const ImVec2 tsz = ImGui::CalcTextSize(tlabel.c_str());
            const float tw = std::max(118.0f, tsz.x + 36.0f);

            ImGui::SetCursorPos(ImVec2(tx, 0.0f));
            ImGui::PushID(i);
            ImGui::InvisibleButton("##tab", ImVec2(tw, tab_h));
            const bool hov = ImGui::IsItemHovered();
            if (ImGui::IsItemClicked()) { active_doc = i; }
            ImGui::PopID();

            const ImVec2 p0(base.x + tx, base.y);
            const ImVec2 p1(p0.x + tw, base.y + tab_h);
            if (active) {
                parent_dl->AddRectFilled(p0, p1, Theme::kColEditorBg);
                parent_dl->AddRectFilled(p0, ImVec2(p1.x, p0.y + 2.0f), Theme::kColAccent);
            } else if (hov) {
                parent_dl->AddRectFilled(p0, p1, Theme::kColHover);
            }
            parent_dl->AddLine(ImVec2(p1.x, p0.y), ImVec2(p1.x, p1.y), Theme::kColBorder);
            parent_dl->AddText(ImVec2(p0.x + 14.0f, p0.y + (tab_h - tsz.y) * 0.5f),
                               active ? Theme::kColTextBright : Theme::kColTextMuted, tlabel.c_str());
            tx += tw;
        }

        // 2. Breadcrumbs Cubugu (24px)
        const float bc_h = 24.0f;
        parent_dl->AddRectFilled(ImVec2(base.x, base.y + tab_h), ImVec2(base.x + w, base.y + tab_h + bc_h), Theme::kColEditorBg);
        parent_dl->AddLine(ImVec2(base.x, base.y + tab_h + bc_h - 1), ImVec2(base.x + w, base.y + tab_h + bc_h - 1), Theme::kColBorder);
        const std::string bc = "Boost 5.0  >  workspace  >  " + doc.name +
                               "    |    tokens: " + std::to_string(doc.tokens.size()) +
                               "  stmts: " + std::to_string(doc.compile_stats.stmt_count) +
                               "  errors: " + std::to_string(doc.compile_stats.error_count);
        parent_dl->AddText(ImVec2(base.x + 14.0f, base.y + tab_h + 4.0f), Theme::kColTextMuted, bc.c_str());

        // 3. Kod Alani + Satir Numaralari + Sag Minimap
        const float area_y = tab_h + bc_h;
        const float area_h = std::max(80.0f, h - area_y);
        const float minimap_w = 112.0f;
        const float gutter_w  = 52.0f;
        const float code_view_w = std::max(120.0f, w - minimap_w - gutter_w);

        // Satir sayisini ve satir ofsetlerini hazirla
        std::vector<size_t> line_starts;
        line_starts.push_back(0);
        size_t max_cols = 80;
        size_t cur_cols = 0;
        for (size_t i = 0; i < doc.text.size(); ++i) {
            if (doc.text[i] == '\n') {
                max_cols = std::max(max_cols, cur_cols);
                cur_cols = 0;
                line_starts.push_back(i + 1);
            } else {
                ++cur_cols;
            }
        }
        max_cols = std::max(max_cols, cur_cols);
        const int line_count = static_cast<int>(line_starts.size());

        ImGui::PushFont(font_code);
        const float line_h = ImGui::GetTextLineHeight();
        const float char_w = ImGui::CalcTextSize("M").x;
        const float content_h = std::max(area_h, (line_count + 4) * line_h + 24.0f);
        const float content_w = std::max(code_view_w, (static_cast<float>(max_cols) + 8.0f) * char_w);

        ImGui::SetCursorPos(ImVec2(0.0f, area_y));
        ImGui::PushStyleColor(ImGuiCol_ChildBg, Theme::HexVec4(0x1F1F1F));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        if (ImGui::BeginChild("##editor_scroll", ImVec2(w - minimap_w, area_h), false, ImGuiWindowFlags_AlwaysVerticalScrollbar)) {
            const float scroll_y = ImGui::GetScrollY();
            editor_scroll_y = scroll_y;
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImVec2 win_pos = ImGui::GetWindowPos();

            // Aktif satir vurgusu
            const float active_y = win_pos.y + 8.0f + static_cast<float>(doc.cursor_line - 1) * line_h - scroll_y;
            dl->AddRectFilled(ImVec2(win_pos.x, active_y - 1.0f),
                              ImVec2(win_pos.x + w - minimap_w, active_y + line_h + 1.0f),
                              Theme::kColActiveLine);

            // Satir numaralari gutter
            dl->AddRectFilled(ImVec2(win_pos.x, win_pos.y),
                              ImVec2(win_pos.x + gutter_w, win_pos.y + area_h),
                              Theme::kColEditorBg);
            const int first_vis = std::max(0, static_cast<int>((scroll_y - 8.0f) / line_h));
            const int last_vis  = std::min(line_count - 1, first_vis + static_cast<int>(area_h / line_h) + 2);
            for (int ln = first_vis; ln <= last_vis; ++ln) {
                char nbuf[16]{};
                std::snprintf(nbuf, sizeof(nbuf), "%d", ln + 1);
                const ImVec2 nsz = ImGui::CalcTextSize(nbuf);
                const float ny = win_pos.y + 8.0f + static_cast<float>(ln) * line_h - scroll_y;
                dl->AddText(ImVec2(win_pos.x + gutter_w - 14.0f - nsz.x, ny),
                            (ln + 1 == doc.cursor_line) ? Theme::kColTextBright : Theme::kColLineNum, nbuf);
            }

            // Seffaf metinli InputTextMultiline (tam kopyala/yapistir/secim/duzenleme)
            InputTextCbUserData cb_ud{ &doc.text, doc.cursor_pos };
            ImGui::SetCursorPos(ImVec2(gutter_w + 4.0f, 8.0f));
            ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0, 0, 0, 0));
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0, 0, 0, 0));
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0, 0));
            ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
            ImGuiInputTextFlags flags = ImGuiInputTextFlags_AllowTabInput |
                                        ImGuiInputTextFlags_CallbackResize |
                                        ImGuiInputTextFlags_CallbackAlways;
            if (request_select_all) {
                request_select_all = false;
            }
            const bool edited = ImGui::InputTextMultiline(
                "##code_input",
                doc.text.data(),
                doc.text.capacity() + 1,
                ImVec2(content_w, content_h),
                flags,
                EditorInputCallback,
                &cb_ud
            );
            ImGui::PopStyleVar(2);
            ImGui::PopStyleColor(2);

            if (edited) {
                doc.dirty = true;
                doc.tokens_dirty = true;
            }
            doc.cursor_pos = cb_ud.cursor_pos;
            UpdateCursorLineCol(doc);

            // Sag tik baglam menusu
            if (ImGui::BeginPopupContextItem("##editor_ctx", ImGuiPopupFlags_MouseButtonRight)) {
                if (ImGui::MenuItem("Cut", "Ctrl+X")) { ImGui::SetClipboardText(doc.text.c_str()); }
                if (ImGui::MenuItem("Copy", "Ctrl+C")) { ImGui::SetClipboardText(doc.text.c_str()); }
                if (ImGui::MenuItem("Paste", "Ctrl+V")) {
                    if (const char* clip = ImGui::GetClipboardText()) {
                        doc.text += clip;
                        doc.dirty = true;
                        doc.tokens_dirty = true;
                    }
                }
                if (ImGui::MenuItem("Select All", "Ctrl+A")) { request_select_all = true; }
                ImGui::Separator();
                if (ImGui::MenuItem(Tr("action.build_exe", "Build EXE"))) { TriggerBuild("EXE"); }
                if (ImGui::MenuItem(Tr("action.build_dll", "Build DLL"))) { TriggerBuild("DLL"); }
                if (ImGui::MenuItem(Tr("action.build_bib", "Build BIB"))) { TriggerBuild("BIB"); }
                ImGui::Separator();
                if (ImGui::MenuItem("Command Palette", "Ctrl+Shift+P")) { show_palette = true; focus_palette_input = true; }
                ImGui::EndPopup();
            }

            // codesboost.dll token renklendirme katmani (piksel hizali)
            const ImVec2 text_origin(win_pos.x + gutter_w + 4.0f, win_pos.y + 8.0f - scroll_y);
            const char* src_ptr = doc.text.c_str();
            const size_t src_len = doc.text.size();

            for (const auto& tok : doc.tokens) {
                const int ln_idx = static_cast<int>(tok.line) - 1;
                if (ln_idx < first_vis - 1 || ln_idx > last_vis + 1) { continue; }
                if (tok.offset >= src_len) { continue; }
                const size_t tlen = std::min<size_t>(tok.length, src_len - tok.offset);
                if (tlen == 0) { continue; }

                // Satir basina gore X ofsetini hesapla
                const size_t ls = (ln_idx >= 0 && ln_idx < line_count) ? line_starts[static_cast<size_t>(ln_idx)] : 0;
                const char* line_p = src_ptr + ls;
                const char* tok_p  = src_ptr + tok.offset;
                const float x_off  = (tok_p > line_p) ? ImGui::CalcTextSize(line_p, tok_p).x : 0.0f;
                const float ty     = text_origin.y + static_cast<float>(ln_idx) * line_h;
                const ImVec2 tp(text_origin.x + x_off, ty);

                // Hex renk literali (#RRGGBB) onunde minik renk ornegi goster
                if (tok.kind == B5_TOK_COLOR) {
                    ImU32 swatch = 0;
                    if (Theme::TryParseHexColor(std::string_view(tok_p, tlen), swatch)) {
                        dl->AddRectFilled(ImVec2(tp.x - 1.0f, ty + 3.0f), ImVec2(tp.x + 9.0f, ty + line_h - 3.0f), swatch, 2.0f);
                        dl->AddRect(ImVec2(tp.x - 1.0f, ty + 3.0f), ImVec2(tp.x + 9.0f, ty + line_h - 3.0f), IM_COL32(255,255,255,90), 2.0f);
                        dl->AddText(ImVec2(tp.x + 13.0f, tp.y), Theme::TokenColor(tok.kind), tok_p, tok_p + tlen);
                        continue;
                    }
                }
                dl->AddText(tp, Theme::TokenColor(tok.kind), tok_p, tok_p + tlen);
            }

            // Keskin yanip sonen imlec (caret)
            if (static_cast<int>(ImGui::GetTime() * 2.0) % 2 == 0) {
                const int cln = std::clamp(doc.cursor_line - 1, 0, line_count - 1);
                const size_t ls = line_starts[static_cast<size_t>(cln)];
                const size_t c_idx = std::clamp<size_t>(static_cast<size_t>(doc.cursor_pos), ls, src_len);
                const float cx = text_origin.x + ImGui::CalcTextSize(src_ptr + ls, src_ptr + c_idx).x;
                const float cy = text_origin.y + static_cast<float>(cln) * line_h;
                dl->AddLine(ImVec2(cx, cy + 1.0f), ImVec2(cx, cy + line_h - 1.0f), Theme::kColTextBright, 1.5f);
            }
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
        ImGui::PopFont();

        // 4. Sag Canli Minimap (112px)
        const ImVec2 mm0(base.x + w - minimap_w, base.y + area_y);
        const ImVec2 mm1(base.x + w, base.y + h);
        parent_dl->AddRectFilled(mm0, mm1, Theme::kColMinimapBg);
        parent_dl->AddLine(mm0, ImVec2(mm0.x, mm1.y), Theme::kColBorder, 1.0f);

        const float mm_row_h = 4.2f;
        const float mm_pad_x = 8.0f;
        const float mm_total_h = std::max(1.0f, static_cast<float>(line_count) * mm_row_h);
        const float mm_scale_y = (mm_total_h > area_h - 8.0f) ? ((area_h - 8.0f) / mm_total_h) : 1.0f;

        // Gorunur pencere kutusu
        const float vp_ratio = std::min(1.0f, area_h / std::max(area_h, content_h));
        const float vp_y = mm0.y + (editor_scroll_y / std::max(1.0f, content_h)) * (mm_total_h * mm_scale_y);
        const float vp_h = std::max(18.0f, vp_ratio * (mm_total_h * mm_scale_y));
        parent_dl->AddRectFilled(ImVec2(mm0.x + 1.0f, vp_y), ImVec2(mm1.x, std::min(mm1.y, vp_y + vp_h)),
                                 IM_COL32(0xFF, 0xFF, 0xFF, 0x16));

        for (const auto& tok : doc.tokens) {
            if (tok.offset >= doc.text.size()) { continue; }
            const int ln_idx = static_cast<int>(tok.line) - 1;
            const size_t ls = (ln_idx >= 0 && ln_idx < line_count) ? line_starts[static_cast<size_t>(ln_idx)] : 0;
            const float x0 = mm0.x + mm_pad_x + static_cast<float>(tok.offset - ls) * 1.15f;
            const float x1 = std::min(mm1.x - 4.0f, x0 + std::max(2.0f, static_cast<float>(tok.length) * 1.15f));
            const float y0 = mm0.y + 6.0f + static_cast<float>(ln_idx) * mm_row_h * mm_scale_y;
            if (x0 >= mm1.x - 4.0f || y0 >= mm1.y - 4.0f) { continue; }
            const ImU32 base_c = Theme::TokenColor(tok.kind);
            const ImU32 dim_c = (base_c & 0x00FFFFFFu) | 0xB8000000u;
            parent_dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y0 + std::max(1.6f, 2.0f * mm_scale_y)), dim_c);
        }
    }

    // ========================================================================
    // 3B Fizik ve Kup Isin Izleme Sandbox (ImGuizmo + boostide-physics.dll + "Aferin!")
    // ========================================================================
    void RenderPhysics3D(float w, float h) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 p0 = ImGui::GetWindowPos();
        const ImVec2 p1(p0.x + w, p0.y + h);
        dl->AddRectFilled(p0, p1, IM_COL32(0x16, 0x18, 0x1D, 0xFF));

        const float aspect = std::max(0.2f, w / std::max(1.0f, h));
        const glm::vec3 eye(
            cam_dist * std::cos(cam_pitch) * std::sin(cam_yaw),
            cam_dist * std::sin(cam_pitch) + 1.0f,
            cam_dist * std::cos(cam_pitch) * std::cos(cam_yaw)
        );
        const glm::vec3 target(0.3f, 0.8f, -0.2f);
        glm::mat4 view = glm::lookAt(eye, target, glm::vec3(0.0f, 1.0f, 0.0f));
        glm::mat4 proj = glm::perspective(glm::radians(45.0f), aspect, 0.1f, 100.0f);

        // Sag tus surukleyerek kamera yorunge donusu
        ImGui::SetCursorPos(ImVec2(0, 0));
        ImGui::InvisibleButton("##viewport3d_bg", ImVec2(w, h));
        const bool vp_hov = ImGui::IsItemHovered();
        if (vp_hov && ImGui::IsMouseDragging(ImGuiMouseButton_Right)) {
            const ImVec2 d = ImGui::GetIO().MouseDelta;
            cam_yaw -= d.x * 0.008f;
            cam_pitch = std::clamp(cam_pitch + d.y * 0.008f, -0.4f, 1.35f);
        }
        if (vp_hov && std::fabs(ImGui::GetIO().MouseWheel) > 0.01f) {
            cam_dist = std::clamp(cam_dist - ImGui::GetIO().MouseWheel * 0.4f, 2.5f, 14.0f);
        }

        // ImGuizmo cerceve ve izgara
        ImGuizmo::BeginFrame();
        ImGuizmo::SetDrawlist(dl);
        ImGuizmo::SetOrthographic(false);
        ImGuizmo::SetRect(p0.x, p0.y, w, h);
        glm::mat4 identity(1.0f);
        ImGuizmo::DrawGridCustomColor(glm::value_ptr(view), glm::value_ptr(proj), glm::value_ptr(identity),
                                      8.0f, 1.0f, 2,
                                      IM_COL32(0x3C, 0x42, 0x4F, 0x99),
                                      IM_COL32(0x28, 0x2C, 0x35, 0x77),
                                      IM_COL32(0x00, 0x78, 0xD4, 0xBB));

        // Kup yuzlerini derinlik sirali (painter's sort) ciz
        auto draw_box = [&](const glm::mat4& model, glm::vec3 half_ext, ImU32 base_rgb) {
            const glm::mat4 mvp = proj * view * model;
            auto project = [&](glm::vec3 local, ImVec2& out_pt, float& out_z) -> bool {
                glm::vec4 clip = mvp * glm::vec4(local, 1.0f);
                if (clip.w <= 0.05f) { return false; }
                glm::vec3 ndc = glm::vec3(clip) / clip.w;
                out_pt.x = p0.x + (ndc.x * 0.5f + 0.5f) * w;
                out_pt.y = p0.y + (-ndc.y * 0.5f + 0.5f) * h;
                out_z = ndc.z;
                return true;
            };
            const glm::vec3 c[8] = {
                { -half_ext.x, -half_ext.y, -half_ext.z },
                {  half_ext.x, -half_ext.y, -half_ext.z },
                {  half_ext.x,  half_ext.y, -half_ext.z },
                { -half_ext.x,  half_ext.y, -half_ext.z },
                { -half_ext.x, -half_ext.y,  half_ext.z },
                {  half_ext.x, -half_ext.y,  half_ext.z },
                {  half_ext.x,  half_ext.y,  half_ext.z },
                { -half_ext.x,  half_ext.y,  half_ext.z },
            };
            const int faces[6][4] = {
                {0,1,2,3}, {5,4,7,6}, {4,0,3,7}, {1,5,6,2}, {3,2,6,7}, {4,5,1,0}
            };
            const glm::vec3 norms[6] = {
                {0,0,-1}, {0,0,1}, {-1,0,0}, {1,0,0}, {0,1,0}, {0,-1,0}
            };
            struct FaceDraw { ImVec2 pts[4]; float z; ImU32 col; };
            std::vector<FaceDraw> list;
            const glm::vec3 light_dir = glm::normalize(glm::vec3(0.45f, 0.8f, 0.55f));
            for (int f = 0; f < 6; ++f) {
                FaceDraw fd{};
                float zsum = 0.0f;
                bool ok = true;
                for (int k = 0; k < 4; ++k) {
                    float pz = 0.0f;
                    if (!project(c[faces[f][k]], fd.pts[k], pz)) { ok = false; break; }
                    zsum += pz;
                }
                if (!ok) { continue; }
                const glm::vec3 wn = glm::normalize(glm::mat3(model) * norms[f]);
                const float ndl = std::clamp(glm::dot(wn, light_dir) * 0.55f + 0.45f, 0.28f, 1.0f);
                const uint32_t r = static_cast<uint32_t>(((base_rgb >> 16) & 0xFF) * ndl);
                const uint32_t g = static_cast<uint32_t>(((base_rgb >> 8) & 0xFF) * ndl);
                const uint32_t b = static_cast<uint32_t>((base_rgb & 0xFF) * ndl);
                fd.col = IM_COL32(r, g, b, 240);
                fd.z = zsum * 0.25f;
                list.push_back(fd);
            }
            std::sort(list.begin(), list.end(), [](const FaceDraw& a, const FaceDraw& b) { return a.z > b.z; });
            for (const auto& fd : list) {
                dl->AddQuadFilled(fd.pts[0], fd.pts[1], fd.pts[2], fd.pts[3], fd.col);
                dl->AddQuad(fd.pts[0], fd.pts[1], fd.pts[2], fd.pts[3], IM_COL32(255, 255, 255, 70), 1.0f);
            }
        };

        draw_box(cube_model, glm::vec3(0.65f), 0x0078D4);
        B5RigidBody b2{};
        if (b5_phys_get_body(phys_world, cube2_body_id, &b2) == B5_OK) {
            glm::mat4 m2 = glm::translate(glm::mat4(1.0f), glm::vec3(b2.position.x, b2.position.y, b2.position.z));
            draw_box(m2, glm::vec3(0.45f), 0x4EC9B0);
        }

        // ImGuizmo manipulasyon
        ImGuizmo::Manipulate(glm::value_ptr(view), glm::value_ptr(proj),
                             gizmo_op, ImGuizmo::WORLD, glm::value_ptr(cube_model));

        // Sol tik isin izleme (Raycast) -> Vurusta "Aferin!" rozeti + yukari impulse!
        if (vp_hov && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !ImGuizmo::IsOver() && !ImGuizmo::IsUsing()) {
            const ImVec2 mp = ImGui::GetIO().MousePos;
            const float ndc_x = ((mp.x - p0.x) / std::max(1.0f, w)) * 2.0f - 1.0f;
            const float ndc_y = 1.0f - ((mp.y - p0.y) / std::max(1.0f, h)) * 2.0f;
            const glm::mat4 inv_vp = glm::inverse(proj * view);
            glm::vec4 world_far = inv_vp * glm::vec4(ndc_x, ndc_y, 1.0f, 1.0f);
            world_far /= world_far.w;
            const glm::vec3 dir = glm::normalize(glm::vec3(world_far) - eye);
            B5RayHit hit{};
            if (b5_phys_raycast_world(phys_world, { eye.x, eye.y, eye.z }, { dir.x, dir.y, dir.z }, &hit) == B5_OK && hit.hit) {
                last_hit = hit;
                ++hit_count;
                hit_banner_timer = 2.6f;
                b5_phys_apply_impulse(phys_world, hit.body_id, { 0.0f, 9.5f, 0.0f });
                AppendOutput("[3D RAYCAST] Aferin! Hit body #" + std::to_string(hit.body_id) +
                             " at dist=" + std::to_string(hit.distance), Theme::kColSuccess);
            }
        }

        // Ust sol bilgi rozeti
        dl->AddRectFilled(ImVec2(p0.x + 14, p0.y + 12), ImVec2(p0.x + 390, p0.y + 42), IM_COL32(0x18, 0x18, 0x18, 0xDC), 5.0f);
        dl->AddRect(ImVec2(p0.x + 14, p0.y + 12), ImVec2(p0.x + 390, p0.y + 42), Theme::kColBorderStrong, 5.0f);
        dl->AddText(ImVec2(p0.x + 24, p0.y + 19), Theme::kColText,
                    "DX12 3D Sandbox  |  Left-click cube: Raycast  |  Right-drag: Orbit");

        // Vurus geri bildirimi: "Aferin!"
        if (hit_banner_timer > 0.0f) {
            const float bw = 240.0f, bh = 52.0f;
            const ImVec2 b0(p0.x + (w - bw) * 0.5f, p0.y + 24.0f);
            dl->AddRectFilled(b0, ImVec2(b0.x + bw, b0.y + bh), IM_COL32(0x1A, 0x3A, 0x24, 0xF0), 6.0f);
            dl->AddRect(b0, ImVec2(b0.x + bw, b0.y + bh), Theme::kColSuccess, 6.0f, 0, 1.5f);
            ImGui::PushFont(font_bold);
            const ImVec2 tsz = ImGui::CalcTextSize("Aferin!");
            dl->AddText(ImVec2(b0.x + (bw - tsz.x) * 0.5f, b0.y + 8.0f), Theme::kColSuccess, "Aferin!");
            ImGui::PopFont();
            char sub[64]{};
            std::snprintf(sub, sizeof(sub), "Hit #%u  dist: %.2fm  (%d hits)", last_hit.body_id, last_hit.distance, hit_count);
            const ImVec2 ssz = ImGui::CalcTextSize(sub);
            dl->AddText(ImVec2(b0.x + (bw - ssz.x) * 0.5f, b0.y + 30.0f), Theme::kColTextBright, sub);
        }
    }

    // ========================================================================
    // Medya Goruntuleyici (PNG/JPG/MP3/MP4)
    // ========================================================================
    void RenderMediaViewer(float w, float h) {
        ImGui::SetCursorPos(ImVec2(24, 20));
        ImGui::PushFont(font_bold);
        ImGui::Text("Media Viewer  —  assets2d.dll / assetsvideo.dll");
        ImGui::PopFont();
        ImGui::SetCursorPos(ImVec2(24, 48));
        ImGui::TextColored(Theme::HexVec4(0x8B949E), "%s", media_path.empty() ? "Select an image, audio or video file from the sidebar." : media_path.c_str());

        if (media_tex.valid) {
            const float avail_w = std::max(120.0f, w - 48.0f);
            const float avail_h = std::max(120.0f, h - 104.0f);
            const float scale = std::min(avail_w / static_cast<float>(media_tex.width),
                                         avail_h / static_cast<float>(media_tex.height));
            const ImVec2 sz(media_tex.width * scale, media_tex.height * scale);
            ImGui::SetCursorPos(ImVec2(24 + (avail_w - sz.x) * 0.5f, 80 + (avail_h - sz.y) * 0.5f));
            ImGui::Image(ImTextureRef(static_cast<ImTextureID>(media_tex.gpu_srv.ptr)), sz);
        } else {
            const ImVec2 p0 = ImGui::GetWindowPos();
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImVec2 c0(p0.x + 24, p0.y + 84);
            const ImVec2 c1(p0.x + w - 24, p0.y + h - 24);
            dl->AddRectFilled(c0, c1, IM_COL32(0x18, 0x18, 0x18, 0xFF), 6.0f);
            dl->AddRect(c0, c1, Theme::kColBorderStrong, 6.0f);
            const char* hint = "PNG / JPG / MP3 / MP4 preview surface (DX12 SRV texture pipeline)";
            const ImVec2 hsz = ImGui::CalcTextSize(hint);
            dl->AddText(ImVec2((c0.x + c1.x - hsz.x) * 0.5f, (c0.y + c1.y - hsz.y) * 0.5f), Theme::kColTextMuted, hint);
        }
    }

    // ========================================================================
    // Pipeline Node Editor (imgui-node-editor)
    // ========================================================================
    void RenderNodeEditor(float w, float h) {
        if (!node_ctx) { return; }
        ed::SetCurrentEditor(node_ctx);
        ed::GetStyle().Colors[ed::StyleColor_Bg]   = Theme::HexVec4(0x181818);
        ed::GetStyle().Colors[ed::StyleColor_Grid] = Theme::HexVec4(0x2B2B2B);
        ed::Begin("BoostPipelineNodes", ImVec2(w, h));

        if (!nodes_initialized) {
            ed::SetNodePosition(1, ImVec2(40,  110));
            ed::SetNodePosition(2, ImVec2(260, 110));
            ed::SetNodePosition(3, ImVec2(500, 110));
            ed::SetNodePosition(4, ImVec2(760,  60));
            ed::SetNodePosition(5, ImVec2(760, 190));
            nodes_initialized = true;
        }

        auto draw_node = [](int id, const char* title, const char* subtitle, int in_pin, int out_pin) {
            ed::BeginNode(id);
            ImGui::TextUnformatted(title);
            ImGui::TextColored(Theme::HexVec4(0x8B949E), "%s", subtitle);
            if (in_pin > 0) {
                ed::BeginPin(in_pin, ed::PinKind::Input);
                ImGui::Text("-> In");
                ed::EndPin();
            }
            if (out_pin > 0) {
                if (in_pin > 0) { ImGui::SameLine(0, 32); }
                ed::BeginPin(out_pin, ed::PinKind::Output);
                ImGui::Text("Out ->");
                ed::EndPin();
            }
            ed::EndNode();
        };

        draw_node(1, "Source (.bst)",        "yeni.bst",         0, 11);
        draw_node(2, "compiler.dll",         "Lexer / IR",      12, 21);
        draw_node(3, "machinecompile.dll",   "Zero-Unit / x64", 22, 31);
        draw_node(4, "exe.dll / dll.dll",    "PE64 Emit",       32,  0);
        draw_node(5, "bib.dll + security",   "BOOSTBIB2+SHA256",33,  0);

        ed::Link(100, 11, 12, Theme::HexVec4(0x0078D4), 2.0f);
        ed::Link(101, 21, 22, Theme::HexVec4(0x4EC9B0), 2.0f);
        ed::Link(102, 31, 32, Theme::HexVec4(0xDCDCAA), 2.0f);
        ed::Link(103, 31, 33, Theme::HexVec4(0x3FB950), 2.0f);

        ed::End();
        ed::SetCurrentEditor(nullptr);
    }

    // ========================================================================
    // Supabase Paket Magazasi (packs.dll — E-posta + Parola ONLY!)
    // ========================================================================
    void RenderPackStore(float w, float h) {
        (void)h;
        ImGui::SetCursorPos(ImVec2(20, 16));
        ImGui::PushFont(font_bold);
        ImGui::Text("Boost 5.0 Pack Store  —  packs.dll (HTTPS)");
        ImGui::PopFont();

        std::lock_guard<std::mutex> lk(packs_mtx);
        ImGui::SetCursorPos(ImVec2(20, 44));
        ImGui::TextColored(Theme::HexVec4(0x8B949E), "Endpoint: %s  |  Status: %s",
                           pack_cfg_ok ? pack_cfg.supabase_url : "cli-wenitor.config missing",
                           packs_status.c_str());

        if (!latest_release_ver.empty()) {
            ImGui::SetCursorPos(ImVec2(20, 68));
            ImGui::TextColored(Theme::HexVec4(0x3FB950), "Latest active release: %s  (local: %s)",
                               latest_release_ver.c_str(), B5_VERSION_STRING);
        }

        const float table_y = latest_release_ver.empty() ? 76.0f : 98.0f;
        ImGui::SetCursorPos(ImVec2(20, table_y));
        if (!show_raw_json) {
            if (ImGui::BeginTable("##packs_table", 4,
                                  ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY,
                                  ImVec2(std::max(200.0f, w - 40.0f), std::max(120.0f, h - table_y - 20.0f)))) {
                ImGui::TableSetupColumn("Package", ImGuiTableColumnFlags_WidthFixed, 190.0f);
                ImGui::TableSetupColumn("Version", ImGuiTableColumnFlags_WidthFixed, 90.0f);
                ImGui::TableSetupColumn("Category", ImGuiTableColumnFlags_WidthFixed, 110.0f);
                ImGui::TableSetupColumn("Description", ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableHeadersRow();
                for (const auto& pi : pack_items) {
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn(); ImGui::TextUnformatted(pi.name.c_str());
                    ImGui::TableNextColumn(); ImGui::TextColored(Theme::HexVec4(0x4EC9B0), "%s", pi.version.c_str());
                    ImGui::TableNextColumn(); ImGui::TextColored(Theme::HexVec4(0x8B949E), "%s", pi.category.c_str());
                    ImGui::TableNextColumn(); ImGui::TextUnformatted(pi.description.c_str());
                }
                if (pack_items.empty()) {
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::TextColored(Theme::HexVec4(0x8B949E), packs_busy.load() ? "Loading..." : "No published packages returned.");
                }
                ImGui::EndTable();
            }
        } else {
            ImGui::BeginChild("##raw_json_box", ImVec2(w - 40.0f, h - table_y - 20.0f), true);
            ImGui::PushFont(font_code);
            ImGui::TextWrapped("%s", raw_packs_json.empty() ? "(empty)" : raw_packs_json.c_str());
            ImGui::PopFont();
            ImGui::EndChild();
        }
    }

    // ========================================================================
    // Telemetri (ImPlot 1.1 Spec API)
    // ========================================================================
    void RenderTelemetry(float w, float h) {
        ImGui::SetCursorPos(ImVec2(20, 14));
        ImGui::PushFont(font_bold);
        ImGui::Text("Telemetry  —  DX12 / ImPlot 1.1  (RX 580, CUDA: OFF)");
        ImGui::PopFont();

        const float plot_w = std::max(240.0f, (w - 56.0f) * 0.5f);
        const float plot_h = std::max(140.0f, (h - 70.0f) * 0.5f);

        ImGui::SetCursorPos(ImVec2(20, 44));
        if (ImPlot::BeginPlot("FPS History", ImVec2(plot_w, plot_h))) {
            ImPlot::SetupAxes("Sample", "FPS");
            ImPlot::SetupAxisLimits(ImAxis_Y1, 0.0, 144.0, ImPlotCond_Once);
            ImPlotSpec sp;
            sp.LineColor = Theme::HexVec4(0x3FB950);
            sp.LineWeight = 2.0f;
            ImPlot::PlotLine("FPS", hist_x.data(), hist_fps.data(), kHistLen, sp);
            sp.FillColor = Theme::HexVec4(0x3FB950, 0.18f);
            ImPlot::PlotShaded("FPS Fill", hist_x.data(), hist_fps.data(), kHistLen, 0.0, sp);
            ImPlot::EndPlot();
        }

        ImGui::SetCursorPos(ImVec2(36 + plot_w, 44));
        if (ImPlot::BeginPlot("Frame Time (ms)", ImVec2(plot_w, plot_h))) {
            ImPlot::SetupAxes("Sample", "ms");
            ImPlot::SetupAxisLimits(ImAxis_Y1, 0.0, 40.0, ImPlotCond_Once);
            ImPlotSpec sp;
            sp.LineColor = Theme::HexVec4(0x0078D4);
            sp.LineWeight = 2.0f;
            ImPlot::PlotLine("Frame ms", hist_x.data(), hist_ms.data(), kHistLen, sp);
            ImPlot::EndPlot();
        }

        ImGui::SetCursorPos(ImVec2(20, 56 + plot_h));
        if (ImPlot::BeginPlot("Process Memory (MB)", ImVec2(w - 40.0f, plot_h - 10.0f))) {
            ImPlot::SetupAxes("Sample", "MB");
            ImPlotSpec sp;
            sp.LineColor = Theme::HexVec4(0xDCDCAA);
            sp.LineWeight = 2.0f;
            ImPlot::PlotLine("Working Set MB", hist_x.data(), hist_mb.data(), kHistLen, sp);
            ImPlot::EndPlot();
        }
    }

    // ========================================================================
    // Alt Panel (TERMINAL | OUTPUT | PROBLEMS)
    // ========================================================================
    void RenderBottomPanel(float x, float y, float w, float h) {
        ImGui::SetNextWindowPos(ImVec2(x, y));
        ImGui::SetNextWindowSize(ImVec2(w, h));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        ImGui::PushStyleColor(ImGuiCol_WindowBg, Theme::HexVec4(0x181818));
        if (ImGui::Begin("##BottomPanel", nullptr,
                         ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                         ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            dl->AddLine(ImVec2(x, y), ImVec2(x + w, y), Theme::kColBorder, 1.0f);

            const float hdr_h = 30.0f;
            ImGui::SetCursorPos(ImVec2(12, 4));
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, Theme::HexVec4(0x2A2D2E));
            auto btab_btn = [&](const char* lbl, BottomTab t) {
                const bool act = (bottom_tab == t);
                ImGui::PushStyleColor(ImGuiCol_Text, act ? Theme::HexVec4(0xE8E8E8) : Theme::HexVec4(0x8B949E));
                if (ImGui::Button(lbl, ImVec2(0, 22))) { bottom_tab = t; }
                if (act) {
                    const ImVec2 r0 = ImGui::GetItemRectMin();
                    const ImVec2 r1 = ImGui::GetItemRectMax();
                    dl->AddLine(ImVec2(r0.x, r1.y + 2), ImVec2(r1.x, r1.y + 2), Theme::kColAccent, 2.0f);
                }
                ImGui::PopStyleColor();
            };
            btab_btn("TERMINAL", BottomTab::Terminal);
            ImGui::SameLine(0, 12);
            btab_btn("OUTPUT", BottomTab::Output);
            ImGui::SameLine(0, 12);
            btab_btn("PROBLEMS", BottomTab::Problems);
            ImGui::PopStyleColor(2);

            ImGui::SetCursorPos(ImVec2(w - 150, 4));
            ImGui::TextColored(Theme::HexVec4(0x8B949E), shell_bash ? "Shell: Bash" : "Shell: CMD");
            ImGui::SameLine(0, 10);
            if (ImGui::SmallButton("Clear")) {
                std::lock_guard<std::mutex> lk(log_mtx);
                if (bottom_tab == BottomTab::Terminal) { terminal_log.clear(); }
                else if (bottom_tab == BottomTab::Output) { output_log.clear(); }
            }

            const float body_h = std::max(40.0f, h - hdr_h - (bottom_tab == BottomTab::Terminal ? 32.0f : 4.0f));
            ImGui::SetCursorPos(ImVec2(12, hdr_h + 2));
            ImGui::PushFont(font_code);
            if (ImGui::BeginChild("##bottom_scroll", ImVec2(w - 24, body_h), false)) {
                if (bottom_tab == BottomTab::Terminal) {
                    std::lock_guard<std::mutex> lk(log_mtx);
                    for (const auto& entry : terminal_log) {
                        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(entry.color), "%s", entry.text.c_str());
                    }
                } else if (bottom_tab == BottomTab::Output) {
                    std::lock_guard<std::mutex> lk(log_mtx);
                    for (const auto& entry : output_log) {
                        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(entry.color), "%s", entry.text.c_str());
                    }
                } else {
                    if (!docs.empty()) {
                        const auto& st = docs[active_doc].compile_stats;
                        if (st.error_count == 0) {
                            ImGui::TextColored(Theme::HexVec4(0x3FB950), "No problems detected in %s.", docs[active_doc].name.c_str());
                        } else {
                            ImGui::TextColored(Theme::HexVec4(0xF85149), "[%u error(s)] %s", st.error_count, st.first_error);
                        }
                    }
                }
            }
            ImGui::EndChild();

            if (bottom_tab == BottomTab::Terminal) {
                ImGui::SetCursorPos(ImVec2(12, h - 29));
                ImGui::TextColored(Theme::HexVec4(0x0078D4), shell_bash ? "$" : ">");
                ImGui::SameLine(0, 6);
                ImGui::SetNextItemWidth(w - 110);
                if (ImGui::InputTextWithHint("##cmd_input", "Run command via compiler-cmd-runner.dll...",
                                             terminal_cmd, sizeof(terminal_cmd), ImGuiInputTextFlags_EnterReturnsTrue)) {
                    RunCommandAsync(terminal_cmd, shell_bash);
                    terminal_cmd[0] = '\0';
                }
                ImGui::SameLine(0, 6);
                if (ImGui::Button("Run", ImVec2(64, 23))) {
                    RunCommandAsync(terminal_cmd, shell_bash);
                    terminal_cmd[0] = '\0';
                }
            }
            ImGui::PopFont();
        }
        ImGui::End();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(2);
    }

    // ========================================================================
    // Durum Bari (24px)
    // ========================================================================
    void RenderStatusBar(float x, float y, float w, float h) {
        ImGui::SetNextWindowPos(ImVec2(x, y));
        ImGui::SetNextWindowSize(ImVec2(w, h));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        ImGui::PushStyleColor(ImGuiCol_WindowBg, Theme::HexVec4(0x181818));
        if (ImGui::Begin("##StatusBar", nullptr,
                         ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                         ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            dl->AddLine(ImVec2(x, y), ImVec2(x + w, y), Theme::kColBorder, 1.0f);

            // Sol mavi "Boost 5.0" rozeti
            dl->AddRectFilled(ImVec2(x, y), ImVec2(x + 88.0f, y + h), Theme::kColAccent);
            ImGui::PushFont(font_bold);
            dl->AddText(ImVec2(x + 12.0f, y + 4.0f), IM_COL32(255, 255, 255, 255), "Boost 5.0");
            ImGui::PopFont();

            const int ln = docs.empty() ? 1 : docs[active_doc].cursor_line;
            const int cl = docs.empty() ? 1 : docs[active_doc].cursor_col;
            char left_info[256]{};
            std::snprintf(left_info, sizeof(left_info),
                          "DX12:OK  |  packs.dll  |  %s  |  CUDA:OFF",
                          is_turkish ? "TR" : "EN");
            dl->AddText(ImVec2(x + 102.0f, y + 4.0f), Theme::kColText, left_info);

            if (toast_timer > 0.0f) {
                dl->AddText(ImVec2(x + 390.0f, y + 4.0f), Theme::kColSuccess, status_toast.c_str());
            }

            char right_info[192]{};
            std::snprintf(right_info, sizeof(right_info),
                          "%.0f FPS  |  %.0f MB  |  Ln %d, Col %d  |  UTF-8",
                          current_fps, current_mb, ln, cl);
            const ImVec2 rsz = ImGui::CalcTextSize(right_info);
            dl->AddText(ImVec2(w - rsz.x - 14.0f, y + 4.0f), Theme::kColText, right_info);
        }
        ImGui::End();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(2);
    }

    // ========================================================================
    // Komut Paleti Modali (Ctrl+Shift+P)
    // ========================================================================
    void RenderCommandPalette(float W, float H) {
        (void)H;
        struct PalCmd { const char* name; int action; };
        const PalCmd cmds[] = {
            { "View: Explorer & Code Editor",        0 },
            { "View: 3D Physics & Cube Raycast",     1 },
            { "View: Media Viewer",                  2 },
            { "View: Pipeline Node Editor",          3 },
            { "View: Pack Store (packs.dll)",        4 },
            { "View: Telemetry (ImPlot)",            5 },
            { "Build: Build EXE (cmd-runner-sdk)",   6 },
            { "Build: Build DLL (cmd-runner-sdk)",   7 },
            { "Build: Build BIB (cmd-runner-sdk)",   8 },
            { "Language: Toggle TR / EN (langs.dll)",9 },
            { "File: Open File...",                 10 },
            { "File: Save Active File",             11 },
            { "3D: Reset Physics World",            12 },
            { "Packs: Refresh & Check Updates",     13 },
            { "UI: Toggle Bottom Panel",            14 }
        };

        const float mw = std::min(560.0f, W - 80.0f);
        const float mh = 340.0f;
        ImGui::SetNextWindowPos(ImVec2((W - mw) * 0.5f, 52.0f));
        ImGui::SetNextWindowSize(ImVec2(mw, mh));
        ImGui::PushStyleColor(ImGuiCol_WindowBg, Theme::HexVec4(0x252526));
        ImGui::PushStyleColor(ImGuiCol_Border, Theme::HexVec4(0x3E3E42));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 6.0f);
        if (ImGui::Begin("##CommandPalette", &show_palette,
                         ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove)) {
            if (focus_palette_input) {
                ImGui::SetKeyboardFocusHere();
                focus_palette_input = false;
            }
            ImGui::SetNextItemWidth(-1);
            ImGui::InputTextWithHint("##pal_q", "Type a command...", palette_filter, sizeof(palette_filter));
            if (ImGui::IsKeyPressed(ImGuiKey_Escape)) { show_palette = false; }
            ImGui::Separator();

            const std::string q = LowerAscii(palette_filter);
            for (const auto& c : cmds) {
                if (!q.empty() && LowerAscii(c.name).find(q) == std::string::npos) { continue; }
                if (ImGui::Selectable(c.name, false, 0, ImVec2(0, 26))) {
                    switch (c.action) {
                        case 0: active_tab = ActivityTab::Explorer; break;
                        case 1: active_tab = ActivityTab::Physics3D; break;
                        case 2: active_tab = ActivityTab::Media; break;
                        case 3: active_tab = ActivityTab::Nodes; break;
                        case 4: active_tab = ActivityTab::Packs; if (!packs_auto_fetched) FetchPacksAsync(); break;
                        case 5: active_tab = ActivityTab::Telemetry; break;
                        case 6: TriggerBuild("EXE"); break;
                        case 7: TriggerBuild("DLL"); break;
                        case 8: TriggerBuild("BIB"); break;
                        case 9: ToggleLanguage(); break;
                        case 10: OpenFileWithNfd(); break;
                        case 11: SaveActiveDoc(); break;
                        case 12: InitPhysicsWorld(); break;
                        case 13: FetchPacksAsync(); break;
                        case 14: show_bottom = !show_bottom; break;
                    }
                    show_palette = false;
                    palette_filter[0] = '\0';
                }
            }
        }
        ImGui::End();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor(2);
    }
};

IdeApp* g_app = nullptr;

LRESULT WINAPI WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam)) {
        return TRUE;
    }
    switch (msg) {
        case WM_SIZE:
            if (g_app && g_app->dx.device && wParam != SIZE_MINIMIZED) {
                const UINT nw = static_cast<UINT>(LOWORD(lParam));
                const UINT nh = static_cast<UINT>(HIWORD(lParam));
                if (nw > 0 && nh > 0) {
                    g_app->dx.Resize(nw, nh);
                }
            }
            return 0;
        case WM_SYSCOMMAND:
            if ((wParam & 0xfff0) == SC_KEYMENU) { return 0; }
            break;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hWnd, msg, wParam, lParam);
}

bool VerifyAllDllsPresent(int& out_ok, int& out_total) {
    static constexpr const wchar_t* kAllDlls[] = {
        L"boost.dll", L"boostsecurity.dll", L"32.dll", L"64.dll",
        L"bib.dll", L"exe.dll", L"dll.dll", L"machinecompile.dll",
        L"boostide-physics.dll", L"compiler.dll", L"compiler-cmd-runner.dll",
        L"codesboost.dll", L"memory.dll", L"dllrun.dll", L"bibrun.dll",
        L"boostrun.dll", L"3d-frameworks-2d-frameworks.dll", L"assets2d.dll",
        L"assetsvideo.dll", L"http-https-wwwroot-ethernet-internet.dll",
        L"fiber.dll", L"tr-TR.dll", L"en-EN.dll", L"langs.dll",
        L"cmd-runner-sdk.dll", L"packs.dll"
    };
    out_ok = 0;
    out_total = static_cast<int>(sizeof(kAllDlls) / sizeof(kAllDlls[0]));
    const auto dir = GetExeDir();
    for (const wchar_t* name : kAllDlls) {
        const auto full = dir / name;
        HMODULE mod = LoadLibraryW(full.c_str());
        if (mod) {
            ++out_ok;
        } else {
            PrintStdout("MISSING/FAIL DLL: %ls (err=%lu)\n", name, GetLastError());
        }
    }
    return out_ok == out_total;
}

void LoadFonts(ImGuiIO& io, IdeApp& app) {
    ImFontConfig ui_cfg{};
    ui_cfg.FontLoaderFlags = ImGuiFreeTypeLoaderFlags_LightHinting;
    if (std::filesystem::exists("C:/Windows/Fonts/segoeui.ttf")) {
        app.font_ui = io.Fonts->AddFontFromFileTTF("C:/Windows/Fonts/segoeui.ttf", 15.5f, &ui_cfg);
    } else {
        app.font_ui = io.Fonts->AddFontDefault();
    }

    ImFontConfig bold_cfg = ui_cfg;
    if (std::filesystem::exists("C:/Windows/Fonts/segoeuib.ttf")) {
        app.font_bold = io.Fonts->AddFontFromFileTTF("C:/Windows/Fonts/segoeuib.ttf", 15.5f, &bold_cfg);
    } else {
        app.font_bold = app.font_ui;
    }

    ImFontConfig code_cfg{};
    code_cfg.FontLoaderFlags = ImGuiFreeTypeLoaderFlags_LightHinting;
    if (std::filesystem::exists("C:/Windows/Fonts/CascadiaCode.ttf")) {
        app.font_code = io.Fonts->AddFontFromFileTTF("C:/Windows/Fonts/CascadiaCode.ttf", 14.5f, &code_cfg);
    } else if (std::filesystem::exists("C:/Windows/Fonts/consola.ttf")) {
        app.font_code = io.Fonts->AddFontFromFileTTF("C:/Windows/Fonts/consola.ttf", 14.5f, &code_cfg);
    } else {
        app.font_code = app.font_ui;
    }
    io.FontDefault = app.font_ui;
}

} // namespace

// ============================================================================
// 5. Giris Noktasi (wWinMain)
// ============================================================================
int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, LPWSTR, int nShowCmd) {
    // Komut satiri bayraklarini ayristir
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    bool self_test = false;
    std::string screenshot_path;
    for (int i = 1; i < argc; ++i) {
        std::wstring a = argv[i];
        if (a == L"--self-test") {
            self_test = true;
        } else if (a == L"--screenshot" && i + 1 < argc) {
            screenshot_path = WideToUtf8(argv[++i]);
        }
    }
    if (argv) { LocalFree(argv); }

    const bool headless = self_test || !screenshot_path.empty();

    // PerMonitorV2 DPI farkindaligi
    ImGui_ImplWin32_EnableDpiAwareness();

    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_CLASSDC;
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = hInstance;
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"Boost50IDEWindowClass";
    RegisterClassExW(&wc);

    const DWORD win_style = WS_OVERLAPPEDWINDOW;
    RECT rc{ 0, 0, 1440, 900 };
    AdjustWindowRect(&rc, win_style, FALSE);

    HWND hwnd = CreateWindowExW(
        0, wc.lpszClassName, L"Boost 5.0 IDE",
        win_style, CW_USEDEFAULT, CW_USEDEFAULT,
        rc.right - rc.left, rc.bottom - rc.top,
        nullptr, nullptr, hInstance, nullptr
    );
    if (!hwnd) {
        UnregisterClassW(wc.lpszClassName, hInstance);
        return 1;
    }

    // Windows 11 koyu baslik cubugu (DWM)
    BOOL dark = TRUE;
    DwmSetWindowAttribute(hwnd, 20 /* DWMWA_USE_IMMUTABLE_DARK_MODE */, &dark, sizeof(dark));
    COLORREF cap = RGB(0x18, 0x18, 0x18);
    DwmSetWindowAttribute(hwnd, 35 /* DWMWA_CAPTION_COLOR */, &cap, sizeof(cap));

    IdeApp app;
    g_app = &app;
    Dx12::g_dx_for_callbacks = &app.dx;

    if (!app.dx.Init(hwnd, 1440, 900)) {
        PrintStdout("ERROR: DX12 initialization failed\n");
        DestroyWindow(hwnd);
        UnregisterClassW(wc.lpszClassName, hInstance);
        return 2;
    }

    if (!headless) {
        ShowWindow(hwnd, nShowCmd);
    } else if (!screenshot_path.empty()) {
        ShowWindow(hwnd, SW_SHOWNOACTIVATE);
    }
    UpdateWindow(hwnd);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImPlot::CreateContext();

    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    io.IniFilename = nullptr;

    Theme::ApplyVsCodeDarkModern();
    LoadFonts(io, app);

    ImGui_ImplWin32_Init(hwnd);

    ImGui_ImplDX12_InitInfo init_info{};
    init_info.Device               = app.dx.device.Get();
    init_info.CommandQueue         = app.dx.cmd_queue.Get();
    init_info.NumFramesInFlight    = Dx12::kNumFramesInFlight;
    init_info.RTVFormat            = DXGI_FORMAT_R8G8B8A8_UNORM;
    init_info.DSVFormat            = DXGI_FORMAT_UNKNOWN;
    init_info.SrvDescriptorHeap    = app.dx.srv_alloc.heap.Get();
    init_info.SrvDescriptorAllocFn = Dx12::SrvAllocCallback;
    init_info.SrvDescriptorFreeFn  = Dx12::SrvFreeCallback;
    ImGui_ImplDX12_Init(&init_info);

    app.Init(hwnd, headless);

    int dll_ok = 0, dll_total = 0;
    const bool dlls_ok = self_test ? VerifyAllDllsPresent(dll_ok, dll_total) : true;

    const int max_frames = self_test ? 4 : (!screenshot_path.empty() ? 8 : 0);
    int frame_count = 0;
    bool screenshot_ok = true;

    LARGE_INTEGER qpc_freq{}, qpc_prev{};
    QueryPerformanceFrequency(&qpc_freq);
    QueryPerformanceCounter(&qpc_prev);

    const float clear_col[4] = { 0x18 / 255.0f, 0x18 / 255.0f, 0x18 / 255.0f, 1.0f };

    MSG msg{};
    while (app.running) {
        while (PeekMessageW(&msg, nullptr, 0U, 0U, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            if (msg.message == WM_QUIT) {
                app.running = false;
            }
        }
        if (!app.running) { break; }

        if (!headless && app.dx.swap_occluded && app.dx.swap_chain->Present(0, DXGI_PRESENT_TEST) == DXGI_STATUS_OCCLUDED) {
            Sleep(10);
            continue;
        }
        app.dx.swap_occluded = false;

        LARGE_INTEGER now{};
        QueryPerformanceCounter(&now);
        float dt = static_cast<float>(now.QuadPart - qpc_prev.QuadPart) / static_cast<float>(qpc_freq.QuadPart);
        qpc_prev = now;
        if (headless) { dt = 1.0f / 60.0f; }

        app.Tick(dt);

        ImGui_ImplDX12_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        app.RenderFrame();
        ImGui::Render();

        // DX12 kare kaydi
        Dx12::FrameContext& fc = app.dx.frames[app.dx.frame_index % Dx12::kNumFramesInFlight];
        if (fc.fence_value != 0 && app.dx.fence->GetCompletedValue() < fc.fence_value) {
            app.dx.fence->SetEventOnCompletion(fc.fence_value, app.dx.fence_event);
            WaitForSingleObject(app.dx.fence_event, 5000);
        }
        fc.allocator->Reset();

        const UINT bb_idx = app.dx.swap_chain->GetCurrentBackBufferIndex();
        ID3D12Resource* bb = app.dx.rt_resources[bb_idx].Get();

        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type                   = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource   = bb;
        barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
        barrier.Transition.StateAfter  = D3D12_RESOURCE_STATE_RENDER_TARGET;

        app.dx.cmd_list->Reset(fc.allocator.Get(), nullptr);
        app.dx.cmd_list->ResourceBarrier(1, &barrier);
        app.dx.cmd_list->ClearRenderTargetView(app.dx.rt_descriptors[bb_idx], clear_col, 0, nullptr);
        app.dx.cmd_list->OMSetRenderTargets(1, &app.dx.rt_descriptors[bb_idx], FALSE, nullptr);
        ID3D12DescriptorHeap* heaps[] = { app.dx.srv_alloc.heap.Get() };
        app.dx.cmd_list->SetDescriptorHeaps(1, heaps);
        ImGui_ImplDX12_RenderDrawData(ImGui::GetDrawData(), app.dx.cmd_list.Get());

        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
        barrier.Transition.StateAfter  = D3D12_RESOURCE_STATE_PRESENT;
        app.dx.cmd_list->ResourceBarrier(1, &barrier);
        app.dx.cmd_list->Close();

        ID3D12CommandList* lists[] = { app.dx.cmd_list.Get() };
        app.dx.cmd_queue->ExecuteCommandLists(1, lists);

        const UINT64 fv = ++app.dx.fence_last_signaled;
        app.dx.cmd_queue->Signal(app.dx.fence.Get(), fv);
        fc.fence_value = fv;

        ++frame_count;

        // Screenshot yakalama: son karede Present oncesi gercek backbuffer'i oku
        if (!screenshot_path.empty() && frame_count == max_frames) {
            app.dx.FlushGpu();
            screenshot_ok = app.dx.SaveBackBufferBmp(bb, screenshot_path);
            PrintStdout("SCREENSHOT %s: %s\n", screenshot_ok ? "OK" : "FAIL", screenshot_path.c_str());
        }

        const HRESULT hr = app.dx.swap_chain->Present(headless ? 0 : 1, 0);
        app.dx.swap_occluded = (hr == DXGI_STATUS_OCCLUDED);
        ++app.dx.frame_index;

        if (max_frames > 0 && frame_count >= max_frames) {
            break;
        }
    }

    app.dx.FlushGpu();
    ImGui_ImplDX12_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImPlot::DestroyContext();
    ImGui::DestroyContext();
    app.Shutdown();
    app.dx.Shutdown();

    DestroyWindow(hwnd);
    UnregisterClassW(wc.lpszClassName, hInstance);
    g_app = nullptr;
    Dx12::g_dx_for_callbacks = nullptr;

    if (self_test) {
        PrintStdout("BoostIDE self-test: dx12=OK adapter=\"%s\" dlls=%d/%d frames=%d\n",
                    app.dx.adapter_name.c_str(), dll_ok, dll_total, frame_count);
        return (dlls_ok && frame_count == 4) ? 0 : 3;
    }
    if (!screenshot_path.empty()) {
        return screenshot_ok ? 0 : 4;
    }
    return 0;
}
