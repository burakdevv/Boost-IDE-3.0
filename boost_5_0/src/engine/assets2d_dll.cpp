/**
 * @file    assets2d_dll.cpp
 * @module  Engine.Assets2D
 * @purpose stb_image ile gercek PNG/JPG/BMP/TGA goruntu olcme (probe) ve RGBA8 cozme saglar.
 */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#pragma warning(push, 0)
#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>
#pragma warning(pop)

#include "b5_api.h"

#include <cstdint>
#include <cstring>
#include <string>

namespace {

std::wstring utf8_to_wide(const char* s) {
  if (!s || !*s) { return {}; }
  const int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
  if (n <= 1) { return {}; }
  std::wstring w(static_cast<size_t>(n - 1), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s, -1, w.data(), n);
  return w;
}

FILE* open_utf8_rb(const char* path_utf8) {
  return _wfopen(utf8_to_wide(path_utf8).c_str(), L"rb");
}

} // namespace

extern "C" {

B5_ASSETS2D_API int32_t b5_img_probe_file(const char* path_utf8, B5ImageInfo* out_info) {
  if (!path_utf8 || !out_info) {
    return B5_ERR_INVALID_ARG;
  }
  std::memset(out_info, 0, sizeof(*out_info));
  FILE* fp = open_utf8_rb(path_utf8);
  if (!fp) {
    return B5_ERR_IO;
  }
  int w = 0, h = 0, c = 0;
  const int ok = stbi_info_from_file(fp, &w, &h, &c);
  std::fclose(fp);
  if (!ok || w <= 0 || h <= 0) {
    return B5_ERR_FORMAT;
  }
  out_info->width      = w;
  out_info->height     = h;
  out_info->channels   = c;
  out_info->rgba_bytes = static_cast<size_t>(w) * static_cast<size_t>(h) * 4ull;
  return B5_OK;
}

B5_ASSETS2D_API int32_t b5_img_probe_mem(const uint8_t* data, size_t len, B5ImageInfo* out_info) {
  if (!data || len == 0 || !out_info) {
    return B5_ERR_INVALID_ARG;
  }
  std::memset(out_info, 0, sizeof(*out_info));
  int w = 0, h = 0, c = 0;
  if (!stbi_info_from_memory(data, static_cast<int>(len), &w, &h, &c) || w <= 0 || h <= 0) {
    return B5_ERR_FORMAT;
  }
  out_info->width      = w;
  out_info->height     = h;
  out_info->channels   = c;
  out_info->rgba_bytes = static_cast<size_t>(w) * static_cast<size_t>(h) * 4ull;
  return B5_OK;
}

B5_ASSETS2D_API uint8_t* b5_img_decode_rgba8_file(const char* path_utf8, B5ImageInfo* out_info) {
  if (!path_utf8 || !out_info) {
    return nullptr;
  }
  std::memset(out_info, 0, sizeof(*out_info));
  FILE* fp = open_utf8_rb(path_utf8);
  if (!fp) {
    return nullptr;
  }
  int w = 0, h = 0, c = 0;
  unsigned char* pixels = stbi_load_from_file(fp, &w, &h, &c, 4);
  std::fclose(fp);
  if (!pixels) {
    return nullptr;
  }
  out_info->width      = w;
  out_info->height     = h;
  out_info->channels   = c;
  out_info->rgba_bytes = static_cast<size_t>(w) * static_cast<size_t>(h) * 4ull;
  return pixels;
}

B5_ASSETS2D_API uint8_t* b5_img_decode_rgba8_mem(const uint8_t* data, size_t len, B5ImageInfo* out_info) {
  if (!data || len == 0 || !out_info) {
    return nullptr;
  }
  std::memset(out_info, 0, sizeof(*out_info));
  int w = 0, h = 0, c = 0;
  unsigned char* pixels = stbi_load_from_memory(data, static_cast<int>(len), &w, &h, &c, 4);
  if (!pixels) {
    return nullptr;
  }
  out_info->width      = w;
  out_info->height     = h;
  out_info->channels   = c;
  out_info->rgba_bytes = static_cast<size_t>(w) * static_cast<size_t>(h) * 4ull;
  return pixels;
}

B5_ASSETS2D_API void b5_img_free(uint8_t* pixels) {
  if (pixels) {
    stbi_image_free(pixels);
  }
}

} // extern "C"
