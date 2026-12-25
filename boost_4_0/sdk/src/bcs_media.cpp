/**
 * @file    bcs_media.cpp
 * @module  Boost.CoreSDK.Media
 * @purpose PNG/JPG görsel yükleme (stb_image), MP3/WAV ses çözümleme ve oynatma (miniaudio)
 *          ile Windows Media Foundation tabanlı MP4 inceleme ve ilk kare RGBA çıkarımını sağlar.
 */
#include "bcs_internal.hpp"
#include "bcs_api.h"

#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <propvarutil.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <mutex>

// Üçüncü parti tek başlıklı (single-header) kütüphanelerdeki dahili uyarıları izole eder.
#pragma warning(push, 0)
#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>

#define MINIAUDIO_IMPLEMENTATION
#include <miniaudio.h>
#pragma warning(pop)

using Microsoft::WRL::ComPtr;

namespace {

/** @brief Küresel ses oynatma oturumu (miniaudio engine + sound + kilit). */
struct AudioSession {
    std::mutex mutex;
    ma_engine  engine{};
    ma_sound   sound{};
    bool       engineInitialized = false;
    bool       soundInitialized  = false;

    ~AudioSession() noexcept {
        StopInternal();
    }

    void StopInternal() noexcept {
        if (soundInitialized) {
            ma_sound_stop(&sound);
            ma_sound_uninit(&sound);
            soundInitialized = false;
        }
        if (engineInitialized) {
            ma_engine_uninit(&engine);
            engineInitialized = false;
        }
    }
};

AudioSession g_audioSession;

/** @brief COM yaşam döngüsünü iş parçacığı güvenli kapatan RAII sarmalayıcısı. */
struct ComScopeGuard {
    bool shouldUninit = false;
    ComScopeGuard() noexcept {
        const HRESULT hr = ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (SUCCEEDED(hr)) {
            shouldUninit = true;
        }
    }
    ~ComScopeGuard() noexcept {
        if (shouldUninit) {
            ::CoUninitialize();
        }
    }
};

/** @brief Media Foundation başlangıç/kapanış eşleşmesini garanti eden RAII sarmalayıcısı. */
struct MfScopeGuard {
    bool started = false;
    MfScopeGuard() noexcept {
        if (SUCCEEDED(::MFStartup(MF_VERSION, MFSTARTUP_LITE))) {
            started = true;
        }
    }
    ~MfScopeGuard() noexcept {
        if (started) {
            ::MFShutdown();
        }
    }
};

/** @brief IMFMediaBuffer kilit/kilit-açma çiftini sızdırmadan yönetir. */
struct MfBufferLock {
    IMFMediaBuffer* buffer = nullptr;
    BYTE*           data   = nullptr;
    DWORD           maxLen = 0u;
    DWORD           curLen = 0u;
    bool            locked = false;

