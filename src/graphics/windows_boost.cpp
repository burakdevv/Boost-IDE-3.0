/**
 * @file    windows_boost.cpp
 * @module  Boost.Graphics.WindowsBoost (WindowsBoost.dll)
 * @purpose Hibrit Direct3D 11 (AMD Radeon RX 580 uyumlu, CUDA bağımlılıksız) +
 *          AVX2 hızlandırmalı yazılımsal ARGB32 piksel tamponu (CPU framebuffer
 *          fallback) tabanlı 2B/UI çizim motorunu gerçekleştirir.
 *          - Sabit yeniden kullanılabilir D3D11_USAGE_DYNAMIC yükleme dokusu ile
 *            kare içi sıfır GPU/VRAM tahsisi (zero per-frame allocation) sağlar.
 *          - Sınır kırpmalı (clipped) ve alfa karıştırmalı (alpha-blended)
 *            dikdörtgen, yumuşatılmış (anti-aliased) yuvarlatılmış dikdörtgen,
 *            kenarlık, Bresenham çizgi ve IDE renk seçicisi için HSV->RGB renk
 *            çarkı (color wheel) ilkellerini sunar.
 *          - WM_PAINT HDC verildiğinde sıfır gecikmeli GDI StretchDIBits,
 *            verilmediğinde D3D11 SwapChain->Present(1, 0) yürütür.
 *          Bağımlılıklar: <windows.h>, <d3d11.h>, <dxgi.h>, boost_graphics.h.
 */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>

#include "boost_graphics.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>

#if defined(_MSC_VER)
#include <immintrin.h>
#include <intrin.h>
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")
#endif

namespace {

// D3D11 2B doku üst sınırı ve 8 GB VRAM / 16 GB RAM bütçesi için güvenli yüzey tavanı.
constexpr int32_t kMaxSurfaceDimension = 16384;
constexpr size_t kMaxSurfacePixelCount = 64u * 1024u * 1024u; // 256 MB ARGB32 tavanı
constexpr float kPiFloat = 3.14159265358979323846f;

/**
 * @brief  Direct3D 11 / DXGI COM nesneleri için deterministik RAII sarmalayıcısı.
 * @note   Sahiplik (ownership): Tekil COM referans sahipliği; kopyalanamaz,
 *         taşıma işlemleri noexcept'tir.
 */
template <typename T>
class SurfaceComPtr {
public:
    SurfaceComPtr() noexcept = default;

    ~SurfaceComPtr() noexcept {
        Reset();
    }

    SurfaceComPtr(const SurfaceComPtr&) = delete;
    SurfaceComPtr& operator=(const SurfaceComPtr&) = delete;

    SurfaceComPtr(SurfaceComPtr&& other) noexcept
        : m_ptr(other.m_ptr) {
        other.m_ptr = nullptr;
    }

