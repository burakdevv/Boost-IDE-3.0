/**
 * @file    dx12_context.cpp
 * @module  BoostIDE.Render.DX12
 * @purpose DirectX 12 swapchain, SRV free-list yonetimi, GPU doku yukleme ve BMP yakalama.
 */
#include "dx12_context.h"

#include <d3dcompiler.h>
#include <algorithm>
#include <cstring>
#include <fstream>

namespace boost_ide::dx12 {

namespace {

std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    const int size = ::WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()),
                                           nullptr, 0, nullptr, nullptr);
    if (size <= 0) return {};
    std::string out(static_cast<size_t>(size), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()),
                           out.data(), size, nullptr, nullptr);
    return out;
}

uint32_t AlignUp(uint32_t value, uint32_t alignment) noexcept {
    return (value + (alignment - 1u)) & ~(alignment - 1u);
}

#pragma pack(push, 1)
struct BmpFileHeader {
    uint16_t bfType = 0x4D42; // "BM"
    uint32_t bfSize = 0;
    uint16_t bfReserved1 = 0;
    uint16_t bfReserved2 = 0;
    uint32_t bfOffBits = 54;
};

struct BmpInfoHeader {
    uint32_t biSize = 40;
    int32_t  biWidth = 0;
    int32_t  biHeight = 0;
    uint16_t biPlanes = 1;
    uint16_t biBitCount = 24;
    uint32_t biCompression = 0;
    uint32_t biSizeImage = 0;
    int32_t  biXPelsPerMeter = 2835;
    int32_t  biYPelsPerMeter = 2835;
    uint32_t biClrUsed = 0;
    uint32_t biClrImportant = 0;
};
#pragma pack(pop)

} // namespace

Dx12Context::~Dx12Context() {
    Shutdown();
}

