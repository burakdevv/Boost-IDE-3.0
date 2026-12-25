/**
 * @file    cmp_all_main.cpp
 * @module  Boost.CLI (cmp-all.exe)
 * @purpose Verilen proje dizinindeki (varsayılan `.`) tüm `.bst`, `.bsd`, `.bsa` ve `.bscx`
 *          dosyalarını deterministik sırayla tarar; `BCFMLZU.ini` yapılandırmasını okur ve
 *          sıfır-cl.exe yerel hat üzerinden (`bibcompiler.dll` / `exe.dll` + `BCFMLZU.dll` +
 *          `hash-bcfmlzu.dll`) `.bst` dosyalarını yerel PE64 `.exe` + `boostcode.bib` +
 *          `_bin_`/`_hash_`/`w11` paketine, diğer türleri ise doğrulanmış C++20 şema
 *          başlıklarına derleyip toplu özet raporlar.
 *          Bağımlılıklar: boost_compiler.h, boost_bcfmlzu.h, boost_bib_engine.h,
 *          boost_native_pe.h, boost_hash_bcfmlzu.h, boost_mym.h, boost_utf.h, Win32 API.
 */
#ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
  #define NOMINMAX
#endif

#include "boost_bcfmlzu.h"
#include "boost_bib_engine.h"
#include "boost_compiler.h"
#include "boost_hash_bcfmlzu.h"
#include "boost_mym.h"
#include "boost_native_pe.h"
#include "boost_utf.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace {

namespace fs = std::filesystem;

/// @brief `cmp-all.exe` komut satırı çalışma seçenekleri.
struct BatchOptions {
    std::string root_dir = ".";
    std::string output_root;
    bool gui_subsystem = false;
    bool show_help = false;
};

/// @brief Tekil kaynak dosya derleme sonucunu toplu özet tablosu için taşır.
struct FileBuildRecord {
    std::string relative_source;
    std::string file_type;
    std::string output_artifact;
    std::string error_message;
    int64_t elapsed_ms = 0;
    bool success = false;
};

/// @brief Dinamik DLL tutamacını kapsam çıkışında deterministik kapatan RAII sarmalayıcı.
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

/// @brief ASCII metni küçük harfe çevirir.
std::string ToLowerAscii(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return text;
}

/// @brief UTF-8 veya yerel ANSI yolunu Windows `std::filesystem::path` biçimine dönüştürür.
fs::path Utf8ToFsPath(std::string_view text) {
    if (text.empty()) {
        return {};
    }
    size_t required = 0u;
    if (boost_utf8_to_utf16(text.data(), text.size(), nullptr, 0u, &required) == BOOST_UTF_OK) {
        std::vector<uint16_t> wide(required + 1u, 0u);
        if (boost_utf8_to_utf16(text.data(), text.size(), wide.data(), wide.size(), &required) == BOOST_UTF_OK) {
            return fs::path(std::wstring(reinterpret_cast<const wchar_t*>(wide.data()), required));
        }
    }
    const int wide_len = MultiByteToWideChar(
        CP_ACP, 0u, text.data(), static_cast<int>(text.size()), nullptr, 0
    );
    if (wide_len > 0) {
        std::wstring wide(static_cast<size_t>(wide_len), L'\0');
        if (MultiByteToWideChar(
                CP_ACP, 0u, text.data(), static_cast<int>(text.size()), wide.data(), wide_len) > 0) {
            return fs::path(wide);
        }
    }
    return fs::path(std::string(text));
}

/// @brief `std::filesystem::path` yolunu UTF.dll ile UTF-8 `std::string` biçimine çevirir.
bool FsPathToUtf8(const fs::path& path_obj, std::string& out_utf8) {
    out_utf8.clear();
    const std::wstring wide = path_obj.wstring();
    const auto* u16 = reinterpret_cast<const uint16_t*>(wide.data());
    size_t required = 0u;
    if (boost_utf16_to_utf8(u16, wide.size(), nullptr, 0u, &required) != BOOST_UTF_OK) {
        return false;
    }
    std::string buf(required + 1u, '\0');
    if (boost_utf16_to_utf8(u16, wide.size(), buf.data(), buf.size(), &required) != BOOST_UTF_OK) {
        return false;
    }
    buf.resize(required);
    out_utf8 = std::move(buf);
    return true;
}

