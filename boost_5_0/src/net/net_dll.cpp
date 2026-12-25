/**
 * @file    net_dll.cpp
 * @module  Net.Core
 * @purpose WinHTTP HTTP/HTTPS GET/POST istemcisi, Winsock2 yerel ag/adaptor/internet
 *          kontrolu ve minimal statik wwwroot HTTP sunucusu saglar.
 */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <winhttp.h>
#include <iphlpapi.h>

#include "b5_api.h"

#include <atomic>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace {

std::wstring utf8_to_wide(const char* s) {
  if (!s || !*s) { return {}; }
  const int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
  if (n <= 1) { return {}; }
  std::wstring w(static_cast<size_t>(n - 1), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s, -1, w.data(), n);
  return w;
}

struct WinHttpClose {
  HINTERNET h = nullptr;
  ~WinHttpClose() {
    if (h) { WinHttpCloseHandle(h); }
  }
};

int32_t do_winhttp_req(const char* method_w_utf8,
                       const char* url_utf8,
                       const char* content_type_utf8,
                       const char* extra_headers_utf8,
                       const char* body, size_t body_len,
                       char* out_body, size_t body_cap,
                       B5HttpResponse* out_resp) {
  if (!url_utf8 || !out_resp) {
    return B5_ERR_INVALID_ARG;
  }
  std::memset(out_resp, 0, sizeof(*out_resp));
  if (out_body && body_cap > 0) { out_body[0] = '\0'; }

  const std::wstring wurl = utf8_to_wide(url_utf8);
  URL_COMPONENTS uc{};
  uc.dwStructSize = sizeof(uc);
  wchar_t host[256]{};
  wchar_t path[2048]{};
  uc.lpszHostName     = host;
  uc.dwHostNameLength = 256;
  uc.lpszUrlPath      = path;
  uc.dwUrlPathLength  = 2048;

  if (!WinHttpCrackUrl(wurl.c_str(), static_cast<DWORD>(wurl.size()), 0, &uc)) {
    return B5_ERR_INVALID_ARG;
  }

  WinHttpClose sess{ WinHttpOpen(L"Boost5/5.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                 WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0) };
  if (!sess.h) { return B5_ERR_NETWORK; }
  WinHttpSetTimeouts(sess.h, 8000, 8000, 12000, 12000);

  WinHttpClose conn{ WinHttpConnect(sess.h, host, uc.nPort, 0) };
  if (!conn.h) { return B5_ERR_NETWORK; }

  const DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
  const std::wstring wmethod = utf8_to_wide(method_w_utf8);
  WinHttpClose req{ WinHttpOpenRequest(conn.h, wmethod.c_str(), path, nullptr,
                                       WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags) };
  if (!req.h) { return B5_ERR_NETWORK; }

  std::wstring headers;
  if (content_type_utf8 && *content_type_utf8) {
    headers += L"Content-Type: " + utf8_to_wide(content_type_utf8) + L"\r\n";
  }
  if (extra_headers_utf8 && *extra_headers_utf8) {
    headers += utf8_to_wide(extra_headers_utf8);
    if (!headers.ends_with(L"\r\n")) {
      headers += L"\r\n";
    }
  }

  const BOOL sent = WinHttpSendRequest(
      req.h,
      headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headers.c_str(),
      static_cast<DWORD>(headers.size()),
      const_cast<char*>(body), static_cast<DWORD>(body_len),
      static_cast<DWORD>(body_len), 0);
  if (!sent || !WinHttpReceiveResponse(req.h, nullptr)) {
    return B5_ERR_NETWORK;
  }

  DWORD status = 0;
  DWORD ssz = sizeof(status);
  WinHttpQueryHeaders(req.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                      WINHTTP_HEADER_NAME_BY_INDEX, &status, &ssz, WINHTTP_NO_HEADER_INDEX);
  out_resp->status_code = static_cast<int32_t>(status);
  out_resp->ok = (status >= 200 && status < 300) ? 1u : 0u;

  std::string resp_data;
  DWORD avail = 0;
  while (WinHttpQueryDataAvailable(req.h, &avail) && avail > 0) {
    const size_t prev = resp_data.size();
    resp_data.resize(prev + avail);
    DWORD rd = 0;
    if (!WinHttpReadData(req.h, resp_data.data() + prev, avail, &rd)) {
      break;
    }
    resp_data.resize(prev + rd);
    if (resp_data.size() > 8u * 1024u * 1024u) { break; }
  }
  out_resp->body_len = resp_data.size();
  if (out_body && body_cap > 0) {
    const size_t n = resp_data.size() < body_cap - 1 ? resp_data.size() : body_cap - 1;
    std::memcpy(out_body, resp_data.data(), n);
    out_body[n] = '\0';
  }
  return B5_OK;
}

const char* mime_for_ext(const std::string& ext) {
  if (ext == ".html" || ext == ".htm") return "text/html; charset=utf-8";
  if (ext == ".js")   return "application/javascript";
  if (ext == ".css")  return "text/css";
  if (ext == ".json") return "application/json";
  if (ext == ".png")  return "image/png";
  if (ext == ".jpg" || ext == ".jpeg") return "image/jpeg";
  return "application/octet-stream";
}

} // namespace

struct B5StaticServer {
  std::filesystem::path root;
  SOCKET                listen_sock = INVALID_SOCKET;
  uint16_t              port = 0;
  std::atomic<bool>     running{false};
  std::thread           worker;
};

extern "C" {

B5_NET_API int32_t b5_net_probe(B5NetStatus* out_status) {
  if (!out_status) {
    return B5_ERR_INVALID_ARG;
  }
  std::memset(out_status, 0, sizeof(*out_status));
  WSADATA wsa{};
  if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
    return B5_ERR_NETWORK;
  }
  out_status->winsock_ok = 1u;

  char hname[128]{};
  if (gethostname(hname, sizeof(hname) - 1) == 0) {
    std::strncpy(out_status->hostname, hname, sizeof(out_status->hostname) - 1);
    addrinfo hints{};
    hints.ai_family = AF_INET;
    addrinfo* res = nullptr;
    if (getaddrinfo(hname, nullptr, &hints, &res) == 0 && res) {
      auto* sin = reinterpret_cast<sockaddr_in*>(res->ai_addr);
      inet_ntop(AF_INET, &sin->sin_addr, out_status->local_ip, sizeof(out_status->local_ip));
      out_status->has_adapter = 1u;
      freeaddrinfo(res);
    }
  }

  // Internet erisim kontrolu: WinHTTP uzerinden hafif DNS cozumlemesi
  addrinfo* ext = nullptr;
  if (getaddrinfo("pgfojjiqwneyyxkhchvm.supabase.co", "443", nullptr, &ext) == 0 && ext) {
    out_status->has_internet = 1u;
    freeaddrinfo(ext);
  }
  WSACleanup();
  return B5_OK;
}

B5_NET_API int32_t b5_net_http_get(const char* url_utf8, const char* extra_headers_utf8,
                                   char* out_body, size_t body_cap, B5HttpResponse* out_resp) {
  return do_winhttp_req("GET", url_utf8, nullptr, extra_headers_utf8, nullptr, 0, out_body, body_cap, out_resp);
}

B5_NET_API int32_t b5_net_http_post(const char* url_utf8, const char* content_type_utf8,
                                    const char* extra_headers_utf8,
                                    const char* body_utf8, size_t body_len,
                                    char* out_body, size_t out_cap, B5HttpResponse* out_resp) {
  return do_winhttp_req("POST", url_utf8, content_type_utf8, extra_headers_utf8,
                        body_utf8, body_len, out_body, out_cap, out_resp);
}

B5_NET_API B5ServerHandle b5_wwwroot_start(const char* root_dir_utf8, uint16_t port) {
  if (!root_dir_utf8 || !*root_dir_utf8) {
    return nullptr;
  }
  WSADATA wsa{};
  if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
    return nullptr;
  }
  SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (s == INVALID_SOCKET) {
    WSACleanup();
    return nullptr;
  }
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  addr.sin_port = htons(port);
  if (bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0 || listen(s, 8) != 0) {
    closesocket(s);
    WSACleanup();
    return nullptr;
  }
  int alen = sizeof(addr);
  getsockname(s, reinterpret_cast<sockaddr*>(&addr), &alen);

  auto srv = std::make_unique<B5StaticServer>();
  srv->root = std::filesystem::path(utf8_to_wide(root_dir_utf8));
  srv->listen_sock = s;
  srv->port = ntohs(addr.sin_port);
  srv->running.store(true);

  srv->worker = std::thread([raw = srv.get()]() {
    while (raw->running.load()) {
      fd_set fds;
      FD_ZERO(&fds);
      FD_SET(raw->listen_sock, &fds);
      timeval tv{ 0, 200000 }; // 200 ms poll timeout temiz kapanis icin
      const int sel = select(0, &fds, nullptr, nullptr, &tv);
      if (sel <= 0 || !raw->running.load()) { continue; }
      SOCKET c = accept(raw->listen_sock, nullptr, nullptr);
      if (c == INVALID_SOCKET) { continue; }
      char req_buf[2048]{};
      const int rn = recv(c, req_buf, sizeof(req_buf) - 1, 0);
      if (rn > 0) {
        std::istringstream iss(std::string(req_buf, static_cast<size_t>(rn)));
        std::string method, target;
        iss >> method >> target;
        if (target.empty() || target == "/") { target = "/index.html"; }
        // Dizin gecisi (path traversal) engellemesi
        if (target.find("..") == std::string::npos) {
          const auto full = raw->root / target.substr(1);
          std::ifstream ifs(full, std::ios::binary);
          if (ifs) {
            std::ostringstream oss;
            oss << ifs.rdbuf();
            const std::string body = oss.str();
            std::ostringstream hdr;
            hdr << "HTTP/1.1 200 OK\r\nContent-Type: " << mime_for_ext(full.extension().string())
                << "\r\nContent-Length: " << body.size() << "\r\nConnection: close\r\n\r\n";
            const std::string h = hdr.str();
            send(c, h.data(), static_cast<int>(h.size()), 0);
            send(c, body.data(), static_cast<int>(body.size()), 0);
          } else {
            static constexpr char k404[] = "HTTP/1.1 404 Not Found\r\nContent-Length: 9\r\nConnection: close\r\n\r\nNot Found";
            send(c, k404, static_cast<int>(sizeof(k404) - 1), 0);
          }
        }
      }
      closesocket(c);
    }
  });
  return srv.release();
}

B5_NET_API uint16_t b5_wwwroot_port(B5ServerHandle srv) {
  return srv ? srv->port : 0;
}

B5_NET_API void b5_wwwroot_stop(B5ServerHandle srv) {
  if (!srv) { return; }
  srv->running.store(false);
  if (srv->worker.joinable()) { srv->worker.join(); }
  if (srv->listen_sock != INVALID_SOCKET) {
    closesocket(srv->listen_sock);
    srv->listen_sock = INVALID_SOCKET;
  }
  WSACleanup();
  delete srv;
}

} // extern "C"
