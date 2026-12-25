/**
 * @file    bcs_core.cpp
 * @module  Boost.CoreSDK.Core
 * @purpose DLL giriş noktası, sürüm bilgisi, System32 D3D12/D3D12Core/D3DCompiler_47
 *          dinamik yükleme doğrulaması, DXGI adaptör sorgusu, CNG akışlı SHA-256 ve
 *          CreateProcessW çıktı yakalama yardımcısını uygular.
 */
#include "bcs_internal.hpp"
#include "bcs_api.h"

#include <bcrypt.h>
#include <dxgi1_4.h>
#include <wrl/client.h>

#include <array>
#include <cstddef>
#include <cstdio>
#include <vector>

using Microsoft::WRL::ComPtr;

// Sıfır ölü dolgu baytı (zero dead padding bytes) sözleşmesi derleme zamanında kanıtlanır.
static_assert(sizeof(BcsD3D12StackInfo) == 136u, "BcsD3D12StackInfo beklenmeyen dolgu iceriyor");
static_assert(sizeof(BcsAdapterInfo) == 176u, "BcsAdapterInfo beklenmeyen dolgu iceriyor");
static_assert(sizeof(BcsD3D12SmokeResult) == 168u, "BcsD3D12SmokeResult beklenmeyen dolgu iceriyor");
static_assert(sizeof(BcsImageInfo) == 40u, "BcsImageInfo beklenmeyen dolgu iceriyor");
static_assert(sizeof(BcsAudioInfo) == 48u, "BcsAudioInfo beklenmeyen dolgu iceriyor");
static_assert(sizeof(BcsVideoInfo) == 80u, "BcsVideoInfo beklenmeyen dolgu iceriyor");
static_assert(sizeof(BcsMeshInfo) == 80u, "BcsMeshInfo beklenmeyen dolgu iceriyor");
static_assert(sizeof(BcsShaderBlob) == 80u, "BcsShaderBlob beklenmeyen dolgu iceriyor");
static_assert(sizeof(BcsVertexPNU) == 32u, "BcsVertexPNU beklenmeyen dolgu iceriyor");
static_assert(sizeof(BcsPrimitiveMesh) == 56u, "BcsPrimitiveMesh beklenmeyen dolgu iceriyor");
static_assert(sizeof(BcsBibInfo) == 112u, "BcsBibInfo beklenmeyen dolgu iceriyor");
static_assert(sizeof(BcsSyntaxToken) == 16u, "BcsSyntaxToken beklenmeyen dolgu iceriyor");
static_assert(sizeof(BcsApiCatalogEntry) == 48u, "BcsApiCatalogEntry beklenmeyen dolgu iceriyor");

