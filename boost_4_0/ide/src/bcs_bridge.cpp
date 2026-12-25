/**
 * @file    bcs_bridge.cpp
 * @module  BoostIDE.Core.BCS
 * @purpose `bcs.dll` (bcs_api.h C-ABI) baglantisi + Boost cok dilli tokenizer ve WIC/MCI/MF geri donusleri.
 */
#include "bcs_bridge.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mmsystem.h>
#include <wincodec.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <propvarutil.h>
#include <wrl/client.h>

#ifdef BOOST_HAS_BCS_HEADER
#include "bcs_api.h"
#endif

#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <string_view>
#include <unordered_set>

namespace boost_ide::bcs {

using Microsoft::WRL::ComPtr;

namespace {

std::string ToLowerAscii(std::string_view s) {
    std::string out(s);
    for (char& ch : out) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return out;
}

bool IsIdentStart(unsigned char ch) noexcept {
    return std::isalpha(ch) != 0 || ch == '_' || ch >= 0x80;
}

bool IsIdentPart(unsigned char ch) noexcept {
    return std::isalnum(ch) != 0 || ch == '_' || ch >= 0x80;
}

#if defined(BOOST_HAS_BCS_HEADER) && defined(BOOST_LINKED_BCS_LIB)
int32_t MapExtToBcsFileKind(const std::string& ext) noexcept {
    const std::string e = ToLowerAscii(ext);
    if (e == ".bsd")  return BCS_FILE_BSD;
    if (e == ".bsa")  return BCS_FILE_BSA;
    if (e == ".bscx") return BCS_FILE_BSCX;
    if (e == ".bib")  return BCS_FILE_BIB;
    return BCS_FILE_BST;
}

TokenKind MapBcsTokenKind(int32_t k) noexcept {
    switch (k) {
        case BCS_TOK_KEYWORD:    return TokenKind::Keyword;
        case BCS_TOK_TYPE:       return TokenKind::Type;
        case BCS_TOK_STRING:     return TokenKind::String;
        case BCS_TOK_NUMBER:     return TokenKind::Number;
        case BCS_TOK_COMMENT:    return TokenKind::Comment;
        case BCS_TOK_DIRECTIVE:  return TokenKind::Preprocessor;
        case BCS_TOK_OPERATOR:   return TokenKind::Operator;
        case BCS_TOK_PUNCT:      return TokenKind::Punctuation;
        default:                 return TokenKind::Plain;
    }
}
#endif

const std::unordered_set<std::string_view>& BoostKeywords() {
    static const std::unordered_set<std::string_view> kSet = {
        "fn", "func", "function", "let", "var", "const", "mut", "if", "else", "elif",
        "for", "while", "loop", "break", "continue", "return", "match", "case",
        "struct", "class", "enum", "impl", "trait", "import", "from", "use", "module",
        "pub", "priv", "async", "await", "try", "catch", "throw", "true", "false", "null",
        "nil", "self", "this", "new", "delete", "in", "as", "and", "or", "not", "export",
        "extern", "static", "public", "private", "override", "virtual", "namespace",
        "template", "typename", "switch", "default", "do", "discard", "cbuffer"
    };
    return kSet;
}

const std::unordered_set<std::string_view>& BoostTypes() {
    static const std::unordered_set<std::string_view> kSet = {
        "i8", "i16", "i32", "i64", "u8", "u16", "u32", "u64",
        "f32", "f64", "int", "float", "double", "bool", "char", "void",
        "str", "string", "String", "Vec", "Map", "Set", "Result", "Option",
        "float2", "float3", "float4", "float4x4", "uint", "uint2", "uint3", "uint4",
        "Texture2D", "SamplerState", "SV_Position", "SV_Target", "Window", "Button", "Label"
    };
    return kSet;
}

void TokenizeJsonLine(const std::string& line, std::vector<SyntaxToken>& out) {
    const uint32_t n = static_cast<uint32_t>(line.size());
    uint32_t i = 0;
    while (i < n) {
        const unsigned char c = static_cast<unsigned char>(line[i]);
        if (std::isspace(c)) { ++i; continue; }
        if (c == '"') {
            const uint32_t start = i++;
            while (i < n) {
                if (line[i] == '\\' && i + 1 < n) { i += 2; continue; }
                if (line[i] == '"') { ++i; break; }
                ++i;
            }
            uint32_t look = i;
            while (look < n && std::isspace(static_cast<unsigned char>(line[look]))) ++look;
            out.push_back({ start, i - start, (look < n && line[look] == ':') ? TokenKind::Type : TokenKind::String });
            continue;
        }
        if (std::isdigit(c) || (c == '-' && i + 1 < n && std::isdigit(static_cast<unsigned char>(line[i + 1])))) {
            const uint32_t start = i++;
            while (i < n && (std::isdigit(static_cast<unsigned char>(line[i])) || line[i] == '.' || line[i] == 'e' || line[i] == 'E' || line[i] == '+' || line[i] == '-')) ++i;
            out.push_back({ start, i - start, TokenKind::Number });
            continue;
        }
        if (std::isalpha(c)) {
            const uint32_t start = i++;
            while (i < n && std::isalpha(static_cast<unsigned char>(line[i]))) ++i;
            out.push_back({ start, i - start, TokenKind::Keyword });
            continue;
        }
        out.push_back({ i, 1, TokenKind::Punctuation });
        ++i;
    }
}

void TokenizeMarkdownLine(const std::string& line, std::vector<SyntaxToken>& out) {
    if (line.empty()) return;
    if (line[0] == '#') { out.push_back({ 0, static_cast<uint32_t>(line.size()), TokenKind::Keyword }); return; }
    if (line.size() >= 3 && line.compare(0, 3, "```") == 0) {
        out.push_back({ 0, static_cast<uint32_t>(line.size()), TokenKind::Comment });
        return;
    }
    uint32_t i = 0;
    const uint32_t n = static_cast<uint32_t>(line.size());
    while (i < n) {
        if (line[i] == '`') {
            const uint32_t start = i++;
            while (i < n && line[i] != '`') ++i;
            if (i < n) ++i;
            out.push_back({ start, i - start, TokenKind::String });
            continue;
        }
        if (line[i] == '*' || line[i] == '-' || line[i] == '>') {
            out.push_back({ i, 1, TokenKind::Operator });
            ++i;
            continue;
        }
        const uint32_t start = i++;
        while (i < n && line[i] != '`' && line[i] != '*') ++i;
        out.push_back({ start, i - start, TokenKind::Plain });
    }
}

void TokenizeCodeLine(const std::string& line, std::vector<SyntaxToken>& out) {
    const uint32_t n = static_cast<uint32_t>(line.size());
    uint32_t i = 0;
    const auto& keywords = BoostKeywords();
    const auto& types = BoostTypes();
    while (i < n) {
        const unsigned char c = static_cast<unsigned char>(line[i]);
        if (std::isspace(c)) { ++i; continue; }
        if ((c == '/' && i + 1 < n && line[i + 1] == '/') ||
            (c == '/' && i + 1 < n && line[i + 1] == '*')) {
            out.push_back({ i, n - i, TokenKind::Comment });
            break;
        }
        if (c == '#' && i == 0) {
            out.push_back({ 0, n, TokenKind::Preprocessor });
            break;
        }
        if (c == '"' || c == '\'') {
            const char quote = line[i];
            const uint32_t start = i++;
            while (i < n) {
                if (line[i] == '\\' && i + 1 < n) { i += 2; continue; }
                if (line[i] == quote) { ++i; break; }
                ++i;
            }
            out.push_back({ start, i - start, TokenKind::String });
            continue;
        }
        if (std::isdigit(c)) {
            const uint32_t start = i++;
            while (i < n && (std::isalnum(static_cast<unsigned char>(line[i])) || line[i] == '.' || line[i] == '_')) ++i;
            out.push_back({ start, i - start, TokenKind::Number });
            continue;
        }
        if (IsIdentStart(c)) {
            const uint32_t start = i++;
            while (i < n && IsIdentPart(static_cast<unsigned char>(line[i]))) ++i;
            const std::string_view word(line.data() + start, i - start);
            uint32_t look = i;
            while (look < n && std::isspace(static_cast<unsigned char>(line[look]))) ++look;
            if (keywords.contains(word))                  out.push_back({ start, i - start, TokenKind::Keyword });
            else if (types.contains(word))                out.push_back({ start, i - start, TokenKind::Type });
            else if (look < n && line[look] == '(')       out.push_back({ start, i - start, TokenKind::Function });
            else                                          out.push_back({ start, i - start, TokenKind::Plain });
            continue;
        }
        out.push_back({ i, 1, std::strchr("+-*/%=<>!&|^~?:", line[i]) ? TokenKind::Operator : TokenKind::Punctuation });
        ++i;
    }
}

} // namespace

BcsBridge::~BcsBridge() {
    Shutdown();
}

std::wstring BcsBridge::Utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    const int needed = ::MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    if (needed <= 0) return {};
    std::wstring out(static_cast<size_t>(needed), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), out.data(), needed);
    return out;
}

