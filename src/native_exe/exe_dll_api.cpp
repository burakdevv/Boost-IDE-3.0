/**
 * @file    exe_dll_api.cpp
 * @module  Boost.NativePE (exe.dll)
 * @purpose `boost_native_pe.h` C-ABI (extern "C") sözleşmesini gerçekleştirir:
 *          `boost_native_emit_bib`, `boost_native_emit_exe`, `boost_native_emit_dll`,
 *          `boost_native_inspect_bib` ve `boost_native_pe_version`.
 *          EXE/DLL üretimi sırasında hedef dizine üretilen ikiliyle birlikte `boostcode.bib`
 *          ve çalışma zamanı bağımlı DLL'lerini otomatik olarak dağıtır.
 *          Bağımlılıklar: boost_native_pe.h, boost_utf.h, bib_codec.hpp, pe64_emitter.hpp, Win32 API.
 */
#ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
  #define NOMINMAX
#endif

#include "boost_native_pe.h"
#include "boost_utf.h"
#include "bib_codec.hpp"
#include "pe64_emitter.hpp"

#if defined(_WIN32)
  #include <windows.h>
#endif

#include <array>
#include <cstdint>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace {

namespace fs = std::filesystem;

/// @brief Tek seferde okunacak .bib dosyası için bellek koruma üst sınırı (256 MB).
constexpr uint64_t kMaxInspectBibBytes = 256ull * 1024ull * 1024ull;

/// @brief Üretilen .exe / .dll yanına otomatik kopyalanacak Boost çalışma zamanı DLL listesi.
constexpr std::array<const wchar_t*, 15u> kRuntimeDllNames = {
    L"boostmain.dll",
    L"boost45.dll",
    L"boostwindowshybrid.dll",
    L"_frameworkboost.dll",
    L"boost_stdlib.dll",
    L"boost_c_core.dll",
    L"WindowsBoost.dll",
    L"LowWindows10.dll",
    L"LowWindows11.dll",
    L"BoostDesigner.dll",
    L"UTF.dll",
    L"_mym.dll",
    L"bcfmlzu.dll",
    L"shader.dll",
    L"_d3dcompiler-gpu-cpu-boost-native32.dll"
};

/**
 * @brief  Hata metnini çağıranın C tamponuna taşma olmadan ve null-sonlandırmalı yazar.
 */
void WriteErr(char* err_buf, size_t err_cap, std::string_view msg) noexcept {
    if (err_buf == nullptr || err_cap == 0u) {
        return;
    }
    const size_t copy_len = (msg.size() < err_cap - 1u) ? msg.size() : (err_cap - 1u);
    if (copy_len > 0u) {
        std::memcpy(err_buf, msg.data(), copy_len);
    }
    err_buf[copy_len] = '\0';
}

/**
 * @brief  UTF-8 dosya/dizin yolunu `UTF.dll` üzerinden yerel Windows UTF-16 `fs::path` nesnesine çevirir.
 * @note   Türkçe karakterli dosya yollarında ANSI kod sayfası bozulmasını önler.
 */
bool Utf8ToFsPath(const char* utf8_cstr, fs::path& out_path) {
    if (utf8_cstr == nullptr || utf8_cstr[0] == '\0') {
        return false;
    }
    const std::string_view sv(utf8_cstr);
    size_t required = 0u;
    if (boost_utf8_to_utf16(sv.data(), sv.size(), nullptr, 0u, &required) != BOOST_UTF_OK) {
        return false;
    }
    std::vector<uint16_t> wide_buf(required + 1u, 0u);
    if (boost_utf8_to_utf16(sv.data(), sv.size(), wide_buf.data(), wide_buf.size(), &required) != BOOST_UTF_OK) {
        return false;
    }
    out_path = fs::path(std::wstring(reinterpret_cast<const wchar_t*>(wide_buf.data()), required));
    return true;
}

/**
 * @brief  Hedef dosyanın üst klasörünü (yoksa) oluşturup ikili bayt bloğunu diske yazar.
 */
