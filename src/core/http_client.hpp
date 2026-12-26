#pragma once
/**
 * @file    http_client.hpp
 * @module  Boost.Core.Http
 * @purpose Harici kütüphane olmadan Windows yerel WinHTTP API ile senkron/iptal
 *          güvenli HTTP ve HTTPS (GET / POST / PUT / DELETE) istemcisi sağlar.
 */

#include <cstdint>
#include <string>

namespace boost_core {

/// @brief WinHTTP çağrısından dönen durum kodu ve UTF-8 yanıt gövdesi.
struct HttpResult {
  bool        ok = false;
  int32_t     status_code = 0;
  std::string body;
  std::string error;
};

/**
 * @brief  Verilen HTTP/HTTPS adresine istek gönderir ve yanıt gövdesini okur.
 * @param  method       HTTP metodu ("GET", "POST", vb.).
 * @param  url          Tam hedef URL ("https://...").
 * @param  body         İstek gövdesi (boş olabilir).
 * @param  content_type İstek içerik türü (ör. "application/json").
 * @param  timeout_ms   Bağlantı ve yanıt zaman aşımı (milisaniye).
 */
HttpResult ExecuteHttpRequest(const std::string& method,
                              const std::string& url,
                              const std::string& body,
                              const std::string& content_type,
                              uint32_t timeout_ms = 15000);

} // namespace boost_core
