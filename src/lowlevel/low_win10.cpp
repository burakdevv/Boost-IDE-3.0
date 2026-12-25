/**
 * @file    low_win10.cpp
 * @module  Boost.LowLevel.Win10 (LowWindows10.dll)
 * @purpose Windows 10/11 süreçleri için dinamik yüklemeli PerMonitorV2 DPI
 *          farkındalığı etkinleştirme ve RtlGetVersion tabanlı gerçek işletim
 *          sistemi derleme numarası (build number) sorgulama işlevlerini sunar.
 *          Bağımlılıklar: <windows.h>, boost_graphics.h.
 */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "boost_graphics.h"

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#if defined(_MSC_VER)
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "advapi32.lib")
#endif

namespace {

/**
 * @brief  LoadLibraryW ile açılan DLL tutamacını kapsam sonunda serbest bırakan
 *         RAII sarmalayıcısı (FreeLibrary sızıntısını engeller).
 * @note   Sahiplik (ownership): Yalnızca kendi yüklediği modülü kapatır;
 *         kopyalanamaz, taşınabilir.
 */
class ScopedWin10Module {
public:
    explicit ScopedWin10Module(const wchar_t* moduleName) noexcept
        : m_module(moduleName != nullptr ? LoadLibraryW(moduleName) : nullptr) {}

    ~ScopedWin10Module() noexcept {
        if (m_module != nullptr) {
            FreeLibrary(m_module);
        }
    }

    ScopedWin10Module(const ScopedWin10Module&) = delete;
    ScopedWin10Module& operator=(const ScopedWin10Module&) = delete;