bool WriteBinaryFile(const fs::path& target_path, const std::vector<uint8_t>& data, std::string& out_err) {
    std::error_code ec;
    const fs::path parent = target_path.parent_path();
    if (!parent.empty()) {
        fs::create_directories(parent, ec);
        if (ec) {
            out_err = "Hedef dizin olusturulamadi: " + ec.message();
            return false;
        }
    }

    std::ofstream ofs(target_path, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) {
        out_err = "Hedef dosya yazmak icin acilamadi.";
        return false;
    }
    if (!data.empty()) {
        ofs.write(reinterpret_cast<const char*>(data.data()),
                  static_cast<std::streamsize>(data.size()));
    }
    ofs.flush();
    if (!ofs.good()) {
        out_err = "Hedef dosyaya veri yazilirken G/C hatasi olustu.";
        return false;
    }
    return true;
}

/**
 * @brief  Diskteki ikili dosyayı güvenli üst sınır denetimiyle belleğe okur.
 */
bool ReadBinaryFile(const fs::path& file_path, std::vector<uint8_t>& out_data, std::string& out_err) {
    out_data.clear();

    std::error_code ec;
    if (!fs::exists(file_path, ec) || ec) {
        out_err = "Belirtilen .bib dosyasi bulunamadi.";
        return false;
    }
    const uint64_t fsize = fs::file_size(file_path, ec);
    if (ec) {
        out_err = "Dosya boyutu okunamadi: " + ec.message();
        return false;
    }
    if (fsize > kMaxInspectBibBytes) {
        out_err = "Dosya boyutu 256 MB denetim sinirini asiyor.";
        return false;
    }

    std::ifstream ifs(file_path, std::ios::binary);
    if (!ifs.is_open()) {
        out_err = "Belirtilen .bib dosyasi okumak icin acilamadi.";
        return false;
    }

    out_data.resize(static_cast<size_t>(fsize));
    if (fsize > 0ull) {
        ifs.read(reinterpret_cast<char*>(out_data.data()), static_cast<std::streamsize>(fsize));
        if (!ifs.good() && !ifs.eof()) {
            out_err = "Dosya okunurken G/C hatasi olustu.";
            return false;
        }
    }
    return true;
}

/**
 * @brief  `runtime_bin_dir` verilmediyse mevcut `exe.dll` modülünün bulunduğu dizini yedek
 *         çalışma zamanı DLL kaynağı olarak tespit eder.
 */
fs::path DetectSelfModuleDirectory() {
#if defined(_WIN32)
    HMODULE self_mod = nullptr;
    if (GetModuleHandleExW(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(&DetectSelfModuleDirectory),
            &self_mod) != 0 && self_mod != nullptr) {
        std::wstring path_buf(512u, L'\0');
        for (;;) {
            const DWORD copied = GetModuleFileNameW(
                self_mod, path_buf.data(), static_cast<DWORD>(path_buf.size()));
            if (copied == 0u) {
                break;
            }
            if (copied < path_buf.size()) {
                path_buf.resize(copied);
                return fs::path(path_buf).parent_path();
            }
            if (path_buf.size() >= 32768u) {
                break;
            }
            path_buf.resize(path_buf.size() * 2u, L'\0');
        }
    }
#endif
    return {};
}

/**
 * @brief  Çalışma zamanı bağımlı DLL'lerini `runtime_bin_dir` (veya yedek olarak `exe.dll`
 *         dizininden) üretilen ikilinin bulunduğu hedef klasöre kopyalar.
 * @note   Kaynak ve hedef aynı dosya ise kopyalama atlanır; opsiyonel bir DLL kaynakta
 *         yoksa sessizce geçilir.
 */
void DeployRuntimeDlls(const fs::path& target_dir, const char* runtime_bin_dir) {
    fs::path source_dir;
    if (runtime_bin_dir != nullptr && runtime_bin_dir[0] != '\0') {
        if (!Utf8ToFsPath(runtime_bin_dir, source_dir)) {
            return;
        }
    } else {
        source_dir = DetectSelfModuleDirectory();
    }

    if (source_dir.empty()) {
        return;
    }

    std::error_code ec;
    if (!fs::exists(source_dir, ec) || ec) {
        return;
    }

    const fs::path resolved_target_dir = target_dir.empty() ? fs::current_path(ec) : target_dir;
    if (resolved_target_dir.empty()) {
        return;
    }

    for (const wchar_t* dll_name : kRuntimeDllNames) {
        const fs::path src_file = source_dir / dll_name;
        ec.clear();
        if (!fs::exists(src_file, ec) || ec) {
            continue;
        }

        const fs::path dst_file = resolved_target_dir / dll_name;
        ec.clear();
        if (fs::exists(dst_file, ec) && !ec) {
            ec.clear();
            if (fs::equivalent(src_file, dst_file, ec) && !ec) {
                // Kaynak ve hedef aynı fiziksel dosya: kendi üzerine kopyalamayı atla.
                continue;
            }
        }

        ec.clear();
        fs::copy_file(src_file, dst_file, fs::copy_options::overwrite_existing, ec);
    }
}

