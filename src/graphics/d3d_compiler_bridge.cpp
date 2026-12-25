/**
 * @file    d3d_compiler_bridge.cpp
 * @module  Boost.Graphics.D3DCompiler (_d3dcompiler-gpu-cpu-boost-native32.dll)
 * @purpose Direct3D D3DCompile köprüsü üzerinden gerçek HLSL -> DXBC bayt kodu
 *          derlemesi ve DXGI 1.1 (CreateDXGIFactory1) ile sistemdeki birincil
 *          donanım GPU bağdaştırıcısını (ör. AMD Radeon RX 580, 8 GB VRAM — CUDA'sız)
 *          sorgulayan C-ABI işlevlerini gerçekleştirir.
 *          Bağımlılıklar: <windows.h>, <d3dcommon.h>, <d3dcompiler.h>, <dxgi.h>,
 *          boost_graphics.h.
 */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3dcommon.h>
#include <d3dcompiler.h>
#include <dxgi.h>

#include "boost_graphics.h"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

#if defined(_MSC_VER)
#pragma comment(lib, "d3dcompiler.lib")
#pragma comment(lib, "dxgi.lib")
#endif

namespace {

/**
 * @brief  COM arayüz nesnelerini deterministik Release() ile yöneten hafif RAII
 *         akıllı işaretçisi (ComPtr eşdeğeri; sıfır ATL/WRL bağımlılığı).
 * @note   Sahiplik (ownership): Tutulan COM referansının tekil sahibidir.
 *         Kopyalanamaz; taşıma işlemleri noexcept garantilidir.
 */
template <typename T>
class D3DCompComPtr {
public:
    D3DCompComPtr() noexcept = default;

    ~D3DCompComPtr() noexcept {
        Reset();
    }

    D3DCompComPtr(const D3DCompComPtr&) = delete;
    D3DCompComPtr& operator=(const D3DCompComPtr&) = delete;

    D3DCompComPtr(D3DCompComPtr&& other) noexcept
        : m_ptr(other.m_ptr) {
        other.m_ptr = nullptr;
    }

    D3DCompComPtr& operator=(D3DCompComPtr&& other) noexcept {
        if (this != &other) {
            Reset();
            m_ptr = other.m_ptr;
            other.m_ptr = nullptr;
        }
        return *this;
    }

    void Reset() noexcept {
        if (m_ptr != nullptr) {
            m_ptr->Release();
            m_ptr = nullptr;
        }
    }

    /// @brief Yeni bir COM çıkışı almadan önce mevcut referansı serbest bırakarak sızıntıyı önler.
    T** Put() noexcept {
        Reset();
        return &m_ptr;
    }

