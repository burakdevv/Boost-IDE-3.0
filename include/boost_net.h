/**
 * @file    boost_net.h
 * @module  Boost.Net (http.dll, https.dll, wwwroot.dll)
 * @purpose Düz metin HTTP istemcisi (http.dll), TLS korumalı HTTPS istemcisi (https.dll)
 *          ve yerel statik dosya web sunucusu (wwwroot.dll) için saf C-ABI sözleşmelerini
 *          tanımlar. STL türleri ve C++ istisnaları DLL sınırından asla geçirilmez.
 *          Bağımlılıklar: <stddef.h>, <stdint.h>, boost_export.h.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>
#include "boost_export.h"

BOOST_EXTERN_C_BEGIN

/* ============================================================================
 * 1. HTTP İstemci Arayüzü (http.dll — BOOST_HTTP_API)
 * ============================================================================ */

/**
 * @brief  Belirtilen HTTP yöntemini (GET, POST, PUT, DELETE vb.) düz HTTP üzerinden yürütür.
 * @param  method       HTTP yöntemi (UTF-8, örn. "GET", "POST"; nullptr ise "GET" varsayılır).
 * @param  url          Hedef HTTP adresi (UTF-8, örn. "http://127.0.0.1:8080/api").
 * @param  headers_crlf "\r\n" ile ayrılmış ek istek başlıkları (nullptr veya boş olabilir).
 * @param  body         İstek gövdesi (UTF-8; gövdesiz isteklerde nullptr olabilir).
 * @param  out_status   HTTP durum kodunun (örn. 200, 404) yazılacağı adres (nullptr olabilir).
 * @param  out_body     Yanıt gövdesinin null-sonlandırmalı yazılacağı hedef tampon.
 * @param  body_cap     out_body tampon kapasitesi (bayt; '\0' dahil).
 * @param  err_buf      Hata durumunda açıklayıcı UTF-8 mesajın yazılacağı tampon (nullptr olabilir).
 * @param  err_cap      err_buf tampon kapasitesi (bayt; '\0' dahil).
 * @return Başarıda 0; geçersiz argüman, ağ/bağlantı veya tampon yetersizliğinde negatif hata kodu.
 * @note   Engelleyici (blocking) ağ çağrısıdır; masaüstü UI uygulamalarında arka plan
 *         iş parçacığından (worker thread) çağrılmalıdır.
 */
BOOST_HTTP_API int32_t boost_http_request(
    const char* method,
    const char* url,
    const char* headers_crlf,
    const char* body,
    int32_t* out_status,
    char* out_body,
    size_t body_cap,
    char* err_buf,
    size_t err_cap
);

/**
 * @brief  Belirtilen HTTP adresine kolaylaştırılmış GET isteği gönderir.
 * @param  url        Hedef HTTP adresi (UTF-8).
 * @param  out_status HTTP durum kodunun yazılacağı adres (nullptr olabilir).
 * @param  out_body   Yanıt gövdesinin yazılacağı tampon.
 * @param  body_cap   out_body tampon kapasitesi (bayt; '\0' dahil).
 * @param  err_buf    Hata mesajı tamponu (nullptr olabilir).
 * @param  err_cap    err_buf tampon kapasitesi (bayt).
 * @return Başarıda 0, hata durumunda negatif hata kodu.
 */
BOOST_HTTP_API int32_t boost_http_get(
    const char* url,
    int32_t* out_status,
    char* out_body,
    size_t body_cap,
    char* err_buf,
    size_t err_cap
);