/**
 * @brief  EXE veya DLL üretimi için ortak boru hattı:
 *         1) boostcode.bib kodlama
 *         2) PE32+ (.exe/.dll) ikili üretimi
 *         3) Çıktı ikilisi + yanındaki `boostcode.bib` yazımı
 *         4) Çalışma zamanı DLL dağıtımı
 */
int32_t EmitPeArtifactCommon(
    const char* bst_source,
    const char* bsd_source_opt,
    const char* ir_text,
    bool        is_dll,
    bool        is_gui,
    const char* out_target_path,
    const char* runtime_bin_dir,
    char*       err_buf,
    size_t      err_cap) {
    if (bst_source == nullptr || out_target_path == nullptr || out_target_path[0] == '\0') {
        WriteErr(err_buf, err_cap, "Gecersiz parametre: bst_source ve hedef dosya yolu bos olamaz.");
        return -1;
    }

    fs::path target_path;
    if (!Utf8ToFsPath(out_target_path, target_path)) {
        WriteErr(err_buf, err_cap, "Hedef dosya yolu gecersiz UTF-8 biciminde.");
        return -2;
    }

    const std::string_view bst_sv(bst_source);
    const std::string_view bsd_sv = (bsd_source_opt != nullptr) ? std::string_view(bsd_source_opt) : std::string_view{};
    const std::string_view ir_sv  = (ir_text != nullptr) ? std::string_view(ir_text) : std::string_view{};

    std::vector<uint8_t> bib_bytes;
    std::string err;
    if (!boost::native_pe::EncodeBib(bst_sv, bsd_sv, ir_sv, is_gui, bib_bytes, err)) {
        WriteErr(err_buf, err_cap, err);
        return -3;
    }

    std::vector<uint8_t> pe_bytes;
    const bool pe_ok = is_dll
        ? boost::native_pe::EmitPe64Dll(bib_bytes, pe_bytes, err)
        : boost::native_pe::EmitPe64Exe(bib_bytes, is_gui, pe_bytes, err);
    if (!pe_ok) {
        WriteErr(err_buf, err_cap, err);
        return -4;
    }

    // 1) Üretilen .exe veya .dll dosyasını hedef yola yaz.
    if (!WriteBinaryFile(target_path, pe_bytes, err)) {
        WriteErr(err_buf, err_cap, err);
        return -5;
    }

    // 2) Aynı hedef klasöre `boostcode.bib` dosyasını da yaz.
    const fs::path target_dir = target_path.parent_path();
    const fs::path sibling_bib_path = target_dir.empty()
        ? fs::path(L"boostcode.bib")
        : (target_dir / L"boostcode.bib");
    if (!WriteBinaryFile(sibling_bib_path, bib_bytes, err)) {
        WriteErr(err_buf, err_cap, "boostcode.bib yan dosyasi yazilamadi: " + err);
        return -6;
    }

    // 3) Gerekli çalışma zamanı DLL'lerini hedef klasöre otomatik kopyala.
    DeployRuntimeDlls(target_dir, runtime_bin_dir);
    return 0;
}

} // namespace

BOOST_EXTERN_C_BEGIN

BOOST_EXE_API int32_t boost_native_emit_bib(
    const char* bst_source,
    const char* bsd_source_opt,
    const char* ir_text,
    int32_t     is_gui,
    const char* out_bib_path,
    char*       err_buf,
    size_t      err_cap) {
    try {
        if (bst_source == nullptr || out_bib_path == nullptr || out_bib_path[0] == '\0') {
            WriteErr(err_buf, err_cap, "Gecersiz parametre: bst_source ve out_bib_path bos olamaz.");
            return -1;
        }

        fs::path bib_path;
        if (!Utf8ToFsPath(out_bib_path, bib_path)) {
            WriteErr(err_buf, err_cap, "out_bib_path gecersiz UTF-8 biciminde.");
            return -2;
        }

        const std::string_view bst_sv(bst_source);
        const std::string_view bsd_sv = (bsd_source_opt != nullptr) ? std::string_view(bsd_source_opt) : std::string_view{};
        const std::string_view ir_sv  = (ir_text != nullptr) ? std::string_view(ir_text) : std::string_view{};

        std::vector<uint8_t> bib_bytes;
        std::string err;
        if (!boost::native_pe::EncodeBib(bst_sv, bsd_sv, ir_sv, is_gui != 0, bib_bytes, err)) {
            WriteErr(err_buf, err_cap, err);
            return -3;
        }

        if (!WriteBinaryFile(bib_path, bib_bytes, err)) {
            WriteErr(err_buf, err_cap, err);
            return -4;
        }

        return 0;
    } catch (const std::exception& ex) {
        WriteErr(err_buf, err_cap, ex.what());
        return -100;
    } catch (...) {
        WriteErr(err_buf, err_cap, "boost_native_emit_bib icinde beklenmeyen hata olustu.");
        return -101;
    }
}

