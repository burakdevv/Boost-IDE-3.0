/**
 * @file    low_win11.cpp
 * @module  Boost.LowLevel.Win11 (LowWindows11.dll)
 * @purpose Windows 11 DWM pencere çerçevesi özniteliklerini (koyu başlık çubuğu,
 *          yuvarlatılmış köşeler ve Mica/Acrylic sistem arka planı) dinamik
 *          dwmapi.dll yüklemesiyle uygular; Windows 10'da çökmeden zarif geri
 *          dönüş (graceful fallback) sunar.
 *          Bağımlılıklar: <windows.h>, boost_graphics.h.
 */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shlobj.h>

#include "boost_graphics.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <sstream>
#include <string>

#if defined(_MSC_VER)
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "shell32.lib")
#endif

namespace {

/**
 * @brief  Dinamik yüklenen dwmapi.dll modülünü RAII ile deterministik kapatan sarmalayıcı.
 * @note   Sahiplik (ownership): Modül tutamacının tekil sahibidir; kopyalanamaz.
 */
class ScopedWin11Library {
public:
    explicit ScopedWin11Library(const wchar_t* libraryName) noexcept
        : m_module(LoadLibraryW(libraryName)) {}

    ~ScopedWin11Library() noexcept {
        if (m_module != nullptr) {
            FreeLibrary(m_module);
        }
    }

    ScopedWin11Library(const ScopedWin11Library&) = delete;
    ScopedWin11Library& operator=(const ScopedWin11Library&) = delete;

    HMODULE Get() const noexcept { return m_module; }

private:
    HMODULE m_module = nullptr;
};

using NtStatusCode = LONG;
using FnRtlGetVersion = NtStatusCode(WINAPI*)(PRTL_OSVERSIONINFOW);
using FnDwmSetWindowAttribute = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);

// Resmi belgelenmiş Windows 10/11 DWM pencere öznitelik sabitleri.
constexpr DWORD kDwmwaUseImmersiveDarkModeLegacy = 19u;
constexpr DWORD kDwmwaUseImmersiveDarkMode = 20u;
constexpr DWORD kDwmwaWindowCornerPreference = 33u;
constexpr DWORD kDwmwaSystemBackdropType = 38u;

// DWM_WINDOW_CORNER_PREFERENCE değerleri (Windows 11 build >= 22000).
constexpr uint32_t kDwmwcpDoNotRound = 1u;
constexpr uint32_t kDwmwcpRound = 2u;

// DWM_SYSTEMBACKDROP_TYPE değerleri (Windows 11 22H2 build >= 22621).
constexpr uint32_t kDwmsbtNone = 1u;
constexpr uint32_t kDwmsbtMainWindowMica = 2u;
constexpr uint32_t kDwmsbtTransientAcrylic = 3u;
constexpr uint32_t kDwmsbtTabbedMicaAlt = 4u;

constexpr uint32_t kWin11MinBuild = 22000u;
constexpr uint32_t kWin11BackdropMinBuild = 22621u;

/**
 * @brief  ntdll.dll içindeki RtlGetVersion aracılığıyla gerçek OS ana sürüm ve
 *         derleme numarasını (major, build) okur.
 * @param  outMajor Ana sürüm numarası (ör. 10).
 * @param  outBuild Derleme numarası (ör. 19045, 22631, 26100).
 * @return Sorgu başarılıysa true, aksi hâlde false.
 */
bool QueryTrueWindowsVersion(uint32_t& outMajor, uint32_t& outBuild) noexcept {
    outMajor = 0u;
    outBuild = 0u;
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    if (ntdll == nullptr) {
        return false;
    }
    const auto fnRtlGetVersion = reinterpret_cast<FnRtlGetVersion>(
        GetProcAddress(ntdll, "RtlGetVersion")
    );
    if (fnRtlGetVersion == nullptr) {
        return false;
    }
    RTL_OSVERSIONINFOW osvi{};
    osvi.dwOSVersionInfoSize = static_cast<ULONG>(sizeof(osvi));
    if (fnRtlGetVersion(&osvi) != 0) {
        return false;
    }
    outMajor = static_cast<uint32_t>(osvi.dwMajorVersion);
    outBuild = static_cast<uint32_t>(osvi.dwBuildNumber);
    return true;
}

/**
 * @brief  Aktif sistemin Windows 11 (major > 10 veya major == 10 && build >= 22000)
 *         olup olmadığını sınar.
 */
