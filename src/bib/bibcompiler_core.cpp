/**
 * @file    bibcompiler_core.cpp
 * @module  Boost.BibCompiler (bibcompiler.dll)
 * @purpose `.bst` (ve opsiyonel `.bsd`) kaynaklarını `Compiler.dll`, `bib.dll`,
 *          `exe.dll` ve `BCFMLZU.dll` üzerinden sıfır-cl.exe ile BIB / EXE / DLL /
 *          BCFMLZU çıktılarına dönüştüren birleşik derleyici C-ABI motorunu uygular.
 *          Bağımlılıklar: boost_bib_engine.h, boost_compiler.h, boost_native_pe.h,
 *          boost_bcfmlzu.h, boost_utf.h, Win32 API (<windows.h>).
 */
#ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
  #define NOMINMAX
#endif

#include "boost_bib_engine.h"
#include "boost_bcfmlzu.h"
#include "boost_compiler.h"
#include "boost_native_pe.h"
#include "boost_utf.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <cctype>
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

/// @brief bibcompiler.dll sürüm dizesi.
constexpr const char* kBibCompVersion = "Boost BIBCompiler Unified Toolchain 5.0";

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

/// @brief Çıkış C tamponuna taşmasız ve null-sonlandırmalı yazar.
void WriteBuf(char* dst, size_t cap, std::string_view text) noexcept {
    if (dst == nullptr || cap == 0u) {
        return;
    }
    const size_t n = (text.size() < cap - 1u) ? text.size() : (cap - 1u);
    if (n > 0u) {
        std::memcpy(dst, text.data(), n);
    }
    dst[n] = '\0';
}

/// @brief ASCII metnini küçük harfe çevirir.
std::string ToLowerAscii(std::string_view sv) {
    std::string out(sv);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return out;
}

/// @brief Metnin belirtilen sonek ile büyük/küçük harf duyarsız bitip bitmediğini denetler.
bool EndsWithI(std::string_view s, std::string_view suffix) {
    if (s.size() < suffix.size()) {
        return false;
    }
    return ToLowerAscii(s.substr(s.size() - suffix.size())) == ToLowerAscii(suffix);
}

/// @brief UTF-8 veya CP_ACP dosya yolunu `std::filesystem::path` nesnesine çevirir.
fs::path ToFsPath(std::string_view utf8) {
    if (utf8.empty()) {
        return {};
    }
    const int n = MultiByteToWideChar(
        CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0
    );
    if (n > 0) {
        std::wstring w(static_cast<size_t>(n), L'\0');
        if (MultiByteToWideChar(
                CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(), static_cast<int>(utf8.size()), w.data(), n) == n) {
            return fs::path(w);
        }
    }
    const int acp = MultiByteToWideChar(
        CP_ACP, 0u, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0
    );
    if (acp > 0) {
        std::wstring w(static_cast<size_t>(acp), L'\0');
        if (MultiByteToWideChar(
                CP_ACP, 0u, utf8.data(), static_cast<int>(utf8.size()), w.data(), acp) == acp) {
            return fs::path(w);
        }
    }
    return fs::path(std::string(utf8));
}