    explicit MfBufferLock(IMFMediaBuffer* buf) noexcept : buffer(buf) {}
    ~MfBufferLock() noexcept {
        if (locked && buffer != nullptr) {
            buffer->Unlock();
        }
    }
    HRESULT Lock() noexcept {
        if (buffer == nullptr) {
            return E_POINTER;
        }
        const HRESULT hr = buffer->Lock(&data, &maxLen, &curLen);
        locked = SUCCEEDED(hr);
        return hr;
    }
};

/** @brief Dosyanın ilk birkaç sihirli baytından PNG/JPG/BMP/TGA/GIF format adını belirler. */
const char* DetectImageFormat(const wchar_t* widePath, std::string_view fallbackExt) noexcept {
    FILE* fp = _wfopen(widePath, L"rb");
    if (fp != nullptr) {
        uint8_t sig[12]{};
        const size_t n = std::fread(sig, 1u, sizeof(sig), fp);
        std::fclose(fp);
        if (n >= 8u && sig[0] == 0x89u && sig[1] == 0x50u && sig[2] == 0x4Eu && sig[3] == 0x47u) {
            return "PNG";
        }
        if (n >= 3u && sig[0] == 0xFFu && sig[1] == 0xD8u && sig[2] == 0xFFu) {
            return "JPEG";
        }
        if (n >= 2u && sig[0] == 'B' && sig[1] == 'M') {
            return "BMP";
        }
        if (n >= 6u && sig[0] == 'G' && sig[1] == 'I' && sig[2] == 'F') {
            return "GIF";
        }
    }
    if (fallbackExt == ".png") return "PNG";
    if (fallbackExt == ".jpg" || fallbackExt == ".jpeg") return "JPEG";
    if (fallbackExt == ".bmp") return "BMP";
    if (fallbackExt == ".tga") return "TGA";
    if (fallbackExt == ".hdr") return "HDR";
    return "IMAGE";
}

/** @brief Media Foundation video alt tür GUID değerini okunabilir kodek dizgisine çevirir. */
const char* SubtypeGuidToCodecName(const GUID& subtype) noexcept {
    if (subtype == MFVideoFormat_H264) return "H.264/AVC";
    if (subtype == MFVideoFormat_HEVC) return "H.265/HEVC";
    if (subtype == MFVideoFormat_VP90) return "VP9";
    if (subtype == MFVideoFormat_VP80) return "VP8";
    if (subtype == MFVideoFormat_AV1)  return "AV1";
    if (subtype == MFVideoFormat_MP4V) return "MPEG-4 Part 2";
    if (subtype == MFVideoFormat_MJPG) return "MJPEG";
    if (subtype == MFVideoFormat_RGB32) return "RGB32";
    if (subtype == MFVideoFormat_NV12) return "NV12";
    return "MP4/Video";
}

/** @brief PROPVARIANT üzerinden 100-ns medya süresini saniyeye dönüştürür. */
double QueryDurationSeconds(IMFSourceReader* reader) noexcept {
    PROPVARIANT var;
    PropVariantInit(&var);
    double seconds = 0.0;
    const HRESULT hr = reader->GetPresentationAttribute(
        static_cast<DWORD>(MF_SOURCE_READER_MEDIASOURCE),
        MF_PD_DURATION,
        &var
    );
    if (SUCCEEDED(hr) && var.vt == VT_UI8) {
        seconds = static_cast<double>(var.uhVal.QuadPart) / 10000000.0;
    }
    PropVariantClear(&var);
    return seconds;
}

/** @brief UTF-8 yolu std::fopen ile açıp stb_image için FILE* tutamacı üretir (Türkçe yol uyumlu). */
FILE* OpenFileUtf8Read(const char* utf8Path) noexcept {
    const std::wstring wide = bcs::internal::Utf8ToWide(utf8Path);
    if (wide.empty()) {
        return nullptr;
    }
    return _wfopen(wide.c_str(), L"rb");
}

} // namespace