bool IsWindows11System(uint32_t major, uint32_t build) noexcept {
    return (major > 10u) || (major == 10u && build >= kWin11MinBuild);
}

/**
 * @brief  Windows 11 DWM pencere çerçevesi özniteliklerini uygular; Windows 10
 *         üzerinde yalnızca desteklenen koyu başlık çubuğunu uygulayıp çökmeden
 *         zarif geri dönüş yapar.
 */
int32_t ApplyWindowChromeImpl(
    void* hwnd,
    int32_t darkMode,
    int32_t roundedCorners,
    int32_t micaBackdrop
) noexcept {
    if (hwnd == nullptr) {
        return -1;
    }
    HWND target = static_cast<HWND>(hwnd);
    if (IsWindow(target) == FALSE) {
        return -1;
    }

    // dwmapi.dll çalışma zamanında yüklenir; eksik veya eski OS'ta süreç çökmez.
    ScopedWin11Library dwmapi(L"dwmapi.dll");
    if (dwmapi.Get() == nullptr) {
        return -2;
    }
    const auto fnSetAttr = reinterpret_cast<FnDwmSetWindowAttribute>(
        GetProcAddress(dwmapi.Get(), "DwmSetWindowAttribute")
    );
    if (fnSetAttr == nullptr) {
        return -2;
    }

    uint32_t major = 0u;
    uint32_t build = 0u;
    const bool hasVersion = QueryTrueWindowsVersion(major, build);
    const bool isWin11 = hasVersion && IsWindows11System(major, build);

    // 1. Koyu başlık çubuğu (Windows 10 20H1+ ve Windows 11 üzerinde çalışır).
    const BOOL darkFlag = (darkMode != 0) ? TRUE : FALSE;
    HRESULT hrDark = fnSetAttr(
        target,
        kDwmwaUseImmersiveDarkMode,
        &darkFlag,
        static_cast<DWORD>(sizeof(darkFlag))
    );
    if (FAILED(hrDark)) {
        // Erken Windows 10 (1903/1909) sürümlerinde öznitelik kimliği 19 idi.
        hrDark = fnSetAttr(
            target,
            kDwmwaUseImmersiveDarkModeLegacy,
            &darkFlag,
            static_cast<DWORD>(sizeof(darkFlag))
        );
    }

    // Windows 10'da yuvarlatılmış köşe (33) ve sistem arka planı (38) desteklenmez;
    // çökmeden zarif biçimde çıkılır.
    if (!isWin11) {
        if (roundedCorners != 0 || micaBackdrop != 0) {
            return -3;
        }
        return SUCCEEDED(hrDark) ? 0 : -3;
    }

    // 2. Windows 11 yuvarlatılmış pencere köşeleri (DWMWA_WINDOW_CORNER_PREFERENCE = 33).
    const uint32_t cornerPref = (roundedCorners != 0) ? kDwmwcpRound : kDwmwcpDoNotRound;
    const HRESULT hrCorner = fnSetAttr(
        target,
        kDwmwaWindowCornerPreference,
        &cornerPref,
        static_cast<DWORD>(sizeof(cornerPref))
    );
    (void)hrCorner;

    // 3. Windows 11 22H2+ (build >= 22621) Mica / Acrylic sistem arka planı (38).
    if (major > 10u || build >= kWin11BackdropMinBuild) {
        uint32_t backdropType = kDwmsbtNone;
        if (micaBackdrop == 1) {
            backdropType = kDwmsbtMainWindowMica;
        } else if (micaBackdrop == 2) {
            backdropType = kDwmsbtTransientAcrylic;
        } else if (micaBackdrop == 3) {
            backdropType = kDwmsbtTabbedMicaAlt;
        } else if (micaBackdrop != 0) {
            backdropType = kDwmsbtMainWindowMica;
        }
        const HRESULT hrBackdrop = fnSetAttr(
            target,
            kDwmwaSystemBackdropType,
            &backdropType,
            static_cast<DWORD>(sizeof(backdropType))
        );
        (void)hrBackdrop;
    }

    return 0;
}

/**
 * @brief  Win32 HKEY tutamacını RAII ile deterministik kapatan sarmalayıcı.
 */