    HMODULE Get() const noexcept { return m_module; }

private:
    HMODULE m_module = nullptr;
};

// Dinamik çözünürlük için Win32 / NTDLL fonksiyon işaretçi türleri.
using FnSetProcessDpiAwarenessContext = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
using FnGetThreadDpiAwarenessContext = DPI_AWARENESS_CONTEXT(WINAPI*)(void);
using FnGetAwarenessFromDpiAwarenessContext = DPI_AWARENESS(WINAPI*)(DPI_AWARENESS_CONTEXT);
using FnSetProcessDPIAware = BOOL(WINAPI*)(void);
using FnSetProcessDpiAwareness = HRESULT(WINAPI*)(int);

// ntdll.dll içindeki RtlGetVersion sözleşmesi (winternl.h bağımlılığı olmadan).
using NtStatusCode = LONG;
using FnRtlGetVersion = NtStatusCode(WINAPI*)(PRTL_OSVERSIONINFOW);

constexpr int kProcessPerMonitorDpiAware = 2;

/**
 * @brief  user32.dll tutamacını önce halihazırda yüklü modüllerden arar;
 *         yoksa geçici olarak yükler ve mevcut DPI bağlamını sorgular.
 * @param  user32 Geçerli user32.dll modül tutamacı.
 * @return Süreç zaten DPI farkında (unaware değil) ise true.
 */
bool IsCurrentContextAlreadyDpiAware(HMODULE user32) noexcept {
    if (user32 == nullptr) {
        return false;
    }
    const auto fnGetCtx = reinterpret_cast<FnGetThreadDpiAwarenessContext>(
        GetProcAddress(user32, "GetThreadDpiAwarenessContext")
    );
    const auto fnFromCtx = reinterpret_cast<FnGetAwarenessFromDpiAwarenessContext>(
        GetProcAddress(user32, "GetAwarenessFromDpiAwarenessContext")
    );
    if (fnGetCtx == nullptr || fnFromCtx == nullptr) {
        return false;
    }
    const DPI_AWARENESS_CONTEXT ctx = fnGetCtx();
    const DPI_AWARENESS awareness = fnFromCtx(ctx);
    return awareness != DPI_AWARENESS_UNAWARE && awareness != DPI_AWARENESS_INVALID;
}

/**
 * @brief  PerMonitorV2 -> PerMonitor (shcore) -> SystemDPI (user32) sırasıyla
 *         güvenli DPI farkındalığı etkinleştirme akışını çalıştırır.
 * @return Başarıda veya zaten etkinse 1, desteklenmiyorsa 0.
 */
int32_t EnableDpiAwarenessImpl() noexcept {
    // user32.dll dinamik çözümlenir; eski Windows sürümlerinde import hatası oluşmaz.
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    ScopedWin10Module ownedUser32(user32 == nullptr ? L"user32.dll" : nullptr);
    if (user32 == nullptr) {
        user32 = ownedUser32.Get();
    }

    if (user32 != nullptr) {
        const auto fnSetDpiCtx = reinterpret_cast<FnSetProcessDpiAwarenessContext>(
            GetProcAddress(user32, "SetProcessDpiAwarenessContext")
        );
        if (fnSetDpiCtx != nullptr) {
            // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 (-4) Windows 10 1703+ standardıdır.
            const DPI_AWARENESS_CONTEXT pmV2 =
                reinterpret_cast<DPI_AWARENESS_CONTEXT>(static_cast<intptr_t>(-4));
            if (fnSetDpiCtx(pmV2) != FALSE) {
                return 1;
            }
            // Uygulama manifesti veya önceki çağrı DPI farkındalığını zaten kilitlemiş olabilir.
            const DWORD err = GetLastError();
            if (err == ERROR_ACCESS_DENIED && IsCurrentContextAlreadyDpiAware(user32)) {
                return 1;
            }
        }
    }

    // İkincil geri dönüş: Windows 8.1 / erken Windows 10 için shcore.dll SetProcessDpiAwareness.
    {
        ScopedWin10Module shcore(L"shcore.dll");
        if (shcore.Get() != nullptr) {
            const auto fnSetAwareness = reinterpret_cast<FnSetProcessDpiAwareness>(
                GetProcAddress(shcore.Get(), "SetProcessDpiAwareness")
            );
            if (fnSetAwareness != nullptr) {
                const HRESULT hr = fnSetAwareness(kProcessPerMonitorDpiAware);
                if (SUCCEEDED(hr) || hr == E_ACCESSDENIED) {
                    return 1;
                }
            }
        }
    }

    // Üçüncül geri dönüş: Eski sistemlerde temel sistem DPI farkındalığı.
    if (user32 != nullptr) {
        const auto fnLegacyDpi = reinterpret_cast<FnSetProcessDPIAware>(
            GetProcAddress(user32, "SetProcessDPIAware")
        );
        if (fnLegacyDpi != nullptr && fnLegacyDpi() != FALSE) {
            return 1;
        }
    }

    return 0;
}

/**
 * @brief  ntdll.dll içindeki RtlGetVersion ile manifest kısıtlamasına takılmadan
 *         gerçek Windows derleme numarasını (build number) okur.
 * @return Gerçek Windows derleme numarası (ör. 19045, 22631, 26100); hatada 0.
 */
uint32_t QueryTrueBuildNumberImpl() noexcept {
    // GetVersionExW manifest olmadan 9200 döndürebildiği için RtlGetVersion kullanılır.
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    if (ntdll != nullptr) {
        const auto fnRtlGetVersion = reinterpret_cast<FnRtlGetVersion>(
            GetProcAddress(ntdll, "RtlGetVersion")
        );
        if (fnRtlGetVersion != nullptr) {
            RTL_OSVERSIONINFOW osvi{};
            osvi.dwOSVersionInfoSize = static_cast<ULONG>(sizeof(osvi));
            if (fnRtlGetVersion(&osvi) == 0) {
                return static_cast<uint32_t>(osvi.dwBuildNumber);
            }
        }
    }
    return 0u;
}

/**
 * @brief  UTF-8 metni Windows API çağrıları için UTF-16 std::wstring'e dönüştürür.
 */
std::wstring Utf8ToWideWin10(const char* utf8) {
    if (utf8 == nullptr || utf8[0] == '\0') {
        return std::wstring();
    }
    const int needed = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, nullptr, 0);
    if (needed <= 1) {
        return std::wstring();
    }
    std::wstring out(static_cast<size_t>(needed - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8, -1, out.data(), needed);
    return out;
}

/**
 * @brief  UTF-16 geniş metni C-ABI çıkış tamponu için UTF-8 std::string'e dönüştürür.
 */
std::string WideToUtf8Win10(const wchar_t* wide) {
    if (wide == nullptr || wide[0] == L'\0') {
        return std::string();
    }
    const int needed = WideCharToMultiByte(CP_UTF8, 0, wide, -1, nullptr, 0, nullptr, nullptr);
    if (needed <= 1) {
        return std::string();
    }
    std::string out(static_cast<size_t>(needed - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide, -1, out.data(), needed, nullptr, nullptr);
    return out;
}

} // namespace

BOOST_EXTERN_C_BEGIN

BOOST_LOWWIN10_API int32_t boost_win10_enable_dpi_awareness(void) {
    try {
        return EnableDpiAwarenessImpl();
    } catch (...) {
        return 0;
    }
}

BOOST_LOWWIN10_API uint32_t boost_win10_get_build_number(void) {
    try {
        return QueryTrueBuildNumberImpl();
    } catch (...) {
        return 0u;
    }
}

BOOST_LOWWIN10_API int32_t boost_win10_get_monitor_count(void) {
    try {
        const int count = GetSystemMetrics(SM_CMONITORS);
        return (count > 0) ? static_cast<int32_t>(count) : 1;
    } catch (...) {
        return 1;
    }
}

BOOST_LOWWIN10_API int32_t boost_win10_get_battery_percent(void) {
    try {
        SYSTEM_POWER_STATUS sps{};
        if (GetSystemPowerStatus(&sps) == FALSE) {
            return -1;
        }
        // BatteryFlag 128 (0x80) sistemde pil olmadığını (masaüstü PC) gösterir.
        if ((sps.BatteryFlag & 128U) != 0U || sps.BatteryLifePercent == 255U) {
            return -1;
        }
        return static_cast<int32_t>(sps.BatteryLifePercent);
    } catch (...) {
        return -1;
    }
}

BOOST_LOWWIN10_API int32_t boost_win10_set_window_opacity(void* hwnd, uint8_t alpha) {
    try {
        if (hwnd == nullptr) {
            return -1;
        }
        HWND target = static_cast<HWND>(hwnd);
        if (IsWindow(target) == FALSE) {
            return -1;
        }
        // SetLayeredWindowAttributes yalnızca WS_EX_LAYERED stiline sahip pencerelerde çalışır.
        const LONG_PTR exStyle = GetWindowLongPtrW(target, GWL_EXSTYLE);
        if ((exStyle & WS_EX_LAYERED) == 0) {
            SetLastError(0);
            if (SetWindowLongPtrW(target, GWL_EXSTYLE, exStyle | WS_EX_LAYERED) == 0 &&
                GetLastError() != 0) {
                return -2;
            }
        }
        if (SetLayeredWindowAttributes(target, 0, alpha, LWA_ALPHA) == FALSE) {
            return -3;
        }
        return 0;
    } catch (...) {
        return -99;
    }
}

BOOST_LOWWIN10_API int32_t boost_win10_reg_read_hkcu_str(
    const char* subkey,
    const char* value_name,
    char* out_buf,
    size_t cap
) {
    try {
        if (subkey == nullptr || subkey[0] == '\0' || out_buf == nullptr || cap == 0U) {
            return -1;
        }
        out_buf[0] = '\0';
        const std::wstring wSubkey = Utf8ToWideWin10(subkey);
        const std::wstring wValName = (value_name != nullptr && value_name[0] != '\0')
                                          ? Utf8ToWideWin10(value_name)
                                          : std::wstring();
        const wchar_t* valPtr = wValName.empty() ? nullptr : wValName.c_str();

        DWORD byteLen = 0U;
        LSTATUS st = RegGetValueW(
            HKEY_CURRENT_USER,
            wSubkey.c_str(),
            valPtr,
            RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ,
            nullptr,
            nullptr,
            &byteLen
        );
        if (st != ERROR_SUCCESS || byteLen == 0U) {
            return -2;
        }

        std::vector<wchar_t> wideBuf((byteLen / sizeof(wchar_t)) + 2U, L'\0');
        DWORD readBytes = static_cast<DWORD>(wideBuf.size() * sizeof(wchar_t));
        st = RegGetValueW(
            HKEY_CURRENT_USER,
            wSubkey.c_str(),
            valPtr,
            RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ,
            nullptr,
            wideBuf.data(),
            &readBytes
        );
        if (st != ERROR_SUCCESS) {
            return -3;
        }

        const std::string utf8Val = WideToUtf8Win10(wideBuf.data());
        const size_t copyLen = (utf8Val.size() < cap - 1U) ? utf8Val.size() : (cap - 1U);
        if (copyLen > 0U) {
            std::memcpy(out_buf, utf8Val.data(), copyLen);
        }
        out_buf[copyLen] = '\0';
        return static_cast<int32_t>(copyLen);
    } catch (...) {
        return -99;
    }
}

BOOST_EXTERN_C_END
