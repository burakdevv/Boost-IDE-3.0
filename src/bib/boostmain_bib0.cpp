/**
 * @file    boostmain_bib0.cpp
 * @module  Boost.MainBib0 (boostmainbib0.dll)
 * @purpose Seviye-0 Zero-Unit ('0'/'1') bit akışı doğrulayıcısını ve doğrulanmış
 *          BOOSTBIB2 paketlerini `boostmain.dll` çalışma zamanına aktaran
 *          önyükleyici (bootstrap) C-ABI köprüsünü uygular.
 *          Bağımlılıklar: boost_bib_engine.h, boost_main45.h, Win32 API (<windows.h>),
 *          C++20 standart kütüphanesi.
 */
#ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
  #define NOMINMAX
#endif

#include "boost_bib_engine.h"
#include "boost_main45.h"

#include <windows.h>

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <vector>

namespace {

namespace fs = std::filesystem;

/// @brief boostmainbib0.dll statik sürüm dizesi.
constexpr const char* kBib0Version = "BoostMainBIB0 Zero-Unit Bootstrapper 5.0";

/// @brief BOOSTBIB2 sabit 10 baytlık sihirli başlığı.
constexpr char kBibMagic[10] = { 'B', 'O', 'O', 'S', 'T', 'B', 'I', 'B', '2', '\0' };

/// @brief Tek seferde belleğe okunacak .bib dosya üst sınırı (128 MB).
constexpr uint64_t kMaxBootstrapFileBytes = 128ull * 1024ull * 1024ull;

#pragma pack(push, 1)
/// @brief 38 baytlık BOOSTBIB2 üstbilgi düzeni.
struct Bib0Header {
    char     magic[10];
    uint32_t version;
    uint32_t is_gui;
    uint32_t zero_unit_bit_count;
    uint32_t machine_code_size;
    uint32_t bst_source_size;
    uint32_t bsd_source_size;
    uint32_t reserved;
};
#pragma pack(pop)

static_assert(sizeof(Bib0Header) == 38u, "Bib0Header 38 bayt olmalidir.");

/// @brief Dinamik DLL tutamacını kapsam çıkışında serbest bırakan RAII sarmalayıcı.
class ScopedDll {
public:
    explicit ScopedDll(HMODULE h = nullptr) noexcept : m_handle(h) {}
    ~ScopedDll() noexcept {
        if (m_handle != nullptr) {
            FreeLibrary(m_handle);
        }
    }

    ScopedDll(const ScopedDll&) = delete;
    ScopedDll& operator=(const ScopedDll&) = delete;

    HMODULE Get() const noexcept { return m_handle; }

private:
    HMODULE m_handle;
};

/// @brief Mevcut DLL modülünün klasörünü çözümler.
fs::path GetSelfDir() {
    HMODULE mod = nullptr;
    const DWORD flags = GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                        GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT;
    if (!GetModuleHandleExW(flags, reinterpret_cast<LPCWSTR>(&GetSelfDir), &mod) || mod == nullptr) {
        return {};
    }
    std::wstring buf(32768u, L'\0');
    const DWORD len = GetModuleFileNameW(mod, buf.data(), static_cast<DWORD>(buf.size()));
    if (len == 0u || len >= buf.size()) {
        return {};
    }
    buf.resize(static_cast<size_t>(len));
    return fs::path(buf).parent_path();
}

/// @brief Kardeş `boostmain.dll` modülünü önce kendi dizininden, yoksa arama yolundan yükler.
HMODULE LoadBoostMainDll() noexcept {
    try {
        const fs::path self_dir = GetSelfDir();
        if (!self_dir.empty()) {
            const fs::path local = self_dir / L"boostmain.dll";
            HMODULE h = LoadLibraryW(local.c_str());
            if (h != nullptr) {
                return h;
            }
        }
    } catch (...) {
        // Kendi dizin okunamazsa standart DLL arama yoluna düşülür.
    }
    return LoadLibraryW(L"boostmain.dll");
}

/// @brief UTF-8 veya CP_ACP dosya yolunu Windows UTF-16 `std::filesystem::path` nesnesine çevirir.
bool Utf8ToPath(const char* utf8, fs::path& out_path) {
    if (utf8 == nullptr || utf8[0] == '\0') {
        return false;
    }
    const int needed = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8, -1, nullptr, 0);
    if (needed > 1) {
        std::wstring wide(static_cast<size_t>(needed - 1), L'\0');
        if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8, -1, wide.data(), needed) == needed) {
            out_path = fs::path(wide);
            return true;
        }
    }
    const int acp_needed = MultiByteToWideChar(CP_ACP, 0u, utf8, -1, nullptr, 0);
    if (acp_needed > 1) {
        std::wstring wide(static_cast<size_t>(acp_needed - 1), L'\0');
        if (MultiByteToWideChar(CP_ACP, 0u, utf8, -1, wide.data(), acp_needed) == acp_needed) {
            out_path = fs::path(wide);
            return true;
        }
    }
    return false;
}

/// @brief Little-endian 64-bit tam sayı okur.
uint64_t ReadLe64(const uint8_t* p) noexcept {
    uint64_t v = 0ull;
    for (unsigned i = 0u; i < 8u; ++i) {
        v |= static_cast<uint64_t>(p[i]) << (i * 8u);
    }
    return v;
}

