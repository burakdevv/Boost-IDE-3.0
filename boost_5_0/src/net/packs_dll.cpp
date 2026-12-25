/**
 * @file    packs_dll.cpp
 * @module  Net.Packs
 * @purpose Gercek WinHTTP HTTPS Supabase paket ve guncelleme istemcisi.
 *          cli-wenitor.config dosyasini okur, boost_libraries / boost_ide_releases
 *          sorgulari yapar, e-posta/parola auth (Google OAuth YOK) ve SHA-256 dogrulamali
 *          paket indirme saglar.
 */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winhttp.h>

#include <nlohmann/json.hpp>

#include "b5_api.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace {

using nlohmann::json;

std::wstring utf8_to_wide(const std::string& s) {
  if (s.empty()) { return {}; }
  const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
  if (n <= 1) { return {}; }
  std::wstring w(static_cast<size_t>(n - 1), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
  return w;
}

struct WinHttpClose {
  HINTERNET h = nullptr;
  ~WinHttpClose() {
    if (h) { WinHttpCloseHandle(h); }
  }
};

std::filesystem::path resolve_config_path(const char* hint) {
  if (hint && *hint) {
    auto p = std::filesystem::path(utf8_to_wide(hint));
    if (std::filesystem::exists(p)) { return p; }
  }
  wchar_t exe_buf[MAX_PATH]{};
  GetModuleFileNameW(nullptr, exe_buf, MAX_PATH);
  const auto exe_dir = std::filesystem::path(exe_buf).parent_path();
  const std::vector<std::filesystem::path> candidates = {
    exe_dir / "cli-wenitor.config",
    exe_dir / "config" / "cli-wenitor.config",
    exe_dir.parent_path() / "config" / "cli-wenitor.config",
    std::filesystem::current_path() / "config" / "cli-wenitor.config",
    std::filesystem::path("C:/Boost/boost_5_0/config/cli-wenitor.config")
  };
  for (const auto& c : candidates) {
    if (std::filesystem::exists(c)) { return c; }
  }
  return {};
}

bool winhttp_request(const std::wstring& method,
                     const std::string& full_url,
                     const std::wstring& headers,
                     const std::string& body,
                     uint32_t timeout_ms,
                     std::string& out_body,
                     int32_t& out_status) {
  out_body.clear();
  out_status = 0;

  const std::wstring wurl = utf8_to_wide(full_url);
  URL_COMPONENTS uc{};
  uc.dwStructSize = sizeof(uc);
  wchar_t host[256]{};
  wchar_t path[2048]{};
  uc.lpszHostName     = host;
  uc.dwHostNameLength = 256;
  uc.lpszUrlPath      = path;
  uc.dwUrlPathLength  = 2048;
  wchar_t extra[1024]{};
  uc.lpszExtraInfo     = extra;
  uc.dwExtraInfoLength = 1024;

  if (!WinHttpCrackUrl(wurl.c_str(), static_cast<DWORD>(wurl.size()), 0, &uc)) {
    return false;
  }
  std::wstring full_path(path);
  full_path += extra;

  WinHttpClose sess{ WinHttpOpen(L"Boost5Packs/5.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                 WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0) };
  if (!sess.h) { return false; }
  const int tmo = static_cast<int>(timeout_ms == 0 ? 15000u : timeout_ms);
  WinHttpSetTimeouts(sess.h, tmo, tmo, tmo, tmo);

  WinHttpClose conn{ WinHttpConnect(sess.h, host, uc.nPort, 0) };
  if (!conn.h) { return false; }

  const DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
  WinHttpClose req{ WinHttpOpenRequest(conn.h, method.c_str(), full_path.c_str(), nullptr,
                                       WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags) };
  if (!req.h) { return false; }

  const BOOL sent = WinHttpSendRequest(
      req.h,
      headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headers.c_str(),
      static_cast<DWORD>(headers.size()),
      body.empty() ? WINHTTP_NO_REQUEST_DATA : const_cast<char*>(body.data()),
      static_cast<DWORD>(body.size()),
      static_cast<DWORD>(body.size()), 0);
  if (!sent || !WinHttpReceiveResponse(req.h, nullptr)) {
    return false;
  }

  DWORD status = 0, ssz = sizeof(status);
  WinHttpQueryHeaders(req.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                      WINHTTP_HEADER_NAME_BY_INDEX, &status, &ssz, WINHTTP_NO_HEADER_INDEX);
  out_status = static_cast<int32_t>(status);

  DWORD avail = 0;
  while (WinHttpQueryDataAvailable(req.h, &avail) && avail > 0) {
    const size_t prev = out_body.size();
    out_body.resize(prev + avail);
    DWORD rd = 0;
    if (!WinHttpReadData(req.h, out_body.data() + prev, avail, &rd)) { break; }
    out_body.resize(prev + rd);
    if (out_body.size() > 64u * 1024u * 1024u) { break; }
  }
  return true;
}

std::wstring build_supabase_headers(const B5PackConfig& cfg, bool json_body) {
  std::wstring h;
  if (json_body) {
    h += L"Content-Type: application/json\r\n";
  }
  h += L"Accept: application/json\r\n";
  h += L"apikey: " + utf8_to_wide(cfg.publishable_key) + L"\r\n";
  h += L"Authorization: Bearer " + utf8_to_wide(cfg.publishable_key) + L"\r\n";
  return h;
}

void copy_str(const std::string& src, char* dst, size_t cap) {
  if (!dst || cap == 0) { return; }
  const size_t n = std::min(src.size(), cap - 1);
  std::memcpy(dst, src.data(), n);
  dst[n] = '\0';
}

bool ieq_hex(const std::string& a, const std::string& b) {
  if (a.size() != b.size()) { return false; }
  for (size_t i = 0; i < a.size(); ++i) {
    if (std::tolower(static_cast<unsigned char>(a[i])) !=
        std::tolower(static_cast<unsigned char>(b[i]))) {
      return false;
    }
  }
  return true;
}

} // namespace

extern "C" {

B5_PACKS_API int32_t b5_packs_load_config(const char* config_path_utf8, B5PackConfig* out_cfg) {
  if (!out_cfg) {
    return B5_ERR_INVALID_ARG;
  }
  std::memset(out_cfg, 0, sizeof(*out_cfg));
  const auto path = resolve_config_path(config_path_utf8);
  if (path.empty()) {
    return B5_ERR_NOT_FOUND;
  }
  std::ifstream ifs(path, std::ios::binary);
  if (!ifs) {
    return B5_ERR_IO;
  }
  try {
    json j;
    ifs >> j;
    copy_str(j.value("supabase_url", ""), out_cfg->supabase_url, sizeof(out_cfg->supabase_url));
    copy_str(j.value("publishable_key", ""), out_cfg->publishable_key, sizeof(out_cfg->publishable_key));
    copy_str(j.value("bucket", "boost-updates"), out_cfg->bucket, sizeof(out_cfg->bucket));
    copy_str(j.value("libraries_bucket", "boost-libraries"), out_cfg->libraries_bucket, sizeof(out_cfg->libraries_bucket));
    copy_str(j.value("channel", "stable"), out_cfg->channel, sizeof(out_cfg->channel));
    copy_str(j.value("version", B5_VERSION_STRING), out_cfg->version, sizeof(out_cfg->version));
    copy_str(j.value("default_lang", "tr-TR"), out_cfg->default_lang, sizeof(out_cfg->default_lang));
    out_cfg->timeout_ms = j.value("timeout_ms", 15000u);
    return (out_cfg->supabase_url[0] && out_cfg->publishable_key[0]) ? B5_OK : B5_ERR_FORMAT;
  } catch (...) {
    return B5_ERR_FORMAT;
  }
}

B5_PACKS_API int32_t b5_packs_fetch_libraries(const char* config_path_utf8,
                                              char* out_json, size_t json_cap,
                                              int32_t* out_http_status) {
  B5PackConfig cfg{};
  const int32_t crc = b5_packs_load_config(config_path_utf8, &cfg);
  if (crc != B5_OK) { return crc; }

  const std::string url = std::string(cfg.supabase_url) +
      "/rest/v1/boost_libraries?is_published=eq.true&select=*";
  std::string body;
  int32_t status = 0;
  const bool ok = winhttp_request(L"GET", url, build_supabase_headers(cfg, false), "", cfg.timeout_ms, body, status);
  if (out_http_status) { *out_http_status = status; }
  if (!ok) { return B5_ERR_NETWORK; }
  copy_str(body, out_json, json_cap);
  return (status >= 200 && status < 300) ? B5_OK : B5_ERR_NETWORK;
}

B5_PACKS_API int32_t b5_packs_check_update(const char* config_path_utf8,
                                           char* out_json, size_t json_cap,
                                           char* out_version, size_t ver_cap,
                                           int32_t* out_http_status) {
  B5PackConfig cfg{};
  const int32_t crc = b5_packs_load_config(config_path_utf8, &cfg);
  if (crc != B5_OK) { return crc; }

  const std::string url = std::string(cfg.supabase_url) +
      "/rest/v1/boost_ide_releases?is_active=eq.true&order=published_at.desc&limit=1";
  std::string body;
  int32_t status = 0;
  const bool ok = winhttp_request(L"GET", url, build_supabase_headers(cfg, false), "", cfg.timeout_ms, body, status);
  if (out_http_status) { *out_http_status = status; }
  if (!ok) { return B5_ERR_NETWORK; }
  copy_str(body, out_json, json_cap);

  if (out_version && ver_cap > 0) {
    out_version[0] = '\0';
    try {
      const json parsed = json::parse(body);
      if (parsed.is_array() && !parsed.empty() && parsed[0].is_object()) {
        const auto& item = parsed[0];
        if (item.contains("version") && item["version"].is_string()) {
          copy_str(item["version"].get<std::string>(), out_version, ver_cap);
        } else if (item.contains("tag") && item["tag"].is_string()) {
          copy_str(item["tag"].get<std::string>(), out_version, ver_cap);
        }
      }
    } catch (...) {
      // JSON surum alani yoksa bos birakilir.
    }
  }
  return (status >= 200 && status < 300) ? B5_OK : B5_ERR_NETWORK;
}

B5_PACKS_API int32_t b5_packs_auth_password(const char* config_path_utf8,
                                            const char* email_utf8, const char* password_utf8,
                                            char* out_json, size_t json_cap,
                                            int32_t* out_http_status) {
  if (!email_utf8 || !password_utf8) { return B5_ERR_INVALID_ARG; }
  B5PackConfig cfg{};
  const int32_t crc = b5_packs_load_config(config_path_utf8, &cfg);
  if (crc != B5_OK) { return crc; }

  const std::string url = std::string(cfg.supabase_url) + "/auth/v1/token?grant_type=password";
  const std::string payload = json{ { "email", email_utf8 }, { "password", password_utf8 } }.dump();
  std::string body;
  int32_t status = 0;
  const bool ok = winhttp_request(L"POST", url, build_supabase_headers(cfg, true), payload, cfg.timeout_ms, body, status);
  if (out_http_status) { *out_http_status = status; }
  if (!ok) { return B5_ERR_NETWORK; }
  copy_str(body, out_json, json_cap);
  return (status >= 200 && status < 300) ? B5_OK : B5_ERR_NETWORK;
}

B5_PACKS_API int32_t b5_packs_auth_signup(const char* config_path_utf8,
                                          const char* email_utf8, const char* password_utf8,
                                          char* out_json, size_t json_cap,
                                          int32_t* out_http_status) {
  if (!email_utf8 || !password_utf8) { return B5_ERR_INVALID_ARG; }
  B5PackConfig cfg{};
  const int32_t crc = b5_packs_load_config(config_path_utf8, &cfg);
  if (crc != B5_OK) { return crc; }

  const std::string url = std::string(cfg.supabase_url) + "/auth/v1/signup";
  const std::string payload = json{ { "email", email_utf8 }, { "password", password_utf8 } }.dump();
  std::string body;
  int32_t status = 0;
  const bool ok = winhttp_request(L"POST", url, build_supabase_headers(cfg, true), payload, cfg.timeout_ms, body, status);
  if (out_http_status) { *out_http_status = status; }
  if (!ok) { return B5_ERR_NETWORK; }
  copy_str(body, out_json, json_cap);
  return (status >= 200 && status < 300) ? B5_OK : B5_ERR_NETWORK;
}

B5_PACKS_API int32_t b5_packs_download_verified(const char* url_utf8,
                                                const char* out_path_utf8,
                                                const char* expected_sha256_hex,
                                                int32_t* out_http_status,
                                                char* out_actual_sha256_hex, size_t sha_cap) {
  if (!url_utf8 || !out_path_utf8) {
    return B5_ERR_INVALID_ARG;
  }
  std::string data;
  int32_t status = 0;
  const bool ok = winhttp_request(L"GET", url_utf8, L"", "", 30000u, data, status);
  if (out_http_status) { *out_http_status = status; }
  if (!ok || status < 200 || status >= 300) {
    return B5_ERR_NETWORK;
  }

  std::ofstream ofs(std::filesystem::path(utf8_to_wide(out_path_utf8)), std::ios::binary | std::ios::trunc);
  if (!ofs) {
    return B5_ERR_IO;
  }
  ofs.write(data.data(), static_cast<std::streamsize>(data.size()));
  ofs.close();

  char actual[65]{};
  if (b5_sec_sha256_file(out_path_utf8, actual) != B5_OK) {
    return B5_ERR_CRYPTO;
  }
  if (out_actual_sha256_hex && sha_cap > 0) {
    copy_str(actual, out_actual_sha256_hex, sha_cap);
  }
  if (expected_sha256_hex && *expected_sha256_hex) {
    if (!ieq_hex(actual, expected_sha256_hex)) {
      return B5_ERR_CHECKSUM;
    }
  }
  return B5_OK;
}

} // extern "C"
