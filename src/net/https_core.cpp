/**
 * @file    https_core.cpp
 * @module  Boost.Net.HTTPS (https.dll)
 * @purpose Windows WinHTTP ve Schannel TLS 1.2/1.3 altyapısı üzerinden şifreli HTTPS
 *          isteklerini (GET, POST, PUT, DELETE vb.) saf C-ABI sınırıyla yürüten modüldür.
 *          Yalnızca https:// şemasını kabul eder, sertifika doğrulamasını korur ve tüm
 *          WinHTTP tutamaçlarını RAII ile deterministik biçimde serbest bırakır.
 *          Bağımlılıklar: <windows.h>, <winhttp.h>, boost_net.h.
 */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <winhttp.h>

#include <cstdio>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

#include "boost_net.h"

#ifdef _MSC_VER
#pragma comment(lib, "winhttp.lib")
#endif

#ifndef WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3
#define WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3 0x00002000
#endif

namespace {

/**
 * @brief  WinHTTP HINTERNET tutamaçları için deterministik RAII sarmalayıcısı.
 * @note   Sahiplik: Tekil sahiplidir (kopyalanamaz, taşınabilir).
 *         İş parçacığı güvenliği: İstek başına yerel örnek kullanıldığından güvenlidir.
 *         Yaşam döngüsü: Kapsam çıkışında WinHttpCloseHandle ile sızıntısız kapanır.
 */
class ScopedWinHttp {
public:
    ScopedWinHttp() noexcept = default;

    explicit ScopedWinHttp(HINTERNET handle) noexcept
        : m_handle(handle) {}

    ~ScopedWinHttp() noexcept {
        reset();
    }

    ScopedWinHttp(const ScopedWinHttp&) = delete;
    ScopedWinHttp& operator=(const ScopedWinHttp&) = delete;

    ScopedWinHttp(ScopedWinHttp&& other) noexcept
        : m_handle(other.m_handle) {
        other.m_handle = nullptr;
    }

    ScopedWinHttp& operator=(ScopedWinHttp&& other) noexcept {
        if (this != &other) {
            reset();
            m_handle = other.m_handle;
            other.m_handle = nullptr;
        }
        return *this;
    }

    /**
     * @brief  Mevcut tutamacı kapatır ve yeni tutamaç sahipliğini devralır.
     * @param  new_handle Yeni WinHTTP tutamacı (varsayılan nullptr).
     */
    void reset(HINTERNET new_handle = nullptr) noexcept {
        if (m_handle != nullptr) {
            WinHttpCloseHandle(m_handle);
        }
        m_handle = new_handle;
    }