bool Dx12Context::Initialize(HWND hwnd, uint32_t width, uint32_t height, std::string& outError) {
    if (m_initialized) {
        return true;
    }

    m_width = std::max(width, 1u);
    m_height = std::max(height, 1u);

    // D3D12 cekirdek DLL varligini kontrol et.
    m_hasD3D12Dll        = (::GetModuleHandleW(L"d3d12.dll") != nullptr) || (::LoadLibraryW(L"d3d12.dll") != nullptr);
    m_hasD3DCompiler47Dll = (::GetModuleHandleW(L"d3dcompiler_47.dll") != nullptr) || (::LoadLibraryW(L"d3dcompiler_47.dll") != nullptr);

    HRESULT hr = ::CreateDXGIFactory1(IID_PPV_ARGS(&m_factory));
    if (FAILED(hr)) {
        outError = "DXGI Factory olusturulamadi.";
        return false;
    }

    BOOL allowTearing = FALSE;
    if (SUCCEEDED(m_factory->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING,
                                                 &allowTearing, sizeof(allowTearing)))) {
        m_tearingSupport = (allowTearing == TRUE);
    }

    // Donanim adaptorunu sec (AMD RX 580 dahil tum DX12 GPU'lar).
    ComPtr<IDXGIAdapter1> chosenAdapter;
    for (UINT i = 0;; ++i) {
        ComPtr<IDXGIAdapter1> adapter;
        if (m_factory->EnumAdapters1(i, &adapter) == DXGI_ERROR_NOT_FOUND) {
            break;
        }
        DXGI_ADAPTER_DESC1 desc{};
        adapter->GetDesc1(&desc);
        if ((desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0) {
            continue;
        }
        if (SUCCEEDED(::D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0,
                                          IID_PPV_ARGS(&m_device)))) {
            chosenAdapter = adapter;
            m_adapterName = WideToUtf8(desc.Description);
            break;
        }
    }

    // Donanim GPU yoksa WARP yazilim aygitina guvenli geri donus (fallback).
    if (!m_device) {
        ComPtr<IDXGIAdapter> warp;
        if (SUCCEEDED(m_factory->EnumWarpAdapter(IID_PPV_ARGS(&warp)))) {
            if (SUCCEEDED(::D3D12CreateDevice(warp.Get(), D3D_FEATURE_LEVEL_11_0,
                                              IID_PPV_ARGS(&m_device)))) {
                m_adapterName = "Microsoft WARP (Software)";
            }
        }
    }
    if (!m_device) {
        outError = "D3D12 cihazi olusturulamadi (donanim veya WARP bulunamadi).";
        return false;
    }

    // D3D12Core.dll genellikle D3D12CreateDevice sirasinda yuklenir.
    m_hasD3D12CoreDll = (::GetModuleHandleW(L"D3D12Core.dll") != nullptr);

    D3D12_COMMAND_QUEUE_DESC qDesc{};
    qDesc.Type  = D3D12_COMMAND_LIST_TYPE_DIRECT;
    qDesc.Flags = D3D12_COMMAND_QUEUE_FLAG_NONE;
    if (FAILED(m_device->CreateCommandQueue(&qDesc, IID_PPV_ARGS(&m_commandQueue)))) {
        outError = "D3D12 komut kuyrugu olusturulamadi.";
        return false;
    }

    // Swapchain (flip-discard model, dusuk gecikme).
    DXGI_SWAP_CHAIN_DESC1 scDesc{};
    scDesc.BufferCount      = kNumBackBuffers;
    scDesc.Width            = m_width;
    scDesc.Height           = m_height;
    scDesc.Format           = DXGI_FORMAT_R8G8B8A8_UNORM;
    scDesc.Flags            = m_tearingSupport ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0;
    scDesc.BufferUsage      = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    scDesc.SampleDesc.Count = 1;
    scDesc.SwapEffect       = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    scDesc.AlphaMode        = DXGI_ALPHA_MODE_UNSPECIFIED;

    ComPtr<IDXGISwapChain1> swapChain1;
    hr = m_factory->CreateSwapChainForHwnd(m_commandQueue.Get(), hwnd, &scDesc,
                                           nullptr, nullptr, &swapChain1);
    if (FAILED(hr) || FAILED(swapChain1.As(&m_swapChain))) {
        outError = "DXGI SwapChain olusturulamadi.";
        return false;
    }
    m_factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);

    // RTV descriptor heap.
    D3D12_DESCRIPTOR_HEAP_DESC rtvHeapDesc{};
    rtvHeapDesc.Type           = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    rtvHeapDesc.NumDescriptors = kNumBackBuffers;
    rtvHeapDesc.Flags          = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
    if (FAILED(m_device->CreateDescriptorHeap(&rtvHeapDesc, IID_PPV_ARGS(&m_rtvHeap)))) {
        outError = "RTV descriptor heap olusturulamadi.";
        return false;
    }
    m_rtvDescriptorSize = m_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);

    // SRV descriptor heap (ImGui font atlasi + 3D viewport + media dokulari).
    D3D12_DESCRIPTOR_HEAP_DESC srvHeapDesc{};
    srvHeapDesc.Type           = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    srvHeapDesc.NumDescriptors = kSrvHeapCapacity;
    srvHeapDesc.Flags          = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    if (FAILED(m_device->CreateDescriptorHeap(&srvHeapDesc, IID_PPV_ARGS(&m_srvHeap)))) {
        outError = "SRV descriptor heap olusturulamadi.";
        return false;
    }
    m_srvDescriptorSize = m_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

    // Serbest listeyi ters sirayla doldur (indeks 0 ilk tahsis edilir).
    m_srvFreeIndices.reserve(kSrvHeapCapacity);
    for (int i = static_cast<int>(kSrvHeapCapacity) - 1; i >= 0; --i) {
        m_srvFreeIndices.push_back(static_cast<uint32_t>(i));
    }

    // Kare komut tahsis edicileri.
    for (uint32_t i = 0; i < kNumFramesInFlight; ++i) {
        if (FAILED(m_device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
                                                    IID_PPV_ARGS(&m_frames[i].allocator)))) {
            outError = "Komut tahsis edicisi (CommandAllocator) olusturulamadi.";
            return false;
        }
    }

    if (FAILED(m_device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT,
                                           m_frames[0].allocator.Get(), nullptr,
                                           IID_PPV_ARGS(&m_commandList)))) {
        outError = "Grafik komut listesi olusturulamadi.";
        return false;
    }
    m_commandList->Close();

    if (FAILED(m_device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&m_fence)))) {
        outError = "D3D12 Fence olusturulamadi.";
        return false;
    }
    m_fenceEvent = ::CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (m_fenceEvent == nullptr) {
        outError = "Fence olay tutamaci olusturulamadi.";
        return false;
    }

    CreateRenderTargetViews();
    m_initialized = true;
    return true;
}