/// @brief Çalışan `cmp-all.exe` dosyasının bulunduğu dizini döndürür.
bool GetExecutableDirectory(fs::path& out_dir) {
    std::wstring buf(32768u, L'\0');
    const DWORD len = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
    if (len == 0u || len >= buf.size()) {
        return false;
    }
    buf.resize(len);
    out_dir = fs::path(buf).parent_path();
    return true;
}

/// @brief Kardeş DLL'i önce `cmp-all.exe` yanından, yoksa arama yolundan yükler.
HMODULE LoadSiblingDll(const wchar_t* name) noexcept {
    fs::path exe_dir;
    if (GetExecutableDirectory(exe_dir)) {
        HMODULE h = LoadLibraryW((exe_dir / name).c_str());
        if (h != nullptr) {
            return h;
        }
    }
    return LoadLibraryW(name);
}

/// @brief `BCFMLZU.ini` dosyasını proje kökünden veya araç yanından yükler.
BoostBcfmlzuConfig LoadBatchBcfmlzuConfig(const fs::path& project_root) {
    BoostBcfmlzuConfig cfg{};
    std::snprintf(cfg.arch, sizeof(cfg.arch), "%s", "x64");
    cfg.zero_unit_verify = 1;
    cfg.strict_hash = 1;
    cfg.win11_mica = 1;
    cfg.emit_bib = 1;
    cfg.optimize_level = 2;

    std::error_code ec;
    std::vector<fs::path> candidates;
    candidates.push_back(project_root / L"BCFMLZU.ini");
    candidates.push_back(fs::current_path(ec) / L"BCFMLZU.ini");
    fs::path exe_dir;
    if (GetExecutableDirectory(exe_dir)) {
        candidates.push_back(exe_dir / L"BCFMLZU.ini");
        candidates.push_back(exe_dir.parent_path() / L"BCFMLZU.ini");
    }
    candidates.push_back(fs::path(L"C:\\Boost\\BCFMLZU.ini"));

    for (const fs::path& p : candidates) {
        ec.clear();
        if (!p.empty() && fs::is_regular_file(p, ec)) {
            std::string utf8;
            if (FsPathToUtf8(p, utf8) && boost_bcfmlzu_load_ini(utf8.c_str(), &cfg) == 0) {
                break;
            }
        }
    }
    return cfg;
}

/// @brief Derleme artığı ve sürüm kontrol klasörlerinin özyinelemeli taramada atlanmasını sağlar.
bool ShouldSkipDirectoryName(std::string_view dir_name) {
    const std::string lower = ToLowerAscii(std::string(dir_name));
    return lower == ".git" ||
           lower == ".vs" ||
           lower == "build" ||
           lower == "build-debug" ||
           lower == "build-release" ||
           lower == "boost_out" ||
           lower == "cmakefiles" ||
           lower == "dist" ||
           lower == "node_modules";
}

/// @brief Dosya uzantısını desteklenen Boost kaynak türüne eşler.
bool ResolveBoostExtension(const fs::path& file_path, std::string& out_type) {
    const std::string ext = ToLowerAscii(file_path.extension().string());
    if (ext == ".bst") { out_type = "bst"; return true; }
    if (ext == ".bsd") { out_type = "bsd"; return true; }
    if (ext == ".bsa") { out_type = "bsa"; return true; }
    if (ext == ".bscx") { out_type = "bscx"; return true; }
    return false;
}

/// @brief Kaynak dosyayı UTF-8 olarak okuyup BOM varsa temizler.
bool ReadFileUtf8(const fs::path& file_path, std::string& out_content, std::string& out_error) {
    out_content.clear();
    std::ifstream ifs(file_path, std::ios::binary);
    if (!ifs.is_open()) {
        out_error = "Dosya okuma için açılamadı.";
        return false;
    }
    std::ostringstream ss;
    ss << ifs.rdbuf();
    if (ifs.bad()) {
        out_error = "Dosya okuma G/Ç hatası.";
        return false;
    }
    out_content = ss.str();

    if (out_content.size() >= 3u &&
        static_cast<unsigned char>(out_content[0]) == 0xEFu &&
        static_cast<unsigned char>(out_content[1]) == 0xBBu &&
        static_cast<unsigned char>(out_content[2]) == 0xBFu) {
        out_content.erase(0u, 3u);
    }

    if (boost_utf8_validate(out_content.data(), out_content.size()) == 0) {
        out_error = "Dosya geçerli UTF-8 kodlamasında değil.";
        return false;
    }
    return true;
}