/// @brief CRC-64/ECMA-182 (0x42F0E1EBA9EA3693) bütünlük hesabı.
uint64_t ComputeCrc64Ecma(const uint8_t* data, size_t len) noexcept {
    if (data == nullptr || len == 0u) {
        return 0ull;
    }
    constexpr uint64_t kPoly = 0x42F0E1EBA9EA3693ull;
    uint64_t crc = 0ull;
    for (size_t i = 0u; i < len; ++i) {
        crc ^= static_cast<uint64_t>(data[i]) << 56u;
        for (int bit = 0; bit < 8; ++bit) {
            if ((crc & 0x8000000000000000ull) != 0ull) {
                crc = (crc << 1u) ^ kPoly;
            } else {
                crc <<= 1u;
            }
        }
    }
    return crc;
}

} // namespace

BOOST_EXTERN_C_BEGIN

int32_t boost_bib0_verify_zero_unit_stream(
    const uint8_t* bits,
    size_t bit_len
) {
    if (bits == nullptr && bit_len > 0u) {
        return -1;
    }
    if (bits == nullptr || bit_len == 0u) {
        return 0;
    }
    // Seviye-0 Zero-Unit birimleri 8-bit bayt sınırına hizalı olmalıdır.
    if ((bit_len % 8u) != 0u) {
        return 0;
    }
    for (size_t i = 0u; i < bit_len; ++i) {
        const uint8_t b = bits[i];
        if (b != static_cast<uint8_t>('0') && b != static_cast<uint8_t>('1')) {
            return 0;
        }
    }
    return 1;
}

int32_t boost_bib0_bootstrap_memory(
    const uint8_t* bib_data,
    size_t bib_size,
    int32_t self_test_mode
) {
    if (bib_data == nullptr || bib_size < sizeof(Bib0Header) + sizeof(uint64_t)) {
        return -1;
    }

    try {
        Bib0Header hdr{};
        std::memcpy(&hdr, bib_data, sizeof(hdr));
        if (std::memcmp(hdr.magic, kBibMagic, sizeof(kBibMagic)) != 0 || hdr.version != 2u) {
            return -2;
        }

        const uint64_t expected_total =
            static_cast<uint64_t>(sizeof(Bib0Header)) +
            static_cast<uint64_t>(hdr.zero_unit_bit_count) +
            static_cast<uint64_t>(hdr.machine_code_size) +
            static_cast<uint64_t>(hdr.bst_source_size) +
            static_cast<uint64_t>(hdr.bsd_source_size) +
            static_cast<uint64_t>(sizeof(uint64_t));
        if (expected_total != static_cast<uint64_t>(bib_size)) {
            return -3;
        }

        // Seviye-0 Zero-Unit bit akışı yürütmeden önce sıkı biçimde doğrulanır.
        const uint8_t* zero_ptr = bib_data + sizeof(Bib0Header);
        if (boost_bib0_verify_zero_unit_stream(zero_ptr, static_cast<size_t>(hdr.zero_unit_bit_count)) != 1) {
            return -4;
        }

        // CRC-64 bütünlük denetimi: tahrif edilmiş paket çalışma zamanına geçirilmez.
        const size_t payload_len = bib_size - sizeof(uint64_t);
        const uint64_t stored_crc = ReadLe64(bib_data + payload_len);
        const uint64_t computed_crc = ComputeCrc64Ecma(bib_data, payload_len);
        if (stored_crc != computed_crc) {
            return -5;
        }

#if defined(BOOST_STATIC) || defined(BOOST_MONOLITHIC_BUILD)
        return boostmain_run_bib_memory(bib_data, bib_size, self_test_mode);
#else
        ScopedDll main_dll(LoadBoostMainDll());
        if (main_dll.Get() == nullptr) {
            return -10;
        }
        using RunMemFn = int32_t (*)(const uint8_t*, size_t, int32_t);
        const auto fn = reinterpret_cast<RunMemFn>(GetProcAddress(main_dll.Get(), "boostmain_run_bib_memory"));
        if (fn == nullptr) {
            return -11;
        }
        return fn(bib_data, bib_size, self_test_mode);
#endif
    } catch (...) {
        return -99;
    }
}

int32_t boost_bib0_bootstrap_file(
    const char* bib_path,
    int32_t self_test_mode
) {
    if (bib_path == nullptr || bib_path[0] == '\0') {
        return -1;
    }

    try {
        fs::path path_obj;
        if (!Utf8ToPath(bib_path, path_obj)) {
            return -1;
        }

        std::error_code ec;
        if (!fs::exists(path_obj, ec) || !fs::is_regular_file(path_obj, ec)) {
            return -2;
        }
        const uint64_t fsize = fs::file_size(path_obj, ec);
        if (ec || fsize == 0ull || fsize > kMaxBootstrapFileBytes) {
            return -3;
        }

        std::vector<uint8_t> buffer(static_cast<size_t>(fsize));
        {
            std::ifstream ifs(path_obj, std::ios::binary);
            if (!ifs.is_open()) {
                return -2;
            }
            ifs.read(reinterpret_cast<char*>(buffer.data()), static_cast<std::streamsize>(buffer.size()));
            if (!ifs.good() && !ifs.eof()) {
                return -2;
            }
        }

        return boost_bib0_bootstrap_memory(buffer.data(), buffer.size(), self_test_mode);
    } catch (...) {
        return -99;
    }
}

const char* boost_bib0_version(void) {
    return kBib0Version;
}

BOOST_EXTERN_C_END
