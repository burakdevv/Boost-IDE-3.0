/**
 * @file    main.cpp
 * @module  Boost.CLI (cmp.exe)
 * @purpose Boost komut satırı derleyicisinin giriş noktası ve orkestrasyon katmanıdır:
 *          Varsayılan derlemede C++'a çevirmeden ve cl.exe çağırmadan doğrudan
 *          `Compiler.dll` (`boost_compile_to_ir`), `exe.dll` (`boost_native_emit_exe`,
 *          `boost_native_emit_dll`, `boost_native_emit_bib`, `boost_native_inspect_bib`)
 *          ve `bcfmlzu.dll` (`boost_bcfmlzu_emit_package`, `boost_bcfmlzu_inspect`)
 *          üzerinden yerel PE64 `.exe`/`.dll`, `boostcode.bib`, çalışma zamanı DLL'leri
 *          ve `_bin_`/`_hash_`/`w11` üretir. `--emit-cpp` ve `--inspect-bcfmlzu`
 *          geriye dönük uyumluluk için eksiksiz korunur.
 *          Bağımlılıklar: boost_compiler.h, boost_native_pe.h, boost_wgui.h,
 *          boost_bcfmlzu.h, boost_mym.h, boost_utf.h, cli_options.hpp, <windows.h>.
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
#include "boost_cross.h"
#include "boost_hash_bcfmlzu.h"
#include "boost_mym.h"
#include "boost_native_pe.h"
#include "boost_utf.h"
#include "boost_wgui.h"
#include "cli_options.hpp"

#include <windows.h>

#include <algorithm>
#include <array>
#include <cctype>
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

/// @brief UTF-8 veya yerel Windows ANSI dosya yolunu güvenli biçimde `std::filesystem::path` nesnesine çevirir.
fs::path Utf8ToFsPath(std::string_view input_path) {
    if (input_path.empty()) {
        return {};
    }

    // Öncelik her zaman UTF.dll üzerinden RFC 3629 UTF-8 -> UTF-16 dönüşümüdür.
    size_t required = 0u;
    if (boost_utf8_to_utf16(input_path.data(), input_path.size(), nullptr, 0u, &required) == BOOST_UTF_OK) {
        std::vector<uint16_t> wide(required + 1u, 0u);
        if (boost_utf8_to_utf16(input_path.data(), input_path.size(), wide.data(), wide.size(), &required) == BOOST_UTF_OK) {
            return fs::path(std::wstring(reinterpret_cast<const wchar_t*>(wide.data()), required));
        }
    }

    // Türkçe cp1254 komut satırından gelen UTF-8 dışı argümanlar için Win32 CP_ACP geri dönüşü uygulanır.
    const int wide_len = MultiByteToWideChar(
        CP_ACP,
        0u,
        input_path.data(),
        static_cast<int>(input_path.size()),
        nullptr,
        0
    );
    if (wide_len > 0) {
        std::wstring wide(static_cast<size_t>(wide_len), L'\0');
        if (MultiByteToWideChar(
                CP_ACP,
                0u,
                input_path.data(),
                static_cast<int>(input_path.size()),
                wide.data(),
                wide_len) > 0) {
            return fs::path(wide);
        }
    }
    return fs::path(std::string(input_path));
}

/// @brief `std::filesystem::path` yolunu UTF.dll üzerinden null-sonlandırmalı UTF-8 metnine çevirir.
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

/// @brief Çalışan `cmp.exe` ikilisinin bulunduğu klasörü Windows API ile çözümler.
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

/// @brief Girdi dosyasını ikili kipte okur, UTF-8 BOM varsa temizler ve UTF.dll ile doğrular.
bool ReadFileUtf8(const std::string& path, std::string& out_content, std::string& out_error) {
    out_content.clear();
    const fs::path fs_path = Utf8ToFsPath(path);
    std::ifstream ifs(fs_path, std::ios::binary);
    if (!ifs.is_open()) {
        out_error = "Girdi dosyası açılamadı: " + path;
        return false;
    }

    std::ostringstream ss;
    ss << ifs.rdbuf();
    if (ifs.bad()) {
        out_error = "Girdi dosyası okunurken G/Ç hatası oluştu: " + path;
        return false;
    }
    out_content = ss.str();

    // UTF-8 BOM (EF BB BF) varsa derleyici tarayıcısına (lexer) tertemiz metin verilir.
    if (out_content.size() >= 3u &&
        static_cast<unsigned char>(out_content[0]) == 0xEFu &&
        static_cast<unsigned char>(out_content[1]) == 0xBBu &&
        static_cast<unsigned char>(out_content[2]) == 0xBFu) {
        out_content.erase(0u, 3u);
    }

    if (boost_utf8_validate(out_content.data(), out_content.size()) == 0) {
        out_error = "Girdi dosyası geçerli UTF-8 kodlamasında değil: " + path;
        return false;
    }
    return true;
}

/// @brief Dinamik yüklenen Windows DLL modülünü kapsam sonunda deterministik serbest bırakan RAII sarmalayıcı.
class ScopedDllHandle {
public:
    explicit ScopedDllHandle(HMODULE mod = nullptr) noexcept : m_mod(mod) {}
    ~ScopedDllHandle() noexcept {
        if (m_mod != nullptr) {
            FreeLibrary(m_mod);
        }
    }

    ScopedDllHandle(const ScopedDllHandle&) = delete;
    ScopedDllHandle& operator=(const ScopedDllHandle&) = delete;

    void Reset(HMODULE mod = nullptr) noexcept {
        if (m_mod != nullptr) {
            FreeLibrary(m_mod);
        }
        m_mod = mod;
    }

    HMODULE Get() const noexcept { return m_mod; }

private:
    HMODULE m_mod;
};

#if !defined(BOOST_STATIC) && !defined(BOOST_MONOLITHIC_BUILD)
/**
 * @brief  Yerel PE64/BIB üretici modülü olan `exe.dll` kütüphanesini önce `cmp.exe`
 *         yanından, bulunamazsa standart DLL arama yolundan yükler.
 * @param  out_dll   Yüklenen modülün RAII sarmalayıcısı.
 * @param  out_error Yükleme başarısızsa açıklayıcı UTF-8 hata mesajı.
 * @return Yükleme başarılıysa true, aksi halde false.
 */
bool LoadNativePeDll(ScopedDllHandle& out_dll, std::string& out_error) {
    out_dll.Reset();
    HMODULE raw_dll = nullptr;
    fs::path exe_dir;
    if (GetExecutableDirectory(exe_dir)) {
        const fs::path local_dll = exe_dir / L"exe.dll";
        raw_dll = LoadLibraryW(local_dll.c_str());
    }
    if (raw_dll == nullptr) {
        raw_dll = LoadLibraryW(L"exe.dll");
    }
    if (raw_dll == nullptr) {
        out_error = "Yerel PE64 üreticisi `exe.dll` yüklenemedi (DLL eksik veya uyumsuz; Win32 kod: " +
                    std::to_string(GetLastError()) + ").";
        return false;
    }
    out_dll.Reset(raw_dll);
    return true;
}
#endif