namespace {

constexpr const char* kSdkVersionString = "4.0.0";

/** @brief Windows CNG algoritma tutamacı için deterministik RAII sarmalayıcısı. */
struct AlgProviderGuard {
    BCRYPT_ALG_HANDLE handle = nullptr;
    ~AlgProviderGuard() noexcept {
        if (handle != nullptr) {
            ::BCryptCloseAlgorithmProvider(handle, 0);
        }
    }
};

/** @brief Windows CNG karma (hash) tutamacı için deterministik RAII sarmalayıcısı. */
struct HashHandleGuard {
    BCRYPT_HASH_HANDLE handle = nullptr;
    ~HashHandleGuard() noexcept {
        if (handle != nullptr) {
            ::BCryptDestroyHash(handle);
        }
    }
};

/** @brief System32 altındaki DLL'in sürüm kaynağını (VS_FIXEDFILEINFO) okur. */
void QueryFileVersionString(const std::wstring& fullPath, char* outBuf, size_t outCap) noexcept {
    if (outBuf == nullptr || outCap == 0u) {
        return;
    }
    outBuf[0] = '\0';
    DWORD dummy = 0u;
    const DWORD infoSize = ::GetFileVersionInfoSizeW(fullPath.c_str(), &dummy);
    if (infoSize == 0u) {
        bcs::internal::CopyStringBounded(outBuf, outCap, "unknown");
        return;
    }
    std::vector<uint8_t> buffer(infoSize);
    if (!::GetFileVersionInfoW(fullPath.c_str(), 0u, infoSize, buffer.data())) {
        bcs::internal::CopyStringBounded(outBuf, outCap, "unknown");
        return;
    }
    VS_FIXEDFILEINFO* fixed = nullptr;
    UINT fixedLen = 0u;
    if (!::VerQueryValueW(buffer.data(), L"\\", reinterpret_cast<LPVOID*>(&fixed), &fixedLen) ||
        fixed == nullptr || fixedLen < sizeof(VS_FIXEDFILEINFO)) {
        bcs::internal::CopyStringBounded(outBuf, outCap, "unknown");
        return;
    }
    char formatted[32]{};
    std::snprintf(
        formatted, sizeof(formatted), "%u.%u.%u.%u",
        static_cast<unsigned>(HIWORD(fixed->dwFileVersionMS)),
        static_cast<unsigned>(LOWORD(fixed->dwFileVersionMS)),
        static_cast<unsigned>(HIWORD(fixed->dwFileVersionLS)),
        static_cast<unsigned>(LOWORD(fixed->dwFileVersionLS))
    );
    bcs::internal::CopyStringBounded(outBuf, outCap, formatted);
}

/** @brief Tek bir System32 DLL dosyasını yükleyip boyut + sürüm bilgisini doldurur. */
void ProbeSystemDll(
    const wchar_t* dllFileName,
    uint64_t&      outSize,
    int32_t&       outLoaded,
    char*          outVersion,
    size_t         versionCap
) noexcept {
    outSize = 0u;
    outLoaded = 0;
    const std::wstring fullPath = std::wstring(L"C:\\Windows\\System32\\") + dllFileName;
    const std::string utf8Path = bcs::internal::WideToUtf8(fullPath);
    bcs::internal::QueryFileSizeUtf8(utf8Path, outSize);
    QueryFileVersionString(fullPath, outVersion, versionCap);

    // Tam yol ile dinamik yükleme (DLL hijacking riskini ortadan kaldırır).
    bcs::internal::UniqueModule mod(::LoadLibraryExW(fullPath.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH));
    if (mod) {
        outLoaded = 1;
    }
}

/** @brief Bayt dizisini küçük harfli hexadecimal UTF-8 dizgisine dönüştürür. */
void BytesToHexLower(const uint8_t* bytes, size_t len, char* outHex) noexcept {
    constexpr char kHex[] = "0123456789abcdef";
    for (size_t i = 0u; i < len; ++i) {
        outHex[i * 2u]      = kHex[(bytes[i] >> 4u) & 0x0Fu];
        outHex[i * 2u + 1u] = kHex[bytes[i] & 0x0Fu];
    }
    outHex[len * 2u] = '\0';
}

} // namespace

namespace bcs::internal {

int32_t RunProcessCapture(
    const std::wstring& application,
    const std::wstring& commandLine,
    std::string&        outCombinedLog,
    uint32_t&           outExitCode,
    DWORD               timeoutMs
) {
    outCombinedLog.clear();
    outExitCode = 1u;

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE rawRead = nullptr;
    HANDLE rawWrite = nullptr;
    if (!::CreatePipe(&rawRead, &rawWrite, &sa, 0u)) {
        return BCS_ERR_PROCESS_FAILED;
    }
    UniqueHandle readPipe(rawRead);
    UniqueHandle writePipe(rawWrite);

    // Okuma ucunun alt sürece devredilmesini engelleyerek EOF algılamasının kilitlenmesini önler.
    ::SetHandleInformation(readPipe.Get(), HANDLE_FLAG_INHERIT, 0u);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdInput = nullptr;
    si.hStdOutput = writePipe.Get();
    si.hStdError = writePipe.Get();

    PROCESS_INFORMATION pi{};
    std::wstring mutableCmd = commandLine;
    const LPCWSTR appPtr = application.empty() ? nullptr : application.c_str();

    const BOOL created = ::CreateProcessW(
        appPtr,
        mutableCmd.empty() ? nullptr : mutableCmd.data(),
        nullptr,
        nullptr,
        TRUE,
        CREATE_NO_WINDOW,
        nullptr,
        nullptr,
        &si,
        &pi
    );

    // Ebeveyn süreçteki yazma ucu hemen kapatılmalıdır; aksi hâlde ReadFile sonsuza dek bekler.
    writePipe.Reset();

    if (!created) {
        return BCS_ERR_PROCESS_FAILED;
    }

    UniqueHandle procHandle(pi.hProcess);
    UniqueHandle threadHandle(pi.hThread);

    std::array<char, 4096> chunk{};
    const ULONGLONG startTick = ::GetTickCount64();

    // Boru tamponunun dolup alt süreci kilitlememesi için çıktı süreç çalışırken akışlı okunur.
    while (true) {
        DWORD available = 0u;
        const BOOL peekOk = ::PeekNamedPipe(readPipe.Get(), nullptr, 0u, nullptr, &available, nullptr);
        if (peekOk && available > 0u) {
            DWORD bytesRead = 0u;
            const DWORD toRead = available < static_cast<DWORD>(chunk.size()) ? available : static_cast<DWORD>(chunk.size());
            if (::ReadFile(readPipe.Get(), chunk.data(), toRead, &bytesRead, nullptr) && bytesRead > 0u) {
                // Bellek taşmasını önlemek için günlük boyutu 4 MB tavanında tutulur.
                if (outCombinedLog.size() < 4u * 1024u * 1024u) {
                    outCombinedLog.append(chunk.data(), bytesRead);
                }
            }
            continue;
        }

        const DWORD waitResult = ::WaitForSingleObject(procHandle.Get(), 25u);
        if (waitResult == WAIT_OBJECT_0) {
            // Süreç tamamlandıktan sonra boruda kalan son baytlar eksiksiz boşaltılır.
            while (true) {
                DWORD bytesRead = 0u;
                if (!::ReadFile(readPipe.Get(), chunk.data(), static_cast<DWORD>(chunk.size()), &bytesRead, nullptr) ||
                    bytesRead == 0u) {
                    break;
                }
                if (outCombinedLog.size() < 4u * 1024u * 1024u) {
                    outCombinedLog.append(chunk.data(), bytesRead);
                }
            }
            break;
        }

        if (::GetTickCount64() - startTick > timeoutMs) {
            ::TerminateProcess(procHandle.Get(), 124u);
            ::WaitForSingleObject(procHandle.Get(), 2000u);
            outExitCode = 124u;
            outCombinedLog.append("\n[bcs] surec zaman asimina ugradi.");
            return BCS_ERR_PROCESS_FAILED;
        }
    }

    DWORD exitCode = 1u;
    if (::GetExitCodeProcess(procHandle.Get(), &exitCode)) {
        outExitCode = exitCode;
    }
    return BCS_OK;
}

} // namespace bcs::internal

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID /*reserved*/) {
    if (reason == DLL_PROCESS_ATTACH) {
        // İş parçacığı attach/detach bildirimlerini kapatarak başlatma maliyetini düşürür.
        ::DisableThreadLibraryCalls(module);
    }
    return TRUE;
}

