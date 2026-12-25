/**
 * @file    bcs_compiler_sdk.cpp
 * @module  Boost.CoreSDK.CompilerBridge
 * @purpose C:\Boost\dist\win-x64\cmp.exe köprüsü (EXE/DLL/BIB/ELF64/Mach-O64/BCFMLZU),
 *          BOOSTBIB2 (.bib) doğrulayıcısı, satır bazlı Boost sözdizimi çözümleyicisi
 *          (.bst/.bsd/.bsa/.bscx/.bib) ve CMD/Bash kabuk derleme yürütücüsünü uygular.
 */
#include "bcs_internal.hpp"
#include "bcs_api.h"

#include <array>
#include <cctype>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr const wchar_t* kCmpExePath = L"C:\\Boost\\dist\\win-x64\\cmp.exe";

/** @brief CRC-64-ECMA (polinom 0x42F0E1EBA9EA3693) tablosunu bir kez üretip özet hesaplar. */
uint64_t ComputeCrc64EcmaFile(const char* utf8Path) noexcept {
    static const std::array<uint64_t, 256> kTable = []() {
        std::array<uint64_t, 256> tbl{};
        constexpr uint64_t kPoly = 0x42F0E1EBA9EA3693ull;
        for (uint64_t i = 0u; i < 256u; ++i) {
            uint64_t c = i << 56u;
            for (int b = 0; b < 8; ++b) {
                c = (c & (1ull << 63u)) ? ((c << 1u) ^ kPoly) : (c << 1u);
            }
            tbl[static_cast<size_t>(i)] = c;
        }
        return tbl;
    }();

    const std::wstring wide = bcs::internal::Utf8ToWide(utf8Path);
    bcs::internal::UniqueHandle file(::CreateFileW(
        wide.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr
    ));
    if (!file.Valid()) {
        return 0u;
    }

    uint64_t crc = 0u;
    std::array<uint8_t, 65536> buf{};
    DWORD read = 0u;
    while (::ReadFile(file.Get(), buf.data(), static_cast<DWORD>(buf.size()), &read, nullptr) && read > 0u) {
        for (DWORD i = 0u; i < read; ++i) {
            const uint8_t idx = static_cast<uint8_t>((crc >> 56u) ^ buf[i]);
            crc = kTable[idx] ^ (crc << 8u);
        }
    }
    return crc;
}

/** @brief CreateProcessW komut satırı argümanını güvenli çift tırnak içine alır. */
std::wstring QuoteArgW(const std::wstring& arg) {
    std::wstring out;
    out.push_back(L'"');
    for (size_t i = 0u; i < arg.size(); ++i) {
        size_t backslashes = 0u;
        while (i < arg.size() && arg[i] == L'\\') {
            ++backslashes;
            ++i;
        }
        if (i == arg.size()) {
            out.append(backslashes * 2u, L'\\');
            break;
        }
        if (arg[i] == L'"') {
            out.append(backslashes * 2u + 1u, L'\\');
            out.push_back(L'"');
        } else {
            out.append(backslashes, L'\\');
            out.push_back(arg[i]);
        }
    }
    out.push_back(L'"');
    return out;
}