    T* Get() const noexcept { return m_ptr; }
    T* operator->() const noexcept { return m_ptr; }
    explicit operator bool() const noexcept { return m_ptr != nullptr; }

private:
    T* m_ptr = nullptr;
};

/**
 * @brief  Null-sonlandırmalı metni hedef tampona taşma olmadan kopyalar.
 */
void CopyErrorTextSafe(char* dst, size_t cap, const char* msg) noexcept {
    if (dst == nullptr || cap == 0u) {
        return;
    }
    if (msg == nullptr) {
        dst[0] = '\0';
        return;
    }
    const size_t msgLen = std::strlen(msg);
    const size_t copyLen = (msgLen < (cap - 1u)) ? msgLen : (cap - 1u);
    if (copyLen > 0u) {
        std::memcpy(dst, msg, copyLen);
    }
    dst[copyLen] = '\0';
}

/**
 * @brief  Boyutu bilinen bayt dizisini (ör. ID3DBlob hata mesajı) güvenli biçimde
 *         null-sonlandırmalı hata tamponuna kopyalar.
 */
void CopyErrorBlobSafe(char* dst, size_t cap, const void* blobData, size_t blobLen) noexcept {
    if (dst == nullptr || cap == 0u) {
        return;
    }
    if (blobData == nullptr || blobLen == 0u) {
        dst[0] = '\0';
        return;
    }
    const auto* bytes = static_cast<const char*>(blobData);
    // D3DCompile hata blob'u sonda '\0' içerebilir; gerçek metin uzunluğu sınırlanır.
    size_t textLen = 0u;
    while (textLen < blobLen && bytes[textLen] != '\0') {
        ++textLen;
    }
    const size_t copyLen = (textLen < (cap - 1u)) ? textLen : (cap - 1u);
    if (copyLen > 0u) {
        std::memcpy(dst, bytes, copyLen);
    }
    dst[copyLen] = '\0';
}

/**
 * @brief  UTF-16 bağdaştırıcı adını (DXGI_ADAPTER_DESC1::Description) UTF-8 hedef
 *         tamponuna taşma ve kırık kod noktası olmadan dönüştürür.
 */
void ConvertWideToUtf8Safe(const wchar_t* wideStr, char* outUtf8, size_t utf8Cap) noexcept {
    if (outUtf8 == nullptr || utf8Cap == 0u) {
        return;
    }
    outUtf8[0] = '\0';
    if (wideStr == nullptr || wideStr[0] == L'\0') {
        return;
    }

    const int required = WideCharToMultiByte(
        CP_UTF8,
        0u,
        wideStr,
        -1,
        nullptr,
        0,
        nullptr,
        nullptr
    );
    if (required <= 0) {
        return;
    }

    if (static_cast<size_t>(required) <= utf8Cap) {
        const int written = WideCharToMultiByte(
            CP_UTF8,
            0u,
            wideStr,
            -1,
            outUtf8,
            static_cast<int>(utf8Cap),
            nullptr,
            nullptr
        );
        if (written <= 0) {
            outUtf8[0] = '\0';
        }
        return;
    }

    // Hedef tampon tam sığmıyorsa yerel geçici 512 baytlık tampona çevrilip güvenle kırpılır.
    char temp[512] = {};
    const int tempWritten = WideCharToMultiByte(
        CP_UTF8,
        0u,
        wideStr,
        -1,
        temp,
        static_cast<int>(sizeof(temp)),
        nullptr,
        nullptr
    );
    if (tempWritten > 0) {
        CopyErrorTextSafe(outUtf8, utf8Cap, temp);
    }
}

/**
 * @brief  HLSL kaynak metnini D3DCompile ile DXBC bayt koduna derler.
 */
int32_t CompileHlslImpl(
    const char* hlslSrc,
    const char* entryPoint,
    const char* profile,
    uint8_t* outBytecode,
    size_t cap,
    size_t* outSize,
    char* errBuf,
    size_t errSize
) noexcept {
    if (outSize != nullptr) {
        *outSize = 0u;
    }
    if (errBuf != nullptr && errSize > 0u) {
        errBuf[0] = '\0';
    }

    if (hlslSrc == nullptr || entryPoint == nullptr || profile == nullptr ||
        hlslSrc[0] == '\0' || entryPoint[0] == '\0' || profile[0] == '\0') {
        CopyErrorTextSafe(errBuf, errSize, "Gecersiz HLSL derleme parametresi (bos veya null).");
        return -1;
    }

    const size_t srcLen = std::strlen(hlslSrc);
    UINT compileFlags = D3DCOMPILE_ENABLE_STRICTNESS;
#if defined(_DEBUG)
    compileFlags |= D3DCOMPILE_DEBUG | D3DCOMPILE_SKIP_OPTIMIZATION;
#else
    compileFlags |= D3DCOMPILE_OPTIMIZATION_LEVEL3;
#endif

    D3DCompComPtr<ID3DBlob> codeBlob;
    D3DCompComPtr<ID3DBlob> errorBlob;

    const HRESULT hr = D3DCompile(
        hlslSrc,
        srcLen,
        "boost_inline_shader.hlsl",
        nullptr,
        nullptr,
        entryPoint,
        profile,
        compileFlags,
        0u,
        codeBlob.Put(),
        errorBlob.Put()
    );

    if (FAILED(hr) || !codeBlob) {
        if (errorBlob && errorBlob->GetBufferPointer() != nullptr && errorBlob->GetBufferSize() > 0u) {
            CopyErrorBlobSafe(
                errBuf,
                errSize,
                errorBlob->GetBufferPointer(),
                errorBlob->GetBufferSize()
            );
        } else if (errBuf != nullptr && errSize > 0u) {
            std::snprintf(
                errBuf,
                errSize,
                "D3DCompile basarisiz oldu (HRESULT: 0x%08lX).",
                static_cast<unsigned long>(hr)
            );
        }
        return -2;
    }

    const size_t bytecodeLen = codeBlob->GetBufferSize();
    if (outSize != nullptr) {
        *outSize = bytecodeLen;
    }

    // outBytecode nullptr ise çağıran yalnızca gereken bayt kodu boyutunu sorgular.
    if (outBytecode == nullptr) {
        return 0;
    }

    if (cap < bytecodeLen) {
        CopyErrorTextSafe(errBuf, errSize, "DXBC cikis tamponu kapasitesi yetersiz.");
        return -3;
    }

    if (bytecodeLen > 0u) {
        std::memcpy(outBytecode, codeBlob->GetBufferPointer(), bytecodeLen);
    }
    return 0;
}

/**
 * @brief  DXGI 1.1 üzerinden tüm donanım GPU bağdaştırıcılarını tarar; yazılımsal
 *         WARP/Basic Render bağdaştırıcılarını dışlayıp en yüksek adanmış VRAM'e
 *         sahip ayrık GPU'yu (ör. AMD Radeon RX 580 8 GB) seçer.
 */
int32_t ProbeHardwareAdapterImpl(
    char* outAdapterName,
    size_t nameCap,
    uint64_t* outVramBytes
) noexcept {
    if (outAdapterName != nullptr && nameCap > 0u) {
        outAdapterName[0] = '\0';
    }
    if (outVramBytes != nullptr) {
        *outVramBytes = 0ull;
    }

    D3DCompComPtr<IDXGIFactory1> factory;
    const HRESULT hrFactory = CreateDXGIFactory1(
        __uuidof(IDXGIFactory1),
        reinterpret_cast<void**>(factory.Put())
    );
    if (FAILED(hrFactory) || !factory) {
        return -1;
    }

    bool foundHardware = false;
    DXGI_ADAPTER_DESC1 bestDesc{};
    uint64_t bestVram = 0ull;

    for (UINT idx = 0u; ; ++idx) {
        D3DCompComPtr<IDXGIAdapter1> adapter;
        const HRESULT hrEnum = factory->EnumAdapters1(idx, adapter.Put());
        if (hrEnum == DXGI_ERROR_NOT_FOUND) {
            break;
        }
        if (FAILED(hrEnum) || !adapter) {
            break;
        }

        DXGI_ADAPTER_DESC1 desc{};
        if (FAILED(adapter->GetDesc1(&desc))) {
            continue;
        }

        // Yazılımsal WARP / Microsoft Basic Render Driver donanım GPU olarak seçilmez.
        const bool isSoftwareFlag = (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0u;
        const bool isBasicRender = (desc.VendorId == 0x1414u && desc.DeviceId == 0x008Cu);
        if (isSoftwareFlag || isBasicRender) {
            continue;
        }

        const uint64_t dedicatedVram = static_cast<uint64_t>(desc.DedicatedVideoMemory);
        // Birden fazla donanım bağdaştırıcısı varsa en yüksek adanmış VRAM'li GPU seçilir.
        if (!foundHardware || dedicatedVram > bestVram) {
            foundHardware = true;
            bestVram = dedicatedVram;
            bestDesc = desc;
        }
    }

    if (!foundHardware) {
        return 0;
    }

    ConvertWideToUtf8Safe(bestDesc.Description, outAdapterName, nameCap);
    if (outVramBytes != nullptr) {
        *outVramBytes = bestVram;
    }
    return 1;
}

} // namespace

BOOST_EXTERN_C_BEGIN

BOOST_D3DCOMP_API int32_t boost_d3d_compile_hlsl(
    const char* hlsl_src,
    const char* entry_point,
    const char* profile,
    uint8_t* out_bytecode,
    size_t cap,
    size_t* out_size,
    char* err_buf,
    size_t err_size
) {
    try {
        return CompileHlslImpl(
            hlsl_src,
            entry_point,
            profile,
            out_bytecode,
            cap,
            out_size,
            err_buf,
            err_size
        );
    } catch (...) {
        CopyErrorTextSafe(err_buf, err_size, "HLSL derleme sirasinda beklenmeyen istisna olustu.");
        return -99;
    }
}

BOOST_D3DCOMP_API int32_t boost_d3d_probe_hardware_adapter(
    char* out_adapter_name,
    size_t name_cap,
    uint64_t* out_vram_bytes
) {
    try {
        return ProbeHardwareAdapterImpl(out_adapter_name, name_cap, out_vram_bytes);
    } catch (...) {
        return -99;
    }
}

BOOST_EXTERN_C_END