class ScopedRegKey {
public:
    ScopedRegKey() noexcept = default;
    ~ScopedRegKey() noexcept {
        if (m_key != nullptr) {
            RegCloseKey(m_key);
        }
    }
    ScopedRegKey(const ScopedRegKey&) = delete;
    ScopedRegKey& operator=(const ScopedRegKey&) = delete;

    HKEY* Put() noexcept { return &m_key; }
    HKEY Get() const noexcept { return m_key; }

private:
    HKEY m_key = nullptr;
};

std::wstring Utf8ToWideWin11(const char* utf8) {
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

void WriteSafeLogWin11(char* outLog, size_t cap, const std::string& text) noexcept {
    if (outLog == nullptr || cap == 0U) {
        return;
    }
    const size_t n = std::min(text.size(), cap - 1U);
    if (n > 0U) {
        std::memcpy(outLog, text.data(), n);
    }
    outLog[n] = '\0';
}

bool RegSetStringValueHkcu(
    const std::wstring& subkey,
    const wchar_t* valueName,
    const std::wstring& value
) noexcept {
    ScopedRegKey key;
    const LSTATUS stCreate = RegCreateKeyExW(
        HKEY_CURRENT_USER,
        subkey.c_str(),
        0,
        nullptr,
        REG_OPTION_NON_VOLATILE,
        KEY_SET_VALUE,
        nullptr,
        key.Put(),
        nullptr
    );
    if (stCreate != ERROR_SUCCESS) {
        return false;
    }
    const DWORD byteSize = static_cast<DWORD>((value.size() + 1U) * sizeof(wchar_t));
    const LSTATUS stSet = RegSetValueExW(
        key.Get(),
        valueName,
        0,
        REG_SZ,
        reinterpret_cast<const BYTE*>(value.c_str()),
        byteSize
    );
    return stSet == ERROR_SUCCESS;
}

bool RegSetBinaryValueHkcu(
    const std::wstring& subkey,
    const wchar_t* valueName,
    const std::string& rawBytes
) noexcept {
    ScopedRegKey key;
    const LSTATUS stCreate = RegCreateKeyExW(
        HKEY_CURRENT_USER,
        subkey.c_str(),
        0,
        nullptr,
        REG_OPTION_NON_VOLATILE,
        KEY_SET_VALUE,
        nullptr,
        key.Put(),
        nullptr
    );
    if (stCreate != ERROR_SUCCESS) {
        return false;
    }
    const LSTATUS stSet = RegSetValueExW(
        key.Get(),
        valueName,
        0,
        REG_BINARY,
        reinterpret_cast<const BYTE*>(rawBytes.data()),
        static_cast<DWORD>(rawBytes.size())
    );
    return stSet == ERROR_SUCCESS;
}

struct BoostShellExtSpec {
    const wchar_t* ext;
    const wchar_t* progId;
    const wchar_t* friendlyName;
    const wchar_t* exeName;
    const char* shellNewTemplate; // nullptr ise ShellNew kaydı oluşturulmaz (.bib)
};

int32_t RegisterBoostShellExtensionsImpl(
    const char* distBinDir,
    const char* iconPath,
    char* outLog,
    size_t logCap
) {
    if (distBinDir == nullptr || distBinDir[0] == '\0') {
        WriteSafeLogWin11(outLog, logCap, "HATA: dist_bin_dir bos olamaz.");
        return -1;
    }

    std::wstring wBinDir = Utf8ToWideWin11(distBinDir);
    while (!wBinDir.empty() && (wBinDir.back() == L'\\' || wBinDir.back() == L'/')) {
        wBinDir.pop_back();
    }

    std::wstring wIconValue;
    if (iconPath != nullptr && iconPath[0] != '\0') {
        wIconValue = Utf8ToWideWin11(iconPath) + L",0";
    } else {
        wIconValue = wBinDir + L"\\BoostIDE.exe,0";
    }

    // 5 Boost uzantısı: yönetici izni (UAC) gerekmeden HKCU\Software\Classes altında kaydedilir.
    static constexpr BoostShellExtSpec kSpecs[5] = {
        {
            L".bst",
            L"Boost.ScriptFile",
            L"Boost Kaynak Dosyas\x0131",
            L"BoostIDE.exe",
            "// Boost Kaynak Dosyasi (.bst)\nfunc main() {\n    print(\"Merhaba Boost!\")\n}\n"
        },
        {
            L".bsd",
            L"Boost.DesignFile",
            L"Boost Aray\x00FCz Tasar\x0131m Dosyas\x0131",
            L"BoostIDE.exe",
            "screen MainWindow {\n    title: \"Boost Uygulamasi\"\n    width: 960\n    height: 600\n    theme: \"dark\"\n}\n"
        },
        {
            L".bsa",
            L"Boost.AssemblyFile",
            L"Boost D\x00FC\x015F\x00FCk Seviye Grafik Dosyas\x0131",
            L"BoostIDE.exe",
            "; Boost Dusuk Seviye Grafik / Assembly Dosyasi (.bsa)\nsection .shader\n"
        },
        {
            L".bscx",
            L"Boost.ManifestFile",
            L"Boost Proje Manifest Dosyas\x0131",
            L"BoostIDE.exe",
            "[project]\nname=BoostApp\nversion=5.0.0\nentry=main.bst\ntarget=x64\n"
        },
        {
            L".bib",
            L"Boost.BinaryUnit",
            L"Boost \x0130kili Makine Dili Paketi (BOOSTBIB2)",
            L"bwh.exe",
            nullptr
        }
    };

    const std::wstring classesRoot = L"Software\\Classes\\";
    std::ostringstream logStream;
    int32_t okCount = 0;

    for (const auto& spec : kSpecs) {
        const std::wstring extKey = classesRoot + spec.ext;
        const std::wstring progKey = classesRoot + spec.progId;
        const std::wstring iconKey = progKey + L"\\DefaultIcon";
        const std::wstring cmdKey = progKey + L"\\shell\\open\\command";
        const std::wstring openCmd = L"\"" + wBinDir + L"\\" + spec.exeName + L"\" \"%1\"";

        bool ok = true;
        ok = ok && RegSetStringValueHkcu(extKey, nullptr, spec.progId);
        ok = ok && RegSetStringValueHkcu(progKey, nullptr, spec.friendlyName);
        ok = ok && RegSetStringValueHkcu(iconKey, nullptr, wIconValue);
        ok = ok && RegSetStringValueHkcu(cmdKey, nullptr, openCmd);

        if (ok && spec.shellNewTemplate != nullptr) {
            const std::wstring shellNewKey = extKey + L"\\ShellNew";
            ok = ok && RegSetBinaryValueHkcu(shellNewKey, L"Data", std::string(spec.shellNewTemplate));
        }

        std::string extAscii;
        for (const wchar_t* p = spec.ext; *p != L'\0'; ++p) {
            extAscii.push_back(static_cast<char>(*p & 0x7FU));
        }
        logStream << extAscii << " -> " << (ok ? "OK" : "FAIL") << "\n";
        if (ok) {
            ++okCount;
        }
    }

    // Windows Gezgini (Win+E) ikon ve "Yeni" bağlam menüsü önbelleğini anında yeniler.
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    logStream << "SHChangeNotify(SHCNE_ASSOCCHANGED) gonderildi. Basarili: " << okCount << "/5";
    WriteSafeLogWin11(outLog, logCap, logStream.str());

    return (okCount == 5) ? 0 : -2;
}

} // namespace

