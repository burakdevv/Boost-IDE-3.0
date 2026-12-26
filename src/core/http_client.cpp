/**
 * @file    http_client.cpp
 * @module  Boost.Core.Http
 * @purpose Windows yerel WinHTTP (winhttp.dll) ile HTTPS/HTTP GET ve POST
 *          isteklerini RAII tutamaç yönetimiyle sıfır bellek sızıntısıyla yürütür.
 */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winhttp.h>

#include "core/crypto.hpp"
#include "core/http_client.hpp"

#include <vector>

namespace boost_core {

namespace {

/// @brief WinHTTP HINTERNET tutamacı için RAII sarmalayıcı.
struct ScopedHttpHandle {
  HINTERNET h = nullptr;
  explicit ScopedHttpHandle(HINTERNET handle = nullptr) noexcept : h(handle) {}
  ~ScopedHttpHandle() {
    if (h) { WinHttpCloseHandle(h); }
  }
  ScopedHttpHandle(const ScopedHttpHandle&) = delete;
  ScopedHttpHandle& operator=(const ScopedHttpHandle&) = delete;
};

} // namespace

HttpResult ExecuteHttpRequest(const std::string& method,
                              const std::string& url,
                              const std::string& body,
                              const std::string& content_type,
                              uint32_t timeout_ms) {
  HttpResult result;
  if (url.empty()) {
    result.error = "Bos HTTP URL.";
    return result;
  }

  const std::wstring wurl = Utf8ToWide(url);
  URL_COMPONENTS uc{};
  uc.dwStructSize      = sizeof(uc);
  uc.dwSchemeLength    = static_cast<DWORD>(-1);
  uc.dwHostNameLength  = static_cast<DWORD>(-1);
  uc.dwUrlPathLength   = static_cast<DWORD>(-1);
  uc.dwExtraInfoLength = static_cast<DWORD>(-1);

  if (!WinHttpCrackUrl(wurl.c_str(), static_cast<DWORD>(wurl.size()), 0, &uc)) {
    result.error = "Gecersiz URL bicimi.";
    return result;
  }

  const std::wstring host(uc.lpszHostName, uc.dwHostNameLength);
  std::wstring path(uc.lpszUrlPath, uc.dwUrlPathLength);
  if (uc.dwExtraInfoLength > 0 && uc.lpszExtraInfo) {
    path.append(uc.lpszExtraInfo, uc.dwExtraInfoLength);
  }
  if (path.empty()) { path = L"/"; }

  const bool is_https = (uc.nScheme == INTERNET_SCHEME_HTTPS);
  const std::wstring wmethod = Utf8ToWide(method.empty() ? "GET" : method);

  ScopedHttpHandle session(WinHttpOpen(L"BoostCompiler/6.0",
                                       WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                       WINHTTP_NO_PROXY_NAME,
                                       WINHTTP_NO_PROXY_BYPASS, 0));
  if (!session.h) {
    result.error = "WinHttpOpen basarisiz.";
    return result;
  }

  const int t = static_cast<int>(timeout_ms == 0 ? 15000u : timeout_ms);
  WinHttpSetTimeouts(session.h, t, t, t, t);

  ScopedHttpHandle conn(WinHttpConnect(session.h, host.c_str(), uc.nPort, 0));
  if (!conn.h) {
    result.error = "Hedef sunucuya baglanilamadi.";
    return result;
  }

  const DWORD req_flags = is_https ? WINHTTP_FLAG_SECURE : 0;
  ScopedHttpHandle req(WinHttpOpenRequest(conn.h, wmethod.c_str(), path.c_str(),
                                          nullptr, WINHTTP_NO_REFERER,
                                          WINHTTP_DEFAULT_ACCEPT_TYPES, req_flags));
  if (!req.h) {
    result.error = "WinHttpOpenRequest basarisiz.";
    return result;
  }

  std::wstring headers;
  if (!content_type.empty()) {
    headers = L"Content-Type: " + Utf8ToWide(content_type) + L"\r\n";
  }

  const BOOL sent = WinHttpSendRequest(
      req.h,
      headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headers.c_str(),
      headers.empty() ? 0u : static_cast<DWORD>(headers.size()),
      body.empty() ? WINHTTP_NO_REQUEST_DATA : const_cast<char*>(body.data()),
      static_cast<DWORD>(body.size()),
      static_cast<DWORD>(body.size()),
      0);

  if (!sent || !WinHttpReceiveResponse(req.h, nullptr)) {
    result.error = "HTTP istegi gonderilemedi veya zaman asimina ugradi.";
    return result;
  }

  DWORD status_code = 0;
  DWORD status_size = sizeof(status_code);
  WinHttpQueryHeaders(req.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                      WINHTTP_HEADER_NAME_BY_INDEX, &status_code, &status_size, WINHTTP_NO_HEADER_INDEX);
  result.status_code = static_cast<int32_t>(status_code);

  // Maksimum 16 MB güvenli akışlı okuma (16 GB RAM sınırında taşmayı engeller).
  constexpr size_t kMaxResponseBytes = 16u * 1024u * 1024u;
  std::vector<char> chunk(8192);
  for (;;) {
    DWORD avail = 0;
    if (!WinHttpQueryDataAvailable(req.h, &avail) || avail == 0) {
      break;
    }
    while (avail > 0) {
      const DWORD to_read = (avail > chunk.size()) ? static_cast<DWORD>(chunk.size()) : avail;
      DWORD read_now = 0;
      if (!WinHttpReadData(req.h, chunk.data(), to_read, &read_now) || read_now == 0) {
        avail = 0;
        break;
      }
      if (result.body.size() + read_now <= kMaxResponseBytes) {
        result.body.append(chunk.data(), read_now);
      }
      avail -= read_now;
    }
  }

  result.ok = true;
  return result;
}

} // namespace boost_core