/// @brief `std::filesystem::path` yolunu UTF-8 metnine çevirir.
std::string FsPathToUtf8(const fs::path& p) {
    const std::wstring w = p.wstring();
    if (w.empty()) {
        return {};
    }
    const int n = WideCharToMultiByte(
        CP_UTF8, 0u, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr
    );
    if (n <= 0) {
        return p.string();
    }
    std::string out(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(
        CP_UTF8, 0u, w.data(), static_cast<int>(w.size()), out.data(), n, nullptr, nullptr
    );
    return out;
}

/// @brief Bu DLL modülünün klasörünü çözümler.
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

/// @brief Kardeş DLL'i önce `runtime_bin_dir`, sonra kendi dizini, sonra arama yolundan yükler.
HMODULE LoadBoostDll(const wchar_t* dll_name, const char* runtime_bin_dir) noexcept {
    try {
        if (runtime_bin_dir != nullptr && runtime_bin_dir[0] != '\0') {
            const fs::path rdir = ToFsPath(runtime_bin_dir) / dll_name;
            HMODULE h = LoadLibraryW(rdir.c_str());
            if (h != nullptr) {
                return h;
            }
        }
        const fs::path self_dir = GetSelfDir();
        if (!self_dir.empty()) {
            const fs::path local = self_dir / dll_name;
            HMODULE h = LoadLibraryW(local.c_str());
            if (h != nullptr) {
                return h;
            }
        }
    } catch (...) {
        // Arama yoluna geri düşülür.
    }
    return LoadLibraryW(dll_name);
}

/// @brief UTF-8 kaynak dosyasını okuyup varsa UTF-8 BOM baytlarını temizler.
bool ReadUtf8File(const fs::path& path_obj, std::string& out_text, std::string& out_err) {
    out_text.clear();
    std::ifstream ifs(path_obj, std::ios::binary);
    if (!ifs.is_open()) {
        out_err = "Kaynak dosya açılamadı: " + FsPathToUtf8(path_obj);
        return false;
    }
    std::ostringstream ss;
    ss << ifs.rdbuf();
    if (ifs.bad()) {
        out_err = "Kaynak dosya okunurken G/Ç hatası oluştu.";
        return false;
    }
    out_text = ss.str();
    if (out_text.size() >= 3u &&
        static_cast<unsigned char>(out_text[0]) == 0xEFu &&
        static_cast<unsigned char>(out_text[1]) == 0xBBu &&
        static_cast<unsigned char>(out_text[2]) == 0xBFu) {
        out_text.erase(0u, 3u);
    }
    return true;
}

/// @brief `.bst` içindeki `use "dosya.bsd"` satırlarını yakalar ve IR derleyicisi için satır koruyarak temizler.
bool ExtractUseBsd(const std::string& bst, std::string& out_bsd_ref, std::string& out_sanitized) {
    out_bsd_ref.clear();
    out_sanitized.clear();
    out_sanitized.reserve(bst.size());
    bool found = false;

    size_t pos = 0u;
    while (pos <= bst.size()) {
        const size_t nl = bst.find('\n', pos);
        const bool has_nl = (nl != std::string::npos);
        const size_t end = has_nl ? nl : bst.size();
        std::string_view raw_line(bst.data() + pos, end - pos);
        std::string_view line = raw_line;
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1u);
        }

        size_t i = 0u;
        while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) {
            ++i;
        }
        bool is_use_bsd = false;
        if (line.size() >= i + 4u && line.substr(i, 3u) == "use" &&
            (line[i + 3u] == ' ' || line[i + 3u] == '\t')) {
            size_t q = i + 3u;
            while (q < line.size() && (line[q] == ' ' || line[q] == '\t')) {
                ++q;
            }
            if (q < line.size() && (line[q] == '"' || line[q] == '\'')) {
                const char delim = line[q];
                const size_t close_q = line.find(delim, q + 1u);
                if (close_q != std::string_view::npos && close_q > q + 1u) {
                    const std::string_view ref = line.substr(q + 1u, close_q - q - 1u);
                    if (EndsWithI(ref, ".bsd")) {
                        is_use_bsd = true;
                        found = true;
                        if (out_bsd_ref.empty()) {
                            out_bsd_ref.assign(ref);
                        }
                    }
                }
            }
        }

        if (!is_use_bsd) {
            out_sanitized.append(raw_line);
        }
        if (has_nl) {
            out_sanitized.push_back('\n');
            pos = nl + 1u;
        } else {
            break;
        }
    }
    return found;
}

/// @brief `Compiler.dll` `boost_compile_to_ir` çağrısını otomatik tampon büyütmeyle yürütür.
bool CompileSourceToIr(
    const std::string& source,
    const std::string& file_type,
    const char* runtime_bin_dir,
    std::string& out_ir,
    std::string& out_err
) {
    out_ir.clear();
    using CompileIrFn = int32_t (*)(const char*, const char*, char*, size_t, char*, size_t);

#if !defined(BOOST_STATIC) && !defined(BOOST_MONOLITHIC_BUILD)
    ScopedDll comp_dll(LoadBoostDll(L"Compiler.dll", runtime_bin_dir));
    if (comp_dll.Get() == nullptr) {
        out_err = "Compiler.dll yüklenemedi.";
        return false;
    }
    const auto fn = reinterpret_cast<CompileIrFn>(GetProcAddress(comp_dll.Get(), "boost_compile_to_ir"));
    if (fn == nullptr) {
        out_err = "Compiler.dll içinde boost_compile_to_ir bulunamadı.";
        return false;
    }
#else
    (void)runtime_bin_dir;
    const CompileIrFn fn = &boost_compile_to_ir;
#endif

    size_t cap = (source.size() * 4u) + 16384u;
    constexpr size_t kMaxCap = 64u * 1024u * 1024u;
    std::array<char, 4096u> err_buf{};

    while (cap <= kMaxCap) {
        std::vector<char> buf(cap, '\0');
        err_buf[0] = '\0';
        const int32_t rc = fn(
            source.c_str(), file_type.c_str(), buf.data(), buf.size(), err_buf.data(), err_buf.size()
        );
        if (rc == BOOST_COMPILE_OK) {
            out_ir.assign(buf.data());
            return true;
        }
        if (rc == BOOST_COMPILE_ERR_BUFFER_TOO_SMALL) {
            cap *= 2u;
            continue;
        }
        out_err = (err_buf[0] != '\0') ? std::string(err_buf.data()) : "Boost IR derleme hatası.";
        return false;
    }
    out_err = "IR çıktı tamponu 64 MB sınırını aştı.";
    return false;
}