void Dx12Context::Shutdown() noexcept {
    if (!m_initialized) {
        return;
    }
    WaitForGpu();
    ReleaseRenderTargetViews();
    if (m_fenceEvent != nullptr) {
        ::CloseHandle(m_fenceEvent);
        m_fenceEvent = nullptr;
    }
    m_fence.Reset();
    m_commandList.Reset();
    for (auto& frame : m_frames) {
        frame.allocator.Reset();
        frame.fenceValue = 0;
    }
    m_srvHeap.Reset();
    m_rtvHeap.Reset();
    m_swapChain.Reset();
    m_commandQueue.Reset();
    m_device.Reset();
    m_factory.Reset();
    m_srvFreeIndices.clear();
    m_initialized = false;
}

void Dx12Context::CreateRenderTargetViews() {
    D3D12_CPU_DESCRIPTOR_HANDLE handle = m_rtvHeap->GetCPUDescriptorHandleForHeapStart();
    for (uint32_t i = 0; i < kNumBackBuffers; ++i) {
        m_rtvHandles[i] = handle;
        m_swapChain->GetBuffer(i, IID_PPV_ARGS(&m_renderTargets[i]));
        m_device->CreateRenderTargetView(m_renderTargets[i].Get(), nullptr, handle);
        handle.ptr += m_rtvDescriptorSize;
    }
}

void Dx12Context::ReleaseRenderTargetViews() noexcept {
    for (uint32_t i = 0; i < kNumBackBuffers; ++i) {
        m_renderTargets[i].Reset();
    }
}

void Dx12Context::Resize(uint32_t width, uint32_t height) {
    if (!m_initialized || width == 0 || height == 0) {
        return;
    }
    if (width == m_width && height == m_height) {
        return;
    }
    WaitForGpu();
    ReleaseRenderTargetViews();

    const UINT flags = m_tearingSupport ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0;
    if (SUCCEEDED(m_swapChain->ResizeBuffers(kNumBackBuffers, width, height,
                                             DXGI_FORMAT_R8G8B8A8_UNORM, flags))) {
        m_width = width;
        m_height = height;
    }
    CreateRenderTargetViews();
}

void Dx12Context::WaitForFrame(uint32_t frameIndex) noexcept {
    const uint64_t val = m_frames[frameIndex].fenceValue;
    if (val != 0 && m_fence->GetCompletedValue() < val) {
        m_fence->SetEventOnCompletion(val, m_fenceEvent);
        ::WaitForSingleObject(m_fenceEvent, 5000);
    }
}

void Dx12Context::WaitForGpu() noexcept {
    if (!m_commandQueue || !m_fence || m_fenceEvent == nullptr) {
        return;
    }
    const uint64_t signalVal = m_nextFenceValue++;
    if (SUCCEEDED(m_commandQueue->Signal(m_fence.Get(), signalVal))) {
        if (m_fence->GetCompletedValue() < signalVal) {
            m_fence->SetEventOnCompletion(signalVal, m_fenceEvent);
            ::WaitForSingleObject(m_fenceEvent, 5000);
        }
    }
}