std::string BcsBridge::WideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    const int needed = ::WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()),
                                             nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string out(static_cast<size_t>(needed), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), out.data(), needed, nullptr, nullptr);
    return out;
}

void BcsBridge::Initialize() {
#if defined(BOOST_HAS_BCS_HEADER) && defined(BOOST_LINKED_BCS_LIB)
    const char* ver = bcs_version();
    m_module = reinterpret_cast<void*>(::GetModuleHandleW(L"bcs.dll"));
    m_dllPath = "bcs.dll";
    m_statusText = std::string("bcs.dll v") + (ver ? ver : "?") + " (linked)";
#else
    m_statusText = "WIC/MCI/MF fallback aktif";
#endif
    if (SUCCEEDED(::MFStartup(MF_VERSION, MFSTARTUP_LITE))) {
        m_mfStarted = true;
    }
}

void BcsBridge::Shutdown() noexcept {
    StopAudio();
    if (m_mfStarted) {
        ::MFShutdown();
        m_mfStarted = false;
    }
    m_module = nullptr;
}

void BcsBridge::TokenizeLine(const std::string& line, const std::string& extension,
                             std::vector<SyntaxToken>& outTokens) const {
    outTokens.clear();
    if (line.empty()) return;

    const std::string ext = ToLowerAscii(extension);
    if (ext == ".json") { TokenizeJsonLine(line, outTokens); return; }
    if (ext == ".md")   { TokenizeMarkdownLine(line, outTokens); return; }

#if defined(BOOST_HAS_BCS_HEADER) && defined(BOOST_LINKED_BCS_LIB)
    if (ext == ".bst" || ext == ".bsd" || ext == ".bsa" || ext == ".bscx" || ext == ".bib") {
        BcsSyntaxToken raw[256]{};
        uint32_t count = 0;
        const int32_t rc = bcs_syntax_tokenize_line(line.c_str(), MapExtToBcsFileKind(ext), raw, 256, &count);
        if (rc == BCS_OK && count > 0) {
            const auto& kws = BoostKeywords();
            const auto& types = BoostTypes();
            outTokens.reserve(count);
            for (uint32_t i = 0; i < count; ++i) {
                if (raw[i].offset + raw[i].length <= line.size()) {
                    TokenKind kind = MapBcsTokenKind(raw[i].kind);
                    // bcs.dll tanimlayici olarak donen modern Boost anahtar kelimelerini/fonksiyonlarini zenginlestir.
                    if (kind == TokenKind::Plain) {
                        const std::string_view word(line.data() + raw[i].offset, raw[i].length);
                        if (kws.contains(word)) {
                            kind = TokenKind::Keyword;
                        } else if (types.contains(word)) {
                            kind = TokenKind::Type;
                        } else {
                            uint32_t look = raw[i].offset + raw[i].length;
                            while (look < line.size() && std::isspace(static_cast<unsigned char>(line[look]))) ++look;
                            if (look < line.size() && line[look] == '(') {
                                kind = TokenKind::Function;
                            }
                        }
                    }
                    outTokens.push_back({ raw[i].offset, raw[i].length, kind });
                }
            }
            if (!outTokens.empty()) return;
        }
    }
#endif
    TokenizeCodeLine(line, outTokens);
}

