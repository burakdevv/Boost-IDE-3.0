/**
 * @file    splash_player.cpp
 * @module  Boost.IDE.Splash (GUI-IDE.dll)
 * @purpose Windows Media Foundation (IMFSourceReader) kullanarak Boost IDE açılış
 *          videosunu (`acilis.mp4`) RGB32 biçiminde kare kare çözen, ekranın tam
 *          ortasında çerçevesiz ve Windows 11 yuvarlatılmış köşeli `720x405` (16:9)
 *          pencerede gerçek video zaman damgasına (`llTimestamp`) göre titreşimsiz
 *          oynatan ve `--self-test` kipinde ilk 3 video karesini fiilen doğrulayan
 *          C-ABI açılış animasyonu oynatıcısıdır.
 *          Bağımlılıklar: <windows.h>, <mfapi.h>, <mfidl.h>, <mfreadwrite.h>,
 *          <mferror.h>, boost_ide.h, boost_graphics.h, boost_utf.h.
 */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>

#include "boost_graphics.h"
#include "boost_ide.h"
#include "boost_utf.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <exception>
#include <filesystem>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

#if defined(_MSC_VER)
#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfreadwrite.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")
#endif

namespace {

constexpr int32_t kSplashWidth = 720;
constexpr int32_t kSplashHeight = 405;
constexpr int32_t kDefaultMaxDurationMs = 5500;
constexpr wchar_t kSplashWindowClass[] = L"BoostIdeSplashVideoWindowClass";
constexpr wchar_t kDefaultSplashVideoPath[] = L"C:\\Users\\pc\\Downloads\\acilis.mp4";

// ============================================================================
// RAII COM ve Media Foundation Kaynak Koruyucuları (Sıfır Sızıntı)
// ============================================================================

/**
 * @brief  Herhangi bir COM arayüzünü (IMFSourceReader, IMFSample vb.) kapsam
 *         sonunda `Release()` ile deterministik serbest bırakan RAII koruyucu.
 * @note   Sahiplik (ownership): Tekil sahiplik; kopyalanamaz, taşıma noexcept'tir.
 */
template <typename T>
class ComGuard {
public:
    ComGuard() noexcept = default;
    explicit ComGuard(T* ptr) noexcept : m_ptr(ptr) {}
    ~ComGuard() noexcept { Reset(); }

    ComGuard(const ComGuard&) = delete;
    ComGuard& operator=(const ComGuard&) = delete;

    ComGuard(ComGuard&& other) noexcept : m_ptr(other.m_ptr) {
        other.m_ptr = nullptr;
    }

    ComGuard& operator=(ComGuard&& other) noexcept {
        if (this != &other) {
            Reset();
            m_ptr = other.m_ptr;
            other.m_ptr = nullptr;
        }
        return *this;
    }

    void Reset(T* next = nullptr) noexcept {
        if (m_ptr != nullptr) {
            m_ptr->Release();
        }
        m_ptr = next;
    }

    T* Get() const noexcept { return m_ptr; }
    T* operator->() const noexcept { return m_ptr; }
    T** Put() noexcept {
        Reset();
        return &m_ptr;
    }
    explicit operator bool() const noexcept { return m_ptr != nullptr; }

private:
    T* m_ptr = nullptr;
};

/**
 * @brief  COM apartman yaşam döngüsünü kapsam sonunda deterministik sonlandırır.
 * @note   Çağran iş parçacığı COM'u farklı kipte (RPC_E_CHANGED_MODE) zaten
 *         başlattıysa mevcut apartmanı bozmamak için CoUninitialize çağırmaz.
 */
class ComInitGuard {
public:
    ComInitGuard() noexcept {
        const HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        if (hr == S_OK || hr == S_FALSE) {
            m_initialized = true;
            m_ok = true;
        } else if (hr == RPC_E_CHANGED_MODE) {
            // İş parçacığı COM'u daha önce MTA olarak başlatmış; Media Foundation yine çalışır.
            m_initialized = false;
            m_ok = true;
        }
    }

    ~ComInitGuard() noexcept {
        if (m_initialized) {
            CoUninitialize();
        }
    }

    ComInitGuard(const ComInitGuard&) = delete;
    ComInitGuard& operator=(const ComInitGuard&) = delete;