extern "C" {

BCS_API const char* BCS_CALL bcs_version(void) {
    return kSdkVersionString;
}

BCS_API int32_t BCS_CALL bcs_verify_d3d12_stack(BcsD3D12StackInfo* out_info) {
    if (out_info == nullptr) {
        return BCS_ERR_INVALID_ARG;
    }
    std::memset(out_info, 0, sizeof(*out_info));

    ProbeSystemDll(
        L"D3D12.dll",
        out_info->d3d12_dll_size,
        out_info->d3d12_dll_loaded,
        out_info->d3d12_version,
        sizeof(out_info->d3d12_version)
    );
    ProbeSystemDll(
        L"D3D12Core.dll",
        out_info->d3d12_core_dll_size,
        out_info->d3d12_core_dll_loaded,
        out_info->d3d12_core_version,
        sizeof(out_info->d3d12_core_version)
    );
    ProbeSystemDll(
        L"D3DCompiler_47.dll",
        out_info->d3dcompiler_47_dll_size,
        out_info->d3dcompiler_47_dll_loaded,
        out_info->d3dcompiler_47_version,
        sizeof(out_info->d3dcompiler_47_version)
    );

    out_info->all_present = (
        out_info->d3d12_dll_loaded &&
        out_info->d3d12_core_dll_loaded &&
        out_info->d3dcompiler_47_dll_loaded
    ) ? 1 : 0;

    return out_info->all_present ? BCS_OK : BCS_ERR_DLL_LOAD_FAILED;
}

BCS_API int32_t BCS_CALL bcs_adapter_info(BcsAdapterInfo* out_info) {
    if (out_info == nullptr) {
        return BCS_ERR_INVALID_ARG;
    }
    std::memset(out_info, 0, sizeof(*out_info));

    ComPtr<IDXGIFactory4> factory;
    if (FAILED(::CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) {
        return BCS_ERR_DEVICE_FAILED;
    }

    ComPtr<IDXGIAdapter1> bestHw;
    DXGI_ADAPTER_DESC1 bestDesc{};
    uint64_t bestVram = 0u;
    bool foundHw = false;

    for (UINT idx = 0u;; ++idx) {
        ComPtr<IDXGIAdapter1> candidate;
        if (factory->EnumAdapters1(idx, &candidate) == DXGI_ERROR_NOT_FOUND) {
            break;
        }
        DXGI_ADAPTER_DESC1 desc{};
        if (FAILED(candidate->GetDesc1(&desc))) {
            continue;
        }
        if ((desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0u) {
            continue;
        }
        // En yüksek adanmış VRAM'e sahip donanım GPU (RX 580 8 GB gibi) birincil seçilir.
        if (!foundHw || static_cast<uint64_t>(desc.DedicatedVideoMemory) > bestVram) {
            bestHw = candidate;
            bestDesc = desc;
            bestVram = static_cast<uint64_t>(desc.DedicatedVideoMemory);
            foundHw = true;
        }
    }

    if (!foundHw) {
        ComPtr<IDXGIAdapter> warp;
        if (FAILED(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp)))) {
            return BCS_ERR_DEVICE_FAILED;
        }
        DXGI_ADAPTER_DESC warpDesc{};
        if (FAILED(warp->GetDesc(&warpDesc))) {
            return BCS_ERR_DEVICE_FAILED;
        }
        out_info->dedicated_video_memory  = static_cast<uint64_t>(warpDesc.DedicatedVideoMemory);
        out_info->dedicated_system_memory = static_cast<uint64_t>(warpDesc.DedicatedSystemMemory);
        out_info->shared_system_memory    = static_cast<uint64_t>(warpDesc.SharedSystemMemory);
        out_info->vendor_id               = warpDesc.VendorId;
        out_info->device_id               = warpDesc.DeviceId;
        out_info->subsys_id               = warpDesc.SubSysId;
        out_info->revision                = warpDesc.Revision;
        out_info->is_software             = 1u;
        out_info->supports_cuda           = 0u;
        const std::string nameUtf8 = bcs::internal::WideToUtf8(warpDesc.Description);
        bcs::internal::CopyStringBounded(out_info->description, sizeof(out_info->description), nameUtf8);
        return BCS_OK;
    }

    out_info->dedicated_video_memory  = static_cast<uint64_t>(bestDesc.DedicatedVideoMemory);
    out_info->dedicated_system_memory = static_cast<uint64_t>(bestDesc.DedicatedSystemMemory);
    out_info->shared_system_memory    = static_cast<uint64_t>(bestDesc.SharedSystemMemory);
    out_info->vendor_id               = bestDesc.VendorId;
    out_info->device_id               = bestDesc.DeviceId;
    out_info->subsys_id               = bestDesc.SubSysId;
    out_info->revision                = bestDesc.Revision;
    out_info->is_software             = 0u;
    // Bu SDK tamamen DirectX 12 tabanlıdır; AMD RX 580 hedefinde CUDA bağımlılığı yoktur.
    out_info->supports_cuda           = 0u;
    const std::string nameUtf8 = bcs::internal::WideToUtf8(bestDesc.Description);
    bcs::internal::CopyStringBounded(out_info->description, sizeof(out_info->description), nameUtf8);
    return BCS_OK;
}

BCS_API int32_t BCS_CALL bcs_sha256_file(const char* utf8_path, char* out_hex_65) {
    if (utf8_path == nullptr || utf8_path[0] == '\0' || out_hex_65 == nullptr) {
        return BCS_ERR_INVALID_ARG;
    }
    out_hex_65[0] = '\0';

    const std::wstring widePath = bcs::internal::Utf8ToWide(utf8_path);
    bcs::internal::UniqueHandle file(::CreateFileW(
        widePath.c_str(),
        GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN,
        nullptr
    ));
    if (!file.Valid()) {
        return BCS_ERR_FILE_NOT_FOUND;
    }

    AlgProviderGuard alg;
    if (::BCryptOpenAlgorithmProvider(&alg.handle, BCRYPT_SHA256_ALGORITHM, nullptr, 0u) < 0) {
        return BCS_ERR_CRYPTO_FAILED;
    }

    DWORD objLen = 0u;
    DWORD cbData = 0u;
    if (::BCryptGetProperty(alg.handle, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&objLen), sizeof(objLen), &cbData, 0u) < 0 ||
        objLen == 0u) {
        return BCS_ERR_CRYPTO_FAILED;
    }

    std::vector<uint8_t> hashObject(objLen);
    HashHandleGuard hash;
    if (::BCryptCreateHash(alg.handle, &hash.handle, hashObject.data(), objLen, nullptr, 0u, 0u) < 0) {
        return BCS_ERR_CRYPTO_FAILED;
    }

    // 16 GB RAM sınırına saygılı akışlı (streaming) 64 KB okuma döngüsü kullanılır.
    std::array<uint8_t, 65536> ioBuffer{};
    DWORD bytesRead = 0u;
    while (::ReadFile(file.Get(), ioBuffer.data(), static_cast<DWORD>(ioBuffer.size()), &bytesRead, nullptr)) {
        if (bytesRead == 0u) {
            break;
        }
        if (::BCryptHashData(hash.handle, ioBuffer.data(), bytesRead, 0u) < 0) {
            return BCS_ERR_CRYPTO_FAILED;
        }
    }

    std::array<uint8_t, 32> digest{};
    if (::BCryptFinishHash(hash.handle, digest.data(), static_cast<ULONG>(digest.size()), 0u) < 0) {
        return BCS_ERR_CRYPTO_FAILED;
    }

    BytesToHexLower(digest.data(), digest.size(), out_hex_65);
    return BCS_OK;
}

} // extern "C"