/**
 * @brief  `exe.dll` `boost_native_emit_exe` C-ABI çağrısını statik/monolitik veya dinamik
 *         DLL kipinde yürüterek sıfır cl.exe ile doğrudan PE64 `.exe` + `boostcode.bib` üretir.
 */
bool InvokeNativeEmitExe(
    const std::string& bst_source,
    const char* bsd_source_opt,
    const std::string& ir_text,
    int32_t is_gui,
    const std::string& out_exe_path,
    const char* runtime_bin_dir,
    std::string& out_error
) {
    out_error.clear();
    std::array<char, 4096u> err_buf{};
    int32_t rc = -1;

#if defined(BOOST_STATIC) || defined(BOOST_MONOLITHIC_BUILD)
    rc = boost_native_emit_exe(
        bst_source.c_str(),
        bsd_source_opt,
        ir_text.c_str(),
        is_gui,
        out_exe_path.c_str(),
        runtime_bin_dir,
        err_buf.data(),
        err_buf.size()
    );
#else
    using EmitExeFn = int32_t (*)(
        const char*, const char*, const char*, int32_t,
        const char*, const char*, char*, size_t
    );
    ScopedDllHandle exe_dll;
    if (!LoadNativePeDll(exe_dll, out_error)) {
        return false;
    }
    const auto fn = reinterpret_cast<EmitExeFn>(GetProcAddress(exe_dll.Get(), "boost_native_emit_exe"));
    if (fn == nullptr) {
        out_error = "`exe.dll` içinde `boost_native_emit_exe` C-ABI giriş noktası bulunamadı.";
        return false;
    }
    rc = fn(
        bst_source.c_str(),
        bsd_source_opt,
        ir_text.c_str(),
        is_gui,
        out_exe_path.c_str(),
        runtime_bin_dir,
        err_buf.data(),
        err_buf.size()
    );
#endif

    if (rc != 0) {
        out_error = (err_buf[0] != '\0')
            ? std::string(err_buf.data())
            : ("exe.dll yerel PE64 .exe üretiminde hata döndürdü (kod: " + std::to_string(rc) + ").");
        return false;
    }
    return true;
}

/**
 * @brief  `exe.dll` `boost_native_emit_dll` C-ABI çağrısını yürüterek sıfır cl.exe ile
 *         doğrudan PE64 `.dll` + `boostcode.bib` üretir.
 */
bool InvokeNativeEmitDll(
    const std::string& bst_source,
    const char* bsd_source_opt,
    const std::string& ir_text,
    const std::string& out_dll_path,
    const char* runtime_bin_dir,
    std::string& out_error
) {
    out_error.clear();
    std::array<char, 4096u> err_buf{};
    int32_t rc = -1;

#if defined(BOOST_STATIC) || defined(BOOST_MONOLITHIC_BUILD)
    rc = boost_native_emit_dll(
        bst_source.c_str(),
        bsd_source_opt,
        ir_text.c_str(),
        out_dll_path.c_str(),
        runtime_bin_dir,
        err_buf.data(),
        err_buf.size()
    );
#else
    using EmitDllFn = int32_t (*)(
        const char*, const char*, const char*,
        const char*, const char*, char*, size_t
    );
    ScopedDllHandle exe_dll;
    if (!LoadNativePeDll(exe_dll, out_error)) {
        return false;
    }
    const auto fn = reinterpret_cast<EmitDllFn>(GetProcAddress(exe_dll.Get(), "boost_native_emit_dll"));
    if (fn == nullptr) {
        out_error = "`exe.dll` içinde `boost_native_emit_dll` C-ABI giriş noktası bulunamadı.";
        return false;
    }
    rc = fn(
        bst_source.c_str(),
        bsd_source_opt,
        ir_text.c_str(),
        out_dll_path.c_str(),
        runtime_bin_dir,
        err_buf.data(),
        err_buf.size()
    );
#endif

    if (rc != 0) {
        out_error = (err_buf[0] != '\0')
            ? std::string(err_buf.data())
            : ("exe.dll yerel PE64 .dll üretiminde hata döndürdü (kod: " + std::to_string(rc) + ").");
        return false;
    }
    return true;
}

/**
 * @brief  `exe.dll` `boost_native_emit_bib` C-ABI çağrısını yürüterek BOOSTBIB2 `.bib`
 *         ikili paketini doğrudan diske yazar.
 */
bool InvokeNativeEmitBib(
    const std::string& bst_source,
    const char* bsd_source_opt,
    const std::string& ir_text,
    int32_t is_gui,
    const std::string& out_bib_path,
    std::string& out_error
) {
    out_error.clear();
    std::array<char, 4096u> err_buf{};
    int32_t rc = -1;

#if defined(BOOST_STATIC) || defined(BOOST_MONOLITHIC_BUILD)
    rc = boost_native_emit_bib(
        bst_source.c_str(),
        bsd_source_opt,
        ir_text.c_str(),
        is_gui,
        out_bib_path.c_str(),
        err_buf.data(),
        err_buf.size()
    );
#else
    using EmitBibFn = int32_t (*)(
        const char*, const char*, const char*, int32_t,
        const char*, char*, size_t
    );
    ScopedDllHandle exe_dll;
    if (!LoadNativePeDll(exe_dll, out_error)) {
        return false;
    }
    const auto fn = reinterpret_cast<EmitBibFn>(GetProcAddress(exe_dll.Get(), "boost_native_emit_bib"));
    if (fn == nullptr) {
        out_error = "`exe.dll` içinde `boost_native_emit_bib` C-ABI giriş noktası bulunamadı.";
        return false;
    }
    rc = fn(
        bst_source.c_str(),
        bsd_source_opt,
        ir_text.c_str(),
        is_gui,
        out_bib_path.c_str(),
        err_buf.data(),
        err_buf.size()
    );
#endif

    if (rc != 0) {
        out_error = (err_buf[0] != '\0')
            ? std::string(err_buf.data())
            : ("exe.dll .bib paket üretiminde hata döndürdü (kod: " + std::to_string(rc) + ").");
        return false;
    }
    return true;
}

/**
 * @brief  `exe.dll` `boost_native_inspect_bib` C-ABI çağrısını yürüterek bir `.bib`
 *         paketinin BOOSTBIB2 başlık, Zero-Unit, makine kodu, CRC-64 ve SHA-256 bilgilerini okur.
 */
