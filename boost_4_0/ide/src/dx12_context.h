/**
 * @file    dx12_context.h
 * @module  BoostIDE.Render.DX12
 * @purpose DirectX 12 cihaz, swapchain, SRV descriptor allocator, RGBA doku yukleyici ve BMP ekran goruntusu yakalayici.
 */
#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_5.h>
#include <wrl/client.h>

#include <cstdint>
#include <string>
#include <vector>

namespace boost_ide::dx12 {

using Microsoft::WRL::ComPtr;

/// @brief ImGui'de kullanilabilen sahiplenilmis (RAII) D3D12 doku ve SRV tutamaci.
struct TextureHandle {
    ComPtr<ID3D12Resource> resource;
    D3D12_CPU_DESCRIPTOR_HANDLE cpuHandle{};
    D3D12_GPU_DESCRIPTOR_HANDLE gpuHandle{};
    uint32_t width = 0;
    uint32_t height = 0;
    bool valid() const noexcept { return resource != nullptr && gpuHandle.ptr != 0; }
};

/// @brief Uygulamanin tekil DirectX 12 cizim baglami (RAII, kopyalanamaz).
class Dx12Context {
public:
    static constexpr uint32_t kNumBackBuffers     = 2;
    static constexpr uint32_t kNumFramesInFlight  = 2;
    static constexpr uint32_t kSrvHeapCapacity    = 128;

    Dx12Context() = default;
    ~Dx12Context();

    Dx12Context(const Dx12Context&) = delete;
    Dx12Context& operator=(const Dx12Context&) = delete;

    /**
     * @brief  D3D12 cihazi, komut kuyrugu, swapchain ve descriptor heap'leri olusturur.
     * @param  hwnd Hedef Win32 pencere tutamaci.
     * @param  width Baslangic genislik (piksel).
     * @param  height Baslangic yukseklik (piksel).
     * @param  outError Basarisizlik halinde okunabilir hata mesaji.
     * @return Basariliysa true.
     */
    bool Initialize(HWND hwnd, uint32_t width, uint32_t height, std::string& outError);

    /// @brief GPU islerini bekleyip tum COM kaynaklarini deterministik olarak serbest birakir.
    void Shutdown() noexcept;

    /// @brief Pencere boyut degisikliginde swapchain ve RTV'leri guvenle yeniden olusturur.
    void Resize(uint32_t width, uint32_t height);

    /// @brief Yeni kare icin komut kaydedicisini acar ve backbuffer'i RENDER_TARGET durumuna gecirir.
    ID3D12GraphicsCommandList* BeginFrame(const float clearColor[4]);

    /// @brief Backbuffer RTV'sini tekrar baglar (offscreen pass sonrasi ImGui cizimi icin).
    void BindBackBufferTarget(ID3D12GraphicsCommandList* cmdList) noexcept;

    /// @brief Backbuffer'i PRESENT durumuna gecirir, komut listesini gonderir ve Present cagirir.
    void EndFrame(bool vsync = true);

    /// @brief GPU kuyrugundaki tum islerin tamamlanmasini bekler.
    void WaitForGpu() noexcept;

    /**
     * @brief  ImGui 1.93.0 `SrvDescriptorAllocFn` ile uyumlu SRV yuvasi tahsis eder.
     */
    void AllocSrvDescriptor(D3D12_CPU_DESCRIPTOR_HANDLE* outCpu,
                            D3D12_GPU_DESCRIPTOR_HANDLE* outGpu) noexcept;

    /**
     * @brief  ImGui 1.93.0 `SrvDescriptorFreeFn` ile uyumlu SRV yuvasini serbest birakir.
     */
    void FreeSrvDescriptor(D3D12_CPU_DESCRIPTOR_HANDLE cpu,
                           D3D12_GPU_DESCRIPTOR_HANDLE gpu) noexcept;

    /**
     * @brief  RGBA8 piksel dizisini GPU uzerinde DEFAULT heap dokuya yukler ve SRV olusturur.
     * @param  rgba Piksel tamponu (width * height * 4 bayt).
     * @param  width Genislik (piksel).
     * @param  height Yukseklik (piksel).
     * @param  outTex Cikti RAII doku tutamaci.
     * @return Basariliysa true.
     */
    bool CreateTextureRGBA(const uint8_t* rgba, uint32_t width, uint32_t height,
                           TextureHandle& outTex, std::string& outError);

    /// @brief Doku kaynagini GPU bekleme sonrasi guvenle serbest birakir ve SRV yuvasini iade eder.
    void DestroyTexture(TextureHandle& tex) noexcept;

    /**
     * @brief  Aktif backbuffer goruntusunu 24-bit/32-bit BMP olarak diske kaydeder (`--screenshot`).
     */
    bool CaptureBackBufferToBmp(const std::wstring& path, std::string& outError);

    ID3D12Device* GetDevice() const noexcept { return m_device.Get(); }
    ID3D12CommandQueue* GetCommandQueue() const noexcept { return m_commandQueue.Get(); }
    ID3D12DescriptorHeap* GetSrvHeap() const noexcept { return m_srvHeap.Get(); }
    uint32_t GetSrvDescriptorSize() const noexcept { return m_srvDescriptorSize; }
    uint32_t GetWidth() const noexcept { return m_width; }
    uint32_t GetHeight() const noexcept { return m_height; }
    const std::string& GetAdapterName() const noexcept { return m_adapterName; }

    bool HasD3D12Dll() const noexcept { return m_hasD3D12Dll; }
    bool HasD3D12CoreDll() const noexcept { return m_hasD3D12CoreDll; }
    bool HasD3DCompiler47Dll() const noexcept { return m_hasD3DCompiler47Dll; }

private:
    struct FrameContext {
        ComPtr<ID3D12CommandAllocator> allocator;
        uint64_t fenceValue = 0;
    };

    void CreateRenderTargetViews();
    void ReleaseRenderTargetViews() noexcept;
    void WaitForFrame(uint32_t frameIndex) noexcept;

    ComPtr<IDXGIFactory5>              m_factory;
    ComPtr<ID3D12Device>               m_device;
    ComPtr<ID3D12CommandQueue>         m_commandQueue;
    ComPtr<IDXGISwapChain3>            m_swapChain;
    ComPtr<ID3D12DescriptorHeap>       m_rtvHeap;
    ComPtr<ID3D12DescriptorHeap>       m_srvHeap;
    ComPtr<ID3D12GraphicsCommandList>  m_commandList;
    ComPtr<ID3D12Fence>                m_fence;

    ComPtr<ID3D12Resource>             m_renderTargets[kNumBackBuffers];
    D3D12_CPU_DESCRIPTOR_HANDLE        m_rtvHandles[kNumBackBuffers]{};
    FrameContext                       m_frames[kNumFramesInFlight]{};

    HANDLE                             m_fenceEvent = nullptr;
    uint64_t                           m_nextFenceValue = 1;
    uint32_t                           m_frameIndex = 0;
    uint32_t                           m_rtvDescriptorSize = 0;
    uint32_t                           m_srvDescriptorSize = 0;
    uint32_t                           m_width = 0;
    uint32_t                           m_height = 0;
    uint32_t                           m_currentBackBuffer = 0;

    std::vector<uint32_t>              m_srvFreeIndices;
    std::string                        m_adapterName;
    bool                               m_hasD3D12Dll = false;
    bool                               m_hasD3D12CoreDll = false;
    bool                               m_hasD3DCompiler47Dll = false;
    bool                               m_tearingSupport = false;
    bool                               m_initialized = false;
};

} // namespace boost_ide::dx12