bool IsIdentStart(char c) noexcept {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

bool IsIdentChar(char c) noexcept {
    return IsIdentStart(c) || (c >= '0' && c <= '9') || c == '.';
}

bool IsBoostKeyword(std::string_view word, int32_t fileKind) noexcept {
    if (fileKind == BCS_FILE_BSD) {
        constexpr std::string_view kBsd[] = {
            "window", "panel", "button", "label", "input", "canvas", "list",
            "at", "size", "fill", "text", "radius", "border", "font", "align",
            "animate", "in", "on", "click", "hover", "focus", "visible", "use"
        };
        for (std::string_view kw : kBsd) {
            if (word == kw) return true;
        }
        return false;
    }
    if (fileKind == BCS_FILE_BSA) {
        constexpr std::string_view kBsa[] = {
            "kernel", "shader", "reg", "mov", "add", "sub", "mul", "div",
            "call", "ret", "jmp", "cmp", "je", "jne", "push", "pop", "emit", "align"
        };
        for (std::string_view kw : kBsa) {
            if (word == kw) return true;
        }
        return false;
    }
    if (fileKind == BCS_FILE_BSCX) {
        constexpr std::string_view kBscx[] = {
            "project", "version", "target", "entry", "author", "deps",
            "true", "false", "null", "windows", "linux", "macos", "gui", "cli"
        };
        for (std::string_view kw : kBscx) {
            if (word == kw) return true;
        }
        return false;
    }
    if (fileKind == BCS_FILE_BIB) {
        constexpr std::string_view kBib[] = {
            "BOOSTBIB2", "BIB", "CODE", "DATA", "ZERO", "HASH", "CRC64", "SHA256"
        };
        for (std::string_view kw : kBib) {
            if (word == kw) return true;
        }
        return false;
    }
    constexpr std::string_view kBst[] = {
        "make", "lock", "task", "give", "when", "otherwise", "else",
        "repeat", "in", "keep", "show", "wait", "use", "on", "animate",
        "stop", "skip", "true", "false", "none", "and", "or", "not", "return", "from"
    };
    for (std::string_view kw : kBst) {
        if (word == kw) return true;
    }
    return false;
}

bool IsBoostType(std::string_view word) noexcept {
    constexpr std::string_view kTypes[] = {
        "int", "i32", "i64", "u32", "u64", "float", "f32", "f64",
        "bool", "text", "string", "bytes", "dict", "list", "vec2", "vec3", "vec4", "mat4", "void"
    };
    for (std::string_view ty : kTypes) {
        if (word == ty) return true;
    }
    return false;
}

/** @brief Git Bash veya Sistem bash.exe yolunu bulur. */
std::wstring FindBashExecutable() {
    const wchar_t* candidates[] = {
        L"C:\\Program Files\\Git\\bin\\bash.exe",
        L"C:\\Program Files\\Git\\usr\\bin\\bash.exe",
        L"C:\\Windows\\System32\\bash.exe"
    };
    for (const wchar_t* path : candidates) {
        const DWORD attrs = ::GetFileAttributesW(path);
        if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0u) {
            return path;
        }
    }
    wchar_t found[MAX_PATH]{};
    if (::SearchPathW(nullptr, L"bash.exe", nullptr, MAX_PATH, found, nullptr) > 0u) {
        return found;
    }
    return {};
}

} // namespace

