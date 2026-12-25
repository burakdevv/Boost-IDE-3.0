/**
 * @file    boost_api.cpp
 * @module  Boost.API (BoostAPI.dll)
 * @purpose Boost ekosisteminin sürüm bilgisi, donanım yetenekleri (AVX2, çekirdek/RAM,
 *          Windows sürüm numarası), yüklü/mevcut çekirdek DLL modülleri ve BCFMLZU
 *          paketleme yeteneklerini salt-okunur JSON olarak sunan C-ABI köprüsüdür.
 *          Bağımlılıklar: boost_shells.h, boost_bcfmlzu.h (yalnızca makro), Win32 API (<windows.h>).
 */
#ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
  #define NOMINMAX
#endif

#include "boost_bcfmlzu.h"
#include "boost_shells.h"

#include <windows.h>

#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
  #include <intrin.h>
#endif

#include <array>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>

namespace {

namespace fs = std::filesystem;

/**
 * @brief Boost ekosistemindeki tekil modül meta verisini tanımlayan salt-okunur kayıt.
 */
struct ModuleDescriptor {
    const char* name;
    const wchar_t* wide_name;
    const char* category;
    bool embedded_in_monolithic;
};

/// @brief İstisna durumunda dahi geçerli JSON döndürmeyi garantileyen statik yedek metin.
constexpr const char* kFallbackEcosystemJson =
    "{\"ecosystem\":\"Boost\",\"version\":\"1.0.0\",\"abi\":\"C-ABI\",\"status\":\"fallback\"}";

/// @brief JSON metin değerlerindeki özel karakterleri RFC 8259 uyumlu kaçışlarla güvenli kılar.
std::string EscapeJsonString(std::string_view input) {
    std::string out;
    out.reserve(input.size() + 8u);
    for (char ch : input) {
        switch (ch) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (static_cast<unsigned char>(ch) < 0x20u) {
                    out += ' ';
                } else {
                    out.push_back(ch);
                }
                break;
        }
    }
    return out;
}

/// @brief Çalışan `BoostAPI.dll` (veya monolitik `bash-ide.dll`) modülünün dizinini çözümler.
bool GetCurrentModuleDirectory(fs::path& out_dir) {
    HMODULE mod = nullptr;
    const DWORD flags = GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                        GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT;
    if (!GetModuleHandleExW(flags, reinterpret_cast<LPCWSTR>(&GetCurrentModuleDirectory), &mod)) {
        return false;
    }
    std::wstring buf(32768u, L'\0');
    const DWORD len = GetModuleFileNameW(mod, buf.data(), static_cast<DWORD>(buf.size()));
    if (len == 0u || len >= buf.size()) {
        return false;
    }
    buf.resize(static_cast<size_t>(len));
    out_dir = fs::path(buf).parent_path();
    return true;
}

/// @brief İşlemci ve işletim sistemi üzerinde gerçek AVX2 desteğini CPUID + XGETBV ile doğrular.
bool ProbeCpuAvx2Support() noexcept {
#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
    int cpu_info[4]{};
    __cpuid(cpu_info, 0);
    const int max_leaf = cpu_info[0];
    if (max_leaf < 7) {
        return false;
    }

    __cpuid(cpu_info, 1);
    const bool has_osxsave = (cpu_info[2] & (1 << 27)) != 0;
    const bool has_avx = (cpu_info[2] & (1 << 28)) != 0;
    if (!has_osxsave || !has_avx) {
        return false;
    }

    // İşletim sisteminin XMM ve YMM yazmaç bağlamını kaydettiğini doğrulamak şarttır.
    const unsigned long long xcr0 = _xgetbv(0);
    if ((xcr0 & 0x6ull) != 0x6ull) {
        return false;
    }

    __cpuidex(cpu_info, 7, 0);
    return (cpu_info[1] & (1 << 5)) != 0;
#else
    return false;
#endif
}