    SurfaceComPtr& operator=(SurfaceComPtr&& other) noexcept {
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
 * @brief  Win32 GetDC/ReleaseDC çiftini RAII ile deterministik yöneten sarmalayıcı.
 * @note   GDI tutamaç sızıntısını (GDI handle leak) tüm dönüş yollarında engeller.
 */
class ScopedSurfaceWindowDC {
public:
    explicit ScopedSurfaceWindowDC(HWND hwnd) noexcept
        : m_hwnd(hwnd)
        , m_dc(hwnd != nullptr ? GetDC(hwnd) : nullptr) {}

    ~ScopedSurfaceWindowDC() noexcept {
        if (m_dc != nullptr) {
            ReleaseDC(m_hwnd, m_dc);
        }
    }

    ScopedSurfaceWindowDC(const ScopedSurfaceWindowDC&) = delete;
    ScopedSurfaceWindowDC& operator=(const ScopedSurfaceWindowDC&) = delete;

    HDC Get() const noexcept { return m_dc; }

private:
    HWND m_hwnd = nullptr;
    HDC m_dc = nullptr;
};

/**
 * @brief  Çalışma zamanında CPUID + XGETBV ile gerçek AVX2 desteğini sınar.
 *         Yalnızca AVX2 destekleyen işlemcilerde (ör. Ryzen 5 5600) vektörlü
 *         doldurma yolu açılır; AVX-512 hiçbir zaman varsayılmaz.
 */
bool DetectRuntimeAvx2Support() noexcept {
#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
    int regs[4] = {};
    __cpuid(regs, 0);
    if (regs[0] < 7) {
        return false;
    }
    __cpuid(regs, 1);
    const uint32_t ecx1 = static_cast<uint32_t>(regs[2]);
    const bool hasOsXsave = (ecx1 & (1u << 27u)) != 0u;
    const bool hasAvx = (ecx1 & (1u << 28u)) != 0u;
    if (!hasOsXsave || !hasAvx) {
        return false;
    }
    if ((_xgetbv(0u) & 0x6ull) != 0x6ull) {
        return false;
    }
    __cpuidex(regs, 7, 0);
    return (static_cast<uint32_t>(regs[1]) & (1u << 5u)) != 0u;
#else
    return false;
#endif
}

/**
 * @brief  8-bit RGBA kanallarını hem GDI 32-bit DIB hem de Direct3D 11
 *         DXGI_FORMAT_B8G8R8A8_UNORM ile bayt düzeyinde birebir uyumlu
 *         ARGB32 (0xAARRGGBB, little-endian [B,G,R,A]) biçimine paketler.
 */
inline uint32_t PackArgb32(BoostColor color) noexcept {
    return (static_cast<uint32_t>(color.a) << 24u) |
           (static_cast<uint32_t>(color.r) << 16u) |
           (static_cast<uint32_t>(color.g) << 8u) |
           static_cast<uint32_t>(color.b);
}

/**
 * @brief  Porter-Duff Source-Over alfa karıştırması (alpha blending) ile kaynak
 *         rengi hedef ARGB32 pikseli üzerine yazar.
 * @param  dst   Mevcut hedef piksel (0xAARRGGBB).
 * @param  sr    Kaynak kırmızı (0..255).
 * @param  sg    Kaynak yeşil (0..255).
 * @param  sb    Kaynak mavi (0..255).
 * @param  alpha Efektif alfa kapsama değeri (0..255).
 */
inline uint32_t BlendArgb32(
    uint32_t dst,
    uint8_t sr,
    uint8_t sg,
    uint8_t sb,
    uint32_t alpha
) noexcept {
    if (alpha == 0u) {
        return dst;
    }
    if (alpha >= 255u) {
        return 0xFF000000u |
               (static_cast<uint32_t>(sr) << 16u) |
               (static_cast<uint32_t>(sg) << 8u) |
               static_cast<uint32_t>(sb);
    }

    const uint32_t da = (dst >> 24u) & 0xFFu;
    const uint32_t dr = (dst >> 16u) & 0xFFu;
    const uint32_t dg = (dst >> 8u) & 0xFFu;
    const uint32_t db = dst & 0xFFu;
    const uint32_t inv = 255u - alpha;

    // +127 eklemesi tam sayı bölmede en yakın tamsayıya yuvarlama (rounding) sağlar.
    const uint32_t outR = (static_cast<uint32_t>(sr) * alpha + dr * inv + 127u) / 255u;
    const uint32_t outG = (static_cast<uint32_t>(sg) * alpha + dg * inv + 127u) / 255u;
    const uint32_t outB = (static_cast<uint32_t>(sb) * alpha + db * inv + 127u) / 255u;
    const uint32_t outA = alpha + ((da * inv + 127u) / 255u);

    return (outA << 24u) | (outR << 16u) | (outG << 8u) | outB;
}

#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
/**
 * @brief  AVX2 256-bit (8 piksel/iterasyon) sabit renk doldurma çekirdeği.
 *         noinline ile derleyicinin AVX2 talimatlarını çalışma zamanı kontrolü
 *         dışına taşıması (hoisting) engellenir.
 */
__declspec(noinline) void FillSpan32Avx2(uint32_t* dst, size_t count, uint32_t value) noexcept {
    const __m256i vec = _mm256_set1_epi32(static_cast<int>(value));
    size_t i = 0u;
    for (; i + 8u <= count; i += 8u) {
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(dst + i), vec);
    }
    for (; i < count; ++i) {
        dst[i] = value;
    }
}
#endif

/**
 * @brief  Piksel aralığını (span) donanım destekliyorsa AVX2, aksi hâlde skaler
 *         döngü ile sabit 32-bit değerle doldurur.
 */
void FillSpan32(uint32_t* dst, size_t count, uint32_t value, bool useAvx2) noexcept {
    if (dst == nullptr || count == 0u) {
        return;
    }
#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
    if (useAvx2 && count >= 16u) {
        FillSpan32Avx2(dst, count, value);
        return;
    }
#else
    (void)useAvx2;
#endif
    std::fill_n(dst, count, value);
}

/**
 * @brief  Boyutların 32-bit taşma ve VRAM/RAM bütçesi açısından geçerliliğini doğrular.
 */
bool ValidateSurfaceDimensions(int32_t width, int32_t height, size_t& outPixelCount) noexcept {
    outPixelCount = 0u;
    if (width <= 0 || height <= 0) {
        return false;
    }
    if (width > kMaxSurfaceDimension || height > kMaxSurfaceDimension) {
        return false;
    }
    const uint64_t total = static_cast<uint64_t>(width) * static_cast<uint64_t>(height);
    if (total == 0ull || total > static_cast<uint64_t>(kMaxSurfacePixelCount)) {
        return false;
    }
    outPixelCount = static_cast<size_t>(total);
    return true;
}

/**
 * @brief  GDI StretchDIBits çağrısında kullanılacak yukarıdan aşağıya (top-down)
 *         32-bit BGRA/ARGB BITMAPINFO başlığını doldurur.
 */
void PrepareTopDownDibInfo(BITMAPINFO& outInfo, int32_t width, int32_t height) noexcept {
    std::memset(&outInfo, 0, sizeof(outInfo));
    outInfo.bmiHeader.biSize = static_cast<DWORD>(sizeof(BITMAPINFOHEADER));
    outInfo.bmiHeader.biWidth = static_cast<LONG>(width);
    // Negatif yükseklik, satır 0'ın üstte (top-down) olduğunu bildirir; ters kopya gerekmez.
    outInfo.bmiHeader.biHeight = -static_cast<LONG>(height);
    outInfo.bmiHeader.biPlanes = 1u;
    outInfo.bmiHeader.biBitCount = 32u;
    outInfo.bmiHeader.biCompression = BI_RGB;
    outInfo.bmiHeader.biSizeImage = static_cast<DWORD>(
        static_cast<uint64_t>(width) * static_cast<uint64_t>(height) * 4ull
    );
}

/**
 * @brief  HSV (H: 0..360 derece, S: 0..1, V: 0..1) rengini 8-bit RGB kanallarına çevirir.
 */
void HsvToRgb(float hueDeg, float sat, float val, uint8_t& outR, uint8_t& outG, uint8_t& outB) noexcept {
    const float h = std::fmod(hueDeg < 0.0f ? (hueDeg + 360.0f) : hueDeg, 360.0f);
    const float c = val * sat;
    const float sector = h / 60.0f;
    const float x = c * (1.0f - std::fabs(std::fmod(sector, 2.0f) - 1.0f));
    const float m = val - c;

    float rf = 0.0f;
    float gf = 0.0f;
    float bf = 0.0f;

    if (sector < 1.0f) {
        rf = c; gf = x; bf = 0.0f;
    } else if (sector < 2.0f) {
        rf = x; gf = c; bf = 0.0f;
    } else if (sector < 3.0f) {
        rf = 0.0f; gf = c; bf = x;
    } else if (sector < 4.0f) {
        rf = 0.0f; gf = x; bf = c;
    } else if (sector < 5.0f) {
        rf = x; gf = 0.0f; bf = c;
    } else {
        rf = c; gf = 0.0f; bf = x;
    }

    const auto toByte = [](float channel) noexcept -> uint8_t {
        const float clamped = std::clamp(channel, 0.0f, 1.0f);
        return static_cast<uint8_t>(std::lround(clamped * 255.0f));
    };

    outR = toByte(rf + m);
    outG = toByte(gf + m);
    outB = toByte(bf + m);
}

/**
 * @brief  Liang-Barsky algoritması ile 2B doğru parçasını [0, w-1] x [0, h-1]
 *         yüzey sınırlarına kırpar; aşırı uzak uç noktalarda gereksiz Bresenham
 *         döngüsünü ve taşmayı önler.
 */
bool ClipLineToBounds(
    double& x0,
    double& y0,
    double& x1,
    double& y1,
    double maxX,
    double maxY
) noexcept {
    const double dx = x1 - x0;
    const double dy = y1 - y0;

    double t0 = 0.0;
    double t1 = 1.0;

    const auto clipEdge = [&](double p, double q) noexcept -> bool {
        if (p == 0.0) {
            return q >= 0.0;
        }
        const double r = q / p;
        if (p < 0.0) {
            if (r > t1) {
                return false;
            }
            if (r > t0) {
                t0 = r;
            }
        } else {
            if (r < t0) {
                return false;
            }
            if (r < t1) {
                t1 = r;
            }
        }
        return true;
    };

    if (!clipEdge(-dx, x0) ||
        !clipEdge(dx, maxX - x0) ||
        !clipEdge(-dy, y0) ||
        !clipEdge(dy, maxY - y0)) {
        return false;
    }

    const double nx0 = x0 + t0 * dx;
    const double ny0 = y0 + t0 * dy;
    const double nx1 = x0 + t1 * dx;
    const double ny1 = y0 + t1 * dy;
    x0 = nx0;
    y0 = ny0;
    x1 = nx1;
    y1 = ny1;
    return true;
}

} // namespace

/**
 * @brief  Opak BoostSurface yapısının gerçek iç tanımı.
 * @note   Sahiplik (ownership): Tüm D3D11 COM nesneleri ve ARGB32 piksel vektörü
 *         bu yapıya aittir; boost_surface_destroy() tüm GPU/RAM kaynaklarını
 *         deterministik sırada kapatır.
 *         Thread-safety: Yüzey çağrıları aynı sahip izlekten (render/UI thread)
 *         veya harici senkronizasyonla yapılmalıdır.
 */
struct BoostSurface {
    HWND hwnd = nullptr;
    int32_t width = 0;
    int32_t height = 0;
    int32_t preferredBackend = BOOST_BACKEND_AUTO;
    int32_t activeBackend = BOOST_BACKEND_CPU_SOFTWARE;
    bool hasAvx2 = false;