ID3D12GraphicsCommandList* Dx12Context::BeginFrame(const float clearColor[4]) {
    WaitForFrame(m_frameIndex);

    FrameContext& frame = m_frames[m_frameIndex];
    frame.allocator->Reset();
    m_commandList->Reset(frame.allocator.Get(), nullptr);

    m_currentBackBuffer = m_swapChain->GetCurrentBackBufferIndex();

    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type                   = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource   = m_renderTargets[m_currentBackBuffer].Get();
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
    barrier.Transition.StateAfter  = D3D12_RESOURCE_STATE_RENDER_TARGET;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    m_commandList->ResourceBarrier(1, &barrier);

    m_commandList->ClearRenderTargetView(m_rtvHandles[m_currentBackBuffer], clearColor, 0, nullptr);
    m_commandList->OMSetRenderTargets(1, &m_rtvHandles[m_currentBackBuffer], FALSE, nullptr);

    ID3D12DescriptorHeap* heaps[] = { m_srvHeap.Get() };
    m_commandList->SetDescriptorHeaps(1, heaps);

    return m_commandList.Get();
}

void Dx12Context::BindBackBufferTarget(ID3D12GraphicsCommandList* cmdList) noexcept {
    if (cmdList == nullptr) return;
    cmdList->OMSetRenderTargets(1, &m_rtvHandles[m_currentBackBuffer], FALSE, nullptr);
    D3D12_VIEWPORT vp{ 0.0f, 0.0f, static_cast<float>(m_width), static_cast<float>(m_height), 0.0f, 1.0f };
    D3D12_RECT sc{ 0, 0, static_cast<LONG>(m_width), static_cast<LONG>(m_height) };
    cmdList->RSSetViewports(1, &vp);
    cmdList->RSSetScissorRects(1, &sc);
    ID3D12DescriptorHeap* heaps[] = { m_srvHeap.Get() };
    cmdList->SetDescriptorHeaps(1, heaps);
}

void Dx12Context::EndFrame(bool vsync) {
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type                   = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource   = m_renderTargets[m_currentBackBuffer].Get();
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
    barrier.Transition.StateAfter  = D3D12_RESOURCE_STATE_PRESENT;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    m_commandList->ResourceBarrier(1, &barrier);

    m_commandList->Close();
    ID3D12CommandList* lists[] = { m_commandList.Get() };
    m_commandQueue->ExecuteCommandLists(1, lists);

    const UINT syncInterval = vsync ? 1u : 0u;
    const UINT presentFlags = (!vsync && m_tearingSupport) ? DXGI_PRESENT_ALLOW_TEARING : 0u;
    m_swapChain->Present(syncInterval, presentFlags);

    const uint64_t signalVal = m_nextFenceValue++;
    m_commandQueue->Signal(m_fence.Get(), signalVal);
    m_frames[m_frameIndex].fenceValue = signalVal;
    m_frameIndex = (m_frameIndex + 1u) % kNumFramesInFlight;
}

void Dx12Context::AllocSrvDescriptor(D3D12_CPU_DESCRIPTOR_HANDLE* outCpu,
                                     D3D12_GPU_DESCRIPTOR_HANDLE* outGpu) noexcept {
    if (m_srvFreeIndices.empty()) {
        outCpu->ptr = 0;
        outGpu->ptr = 0;
        return;
    }
    const uint32_t idx = m_srvFreeIndices.back();
    m_srvFreeIndices.pop_back();

    outCpu->ptr = m_srvHeap->GetCPUDescriptorHandleForHeapStart().ptr +
                  static_cast<SIZE_T>(idx) * m_srvDescriptorSize;
    outGpu->ptr = m_srvHeap->GetGPUDescriptorHandleForHeapStart().ptr +
                  static_cast<UINT64>(idx) * m_srvDescriptorSize;
}

void Dx12Context::FreeSrvDescriptor(D3D12_CPU_DESCRIPTOR_HANDLE cpu,
                                    D3D12_GPU_DESCRIPTOR_HANDLE /*gpu*/) noexcept {
    const SIZE_T start = m_srvHeap->GetCPUDescriptorHandleForHeapStart().ptr;
    if (cpu.ptr < start) {
        return;
    }
    const uint32_t idx = static_cast<uint32_t>((cpu.ptr - start) / m_srvDescriptorSize);
    if (idx < kSrvHeapCapacity) {
        m_srvFreeIndices.push_back(idx);
    }
}

