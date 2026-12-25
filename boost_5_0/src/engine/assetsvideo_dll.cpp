/**
 * @file    assetsvideo_dll.cpp
 * @module  Engine.AssetsVideo
 * @purpose miniaudio ile MP3/WAV ses algilama ve oynatma + Windows Media Foundation ile
 *          MP4 video olcme (probe) ve ilk kareyi RGBA8 olarak cikarma saglar.
 */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <wrl/client.h>

#pragma warning(push, 0)
#define MINIAUDIO_IMPLEMENTATION
#include <miniaudio.h>
#pragma warning(pop)

#include "b5_api.h"

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>

namespace {

using Microsoft::WRL::ComPtr;

std::mutex g_audio_mtx;
ma_engine  g_engine{};
ma_sound   g_active_sound{};
bool       g_sound_ready = false;
bool       g_engine_ready = false;

std::wstring utf8_to_wide(const char* s) {
  if (!s || !*s) { return {}; }
  const int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
  if (n <= 1) { return {}; }
  std::wstring w(static_cast<size_t>(n - 1), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s, -1, w.data(), n);
  return w;
}

struct MfGuard {
  bool started = false;
  MfGuard() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    started = SUCCEEDED(MFStartup(MF_VERSION, MFSTARTUP_LITE));
  }
  ~MfGuard() {
    if (started) { MFShutdown(); }
    CoUninitialize();
  }
};

} // namespace

extern "C" {

B5_ASSETSVIDEO_API int32_t b5_audio_probe_file(const char* path_utf8, B5MediaInfo* out_info) {
  if (!path_utf8 || !out_info) {
    return B5_ERR_INVALID_ARG;
  }
  std::memset(out_info, 0, sizeof(*out_info));
  ma_decoder dec{};
  const std::wstring wpath = utf8_to_wide(path_utf8);
  if (ma_decoder_init_file_w(wpath.c_str(), nullptr, &dec) != MA_SUCCESS) {
    return B5_ERR_IO;
  }
  ma_uint64 frames = 0;
  ma_decoder_get_length_in_pcm_frames(&dec, &frames);
  out_info->sample_rate  = dec.outputSampleRate;
  out_info->channels     = dec.outputChannels;
  out_info->total_frames = frames;
  out_info->has_audio    = 1u;
  if (dec.outputSampleRate > 0) {
    out_info->duration_sec = static_cast<double>(frames) / static_cast<double>(dec.outputSampleRate);
  }
  ma_decoder_uninit(&dec);
  return B5_OK;
}

B5_ASSETSVIDEO_API int32_t b5_audio_play_file(const char* path_utf8) {
  if (!path_utf8 || !*path_utf8) {
    return B5_ERR_INVALID_ARG;
  }
  std::lock_guard<std::mutex> lock(g_audio_mtx);
  if (!g_engine_ready) {
    if (ma_engine_init(nullptr, &g_engine) != MA_SUCCESS) {
      return B5_ERR_RUNTIME;
    }
    g_engine_ready = true;
  }
  if (g_sound_ready) {
    ma_sound_uninit(&g_active_sound);
    g_sound_ready = false;
  }
  const std::wstring wpath = utf8_to_wide(path_utf8);
  if (ma_sound_init_from_file_w(&g_engine, wpath.c_str(), 0, nullptr, nullptr, &g_active_sound) != MA_SUCCESS) {
    return B5_ERR_IO;
  }
  g_sound_ready = true;
  if (ma_sound_start(&g_active_sound) != MA_SUCCESS) {
    ma_sound_uninit(&g_active_sound);
    g_sound_ready = false;
    return B5_ERR_RUNTIME;
  }
  return B5_OK;
}

B5_ASSETSVIDEO_API void b5_audio_stop(void) {
  std::lock_guard<std::mutex> lock(g_audio_mtx);
  if (g_sound_ready) {
    ma_sound_uninit(&g_active_sound);
    g_sound_ready = false;
  }
  if (g_engine_ready) {
    ma_engine_uninit(&g_engine);
    g_engine_ready = false;
  }
}

B5_ASSETSVIDEO_API int32_t b5_video_probe_mp4(const char* path_utf8, B5MediaInfo* out_info) {
  if (!path_utf8 || !out_info) {
    return B5_ERR_INVALID_ARG;
  }
  std::memset(out_info, 0, sizeof(*out_info));
  MfGuard mf;
  if (!mf.started) {
    return B5_ERR_RUNTIME;
  }
  ComPtr<IMFSourceReader> reader;
  if (FAILED(MFCreateSourceReaderFromURL(utf8_to_wide(path_utf8).c_str(), nullptr, &reader))) {
    return B5_ERR_IO;
  }

  ComPtr<IMFMediaType> vtype;
  if (SUCCEEDED(reader->GetNativeMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), 0, &vtype))) {
    UINT32 w = 0, h = 0;
    if (SUCCEEDED(MFGetAttributeSize(vtype.Get(), MF_MT_FRAME_SIZE, &w, &h))) {
      out_info->width  = w;
      out_info->height = h;
      out_info->has_video = 1u;
    }
  }
  ComPtr<IMFMediaType> atype;
  if (SUCCEEDED(reader->GetNativeMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM), 0, &atype))) {
    UINT32 sr = 0, ch = 0;
    atype->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &sr);
    atype->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &ch);
    out_info->sample_rate = sr;
    out_info->channels    = ch;
    out_info->has_audio   = 1u;
  }

  PROPVARIANT var{};
  PropVariantInit(&var);
  if (SUCCEEDED(reader->GetPresentationAttribute(static_cast<DWORD>(MF_SOURCE_READER_MEDIASOURCE),
                                                 MF_PD_DURATION, &var))) {
    if (var.vt == VT_UI8) {
      out_info->duration_sec = static_cast<double>(var.uhVal.QuadPart) / 10000000.0;
    }
    PropVariantClear(&var);
  }
  return (out_info->has_video || out_info->has_audio) ? B5_OK : B5_ERR_FORMAT;
}