    std::vector<uint32_t> pixels;
    BITMAPINFO dibInfo{};

    // Direct3D 11 GPU kaynakları (her kare yeniden tahsis edilmeyen sabit tamponlar).
    SurfaceComPtr<ID3D11Device> device;
    SurfaceComPtr<ID3D11DeviceContext> context;
    SurfaceComPtr<IDXGISwapChain> swapChain;
    SurfaceComPtr<ID3D11Texture2D> backBuffer;
    SurfaceComPtr<ID3D11Texture2D> uploadTexture;
    int32_t gpuWidth = 0;
    int32_t gpuHeight = 0;

    /**
     * @brief  Tüm Direct3D 11 ve DXGI COM nesnelerini ters bağımlılık sırasında
     *         serbest bırakır (0 VRAM / 0 COM referans sızıntısı).
     */
    void ReleaseD3D11Resources() noexcept {
        uploadTexture.Reset();
        backBuffer.Reset();
        if (context) {
            context->ClearState();
            context->Flush();
        }
        swapChain.Reset();
        context.Reset();
        device.Reset();
        gpuWidth = 0;
        gpuHeight = 0;
    }

    /**
     * @brief  Sabit boyutlu CPU->GPU yükleme dokusunu (D3D11_USAGE_DYNAMIC) ve
     *         takas zinciri arka tampon referansını oluşturur.
     */
    bool CreateDynamicUploadAndBackBuffer(int32_t targetW, int32_t targetH) noexcept {
        if (!device || !swapChain) {
            return false;
        }

        const HRESULT hrBack = swapChain->GetBuffer(
            0u,
            __uuidof(ID3D11Texture2D),
            reinterpret_cast<void**>(backBuffer.Put())
        );
        if (FAILED(hrBack) || !backBuffer) {
            return false;
        }

        // Kare içi yeni tahsis yapmamak için kalıcı D3D11_USAGE_DYNAMIC doku kurulur.
        D3D11_TEXTURE2D_DESC texDesc{};
        texDesc.Width = static_cast<UINT>(targetW);
        texDesc.Height = static_cast<UINT>(targetH);
        texDesc.MipLevels = 1u;
        texDesc.ArraySize = 1u;
        texDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        texDesc.SampleDesc.Count = 1u;
        texDesc.SampleDesc.Quality = 0u;
        texDesc.Usage = D3D11_USAGE_DYNAMIC;
        texDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        texDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        texDesc.MiscFlags = 0u;

        const HRESULT hrTex = device->CreateTexture2D(&texDesc, nullptr, uploadTexture.Put());
        if (FAILED(hrTex) || !uploadTexture) {
            backBuffer.Reset();
            return false;
        }

        D3D11_TEXTURE2D_DESC bbDesc{};
        backBuffer->GetDesc(&bbDesc);
        gpuWidth = static_cast<int32_t>(bbDesc.Width);
        gpuHeight = static_cast<int32_t>(bbDesc.Height);
        return true;
    }