BOOST_EXE_API int32_t boost_native_emit_exe(
    const char* bst_source,
    const char* bsd_source_opt,
    const char* ir_text,
    int32_t     is_gui,
    const char* out_exe_path,
    const char* runtime_bin_dir,
    char*       err_buf,
    size_t      err_cap) {
    try {
        return EmitPeArtifactCommon(
            bst_source,
            bsd_source_opt,
            ir_text,
            false,
            is_gui != 0,
            out_exe_path,
            runtime_bin_dir,
            err_buf,
            err_cap);
    } catch (const std::exception& ex) {
        WriteErr(err_buf, err_cap, ex.what());
        return -100;
    } catch (...) {
        WriteErr(err_buf, err_cap, "boost_native_emit_exe icinde beklenmeyen hata olustu.");
        return -101;
    }
}

BOOST_EXE_API int32_t boost_native_emit_dll(
    const char* bst_source,
    const char* bsd_source_opt,
    const char* ir_text,
    const char* out_dll_path,
    const char* runtime_bin_dir,
    char*       err_buf,
    size_t      err_cap) {
    try {
        return EmitPeArtifactCommon(
            bst_source,
            bsd_source_opt,
            ir_text,
            true,
            false,
            out_dll_path,
            runtime_bin_dir,
            err_buf,
            err_cap);
    } catch (const std::exception& ex) {
        WriteErr(err_buf, err_cap, ex.what());
        return -100;
    } catch (...) {
        WriteErr(err_buf, err_cap, "boost_native_emit_dll icinde beklenmeyen hata olustu.");
        return -101;
    }
}

BOOST_EXE_API int32_t boost_native_inspect_bib(
    const char*          bib_path,
    BoostBibInspectInfo* out_info,
    char*                err_buf,
    size_t               err_cap) {
    try {
        if (bib_path == nullptr || bib_path[0] == '\0' || out_info == nullptr) {
            WriteErr(err_buf, err_cap, "Gecersiz parametre: bib_path ve out_info bos olamaz.");
            return -1;
        }
        std::memset(out_info, 0, sizeof(*out_info));

        fs::path file_path;
        if (!Utf8ToFsPath(bib_path, file_path)) {
            WriteErr(err_buf, err_cap, "bib_path gecersiz UTF-8 biciminde.");
            return -2;
        }

        std::vector<uint8_t> raw_bytes;
        std::string err;
        if (!ReadBinaryFile(file_path, raw_bytes, err)) {
            WriteErr(err_buf, err_cap, err);
            return -3;
        }

        boost::native_pe::DecodedBib decoded{};
        const bool ok = boost::native_pe::DecodeAndVerifyBib(
            raw_bytes.data(), raw_bytes.size(), decoded, err);
        boost::native_pe::FillBibInspectInfo(decoded, *out_info);

        // Sözleşme gereği paket okunabildiyse 0 döner; geçerlilik out_info->valid içindedir.
        if (!ok && !err.empty()) {
            WriteErr(err_buf, err_cap, err);
        }
        return 0;
    } catch (const std::exception& ex) {
        WriteErr(err_buf, err_cap, ex.what());
        return -100;
    } catch (...) {
        WriteErr(err_buf, err_cap, "boost_native_inspect_bib icinde beklenmeyen hata olustu.");
        return -101;
    }
}

BOOST_EXE_API const char* boost_native_pe_version(void) {
    return "Boost.NativePE 2.0.0 (PE32+ AMD64 / BOOSTBIB2)";
}

BOOST_EXTERN_C_END