bool Dx12Context::CreateTextureRGBA(const uint8_t* rgba, uint32_t width, uint32_t height,
                                    TextureHandle& outTex, std::string& outError) {
    if (!m_initialized || rgba == nullptr || width == 0 || height == 0) {
        outError = "Gecersiz doku verisi veya DX12 baglami.";
        return false;
    }
    DestroyTexture(outTex);

    // 1) GPU DEFAULT heap doku kaynagi.
    D3D12_HEAP_PROPERTIES defaultHeap{};
    defaultHeap.Type = D3D12_HEAP_TYPE_DEFAULT;

    D3D12_RESOURCE_DESC texDesc{};
    texDesc.Dimension        = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    texDesc.Width            = width;
    texDesc.Height           = height;
    texDesc.DepthOrArraySize = 1;
    texDesc.MipLevels        = 1;
    texDesc.Format           = DXGI_FORMAT_R8G8B8A8_UNORM;
    texDesc.SampleDesc.Count = 1;
    texDesc.Layout           = D3D12_TEXTURE_LAYOUT_UNKNOWN;

    if (FAILED(m_device->CreateCommittedResource(
            &defaultHeap, D3D12_HEAP_FLAG_NONE, &texDesc,
            D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
            IID_PPV_ARGS(&outTex.resource)))) {
        outError = "GPU doku kaynagi olusturulamadi.";
        return false;
    }

    // 2) Upload tamponu (satir araligi 256 bayt hizali).
    const uint32_t rowBytes    = width * 4u;
    const uint32_t uploadPitch = AlignUp(rowBytes, D3D12_TEXTURE_DATA_PITCH_ALIGNMENT);
    const uint64_t uploadSize  = static_cast<uint64_t>(uploadPitch) * height;

    D3D12_HEAP_PROPERTIES uploadHeap{};
    uploadHeap.Type = D3D12_HEAP_TYPE_UPLOAD;

    D3D12_RESOURCE_DESC bufDesc{};
    bufDesc.Dimension        = D3D12_RESOURCE_DIMENSION_BUFFER;
    bufDesc.Width            = uploadSize;
    bufDesc.Height           = 1;
    bufDesc.DepthOrArraySize = 1;
    bufDesc.MipLevels        = 1;
    bufDesc.Format           = DXGI_FORMAT_UNKNOWN;
    bufDesc.SampleDesc.Count = 1;
    bufDesc.Layout           = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

    ComPtr<ID3D12Resource> uploadBuf;
    if (FAILED(m_device->CreateCommittedResource(
            &uploadHeap, D3D12_HEAP_FLAG_NONE, &bufDesc,
            D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
            IID_PPV_ARGS(&uploadBuf)))) {
        outTex.resource.Reset();
        outError = "Doku yukleme tamponu (upload buffer) olusturulamadi.";
        return false;
    }

    uint8_t* mapped = nullptr;
    D3D12_RANGE emptyRange{ 0, 0 };
    if (FAILED(uploadBuf->Map(0, &emptyRange, reinterpret_cast<void**>(&mapped)))) {
        outTex.resource.Reset();
        outError = "Yukleme tamponu bellege eslenemedi.";
        return false;
    }
    for (uint32_t y = 0; y < height; ++y) {
        std::memcpy(mapped + static_cast<size_t>(y) * uploadPitch,
                    rgba + static_cast<size_t>(y) * rowBytes,
                    rowBytes);
    }
    uploadBuf->Unmap(0, nullptr);

    // 3) Kisa omurlu kopyalama komut listesi ile GPU'ya aktar.
    ComPtr<ID3D12CommandAllocator> cmdAlloc;
    ComPtr<ID3D12GraphicsCommandList> cmdList;
    if (FAILED(m_device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&cmdAlloc))) ||
        FAILED(m_device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, cmdAlloc.Get(),
                                           nullptr, IID_PPV_ARGS(&cmdList)))) {
        outTex.resource.Reset();
        outError = "Doku yukleme komut listesi olusturulamadi.";
        return false;
    }

    D3D12_TEXTURE_COPY_LOCATION dst{};
    dst.pResource        = outTex.resource.Get();
    dst.Type             = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    dst.SubresourceIndex = 0;

    D3D12_TEXTURE_COPY_LOCATION src{};
    src.pResource                          = uploadBuf.Get();
    src.Type                               = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    src.PlacedFootprint.Offset             = 0;
    src.PlacedFootprint.Footprint.Format   = DXGI_FORMAT_R8G8B8A8_UNORM;
    src.PlacedFootprint.Footprint.Width    = width;
    src.PlacedFootprint.Footprint.Height   = height;
    src.PlacedFootprint.Footprint.Depth    = 1;
    src.PlacedFootprint.Footprint.RowPitch = uploadPitch;

    cmdList->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);

    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type                   = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource   = outTex.resource.Get();
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
    barrier.Transition.StateAfter  = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    cmdList->ResourceBarrier(1, &barrier);

    cmdList->Close();
    ID3D12CommandList* lists[] = { cmdList.Get() };
    m_commandQueue->ExecuteCommandLists(1, lists);
    WaitForGpu();

    // 4) SRV descriptor olustur.
    AllocSrvDescriptor(&outTex.cpuHandle, &outTex.gpuHandle);
    if (outTex.cpuHandle.ptr == 0) {
        outTex.resource.Reset();
        outError = "SRV descriptor havuzu doldu.";
        return false;
    }

    D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc{};
    srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srvDesc.Format                  = DXGI_FORMAT_R8G8B8A8_UNORM;
    srvDesc.ViewDimension           = D3D12_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Texture2D.MipLevels     = 1;
    m_device->CreateShaderResourceView(outTex.resource.Get(), &srvDesc, outTex.cpuHandle);

    outTex.width  = width;
    outTex.height = height;
    return true;
}