bool BcsBridge::LoadImageRGBA(const std::wstring& path, ImageRGBA& outImage, std::string& outError) const {
    outImage = {};
    if (path.empty()) { outError = "Dosya yolu bos."; return false; }

#if defined(BOOST_HAS_BCS_HEADER) && defined(BOOST_LINKED_BCS_LIB)
    {
        uint8_t* pixels = nullptr;
        BcsImageInfo info{};
        const std::string utf8 = WideToUtf8(path);
        if (bcs_image_load_rgba(utf8.c_str(), &pixels, &info) == BCS_OK &&
            pixels != nullptr && info.width > 0 && info.height > 0) {
            const size_t bytes = static_cast<size_t>(info.width) * info.height * 4u;
            outImage.width = info.width;
            outImage.height = info.height;
            outImage.pixels.assign(pixels, pixels + bytes);
            outImage.backend = "bcs.dll (stb_image)";
            bcs_image_free(pixels);
            return true;
        }
    }
#endif

    // Geri donus: Windows Imaging Component (WIC).
    ComPtr<IWICImagingFactory> factory;
    if (FAILED(::CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)))) {
        outError = "WIC fabrikasi olusturulamadi.";
        return false;
    }
    ComPtr<IWICBitmapDecoder> decoder;
    if (FAILED(factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
                                                  WICDecodeMetadataCacheOnLoad, &decoder))) {
        outError = "Goruntu dosyasi acilamadi.";
        return false;
    }
    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, &frame))) { outError = "Goruntu karesi okunamadi."; return false; }
    ComPtr<IWICFormatConverter> converter;
    if (FAILED(factory->CreateFormatConverter(&converter)) ||
        FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppRGBA,
                                     WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
        outError = "RGBA8 donusumu basarisiz.";
        return false;
    }
    UINT w = 0, h = 0;
    if (FAILED(converter->GetSize(&w, &h)) || w == 0 || h == 0 || w > 8192 || h > 8192) {
        outError = "Goruntu boyutlari gecersiz.";
        return false;
    }
    outImage.pixels.resize(static_cast<size_t>(w) * h * 4u);
    if (FAILED(converter->CopyPixels(nullptr, w * 4u, static_cast<UINT>(outImage.pixels.size()), outImage.pixels.data()))) {
        outImage.pixels.clear();
        outError = "Piksel kopyalama basarisiz.";
        return false;
    }
    outImage.width = w;
    outImage.height = h;
    outImage.backend = "WIC (DX12 SRV)";
    return true;
}