/// @brief `BCFMLZU.ini` dosyasından hedef mimariyi okur (yoksa BOOST_ARCH_X64 döner).
int32_t LoadDefaultArchFromIni(const char* runtime_bin_dir) {
    std::vector<fs::path> candidates;
    std::error_code ec;
    candidates.push_back(fs::current_path(ec) / L"BCFMLZU.ini");
    if (runtime_bin_dir != nullptr && runtime_bin_dir[0] != '\0') {
        candidates.push_back(ToFsPath(runtime_bin_dir) / L"BCFMLZU.ini");
    }
    const fs::path self_dir = GetSelfDir();
    if (!self_dir.empty()) {
        candidates.push_back(self_dir / L"BCFMLZU.ini");
        candidates.push_back(self_dir.parent_path() / L"BCFMLZU.ini");
    }
    candidates.push_back(fs::path(L"C:\\Boost\\BCFMLZU.ini"));

    for (const fs::path& ini : candidates) {
        ec.clear();
        if (!fs::is_regular_file(ini, ec)) {
            continue;
        }
        BoostBcfmlzuConfig cfg{};
        const std::string ini_utf8 = FsPathToUtf8(ini);
#if defined(BOOST_STATIC) || defined(BOOST_MONOLITHIC_BUILD)
        const int32_t rc = boost_bcfmlzu_load_ini(ini_utf8.c_str(), &cfg);
#else
        ScopedDll bcf_dll(LoadBoostDll(L"bcfmlzu.dll", runtime_bin_dir));
        int32_t rc = -1;
        if (bcf_dll.Get() != nullptr) {
            using LoadIniFn = int32_t (*)(const char*, BoostBcfmlzuConfig*);
            const auto fn = reinterpret_cast<LoadIniFn>(GetProcAddress(bcf_dll.Get(), "boost_bcfmlzu_load_ini"));
            if (fn != nullptr) {
                rc = fn(ini_utf8.c_str(), &cfg);
            }
        }
#endif
        if (rc == 0) {
            const std::string arch_low = ToLowerAscii(cfg.arch);
            if (arch_low == "x86") return BOOST_ARCH_X86;
            if (arch_low == "w11") return BOOST_ARCH_W11;
            return BOOST_ARCH_X64;
        }
    }
    return BOOST_ARCH_X64;
}

/// @brief `bcfmlzu.dll` üzerinden `_bin_`, `_hash_`, `w11` paketini üretir.
bool EmitBcfmlzuPackage(
    const std::string& ir_text,
    const char* primary_artifact,
    const std::string& out_dir_utf8,
    int32_t arch,
    const char* runtime_bin_dir,
    std::string& out_err
) {
    std::array<char, 2048u> err_buf{};
#if defined(BOOST_STATIC) || defined(BOOST_MONOLITHIC_BUILD)
    (void)runtime_bin_dir;
    const int32_t rc = boost_bcfmlzu_emit_package(
        ir_text.c_str(), primary_artifact, out_dir_utf8.c_str(), arch, err_buf.data(), err_buf.size()
    );
#else
    ScopedDll bcf_dll(LoadBoostDll(L"bcfmlzu.dll", runtime_bin_dir));
    if (bcf_dll.Get() == nullptr) {
        out_err = "bcfmlzu.dll yüklenemedi.";
        return false;
    }
    using EmitPkgFn = int32_t (*)(const char*, const char*, const char*, int32_t, char*, size_t);
    const auto fn = reinterpret_cast<EmitPkgFn>(GetProcAddress(bcf_dll.Get(), "boost_bcfmlzu_emit_package"));
    if (fn == nullptr) {
        out_err = "bcfmlzu.dll içinde boost_bcfmlzu_emit_package bulunamadı.";
        return false;
    }
    const int32_t rc = fn(
        ir_text.c_str(), primary_artifact, out_dir_utf8.c_str(), arch, err_buf.data(), err_buf.size()
    );
#endif
    if (rc != 0) {
        out_err = (err_buf[0] != '\0') ? std::string(err_buf.data()) : "BCFMLZU paket üretimi başarısız.";
        return false;
    }
    return true;
}

} // namespace