bool InvokeNativeInspectBib(
    const std::string& bib_path,
    BoostBibInspectInfo& out_info,
    std::string& out_error
) {
    out_info = BoostBibInspectInfo{};
    out_error.clear();
    std::array<char, 4096u> err_buf{};
    int32_t rc = -1;

#if defined(BOOST_STATIC) || defined(BOOST_MONOLITHIC_BUILD)
    rc = boost_native_inspect_bib(
        bib_path.c_str(),
        &out_info,
        err_buf.data(),
        err_buf.size()
    );
#else
    using InspectBibFn = int32_t (*)(
        const char*, BoostBibInspectInfo*, char*, size_t
    );
    ScopedDllHandle exe_dll;
    if (!LoadNativePeDll(exe_dll, out_error)) {
        return false;
    }
    const auto fn = reinterpret_cast<InspectBibFn>(GetProcAddress(exe_dll.Get(), "boost_native_inspect_bib"));
    if (fn == nullptr) {
        out_error = "`exe.dll` içinde `boost_native_inspect_bib` C-ABI giriş noktası bulunamadı.";
        return false;
    }
    rc = fn(
        bib_path.c_str(),
        &out_info,
        err_buf.data(),
        err_buf.size()
    );
#endif

    if (rc != 0) {
        out_error = (err_buf[0] != '\0')
            ? std::string(err_buf.data())
            : ("exe.dll .bib paketini çözümleyemedi (kod: " + std::to_string(rc) + ").");
        return false;
    }
    return true;
}

/**
 * @brief  `BoostCrossTarget.dll` üzerinden Linux ELF64 veya macOS Mach-O64 ikilisi üretir.
 */
bool InvokeCrossEmitTarget(
    const std::vector<uint8_t>& bib_bytes,
    bool is_macos,
    const std::string& out_binary_path,
    std::string& out_error
) {
    out_error.clear();
    if (bib_bytes.empty()) {
        out_error = "Çapraz platform hedefi için boş boostcode.bib verisi kullanılamaz.";
        return false;
    }
    std::array<char, 4096u> err_buf{};
    int32_t rc = -1;

#if defined(BOOST_STATIC) || defined(BOOST_MONOLITHIC_BUILD)
    rc = is_macos
        ? boost_cross_emit_macos_macho64(
              bib_bytes.data(), bib_bytes.size(), out_binary_path.c_str(), err_buf.data(), err_buf.size())
        : boost_cross_emit_linux_elf64(
              bib_bytes.data(), bib_bytes.size(), out_binary_path.c_str(), err_buf.data(), err_buf.size());
#else
    using CrossEmitFn = int32_t (*)(const uint8_t*, size_t, const char*, char*, size_t);
    HMODULE raw_dll = nullptr;
    fs::path exe_dir;
    if (GetExecutableDirectory(exe_dir)) {
        raw_dll = LoadLibraryW((exe_dir / L"BoostCrossTarget.dll").c_str());
    }
    if (raw_dll == nullptr) {
        raw_dll = LoadLibraryW(L"BoostCrossTarget.dll");
    }
    if (raw_dll == nullptr) {
        out_error = "Çapraz platform üreticisi `BoostCrossTarget.dll` yüklenemedi (Win32 kod: " +
                    std::to_string(GetLastError()) + ").";
        return false;
    }
    ScopedDllHandle cross_dll(raw_dll);
    const char* sym_name = is_macos ? "boost_cross_emit_macos_macho64" : "boost_cross_emit_linux_elf64";
    const auto fn = reinterpret_cast<CrossEmitFn>(GetProcAddress(cross_dll.Get(), sym_name));
    if (fn == nullptr) {
        out_error = std::string("`BoostCrossTarget.dll` içinde `") + sym_name + "` bulunamadı.";
        return false;
    }
    rc = fn(bib_bytes.data(), bib_bytes.size(), out_binary_path.c_str(), err_buf.data(), err_buf.size());
#endif

    if (rc != 0) {
        out_error = (err_buf[0] != '\0')
            ? std::string(err_buf.data())
            : ("BoostCrossTarget.dll ikili üretiminde hata döndürdü (kod: " + std::to_string(rc) + ").");
        return false;
    }
    return true;
}

/// @brief QueryPerformanceCounter ile iki zaman damgası arasındaki süreyi milisaniye olarak hesaplar.
double ElapsedMilliseconds(LARGE_INTEGER start, LARGE_INTEGER end, LARGE_INTEGER freq) noexcept {
    if (freq.QuadPart <= 0) {
        return 0.0;
    }
    return (static_cast<double>(end.QuadPart - start.QuadPart) * 1000.0) /
           static_cast<double>(freq.QuadPart);
}