/**
 * @brief  Belirtilen HTTP adresine içerik tipi ve gövde ile POST isteği gönderir.
 * @param  url          Hedef HTTP adresi (UTF-8).
 * @param  content_type Content-Type başlık değeri (örn. "application/json"; nullptr olabilir).
 * @param  body         Gönderilecek UTF-8 istek gövdesi (nullptr olabilir).
 * @param  out_status   HTTP durum kodunun yazılacağı adres (nullptr olabilir).
 * @param  out_body     Yanıt gövdesinin yazılacağı tampon.
 * @param  body_cap     out_body tampon kapasitesi (bayt; '\0' dahil).
 * @param  err_buf      Hata mesajı tamponu (nullptr olabilir).
 * @param  err_cap      err_buf tampon kapasitesi (bayt).
 * @return Başarıda 0, hata durumunda negatif hata kodu.
 */
BOOST_HTTP_API int32_t boost_http_post(
    const char* url,
    const char* content_type,
    const char* body,
    int32_t* out_status,
    char* out_body,
    size_t body_cap,
    char* err_buf,
    size_t err_cap
);

/* ============================================================================
 * 2. HTTPS (TLS) İstemci Arayüzü (https.dll — BOOST_HTTPS_API)
 * ============================================================================ */

/**
 * @brief  Belirtilen HTTP yöntemini TLS/HTTPS üzerinden güvenli biçimde yürütür.
 * @param  method       HTTP yöntemi (UTF-8, örn. "GET", "POST"; nullptr ise "GET" varsayılır).
 * @param  url          Hedef HTTPS adresi (UTF-8, örn. "https://example.com/api").
 * @param  headers_crlf "\r\n" ile ayrılmış ek istek başlıkları (nullptr veya boş olabilir).
 * @param  body         İstek gövdesi (UTF-8; gövdesiz isteklerde nullptr olabilir).
 * @param  out_status   HTTP durum kodunun yazılacağı adres (nullptr olabilir).
 * @param  out_body     Yanıt gövdesinin null-sonlandırmalı yazılacağı hedef tampon.
 * @param  body_cap     out_body tampon kapasitesi (bayt; '\0' dahil).
 * @param  err_buf      Hata mesajı tamponu (nullptr olabilir).
 * @param  err_cap      err_buf tampon kapasitesi (bayt; '\0' dahil).
 * @return Başarıda 0; sertifika/TLS doğrulama, ağ veya tampon hatasında negatif hata kodu.
 */
BOOST_HTTPS_API int32_t boost_https_request(
    const char* method,
    const char* url,
    const char* headers_crlf,
    const char* body,
    int32_t* out_status,
    char* out_body,
    size_t body_cap,
    char* err_buf,
    size_t err_cap
);

/**
 * @brief  Belirtilen HTTPS adresine TLS korumalı GET isteği gönderir.
 * @param  url        Hedef HTTPS adresi (UTF-8).
 * @param  out_status HTTP durum kodunun yazılacağı adres (nullptr olabilir).
 * @param  out_body   Yanıt gövdesinin yazılacağı tampon.
 * @param  body_cap   out_body tampon kapasitesi (bayt; '\0' dahil).
 * @param  err_buf    Hata mesajı tamponu (nullptr olabilir).
 * @param  err_cap    err_buf tampon kapasitesi (bayt).
 * @return Başarıda 0, hata durumunda negatif hata kodu.
 */
BOOST_HTTPS_API int32_t boost_https_get(
    const char* url,
    int32_t* out_status,
    char* out_body,
    size_t body_cap,
    char* err_buf,
    size_t err_cap
);

/**
 * @brief  Belirtilen HTTPS adresine içerik tipi ve gövde ile TLS korumalı POST isteği gönderir.
 * @param  url          Hedef HTTPS adresi (UTF-8).
 * @param  content_type Content-Type başlık değeri (örn. "application/json"; nullptr olabilir).
 * @param  body         Gönderilecek UTF-8 istek gövdesi (nullptr olabilir).
 * @param  out_status   HTTP durum kodunun yazılacağı adres (nullptr olabilir).
 * @param  out_body     Yanıt gövdesinin yazılacağı tampon.
 * @param  body_cap     out_body tampon kapasitesi (bayt; '\0' dahil).
 * @param  err_buf      Hata mesajı tamponu (nullptr olabilir).
 * @param  err_cap      err_buf tampon kapasitesi (bayt).
 * @return Başarıda 0, hata durumunda negatif hata kodu.
 */