BOOST_EXTERN_C_BEGIN

int32_t boost_bibcomp_compile_source(
    const char* input_path,
    const char* bsd_path_opt,
    const char* out_path,
    int32_t emit_mode,
    int32_t is_gui,
    const char* runtime_bin_dir,
    char* out_log,
    size_t log_cap,
    char* err_buf,
    size_t err_cap
) {
    if (out_log != nullptr && log_cap > 0u) {
        out_log[0] = '\0';
    }
    if (err_buf != nullptr && err_cap > 0u) {
        err_buf[0] = '\0';
    }
    if (input_path == nullptr || input_path[0] == '\0') {
        WriteBuf(err_buf, err_cap, "Geçersiz argüman: input_path boş olamaz.");
        return -1;
    }
    if (emit_mode < 0 || emit_mode > 3) {
        WriteBuf(err_buf, err_cap, "Geçersiz emit_mode (0=BIB, 1=EXE, 2=DLL, 3=BCFMLZU).");
        return -2;
    }

    try {
        LARGE_INTEGER freq{};
        LARGE_INTEGER t0{};
        QueryPerformanceFrequency(&freq);
        QueryPerformanceCounter(&t0);

        const fs::path in_fs = ToFsPath(input_path);
        const std::string ext = ToLowerAscii(in_fs.extension().string());
        std::string file_type = "bst";
        if (ext == ".bsd") file_type = "bsd";
        else if (ext == ".bsa") file_type = "bsa";
        else if (ext == ".bscx") file_type = "bscx";
        else if (ext != ".bst") {
            WriteBuf(err_buf, err_cap, "Desteklenmeyen dosya uzantısı (.bst, .bsd, .bsa veya .bscx beklenir).");
            return -3;
        }

        std::string src_code;
        std::string err_str;
        if (!ReadUtf8File(in_fs, src_code, err_str)) {
            WriteBuf(err_buf, err_cap, err_str);
            return -4;
        }

        // .bsd çözümlemesi: açık bsd_path_opt -> `use "...bsd"` -> --gui ile kardeş .bsd
        std::string use_bsd_ref;
        std::string sanitized_src = src_code;
        int32_t effective_gui = is_gui;
        if (file_type == "bst") {
            if (ExtractUseBsd(src_code, use_bsd_ref, sanitized_src)) {
                effective_gui = 1;
            }
        }

        std::string bsd_content;
        std::error_code ec;
        if (bsd_path_opt != nullptr && bsd_path_opt[0] != '\0') {
            const fs::path bsd_fs = ToFsPath(bsd_path_opt);
            if (!ReadUtf8File(bsd_fs, bsd_content, err_str)) {
                WriteBuf(err_buf, err_cap, err_str);
                return -4;
            }
            effective_gui = 1;
        } else if (!use_bsd_ref.empty()) {
            fs::path ref_fs = ToFsPath(use_bsd_ref);
            if (ref_fs.is_relative() && in_fs.has_parent_path()) {
                ref_fs = in_fs.parent_path() / ref_fs;
            }
            if (!ReadUtf8File(ref_fs, bsd_content, err_str)) {
                WriteBuf(err_buf, err_cap, err_str);
                return -4;
            }
        } else if (effective_gui != 0 && file_type == "bst") {
            fs::path sib = in_fs;
            sib.replace_extension(L".bsd");
            if (fs::is_regular_file(sib, ec)) {
                ReadUtf8File(sib, bsd_content, err_str);
            }
        }

        // 1) Boost IR üretimi (Compiler.dll)
        std::string ir_text;
        if (!CompileSourceToIr(sanitized_src, file_type, runtime_bin_dir, ir_text, err_str)) {
            WriteBuf(err_buf, err_cap, err_str);
            return -5;
        }

        // 2) Çıktı yolu ve runtime_bin_dir çözümlemesi
        fs::path target_fs;
        if (out_path != nullptr && out_path[0] != '\0') {
            target_fs = fs::absolute(ToFsPath(out_path), ec);
        } else {
            target_fs = fs::absolute(in_fs, ec);
            if (emit_mode == 0) target_fs.replace_extension(L".bib");
            else if (emit_mode == 1) target_fs.replace_extension(L".exe");
            else if (emit_mode == 2) target_fs.replace_extension(L".dll");
            else target_fs = target_fs.parent_path();
        }

        std::string resolved_runtime;
        if (runtime_bin_dir != nullptr && runtime_bin_dir[0] != '\0') {
            resolved_runtime = runtime_bin_dir;
        } else {
            const fs::path self_dir = GetSelfDir();
            if (!self_dir.empty()) {
                resolved_runtime = FsPathToUtf8(self_dir);
            }
        }
        const char* rt_ptr = resolved_runtime.empty() ? nullptr : resolved_runtime.c_str();
        const char* bsd_ptr = bsd_content.empty() ? nullptr : bsd_content.c_str();
        const int32_t default_arch = LoadDefaultArchFromIni(rt_ptr);

        std::ostringstream log_ss;
        const std::string target_utf8 = FsPathToUtf8(target_fs);
        std::array<char, 4096u> local_err{};

        if (emit_mode == 0) {
            // BIB v2 modu: bib.dll -> exe.dll
            if (target_fs.has_parent_path()) {
                fs::create_directories(target_fs.parent_path(), ec);
            }
            int32_t rc = -1;
#if defined(BOOST_STATIC) || defined(BOOST_MONOLITHIC_BUILD)
            rc = boost_bib_pack_v2(
                src_code.c_str(), bsd_ptr, ir_text.c_str(), effective_gui,
                target_utf8.c_str(), local_err.data(), local_err.size()
            );
#else
            ScopedDll bib_dll(LoadBoostDll(L"bib.dll", rt_ptr));
            if (bib_dll.Get() != nullptr) {
                using PackFn = int32_t (*)(const char*, const char*, const char*, int32_t, const char*, char*, size_t);
                const auto fn = reinterpret_cast<PackFn>(GetProcAddress(bib_dll.Get(), "boost_bib_pack_v2"));
                if (fn != nullptr) {
                    rc = fn(src_code.c_str(), bsd_ptr, ir_text.c_str(), effective_gui,
                            target_utf8.c_str(), local_err.data(), local_err.size());
                }
            }
            if (rc != 0 && local_err[0] == '\0') {
                ScopedDll exe_dll(LoadBoostDll(L"exe.dll", rt_ptr));
                if (exe_dll.Get() != nullptr) {
                    using EmitBibFn = int32_t (*)(const char*, const char*, const char*, int32_t, const char*, char*, size_t);
                    const auto fn = reinterpret_cast<EmitBibFn>(GetProcAddress(exe_dll.Get(), "boost_native_emit_bib"));
                    if (fn != nullptr) {
                        rc = fn(src_code.c_str(), bsd_ptr, ir_text.c_str(), effective_gui,
                                target_utf8.c_str(), local_err.data(), local_err.size());
                    }
                }
            }
#endif
            if (rc != 0) {
                WriteBuf(err_buf, err_cap, local_err[0] != '\0' ? local_err.data() : "BIB paketlemesi başarısız.");
                return -6;
            }
            log_ss << "[bibcompiler] MODE=BIB OUTPUT=" << target_utf8 << "\n";
        } else if (emit_mode == 1 || emit_mode == 2) {
            // EXE veya DLL yerel PE64 modu (sıfır cl.exe)
            if (target_fs.has_parent_path()) {
                fs::create_directories(target_fs.parent_path(), ec);
            }
            int32_t rc = -1;
#if defined(BOOST_STATIC) || defined(BOOST_MONOLITHIC_BUILD)
            if (emit_mode == 1) {
                rc = boost_native_emit_exe(
                    src_code.c_str(), bsd_ptr, ir_text.c_str(), effective_gui,
                    target_utf8.c_str(), rt_ptr, local_err.data(), local_err.size()
                );
            } else {
                rc = boost_native_emit_dll(
                    src_code.c_str(), bsd_ptr, ir_text.c_str(),
                    target_utf8.c_str(), rt_ptr, local_err.data(), local_err.size()
                );
            }
#else
            ScopedDll exe_dll(LoadBoostDll(L"exe.dll", rt_ptr));
            if (exe_dll.Get() == nullptr) {
                WriteBuf(err_buf, err_cap, "Yerel PE64 üreticisi exe.dll yüklenemedi.");
                return -7;
            }
            if (emit_mode == 1) {
                using EmitExeFn = int32_t (*)(const char*, const char*, const char*, int32_t, const char*, const char*, char*, size_t);
                const auto fn = reinterpret_cast<EmitExeFn>(GetProcAddress(exe_dll.Get(), "boost_native_emit_exe"));
                if (fn == nullptr) {
                    WriteBuf(err_buf, err_cap, "exe.dll içinde boost_native_emit_exe bulunamadı.");
                    return -7;
                }
                rc = fn(src_code.c_str(), bsd_ptr, ir_text.c_str(), effective_gui,
                        target_utf8.c_str(), rt_ptr, local_err.data(), local_err.size());
            } else {
                using EmitDllFn = int32_t (*)(const char*, const char*, const char*, const char*, const char*, char*, size_t);
                const auto fn = reinterpret_cast<EmitDllFn>(GetProcAddress(exe_dll.Get(), "boost_native_emit_dll"));
                if (fn == nullptr) {
                    WriteBuf(err_buf, err_cap, "exe.dll içinde boost_native_emit_dll bulunamadı.");
                    return -7;
                }
                rc = fn(src_code.c_str(), bsd_ptr, ir_text.c_str(),
                        target_utf8.c_str(), rt_ptr, local_err.data(), local_err.size());
            }
#endif
            if (rc != 0) {
                WriteBuf(err_buf, err_cap, local_err[0] != '\0' ? local_err.data() : "Yerel PE64 üretimi başarısız.");
                return -8;
            }

            // Üretilen EXE/DLL yanına uzantısız BCFMLZU (_bin_, _hash_, w11) paketi yazılır.
            const fs::path pkg_dir = target_fs.parent_path().empty() ? fs::current_path(ec) : target_fs.parent_path();
            const std::string pkg_dir_utf8 = FsPathToUtf8(pkg_dir);
            if (!EmitBcfmlzuPackage(ir_text, target_utf8.c_str(), pkg_dir_utf8, default_arch, rt_ptr, err_str)) {
                WriteBuf(err_buf, err_cap, err_str);
                return -9;
            }
            log_ss << "[bibcompiler] MODE=" << (emit_mode == 1 ? "EXE" : "DLL")
                   << " OUTPUT=" << target_utf8
                   << " BCFMLZU_DIR=" << pkg_dir_utf8 << "\n";
        } else {
            // emit_mode == 3: Doğrudan BCFMLZU paketi (_bin_, _hash_, w11)
            fs::path pkg_dir = target_fs;
            if (pkg_dir.has_extension()) {
                pkg_dir = pkg_dir.parent_path();
            }
            if (pkg_dir.empty()) {
                pkg_dir = fs::current_path(ec);
            }
            const std::string pkg_dir_utf8 = FsPathToUtf8(pkg_dir);
            if (!EmitBcfmlzuPackage(ir_text, nullptr, pkg_dir_utf8, default_arch, rt_ptr, err_str)) {
                WriteBuf(err_buf, err_cap, err_str);
                return -9;
            }
            log_ss << "[bibcompiler] MODE=BCFMLZU OUTPUT_DIR=" << pkg_dir_utf8 << "\n";
        }

        LARGE_INTEGER t1{};
        QueryPerformanceCounter(&t1);
        const double ms = (freq.QuadPart > 0)
            ? (static_cast<double>(t1.QuadPart - t0.QuadPart) * 1000.0 / static_cast<double>(freq.QuadPart))
            : 0.0;
        char ms_buf[32]{};
        std::snprintf(ms_buf, sizeof(ms_buf), "%.2f", ms);
        log_ss << "[bibcompiler] ELAPSED_MS=" << ms_buf << " GUI=" << effective_gui << "\n";
        WriteBuf(out_log, log_cap, log_ss.str());
        return 0;
    } catch (const std::exception& ex) {
        WriteBuf(err_buf, err_cap, ex.what());
        return -99;
    } catch (...) {
        WriteBuf(err_buf, err_cap, "bibcompiler.dll içinde beklenmeyen iç hata.");
        return -99;
    }
}

const char* boost_bibcomp_version(void) {
    return kBibCompVersion;
}

BOOST_EXTERN_C_END