extern "C" {

BCS_API int32_t BCS_CALL bcs_build_target(
    int32_t     target_kind,
    const char* input_path,
    const char* output_path,
    const char* extra_bsd_path,
    char*       out_log,
    uint32_t    log_cap
) {
    if (out_log != nullptr && log_cap > 0u) {
        out_log[0] = '\0';
    }
    if (input_path == nullptr || input_path[0] == '\0') {
        return BCS_ERR_INVALID_ARG;
    }

    uint64_t diskSize = 0u;
    if (!bcs::internal::QueryFileSizeUtf8(input_path, diskSize)) {
        bcs::internal::CopyStringBounded(out_log, log_cap, "Girdi dosyasi bulunamadi.");
        return BCS_ERR_FILE_NOT_FOUND;
    }

    if (::GetFileAttributesW(kCmpExePath) == INVALID_FILE_ATTRIBUTES) {
        bcs::internal::CopyStringBounded(out_log, log_cap, "C:\\Boost\\dist\\win-x64\\cmp.exe bulunamadi.");
        return BCS_ERR_FILE_NOT_FOUND;
    }

    std::wstring cmd = QuoteArgW(kCmpExePath);
    const std::wstring wInput = bcs::internal::Utf8ToWide(input_path);

    switch (target_kind) {
        case BCS_TARGET_EXE:
            cmd += L" " + QuoteArgW(wInput);
            break;
        case BCS_TARGET_EXE_GUI:
            cmd += L" " + QuoteArgW(wInput) + L" --gui";
            break;
        case BCS_TARGET_DLL:
            cmd += L" " + QuoteArgW(wInput) + L" --dll";
            break;
        case BCS_TARGET_BIB:
            cmd += L" " + QuoteArgW(wInput) + L" --bib";
            break;
        case BCS_TARGET_INSPECT_BCFMLZU:
            cmd += L" --inspect-bcfmlzu " + QuoteArgW(wInput);
            break;
        case BCS_TARGET_INSPECT_BIB:
            cmd += L" --inspect-bib " + QuoteArgW(wInput);
            break;
        case BCS_TARGET_LINUX_ELF64:
            cmd += L" " + QuoteArgW(wInput) + L" --target-linux";
            break;
        case BCS_TARGET_MACOS_MACHO64:
            cmd += L" " + QuoteArgW(wInput) + L" --target-macos";
            break;
        default:
            bcs::internal::CopyStringBounded(out_log, log_cap, "Gecersiz target_kind.");
            return BCS_ERR_INVALID_ARG;
    }

    if (output_path != nullptr && output_path[0] != '\0' &&
        target_kind != BCS_TARGET_INSPECT_BCFMLZU && target_kind != BCS_TARGET_INSPECT_BIB) {
        cmd += L" -o " + QuoteArgW(bcs::internal::Utf8ToWide(output_path));
    }

    if (extra_bsd_path != nullptr && extra_bsd_path[0] != '\0' &&
        (target_kind == BCS_TARGET_EXE || target_kind == BCS_TARGET_EXE_GUI || target_kind == BCS_TARGET_BIB)) {
        cmd += L" --bsd " + QuoteArgW(bcs::internal::Utf8ToWide(extra_bsd_path));
    }

    std::string log;
    uint32_t exitCode = 1u;
    const int32_t runRc = bcs::internal::RunProcessCapture(kCmpExePath, cmd, log, exitCode, 120000u);
    bcs::internal::CopyStringBounded(out_log, log_cap, log);

    if (runRc != BCS_OK || exitCode != 0u) {
        return BCS_ERR_PROCESS_FAILED;
    }
    return BCS_OK;
}

BCS_API int32_t BCS_CALL bcs_verify_bib_file(
    const char* bib_path,
    BcsBibInfo* out_info,
    char*       out_log,
    uint32_t    log_cap
) {
    if (out_log != nullptr && log_cap > 0u) {
        out_log[0] = '\0';
    }
    if (bib_path == nullptr || bib_path[0] == '\0' || out_info == nullptr) {
        return BCS_ERR_INVALID_ARG;
    }
    std::memset(out_info, 0, sizeof(*out_info));
    bcs::internal::CopyStringBounded(out_info->hash_alg, sizeof(out_info->hash_alg), "SHA256");

    uint64_t fileSize = 0u;
    if (!bcs::internal::QueryFileSizeUtf8(bib_path, fileSize)) {
        bcs::internal::CopyStringBounded(out_log, log_cap, "BIB dosyasi bulunamadi.");
        return BCS_ERR_FILE_NOT_FOUND;
    }
    out_info->file_size_bytes = fileSize;

    const std::wstring wide = bcs::internal::Utf8ToWide(bib_path);
    bcs::internal::UniqueHandle file(::CreateFileW(
        wide.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr
    ));
    if (!file.Valid()) {
        return BCS_ERR_IO;
    }

    std::array<char, 16> header{};
    DWORD read = 0u;
    if (::ReadFile(file.Get(), header.data(), static_cast<DWORD>(header.size()), &read, nullptr) && read >= 8u) {
        std::string_view hv(header.data(), read);
        size_t magicLen = 0u;
        while (magicLen < hv.size() && magicLen < 12u &&
               std::isprint(static_cast<unsigned char>(hv[magicLen]))) {
            ++magicLen;
        }
        if (magicLen > 0u) {
            bcs::internal::CopyStringBounded(out_info->magic, sizeof(out_info->magic), hv.substr(0u, magicLen));
        }
        if (hv.find("BOOSTBIB2") == 0u) {
            out_info->version = 2u;
        } else if (hv.find("BOOSTBIB") == 0u) {
            out_info->version = 1u;
        }
    }
    file.Reset();

    out_info->crc64_ecma = ComputeCrc64EcmaFile(bib_path);
    bcs_sha256_file(bib_path, out_info->sha256_hex);

    // cmp.exe --inspect-bib varsa ikili bütünlüğü resmi doğrulayıcı ile teyit eder.
    std::string inspectLog;
    if (::GetFileAttributesW(kCmpExePath) != INVALID_FILE_ATTRIBUTES) {
        const std::wstring cmd = QuoteArgW(kCmpExePath) + L" --inspect-bib " + QuoteArgW(wide);
        uint32_t exitCode = 1u;
        const int32_t runRc = bcs::internal::RunProcessCapture(kCmpExePath, cmd, inspectLog, exitCode, 30000u);
        if (runRc == BCS_OK && exitCode == 0u) {
            out_info->valid = 1u;
        }
    } else if (out_info->version >= 1u && out_info->file_size_bytes >= 16u) {
        out_info->valid = 1u;
    }

    bcs::internal::CopyStringBounded(out_log, log_cap, inspectLog);
    return out_info->valid ? BCS_OK : BCS_ERR_DECODE_FAILED;
}

BCS_API int32_t BCS_CALL bcs_syntax_tokenize_line(
    const char*     line_utf8,
    int32_t         file_kind,
    BcsSyntaxToken* out_tokens,
    uint32_t        token_cap,
    uint32_t*       out_count
) {
    if (line_utf8 == nullptr || out_count == nullptr) {
        return BCS_ERR_INVALID_ARG;
    }
    if (token_cap > 0u && out_tokens == nullptr) {
        return BCS_ERR_INVALID_ARG;
    }

    uint32_t written = 0u;
    auto pushTok = [&](size_t start, size_t len, BcsTokenKind kind, uint32_t flags) {
        if (out_tokens != nullptr && written < token_cap) {
            out_tokens[written].offset = static_cast<uint32_t>(start);
            out_tokens[written].length = static_cast<uint32_t>(len);
            out_tokens[written].kind   = static_cast<int32_t>(kind);
            out_tokens[written].flags  = flags;
        }
        ++written;
    };

    const size_t n = std::strlen(line_utf8);
    size_t i = 0u;
    while (i < n) {
        const char c = line_utf8[i];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            ++i;
            continue;
        }

        // Satır yorumu (// veya #)
        if ((c == '/' && i + 1u < n && line_utf8[i + 1u] == '/') ||
            (c == '#' && file_kind != BCS_FILE_BSCX)) {
            pushTok(i, n - i, BCS_TOK_COMMENT, 0u);
            break;
        }

        // Paket direktifi (!ui_kit veya $pack_...)
        if (c == '!' || c == '$') {
            const size_t start = i++;
            while (i < n && IsIdentChar(line_utf8[i])) {
                ++i;
            }
            if (i > start + 1u) {
                pushTok(start, i - start, BCS_TOK_DIRECTIVE, 1u);
                continue;
            }
            pushTok(start, 1u, BCS_TOK_OPERATOR, 0u);
            continue;
        }

        // Dizgi sabiti ("..." veya '...')
        if (c == '"' || c == '\'') {
            const char quote = c;
            const size_t start = i++;
            while (i < n) {
                if (line_utf8[i] == '\\' && i + 1u < n) {
                    i += 2u;
                    continue;
                }
                if (line_utf8[i] == quote) {
                    ++i;
                    break;
                }
                ++i;
            }
            pushTok(start, i - start, BCS_TOK_STRING, 0u);
            continue;
        }

        // Sayı sabiti (ondalık veya 0x hexadecimal)
        if (c >= '0' && c <= '9') {
            const size_t start = i++;
            if (c == '0' && i < n && (line_utf8[i] == 'x' || line_utf8[i] == 'X')) {
                ++i;
                while (i < n && std::isxdigit(static_cast<unsigned char>(line_utf8[i]))) {
                    ++i;
                }
            } else {
                while (i < n && ((line_utf8[i] >= '0' && line_utf8[i] <= '9') || line_utf8[i] == '.')) {
                    if (line_utf8[i] == '.' && i + 1u < n && line_utf8[i + 1u] == '.') {
                        break; // aralık operatörü (a..b)
                    }
                    ++i;
                }
            }
            pushTok(start, i - start, BCS_TOK_NUMBER, 0u);
            continue;
        }

        // Tanımlayıcı, anahtar sözcük veya yerleşik tip
        if (IsIdentStart(c)) {
            const size_t start = i++;
            while (i < n && ((line_utf8[i] >= 'a' && line_utf8[i] <= 'z') ||
                             (line_utf8[i] >= 'A' && line_utf8[i] <= 'Z') ||
                             (line_utf8[i] >= '0' && line_utf8[i] <= '9') ||
                             line_utf8[i] == '_')) {
                ++i;
            }
            const std::string_view word(line_utf8 + start, i - start);
            if (IsBoostKeyword(word, file_kind)) {
                pushTok(start, i - start, BCS_TOK_KEYWORD, 0u);
            } else if (IsBoostType(word)) {
                pushTok(start, i - start, BCS_TOK_TYPE, 0u);
            } else {
                pushTok(start, i - start, BCS_TOK_IDENTIFIER, 0u);
            }
            continue;
        }

        // İki karakterli operatörler (->, .., ==, !=, <=, >=)
        if (i + 1u < n) {
            const char c2 = line_utf8[i + 1u];
            if ((c == '-' && c2 == '>') || (c == '.' && c2 == '.') ||
                (c == '=' && c2 == '=') || (c == '!' && c2 == '=') ||
                (c == '<' && c2 == '=') || (c == '>' && c2 == '=')) {
                pushTok(i, 2u, BCS_TOK_OPERATOR, 0u);
                i += 2u;
                continue;
            }
        }

        // Tek karakterli noktalama veya operatör
        if (std::strchr("()[]{},;:.", c) != nullptr) {
            pushTok(i, 1u, BCS_TOK_PUNCT, 0u);
        } else {
            pushTok(i, 1u, BCS_TOK_OPERATOR, 0u);
        }
        ++i;
    }

    *out_count = written;
    return BCS_OK;
}