BOOST_HTTPS_API int32_t boost_https_post(
    const char* url,
    const char* content_type,
    const char* body,
    int32_t* out_status,
    char* out_body,
    size_t body_cap,
    char* err_buf,
    size_t err_cap
);

/* ============================================================================
 * 3. Yerel Statik Web Sunucusu Arayüzü (wwwroot.dll — BOOST_WWWROOT_API)
 * ============================================================================ */

/**
 * @brief  Opak yerel statik web sunucusu tutamacı (opaque handle).
 * @note   Sahiplik: boost_wwwroot_start() tarafından oluşturulan sunucu arka plan
 *         iş parçacığında çalışır; soket ve iş parçacığı sızıntısını önlemek için
 *         mutlaka boost_wwwroot_stop() ile durdurulup serbest bırakılmalıdır.
 */
typedef struct BoostWebServer BoostWebServer;
typedef BoostWebServer* BoostWebServerHandle;

/**
 * @brief  Belirtilen kök dizini yerel TCP bağlantı noktası üzerinden sunan arka plan HTTP sunucusu başlatır.
 * @param  root_dir_utf8 Sunulacak statik dosyaların kök klasör yolu (UTF-8; dizin dışına çıkış engellenir).
 * @param  port          Dinlenecek TCP port numarası (0 verilirse işletim sistemi boş bir port atar).
 * @param  err_buf       Başlatma hatasında açıklayıcı mesajın yazılacağı tampon (nullptr olabilir).
 * @param  err_cap       err_buf tampon kapasitesi (bayt; '\0' dahil).
 * @return Başarıda geçerli BoostWebServerHandle; dizin geçersizse veya port bağlanamazsa nullptr.
 */
BOOST_WWWROOT_API BoostWebServerHandle boost_wwwroot_start(
    const char* root_dir_utf8,
    uint16_t port,
    char* err_buf,
    size_t err_cap
);

/**
 * @brief  Çalışan yerel web sunucusunu durdurur, dinleme soketini kapatır ve belleği serbest bırakır.
 * @param  server Durdurulacak sunucu tutamacı (nullptr geçilirse güvenli biçimde yoksayılır).
 */
BOOST_WWWROOT_API void boost_wwwroot_stop(BoostWebServerHandle server);

/**
 * @brief  Web sunucusunun arka plan dinleme döngüsünün halen aktif olup olmadığını sorgular.
 * @param  server Sorgulanacak sunucu tutamacı.
 * @return Sunucu çalışıyorsa 1, durmuşsa veya tutamaç nullptr ise 0.
 */
BOOST_WWWROOT_API int32_t boost_wwwroot_is_running(BoostWebServerHandle server);

/**
 * @brief  Sunucunun fiilen dinlediği TCP port numarasını döndürür.
 * @param  server Sorgulanacak sunucu tutamacı.
 * @return Bağlı TCP port numarası (özellikle port=0 ile dinamik atama yapıldığında yararlıdır);
 *         geçersiz tutamaçta 0.
 */
BOOST_WWWROOT_API uint16_t boost_wwwroot_port(BoostWebServerHandle server);

/**
 * @brief  Verilen dosya uzantısına (".html", "css", ".js", ".mp4" vb.) karşılık gelen MIME tipini döndürür.
 * @param  extension_utf8 Noktalı veya noktasız dosya uzantısı (UTF-8).
 * @return Statik ömürlü MIME tipi metni (örn. "text/html; charset=utf-8"); bilinmeyen uzantıda
 *         "application/octet-stream". Dönen işaretçi serbest bırakılmaz.
 */
BOOST_WWWROOT_API const char* boost_wwwroot_mime_type(const char* extension_utf8);

BOOST_EXTERN_C_END
