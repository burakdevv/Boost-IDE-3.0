/**
 * @file    bib_engine.cpp
 * @module  Boost.BibEngine (bib.dll)
 * @purpose Merkezi BOOSTBIB2 (.bib) paketleme (`boost_bib_pack_v2`), kriptografik
 *          bütünlük doğrulama (`boost_bib_verify_file`) ve çalışma zamanı yürütme
 *          (`boost_bib_execute_file`) motorunu C-ABI (extern "C") sınırında uygular.
 *          Bağımlılıklar: boost_bib_engine.h, boost_native_pe.h, boost_main45.h,
 *          boost_bcfmlzu.h, Win32 API (<windows.h>), C++20 standart kütüphanesi.
 */
#ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
  #define NOMINMAX
#endif

#include "boost_bib_engine.h"
#include "boost_bcfmlzu.h"
#include "boost_main45.h"
#include "boost_native_pe.h"

#include <windows.h>

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace {

namespace fs = std::filesystem;

/// @brief bib.dll statik sürüm dizesi (süreç boyunca salt okunur).
constexpr const char* kBibEngineVersion = "Boost BIB v2 Engine 5.0 (BOOSTBIB2)";

/// @brief BOOSTBIB2 sihirli başlığı ("BOOSTBIB2\0").
constexpr char kBibMagic[10] = { 'B', 'O', 'O', 'S', 'T', 'B', 'I', 'B', '2', '\0' };

/// @brief Tek seferde okunacak .bib dosyası için güvenli bellek üst sınırı (256 MB).
constexpr uint64_t kMaxBibReadBytes = 256ull * 1024ull * 1024ull;

#pragma pack(push, 1)
/// @brief 38 baytlık paketlenmiş BOOSTBIB2 üstbilgi yapısı (exe.dll ile birebir uyumlu).
struct PackedBibHeader {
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

static_assert(sizeof(PackedBibHeader) == 38u, "PackedBibHeader 38 bayt olmalidir.");

/**
 * @brief  Dinamik yüklenen DLL tutamacını kapsam sonunda güvenle serbest bırakan RAII sarmalayıcı.
 * @note   Sahiplik: Tekil HMODULE sahipliği; kopyalanamaz.
 */
class ScopedLibrary {
public:
    explicit ScopedLibrary(HMODULE h = nullptr) noexcept : m_handle(h) {}
    ~ScopedLibrary() noexcept {
        if (m_handle != nullptr) {
            FreeLibrary(m_handle);
        }
    }

    ScopedLibrary(const ScopedLibrary&) = delete;
    ScopedLibrary& operator=(const ScopedLibrary&) = delete;

    HMODULE Get() const noexcept { return m_handle; }

private:
    HMODULE m_handle;
};

/// @brief Çıkış C tamponuna taşmasız ve null-sonlandırmalı metin yazar.
void WriteCString(char* dst, size_t cap, std::string_view text) noexcept {
    if (dst == nullptr || cap == 0u) {
        return;
    }
    const size_t n = (text.size() < cap - 1u) ? text.size() : (cap - 1u);
    if (n > 0u) {
        std::memcpy(dst, text.data(), n);
    }
    dst[n] = '\0';
}

/// @brief UTF-8 metnini Windows UTF-16 `std::filesystem::path` nesnesine çevirir.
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
    // Komut satırından CP_ACP ile gelebilecek yollar için güvenli geri dönüş uygulanır.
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

/// @brief Bu DLL modülünün bulunduğu dizini `GetModuleHandleExW` ile çözümler.
fs::path GetSelfDirectory() {
    HMODULE mod = nullptr;
    const DWORD flags = GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                        GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT;
    if (!GetModuleHandleExW(flags, reinterpret_cast<LPCWSTR>(&GetSelfDirectory), &mod) || mod == nullptr) {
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

/// @brief Kardeş DLL'i önce kendi dizininden, yoksa standart DLL arama yolundan yükler.
HMODULE LoadSiblingDll(const wchar_t* dll_name) noexcept {
    try {
        const fs::path self_dir = GetSelfDirectory();
        if (!self_dir.empty()) {
            const fs::path candidate = self_dir / dll_name;
            HMODULE h = LoadLibraryW(candidate.c_str());
            if (h != nullptr) {
                return h;
            }
        }
    } catch (...) {
        // Kendi dizin çözümlemesi başarısız olursa standart DLL arama yoluna düşülür.
    }
    return LoadLibraryW(dll_name);
}

/// @brief Little-endian 64-bit tam sayıyı hizalama varsayımı olmadan okur.
uint64_t ReadLe64(const uint8_t* ptr) noexcept {
    uint64_t val = 0ull;
    for (unsigned i = 0u; i < 8u; ++i) {
        val |= static_cast<uint64_t>(ptr[i]) << (i * 8u);
    }
    return val;
}

/// @brief CRC-64/ECMA-182 (polinom 0x42F0E1EBA9EA3693) bağımsız yedek hesaplayıcısı.
uint64_t ComputeCrc64EcmaLocal(const uint8_t* data, size_t len) noexcept {
    if (data == nullptr || len == 0u) {
        return 0ull;
    }
    constexpr uint64_t kPoly = 0x42F0E1EBA9EA3693ull;
    uint64_t crc = 0ull;
    for (size_t i = 0u; i < len; ++i) {
        crc ^= static_cast<uint64_t>(data[i]) << 56u;
        for (int b = 0; b < 8; ++b) {
            if ((crc & 0x8000000000000000ull) != 0ull) {
                crc = (crc << 1u) ^ kPoly;
            } else {
                crc <<= 1u;
            }
        }
    }
    return crc;
}

/// @brief 64-bit değeri `0x%016llx` biçiminde metne çevirir.
std::string FormatHex64(uint64_t v) {
    char buf[24]{};
    std::snprintf(buf, sizeof(buf), "0x%016llx", static_cast<unsigned long long>(v));
    return std::string(buf);
}

/**
 * @brief  exe.dll mevcut değilse dahi BOOSTBIB2 paketini bağımsız olarak doğrular.
 * @return Paket geçerliyse 0, okuma veya bütünlük hatasında negatif kod.
 */
int32_t VerifyBibStandalone(const char* bib_path, BoostBibInspectInfo& out_info, std::string& out_err) {
    std::memset(&out_info, 0, sizeof(out_info));
    fs::path path_obj;
    if (!Utf8ToPath(bib_path, path_obj)) {
        out_err = "Geçersiz .bib dosya yolu.";
        return -1;
    }
    std::error_code ec;
    if (!fs::exists(path_obj, ec) || !fs::is_regular_file(path_obj, ec)) {
        out_err = ".bib dosyası bulunamadı.";
        return -2;
    }
    const uint64_t fsize = fs::file_size(path_obj, ec);
    if (ec || fsize < sizeof(PackedBibHeader) + sizeof(uint64_t) || fsize > kMaxBibReadBytes) {
        out_err = ".bib dosya boyutu geçersiz veya 256 MB sınırını aşıyor.";
        return -3;
    }
    std::vector<uint8_t> raw(static_cast<size_t>(fsize));
    {
        std::ifstream ifs(path_obj, std::ios::binary);
        if (!ifs.is_open()) {
            out_err = ".bib dosyası okuma için açılamadı.";
            return -2;
        }
        ifs.read(reinterpret_cast<char*>(raw.data()), static_cast<std::streamsize>(raw.size()));
        if (!ifs.good() && !ifs.eof()) {
            out_err = ".bib dosyası okunurken G/Ç hatası oluştu.";
            return -2;
        }
    }

    PackedBibHeader hdr{};
    std::memcpy(&hdr, raw.data(), sizeof(hdr));
    if (std::memcmp(hdr.magic, kBibMagic, sizeof(kBibMagic)) != 0 || hdr.version != 2u) {
        out_err = "Geçersiz BOOSTBIB2 sihirli başlığı veya sürümü.";
        return -4;
    }

    const uint64_t expected_size =
        static_cast<uint64_t>(sizeof(PackedBibHeader)) +
        static_cast<uint64_t>(hdr.zero_unit_bit_count) +
        static_cast<uint64_t>(hdr.machine_code_size) +
        static_cast<uint64_t>(hdr.bst_source_size) +
        static_cast<uint64_t>(hdr.bsd_source_size) +
        static_cast<uint64_t>(sizeof(uint64_t));
    if (expected_size != raw.size()) {
        out_err = ".bib dosya uzunluğu başlık bölüm boyutlarıyla uyuşmuyor.";
        return -5;
    }

    const size_t bits_off = sizeof(PackedBibHeader);
    for (size_t i = 0u; i < hdr.zero_unit_bit_count; ++i) {
        const uint8_t ch = raw[bits_off + i];
        if (ch != static_cast<uint8_t>('0') && ch != static_cast<uint8_t>('1')) {
            out_err = ".bib içindeki Zero-Unit bit akışı geçersiz bayt içeriyor.";
            return -6;
        }
    }

    const size_t payload_len = raw.size() - sizeof(uint64_t);
    const uint64_t crc_stored = ReadLe64(raw.data() + payload_len);
    const uint64_t crc_computed = ComputeCrc64EcmaLocal(raw.data(), payload_len);

    WriteCString(out_info.magic, sizeof(out_info.magic), "BOOSTBIB2");
    out_info.version = hdr.version;
    out_info.is_gui = hdr.is_gui;
    out_info.zero_unit_bits = hdr.zero_unit_bit_count;
    out_info.machine_code_bytes = hdr.machine_code_size;
    out_info.source_bytes = hdr.bst_source_size;
    out_info.bsd_bytes = hdr.bsd_source_size;
    out_info.crc64_stored = crc_stored;
    out_info.crc64_computed = crc_computed;
    out_info.valid = (crc_stored == crc_computed) ? 1 : 0;

    const size_t preview_len = (hdr.zero_unit_bit_count < 128u) ? hdr.zero_unit_bit_count : 128u;
    if (preview_len > 0u) {
        std::memcpy(out_info.zero_unit_preview, raw.data() + bits_off, preview_len);
    }
    out_info.zero_unit_preview[preview_len] = '\0';

    if (out_info.valid == 0) {
        out_err = "CRC-64 doğrulaması başarısız: .bib paketi tahrif edilmiş veya bozuk.";
        return -7;
    }
    return 0;
}

} // namespace

BOOST_EXTERN_C_BEGIN

int32_t boost_bib_pack_v2(
    const char* bst_src,
    const char* bsd_src,
    const char* ir_text,
    int32_t is_gui,
    const char* out_bib_path,
    char* err_buf,
    size_t err_cap
) {
    if (err_buf != nullptr && err_cap > 0u) {
        err_buf[0] = '\0';
    }
    if (bst_src == nullptr || out_bib_path == nullptr || out_bib_path[0] == '\0') {
        WriteCString(err_buf, err_cap, "Geçersiz argüman: bst_src ve out_bib_path boş olamaz.");
        return -1;
    }

    try {
#if defined(BOOST_STATIC) || defined(BOOST_MONOLITHIC_BUILD)
        return boost_native_emit_bib(
            bst_src, bsd_src, ir_text, is_gui, out_bib_path, err_buf, err_cap
        );
#else
        ScopedLibrary exe_dll(LoadSiblingDll(L"exe.dll"));
        if (exe_dll.Get() == nullptr) {
            WriteCString(err_buf, err_cap, "BOOSTBIB2 paketleme için exe.dll yüklenemedi.");
            return -10;
        }
        using EmitBibFn = int32_t (*)(
            const char*, const char*, const char*, int32_t, const char*, char*, size_t
        );
        const auto fn = reinterpret_cast<EmitBibFn>(GetProcAddress(exe_dll.Get(), "boost_native_emit_bib"));
        if (fn == nullptr) {
            WriteCString(err_buf, err_cap, "exe.dll içinde boost_native_emit_bib bulunamadı.");
            return -11;
        }
        return fn(bst_src, bsd_src, ir_text, is_gui, out_bib_path, err_buf, err_cap);
#endif
    } catch (const std::exception& ex) {
        WriteCString(err_buf, err_cap, ex.what());
        return -99;
    } catch (...) {
        WriteCString(err_buf, err_cap, "bib.dll boost_bib_pack_v2 içinde beklenmeyen iç hata.");
        return -99;
    }
}

int32_t boost_bib_verify_file(
    const char* bib_path,
    char* out_summary,
    size_t summary_cap
) {
    if (out_summary != nullptr && summary_cap > 0u) {
        out_summary[0] = '\0';
    }
    if (bib_path == nullptr || bib_path[0] == '\0') {
        WriteCString(out_summary, summary_cap, "Hata: bib_path boş olamaz.");
        return -1;
    }

    try {
        BoostBibInspectInfo info{};
        std::array<char, 2048u> err_buf{};
        int32_t rc = -1;
        bool used_exe_dll = false;

#if defined(BOOST_STATIC) || defined(BOOST_MONOLITHIC_BUILD)
        rc = boost_native_inspect_bib(bib_path, &info, err_buf.data(), err_buf.size());
        used_exe_dll = true;
#else
        ScopedLibrary exe_dll(LoadSiblingDll(L"exe.dll"));
        if (exe_dll.Get() != nullptr) {
            using InspectBibFn = int32_t (*)(const char*, BoostBibInspectInfo*, char*, size_t);
            const auto fn = reinterpret_cast<InspectBibFn>(
                GetProcAddress(exe_dll.Get(), "boost_native_inspect_bib")
            );
            if (fn != nullptr) {
                rc = fn(bib_path, &info, err_buf.data(), err_buf.size());
                used_exe_dll = true;
            }
        }
        if (!used_exe_dll) {
            std::string fallback_err;
            rc = VerifyBibStandalone(bib_path, info, fallback_err);
            WriteCString(err_buf.data(), err_buf.size(), fallback_err);
        }
#endif

        if (rc != 0) {
            WriteCString(
                out_summary,
                summary_cap,
                (err_buf[0] != '\0') ? std::string_view(err_buf.data()) : std::string_view(".bib doğrulanamadı.")
            );
            return rc;
        }

        const bool crc_ok = (info.crc64_stored == info.crc64_computed);
        const bool valid_ok = (info.valid == 1) && crc_ok;

        std::ostringstream oss;
        oss << "FORMAT=" << info.magic << " v" << info.version << "\n"
            << "SUBSYSTEM=" << (info.is_gui != 0u ? "GUI" : "CUI") << "\n"
            << "ZERO_UNIT_BITS=" << info.zero_unit_bits << "\n"
            << "MACHINE_CODE_BYTES=" << info.machine_code_bytes << "\n"
            << "BST_SOURCE_BYTES=" << info.source_bytes << "\n"
            << "BSD_SOURCE_BYTES=" << info.bsd_bytes << "\n"
            << "CRC64_STORED=" << FormatHex64(info.crc64_stored) << "\n"
            << "CRC64_COMPUTED=" << FormatHex64(info.crc64_computed) << "\n"
            << "SHA256=" << (info.sha256_hex[0] != '\0' ? info.sha256_hex : "N/A") << "\n"
            << "VALID=" << (valid_ok ? "1" : "0");
        WriteCString(out_summary, summary_cap, oss.str());

        return valid_ok ? 0 : -7;
    } catch (const std::exception& ex) {
        WriteCString(out_summary, summary_cap, ex.what());
        return -99;
    } catch (...) {
        WriteCString(out_summary, summary_cap, "bib.dll doğrulama sırasında beklenmeyen iç hata.");
        return -99;
    }
}

int32_t boost_bib_execute_file(
    const char* bib_path,
    int32_t self_test_mode
) {
    if (bib_path == nullptr || bib_path[0] == '\0') {
        return -1;
    }

    try {
        // Yürütmeden önce paketin bütünlüğü ve CRC-64 doğrulaması zorunlu olarak yapılır.
        std::array<char, 1024u> summary{};
        const int32_t verify_rc = boost_bib_verify_file(bib_path, summary.data(), summary.size());
        if (verify_rc != 0) {
            return verify_rc;
        }

#if defined(BOOST_STATIC) || defined(BOOST_MONOLITHIC_BUILD)
        return boostmain_run_bib_file(bib_path, self_test_mode);
#else
        ScopedLibrary main_dll(LoadSiblingDll(L"boostmain.dll"));
        if (main_dll.Get() == nullptr) {
            return -10;
        }
        using RunFileFn = int32_t (*)(const char*, int32_t);
        const auto fn = reinterpret_cast<RunFileFn>(GetProcAddress(main_dll.Get(), "boostmain_run_bib_file"));
        if (fn == nullptr) {
            return -11;
        }
        return fn(bib_path, self_test_mode);
#endif
    } catch (...) {
        return -99;
    }
}

const char* boost_bib_engine_version(void) {
    return kBibEngineVersion;
}

BOOST_EXTERN_C_END