BCS_API int32_t BCS_CALL bcs_run_shell_build(
    const char* mode,
    const char* script_or_target,
    char*       out_log,
    uint32_t    log_cap
) {
    if (out_log != nullptr && log_cap > 0u) {
        out_log[0] = '\0';
    }
    if (mode == nullptr || script_or_target == nullptr || script_or_target[0] == '\0') {
        return BCS_ERR_INVALID_ARG;
    }

    std::string m(mode);
    for (char& ch : m) {
        if (ch >= 'A' && ch <= 'Z') {
            ch = static_cast<char>(ch - 'A' + 'a');
        }
    }

    const std::wstring wPayload = bcs::internal::Utf8ToWide(script_or_target);
    std::wstring app;
    std::wstring cmd;

    if (m == "cmd") {
        app = L"C:\\Windows\\System32\\cmd.exe";
        cmd = L"cmd.exe /d /s /c \"chcp 65001 >nul && " + wPayload + L"\"";
    } else if (m == "bash") {
        app = FindBashExecutable();
        if (app.empty()) {
            bcs::internal::CopyStringBounded(out_log, log_cap, "bash.exe bulunamadi.");
            return BCS_ERR_FILE_NOT_FOUND;
        }
        cmd = QuoteArgW(app) + L" -lc " + QuoteArgW(wPayload);
    } else {
        bcs::internal::CopyStringBounded(out_log, log_cap, "Gecersiz mode (yalnizca 'cmd' veya 'bash').");
        return BCS_ERR_INVALID_ARG;
    }

    std::string log;
    uint32_t exitCode = 1u;
    const int32_t runRc = bcs::internal::RunProcessCapture(app, cmd, log, exitCode, 180000u);
    bcs::internal::CopyStringBounded(out_log, log_cap, log);

    if (runRc != BCS_OK || exitCode != 0u) {
        return BCS_ERR_PROCESS_FAILED;
    }
    return BCS_OK;
}

} // extern "C"