extern "C" {

BCS_API int32_t BCS_CALL bcs_image_probe(const char* utf8_path, BcsImageInfo* out_info) {
    if (utf8_path == nullptr || utf8_path[0] == '\0' || out_info == nullptr) {
        return BCS_ERR_INVALID_ARG;
    }
    std::memset(out_info, 0, sizeof(*out_info));

    uint64_t diskSize = 0u;
    if (!bcs::internal::QueryFileSizeUtf8(utf8_path, diskSize)) {
        return BCS_ERR_FILE_NOT_FOUND;
    }

    FILE* fp = OpenFileUtf8Read(utf8_path);
    if (fp == nullptr) {
        return BCS_ERR_IO;
    }

    int w = 0;
    int h = 0;
    int comp = 0;
    const int ok = stbi_info_from_file(fp, &w, &h, &comp);
    const int hdr = stbi_is_hdr_from_file(fp);
    std::fclose(fp);

    if (!ok || w <= 0 || h <= 0) {
        return BCS_ERR_DECODE_FAILED;
    }

    const std::wstring wide = bcs::internal::Utf8ToWide(utf8_path);
    const std::string ext = bcs::internal::LowerExtensionUtf8(utf8_path);

    out_info->width          = static_cast<uint32_t>(w);
    out_info->height         = static_cast<uint32_t>(h);
    out_info->channels       = static_cast<uint32_t>(comp);
    out_info->is_hdr         = hdr ? 1u : 0u;
    out_info->byte_size_rgba = static_cast<uint64_t>(w) * static_cast<uint64_t>(h) * 4ull;
    bcs::internal::CopyStringBounded(out_info->format, sizeof(out_info->format), DetectImageFormat(wide.c_str(), ext));
    return BCS_OK;
}

BCS_API int32_t BCS_CALL bcs_image_load_rgba(const char* utf8_path, uint8_t** out_pixels, BcsImageInfo* out_info) {
    if (utf8_path == nullptr || utf8_path[0] == '\0' || out_pixels == nullptr || out_info == nullptr) {
        return BCS_ERR_INVALID_ARG;
    }
    *out_pixels = nullptr;
    std::memset(out_info, 0, sizeof(*out_info));

    uint64_t diskSize = 0u;
    if (!bcs::internal::QueryFileSizeUtf8(utf8_path, diskSize)) {
        return BCS_ERR_FILE_NOT_FOUND;
    }

    FILE* fp = OpenFileUtf8Read(utf8_path);
    if (fp == nullptr) {
        return BCS_ERR_IO;
    }

    int w = 0;
    int h = 0;
    int comp = 0;
    // GPU dokuları ve pencere yüzeyleriyle doğrudan uyum için her zaman 4 kanallı RGBA8 döndürülür.
    stbi_uc* pixels = stbi_load_from_file(fp, &w, &h, &comp, STBI_rgb_alpha);
    std::fclose(fp);

    if (pixels == nullptr || w <= 0 || h <= 0) {
        if (pixels != nullptr) {
            stbi_image_free(pixels);
        }
        return BCS_ERR_DECODE_FAILED;
    }

    const std::wstring wide = bcs::internal::Utf8ToWide(utf8_path);
    const std::string ext = bcs::internal::LowerExtensionUtf8(utf8_path);

    *out_pixels              = pixels;
    out_info->width          = static_cast<uint32_t>(w);
    out_info->height         = static_cast<uint32_t>(h);
    out_info->channels       = 4u;
    out_info->is_hdr         = 0u;
    out_info->byte_size_rgba = static_cast<uint64_t>(w) * static_cast<uint64_t>(h) * 4ull;
    bcs::internal::CopyStringBounded(out_info->format, sizeof(out_info->format), DetectImageFormat(wide.c_str(), ext));
    return BCS_OK;
}

BCS_API void BCS_CALL bcs_image_free(uint8_t* pixels) {
    // stbi_image_free standart free() çağrısı yaptığından MP4 kare tamponlarıyla aynı havuzdan bırakılır.
    if (pixels != nullptr) {
        stbi_image_free(pixels);
    }
}

BCS_API int32_t BCS_CALL bcs_audio_probe(const char* utf8_path, BcsAudioInfo* out_info) {
    if (utf8_path == nullptr || utf8_path[0] == '\0' || out_info == nullptr) {
        return BCS_ERR_INVALID_ARG;
    }
    std::memset(out_info, 0, sizeof(*out_info));

    uint64_t diskSize = 0u;
    if (!bcs::internal::QueryFileSizeUtf8(utf8_path, diskSize)) {
        return BCS_ERR_FILE_NOT_FOUND;
    }

    const std::wstring widePath = bcs::internal::Utf8ToWide(utf8_path);
    ma_decoder decoder{};
    const ma_result initRes = ma_decoder_init_file_w(widePath.c_str(), nullptr, &decoder);
    if (initRes != MA_SUCCESS) {
        return BCS_ERR_DECODE_FAILED;
    }

    ma_uint64 totalFrames = 0u;
    ma_decoder_get_length_in_pcm_frames(&decoder, &totalFrames);

    out_info->sample_rate  = decoder.outputSampleRate;
    out_info->channels     = decoder.outputChannels;
    out_info->total_frames = static_cast<uint64_t>(totalFrames);
    out_info->duration_seconds = (decoder.outputSampleRate > 0u)
        ? static_cast<double>(totalFrames) / static_cast<double>(decoder.outputSampleRate)
        : 0.0;

    switch (decoder.outputFormat) {
        case ma_format_u8:  out_info->bits_per_sample = 8u; break;
        case ma_format_s16: out_info->bits_per_sample = 16u; break;
        case ma_format_s24: out_info->bits_per_sample = 24u; break;
        case ma_format_s32: out_info->bits_per_sample = 32u; break;
        case ma_format_f32: out_info->bits_per_sample = 32u; break;
        default:            out_info->bits_per_sample = 0u; break;
    }

    const std::string ext = bcs::internal::LowerExtensionUtf8(utf8_path);
    if (ext == ".mp3") {
        out_info->is_mp3 = 1u;
        bcs::internal::CopyStringBounded(out_info->format, sizeof(out_info->format), "MP3");
    } else if (ext == ".wav") {
        out_info->is_mp3 = 0u;
        bcs::internal::CopyStringBounded(out_info->format, sizeof(out_info->format), "WAV");
    } else if (ext == ".flac") {
        out_info->is_mp3 = 0u;
        bcs::internal::CopyStringBounded(out_info->format, sizeof(out_info->format), "FLAC");
    } else {
        out_info->is_mp3 = 0u;
        bcs::internal::CopyStringBounded(out_info->format, sizeof(out_info->format), "AUDIO");
    }

    ma_decoder_uninit(&decoder);
    return BCS_OK;
}

BCS_API int32_t BCS_CALL bcs_audio_play_file(const char* utf8_path, float volume, int32_t loop_flag) {
    if (utf8_path == nullptr || utf8_path[0] == '\0') {
        return BCS_ERR_INVALID_ARG;
    }

    uint64_t diskSize = 0u;
    if (!bcs::internal::QueryFileSizeUtf8(utf8_path, diskSize)) {
        return BCS_ERR_FILE_NOT_FOUND;
    }

    std::lock_guard<std::mutex> guard(g_audioSession.mutex);
    g_audioSession.StopInternal();

    if (ma_engine_init(nullptr, &g_audioSession.engine) != MA_SUCCESS) {
        return BCS_ERR_AUDIO_FAILED;
    }
    g_audioSession.engineInitialized = true;

    const std::wstring widePath = bcs::internal::Utf8ToWide(utf8_path);
    const ma_uint32 flags = MA_SOUND_FLAG_STREAM | MA_SOUND_FLAG_ASYNC;
    if (ma_sound_init_from_file_w(&g_audioSession.engine, widePath.c_str(), flags, nullptr, nullptr, &g_audioSession.sound) != MA_SUCCESS) {
        g_audioSession.StopInternal();
        return BCS_ERR_DECODE_FAILED;
    }
    g_audioSession.soundInitialized = true;

    const float clampedVol = std::clamp(volume, 0.0f, 2.0f);
    ma_sound_set_volume(&g_audioSession.sound, clampedVol);
    ma_sound_set_looping(&g_audioSession.sound, loop_flag ? MA_TRUE : MA_FALSE);

    if (ma_sound_start(&g_audioSession.sound) != MA_SUCCESS) {
        g_audioSession.StopInternal();
        return BCS_ERR_AUDIO_FAILED;
    }
    return BCS_OK;
}

BCS_API int32_t BCS_CALL bcs_audio_stop(void) {
    std::lock_guard<std::mutex> guard(g_audioSession.mutex);
    g_audioSession.StopInternal();
    return BCS_OK;
}

BCS_API int32_t BCS_CALL bcs_video_probe_mp4(const char* utf8_path, BcsVideoInfo* out_info) {
    if (utf8_path == nullptr || utf8_path[0] == '\0' || out_info == nullptr) {
        return BCS_ERR_INVALID_ARG;
    }
    std::memset(out_info, 0, sizeof(*out_info));

    uint64_t fileSize = 0u;
    if (!bcs::internal::QueryFileSizeUtf8(utf8_path, fileSize)) {
        return BCS_ERR_FILE_NOT_FOUND;
    }
    out_info->file_size_bytes = fileSize;

    ComScopeGuard com;
    MfScopeGuard mf;
    if (!mf.started) {
        return BCS_ERR_DEVICE_FAILED;
    }

    const std::wstring widePath = bcs::internal::Utf8ToWide(utf8_path);
    ComPtr<IMFSourceReader> reader;
    if (FAILED(::MFCreateSourceReaderFromURL(widePath.c_str(), nullptr, &reader))) {
        return BCS_ERR_DECODE_FAILED;
    }

    ComPtr<IMFMediaType> nativeVideoType;
    if (FAILED(reader->GetNativeMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), 0u, &nativeVideoType))) {
        return BCS_ERR_UNSUPPORTED_FORMAT;
    }

    GUID subtype = GUID_NULL;
    if (SUCCEEDED(nativeVideoType->GetGUID(MF_MT_SUBTYPE, &subtype))) {
        bcs::internal::CopyStringBounded(out_info->codec, sizeof(out_info->codec), SubtypeGuidToCodecName(subtype));
    } else {
        bcs::internal::CopyStringBounded(out_info->codec, sizeof(out_info->codec), "MP4/Video");
    }

    UINT32 w = 0u;
    UINT32 h = 0u;
    if (SUCCEEDED(::MFGetAttributeSize(nativeVideoType.Get(), MF_MT_FRAME_SIZE, &w, &h))) {
        out_info->width = w;
        out_info->height = h;
        out_info->stride_bytes = w * 4u;
    }

    UINT32 fpsNum = 0u;
    UINT32 fpsDen = 1u;
    if (SUCCEEDED(::MFGetAttributeRatio(nativeVideoType.Get(), MF_MT_FRAME_RATE, &fpsNum, &fpsDen)) && fpsDen > 0u) {
        out_info->fps_num = fpsNum;
        out_info->fps_den = fpsDen;
    }

    out_info->duration_seconds = QueryDurationSeconds(reader.Get());

    ComPtr<IMFMediaType> audioType;
    if (SUCCEEDED(reader->GetNativeMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM), 0u, &audioType))) {
        out_info->has_audio_stream = 1u;
    }

    return BCS_OK;
}