    [[nodiscard]] HINTERNET get() const noexcept { return m_handle; }
    [[nodiscard]] explicit operator bool() const noexcept { return m_handle != nullptr; }

private:
    HINTERNET m_handle = nullptr;
};

/**
 * @brief  C-ABI hata tamponuna taşma olmadan null-sonlandırmalı UTF-8 mesaj yazar.
 * @param  err_buf Hedef tampon adresi (nullptr olabilir).
 * @param  err_cap Hedef tampon kapasitesi (bayt; '\0' dahil).
 * @param  message Yazılacak UTF-8 hata metni.
 */
void write_error_message(char* err_buf, size_t err_cap, const char* message) noexcept {
    if (err_buf == nullptr || err_cap == 0) {
        return;
    }
    if (message == nullptr) {
        err_buf[0] = '\0';
        return;
    }
    const size_t msg_len = std::strlen(message);
    const size_t copy_len = (msg_len < (err_cap - 1)) ? msg_len : (err_cap - 1);
    if (copy_len > 0) {
        std::memcpy(err_buf, message, copy_len);
    }
    err_buf[copy_len] = '\0';
}

/**
 * @brief  WinHTTP/TLS Win32 hata kodunu açıklayıcı metin olarak hata tamponuna biçimlendirir.
 * @param  err_buf Hedef hata tamponu.
 * @param  err_cap Hedef hata tamponu kapasitesi.
 * @param  context Hatanın gerçekleştiği WinHTTP aşaması.
 * @param  win_err GetLastError() kodu.
 */
void write_win32_error(char* err_buf, size_t err_cap, const char* context, DWORD win_err) noexcept {
    if (err_buf == nullptr || err_cap == 0) {
        return;
    }
    char formatted[256] = {};
    std::snprintf(
        formatted,
        sizeof(formatted),
        "%s basarisiz oldu (Win32/TLS hata kodu: %lu).",
        (context != nullptr) ? context : "WinHTTP-TLS",
        static_cast<unsigned long>(win_err)
    );
    write_error_message(err_buf, err_cap, formatted);
}

/**
 * @brief  UTF-8 metni WinHTTP'nin gerektirdiği UTF-16 (std::wstring) biçimine dönüştürür.
 * @param  utf8 Kaynak UTF-8 metin.
 * @param  out  Çıktı UTF-16 metni.
 * @return Başarıda true, geçersiz UTF-8 veya boyut taşmasında false.
 */
bool utf8_to_wide(const char* utf8, std::wstring& out) {
    out.clear();
    if (utf8 == nullptr || utf8[0] == '\0') {
        return true;
    }

    const size_t raw_len = std::strlen(utf8);
    if (raw_len > static_cast<size_t>((std::numeric_limits<int>::max)())) {
        return false;
    }

    const int src_len = static_cast<int>(raw_len);
    const int required = MultiByteToWideChar(
        CP_UTF8,
        MB_ERR_INVALID_CHARS,
        utf8,
        src_len,
        nullptr,
        0
    );
    if (required <= 0) {
        return false;
    }

    out.resize(static_cast<size_t>(required));
    const int written = MultiByteToWideChar(
        CP_UTF8,
        MB_ERR_INVALID_CHARS,
        utf8,
        src_len,
        out.data(),
        required
    );
    return written == required;
}

/**
 * @brief  Hedef adresin yerel loopback olup olmadığını denetler.
 * @param  host Ayrıştırılmış ana bilgisayar adı.
 * @return Loopback ise true, değilse false.
 */
bool is_loopback_host(const std::wstring& host) noexcept {
    if (host == L"127.0.0.1" || host == L"::1" || host == L"[::1]") {
        return true;
    }
    return _wcsicmp(host.c_str(), L"localhost") == 0;
}

/**
 * @brief  TLS 1.2/1.3 korumalı HTTPS isteğini yürüten iç çekirdek fonksiyonu.
 * @note   Eski ve zayıf SSLv3/TLS 1.0/TLS 1.1 protokolleri bilinçli olarak dışlanır.
 */
int32_t execute_https_request_impl(
    const char* method,
    const char* url,
    const char* headers_crlf,
    const char* body,
    int32_t* out_status,
    char* out_body,
    size_t body_cap,
    char* err_buf,
    size_t err_cap
) {
    if (out_status != nullptr) {
        *out_status = 0;
    }
    if (out_body != nullptr && body_cap > 0) {
        out_body[0] = '\0';
    }
    if (err_buf != nullptr && err_cap > 0) {
        err_buf[0] = '\0';
    }

    if (url == nullptr || url[0] == '\0') {
        write_error_message(err_buf, err_cap, "Gecersiz arguman: url bos veya nullptr.");
        return -1;
    }

    const char* effective_method = (method != nullptr && method[0] != '\0') ? method : "GET";

    std::wstring method_w;
    std::wstring url_w;
    if (!utf8_to_wide(effective_method, method_w) || !utf8_to_wide(url, url_w)) {
        write_error_message(err_buf, err_cap, "Gecersiz UTF-8 method veya url verisi.");
        return -2;
    }

    const size_t url_buf_len = url_w.size() + 1;
    std::vector<wchar_t> host_buf(url_buf_len, L'\0');
    std::vector<wchar_t> path_buf(url_buf_len, L'\0');
    std::vector<wchar_t> extra_buf(url_buf_len, L'\0');

    URL_COMPONENTS uc = {};
    uc.dwStructSize = sizeof(URL_COMPONENTS);
    uc.lpszHostName = host_buf.data();
    uc.dwHostNameLength = static_cast<DWORD>(host_buf.size());
    uc.lpszUrlPath = path_buf.data();
    uc.dwUrlPathLength = static_cast<DWORD>(path_buf.size());
    uc.lpszExtraInfo = extra_buf.data();
    uc.dwExtraInfoLength = static_cast<DWORD>(extra_buf.size());

    if (!WinHttpCrackUrl(url_w.c_str(), static_cast<DWORD>(url_w.size()), 0, &uc)) {
        write_win32_error(err_buf, err_cap, "WinHttpCrackUrl", GetLastError());
        return -3;
    }

    // Düz metin HTTP trafiğinin yanlışlıkla güvenli kanala sızmasını önlemek için şema kesin denetlenir.
    if (uc.nScheme != INTERNET_SCHEME_HTTPS) {
        write_error_message(
            err_buf,
            err_cap,
            "https.dll yalnizca https:// protokolunu kabul eder; duz HTTP icin http.dll kullanin."
        );
        return -4;
    }

    const std::wstring host(uc.lpszHostName, uc.dwHostNameLength);
    if (host.empty()) {
        write_error_message(err_buf, err_cap, "URL icinde gecerli ana bilgisayar (host) bulunamadi.");
        return -3;
    }

    std::wstring target;
    if (uc.dwUrlPathLength > 0) {
        target.assign(uc.lpszUrlPath, uc.dwUrlPathLength);
    } else {
        target = L"/";
    }
    if (uc.dwExtraInfoLength > 0) {
        target.append(uc.lpszExtraInfo, uc.dwExtraInfoLength);
    }

    const DWORD access_type = is_loopback_host(host)
        ? WINHTTP_ACCESS_TYPE_NO_PROXY
        : WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY;

    ScopedWinHttp session(WinHttpOpen(
        L"BoostHTTPS/1.0",
        access_type,
        WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS,
        0
    ));
    if (!session) {
        session.reset(WinHttpOpen(
            L"BoostHTTPS/1.0",
            WINHTTP_ACCESS_TYPE_NO_PROXY,
            WINHTTP_NO_PROXY_NAME,
            WINHTTP_NO_PROXY_BYPASS,
            0
        ));
        if (!session) {
            write_win32_error(err_buf, err_cap, "WinHttpOpen", GetLastError());
            return -5;
        }
    }

    // Modern güvenlik gereği öncelikle TLS 1.2 + TLS 1.3 zorunlu kılınır;
    // işletim sistemi TLS 1.3 bayrağını tanımazsa TLS 1.2'ye güvenli geri dönüş yapılır.
    DWORD secure_protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2 | WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3;
    if (!WinHttpSetOption(
            session.get(),
            WINHTTP_OPTION_SECURE_PROTOCOLS,
            &secure_protocols,
            sizeof(secure_protocols))) {
        DWORD tls12_only = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
        if (!WinHttpSetOption(
                session.get(),
                WINHTTP_OPTION_SECURE_PROTOCOLS,
                &tls12_only,
                sizeof(tls12_only))) {
            write_win32_error(err_buf, err_cap, "WinHttpSetOption(TLS)", GetLastError());
            return -5;
        }
    }

    WinHttpSetTimeouts(session.get(), 10000, 10000, 15000, 15000);

    ScopedWinHttp connection(WinHttpConnect(
        session.get(),
        host.c_str(),
        uc.nPort,
        0
    ));
    if (!connection) {
        write_win32_error(err_buf, err_cap, "WinHttpConnect", GetLastError());
        return -6;
    }

    // WINHTTP_FLAG_SECURE bayrağı TLS el sıkışmasını (handshake) ve X.509 sertifika doğrulamasını etkinleştirir.
    ScopedWinHttp request(WinHttpOpenRequest(
        connection.get(),
        method_w.c_str(),
        target.c_str(),
        nullptr,
        WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES,
        WINHTTP_FLAG_SECURE
    ));
    if (!request) {
        write_win32_error(err_buf, err_cap, "WinHttpOpenRequest", GetLastError());
        return -7;
    }

    if (headers_crlf != nullptr && headers_crlf[0] != '\0') {
        std::wstring headers_w;
        if (!utf8_to_wide(headers_crlf, headers_w)) {
            write_error_message(err_buf, err_cap, "Gecersiz UTF-8 istek basliklari (headers_crlf).");
            return -2;
        }
        if (!WinHttpAddRequestHeaders(
                request.get(),
                headers_w.c_str(),
                static_cast<DWORD>(headers_w.size()),
                WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE)) {
            write_win32_error(err_buf, err_cap, "WinHttpAddRequestHeaders", GetLastError());
            return -8;
        }
    }

    DWORD body_len = 0;
    LPVOID body_ptr = WINHTTP_NO_REQUEST_DATA;
    if (body != nullptr && body[0] != '\0') {
        const size_t raw_body_len = std::strlen(body);
        if (raw_body_len > static_cast<size_t>((std::numeric_limits<DWORD>::max)())) {
            write_error_message(err_buf, err_cap, "Istek govdesi 32-bit WinHTTP sinirini asiyor.");
            return -9;
        }
        body_len = static_cast<DWORD>(raw_body_len);
        body_ptr = const_cast<LPVOID>(static_cast<const void*>(body));
    }

    if (!WinHttpSendRequest(
            request.get(),
            WINHTTP_NO_ADDITIONAL_HEADERS,
            0,
            body_ptr,
            body_len,
            body_len,
            0)) {
        write_win32_error(err_buf, err_cap, "WinHttpSendRequest", GetLastError());
        return -10;
    }

    if (!WinHttpReceiveResponse(request.get(), nullptr)) {
        write_win32_error(err_buf, err_cap, "WinHttpReceiveResponse", GetLastError());
        return -11;
    }

    DWORD status_code = 0;
    DWORD status_size = sizeof(status_code);
    if (!WinHttpQueryHeaders(
            request.get(),
            WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX,
            &status_code,
            &status_size,
            WINHTTP_NO_HEADER_INDEX)) {
        write_win32_error(err_buf, err_cap, "WinHttpQueryHeaders", GetLastError());
        return -12;
    }

    if (out_status != nullptr) {
        *out_status = static_cast<int32_t>(status_code);
    }

    std::string response_buffer;
    constexpr DWORD kChunkSize = 16384;
    std::vector<char> chunk(kChunkSize);
    bool truncated = false;

    for (;;) {
        DWORD available = 0;
        if (!WinHttpQueryDataAvailable(request.get(), &available)) {
            write_win32_error(err_buf, err_cap, "WinHttpQueryDataAvailable", GetLastError());
            return -13;
        }
        if (available == 0) {
            break;
        }

        DWORD remaining = available;
        while (remaining > 0) {
            const DWORD to_read = (remaining < kChunkSize) ? remaining : kChunkSize;
            DWORD bytes_read = 0;
            if (!WinHttpReadData(request.get(), chunk.data(), to_read, &bytes_read)) {
                write_win32_error(err_buf, err_cap, "WinHttpReadData", GetLastError());
                return -14;
            }
            if (bytes_read == 0) {
                break;
            }

            if (out_body != nullptr && body_cap > 0) {
                const size_t max_payload = body_cap - 1;
                if (response_buffer.size() < max_payload) {
                    const size_t room = max_payload - response_buffer.size();
                    const size_t take = (static_cast<size_t>(bytes_read) <= room)
                        ? static_cast<size_t>(bytes_read)
                        : room;
                    response_buffer.append(chunk.data(), take);
                    if (take < static_cast<size_t>(bytes_read)) {
                        truncated = true;
                    }
                } else {
                    truncated = true;
                }
            }
            remaining -= bytes_read;
        }
    }

    if (out_body != nullptr && body_cap > 0) {
        if (!response_buffer.empty()) {
            std::memcpy(out_body, response_buffer.data(), response_buffer.size());
        }
        out_body[response_buffer.size()] = '\0';
    }

    if (truncated) {
        write_error_message(
            err_buf,
            err_cap,
            "Yanit govdesi out_body tampon kapasitesini asti (kismi icerik yazildi)."
        );
        return -15;
    }

    return 0;
}

} // namespace