void Dx12Context::DestroyTexture(TextureHandle& tex) noexcept {
    if (!tex.resource && tex.gpuHandle.ptr == 0) {
        return;
    }
    WaitForGpu();
    if (tex.cpuHandle.ptr != 0 && m_srvHeap != nullptr) {
        FreeSrvDescriptor(tex.cpuHandle, tex.gpuHandle);
    }
    tex.resource.Reset();
    tex.cpuHandle = {};
    tex.gpuHandle = {};
    tex.width = 0;
    tex.height = 0;
}

bool Dx12Context::CaptureBackBufferToBmp(const std::wstring& path, std::string& outError) {
    if (!m_initialized) {
        outError = "DX12 baglami hazir degil.";
        return false;
    }
    WaitForGpu();

    ID3D12Resource* srcTex = m_renderTargets[m_currentBackBuffer].Get();
    const D3D12_RESOURCE_DESC desc = srcTex->GetDesc();
    const uint32_t w = static_cast<uint32_t>(desc.Width);
    const uint32_t h = desc.Height;
    const uint32_t rowPitch = AlignUp(w * 4u, D3D12_TEXTURE_DATA_PITCH_ALIGNMENT);
    const uint64_t readbackSize = static_cast<uint64_t>(rowPitch) * h;

    D3D12_HEAP_PROPERTIES rbHeap{};
    rbHeap.Type = D3D12_HEAP_TYPE_READBACK;

    D3D12_RESOURCE_DESC rbDesc{};
    rbDesc.Dimension        = D3D12_RESOURCE_DIMENSION_BUFFER;
    rbDesc.Width            = readbackSize;
    rbDesc.Height           = 1;
    rbDesc.DepthOrArraySize = 1;
    rbDesc.MipLevels        = 1;
    rbDesc.Format           = DXGI_FORMAT_UNKNOWN;
    rbDesc.SampleDesc.Count = 1;
    rbDesc.Layout           = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

    ComPtr<ID3D12Resource> readback;
    if (FAILED(m_device->CreateCommittedResource(
            &rbHeap, D3D12_HEAP_FLAG_NONE, &rbDesc,
            D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
            IID_PPV_ARGS(&readback)))) {
        outError = "Readback tamponu olusturulamadi.";
        return false;
    }

    ComPtr<ID3D12CommandAllocator> cmdAlloc;
    ComPtr<ID3D12GraphicsCommandList> cmdList;
    if (FAILED(m_device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&cmdAlloc))) ||
        FAILED(m_device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, cmdAlloc.Get(),
                                           nullptr, IID_PPV_ARGS(&cmdList)))) {
        outError = "Ekran goruntusu komut listesi olusturulamadi.";
        return false;
    }

    D3D12_RESOURCE_BARRIER toCopy{};
    toCopy.Type                   = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    toCopy.Transition.pResource   = srcTex;
    toCopy.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
    toCopy.Transition.StateAfter  = D3D12_RESOURCE_STATE_COPY_SOURCE;
    toCopy.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    cmdList->ResourceBarrier(1, &toCopy);

    D3D12_TEXTURE_COPY_LOCATION src{};
    src.pResource        = srcTex;
    src.Type             = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    src.SubresourceIndex = 0;

    D3D12_TEXTURE_COPY_LOCATION dst{};
    dst.pResource                          = readback.Get();
    dst.Type                               = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    dst.PlacedFootprint.Offset             = 0;
    dst.PlacedFootprint.Footprint.Format   = desc.Format;
    dst.PlacedFootprint.Footprint.Width    = w;
    dst.PlacedFootprint.Footprint.Height   = h;
    dst.PlacedFootprint.Footprint.Depth    = 1;
    dst.PlacedFootprint.Footprint.RowPitch = rowPitch;
    cmdList->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);

    D3D12_RESOURCE_BARRIER toPresent = toCopy;
    std::swap(toPresent.Transition.StateBefore, toPresent.Transition.StateAfter);
    cmdList->ResourceBarrier(1, &toPresent);

    cmdList->Close();
    ID3D12CommandList* lists[] = { cmdList.Get() };
    m_commandQueue->ExecuteCommandLists(1, lists);
    WaitForGpu();

    uint8_t* mapped = nullptr;
    D3D12_RANGE range{ 0, static_cast<SIZE_T>(readbackSize) };
    if (FAILED(readback->Map(0, &range, reinterpret_cast<void**>(&mapped)))) {
        outError = "Readback tamponu okunamadi.";
        return false;
    }

    const uint32_t bmpRowStride = AlignUp(w * 3u, 4u);
    const uint32_t imageSize = bmpRowStride * h;
    std::vector<uint8_t> bgr(imageSize, 0);

    // BMP alt satirdan ust satira (bottom-up) BGR siralamasiyla yazilir.
    for (uint32_t y = 0; y < h; ++y) {
        const uint8_t* srcRow = mapped + static_cast<size_t>(h - 1u - y) * rowPitch;
        uint8_t* dstRow = bgr.data() + static_cast<size_t>(y) * bmpRowStride;
        for (uint32_t x = 0; x < w; ++x) {
            dstRow[x * 3u + 0u] = srcRow[x * 4u + 2u]; // B
            dstRow[x * 3u + 1u] = srcRow[x * 4u + 1u]; // G
            dstRow[x * 3u + 2u] = srcRow[x * 4u + 0u]; // R
        }
    }
    D3D12_RANGE writeEmpty{ 0, 0 };
    readback->Unmap(0, &writeEmpty);

    BmpFileHeader fh{};
    fh.bfSize = static_cast<uint32_t>(sizeof(BmpFileHeader) + sizeof(BmpInfoHeader) + imageSize);
    BmpInfoHeader ih{};
    ih.biWidth = static_cast<int32_t>(w);
    ih.biHeight = static_cast<int32_t>(h);
    ih.biSizeImage = imageSize;

    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs) {
        outError = "BMP dosyasi yazilmak uzere acilamadi.";
        return false;
    }
    ofs.write(reinterpret_cast<const char*>(&fh), sizeof(fh));
    ofs.write(reinterpret_cast<const char*>(&ih), sizeof(ih));
    ofs.write(reinterpret_cast<const char*>(bgr.data()), imageSize);
    return ofs.good();
}

} // namespace boost_ide::dx12