    bool IsOk() const noexcept { return m_ok; }

private:
    bool m_initialized = false;
    bool m_ok = false;
};

/**
 * @brief  Windows Media Foundation (`MFStartup` / `MFShutdown`) yaşam döngüsü koruyucusu.
 */
class MfStartupGuard {
public:
    MfStartupGuard() noexcept {
        // Yerel dosya oynatımında soket başlatma maliyeti gereksiz olduğu için MFSTARTUP_NOSOCKET seçilir.
        m_ok = SUCCEEDED(MFStartup(MF_VERSION, MFSTARTUP_NOSOCKET));
    }

    ~MfStartupGuard() noexcept {
        if (m_ok) {
            MFShutdown();
        }
    }

    MfStartupGuard(const MfStartupGuard&) = delete;
    MfStartupGuard& operator=(const MfStartupGuard&) = delete;

    bool IsOk() const noexcept { return m_ok; }

private:
    bool m_ok = false;
};

// ============================================================================
// UTF-8 / Dosya Yolu ve Kare Çözümleme Yardımcıları
// ============================================================================

bool Utf8ToWide(std::string_view utf8, std::wstring& outWide) {
    outWide.clear();
    if (utf8.empty()) {
        return true;
    }
    size_t required = 0u;
    if (boost_utf8_to_utf16(utf8.data(), utf8.size(), nullptr, 0u, &required) != BOOST_UTF_OK) {
        return false;
    }
    std::vector<uint16_t> buf(required + 1u, 0u);
    if (boost_utf8_to_utf16(utf8.data(), utf8.size(), buf.data(), buf.size(), &required) != BOOST_UTF_OK) {
        return false;
    }
    outWide.assign(reinterpret_cast<const wchar_t*>(buf.data()), required);
    return true;
}

bool WideToUtf8(std::wstring_view wide, std::string& outUtf8) {
    outUtf8.clear();
    if (wide.empty()) {
        return true;
    }
    const auto* raw16 = reinterpret_cast<const uint16_t*>(wide.data());
    size_t required = 0u;
    if (boost_utf16_to_utf8(raw16, wide.size(), nullptr, 0u, &required) != BOOST_UTF_OK) {
        return false;
    }
    std::vector<char> buf(required + 1u, '\0');
    if (boost_utf16_to_utf8(raw16, wide.size(), buf.data(), buf.size(), &required) != BOOST_UTF_OK) {
        return false;
    }
    outUtf8.assign(buf.data(), required);
    return true;
}

std::filesystem::path GetExeDirectory() {
    std::wstring buf(MAX_PATH, L'\0');
    for (;;) {
        const DWORD len = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
        if (len == 0u) {
            return {};
        }
        if (len < static_cast<DWORD>(buf.size()) - 1u) {
            buf.resize(len);
            return std::filesystem::path(buf).parent_path();
        }
        buf.resize(buf.size() * 2u);
    }
}

/**
 * @brief  Açılış videosu yolunu öncelik sırasıyla çözümler:
 *         1. Parametrede verilen açık UTF-8 yol,
 *         2. `C:\Users\pc\Downloads\acilis.mp4`,
 *         3. `<exe_dir>\assets\acilis.mp4`,
 *         4. `<exe_dir>\acilis.mp4`.
 */
bool ResolveSplashVideoPath(const char* mp4PathUtf8, std::filesystem::path& outPath) {
    std::error_code ec;
    if (mp4PathUtf8 != nullptr && mp4PathUtf8[0] != '\0') {
        std::wstring explicitWide;
        if (Utf8ToWide(mp4PathUtf8, explicitWide)) {
            const std::filesystem::path cand(explicitWide);
            if (std::filesystem::is_regular_file(cand, ec)) {
                outPath = cand;
                return true;
            }
        }
    }

    const std::filesystem::path primary(kDefaultSplashVideoPath);
    ec.clear();
    if (std::filesystem::is_regular_file(primary, ec)) {
        outPath = primary;
        return true;
    }

    const std::filesystem::path exeDir = GetExeDirectory();
    if (!exeDir.empty()) {
        const std::filesystem::path assetFallback = exeDir / L"assets" / L"acilis.mp4";
        ec.clear();
        if (std::filesystem::is_regular_file(assetFallback, ec)) {
            outPath = assetFallback;
            return true;
        }
        const std::filesystem::path localFallback = exeDir / L"acilis.mp4";
        ec.clear();
        if (std::filesystem::is_regular_file(localFallback, ec)) {
            outPath = localFallback;
            return true;
        }
    }

    return false;
}

/**
 * @brief  Çözülmüş bir IMFSample video karesini satır adımı (stride) işaretine bakılmaksızın
 *         yukarıdan aşağıya (top-down) sıkı paketlenmiş 32-bit RGB32 tamponuna kopyalar.
 */
bool CopySampleToTopDownRgb32(
    IMFSample* sample,
    uint32_t width,
    uint32_t height,
    int32_t defaultStride,
    std::vector<uint8_t>& outRgb32
) {
    if (sample == nullptr || width == 0u || height == 0u) {
        return false;
    }

    ComGuard<IMFMediaBuffer> mediaBuf;
    if (FAILED(sample->ConvertToContiguousBuffer(mediaBuf.Put())) || !mediaBuf) {
        return false;
    }

    const size_t rowBytes = static_cast<size_t>(width) * 4u;
    const size_t totalBytes = rowBytes * static_cast<size_t>(height);
    if (outRgb32.size() != totalBytes) {
        outRgb32.resize(totalBytes);
    }

    // IMF2DBuffer varsa doğrudan satır başlangıç işaretçisi ve işaretli pitch ile kopyalama
    // hem yukarıdan-aşağıya hem aşağıdan-yukarıya yüzeyleri sıfır bozulmayla işler.
    ComGuard<IMF2DBuffer> buf2d;
    if (SUCCEEDED(mediaBuf->QueryInterface(__uuidof(IMF2DBuffer), reinterpret_cast<void**>(buf2d.Put()))) && buf2d) {
        BYTE* scanline0 = nullptr;
        LONG pitch = 0;
        if (SUCCEEDED(buf2d->Lock2D(&scanline0, &pitch)) && scanline0 != nullptr) {
            const size_t absPitch = static_cast<size_t>(pitch < 0 ? -pitch : pitch);
            if (absPitch >= rowBytes) {
                for (uint32_t y = 0u; y < height; ++y) {
                    const uint8_t* srcRow = scanline0 + static_cast<ptrdiff_t>(y) * static_cast<ptrdiff_t>(pitch);
                    std::memcpy(outRgb32.data() + static_cast<size_t>(y) * rowBytes, srcRow, rowBytes);
                }
                buf2d->Unlock2D();
                return true;
            }
            buf2d->Unlock2D();
        }
    }

    // Düz IMFMediaBuffer geri dönüş yolu (fallback).
    BYTE* rawData = nullptr;
    DWORD maxLen = 0u;
    DWORD curLen = 0u;
    if (FAILED(mediaBuf->Lock(&rawData, &maxLen, &curLen)) || rawData == nullptr) {
        return false;
    }

    const int32_t stride = (defaultStride != 0) ? defaultStride : static_cast<int32_t>(rowBytes);
    const size_t absStride = static_cast<size_t>(stride < 0 ? -stride : stride);
    bool copied = false;
    if (absStride >= rowBytes && static_cast<size_t>(curLen) >= absStride * static_cast<size_t>(height)) {
        for (uint32_t y = 0u; y < height; ++y) {
            const size_t srcRowIdx = (stride >= 0) ? static_cast<size_t>(y) : static_cast<size_t>(height - 1u - y);
            const uint8_t* srcRow = rawData + srcRowIdx * absStride;
            std::memcpy(outRgb32.data() + static_cast<size_t>(y) * rowBytes, srcRow, rowBytes);
        }
        copied = true;
    }

    mediaBuf->Unlock();
    return copied;
}

/**
 * @brief  Çerçevesiz açılış penceresinin canlı durum ve son video karesi deposu.
 * @note   Sahiplik: Yalnızca `boost_ide_play_splash_video` çağrısı süresince yığında yaşar.
 */
struct SplashWindowState {
    HWND hwnd = nullptr;
    bool skipRequested = false;
    uint32_t videoW = 0u;
    uint32_t videoH = 0u;
    std::vector<uint8_t> frameRgb32;
    bool hasFrame = false;