bool BcsBridge::PlayAudioFile(const std::wstring& path, std::string& outBackend, std::string& outError) {
    StopAudio();
    if (path.empty()) { outError = "Ses dosyasi yolu bos."; return false; }

#if defined(BOOST_HAS_BCS_HEADER) && defined(BOOST_LINKED_BCS_LIB)
    if (bcs_audio_play_file(WideToUtf8(path).c_str(), 1.0f, 0) == BCS_OK) {
        outBackend = "bcs.dll (miniaudio)";
        return true;
    }
#endif

    const std::wstring openCmd = L"open \"" + path + L"\" alias boost_audio";
    const MCIERROR openErr = ::mciSendStringW(openCmd.c_str(), nullptr, 0, nullptr);
    if (openErr != 0) {
        wchar_t msg[256]{};
        ::mciGetErrorStringW(openErr, msg, 256);
        outError = "MCI acilamadi: " + WideToUtf8(msg);
        return false;
    }
    ::mciSendStringW(L"set boost_audio time format milliseconds", nullptr, 0, nullptr);
    if (::mciSendStringW(L"play boost_audio", nullptr, 0, nullptr) != 0) {
        ::mciSendStringW(L"close boost_audio", nullptr, 0, nullptr);
        outError = "Ses oynatma baslatilamadi.";
        return false;
    }
    m_mciActive = true;
    outBackend = "WinMM MCI";
    return true;
}

void BcsBridge::StopAudio() noexcept {
#if defined(BOOST_HAS_BCS_HEADER) && defined(BOOST_LINKED_BCS_LIB)
    bcs_audio_stop();
#endif
    if (m_mciActive) {
        ::mciSendStringW(L"stop boost_audio", nullptr, 0, nullptr);
        ::mciSendStringW(L"close boost_audio", nullptr, 0, nullptr);
        m_mciActive = false;
    }
}

