/**
 * @file    bcs_internal.hpp
 * @module  Boost.CoreSDK.Internal
 * @purpose Çekirdek SDK kaynak dosyaları arasında paylaşılan UTF-8/UTF-16 dönüşüm,
 *          güvenli dizgi kopyalama, RAII Win32 tutamaçları ve süreç çalıştırma yardımcılarını sağlar.
 *          Dış C-ABI başlığına dahil edilmez; yalnızca bcs.dll iç derlemesi içindir.
 */
#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

namespace bcs::internal {

/** @brief Win32 HANDLE için deterministik RAII sarmalayıcısı (kopyalanamaz, taşınabilir). */
class UniqueHandle {
public:
    explicit UniqueHandle(HANDLE handle = nullptr) noexcept : m_handle(handle) {}
    ~UniqueHandle() noexcept { Reset(); }

    UniqueHandle(const UniqueHandle&) = delete;
    UniqueHandle& operator=(const UniqueHandle&) = delete;

    UniqueHandle(UniqueHandle&& other) noexcept : m_handle(other.m_handle) {
        other.m_handle = nullptr;
    }

    UniqueHandle& operator=(UniqueHandle&& other) noexcept {
        if (this != &other) {
            Reset();
            m_handle = other.m_handle;
            other.m_handle = nullptr;
        }
        return *this;
    }

    void Reset(HANDLE next = nullptr) noexcept {
        if (m_handle != nullptr && m_handle != INVALID_HANDLE_VALUE) {
            ::CloseHandle(m_handle);
        }
        m_handle = next;
    }

    [[nodiscard]] HANDLE Get() const noexcept { return m_handle; }
    [[nodiscard]] bool Valid() const noexcept {
        return m_handle != nullptr && m_handle != INVALID_HANDLE_VALUE;
    }

    HANDLE Release() noexcept {
        HANDLE tmp = m_handle;
        m_handle = nullptr;
        return tmp;
    }

private:
    HANDLE m_handle;
};

/** @brief Dinamik yüklenen DLL tutamacı (HMODULE) için deterministik RAII sarmalayıcısı. */
class UniqueModule {
public:
    explicit UniqueModule(HMODULE module = nullptr) noexcept : m_module(module) {}
    ~UniqueModule() noexcept { Reset(); }

    UniqueModule(const UniqueModule&) = delete;
    UniqueModule& operator=(const UniqueModule&) = delete;

    UniqueModule(UniqueModule&& other) noexcept : m_module(other.m_module) {
        other.m_module = nullptr;
    }

    UniqueModule& operator=(UniqueModule&& other) noexcept {
        if (this != &other) {
            Reset();
            m_module = other.m_module;
            other.m_module = nullptr;
        }
        return *this;
    }

    void Reset(HMODULE next = nullptr) noexcept {
        if (m_module != nullptr) {
            ::FreeLibrary(m_module);
        }
        m_module = next;
    }

    [[nodiscard]] HMODULE Get() const noexcept { return m_module; }
    [[nodiscard]] explicit operator bool() const noexcept { return m_module != nullptr; }

private:
    HMODULE m_module;
};

/** @brief Sabit boyutlu C tamponuna taşma olmadan UTF-8 dizgi kopyalar. */
inline void CopyStringBounded(char* dst, size_t cap, std::string_view src) noexcept {
    if (dst == nullptr || cap == 0u) {
        return;
    }
    const size_t n = src.size() < (cap - 1u) ? src.size() : (cap - 1u);
    if (n > 0u) {
        std::memcpy(dst, src.data(), n);
    }
    dst[n] = '\0';
}

/** @brief UTF-8 dizgisini Windows geniş karakter (UTF-16) dizgisine çevirir. */
inline std::wstring Utf8ToWide(std::string_view utf8) {
    if (utf8.empty()) {
        return {};
    }
    const int required = ::MultiByteToWideChar(
        CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (required <= 0) {
        return {};
    }
    std::wstring result(static_cast<size_t>(required), L'\0');
    ::MultiByteToWideChar(
        CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), result.data(), required);
    return result;
}

/** @brief Windows geniş karakter (UTF-16) dizgisini UTF-8 dizgisine çevirir. */
inline std::string WideToUtf8(std::wstring_view wide) {
    if (wide.empty()) {
        return {};
    }
    const int required = ::WideCharToMultiByte(
        CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    if (required <= 0) {
        return {};
    }
    std::string result(static_cast<size_t>(required), '\0');
    ::WideCharToMultiByte(
        CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), result.data(), required, nullptr, nullptr);
    return result;
}

/** @brief Dosyanın diskteki varlığını ve boyutunu (bayt) UTF-8 yol üzerinden sorgular. */
inline bool QueryFileSizeUtf8(std::string_view utf8Path, uint64_t& outSize) noexcept {
    outSize = 0u;
    const std::wstring wide = Utf8ToWide(utf8Path);
    if (wide.empty()) {
        return false;
    }
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!::GetFileAttributesExW(wide.c_str(), GetFileExInfoStandard, &data)) {
        return false;
    }
    if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0u) {
        return false;
    }
    ULARGE_INTEGER sz{};
    sz.HighPart = data.nFileSizeHigh;
    sz.LowPart = data.nFileSizeLow;
    outSize = sz.QuadPart;
    return true;
}

/** @brief Küçük harfe çevrilmiş dosya uzantısını (nokta dahil) döndürür. */
inline std::string LowerExtensionUtf8(std::string_view path) {
    const size_t slash = path.find_last_of("\\/");
    const size_t dot = path.find_last_of('.');
    if (dot == std::string_view::npos || (slash != std::string_view::npos && dot < slash)) {
        return {};
    }
    std::string ext(path.substr(dot));
    for (char& ch : ext) {
        if (ch >= 'A' && ch <= 'Z') {
            ch = static_cast<char>(ch - 'A' + 'a');
        }
    }
    return ext;
}

/** @brief Harici süreci CreateProcessW ile çalıştırır ve stdout+stderr çıktısını yakalar. */
int32_t RunProcessCapture(
    const std::wstring& application,
    const std::wstring& commandLine,
    std::string&        outCombinedLog,
    uint32_t&           outExitCode,
    DWORD               timeoutMs = 120000u
);

} // namespace bcs::internal