    void BlitFrameToDc(HDC dc, int32_t dstW, int32_t dstH) const noexcept {
        if (dc == nullptr || dstW <= 0 || dstH <= 0) {
            return;
        }
        if (!hasFrame || frameRgb32.empty() || videoW == 0u || videoH == 0u) {
            HBRUSH bg = CreateSolidBrush(RGB(14, 17, 22));
            if (bg != nullptr) {
                const RECT r{ 0, 0, dstW, dstH };
                FillRect(dc, &r, bg);
                DeleteObject(bg);
            }
            return;
        }

        BITMAPINFO bi{};
        bi.bmiHeader.biSize = static_cast<DWORD>(sizeof(BITMAPINFOHEADER));
        bi.bmiHeader.biWidth = static_cast<LONG>(videoW);
        // Negatif yükseklik (-videoH) yukarıdan-aşağıya (top-down) DIB sırasını garanti eder.
        bi.bmiHeader.biHeight = -static_cast<LONG>(videoH);
        bi.bmiHeader.biPlanes = 1u;
        bi.bmiHeader.biBitCount = 32u;
        bi.bmiHeader.biCompression = BI_RGB;

        const int prevMode = SetStretchBltMode(dc, HALFTONE);
        SetBrushOrgEx(dc, 0, 0, nullptr);
        StretchDIBits(
            dc,
            0,
            0,
            dstW,
            dstH,
            0,
            0,
            static_cast<int>(videoW),
            static_cast<int>(videoH),
            frameRgb32.data(),
            &bi,
            DIB_RGB_COLORS,
            SRCCOPY
        );
        SetStretchBltMode(dc, prevMode);
    }