B5_ASSETSVIDEO_API uint8_t* b5_video_extract_first_frame_rgba8(const char* path_utf8,
                                                               uint32_t* out_w, uint32_t* out_h) {
  if (!path_utf8 || !out_w || !out_h) {
    return nullptr;
  }
  *out_w = 0;
  *out_h = 0;
  MfGuard mf;
  if (!mf.started) {
    return nullptr;
  }
  ComPtr<IMFAttributes> attrs;
  if (FAILED(MFCreateAttributes(&attrs, 1))) {
    return nullptr;
  }
  attrs->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);

  ComPtr<IMFSourceReader> reader;
  if (FAILED(MFCreateSourceReaderFromURL(utf8_to_wide(path_utf8).c_str(), attrs.Get(), &reader))) {
    return nullptr;
  }
  ComPtr<IMFMediaType> rgb_type;
  if (FAILED(MFCreateMediaType(&rgb_type))) {
    return nullptr;
  }
  rgb_type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
  rgb_type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
  if (FAILED(reader->SetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM),
                                         nullptr, rgb_type.Get()))) {
    return nullptr;
  }
  ComPtr<IMFMediaType> cur;
  if (FAILED(reader->GetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), &cur))) {
    return nullptr;
  }
  UINT32 w = 0, h = 0;
  if (FAILED(MFGetAttributeSize(cur.Get(), MF_MT_FRAME_SIZE, &w, &h)) || w == 0 || h == 0) {
    return nullptr;
  }

  DWORD idx = 0, flags = 0;
  LONGLONG ts = 0;
  ComPtr<IMFSample> sample;
  if (FAILED(reader->ReadSample(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM),
                                0, &idx, &flags, &ts, &sample)) || !sample) {
    return nullptr;
  }
  ComPtr<IMFMediaBuffer> buf;
  if (FAILED(sample->ConvertToContiguousBuffer(&buf))) {
    return nullptr;
  }
  BYTE* raw = nullptr;
  DWORD max_len = 0, cur_len = 0;
  if (FAILED(buf->Lock(&raw, &max_len, &cur_len))) {
    return nullptr;
  }
  const size_t pixels_bytes = static_cast<size_t>(w) * static_cast<size_t>(h) * 4ull;
  auto* out = static_cast<uint8_t*>(std::malloc(pixels_bytes));
  if (out && cur_len >= pixels_bytes) {
    // BGRA (RGB32) -> RGBA8 kanal donusumu
    for (size_t i = 0; i < static_cast<size_t>(w) * static_cast<size_t>(h); ++i) {
      out[i * 4 + 0] = raw[i * 4 + 2];
      out[i * 4 + 1] = raw[i * 4 + 1];
      out[i * 4 + 2] = raw[i * 4 + 0];
      out[i * 4 + 3] = 255;
    }
    *out_w = w;
    *out_h = h;
  } else {
    std::free(out);
    out = nullptr;
  }
  buf->Unlock();
  return out;
}

B5_ASSETSVIDEO_API void b5_video_free(uint8_t* pixels) {
  std::free(pixels);
}

B5_ASSETSVIDEO_API int32_t b5_media_self_probe(void) {
  // miniaudio ve Media Foundation calisma zamani hazirligini dogrula.
  ma_context ctx{};
  if (ma_context_init(nullptr, 0, nullptr, &ctx) != MA_SUCCESS) {
    return B5_ERR_RUNTIME;
  }
  ma_context_uninit(&ctx);
  MfGuard mf;
  return mf.started ? B5_OK : B5_ERR_RUNTIME;
}

} // extern "C"