BCS_API int32_t BCS_CALL bcs_video_extract_first_frame_rgba(
    const char*   utf8_path,
    uint8_t**     out_pixels,
    BcsVideoInfo* out_info
) {
    if (utf8_path == nullptr || utf8_path[0] == '\0' || out_pixels == nullptr || out_info == nullptr) {
        return BCS_ERR_INVALID_ARG;
    }
    *out_pixels = nullptr;
    std::memset(out_info, 0, sizeof(*out_info));

    uint64_t fileSize = 0u;
    if (!bcs::internal::QueryFileSizeUtf8(utf8_path, fileSize)) {
        return BCS_ERR_FILE_NOT_FOUND;
    }
    out_info->file_size_bytes = fileSize;

    ComScopeGuard com;
    MfScopeGuard mf;
    if (!mf.started) {
        return BCS_ERR_DEVICE_FAILED;
    }

    // Renk uzayı dönüşümünü (NV12 -> RGB32) donanım/MF işlemcisine devreder.
    ComPtr<IMFAttributes> attrs;
    if (FAILED(::MFCreateAttributes(&attrs, 1u))) {
        return BCS_ERR_DEVICE_FAILED;
    }
    attrs->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);

    const std::wstring widePath = bcs::internal::Utf8ToWide(utf8_path);
    ComPtr<IMFSourceReader> reader;
    if (FAILED(::MFCreateSourceReaderFromURL(widePath.c_str(), attrs.Get(), &reader))) {
        return BCS_ERR_DECODE_FAILED;
    }

    // Önce yerel kodek ve ses akışı bilgisini topla.
    ComPtr<IMFMediaType> nativeType;
    if (SUCCEEDED(reader->GetNativeMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), 0u, &nativeType))) {
        GUID subtype = GUID_NULL;
        if (SUCCEEDED(nativeType->GetGUID(MF_MT_SUBTYPE, &subtype))) {
            bcs::internal::CopyStringBounded(out_info->codec, sizeof(out_info->codec), SubtypeGuidToCodecName(subtype));
        }
        UINT32 fpsNum = 0u;
        UINT32 fpsDen = 1u;
        if (SUCCEEDED(::MFGetAttributeRatio(nativeType.Get(), MF_MT_FRAME_RATE, &fpsNum, &fpsDen)) && fpsDen > 0u) {
            out_info->fps_num = fpsNum;
            out_info->fps_den = fpsDen;
        }
    }

    ComPtr<IMFMediaType> audioType;
    if (SUCCEEDED(reader->GetNativeMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM), 0u, &audioType))) {
        out_info->has_audio_stream = 1u;
    }
    out_info->duration_seconds = QueryDurationSeconds(reader.Get());

    ComPtr<IMFMediaType> rgbType;
    if (FAILED(::MFCreateMediaType(&rgbType))) {
        return BCS_ERR_DEVICE_FAILED;
    }
    rgbType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    rgbType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
    if (FAILED(reader->SetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), nullptr, rgbType.Get()))) {
        return BCS_ERR_UNSUPPORTED_FORMAT;
    }

    ComPtr<IMFMediaType> actualType;
    if (FAILED(reader->GetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), &actualType))) {
        return BCS_ERR_DECODE_FAILED;
    }

    UINT32 w = 0u;
    UINT32 h = 0u;
    if (FAILED(::MFGetAttributeSize(actualType.Get(), MF_MT_FRAME_SIZE, &w, &h)) || w == 0u || h == 0u) {
        return BCS_ERR_DECODE_FAILED;
    }

    LONG srcStride = static_cast<LONG>(w * 4u);
    UINT32 rawStride = 0u;
    if (SUCCEEDED(actualType->GetUINT32(MF_MT_DEFAULT_STRIDE, &rawStride))) {
        srcStride = static_cast<LONG>(rawStride);
    }

    // İlk dolu video karesini oku (bazı MP4 kapsayıcılarında ilk ReadSample bayrak dönüşü yapabilir).
    ComPtr<IMFSample> sample;
    for (int attempt = 0; attempt < 8; ++attempt) {
        DWORD streamFlags = 0u;
        LONGLONG timestamp = 0;
        sample.Reset();
        const HRESULT hr = reader->ReadSample(
            static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM),
            0u, nullptr, &streamFlags, &timestamp, &sample
        );
        if (FAILED(hr) || (streamFlags & MF_SOURCE_READERF_ENDOFSTREAM) != 0u) {
            break;
        }
        if (sample) {
            break;
        }
    }

    if (!sample) {
        return BCS_ERR_DECODE_FAILED;
    }

    ComPtr<IMFMediaBuffer> mediaBuffer;
    if (FAILED(sample->ConvertToContiguousBuffer(&mediaBuffer))) {
        return BCS_ERR_DECODE_FAILED;
    }

    MfBufferLock lock(mediaBuffer.Get());
    if (FAILED(lock.Lock()) || lock.data == nullptr) {
        return BCS_ERR_DECODE_FAILED;
    }

    const size_t dstRowBytes = static_cast<size_t>(w) * 4u;
    const size_t dstTotalBytes = dstRowBytes * static_cast<size_t>(h);
    uint8_t* rgba = static_cast<uint8_t*>(std::malloc(dstTotalBytes));
    if (rgba == nullptr) {
        return BCS_ERR_OUT_OF_MEMORY;
    }

    const bool bottomUp = srcStride < 0;
    const size_t absStride = static_cast<size_t>(bottomUp ? -srcStride : srcStride);
    const size_t requiredSrc = absStride * static_cast<size_t>(h);
    if (lock.curLen < requiredSrc && lock.curLen < dstTotalBytes) {
        std::free(rgba);
        return BCS_ERR_DECODE_FAILED;
    }
    const size_t effectiveStride = (lock.curLen >= requiredSrc) ? absStride : dstRowBytes;

    // Media Foundation RGB32 düzeni BGRX olduğundan kanal sırası RGBA8 biçimine çevrilir.
    for (uint32_t y = 0u; y < h; ++y) {
        const uint32_t srcY = bottomUp ? (h - 1u - y) : y;
        const uint8_t* srcRow = lock.data + static_cast<size_t>(srcY) * effectiveStride;
        uint8_t* dstRow = rgba + static_cast<size_t>(y) * dstRowBytes;
        for (uint32_t x = 0u; x < w; ++x) {
            const uint8_t b = srcRow[x * 4u + 0u];
            const uint8_t g = srcRow[x * 4u + 1u];
            const uint8_t r = srcRow[x * 4u + 2u];
            dstRow[x * 4u + 0u] = r;
            dstRow[x * 4u + 1u] = g;
            dstRow[x * 4u + 2u] = b;
            dstRow[x * 4u + 3u] = 255u;
        }
    }

    *out_pixels                 = rgba;
    out_info->width             = w;
    out_info->height            = h;
    out_info->stride_bytes      = static_cast<uint32_t>(dstRowBytes);
    out_info->first_frame_bytes = static_cast<uint64_t>(dstTotalBytes);
    return BCS_OK;
}

} // extern "C"
