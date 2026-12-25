/**
 * @file    dllrun_dll.cpp
 * @module  Runtime.DllRun
 * @purpose LoadLibraryW / GetProcAddress tabanli dinamik DLL yukleyici ve guvenli
 *          sembol cagirici saglar (RAII sarmalayicili tutamac).
 */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "b5_api.h"

#include <cstring>
#include <memory>
#include <string>

struct B5DynLib {
  HMODULE module = nullptr;
};

namespace {

std::wstring utf8_to_wide(const char* s) {
  if (!s || !*s) { return {}; }
  const int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
  if (n <= 1) { return {}; }
  std::wstring w(static_cast<size_t>(n - 1), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s, -1, w.data(), n);
  return w;
}

} // namespace

extern "C" {

B5_DLLRUN_API B5DynLibHandle b5_dllrun_load(const char* path_utf8) {
  if (!path_utf8 || !*path_utf8) {
    return nullptr;
  }
  HMODULE mod = LoadLibraryW(utf8_to_wide(path_utf8).c_str());
  if (!mod) {
    return nullptr;
  }
  try {
    auto lib = std::make_unique<B5DynLib>();
    lib->module = mod;
    return lib.release();
  } catch (...) {
    FreeLibrary(mod);
    return nullptr;
  }
}

B5_DLLRUN_API void* b5_dllrun_sym(B5DynLibHandle lib, const char* symbol_name) {
  if (!lib || !lib->module || !symbol_name || !*symbol_name) {
    return nullptr;
  }
  return reinterpret_cast<void*>(GetProcAddress(lib->module, symbol_name));
}

B5_DLLRUN_API int32_t b5_dllrun_call_i32_void(B5DynLibHandle lib, const char* symbol_name, int32_t* out_ret) {
  if (!out_ret) {
    return B5_ERR_INVALID_ARG;
  }
  using Fn = int32_t (*)(void);
  auto fn = reinterpret_cast<Fn>(b5_dllrun_sym(lib, symbol_name));
  if (!fn) {
    return B5_ERR_NOT_FOUND;
  }
  *out_ret = fn();
  return B5_OK;
}

B5_DLLRUN_API int32_t b5_dllrun_call_cstr_void(B5DynLibHandle lib, const char* symbol_name,
                                               char* out_buf, size_t out_cap) {
  if (!out_buf || out_cap == 0) {
    return B5_ERR_INVALID_ARG;
  }
  using Fn = const char* (*)(void);
  auto fn = reinterpret_cast<Fn>(b5_dllrun_sym(lib, symbol_name));
  if (!fn) {
    return B5_ERR_NOT_FOUND;
  }
  const char* res = fn();
  if (!res) {
    out_buf[0] = '\0';
    return B5_OK;
  }
  std::strncpy(out_buf, res, out_cap - 1);
  out_buf[out_cap - 1] = '\0';
  return B5_OK;
}

B5_DLLRUN_API void b5_dllrun_unload(B5DynLibHandle lib) {
  if (!lib) {
    return;
  }
  if (lib->module) {
    FreeLibrary(lib->module);
    lib->module = nullptr;
  }
  delete lib;
}

} // extern "C"