/// @brief Compiler.dll üzerinden C++20 şema kodu üretir (.bsd/.bsa/.bscx için).
bool CompileToCpp(
    const std::string& source,
    const std::string& file_type,
    std::string& out_cpp,
    std::string& out_error
) {
    out_cpp.clear();
    size_t cap = (source.size() * 6u) + 16384u;
    constexpr size_t kMaxCap = 64u * 1024u * 1024u;
    std::vector<char> err_buf(4096u, '\0');

    while (cap <= kMaxCap) {
        std::vector<char> buf(cap, '\0');
        const int32_t rc = boost_compile_to_cpp(
            source.c_str(), file_type.c_str(), buf.data(), buf.size(), err_buf.data(), err_buf.size()
        );
        if (rc == BOOST_COMPILE_OK) {
            out_cpp.assign(buf.data());
            return true;
        }
        if (rc == BOOST_COMPILE_ERR_BUFFER_TOO_SMALL) {
            cap *= 2u;
            continue;
        }
        out_error = (err_buf[0] != '\0') ? std::string(err_buf.data()) : "C++20 derleme hatası.";
        return false;
    }
    out_error = "C++20 çıktısı 64 MB sınırını aştı.";
    return false;
}

/// @brief Compiler.dll üzerinden Boost IR metni üretir.
bool CompileToIr(
    const std::string& source,
    const std::string& file_type,
    std::string& out_ir,
    std::string& out_error
) {
    out_ir.clear();
    size_t cap = (source.size() * 4u) + 16384u;
    constexpr size_t kMaxCap = 64u * 1024u * 1024u;
    std::vector<char> err_buf(4096u, '\0');

    while (cap <= kMaxCap) {
        std::vector<char> buf(cap, '\0');
        const int32_t rc = boost_compile_to_ir(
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
        out_error = (err_buf[0] != '\0') ? std::string(err_buf.data()) : "IR üretim hatası.";
        return false;
    }
    out_error = "Boost IR çıktısı 64 MB sınırını aştı.";
    return false;
}

/// @brief `cmp-all.exe` kullanım metnini üretir.
std::string FormatUsage() {
    return
        "Boost Sıfır-cl.exe Toplu Proje Derleyicisi (cmp-all.exe) v5.0\n"
        "Kullanım:\n"
        "  cmp-all.exe [proje_dizini] [-o <cikti_dizini>] [--gui]\n"
        "      BCFMLZU.ini yapılandırmasını okur; proje dizinindeki tüm .bst dosyalarını\n"
        "      bibcompiler.dll / exe.dll + BCFMLZU.dll + hash-bcfmlzu.dll ile sıfır-cl.exe\n"
        "      yerel PE64 .exe + boostcode.bib + (_bin_, _hash_, w11) paketine derler.\n"
        "  cmp-all.exe --help\n"
        "      Bu yardım metnini gösterir.\n";
}

/// @brief Komut satırı parametrelerini ayrıştırır.
bool ParseBatchArgs(int argc, char** argv, BatchOptions& out_opts, std::string& out_error) {
    out_opts = BatchOptions{};
    out_error.clear();
    bool positional_set = false;

    for (int i = 1; i < argc; ++i) {
        if (argv[i] == nullptr) {
            continue;
        }
        const std::string_view arg = argv[i];
        if (arg == "-h" || arg == "--help") {
            out_opts.show_help = true;
            return true;
        }
        if (arg == "--gui") {
            out_opts.gui_subsystem = true;
            continue;
        }
        if (arg == "--debug-crt") {
            // Geriye dönük uyumluluk için kabul edilir; sıfır-cl.exe hatta CRT bayrağı gerekmez.
            continue;
        }
        if (arg == "-o" || arg == "--output") {
            if (i + 1 >= argc || argv[i + 1] == nullptr || argv[i + 1][0] == '\0') {
                out_error = "'-o' seçeneği için çıktı dizini bekleniyor.";
                return false;
            }
            out_opts.output_root = argv[++i];
            continue;
        }
        if (!arg.empty() && arg[0] == '-') {
            out_error = "Bilinmeyen seçenek: " + std::string(arg);
            return false;
        }
        if (positional_set) {
            out_error = "Birden fazla proje dizini belirtilemez: " + std::string(arg);
            return false;
        }
        out_opts.root_dir = std::string(arg);
        positional_set = true;
    }
    return true;
}

} // namespace