    static LRESULT CALLBACK WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        SplashWindowState* self = nullptr;
        if (msg == WM_NCCREATE) {
            const auto* cs = reinterpret_cast<const CREATESTRUCTW*>(lParam);
            self = static_cast<SplashWindowState*>(cs->lpCreateParams);
            SetWindowLongPtrW(hWnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
            if (self != nullptr) {
                self->hwnd = hWnd;
            }
        } else {
            self = reinterpret_cast<SplashWindowState*>(GetWindowLongPtrW(hWnd, GWLP_USERDATA));
        }

        if (self != nullptr) {
            switch (msg) {
                case WM_ERASEBKGND:
                    // Arka plan temizliği atlanarak kareler arası titreşim (flicker) sıfırlanır.
                    return 1;

                case WM_PAINT: {
                    PAINTSTRUCT ps{};
                    HDC dc = BeginPaint(hWnd, &ps);
                    if (dc != nullptr) {
                        RECT cr{};
                        GetClientRect(hWnd, &cr);
                        self->BlitFrameToDc(dc, cr.right - cr.left, cr.bottom - cr.top);
                    }
                    EndPaint(hWnd, &ps);
                    return 0;
                }

                case WM_LBUTTONDOWN:
                case WM_RBUTTONDOWN:
                    self->skipRequested = true;
                    return 0;

                case WM_KEYDOWN:
                    if (wParam == VK_ESCAPE || wParam == VK_SPACE || wParam == VK_RETURN) {
                        self->skipRequested = true;
                    }
                    return 0;

                case WM_CLOSE:
                    self->skipRequested = true;
                    return 0;

                default:
                    break;
            }
        }
        return DefWindowProcW(hWnd, msg, wParam, lParam);
    }
};

/**
 * @brief  Yüksek çözünürlüklü performans sayacı (QueryPerformanceCounter) üzerinden
 *         geçen süreyi milisaniye cinsinden hesaplar.
 */
double ElapsedMsSince(LARGE_INTEGER startTick, LARGE_INTEGER freq) noexcept {
    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);
    if (freq.QuadPart <= 0) {
        return 0.0;
    }
    return static_cast<double>(now.QuadPart - startTick.QuadPart) * 1000.0 / static_cast<double>(freq.QuadPart);
}

/**
 * @brief  Bekleyen tüm Win32 pencere mesajlarını işlemeden geçer (tıklama/Escape anında algılanır).
 */
void PumpSplashMessages(HWND hwnd) noexcept {
    MSG msg{};
    while (PeekMessageW(&msg, hwnd, 0u, 0u, PM_REMOVE) != FALSE) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
}

} // namespace

// ============================================================================
// C-ABI DLL Giriş Noktası (GUI-IDE.dll)
// ============================================================================

BOOST_EXTERN_C_BEGIN