BOOST_EXTERN_C_BEGIN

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
) {
    // C-ABI sınırında C++ istisnası geçişini engellemek için try/catch(...) kalkanı uygulanır.
    try {
        return execute_https_request_impl(
            method,
            url,
            headers_crlf,
            body,
            out_status,
            out_body,
            body_cap,
            err_buf,
            err_cap
        );
    } catch (...) {
        write_error_message(err_buf, err_cap, "boost_https_request icinde beklenmeyen dahili istisna.");
        return -99;
    }
}

BOOST_HTTPS_API int32_t boost_https_get(
    const char* url,
    int32_t* out_status,
    char* out_body,
    size_t body_cap,
    char* err_buf,
    size_t err_cap
) {
    return boost_https_request(
        "GET",
        url,
        nullptr,
        nullptr,
        out_status,
        out_body,
        body_cap,
        err_buf,
        err_cap
    );
}

BOOST_HTTPS_API int32_t boost_https_post(
    const char* url,
    const char* content_type,
    const char* body,
    int32_t* out_status,
    char* out_body,
    size_t body_cap,
    char* err_buf,
    size_t err_cap
) {
    try {
        std::string header_block;
        if (content_type != nullptr && content_type[0] != '\0') {
            header_block.reserve(std::strlen(content_type) + 20);
            header_block.append("Content-Type: ");
            header_block.append(content_type);
            header_block.append("\r\n");
        }
        return boost_https_request(
            "POST",
            url,
            header_block.empty() ? nullptr : header_block.c_str(),
            body,
            out_status,
            out_body,
            body_cap,
            err_buf,
            err_cap
        );
    } catch (...) {
        write_error_message(err_buf, err_cap, "boost_https_post icinde beklenmeyen dahili istisna.");
        return -99;
    }
}

BOOST_EXTERN_C_END