    /**
     * @brief  Verilen HWND için donanım hızlandırmalı Direct3D 11 cihazı, takas
     *         zinciri ve dinamik yükleme dokusunu kurar. Hata durumunda tüm kısmi
     *         kaynakları temizleyip false döner (sessiz CPU yazılım geri dönüşü).
     */
    bool InitializeD3D11() noexcept {
        ReleaseD3D11Resources();

        if (hwnd == nullptr || IsWindow(hwnd) == FALSE) {
            return false;
        }
        if (preferredBackend == BOOST_BACKEND_CPU_SOFTWARE) {
            return false;
        }

        static constexpr D3D_FEATURE_LEVEL kFeatureLevels[] = {
            D3D_FEATURE_LEVEL_11_1,
            D3D_FEATURE_LEVEL_11_0,
            D3D_FEATURE_LEVEL_10_1,
            D3D_FEATURE_LEVEL_10_0
        };

        // Önce Windows 10/11 modern düşük gecikmeli FLIP_DISCARD, olmazsa evrensel DISCARD denenir.
        const DXGI_SWAP_EFFECT swapEffects[2] = {
            DXGI_SWAP_EFFECT_FLIP_DISCARD,
            DXGI_SWAP_EFFECT_DISCARD
        };
        const UINT bufferCounts[2] = { 2u, 1u };

        HRESULT hrCreate = E_FAIL;
        for (size_t attempt = 0u; attempt < 2u; ++attempt) {
            DXGI_SWAP_CHAIN_DESC scDesc{};
            scDesc.BufferCount = bufferCounts[attempt];
            scDesc.BufferDesc.Width = static_cast<UINT>(width);
            scDesc.BufferDesc.Height = static_cast<UINT>(height);
            scDesc.BufferDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            scDesc.BufferDesc.RefreshRate.Numerator = 0u;
            scDesc.BufferDesc.RefreshRate.Denominator = 1u;
            scDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
            scDesc.OutputWindow = hwnd;
            scDesc.SampleDesc.Count = 1u;
            scDesc.SampleDesc.Quality = 0u;
            scDesc.Windowed = TRUE;
            scDesc.SwapEffect = swapEffects[attempt];
            scDesc.Flags = 0u;

            D3D_FEATURE_LEVEL chosenLevel = D3D_FEATURE_LEVEL_11_0;
            hrCreate = D3D11CreateDeviceAndSwapChain(
                nullptr,
                D3D_DRIVER_TYPE_HARDWARE,
                nullptr,
                D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                kFeatureLevels,
                static_cast<UINT>(sizeof(kFeatureLevels) / sizeof(kFeatureLevels[0])),
                D3D11_SDK_VERSION,
                &scDesc,
                swapChain.Put(),
                device.Put(),
                &chosenLevel,
                context.Put()
            );

            if (SUCCEEDED(hrCreate) && device && context && swapChain) {
                break;
            }
            ReleaseD3D11Resources();
        }

        if (FAILED(hrCreate) || !device || !context || !swapChain) {
            ReleaseD3D11Resources();
            return false;
        }

        if (!CreateDynamicUploadAndBackBuffer(width, height)) {
            ReleaseD3D11Resources();
            return false;
        }

        activeBackend = BOOST_BACKEND_D3D11_GPU;
        return true;
    }

    /**
     * @brief  Piksel tamponunu GDI StretchDIBits ile verilen HDC'ye 0-gecikmeli aktarır.
     */
    void BlitToHdc(HDC targetDc) const noexcept {
        if (targetDc == nullptr || pixels.empty() || width <= 0 || height <= 0) {
            return;
        }
        StretchDIBits(
            targetDc,
            0,
            0,
            width,
            height,
            0,
            0,
            width,
            height,
            pixels.data(),
            &dibInfo,
            DIB_RGB_COLORS,
            SRCCOPY
        );
    }