BOOST_GUI_IDE_API int32_t boost_ide_play_splash_video(
    const char* mp4_path_utf8,
    int32_t max_duration_ms,
    int32_t self_test_mode
) {
    try {
        std::filesystem::path videoPath;
        if (!ResolveSplashVideoPath(mp4_path_utf8, videoPath)) {
            return -2;
        }

        ComInitGuard comInit;
        if (!comInit.IsOk()) {
            return -3;
        }

        MfStartupGuard mfGuard;
        if (!mfGuard.IsOk()) {
            return -4;
        }

        // Video işleme etkinleştirilerek donanım/yazılım YUV -> RGB32 renk dönüşümü sağlanır.
        ComGuard<IMFAttributes> readerAttrs;
        if (FAILED(MFCreateAttributes(readerAttrs.Put(), 1u)) || !readerAttrs) {
            return -5;
        }
        readerAttrs->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);

        ComGuard<IMFSourceReader> reader;
        if (FAILED(MFCreateSourceReaderFromURL(videoPath.c_str(), readerAttrs.Get(), reader.Put())) || !reader) {
            return -6;
        }

        // Yalnızca ilk video akışı seçilir; ses akışı çözme maliyeti sıfırlanır.
        reader->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS), FALSE);
        if (FAILED(reader->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), TRUE))) {
            return -7;
        }

        ComGuard<IMFMediaType> desiredType;
        if (FAILED(MFCreateMediaType(desiredType.Put())) || !desiredType) {
            return -8;
        }
        desiredType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        desiredType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);

        if (FAILED(reader->SetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), nullptr, desiredType.Get()))) {
            return -9;
        }

        ComGuard<IMFMediaType> actualType;
        if (FAILED(reader->GetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), actualType.Put())) || !actualType) {
            return -10;
        }

        UINT32 vidW = 0u;
        UINT32 vidH = 0u;
        if (FAILED(MFGetAttributeSize(actualType.Get(), MF_MT_FRAME_SIZE, &vidW, &vidH)) || vidW == 0u || vidH == 0u) {
            return -11;
        }

        UINT32 rawStride = 0u;
        int32_t defaultStride = static_cast<int32_t>(vidW * 4u);
        if (SUCCEEDED(actualType->GetUINT32(MF_MT_DEFAULT_STRIDE, &rawStride))) {
            defaultStride = static_cast<int32_t>(rawStride);
        }

        // --- SELF-TEST KİPİ: İlk 3 video karesini fiilen RGB32 olarak çöz ve doğrula ---
        if (self_test_mode != 0) {
            std::vector<uint8_t> frameBuf;
            int32_t decodedFrames = 0;
            size_t lastFrameBytes = 0u;

            for (int attempt = 0; attempt < 16 && decodedFrames < 3; ++attempt) {
                DWORD streamIndex = 0u;
                DWORD flags = 0u;
                LONGLONG timestamp = 0;
                ComGuard<IMFSample> sample;

                const HRESULT hr = reader->ReadSample(
                    static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM),
                    0u,
                    &streamIndex,
                    &flags,
                    &timestamp,
                    sample.Put()
                );
                if (FAILED(hr)) {
                    return -12;
                }
                if ((flags & MF_SOURCE_READERF_ENDOFSTREAM) != 0u) {
                    break;
                }
                if (!sample) {
                    continue;
                }

                if (CopySampleToTopDownRgb32(sample.Get(), vidW, vidH, defaultStride, frameBuf)) {
                    ++decodedFrames;
                    lastFrameBytes = frameBuf.size();
                }
            }

            if (decodedFrames < 1 || lastFrameBytes != static_cast<size_t>(vidW) * static_cast<size_t>(vidH) * 4u) {
                return -13;
            }

            std::string pathUtf8;
            WideToUtf8(videoPath.wstring(), pathUtf8);
            std::cout << "[BoostIDE Splash SelfTest] BASARILI | Video=" << pathUtf8
                      << " | Resolution=" << vidW << "x" << vidH
                      << " | DecodedFrames=" << decodedFrames
                      << " | FrameBytes=" << lastFrameBytes << "\n";
            std::cout.flush();
            return 0;
        }

        // --- ETKİLEŞİMLİ KİP: 720x405 çerçevesiz, yuvarlatılmış pencerede gerçek FPS oynatım ---
        const int32_t durationLimitMs = (max_duration_ms > 0) ? max_duration_ms : kDefaultMaxDurationMs;
        HINSTANCE hInst = GetModuleHandleW(nullptr);

        WNDCLASSEXW wc{};
        wc.cbSize = static_cast<UINT>(sizeof(wc));
        wc.style = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = &SplashWindowState::WndProc;
        wc.hInstance = hInst;
        wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
        wc.hbrBackground = nullptr;
        wc.lpszClassName = kSplashWindowClass;
        RegisterClassExW(&wc);

        SplashWindowState state{};
        state.videoW = vidW;
        state.videoH = vidH;

        const int32_t scrW = GetSystemMetrics(SM_CXSCREEN);
        const int32_t scrH = GetSystemMetrics(SM_CYSCREEN);
        const int32_t posX = std::max<int32_t>(0, (scrW - kSplashWidth) / 2);
        const int32_t posY = std::max<int32_t>(0, (scrH - kSplashHeight) / 2);

        HWND splashHwnd = CreateWindowExW(
            WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
            kSplashWindowClass,
            L"Boost IDE",
            WS_POPUP | WS_VISIBLE,
            posX,
            posY,
            kSplashWidth,
            kSplashHeight,
            nullptr,
            nullptr,
            hInst,
            &state
        );
        if (splashHwnd == nullptr) {
            return -14;
        }

        // Windows 11 yuvarlatılmış köşeler ve koyu çerçeve uygulanır.
        boost_win11_apply_window_chrome(splashHwnd, 1, 1, 0);
        ShowWindow(splashHwnd, SW_SHOW);
        UpdateWindow(splashHwnd);
        SetForegroundWindow(splashHwnd);

        LARGE_INTEGER freq{};
        LARGE_INTEGER playStart{};
        QueryPerformanceFrequency(&freq);
        QueryPerformanceCounter(&playStart);

        bool hasFirstPts = false;
        LONGLONG firstPts100Ns = 0;

        while (!state.skipRequested) {
            PumpSplashMessages(splashHwnd);
            if (state.skipRequested) {
                break;
            }
            if (ElapsedMsSince(playStart, freq) >= static_cast<double>(durationLimitMs)) {
                break;
            }

            DWORD streamIndex = 0u;
            DWORD flags = 0u;
            LONGLONG timestamp100Ns = 0;
            ComGuard<IMFSample> sample;

            const HRESULT hr = reader->ReadSample(
                static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM),
                0u,
                &streamIndex,
                &flags,
                &timestamp100Ns,
                sample.Put()
            );
            if (FAILED(hr) || (flags & MF_SOURCE_READERF_ENDOFSTREAM) != 0u) {
                break;
            }
            if (!sample) {
                continue;
            }

            if (!CopySampleToTopDownRgb32(sample.Get(), vidW, vidH, defaultStride, state.frameRgb32)) {
                continue;
            }
            state.hasFrame = true;

            if (!hasFirstPts) {
                hasFirstPts = true;
                firstPts100Ns = timestamp100Ns;
                QueryPerformanceCounter(&playStart);
            } else {
                // Video zaman damgasına (100ns -> ms) göre gerçek FPS zamanlaması korunur.
                const double targetMs = std::max(0.0, static_cast<double>(timestamp100Ns - firstPts100Ns) / 10000.0);
                while (!state.skipRequested) {
                    PumpSplashMessages(splashHwnd);
                    const double nowMs = ElapsedMsSince(playStart, freq);
                    if (nowMs >= targetMs || nowMs >= static_cast<double>(durationLimitMs)) {
                        break;
                    }
                    const double remainMs = targetMs - nowMs;
                    Sleep(remainMs > 4.0 ? 2u : 1u);
                }
            }

            if (state.skipRequested) {
                break;
            }

            HDC wndDc = GetDC(splashHwnd);
            if (wndDc != nullptr) {
                state.BlitFrameToDc(wndDc, kSplashWidth, kSplashHeight);
                ReleaseDC(splashHwnd, wndDc);
            }
        }

        DestroyWindow(splashHwnd);
        UnregisterClassW(kSplashWindowClass, hInst);
        return 0;
    } catch (...) {
        return -99;
    }
}

BOOST_EXTERN_C_END