/// @brief ASCII karakter dizisini büyük/küçük harf duyarsız karşılaştırmalar için küçük harfe çevirir.
std::string ToLowerAscii(std::string_view text) {
    std::string result(text);
    std::transform(result.begin(), result.end(), result.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return result;
}

/// @brief Metnin belirtilen sonek (suffix) ile büyük/küçük harf duyarsız bitip bitmediğini denetler.
bool EndsWithInsensitive(std::string_view text, std::string_view suffix) {
    if (text.size() < suffix.size()) {
        return false;
    }
    const std::string_view tail = text.substr(text.size() - suffix.size());
    return ToLowerAscii(tail) == ToLowerAscii(suffix);
}

/**
 * @brief  `.bst` kaynağı içinde `use "dosya.bsd"` direktifini tarar; ilk bulunan `.bsd`
 *         yolunu çıkarır ve `Compiler.dll` IR/C++ ayrıştırıcısının hata vermemesi için
 *         satır numaralarını koruyarak `use "...bsd"` satırlarını boş satıra dönüştürür.
 * @param  bst_source        Orijinal UTF-8 `.bst` kaynak metni.
 * @param  out_bsd_ref       Bulunan `.bsd` yolu (tırnaklar soyulmuş; yoksa boş).
 * @param  out_sanitized_bst `use "...bsd"` satırları temizlenmiş `.bst` metni.
 * @return En az bir `use "...bsd"` satırı tespit edildiyse true, aksi halde false.
 */
bool ExtractUseBsdDirective(
    const std::string& bst_source,
    std::string& out_bsd_ref,
    std::string& out_sanitized_bst
) {
    out_bsd_ref.clear();
    out_sanitized_bst.clear();
    out_sanitized_bst.reserve(bst_source.size());

    bool found_any = false;
    size_t pos = 0u;
    while (pos <= bst_source.size()) {
        const size_t nl = bst_source.find('\n', pos);
        const bool has_nl = (nl != std::string::npos);
        const size_t line_end = has_nl ? nl : bst_source.size();

        std::string_view raw_line(bst_source.data() + pos, line_end - pos);
        std::string_view clean_line = raw_line;
        if (!clean_line.empty() && clean_line.back() == '\r') {
            clean_line.remove_suffix(1u);
        }

        // Satır içi '//' yorumunu tırnak dışında keserek yorum içindeki sahte `use` eşleşmelerini önler.
        std::string_view code_part = clean_line;
        bool in_quote = false;
        char quote_char = '\0';
        for (size_t i = 0u; i + 1u < clean_line.size(); ++i) {
            const char ch = clean_line[i];
            if (in_quote) {
                if (ch == quote_char) {
                    in_quote = false;
                }
                continue;
            }
            if (ch == '"' || ch == '\'') {
                in_quote = true;
                quote_char = ch;
                continue;
            }
            if (ch == '/' && clean_line[i + 1u] == '/') {
                code_part = clean_line.substr(0u, i);
                break;
            }
        }

        // Baştaki boşlukları atla ve `use` anahtar kelimesini kontrol et.
        size_t idx = 0u;
        while (idx < code_part.size() && (code_part[idx] == ' ' || code_part[idx] == '\t')) {
            ++idx;
        }

        bool is_use_bsd_line = false;
        if (code_part.size() >= idx + 4u &&
            code_part.substr(idx, 3u) == "use" &&
            (code_part[idx + 3u] == ' ' || code_part[idx + 3u] == '\t')) {
            size_t q = idx + 3u;
            while (q < code_part.size() && (code_part[q] == ' ' || code_part[q] == '\t')) {
                ++q;
            }
            if (q < code_part.size() && (code_part[q] == '"' || code_part[q] == '\'')) {
                const char delim = code_part[q];
                const size_t close_q = code_part.find(delim, q + 1u);
                if (close_q != std::string_view::npos && close_q > q + 1u) {
                    const std::string_view ref = code_part.substr(q + 1u, close_q - q - 1u);
                    if (EndsWithInsensitive(ref, ".bsd")) {
                        is_use_bsd_line = true;
                        found_any = true;
                        if (out_bsd_ref.empty()) {
                            out_bsd_ref.assign(ref);
                        }
                    }
                }
            }
        }

        if (!is_use_bsd_line) {
            out_sanitized_bst.append(raw_line);
        }
        if (has_nl) {
            out_sanitized_bst.push_back('\n');
            pos = nl + 1u;
        } else {
            break;
        }
    }

    return found_any;
}

/**
 * @brief  GUI derlemesi için kullanılacak `.bsd` tasarım dosyasını öncelik sırasıyla çözümler:
 *         1) Açık `--bsd <dosya.bsd>` bayrağı
 *         2) `.bst` içindeki `use "<dosya.bsd>"` direktifi (.bst dizinine göreli)
 *         3) `--gui` verildiyse `.bst` ile aynı köklü `<ad>.bsd` dosyası (otomatik keşif)
 * @return Çözümleme hatasızsa true (`out_resolved_bsd` dolu veya isteğe bağlı boş); zorunlu
 *         belirtilen `.bsd` bulunamazsa false ve `out_error` doldurulur.
 */
bool ResolveBsdFilePath(
    const boost::cli::CliOptions& opts,
    const std::string& use_bsd_ref,
    bool effective_gui,
    std::string& out_resolved_bsd,
    std::string& out_error
) {
    out_resolved_bsd.clear();
    std::error_code ec;
    const fs::path bst_fs = Utf8ToFsPath(opts.input_path);

    if (!opts.bsd_path.empty()) {
        const fs::path explicit_bsd = Utf8ToFsPath(opts.bsd_path);
        if (!fs::exists(explicit_bsd, ec)) {
            out_error = "'--bsd' ile belirtilen tasarım dosyası bulunamadı: " + opts.bsd_path;
            return false;
        }
        if (!FsPathToUtf8(fs::absolute(explicit_bsd, ec), out_resolved_bsd)) {
            out_resolved_bsd = opts.bsd_path;
        }
        return true;
    }

    if (!use_bsd_ref.empty()) {
        fs::path ref_fs = Utf8ToFsPath(use_bsd_ref);
        if (ref_fs.is_relative() && bst_fs.has_parent_path()) {
            ref_fs = bst_fs.parent_path() / ref_fs;
        }
        if (!fs::exists(ref_fs, ec)) {
            out_error = ".bst içindeki `use \"" + use_bsd_ref + "\"` tasarım dosyası bulunamadı.";
            return false;
        }
        if (!FsPathToUtf8(fs::absolute(ref_fs, ec), out_resolved_bsd)) {
            out_resolved_bsd = use_bsd_ref;
        }
        return true;
    }

    if (effective_gui) {
        fs::path sibling_bsd = bst_fs;
        sibling_bsd.replace_extension(L".bsd");
        if (fs::exists(sibling_bsd, ec)) {
            if (!FsPathToUtf8(fs::absolute(sibling_bsd, ec), out_resolved_bsd)) {
                out_resolved_bsd = sibling_bsd.string();
            }
        }
    }
    return true;
}

/**
 * @brief  `compiler-wgui.dll` içindeki `boost_wgui_compile_app` C-ABI fonksiyonunu dinamik
 *         yükleyip otomatik tampon büyütme ile gerçek pencereli Windows GUI C++20 kodu üretir.
 */
bool InvokeWguiCompileApp(
    const std::string& bst_source,
    const std::string& bsd_source,
    std::string& out_cpp,
    std::string& out_error
) {
    out_cpp.clear();
    using BoostWguiCompileAppFn = int32_t (*)(
        const char*,
        const char*,
        char*,
        size_t,
        char*,
        size_t
    );

    HMODULE raw_dll = nullptr;
    fs::path exe_dir;
    if (GetExecutableDirectory(exe_dir)) {
        const fs::path local_dll = exe_dir / L"compiler-wgui.dll";
        raw_dll = LoadLibraryW(local_dll.c_str());
    }
    if (raw_dll == nullptr) {
        raw_dll = LoadLibraryW(L"compiler-wgui.dll");
    }
    if (raw_dll == nullptr) {
        out_error = "GUI derleyicisi `compiler-wgui.dll` yüklenemedi (DLL eksik veya uyumsuz).";
        return false;
    }
    ScopedDllHandle wgui_dll(raw_dll);

    const auto compile_fn = reinterpret_cast<BoostWguiCompileAppFn>(
        GetProcAddress(wgui_dll.Get(), "boost_wgui_compile_app")
    );
    if (compile_fn == nullptr) {
        out_error = "`compiler-wgui.dll` içinde `boost_wgui_compile_app` C-ABI giriş noktası bulunamadı.";
        return false;
    }

    const size_t min_cap = 262144u;
    const size_t est_cap = ((bst_source.size() + bsd_source.size()) * 12u) + 65536u;
    size_t capacity = (est_cap > min_cap) ? est_cap : min_cap;
    constexpr size_t kMaxCapacity = 64u * 1024u * 1024u;
    std::vector<char> err_buf(4096u, '\0');

    while (capacity <= kMaxCapacity) {
        std::vector<char> out_buf(capacity, '\0');
        err_buf[0] = '\0';
        const int32_t rc = compile_fn(
            bst_source.c_str(),
            bsd_source.c_str(),
            out_buf.data(),
            out_buf.size(),
            err_buf.data(),
            err_buf.size()
        );
        if (rc == 0) {
            out_cpp.assign(out_buf.data());
            return true;
        }

        const std::string err_lower = ToLowerAscii(err_buf.data());
        const bool is_buf_small =
            (rc == BOOST_COMPILE_ERR_BUFFER_TOO_SMALL) ||
            (err_lower.find("tampon") != std::string::npos) ||
            (err_lower.find("buffer") != std::string::npos) ||
            (err_lower.find("kapasite") != std::string::npos);
        if (is_buf_small) {
            capacity *= 2u;
            continue;
        }

        out_error = (err_buf[0] != '\0') ? std::string(err_buf.data())
                                         : "compiler-wgui.dll WGUI C++20 üretiminde bilinmeyen hata döndürdü.";
        return false;
    }

    out_error = "Üretilen WGUI C++20 kodu güvenli tampon sınırını (64 MB) aştı.";
    return false;
}

/// @brief Compiler.dll `boost_compile_to_cpp` çağrısını otomatik tampon büyütmeyle yürütür.
bool InvokeCompileToCpp(
    const std::string& source,
    const std::string& file_type,
    std::string& out_cpp,
    std::string& out_error
) {
    out_cpp.clear();
    size_t capacity = (source.size() * 6u) + 16384u;
    constexpr size_t kMaxCapacity = 64u * 1024u * 1024u;
    std::vector<char> err_buf(4096u, '\0');

    while (capacity <= kMaxCapacity) {
        std::vector<char> out_buf(capacity, '\0');
        const int32_t rc = boost_compile_to_cpp(
            source.c_str(),
            file_type.c_str(),
            out_buf.data(),
            out_buf.size(),
            err_buf.data(),
            err_buf.size()
        );
        if (rc == BOOST_COMPILE_OK) {
            out_cpp.assign(out_buf.data());
            return true;
        }
        if (rc == BOOST_COMPILE_ERR_BUFFER_TOO_SMALL) {
            capacity *= 2u;
            continue;
        }
        out_error = (err_buf[0] != '\0') ? std::string(err_buf.data())
                                         : "Compiler.dll C++20 üretiminde bilinmeyen hata döndürdü.";
        return false;
    }

    out_error = "Üretilen C++20 kodu güvenli tampon sınırını (64 MB) aştı.";
    return false;
}

/// @brief Compiler.dll `boost_compile_to_ir` çağrısını otomatik tampon büyütmeyle yürütür.
bool InvokeCompileToIr(
    const std::string& source,
    const std::string& file_type,
    std::string& out_ir,
    std::string& out_error
) {
    out_ir.clear();
    size_t capacity = (source.size() * 4u) + 16384u;
    constexpr size_t kMaxCapacity = 64u * 1024u * 1024u;
    std::vector<char> err_buf(4096u, '\0');

    while (capacity <= kMaxCapacity) {
        std::vector<char> out_buf(capacity, '\0');
        const int32_t rc = boost_compile_to_ir(
            source.c_str(),
            file_type.c_str(),
            out_buf.data(),
            out_buf.size(),
            err_buf.data(),
            err_buf.size()
        );
        if (rc == BOOST_COMPILE_OK) {
            out_ir.assign(out_buf.data());
            return true;
        }
        if (rc == BOOST_COMPILE_ERR_BUFFER_TOO_SMALL) {
            capacity *= 2u;
            continue;
        }
        out_error = (err_buf[0] != '\0') ? std::string(err_buf.data())
                                         : "Compiler.dll IR üretiminde bilinmeyen hata döndürdü.";
        return false;
    }

    out_error = "Üretilen Boost IR çıktısı güvenli tampon sınırını (64 MB) aştı.";
    return false;
}

/// @brief `_mym.dll` arena sızıntısı denetimi yapar; sıfır dışı değerde stderr uyarısı verir.
void CheckArenaLeakStats() {
    BoostMymStats stats{};
    boost_mym_get_stats(&stats);
    if (stats.active_arenas != 0u || stats.active_bytes_allocated != 0u) {
        std::cerr << "[Boost Uyarı] _mym.dll bellek sızıntısı tespit edildi (aktif arena: "
                  << stats.active_arenas << ", aktif bayt: "
                  << stats.active_bytes_allocated << ").\n";
    }
}

/// @brief `BCFMLZU.ini` dosyasını çalışma dizini veya `cmp.exe` yanından yükler.
BoostBcfmlzuConfig LoadRuntimeBcfmlzuConfig() {
    BoostBcfmlzuConfig cfg{};
    std::snprintf(cfg.arch, sizeof(cfg.arch), "%s", "x64");
    cfg.zero_unit_verify = 1;
    cfg.strict_hash = 1;
    cfg.win11_mica = 1;
    cfg.emit_bib = 1;
    cfg.optimize_level = 2;

    std::error_code ec;
    std::vector<fs::path> candidates;
    candidates.push_back(fs::current_path(ec) / L"BCFMLZU.ini");
    fs::path exe_dir;
    if (GetExecutableDirectory(exe_dir)) {
        candidates.push_back(exe_dir / L"BCFMLZU.ini");
        candidates.push_back(exe_dir.parent_path() / L"BCFMLZU.ini");
        candidates.push_back(exe_dir.parent_path().parent_path() / L"BCFMLZU.ini");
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

/// @brief `BoostBcfmlzuConfig::arch` metnini `BoostTargetArch` tam sayısına çevirir.
int32_t ResolveArchFromConfig(const BoostBcfmlzuConfig& cfg) {
    const std::string low = ToLowerAscii(cfg.arch);
    if (low == "x86") return BOOST_ARCH_X86;
    if (low == "w11") return BOOST_ARCH_W11;
    return BOOST_ARCH_X64;
}

/**
 * @brief  Üretilen ana çıktı dosyasıyla (.exe/.dll/.bib) AYNI klasöre uzantısız
 *         `_bin_`, `_hash_` ve `w11` BCFMLZU paket dosyalarını üretir; `hash-bcfmlzu.dll`
 *         mevcutsa SHA-256 + SHA-512 + CRC-64 genişletilmiş manifesti de yazar.
 * @param  ir_text           Compiler.dll tarafından üretilen UTF-8 IR metni.
 * @param  artifact_path_raw Ana çıktı dosyasının komut satırından gelen yolu.
 * @param  cfg               BCFMLZU.ini yapılandırma profili.
 * @param  out_pkg_dir_utf8  Paketlerin yazıldığı çözümlenmiş dizin yolu (UTF-8).
 * @param  out_error         Hata durumunda kök neden açıklaması.
 */
bool EmitBcfmlzuNextToArtifact(
    const std::string& ir_text,
    const std::string& artifact_path_raw,
    const BoostBcfmlzuConfig& cfg,
    std::string& out_pkg_dir_utf8,
    std::string& out_error
) {
    out_pkg_dir_utf8.clear();
    std::error_code ec;
    const fs::path abs_artifact = fs::absolute(Utf8ToFsPath(artifact_path_raw), ec);
    if (ec) {
        out_error = "Ana çıktı dosyasının mutlak yolu çözümlenemedi: " + artifact_path_raw;
        return false;
    }

    // Göreli dosya adında (ör. "hello.exe") parent_path boş kalabileceği için geçerli dizine düşülür.
    fs::path out_dir = abs_artifact.parent_path();
    if (out_dir.empty()) {
        out_dir = fs::current_path(ec);
    }

    std::string artifact_utf8;
    if (!FsPathToUtf8(abs_artifact, artifact_utf8) || !FsPathToUtf8(out_dir, out_pkg_dir_utf8)) {
        out_error = "BCFMLZU paket dizini UTF-8 biçimine çevrilemedi.";
        return false;
    }

    const int32_t target_arch = ResolveArchFromConfig(cfg);
    std::array<char, 2048u> err_buf{};
    const int32_t rc = boost_bcfmlzu_emit_package(
        ir_text.c_str(),
        artifact_utf8.c_str(),
        out_pkg_dir_utf8.c_str(),
        target_arch,
        err_buf.data(),
        err_buf.size()
    );
    if (rc != 0) {
        out_error = (err_buf[0] != '\0') ? std::string(err_buf.data())
                                         : "bcfmlzu.dll paket üretimi başarısız oldu.";
        return false;
    }

    // hash-bcfmlzu.dll mevcutsa SHA-512 destekli kriptografik manifest güncellemesi ve doğrulaması yapılır.
    fs::path exe_dir;
    HMODULE raw_hb = nullptr;
    if (GetExecutableDirectory(exe_dir)) {
        raw_hb = LoadLibraryW((exe_dir / L"hash-bcfmlzu.dll").c_str());
    }
    if (raw_hb == nullptr) {
        raw_hb = LoadLibraryW(L"hash-bcfmlzu.dll");
    }
    if (raw_hb != nullptr) {
        ScopedDllHandle hb_dll(raw_hb);
        using WriteManifestFn = int32_t (*)(const char*, const char*, const char*, char*, size_t);
        const auto wr_fn = reinterpret_cast<WriteManifestFn>(
            GetProcAddress(hb_dll.Get(), "boost_hb_write_hash_manifest")
        );
        if (wr_fn != nullptr) {
            std::string hash_utf8;
            std::string bin_utf8;
            if (FsPathToUtf8(out_dir / L"_hash_", hash_utf8) &&
                FsPathToUtf8(out_dir / L"_bin_", bin_utf8)) {
                std::array<char, 1024u> hb_err{};
                wr_fn(hash_utf8.c_str(), bin_utf8.c_str(), artifact_utf8.c_str(), hb_err.data(), hb_err.size());
            }
        }
    }

    if (cfg.strict_hash != 0) {
        std::string bin_utf8;
        if (FsPathToUtf8(out_dir / L"_bin_", bin_utf8)) {
            BoostBcfmlzuInspectInfo verify_info{};
            std::array<char, 1024u> ver_err{};
            if (boost_bcfmlzu_inspect(bin_utf8.c_str(), &verify_info, ver_err.data(), ver_err.size()) != 0 ||
                verify_info.hash_valid != 1) {
                out_error = "BCFMLZU strict_hash doğrulaması başarısız oldu.";
                return false;
            }
        }
    }
    return true;
}

/// @brief 64-bit CRC değerini 16 karakterli onaltılık (0x...) biçimine çevirir.
std::string FormatCrc64Hex(uint64_t value) {
    char buf[24]{};
    std::snprintf(buf, sizeof(buf), "0x%016llx", static_cast<unsigned long long>(value));
    return std::string(buf);
}

/**
 * @brief  `--inspect-bcfmlzu` komutunu yürütür ve tüm bütünlük alanlarını raporlar.
 * @param  raw_path Denetlenecek `_bin_` dosyası (veya `_bin_` içeren klasör) yolu.
 * @return CRC-64 ve `_hash_` SHA-256 doğrulaması %100 geçerse 0, aksi halde 1.
 */
int RunInspectBcfmlzu(const std::string& raw_path) {
    std::error_code ec;
    fs::path target_path = Utf8ToFsPath(raw_path);
    if (fs::is_directory(target_path, ec)) {
        target_path /= L"_bin_";
    }

    std::string bin_utf8;
    if (!FsPathToUtf8(fs::absolute(target_path, ec), bin_utf8)) {
        bin_utf8 = raw_path;
    }

    BoostBcfmlzuInspectInfo info{};
    std::array<char, 2048u> err_buf{};
    const int32_t rc = boost_bcfmlzu_inspect(bin_utf8.c_str(), &info, err_buf.data(), err_buf.size());
    if (rc != 0) {
        std::cerr << "[BCFMLZU Denetim Hatası] "
                  << ((err_buf[0] != '\0') ? err_buf.data() : "Paket çözümlenemedi.")
                  << " (kod: " << rc << ")\n";
        return 1;
    }

    const bool crc_match = (info.crc64_stored == info.crc64_computed);
    const bool hash_ok = (info.hash_valid == 1);

    std::cout << "=== BCFMLZU Paket Denetim Raporu ===\n";
    std::cout << "Dosya Yolu              : " << bin_utf8 << "\n";
    std::cout << "Magic Header            : " << info.magic << "\n";
    std::cout << "Mimari                  : " << info.arch << "\n";
    std::cout << "Zero-Unit Bit Sayısı    : " << info.zero_unit_bit_count << " bit\n";
    std::cout << "Zero-Unit Önizleme      : " << info.zero_unit_preview << "\n";
    std::cout << "Makine Dili Boyutu      : " << info.machine_code_bytes << " bayt\n";
    std::cout << "Makine Dili Hex Önizleme: " << info.machine_hex_preview << "\n";
    std::cout << "CRC-64 (Saklanan)       : " << FormatCrc64Hex(info.crc64_stored) << "\n";
    std::cout << "CRC-64 (Hesaplanan)     : " << FormatCrc64Hex(info.crc64_computed)
              << (crc_match ? " [EŞLEŞTİ]\n" : " [UYUŞMAZLIK!]\n");
    std::cout << "SHA-256 (_bin_)         : " << info.sha256_hex << "\n";
    std::cout << "_hash_ SHA-256 Eşleşme  : "
              << (hash_ok ? "GEÇERLİ (hash_valid=1)\n" : "GEÇERSİZ (hash_valid=0)\n");

    if (!crc_match || !hash_ok) {
        if (err_buf[0] != '\0') {
            std::cerr << "[BCFMLZU Bütünlük Hatası] " << err_buf.data() << "\n";
        }
        return 1;
    }
    return 0;
}

/**
 * @brief  `--inspect-bib` komutunu yürütür; `exe.dll` `boost_native_inspect_bib`
 *         üzerinden BOOSTBIB2 üstbilgisi, Zero-Unit bit akışı, x64 makine kodu,
 *         CRC-64 ve SHA-256 bütünlüğünü raporlar.
 * @param  raw_path Denetlenecek `.bib` dosyası (veya `boostcode.bib` içeren klasör) yolu.
 * @return Bütünlük ve CRC-64 %100 geçerliyse 0, aksi halde 1.
 */
int RunInspectBib(const std::string& raw_path) {
    std::error_code ec;
    fs::path target_path = Utf8ToFsPath(raw_path);
    if (fs::is_directory(target_path, ec)) {
        target_path /= L"boostcode.bib";
    }

    std::string bib_utf8;
    if (!FsPathToUtf8(fs::absolute(target_path, ec), bib_utf8)) {
        bib_utf8 = raw_path;
    }

    BoostBibInspectInfo info{};
    std::string err_msg;
    if (!InvokeNativeInspectBib(bib_utf8, info, err_msg)) {
        std::cerr << "[BIB Denetim Hatası] " << err_msg << "\n";
        return 1;
    }

    const bool crc_match = (info.crc64_stored == info.crc64_computed);
    const bool valid_ok = (info.valid == 1);

    std::cout << "=== Boost Native BIB (BOOSTBIB2) Denetim Raporu ===\n";
    std::cout << "Dosya Yolu              : " << bib_utf8 << "\n";
    std::cout << "Magic Header            : " << info.magic << " (v" << info.version << ")\n";
    std::cout << "Hedef Alt Sistem        : " << (info.is_gui != 0u ? "Windows GUI" : "Konsol (CUI)") << "\n";
    std::cout << "Kaynak Boyutu (.bst)    : " << info.source_bytes << " bayt\n";
    std::cout << "Tasarım Boyutu (.bsd)   : " << info.bsd_bytes << " bayt\n";
    std::cout << "Zero-Unit Bit Sayısı    : " << info.zero_unit_bits << " bit\n";
    std::cout << "Zero-Unit Önizleme      : " << info.zero_unit_preview << "\n";
    std::cout << "x64 Makine Dili Boyutu  : " << info.machine_code_bytes << " bayt\n";
    std::cout << "x64 Makine Hex Önizleme : " << info.machine_hex_preview << "\n";
    std::cout << "CRC-64 (Saklanan)       : " << FormatCrc64Hex(info.crc64_stored) << "\n";
    std::cout << "CRC-64 (Hesaplanan)     : " << FormatCrc64Hex(info.crc64_computed)
              << (crc_match ? " [EŞLEŞTİ]\n" : " [UYUŞMAZLIK!]\n");
    std::cout << "SHA-256 (.bib)          : " << info.sha256_hex << "\n";
    std::cout << "Bütünlük Durumu         : "
              << (valid_ok ? "GEÇERLİ (valid=1)\n" : "GEÇERSİZ (valid=0)\n");

    if (!crc_match || !valid_ok) {
        std::cerr << "[BIB Bütünlük Hatası] .bib paketinin imza veya CRC-64 doğrulaması başarısız.\n";
        return 1;
    }
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    // Türkçe karakterlerin bozulmaması için Windows konsol kod sayfaları UTF-8'e kilitlenir.
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);

    LARGE_INTEGER perf_freq{};
    LARGE_INTEGER perf_start{};
    QueryPerformanceFrequency(&perf_freq);
    QueryPerformanceCounter(&perf_start);

    boost::cli::CliOptions opts;
    std::string error_msg;
    if (!boost::cli::ParseCliOptions(argc, argv, opts, error_msg)) {
        std::cerr << "[Boost Hata] " << error_msg << "\n";
        return 1;
    }

    if (opts.show_help) {
        std::cout << boost::cli::FormatUsageText();
        return 0;
    }

    if (opts.mode == boost::cli::TargetMode::InspectBcfmlzu) {
        return RunInspectBcfmlzu(opts.input_path);
    }

    if (opts.mode == boost::cli::TargetMode::InspectBib) {
        return RunInspectBib(opts.input_path);
    }

    // 1. Kaynak dosyanın UTF-8 olarak okunması ve doğrulanması
    std::string source_code;
    if (!ReadFileUtf8(opts.input_path, source_code, error_msg)) {
        std::cerr << "[Boost Hata] " << error_msg << "\n";
        return 1;
    }

    // 1.5. `.bst` içinde `use "dosya.bsd"` otomatik algılama ve `--bsd` / `--gui` çözümlemesi
    std::string use_bsd_ref;
    std::string sanitized_source = source_code;
    bool effective_gui = opts.gui_subsystem;
    if (opts.file_type == "bst") {
        const bool has_use_bsd = ExtractUseBsdDirective(source_code, use_bsd_ref, sanitized_source);
        if (has_use_bsd &&
            (opts.mode == boost::cli::TargetMode::Executable ||
             opts.mode == boost::cli::TargetMode::BoostBinaryBib ||
             opts.mode == boost::cli::TargetMode::EmitCpp)) {
            effective_gui = true;
        }
    }

    std::string resolved_bsd_path;
    std::string bsd_source;
    bool use_wgui_pipeline = false;
    if (opts.file_type == "bst" &&
        (opts.mode == boost::cli::TargetMode::Executable ||
         opts.mode == boost::cli::TargetMode::BoostBinaryBib ||
         opts.mode == boost::cli::TargetMode::EmitCpp) &&
        (effective_gui || !opts.bsd_path.empty() || !use_bsd_ref.empty())) {
        if (!ResolveBsdFilePath(opts, use_bsd_ref, effective_gui, resolved_bsd_path, error_msg)) {
            std::cerr << "[Boost Hata] " << error_msg << "\n";
            return 1;
        }
        if (!resolved_bsd_path.empty()) {
            if (!ReadFileUtf8(resolved_bsd_path, bsd_source, error_msg)) {
                std::cerr << "[Boost Hata] " << error_msg << "\n";
                return 1;
            }
            use_wgui_pipeline = true;
            effective_gui = true;
        }
    }

    // 2. Geriye dönük uyumluluk: `--emit-cpp` kipi yalnızca C++20 kaynak kodu üretir ve çıkar.
    if (opts.mode == boost::cli::TargetMode::EmitCpp) {
        std::string generated_cpp;
        if (use_wgui_pipeline) {
            if (!InvokeWguiCompileApp(source_code, bsd_source, generated_cpp, error_msg)) {
                std::cerr << "[Boost WGUI Derleme Hatası] " << error_msg << "\n";
                return 1;
            }
        } else {
            if (!InvokeCompileToCpp(sanitized_source, opts.file_type, generated_cpp, error_msg)) {
                std::cerr << "[Boost Derleme Hatası] " << error_msg << "\n";
                return 1;
            }
        }
        CheckArenaLeakStats();
        if (opts.output_path.empty()) {
            std::cout << generated_cpp;
            return 0;
        }
        std::error_code ec;
        const fs::path out_cpp_path = Utf8ToFsPath(opts.output_path);
        if (out_cpp_path.has_parent_path()) {
            fs::create_directories(out_cpp_path.parent_path(), ec);
        }
        std::ofstream ofs(out_cpp_path, std::ios::binary | std::ios::trunc);
        if (!ofs.is_open()) {
            std::cerr << "[Boost Hata] C++20 çıktı dosyası yazılamadı: " << opts.output_path << "\n";
            return 1;
        }
        ofs.write(generated_cpp.data(), static_cast<std::streamsize>(generated_cpp.size()));
        ofs.flush();
        if (!ofs.good()) {
            std::cerr << "[Boost Hata] C++20 çıktı dosyasına yazma başarısız oldu: " << opts.output_path << "\n";
            return 1;
        }
        std::cout << "[Boost] C++20 çıktısı yazıldı: " << opts.output_path << "\n";
        return 0;
    }

    // 3. Varsayılan sıfır cl.exe yerel hat: Compiler.dll `boost_compile_to_ir` ile
    //    sözdizimi denetimi (satır/sütun bildirimi) ve IR üretimi.
    std::string generated_ir;
    if (!InvokeCompileToIr(sanitized_source, opts.file_type, generated_ir, error_msg)) {
        std::cerr << "[Boost Sözdizimi / IR Hatası] " << error_msg << "\n";
        return 1;
    }
    CheckArenaLeakStats();

    // 4. Çıktı yolu ve çalışma zamanı DLL dizini çözümlemesi; ardından doğrudan exe.dll çağrısı.
    std::error_code ec;
    const fs::path abs_out_path = fs::absolute(Utf8ToFsPath(opts.output_path), ec);
    if (abs_out_path.has_parent_path()) {
        fs::create_directories(abs_out_path.parent_path(), ec);
    }
    std::string out_path_utf8;
    if (!FsPathToUtf8(abs_out_path, out_path_utf8)) {
        out_path_utf8 = opts.output_path;
    }

    std::string runtime_dir_utf8;
    fs::path exe_dir;
    if (GetExecutableDirectory(exe_dir)) {
        FsPathToUtf8(exe_dir, runtime_dir_utf8);
    }
    const char* runtime_dir_ptr = runtime_dir_utf8.empty() ? nullptr : runtime_dir_utf8.c_str();
    const char* bsd_ptr = bsd_source.empty() ? nullptr : bsd_source.c_str();

    if (opts.mode == boost::cli::TargetMode::Executable) {
        if (!InvokeNativeEmitExe(
                source_code,
                bsd_ptr,
                generated_ir,
                effective_gui ? 1 : 0,
                out_path_utf8,
                runtime_dir_ptr,
                error_msg)) {
            std::cerr << "[Boost Native-EXE Hatası] " << error_msg << "\n";
            return 1;
        }
    } else if (opts.mode == boost::cli::TargetMode::SharedLibrary) {
        if (!InvokeNativeEmitDll(
                source_code,
                bsd_ptr,
                generated_ir,
                out_path_utf8,
                runtime_dir_ptr,
                error_msg)) {
            std::cerr << "[Boost Native-DLL Hatası] " << error_msg << "\n";
            return 1;
        }
    } else if (opts.mode == boost::cli::TargetMode::BoostBinaryBib) {
        if (!InvokeNativeEmitBib(
                source_code,
                bsd_ptr,
                generated_ir,
                effective_gui ? 1 : 0,
                out_path_utf8,
                error_msg)) {
            std::cerr << "[Boost Native-BIB Hatası] " << error_msg << "\n";
            return 1;
        }
    } else if (opts.mode == boost::cli::TargetMode::LinuxElf64 ||
               opts.mode == boost::cli::TargetMode::MacOsMachO64) {
        const fs::path sidecar_bib = abs_out_path.parent_path() / L"boostcode.bib";
        std::string bib_path_utf8;
        if (!FsPathToUtf8(sidecar_bib, bib_path_utf8)) {
            bib_path_utf8 = sidecar_bib.string();
        }
        if (!InvokeNativeEmitBib(
                source_code,
                bsd_ptr,
                generated_ir,
                effective_gui ? 1 : 0,
                bib_path_utf8,
                error_msg)) {
            std::cerr << "[Boost Cross-BIB Hatası] " << error_msg << "\n";
            return 1;
        }
        std::ifstream bib_ifs(sidecar_bib, std::ios::binary);
        if (!bib_ifs.is_open()) {
            std::cerr << "[Boost Cross Hatası] Üretilen boostcode.bib okunamadı: " << bib_path_utf8 << "\n";
            return 1;
        }
        std::vector<uint8_t> bib_bytes(
            (std::istreambuf_iterator<char>(bib_ifs)),
            std::istreambuf_iterator<char>()
        );
        const bool is_macos = (opts.mode == boost::cli::TargetMode::MacOsMachO64);
        if (!InvokeCrossEmitTarget(bib_bytes, is_macos, out_path_utf8, error_msg)) {
            std::cerr << (is_macos ? "[Boost macOS Mach-O64 Hatası] " : "[Boost Linux ELF64 Hatası] ")
                      << error_msg << "\n";
            return 1;
        }
    }

    // 5. BCFMLZU.ini profili okunur ve ana ikiliyle AYNI klasöre `_bin_`, `_hash_`, `w11` üretilir.
    const BoostBcfmlzuConfig bcf_cfg = LoadRuntimeBcfmlzuConfig();
    std::string bcfmlzu_dir;
    if (!EmitBcfmlzuNextToArtifact(generated_ir, out_path_utf8, bcf_cfg, bcfmlzu_dir, error_msg)) {
        std::cerr << "[BCFMLZU Paketleme Hatası] " << error_msg << "\n";
        return 1;
    }

    LARGE_INTEGER perf_end{};
    QueryPerformanceCounter(&perf_end);
    const double elapsed_ms = ElapsedMilliseconds(perf_start, perf_end, perf_freq);
    char time_buf[32]{};
    std::snprintf(time_buf, sizeof(time_buf), "%.2f", elapsed_ms);

    const char* target_label = "Yerel PE64";
    if (opts.mode == boost::cli::TargetMode::LinuxElf64) {
        target_label = "Çapraz Linux ELF64";
    } else if (opts.mode == boost::cli::TargetMode::MacOsMachO64) {
        target_label = "Çapraz macOS Mach-O64";
    }
    std::cout << "[Boost] " << target_label << " derleme başarılı (sıfır cl.exe, " << time_buf << " ms)\n";
    std::cout << "[Boost] Ana çıktı        : " << out_path_utf8 << "\n";
    if (opts.mode != boost::cli::TargetMode::BoostBinaryBib) {
        const fs::path sidecar_bib = abs_out_path.parent_path() / L"boostcode.bib";
        ec.clear();
        if (fs::is_regular_file(sidecar_bib, ec)) {
            std::string bib_utf8;
            if (FsPathToUtf8(sidecar_bib, bib_utf8)) {
                std::cout << "[Boost] İkili paket (.bib): " << bib_utf8 << "\n";
            }
        }
    }
    std::cout << "[Boost] BCFMLZU paketi   : " << bcfmlzu_dir << " (_bin_, _hash_, w11)\n";
    return 0;
}