    /**
     * @brief  ARGB32 tamponunu sabit D3D11 dinamik dokusuna kopyalayıp takas
     *         zincirine (SwapChain) sunar; cihaz kaybında CPU geri dönüşüne geçer.
     */
    bool PresentD3D11() noexcept {
        if (activeBackend != BOOST_BACKEND_D3D11_GPU ||
            !context || !swapChain || !backBuffer || !uploadTexture) {
            return false;
        }

        D3D11_MAPPED_SUBRESOURCE mapped{};
        const HRESULT hrMap = context->Map(
            uploadTexture.Get(),
            0u,
            D3D11_MAP_WRITE_DISCARD,
            0u,
            &mapped
        );
        if (FAILED(hrMap) || mapped.pData == nullptr) {
            return false;
        }

        const size_t rowBytes = static_cast<size_t>(width) * sizeof(uint32_t);
        auto* dstBytes = static_cast<uint8_t*>(mapped.pData);
        const auto* srcBytes = reinterpret_cast<const uint8_t*>(pixels.data());

        if (mapped.RowPitch == static_cast<UINT>(rowBytes)) {
            // Satır adımı (RowPitch) eşleştiğinde tüm kare tek memcpy ile aktarılır.
            std::memcpy(dstBytes, srcBytes, rowBytes * static_cast<size_t>(height));
        } else {
            for (int32_t y = 0; y < height; ++y) {
                std::memcpy(
                    dstBytes + (static_cast<size_t>(y) * static_cast<size_t>(mapped.RowPitch)),
                    srcBytes + (static_cast<size_t>(y) * rowBytes),
                    rowBytes
                );
            }
        }
        context->Unmap(uploadTexture.Get(), 0u);

        if (gpuWidth == width && gpuHeight == height) {
            context->CopyResource(backBuffer.Get(), uploadTexture.Get());
        } else {
            const UINT copyW = static_cast<UINT>(std::min(width, gpuWidth));
            const UINT copyH = static_cast<UINT>(std::min(height, gpuHeight));
            if (copyW > 0u && copyH > 0u) {
                D3D11_BOX srcBox{};
                srcBox.left = 0u;
                srcBox.top = 0u;
                srcBox.front = 0u;
                srcBox.right = copyW;
                srcBox.bottom = copyH;
                srcBox.back = 1u;
                context->CopySubresourceRegion(
                    backBuffer.Get(),
                    0u,
                    0u,
                    0u,
                    0u,
                    uploadTexture.Get(),
                    0u,
                    &srcBox
                );
            }
        }

        const HRESULT hrPresent = swapChain->Present(1u, 0u);
        if (hrPresent == DXGI_ERROR_DEVICE_REMOVED || hrPresent == DXGI_ERROR_DEVICE_RESET) {
            // GPU sürücü sıfırlamasında uygulama çökmeden CPU yazılım moduna geçer.
            ReleaseD3D11Resources();
            activeBackend = BOOST_BACKEND_CPU_SOFTWARE;
            return false;
        }
        return SUCCEEDED(hrPresent);
    }
};

namespace {

/**
 * @brief  Verilen yatay piksel aralığını [x0, x1) opak hızlı yol veya alfa
 *         karıştırma ile boyar (satır içi kırpma çağıran tarafından yapılmıştır).
 */
inline void FillHorizontalSpan(
    BoostSurface* surface,
    int32_t y,
    int32_t x0,
    int32_t x1,
    BoostColor color
) noexcept {
    if (x0 >= x1 || color.a == 0u) {
        return;
    }
    uint32_t* row = surface->pixels.data() +
                    (static_cast<size_t>(y) * static_cast<size_t>(surface->width));
    const size_t count = static_cast<size_t>(x1 - x0);
    if (color.a == 255u) {
        FillSpan32(row + x0, count, PackArgb32(color), surface->hasAvx2);
    } else {
        for (int32_t x = x0; x < x1; ++x) {
            row[x] = BlendArgb32(row[x], color.r, color.g, color.b, color.a);
        }
    }
}

} // namespace

BOOST_EXTERN_C_BEGIN

BOOST_WINDOWS_API BoostSurfaceHandle boost_surface_create(
    void* hwnd,
    int32_t width,
    int32_t height,
    int32_t preferred_backend
) {
    try {
        size_t pixelCount = 0u;
        if (!ValidateSurfaceDimensions(width, height, pixelCount)) {
            return nullptr;
        }

        auto surface = std::make_unique<BoostSurface>();
        surface->hwnd = static_cast<HWND>(hwnd);
        surface->width = width;
        surface->height = height;
        surface->preferredBackend = preferred_backend;
        surface->activeBackend = BOOST_BACKEND_CPU_SOFTWARE;
        surface->hasAvx2 = DetectRuntimeAvx2Support();

        // ARGB32 piksel tamponu bir kez ayrılır ve başlangıçta opak siyahla sıfırlanır.
        surface->pixels.assign(pixelCount, 0xFF000000u);
        PrepareTopDownDibInfo(surface->dibInfo, width, height);

        // Pencere geçerli ve CPU zorlanmadıysa D3D11 GPU denenir; hatada sessizce CPU'ya düşülür.
        if (surface->hwnd != nullptr && preferred_backend != BOOST_BACKEND_CPU_SOFTWARE) {
            if (!surface->InitializeD3D11()) {
                surface->activeBackend = BOOST_BACKEND_CPU_SOFTWARE;
            }
        }

        return surface.release();
    } catch (...) {
        return nullptr;
    }
}

BOOST_WINDOWS_API void boost_surface_destroy(BoostSurfaceHandle surface) {
    if (surface == nullptr) {
        return;
    }
    try {
        std::unique_ptr<BoostSurface> owner(surface);
        owner->ReleaseD3D11Resources();
    } catch (...) {
        // C-ABI yıkıcı sınırında istisna asla dışarı sızmaz.
    }
}

BOOST_WINDOWS_API int32_t boost_surface_resize(
    BoostSurfaceHandle surface,
    int32_t width,
    int32_t height
) {
    try {
        if (surface == nullptr) {
            return -1;
        }
        size_t newPixelCount = 0u;
        if (!ValidateSurfaceDimensions(width, height, newPixelCount)) {
            return -1;
        }
        if (width == surface->width && height == surface->height) {
            return 0;
        }

        // Güçlü istisna güvenliği (strong exception safety): Önce yeni tampon ayrılır.
        std::vector<uint32_t> newPixels(newPixelCount, 0xFF000000u);
        surface->pixels.swap(newPixels);
        surface->width = width;
        surface->height = height;
        PrepareTopDownDibInfo(surface->dibInfo, width, height);

        if (surface->activeBackend == BOOST_BACKEND_D3D11_GPU && surface->swapChain) {
            // D3D11 kuralı: ResizeBuffers öncesi arka tampon ve yükleme dokusu serbest bırakılmalıdır.
            surface->uploadTexture.Reset();
            surface->backBuffer.Reset();
            if (surface->context) {
                surface->context->ClearState();
                surface->context->Flush();
            }

            const HRESULT hrResize = surface->swapChain->ResizeBuffers(
                0u,
                static_cast<UINT>(width),
                static_cast<UINT>(height),
                DXGI_FORMAT_B8G8R8A8_UNORM,
                0u
            );

            if (FAILED(hrResize) || !surface->CreateDynamicUploadAndBackBuffer(width, height)) {
                // Yeniden boyutlandırma GPU'da başarısız olursa sessizce CPU yazılım yoluna düşülür.
                surface->ReleaseD3D11Resources();
                surface->activeBackend = BOOST_BACKEND_CPU_SOFTWARE;
            }
        }

        return 0;
    } catch (...) {
        return -2;
    }
}

BOOST_WINDOWS_API int32_t boost_surface_active_backend(BoostSurfaceHandle surface) {
    try {
        if (surface == nullptr) {
            return -1;
        }
        return surface->activeBackend;
    } catch (...) {
        return -1;
    }
}

BOOST_WINDOWS_API void boost_surface_clear(BoostSurfaceHandle surface, BoostColor color) {
    try {
        if (surface == nullptr || surface->pixels.empty()) {
            return;
        }
        const uint32_t packed = PackArgb32(color);
        FillSpan32(surface->pixels.data(), surface->pixels.size(), packed, surface->hasAvx2);
    } catch (...) {
        // C-ABI sınırı korunur.
    }
}

BOOST_WINDOWS_API void boost_surface_fill_rect(
    BoostSurfaceHandle surface,
    BoostRect rect,
    BoostColor color
) {
    try {
        if (surface == nullptr || surface->pixels.empty() ||
            rect.w <= 0 || rect.h <= 0 || color.a == 0u) {
            return;
        }

        // 64-bit sınır aritmetiği int32_t taşmasını (overflow) tamamen ortadan kaldırır.
        const int64_t x0 = std::max<int64_t>(0, static_cast<int64_t>(rect.x));
        const int64_t y0 = std::max<int64_t>(0, static_cast<int64_t>(rect.y));
        const int64_t x1 = std::min<int64_t>(
            static_cast<int64_t>(surface->width),
            static_cast<int64_t>(rect.x) + static_cast<int64_t>(rect.w)
        );
        const int64_t y1 = std::min<int64_t>(
            static_cast<int64_t>(surface->height),
            static_cast<int64_t>(rect.y) + static_cast<int64_t>(rect.h)
        );

        if (x0 >= x1 || y0 >= y1) {
            return;
        }

        const int32_t cx0 = static_cast<int32_t>(x0);
        const int32_t cx1 = static_cast<int32_t>(x1);
        for (int32_t y = static_cast<int32_t>(y0); y < static_cast<int32_t>(y1); ++y) {
            FillHorizontalSpan(surface, y, cx0, cx1, color);
        }
    } catch (...) {
        // C-ABI sınırı korunur.
    }
}

BOOST_WINDOWS_API void boost_surface_fill_round_rect(
    BoostSurfaceHandle surface,
    BoostRect rect,
    int32_t radius,
    BoostColor color
) {
    try {
        if (surface == nullptr || surface->pixels.empty() ||
            rect.w <= 0 || rect.h <= 0 || color.a == 0u) {
            return;
        }
        if (radius <= 0) {
            boost_surface_fill_rect(surface, rect, color);
            return;
        }

        const int64_t clipX0 = std::max<int64_t>(0, static_cast<int64_t>(rect.x));
        const int64_t clipY0 = std::max<int64_t>(0, static_cast<int64_t>(rect.y));
        const int64_t clipX1 = std::min<int64_t>(
            static_cast<int64_t>(surface->width),
            static_cast<int64_t>(rect.x) + static_cast<int64_t>(rect.w)
        );
        const int64_t clipY1 = std::min<int64_t>(
            static_cast<int64_t>(surface->height),
            static_cast<int64_t>(rect.y) + static_cast<int64_t>(rect.h)
        );

        if (clipX0 >= clipX1 || clipY0 >= clipY1) {
            return;
        }

        const float maxRadius = 0.5f * static_cast<float>(std::min(rect.w, rect.h));
        const float rf = std::min(static_cast<float>(radius), maxRadius);
        const int64_t rCeil = static_cast<int64_t>(std::ceil(rf));

        const int64_t rx0 = static_cast<int64_t>(rect.x);
        const int64_t ry0 = static_cast<int64_t>(rect.y);
        const int64_t rx1 = rx0 + static_cast<int64_t>(rect.w);
        const int64_t ry1 = ry0 + static_cast<int64_t>(rect.h);

        // Köşe bölgeleri dışındaki orta yatay/dikey bantlarda sqrt hesabı atlanır.
        const int64_t innerY0 = ry0 + rCeil;
        const int64_t innerY1 = ry1 - rCeil;
        const int64_t innerX0 = rx0 + rCeil;
        const int64_t innerX1 = rx1 - rCeil;

        const float leftCenterX = static_cast<float>(rx0) + rf;
        const float rightCenterX = static_cast<float>(rx1) - rf;
        const float topCenterY = static_cast<float>(ry0) + rf;
        const float bottomCenterY = static_cast<float>(ry1) - rf;

        const int32_t sx0 = static_cast<int32_t>(clipX0);
        const int32_t sx1 = static_cast<int32_t>(clipX1);

        for (int64_t y = clipY0; y < clipY1; ++y) {
            const int32_t iy = static_cast<int32_t>(y);
            // Orta bantta köşe kavisi olmadığı için tam satır hızlı doldurulur.
            if (y >= innerY0 && y < innerY1) {
                FillHorizontalSpan(surface, iy, sx0, sx1, color);
                continue;
            }

            const float py = static_cast<float>(y) + 0.5f;
            const float cy = (y < innerY0) ? topCenterY : bottomCenterY;
            const float dy = py - cy;
            const float dy2 = dy * dy;

            uint32_t* row = surface->pixels.data() +
                            (static_cast<size_t>(iy) * static_cast<size_t>(surface->width));

            // Sol köşe bölgesi (yumuşatılmış anti-aliased SDF kapsaması).
            const int64_t leftEnd = std::min(clipX1, innerX0);
            for (int64_t x = clipX0; x < leftEnd; ++x) {
                const float dx = (static_cast<float>(x) + 0.5f) - leftCenterX;
                const float dist = std::sqrt(dx * dx + dy2) - rf;
                const float coverage = std::clamp(0.5f - dist, 0.0f, 1.0f);
                if (coverage > 0.0f) {
                    const uint32_t effAlpha = static_cast<uint32_t>(
                        std::lround(coverage * static_cast<float>(color.a))
                    );
                    row[x] = BlendArgb32(row[x], color.r, color.g, color.b, effAlpha);
                }
            }

            // İki köşe arasındaki düz yatay şerit hızlı span ile doldurulur.
            const int64_t midStart = std::max(clipX0, innerX0);
            const int64_t midEnd = std::min(clipX1, innerX1);
            if (midStart < midEnd) {
                FillHorizontalSpan(
                    surface,
                    iy,
                    static_cast<int32_t>(midStart),
                    static_cast<int32_t>(midEnd),
                    color
                );
            }

            // Sağ köşe bölgesi (yumuşatılmış anti-aliased SDF kapsaması).
            const int64_t rightStart = std::max(clipX0, std::max(innerX0, innerX1));
            for (int64_t x = rightStart; x < clipX1; ++x) {
                const float dx = (static_cast<float>(x) + 0.5f) - rightCenterX;
                const float dist = std::sqrt(dx * dx + dy2) - rf;
                const float coverage = std::clamp(0.5f - dist, 0.0f, 1.0f);
                if (coverage > 0.0f) {
                    const uint32_t effAlpha = static_cast<uint32_t>(
                        std::lround(coverage * static_cast<float>(color.a))
                    );
                    row[x] = BlendArgb32(row[x], color.r, color.g, color.b, effAlpha);
                }
            }
        }
    } catch (...) {
        // C-ABI sınırı korunur.
    }
}

BOOST_WINDOWS_API void boost_surface_draw_rect_outline(
    BoostSurfaceHandle surface,
    BoostRect rect,
    int32_t thickness,
    BoostColor color
) {
    try {
        if (surface == nullptr || surface->pixels.empty() ||
            rect.w <= 0 || rect.h <= 0 || thickness <= 0 || color.a == 0u) {
            return;
        }

        // Kalınlık dikdörtgeni tamamen kapatıyorsa çift karıştırmayı önlemek için tek dolgu yapılır.
        const int64_t doubleT = static_cast<int64_t>(thickness) * 2;
        if (doubleT >= static_cast<int64_t>(rect.w) || doubleT >= static_cast<int64_t>(rect.h)) {
            boost_surface_fill_rect(surface, rect, color);
            return;
        }

        // 4 çakışmayan şerit yarı saydam kenarlıklarda köşe koyulaşmasını engeller.
        const BoostRect topBar{ rect.x, rect.y, rect.w, thickness };
        const BoostRect bottomBar{ rect.x, rect.y + rect.h - thickness, rect.w, thickness };
        const int32_t innerH = rect.h - (thickness * 2);
        const BoostRect leftBar{ rect.x, rect.y + thickness, thickness, innerH };
        const BoostRect rightBar{ rect.x + rect.w - thickness, rect.y + thickness, thickness, innerH };

        boost_surface_fill_rect(surface, topBar, color);
        boost_surface_fill_rect(surface, bottomBar, color);
        boost_surface_fill_rect(surface, leftBar, color);
        boost_surface_fill_rect(surface, rightBar, color);
    } catch (...) {
        // C-ABI sınırı korunur.
    }
}

BOOST_WINDOWS_API void boost_surface_draw_line(
    BoostSurfaceHandle surface,
    int32_t x1,
    int32_t y1,
    int32_t x2,
    int32_t y2,
    BoostColor color
) {
    try {
        if (surface == nullptr || surface->pixels.empty() ||
            surface->width <= 0 || surface->height <= 0 || color.a == 0u) {
            return;
        }

        // Tek nokta özel durumu: Liang-Barsky'de sıfıra bölmeyi önler ve pikseli doğrudan çizer.
        if (x1 == x2 && y1 == y2) {
            if (x1 >= 0 && x1 < surface->width && y1 >= 0 && y1 < surface->height) {
                const size_t idx = (static_cast<size_t>(y1) * static_cast<size_t>(surface->width)) +
                                   static_cast<size_t>(x1);
                surface->pixels[idx] = BlendArgb32(
                    surface->pixels[idx],
                    color.r,
                    color.g,
                    color.b,
                    color.a
                );
            }
            return;
        }

        double fx0 = static_cast<double>(x1);
        double fy0 = static_cast<double>(y1);
        double fx1 = static_cast<double>(x2);
        double fy1 = static_cast<double>(y2);
        const double maxX = static_cast<double>(surface->width - 1);
        const double maxY = static_cast<double>(surface->height - 1);

        if (!ClipLineToBounds(fx0, fy0, fx1, fy1, maxX, maxY)) {
            return;
        }

        int64_t cx = static_cast<int64_t>(std::llround(fx0));
        int64_t cy = static_cast<int64_t>(std::llround(fy0));
        const int64_t ex = static_cast<int64_t>(std::llround(fx1));
        const int64_t ey = static_cast<int64_t>(std::llround(fy1));

        // Klasik tam sayılı Bresenham doğru çizim algoritması.
        const int64_t dx = (ex >= cx) ? (ex - cx) : (cx - ex);
        const int64_t dy = (ey >= cy) ? (ey - cy) : (cy - ey);
        const int64_t sx = (cx < ex) ? 1 : -1;
        const int64_t sy = (cy < ey) ? 1 : -1;
        int64_t err = dx - dy;

        const int64_t surfW = static_cast<int64_t>(surface->width);
        const int64_t surfH = static_cast<int64_t>(surface->height);

        while (true) {
            if (cx >= 0 && cx < surfW && cy >= 0 && cy < surfH) {
                const size_t idx = (static_cast<size_t>(cy) * static_cast<size_t>(surface->width)) +
                                   static_cast<size_t>(cx);
                surface->pixels[idx] = BlendArgb32(
                    surface->pixels[idx],
                    color.r,
                    color.g,
                    color.b,
                    color.a
                );
            }
            if (cx == ex && cy == ey) {
                break;
            }
            const int64_t e2 = err * 2;
            if (e2 > -dy) {
                err -= dy;
                cx += sx;
            }
            if (e2 < dx) {
                err += dx;
                cy += sy;
            }
        }
    } catch (...) {
        // C-ABI sınırı korunur.
    }
}

BOOST_WINDOWS_API void boost_surface_draw_color_wheel(
    BoostSurfaceHandle surface,
    int32_t cx,
    int32_t cy,
    int32_t radius,
    float value_v
) {
    try {
        if (surface == nullptr || surface->pixels.empty() || radius <= 0) {
            return;
        }

        const float clampedV = std::clamp(value_v, 0.0f, 1.0f);
        const float rf = static_cast<float>(radius);
        const float invRf = 1.0f / rf;
        const float radToDeg = 180.0f / kPiFloat;

        const int64_t x0 = std::max<int64_t>(0, static_cast<int64_t>(cx) - static_cast<int64_t>(radius) - 1);
        const int64_t y0 = std::max<int64_t>(0, static_cast<int64_t>(cy) - static_cast<int64_t>(radius) - 1);
        const int64_t x1 = std::min<int64_t>(
            static_cast<int64_t>(surface->width),
            static_cast<int64_t>(cx) + static_cast<int64_t>(radius) + 2
        );
        const int64_t y1 = std::min<int64_t>(
            static_cast<int64_t>(surface->height),
            static_cast<int64_t>(cy) + static_cast<int64_t>(radius) + 2
        );

        if (x0 >= x1 || y0 >= y1) {
            return;
        }

        const float outerCutoff = rf + 1.0f;
        const float outerCutoffSq = outerCutoff * outerCutoff;

        for (int64_t y = y0; y < y1; ++y) {
            const float dy = static_cast<float>(y - static_cast<int64_t>(cy));
            const float dy2 = dy * dy;
            uint32_t* row = surface->pixels.data() +
                            (static_cast<size_t>(y) * static_cast<size_t>(surface->width));

            for (int64_t x = x0; x < x1; ++x) {
                const float dx = static_cast<float>(x - static_cast<int64_t>(cx));
                const float distSq = dx * dx + dy2;
                if (distSq > outerCutoffSq) {
                    continue;
                }

                const float dist = std::sqrt(distSq);
                // Daire kenarında 1 piksellik yumuşatılmış (anti-aliased) geçiş hesaplanır.
                const float coverage = std::clamp(rf + 0.5f - dist, 0.0f, 1.0f);
                if (coverage <= 0.0f) {
                    continue;
                }

                const float saturation = std::clamp(dist * invRf, 0.0f, 1.0f);
                float hueDeg = std::atan2(dy, dx) * radToDeg;
                if (hueDeg < 0.0f) {
                    hueDeg += 360.0f;
                }

                uint8_t r = 0u;
                uint8_t g = 0u;
                uint8_t b = 0u;
                HsvToRgb(hueDeg, saturation, clampedV, r, g, b);

                const uint32_t alpha = static_cast<uint32_t>(std::lround(coverage * 255.0f));
                row[x] = BlendArgb32(row[x], r, g, b, alpha);
            }
        }
    } catch (...) {
        // C-ABI sınırı korunur.
    }
}

BOOST_WINDOWS_API void boost_surface_present(BoostSurfaceHandle surface, void* hdc_optional) {
    try {
        if (surface == nullptr || surface->pixels.empty() ||
            surface->width <= 0 || surface->height <= 0) {
            return;
        }

        // WM_PAINT veya canlı önizleme sırasında hazır HDC verildiyse anında GDI blit yapılır.
        if (hdc_optional != nullptr) {
            surface->BlitToHdc(static_cast<HDC>(hdc_optional));
            return;
        }

        // D3D11 donanım arka ucu aktifse dinamik doku güncellenip SwapChain->Present(1, 0) çağrılır.
        if (surface->activeBackend == BOOST_BACKEND_D3D11_GPU) {
            if (surface->PresentD3D11()) {
                return;
            }
        }

        // CPU yazılım geri dönüşü: Pencere geçerliyse RAII WindowDC üzerinden GDI blit yapılır.
        if (surface->hwnd != nullptr && IsWindow(surface->hwnd) != FALSE) {
            ScopedSurfaceWindowDC winDc(surface->hwnd);
            if (winDc.Get() != nullptr) {
                surface->BlitToHdc(winDc.Get());
            }
        }
    } catch (...) {
        // C-ABI sınırı korunur.
    }
}

BOOST_WINDOWS_API const uint32_t* boost_surface_pixels(
    BoostSurfaceHandle surface,
    int32_t* out_w,
    int32_t* out_h
) {
    try {
        if (surface == nullptr || surface->pixels.empty()) {
            if (out_w != nullptr) {
                *out_w = 0;
            }
            if (out_h != nullptr) {
                *out_h = 0;
            }
            return nullptr;
        }

        if (out_w != nullptr) {
            *out_w = surface->width;
        }
        if (out_h != nullptr) {
            *out_h = surface->height;
        }
        return surface->pixels.data();
    } catch (...) {
        if (out_w != nullptr) {
            *out_w = 0;
        }
        if (out_h != nullptr) {
            *out_h = 0;
        }
        return nullptr;
    }
}

BOOST_EXTERN_C_END
