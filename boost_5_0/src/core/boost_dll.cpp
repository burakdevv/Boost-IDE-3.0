/**
 * @file    boost_dll.cpp
 * @module  Core.Boost
 * @purpose Cekirdek Boost 5.0 calisma zamani: UTF-8/UTF-16 donusumu, metin olusturucu (string builder),
 *          sozluk deposu (dict store), yuksek cozunurluklu QPC zamani ve loglama saglar.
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
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>

namespace {

std::atomic<bool> g_initialized{false};
std::mutex        g_log_mtx;
LARGE_INTEGER     g_qpc_freq{};

} // namespace

struct B5StringBuilder {
  std::string buffer;
};

struct B5Dict {
  std::unordered_map<std::string, std::string> entries;
  std::mutex                                   mtx;
};

extern "C" {

B5_BOOST_API const char* b5_boost_version(void) {
  return B5_VERSION_STRING;
}

B5_BOOST_API int32_t b5_boost_init(void) {
  QueryPerformanceFrequency(&g_qpc_freq);
  g_initialized.store(true, std::memory_order_release);
  return B5_OK;
}

B5_BOOST_API void b5_boost_shutdown(void) {
  g_initialized.store(false, std::memory_order_release);
}

B5_BOOST_API int32_t b5_boost_utf8_to_utf16(const char* utf8, wchar_t* out_w, size_t out_cap) {
  if (!utf8 || !out_w || out_cap == 0) {
    return B5_ERR_INVALID_ARG;
  }
  const int needed = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, nullptr, 0);
  if (needed <= 0) {
    return B5_ERR_FORMAT;
  }
  if (static_cast<size_t>(needed) > out_cap) {
    return B5_ERR_BUFFER_SMALL;
  }
  const int written = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, out_w, static_cast<int>(out_cap));
  return written > 0 ? written - 1 : B5_ERR_FORMAT;
}

B5_BOOST_API int32_t b5_boost_utf16_to_utf8(const wchar_t* utf16, char* out_u8, size_t out_cap) {
  if (!utf16 || !out_u8 || out_cap == 0) {
    return B5_ERR_INVALID_ARG;
  }
  const int needed = WideCharToMultiByte(CP_UTF8, 0, utf16, -1, nullptr, 0, nullptr, nullptr);
  if (needed <= 0) {
    return B5_ERR_FORMAT;
  }
  if (static_cast<size_t>(needed) > out_cap) {
    return B5_ERR_BUFFER_SMALL;
  }
  const int written = WideCharToMultiByte(CP_UTF8, 0, utf16, -1, out_u8, static_cast<int>(out_cap), nullptr, nullptr);
  return written > 0 ? written - 1 : B5_ERR_FORMAT;
}

B5_BOOST_API void b5_boost_log(int32_t level, const char* tag, const char* message_utf8) {
  if (!message_utf8) {
    return;
  }
  const char* lvl = "INFO";
  if (level <= 0) { lvl = "DBG"; }
  else if (level == 2) { lvl = "WARN"; }
  else if (level >= 3) { lvl = "ERR"; }

  std::lock_guard<std::mutex> lock(g_log_mtx);
  std::fprintf(stderr, "[B5][%s][%s] %s\n", lvl, tag ? tag : "core", message_utf8);
  std::fflush(stderr);
}

B5_BOOST_API uint64_t b5_boost_qpc_ns(void) {
  if (g_qpc_freq.QuadPart == 0) {
    QueryPerformanceFrequency(&g_qpc_freq);
  }
  LARGE_INTEGER now{};
  QueryPerformanceCounter(&now);
  // Tasmayi (overflow) onlemek icin bolme ve kalan hesabini ayir.
  const uint64_t q = static_cast<uint64_t>(now.QuadPart);
  const uint64_t f = static_cast<uint64_t>(g_qpc_freq.QuadPart);
  if (f == 0) {
    return 0;
  }
  const uint64_t sec = q / f;
  const uint64_t rem = q % f;
  return sec * 1000000000ull + (rem * 1000000000ull) / f;
}

B5_BOOST_API B5StrBufHandle b5_strbuf_create(size_t initial_cap) {
  try {
    auto sb = std::make_unique<B5StringBuilder>();
    if (initial_cap > 0) {
      sb->buffer.reserve(initial_cap);
    }
    return sb.release();
  } catch (...) {
    return nullptr;
  }
}

B5_BOOST_API int32_t b5_strbuf_append(B5StrBufHandle sb, const char* text) {
  if (!sb || !text) {
    return B5_ERR_INVALID_ARG;
  }
  try {
    sb->buffer.append(text);
    return B5_OK;
  } catch (...) {
    return B5_ERR_OUT_OF_MEMORY;
  }
}

B5_BOOST_API const char* b5_strbuf_cstr(B5StrBufHandle sb) {
  return sb ? sb->buffer.c_str() : "";
}

B5_BOOST_API size_t b5_strbuf_len(B5StrBufHandle sb) {
  return sb ? sb->buffer.size() : 0;
}

B5_BOOST_API void b5_strbuf_clear(B5StrBufHandle sb) {
  if (sb) {
    sb->buffer.clear();
  }
}

B5_BOOST_API void b5_strbuf_destroy(B5StrBufHandle sb) {
  delete sb;
}

B5_BOOST_API B5DictHandle b5_dict_create(void) {
  try {
    return std::make_unique<B5Dict>().release();
  } catch (...) {
    return nullptr;
  }
}

B5_BOOST_API int32_t b5_dict_set(B5DictHandle dict, const char* key, const char* value) {
  if (!dict || !key || !value) {
    return B5_ERR_INVALID_ARG;
  }
  try {
    std::lock_guard<std::mutex> lock(dict->mtx);
    dict->entries[std::string(key)] = std::string(value);
    return B5_OK;
  } catch (...) {
    return B5_ERR_OUT_OF_MEMORY;
  }
}

B5_BOOST_API const char* b5_dict_get(B5DictHandle dict, const char* key) {
  if (!dict || !key) {
    return nullptr;
  }
  std::lock_guard<std::mutex> lock(dict->mtx);
  const auto it = dict->entries.find(std::string(key));
  return it != dict->entries.end() ? it->second.c_str() : nullptr;
}

B5_BOOST_API int32_t b5_dict_remove(B5DictHandle dict, const char* key) {
  if (!dict || !key) {
    return B5_ERR_INVALID_ARG;
  }
  std::lock_guard<std::mutex> lock(dict->mtx);
  return dict->entries.erase(std::string(key)) > 0 ? B5_OK : B5_ERR_NOT_FOUND;
}

B5_BOOST_API size_t b5_dict_count(B5DictHandle dict) {
  if (!dict) {
    return 0;
  }
  std::lock_guard<std::mutex> lock(dict->mtx);
  return dict->entries.size();
}

B5_BOOST_API void b5_dict_destroy(B5DictHandle dict) {
  delete dict;
}

} // extern "C"
