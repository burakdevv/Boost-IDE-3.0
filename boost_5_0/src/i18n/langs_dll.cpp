/**
 * @file    langs_dll.cpp
 * @module  I18N.Switcher
 * @purpose tr-TR.dll ve en-EN.dll modullerini dinamik yukleyen atomik dil degistirici.
 */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "b5_api.h"

#include <atomic>
#include <cstring>
#include <mutex>

namespace {

using GetFn    = const char* (*)(const char*);
using CountFn  = uint32_t (*)(void);
using LocaleFn = const char* (*)(void);

std::mutex        g_mtx;
std::atomic<int>  g_active{0}; // 0 = tr-TR, 1 = en-EN
HMODULE           g_tr_mod = nullptr;
HMODULE           g_en_mod = nullptr;
GetFn             g_tr_get = nullptr;
GetFn             g_en_get = nullptr;
CountFn           g_tr_cnt = nullptr;
CountFn           g_en_cnt = nullptr;

void ensure_loaded_locked() {
  if (!g_tr_mod) {
    g_tr_mod = LoadLibraryW(L"tr-TR.dll");
    if (g_tr_mod) {
      g_tr_get = reinterpret_cast<GetFn>(GetProcAddress(g_tr_mod, "b5_tr_tr_get"));
      g_tr_cnt = reinterpret_cast<CountFn>(GetProcAddress(g_tr_mod, "b5_tr_tr_count"));
    }
  }
  if (!g_en_mod) {
    g_en_mod = LoadLibraryW(L"en-EN.dll");
    if (g_en_mod) {
      g_en_get = reinterpret_cast<GetFn>(GetProcAddress(g_en_mod, "b5_en_en_get"));
      g_en_cnt = reinterpret_cast<CountFn>(GetProcAddress(g_en_mod, "b5_en_en_count"));
    }
  }
}

} // namespace

extern "C" {

B5_LANGS_API int32_t b5_langs_set(const char* locale_code) {
  if (!locale_code) {
    return B5_ERR_INVALID_ARG;
  }
  std::lock_guard<std::mutex> lock(g_mtx);
  ensure_loaded_locked();
  if (std::strcmp(locale_code, "tr-TR") == 0) {
    if (!g_tr_get) { return B5_ERR_NOT_FOUND; }
    g_active.store(0, std::memory_order_release);
    return B5_OK;
  }
  if (std::strcmp(locale_code, "en-EN") == 0) {
    if (!g_en_get) { return B5_ERR_NOT_FOUND; }
    g_active.store(1, std::memory_order_release);
    return B5_OK;
  }
  return B5_ERR_UNSUPPORTED;
}

B5_LANGS_API const char* b5_langs_current(void) {
  return g_active.load(std::memory_order_acquire) == 1 ? "en-EN" : "tr-TR";
}

B5_LANGS_API const char* b5_langs_tr(const char* key) {
  if (!key) { return ""; }
  std::lock_guard<std::mutex> lock(g_mtx);
  ensure_loaded_locked();
  const int cur = g_active.load(std::memory_order_acquire);
  if (cur == 1 && g_en_get) {
    return g_en_get(key);
  }
  if (g_tr_get) {
    return g_tr_get(key);
  }
  return key;
}

B5_LANGS_API uint32_t b5_langs_count(void) {
  std::lock_guard<std::mutex> lock(g_mtx);
  ensure_loaded_locked();
  const int cur = g_active.load(std::memory_order_acquire);
  if (cur == 1 && g_en_cnt) { return g_en_cnt(); }
  if (g_tr_cnt) { return g_tr_cnt(); }
  return 0u;
}

} // extern "C"