int main(int argc, char** argv) {
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);

    BatchOptions opts;
    std::string parse_err;
    if (!ParseBatchArgs(argc, argv, opts, parse_err)) {
        std::cerr << "[Boost Toplu Derleme Hatası] " << parse_err << "\n";
        return 1;
    }
    if (opts.show_help) {
        std::cout << FormatUsage();
        return 0;
    }

    std::error_code ec;
    const fs::path root_path = fs::weakly_canonical(Utf8ToFsPath(opts.root_dir), ec);
    if (ec || !fs::exists(root_path, ec) || !fs::is_directory(root_path, ec)) {
        std::cerr << "[Boost Toplu Derleme Hatası] Proje dizini bulunamadı veya klasör değil: "
                  << opts.root_dir << "\n";
        return 1;
    }

    const BoostBcfmlzuConfig bcf_cfg = LoadBatchBcfmlzuConfig(root_path);
    int32_t target_arch = BOOST_ARCH_X64;
    const std::string arch_low = ToLowerAscii(bcf_cfg.arch);
    if (arch_low == "x86") target_arch = BOOST_ARCH_X86;
    else if (arch_low == "w11") target_arch = BOOST_ARCH_W11;

    const fs::path out_root = opts.output_root.empty()
                                  ? (root_path / L"boost_out")
                                  : fs::absolute(Utf8ToFsPath(opts.output_root), ec);
    const fs::path canon_out_root = fs::weakly_canonical(out_root, ec);

    struct DiscoveredFile {
        fs::path full_path;
        fs::path rel_path;
        std::string file_type;
    };
    std::vector<DiscoveredFile> discovered;

    fs::recursive_directory_iterator it(
        root_path, fs::directory_options::skip_permission_denied, ec
    );
    const fs::recursive_directory_iterator end;
    while (!ec && it != end) {
        const fs::path entry_path = it->path();
        if (it->is_directory(ec)) {
            std::string dir_name_utf8;
            FsPathToUtf8(entry_path.filename(), dir_name_utf8);
            const fs::path canon_entry = fs::weakly_canonical(entry_path, ec);
            if (ShouldSkipDirectoryName(dir_name_utf8) ||
                (!canon_out_root.empty() && canon_entry == canon_out_root)) {
                it.disable_recursion_pending();
            }
        } else if (it->is_regular_file(ec)) {
            std::string file_type;
            if (ResolveBoostExtension(entry_path, file_type)) {
                const fs::path rel = fs::relative(entry_path, root_path, ec);
                discovered.push_back(DiscoveredFile{entry_path, rel, std::move(file_type)});
            }
        }
        it.increment(ec);
    }

    std::sort(discovered.begin(), discovered.end(), [](const DiscoveredFile& a, const DiscoveredFile& b) {
        return a.rel_path.wstring() < b.rel_path.wstring();
    });

    std::string root_utf8;
    std::string out_root_utf8;
    FsPathToUtf8(root_path, root_utf8);
    FsPathToUtf8(out_root, out_root_utf8);

    std::cout << "=== Boost Sıfır-cl.exe Toplu Derleme (cmp-all v5.0) ===\n";
    std::cout << "Proje Dizini : " << root_utf8 << "\n";
    std::cout << "Çıktı Dizini : " << out_root_utf8 << "\n";
    std::cout << "BCFMLZU Arch : " << bcf_cfg.arch << " (strict_hash=" << bcf_cfg.strict_hash << ")\n";
    std::cout << "Bulunan Dosya: " << discovered.size() << "\n\n";

    if (discovered.empty()) {
        std::cout << "[Boost Bilgi] Derlenecek .bst, .bsd, .bsa veya .bscx dosyası bulunamadı.\n";
        return 0;
    }

    fs::create_directories(out_root, ec);
    if (ec) {
        std::cerr << "[Boost Hata] Çıktı dizini oluşturulamadı: " << out_root_utf8 << "\n";
        return 1;
    }

    // Çalışma zamanı DLL'leri bir kez yüklenir (sıfır cl.exe yerel derleme).
    fs::path exe_dir;
    std::string runtime_dir_utf8;
    if (GetExecutableDirectory(exe_dir)) {
        FsPathToUtf8(exe_dir, runtime_dir_utf8);
    }
    const char* rt_dir_ptr = runtime_dir_utf8.empty() ? nullptr : runtime_dir_utf8.c_str();

    ScopedDll bibcomp_dll(LoadSiblingDll(L"bibcompiler.dll"));
    ScopedDll exe_dll(LoadSiblingDll(L"exe.dll"));
    ScopedDll hb_dll(LoadSiblingDll(L"hash-bcfmlzu.dll"));

    using BibCompFn = int32_t (*)(const char*, const char*, const char*, int32_t, int32_t, const char*, char*, size_t, char*, size_t);
    using EmitExeFn = int32_t (*)(const char*, const char*, const char*, int32_t, const char*, const char*, char*, size_t);
    using WriteManifestFn = int32_t (*)(const char*, const char*, const char*, char*, size_t);

    const auto bibcomp_fn = bibcomp_dll.Get() != nullptr
        ? reinterpret_cast<BibCompFn>(GetProcAddress(bibcomp_dll.Get(), "boost_bibcomp_compile_source"))
        : nullptr;
    const auto emit_exe_fn = exe_dll.Get() != nullptr
        ? reinterpret_cast<EmitExeFn>(GetProcAddress(exe_dll.Get(), "boost_native_emit_exe"))
        : nullptr;
    const auto hb_write_fn = hb_dll.Get() != nullptr
        ? reinterpret_cast<WriteManifestFn>(GetProcAddress(hb_dll.Get(), "boost_hb_write_hash_manifest"))
        : nullptr;

    std::vector<FileBuildRecord> records;
    records.reserve(discovered.size());

    size_t passed_count = 0u;
    size_t failed_count = 0u;
    size_t exe_count = 0u;
    size_t schema_count = 0u;

    for (const DiscoveredFile& item : discovered) {
        const auto t_start = std::chrono::steady_clock::now();
        FileBuildRecord rec{};
        FsPathToUtf8(item.rel_path, rec.relative_source);
        rec.file_type = item.file_type;

        std::string source_code;
        std::string err;
        if (!ReadFileUtf8(item.full_path, source_code, err)) {
            rec.error_message = err;
        } else if (item.file_type == "bst") {
            const fs::path target_dir = out_root / item.rel_path.parent_path();
            fs::create_directories(target_dir, ec);
            const fs::path target_exe = target_dir / (item.rel_path.stem().wstring() + L".exe");

            std::string src_utf8;
            std::string exe_utf8;
            std::string dir_utf8;
            FsPathToUtf8(item.full_path, src_utf8);
            FsPathToUtf8(target_exe, exe_utf8);
            FsPathToUtf8(target_dir, dir_utf8);

            if (bibcomp_fn != nullptr) {
                std::array<char, 4096u> log_buf{};
                std::array<char, 4096u> err_buf{};
                const int32_t rc = bibcomp_fn(
                    src_utf8.c_str(), nullptr, exe_utf8.c_str(), 1,
                    opts.gui_subsystem ? 1 : 0, rt_dir_ptr,
                    log_buf.data(), log_buf.size(), err_buf.data(), err_buf.size()
                );
                if (rc != 0) {
                    rec.error_message = err_buf[0] != '\0' ? std::string(err_buf.data()) : "bibcompiler.dll derleme hatası.";
                } else {
                    if (hb_write_fn != nullptr) {
                        std::string hash_utf8;
                        std::string bin_utf8;
                        FsPathToUtf8(target_dir / L"_hash_", hash_utf8);
                        FsPathToUtf8(target_dir / L"_bin_", bin_utf8);
                        std::array<char, 1024u> hb_err{};
                        hb_write_fn(hash_utf8.c_str(), bin_utf8.c_str(), exe_utf8.c_str(), hb_err.data(), hb_err.size());
                    }
                    rec.success = true;
                    rec.output_artifact = exe_utf8 + " + boostcode.bib + (_bin_, _hash_, w11)";
                    ++exe_count;
                }
            } else if (emit_exe_fn != nullptr) {
                std::string ir_code;
                if (!CompileToIr(source_code, item.file_type, ir_code, err)) {
                    rec.error_message = "IR üretimi: " + err;
                } else {
                    std::array<char, 4096u> exe_err{};
                    const int32_t exe_rc = emit_exe_fn(
                        source_code.c_str(), nullptr, ir_code.c_str(),
                        opts.gui_subsystem ? 1 : 0, exe_utf8.c_str(), rt_dir_ptr,
                        exe_err.data(), exe_err.size()
                    );
                    if (exe_rc != 0) {
                        rec.error_message = exe_err[0] != '\0' ? std::string(exe_err.data()) : "exe.dll yerel PE64 hatası.";
                    } else {
                        std::array<char, 2048u> pkg_err{};
                        const int32_t pkg_rc = boost_bcfmlzu_emit_package(
                            ir_code.c_str(), exe_utf8.c_str(), dir_utf8.c_str(),
                            target_arch, pkg_err.data(), pkg_err.size()
                        );
                        if (pkg_rc != 0) {
                            rec.error_message = pkg_err[0] != '\0' ? std::string(pkg_err.data()) : "BCFMLZU paketleme hatası.";
                        } else {
                            if (hb_write_fn != nullptr) {
                                std::string hash_utf8;
                                std::string bin_utf8;
                                FsPathToUtf8(target_dir / L"_hash_", hash_utf8);
                                FsPathToUtf8(target_dir / L"_bin_", bin_utf8);
                                std::array<char, 1024u> hb_err{};
                                hb_write_fn(hash_utf8.c_str(), bin_utf8.c_str(), exe_utf8.c_str(), hb_err.data(), hb_err.size());
                            }
                            rec.success = true;
                            rec.output_artifact = exe_utf8 + " + boostcode.bib + (_bin_, _hash_, w11)";
                            ++exe_count;
                        }
                    }
                }
            } else {
                rec.error_message = "Sıfır-cl.exe derleyicisi (bibcompiler.dll veya exe.dll) bulunamadı.";
            }
        } else {
            // .bsd, .bsa, .bscx -> doğrulanmış C++20 şema başlığı (.hpp)
            std::string cpp_code;
            if (!CompileToCpp(source_code, item.file_type, cpp_code, err)) {
                rec.error_message = "C++20 şema üretimi: " + err;
            } else {
                const fs::path target_dir = out_root / item.rel_path.parent_path();
                fs::create_directories(target_dir, ec);
                const std::wstring schema_name =
                    item.rel_path.stem().wstring() + L"." +
                    Utf8ToFsPath(item.file_type).wstring() + L".hpp";
                const fs::path target_hpp = target_dir / schema_name;

                std::ofstream ofs(target_hpp, std::ios::binary | std::ios::trunc);
                if (!ofs.is_open()) {
                    rec.error_message = "C++20 şema başlığı yazılamadı.";
                } else {
                    ofs.write(cpp_code.data(), static_cast<std::streamsize>(cpp_code.size()));
                    ofs.flush();
                    if (!ofs.good()) {
                        rec.error_message = "C++20 şema başlığına yazma G/Ç hatası.";
                    } else {
                        rec.success = true;
                        FsPathToUtf8(target_hpp, rec.output_artifact);
                        ++schema_count;
                    }
                }
            }
        }

        const auto t_end = std::chrono::steady_clock::now();
        rec.elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(t_end - t_start).count();

        if (rec.success) {
            ++passed_count;
            std::cout << "[GEÇTİ] (" << rec.file_type << ", " << rec.elapsed_ms << " ms) "
                      << rec.relative_source << " -> " << rec.output_artifact << "\n";
        } else {
            ++failed_count;
            std::cerr << "[HATA ] (" << rec.file_type << ", " << rec.elapsed_ms << " ms) "
                      << rec.relative_source << " : " << rec.error_message << "\n";
        }
        records.push_back(std::move(rec));
    }

    BoostMymStats mem_stats{};
    boost_mym_get_stats(&mem_stats);

    std::cout << "\n=== Toplu Derleme Özeti ===\n";
    std::cout << "Toplam Dosya             : " << records.size() << "\n";
    std::cout << "Başarılı                 : " << passed_count << "\n";
    std::cout << "Hatalı                   : " << failed_count << "\n";
    std::cout << "Üretilen PE64 EXE+BCFMLZU: " << exe_count << "\n";
    std::cout << "Doğrulanan C++20 Şeması  : " << schema_count << "\n";
    std::cout << "_mym.dll Aktif Arena/Bayt: " << mem_stats.active_arenas
              << " / " << mem_stats.active_bytes_allocated << "\n";

    return (failed_count == 0u) ? 0 : 1;
}