/// @brief Gerçek Windows çekirdek derleme numarasını manifest kısıtı olmadan `RtlGetVersion` ile okur.
uint32_t ProbeWindowsBuildNumber() noexcept {
    using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOW*);
    const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    if (ntdll != nullptr) {
        const auto fn = reinterpret_cast<RtlGetVersionFn>(
            reinterpret_cast<void*>(GetProcAddress(ntdll, "RtlGetVersion"))
        );
        if (fn != nullptr) {
            OSVERSIONINFOW ver{};
            ver.dwOSVersionInfoSize = sizeof(ver);
            if (fn(&ver) == 0) {
                return static_cast<uint32_t>(ver.dwBuildNumber);
            }
        }
    }
    return 0u;
}

/// @brief Sistemdeki toplam fiziksel belleği (MB) `GlobalMemoryStatusEx` ile sorgular.
uint64_t ProbeTotalRamMb() noexcept {
    MEMORYSTATUSEX status{};
    status.dwLength = sizeof(status);
    if (GlobalMemoryStatusEx(&status)) {
        return static_cast<uint64_t>(status.ullTotalPhys / (1024ull * 1024ull));
    }
    return 0ull;
}

/// @brief Ekosistem durum JSON belgesini tek seferde üretir (salt-okunur önbellek).
std::string BuildEcosystemJson() {
    static constexpr std::array<ModuleDescriptor, 29u> kModules = {{
        {"UTF.dll", L"UTF.dll", "core", true},
        {"_mym.dll", L"_mym.dll", "core", true},
        {"_frameworkboost.dll", L"_frameworkboost.dll", "runtime", true},
        {"Compiler.dll", L"Compiler.dll", "compiler", true},
        {"bcfmlzu.dll", L"bcfmlzu.dll", "packaging", true},
        {"Boost-To-EXE.dll", L"Boost-To-EXE.dll", "targets", true},
        {"Boost-To-DLL.dll", L"Boost-To-DLL.dll", "targets", true},
        {"Boost-To-BIB.dll", L"Boost-To-BIB.dll", "targets", true},
        {"WindowsBoost.dll", L"WindowsBoost.dll", "graphics", false},
        {"LowWindows10.dll", L"LowWindows10.dll", "os", false},
        {"LowWindows11.dll", L"LowWindows11.dll", "os", false},
        {"shader.dll", L"shader.dll", "graphics", false},
        {"_d3dcompiler-gpu-cpu-boost-native32.dll", L"_d3dcompiler-gpu-cpu-boost-native32.dll", "graphics", false},
        {"64.dll", L"64.dll", "arch", false},
        {"32.dll", L"32.dll", "arch", false},
        {"86.dll", L"86.dll", "arch", false},
        {"BoostDesigner.dll", L"BoostDesigner.dll", "ide", true},
        {"CodeText.dll", L"CodeText.dll", "ide", true},
        {"TR-tr.dll", L"TR-tr.dll", "i18n", true},
        {"EN-en.dll", L"EN-en.dll", "i18n", true},
        {"GUI-IDE.dll", L"GUI-IDE.dll", "ide", false},
        {"BoostIDEWork.dll", L"BoostIDEWork.dll", "ide", false},
        {"cmp-bash.dll", L"cmp-bash.dll", "shells", true},
        {"cmp-cmd.dll", L"cmp-cmd.dll", "shells", true},
        {"cmp-ps.dll", L"cmp-ps.dll", "shells", true},
        {"cmp-nodejs.dll", L"cmp-nodejs.dll", "shells", true},
        {"BoostAPI.dll", L"BoostAPI.dll", "api", true},
        {"_app3.dll", L"_app3.dll", "api", true},
        {"bash-ide.dll", L"bash-ide.dll", "monolithic", true}
    }};

    fs::path mod_dir;
    const bool has_mod_dir = GetCurrentModuleDirectory(mod_dir);
    std::error_code ec;

    const unsigned int logical_threads = std::thread::hardware_concurrency();
    const unsigned int safe_jobs = (logical_threads > 2u)
                                       ? ((logical_threads - 2u > 8u) ? 8u : (logical_threads - 2u))
                                       : 1u;
    const bool avx2_ok = ProbeCpuAvx2Support();
    const uint32_t win_build = ProbeWindowsBuildNumber();
    const uint64_t total_ram_mb = ProbeTotalRamMb();

#if defined(BOOST_STATIC)
    constexpr const char* kLinkageMode = "monolithic-static";
    constexpr bool kIsStaticBuild = true;
#else
    constexpr const char* kLinkageMode = "modular-dll";
    constexpr bool kIsStaticBuild = false;
#endif

#if defined(_DEBUG)
    constexpr const char* kBuildConfig = "Debug";
#else
    constexpr const char* kBuildConfig = "Release";
#endif

#if defined(_M_X64) || defined(__x86_64__)
    constexpr const char* kArchName = "x64";
#else
    constexpr const char* kArchName = "x86";
#endif

    std::ostringstream js;
    js << "{\n";
    js << "  \"ecosystem\": \"Boost\",\n";
    js << "  \"version\": \"1.0.0\",\n";
    js << "  \"standard\": \"C++20\",\n";
    js << "  \"abi\": \"C-ABI\",\n";
    js << "  \"linkage_mode\": \"" << kLinkageMode << "\",\n";
    js << "  \"build_config\": \"" << kBuildConfig << "\",\n";
    js << "  \"hardware\": {\n";
    js << "    \"os\": \"" << (win_build >= 22000u ? "Windows 11" : "Windows 10") << "\",\n";
    js << "    \"os_build\": " << win_build << ",\n";
    js << "    \"arch\": \"" << kArchName << "\",\n";
    js << "    \"logical_threads\": " << logical_threads << ",\n";
    js << "    \"recommended_compile_jobs\": " << safe_jobs << ",\n";
    js << "    \"avx2_supported\": " << (avx2_ok ? "true" : "false") << ",\n";
    js << "    \"cuda_required\": false,\n";
    js << "    \"total_ram_mb\": " << total_ram_mb << "\n";
    js << "  },\n";
    js << "  \"languages\": [\".bst\", \".bsd\", \".bsa\", \".bscx\"],\n";
    js << "  \"targets\": [\".exe\", \".dll\", \".bib\", \"cpp20\", \"ir\"],\n";
    js << "  \"bcfmlzu\": {\n";
    js << "    \"magic\": \"" << EscapeJsonString(BOOST_BCFMLZU_MAGIC) << "\",\n";
    js << "    \"artifacts\": [\"_bin_\", \"_hash_\", \"w11\"],\n";
    js << "    \"zero_unit_encoding\": \"MSB-first ASCII 0/1\",\n";
    js << "    \"machine_code_targets\": [\"x64\", \"x86\", \"w11\"],\n";
    js << "    \"integrity\": [\"CRC-64/ECMA-182\", \"SHA-256\"],\n";
    js << "    \"inspect_supported\": true\n";
    js << "  },\n";
    js << "  \"core_modules\": [\n";

    for (size_t i = 0u; i < kModules.size(); ++i) {
        const ModuleDescriptor& m = kModules[i];
        const bool present_on_disk = has_mod_dir && fs::exists(mod_dir / m.wide_name, ec);
        const bool loaded_in_proc = (GetModuleHandleW(m.wide_name) != nullptr) ||
                                    (kIsStaticBuild && m.embedded_in_monolithic);
        js << "    {"
           << "\"name\": \"" << EscapeJsonString(m.name) << "\", "
           << "\"category\": \"" << EscapeJsonString(m.category) << "\", "
           << "\"present\": " << ((present_on_disk || (kIsStaticBuild && m.embedded_in_monolithic)) ? "true" : "false") << ", "
           << "\"loaded\": " << (loaded_in_proc ? "true" : "false")
           << "}" << ((i + 1u < kModules.size()) ? ",\n" : "\n");
    }

    js << "  ]\n";
    js << "}";
    return js.str();
}

} // namespace

BOOST_EXTERN_C_BEGIN

const char* boost_api_get_ecosystem_json(void) {
    try {
        // std::call_once ile tek seferlik üretim, dönen const char* adresini süreç boyunca kararlı kılar.
        static std::once_flag init_flag;
        static std::string cached_json;
        std::call_once(init_flag, []() {
            cached_json = BuildEcosystemJson();
        });
        return cached_json.empty() ? kFallbackEcosystemJson : cached_json.c_str();
    } catch (...) {
        return kFallbackEcosystemJson;
    }
}

BOOST_EXTERN_C_END