bool BcsBridge::QueryAudioStatus(double& outPosSec, double& outDurationSec, bool& outPlaying) const {
    outPosSec = 0.0;
    outDurationSec = 0.0;
    outPlaying = false;
    if (!m_mciActive) return false;
    wchar_t buf[128]{};
    if (::mciSendStringW(L"status boost_audio mode", buf, 128, nullptr) == 0)
        outPlaying = (_wcsicmp(buf, L"playing") == 0);
    if (::mciSendStringW(L"status boost_audio position", buf, 128, nullptr) == 0)
        outPosSec = _wtof(buf) / 1000.0;
    if (::mciSendStringW(L"status boost_audio length", buf, 128, nullptr) == 0)
        outDurationSec = _wtof(buf) / 1000.0;
    return true;
}

bool BcsBridge::ProbeVideoMp4(const std::wstring& path, VideoInfo& outInfo, std::string& outError) const {
    outInfo = {};
    if (path.empty()) { outError = "Video dosyasi yolu bos."; return false; }

#if defined(BOOST_HAS_BCS_HEADER) && defined(BOOST_LINKED_BCS_LIB)
    {
        uint8_t* framePx = nullptr;
        BcsVideoInfo vinfo{};
        const std::string utf8 = WideToUtf8(path);
        if (bcs_video_extract_first_frame_rgba(utf8.c_str(), &framePx, &vinfo) == BCS_OK) {
            outInfo.width = vinfo.width;
            outInfo.height = vinfo.height;
            outInfo.durationSec = vinfo.duration_seconds;
            outInfo.fps = (vinfo.fps_den > 0) ? (static_cast<double>(vinfo.fps_num) / vinfo.fps_den) : 0.0;
            outInfo.codec = vinfo.codec;
            outInfo.backend = "bcs.dll (Media Foundation)";
            if (framePx != nullptr && vinfo.width > 0 && vinfo.height > 0) {
                const size_t bytes = static_cast<size_t>(vinfo.width) * vinfo.height * 4u;
                outInfo.firstFrame.width = vinfo.width;
                outInfo.firstFrame.height = vinfo.height;
                outInfo.firstFrame.pixels.assign(framePx, framePx + bytes);
                outInfo.firstFrame.backend = "bcs.dll";
                bcs_image_free(framePx);
            }
            return true;
        }
    }
#endif

    if (!m_mfStarted) { outError = "Media Foundation baslatilamadi."; return false; }
    ComPtr<IMFAttributes> attrs;
    if (FAILED(::MFCreateAttributes(&attrs, 2))) { outError = "MF ozellikleri olusturulamadi."; return false; }
    attrs->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);

    ComPtr<IMFSourceReader> reader;
    if (FAILED(::MFCreateSourceReaderFromURL(path.c_str(), attrs.Get(), &reader))) {
        outError = "MP4 dosyasi acilamadi.";
        return false;
    }
    PROPVARIANT var{};
    PropVariantInit(&var);
    if (SUCCEEDED(reader->GetPresentationAttribute(static_cast<DWORD>(MF_SOURCE_READER_MEDIASOURCE),
                                                   MF_PD_DURATION, &var))) {
        if (var.vt == VT_UI8) outInfo.durationSec = static_cast<double>(var.uhVal.QuadPart) / 10000000.0;
        PropVariantClear(&var);
    }
    ComPtr<IMFMediaType> nativeType;
    if (SUCCEEDED(reader->GetNativeMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), 0, &nativeType))) {
        UINT32 w = 0, h = 0;
        if (SUCCEEDED(::MFGetAttributeSize(nativeType.Get(), MF_MT_FRAME_SIZE, &w, &h))) {
            outInfo.width = w; outInfo.height = h;
        }
        UINT32 num = 0, den = 0;
        if (SUCCEEDED(::MFGetAttributeRatio(nativeType.Get(), MF_MT_FRAME_RATE, &num, &den)) && den > 0) {
            outInfo.fps = static_cast<double>(num) / static_cast<double>(den);
        }
        GUID subtype{};
        if (SUCCEEDED(nativeType->GetGUID(MF_MT_SUBTYPE, &subtype))) {
            if (subtype == MFVideoFormat_H264)      outInfo.codec = "H.264 / AVC";
            else if (subtype == MFVideoFormat_HEVC) outInfo.codec = "H.265 / HEVC";
            else                                    outInfo.codec = "MediaFoundation Video";
        }
    }
    outInfo.backend = "Media Foundation";
    return true;
}

} // namespace boost_ide::bcs