BOOST_EXTERN_C_BEGIN

BOOST_LOWWIN11_API int32_t boost_win11_apply_window_chrome(
    void* hwnd,
    int32_t dark_mode,
    int32_t rounded_corners,
    int32_t mica_backdrop
) {
    try {
        return ApplyWindowChromeImpl(hwnd, dark_mode, rounded_corners, mica_backdrop);
    } catch (...) {
        return -99;
    }
}

BOOST_LOWWIN11_API int32_t boost_win11_is_supported(void) {
    try {
        uint32_t major = 0u;
        uint32_t build = 0u;
        if (!QueryTrueWindowsVersion(major, build)) {
            return 0;
        }
        return IsWindows11System(major, build) ? 1 : 0;
    } catch (...) {
        return 0;
    }
}

BOOST_LOWWIN11_API int32_t boost_win11_register_boost_shell_extensions(
    const char* dist_bin_dir,
    const char* icon_path,
    char* out_log,
    size_t log_cap
) {
    try {
        return RegisterBoostShellExtensionsImpl(dist_bin_dir, icon_path, out_log, log_cap);
    } catch (...) {
        WriteSafeLogWin11(out_log, log_cap, "HATA: Kabuk uzantisi kayit istisnasi.");
        return -99;
    }
}

BOOST_EXTERN_C_END
