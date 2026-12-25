/**
 * @file    wwwroot_core.cpp
 * @module  Boost.Net.WwwRoot (wwwroot.dll)
 * @purpose Windows Winsock2 üzerinde çalışan, 127.0.0.1 loopback adresine bağlı gömülü
 *          HTTP/1.1 statik dosya sunucusudur. Dinamik port ataması (port == 0 -> getsockname),
 *          dizin dışına çıkış (path traversal) engellemesi, 64 KB akışlı (streaming) dosya
 *          gönderimi, kapsamlı MIME eşlemesi ve kilitlenmesiz (deadlock-free) kapatma sağlar.
 *          Bağımlılıklar: <winsock2.h>, <ws2tcpip.h>, <windows.h>, boost_net.h.
 */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

// winsock2.h, windows.h içindeki eski winsock.h çakışmasını önlemek için her zaman önce eklenir.
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include <atomic>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <thread>
#include <vector>

#include "boost_net.h"

#ifdef _MSC_VER
#pragma comment(lib, "ws2_32.lib")
#endif

namespace {

/**
 * @brief  Winsock2 SOCKET tutamaçları için deterministik RAII sarmalayıcısı.
 * @note   Sahiplik: Tekil sahiplidir (kopyalanamaz, taşınabilir).
 *         Yaşam döngüsü: Kapsam sonunda geçerli soketi closesocket ile kapatır.
 */
class ScopedSocket {
public:
    ScopedSocket() noexcept = default;

    explicit ScopedSocket(SOCKET sock) noexcept
        : m_sock(sock) {}

    ~ScopedSocket() noexcept {
        reset();
    }

    ScopedSocket(const ScopedSocket&) = delete;
    ScopedSocket& operator=(const ScopedSocket&) = delete;

    ScopedSocket(ScopedSocket&& other) noexcept
        : m_sock(other.m_sock) {
        other.m_sock = INVALID_SOCKET;
    }

    ScopedSocket& operator=(ScopedSocket&& other) noexcept {
        if (this != &other) {
            reset();
            m_sock = other.m_sock;
            other.m_sock = INVALID_SOCKET;
        }
        return *this;
    }

    void reset(SOCKET new_sock = INVALID_SOCKET) noexcept {
        if (m_sock != INVALID_SOCKET) {
            closesocket(m_sock);
        }
        m_sock = new_sock;
    }

    [[nodiscard]] SOCKET release() noexcept {
        SOCKET tmp = m_sock;
        m_sock = INVALID_SOCKET;
        return tmp;
    }

    [[nodiscard]] SOCKET get() const noexcept { return m_sock; }
    [[nodiscard]] bool valid() const noexcept { return m_sock != INVALID_SOCKET; }

private:
    SOCKET m_sock = INVALID_SOCKET;
};

/**
 * @brief  Sabit boyutlu C hata tamponuna güvenli, null-sonlandırmalı UTF-8 mesaj yazar.
 * @param  err_buf Hedef tampon (nullptr olabilir).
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
 * @brief  Winsock hata kodunu açıklayıcı metinle hata tamponuna yazar.
 * @param  err_buf Hedef hata tamponu.
 * @param  err_cap Hedef hata tamponu kapasitesi.
 * @param  context Hatanın gerçekleştiği işlem adı.
 * @param  wsa_err WSAGetLastError() kodu.
 */
void write_wsa_error(char* err_buf, size_t err_cap, const char* context, int wsa_err) noexcept {
    if (err_buf == nullptr || err_cap == 0) {
        return;
    }
    char formatted[256] = {};
    std::snprintf(
        formatted,
        sizeof(formatted),
        "%s basarisiz oldu (WSA hata kodu: %d).",
        (context != nullptr) ? context : "Winsock",
        wsa_err
    );
    write_error_message(err_buf, err_cap, formatted);
}

/**
 * @brief  UTF-8 dosya yolunu Windows std::filesystem::path nesnesine güvenle dönüştürür.
 * @param  utf8_path Kaynak UTF-8 yol metni.
 * @param  out_path  Dönüştürülmüş std::filesystem::path çıktısı.
 * @return Dönüşüm geçerliyse true, geçersiz UTF-8 durumunda false.
 */
bool utf8_to_fs_path(const char* utf8_path, std::filesystem::path& out_path) {
    out_path.clear();
    if (utf8_path == nullptr || utf8_path[0] == '\0') {
        return false;
    }
    const size_t raw_len = std::strlen(utf8_path);
    if (raw_len > static_cast<size_t>((std::numeric_limits<int>::max)())) {
        return false;
    }
    const int src_len = static_cast<int>(raw_len);
    const int required = MultiByteToWideChar(
        CP_UTF8,
        MB_ERR_INVALID_CHARS,
        utf8_path,
        src_len,
        nullptr,
        0
    );
    if (required <= 0) {
        return false;
    }
    std::wstring wide(static_cast<size_t>(required), L'\0');
    const int written = MultiByteToWideChar(
        CP_UTF8,
        MB_ERR_INVALID_CHARS,
        utf8_path,
        src_len,
        wide.data(),
        required
    );
    if (written != required) {
        return false;
    }
    out_path = std::filesystem::path(wide);
    return true;
}

/**
 * @brief  ASCII onaltılık (hex) karakteri 0..15 tamsayısına çevirir.
 * @param  ch Denetlenecek karakter.
 * @return Geçerliyse 0..15, değilse -1.
 */
int hex_digit_value(char ch) noexcept {
    if (ch >= '0' && ch <= '9') {
        return ch - '0';
    }
    if (ch >= 'a' && ch <= 'f') {
        return 10 + (ch - 'a');
    }
    if (ch >= 'A' && ch <= 'F') {
        return 10 + (ch - 'A');
    }
    return -1;
}

/**
 * @brief  URL yolundaki %XX kodlamalarını çözer; null bayt (%00) enjeksiyonunu reddeder.
 * @param  encoded Ham URL yolu.
 * @param  decoded Çözülmüş UTF-8 yol çıktısı.
 * @return Geçerliyse true, bozuk kaçış veya null bayt içeriyorsa false.
 */
bool url_decode_path(const std::string& encoded, std::string& decoded) {
    decoded.clear();
    decoded.reserve(encoded.size());

    for (size_t i = 0; i < encoded.size(); ++i) {
        const char c = encoded[i];
        if (c == '%') {
            if (i + 2 >= encoded.size()) {
                return false;
            }
            const int hi = hex_digit_value(encoded[i + 1]);
            const int lo = hex_digit_value(encoded[i + 2]);
            if (hi < 0 || lo < 0) {
                return false;
            }
            const unsigned char byte_val = static_cast<unsigned char>((hi << 4) | lo);
            // Null bayt enjeksiyonu dosya yolu kesme saldırılarına yol açabileceği için kesin reddedilir.
            if (byte_val == 0) {
                return false;
            }
            decoded.push_back(static_cast<char>(byte_val));
            i += 2;
        } else {
            decoded.push_back(c);
        }
    }
    return true;
}

/**
 * @brief  Çözülmüş URL yolunun kök dizin içinde güvenli kalıp kalmadığını doğrular.
 * @param  root_canonical Kanonikleştirilmiş kök dizin.
 * @param  raw_target     HTTP istek hedefi (örn. "/index.html" veya "/assets/app.js?v=1").
 * @param  out_file       Çözümlenmiş güvenli yerel dosya yolu.
 * @return 200 (güvenli çözümlendi), 400 (geçersiz istek), 403 (path traversal yasak).
 */
int resolve_safe_path(
    const std::filesystem::path& root_canonical,
    const std::string& raw_target,
    std::filesystem::path& out_file
) {
    out_file.clear();

    // Sorgu dizesi (?...) ve parça (#...) yerel dosya yolundan ayrılır.
    std::string path_part = raw_target;
    const size_t cut_pos = path_part.find_first_of("?#");
    if (cut_pos != std::string::npos) {
        path_part.resize(cut_pos);
    }

    std::string decoded;
    if (!url_decode_path(path_part, decoded)) {
        return 400;
    }

    if (decoded.empty() || decoded[0] != '/') {
        return 400;
    }

    // Ters eğik çizgi ve sürücü harfi (:) Windows'ta kök dışına kaçış vektörü oluşturduğundan reddedilir.
    if (decoded.find('\\') != std::string::npos || decoded.find(':') != std::string::npos) {
        return 403;
    }

    if (decoded == "/") {
        decoded = "/index.html";
    } else if (decoded.back() == '/') {
        decoded.append("index.html");
    }

    // Yol parçalarını tek tek denetleyerek herhangi bir ".." üst dizin geçişini kanonikleştirmeden önce keseriz.
    std::filesystem::path relative;
    size_t start = 1;
    while (start <= decoded.size()) {
        const size_t slash = decoded.find('/', start);
        const std::string segment = (slash == std::string::npos)
            ? decoded.substr(start)
            : decoded.substr(start, slash - start);

        if (segment == "..") {
            return 403;
        }
        if (!segment.empty() && segment != ".") {
            std::filesystem::path seg_path;
            if (!utf8_to_fs_path(segment.c_str(), seg_path)) {
                return 400;
            }
            relative /= seg_path;
        }

        if (slash == std::string::npos) {
            break;
        }
        start = slash + 1;
    }

    std::error_code ec;
    std::filesystem::path candidate = std::filesystem::weakly_canonical(root_canonical / relative, ec);
    if (ec) {
        return 403;
    }

    // Kök dizin sınırı bileşen bazlı (component-wise) doğrulanır; "C:\site2" asla "C:\site" önekiyle eşleşmez.
    auto root_it = root_canonical.begin();
    auto cand_it = candidate.begin();
    for (; root_it != root_canonical.end(); ++root_it, ++cand_it) {
        if (cand_it == candidate.end()) {
            return 403;
        }
        // Windows dosya sisteminde büyük/küçük harf duyarsızlığı nedeniyle _wcsicmp ile güvenli karşılaştırma yapılır.
        if (_wcsicmp(root_it->c_str(), cand_it->c_str()) != 0) {
            return 403;
        }
    }

    out_file = std::move(candidate);
    return 200;
}

/**
 * @brief  TCP soketi üzerinden tüm baytları kısmi gönderimleri (partial send) yöneterek iletir.
 * @param  sock Hedef istemci soketi.
 * @param  data Gönderilecek veri adresi.
 * @param  len  Gönderilecek bayt uzunluğu.
 * @return Tüm baytlar gönderildiyse true, soket hatasında false.
 */
bool send_all(SOCKET sock, const char* data, size_t len) noexcept {
    size_t total_sent = 0;
    while (total_sent < len) {
        const size_t remaining = len - total_sent;
        const int chunk_len = (remaining > 65536) ? 65536 : static_cast<int>(remaining);
        const int sent = send(sock, data + total_sent, chunk_len, 0);
        if (sent <= 0) {
            return false;
        }
        total_sent += static_cast<size_t>(sent);
    }
    return true;
}

/**
 * @brief  İstemciye standart HTTP/1.1 hata yanıtı (400, 403, 404, 405 vb.) gönderir.
 * @param  sock        İstemci soketi.
 * @param  status_code HTTP durum kodu.
 * @param  reason      HTTP durum açıklaması (örn. "Not Found").
 * @param  body_text   Yanıt gövdesi (UTF-8 düz metin).
 * @param  head_only   HEAD isteğinde yalnızca başlıkların gönderilmesini sağlar.
 */
void send_simple_response(
    SOCKET sock,
    int status_code,
    const char* reason,
    const char* body_text,
    bool head_only
) {
    const std::string body = (body_text != nullptr) ? body_text : "";
    char header_buf[512] = {};
    const int header_len = std::snprintf(
        header_buf,
        sizeof(header_buf),
        "HTTP/1.1 %d %s\r\n"
        "Content-Type: text/plain; charset=utf-8\r\n"
        "Content-Length: %zu\r\n"
        "X-Content-Type-Options: nosniff\r\n"
        "Connection: close\r\n"
        "\r\n",
        status_code,
        (reason != nullptr) ? reason : "Error",
        body.size()
    );
    if (header_len <= 0) {
        return;
    }
    if (!send_all(sock, header_buf, static_cast<size_t>(header_len))) {
        return;
    }
    if (!head_only && !body.empty()) {
        send_all(sock, body.data(), body.size());
    }
}

/**
 * @brief  Tekil bir HTTP/1.1 istemci bağlantısını okur, statik dosyayı sunar ve kapatır.
 * @param  client_sock    Kabul edilmiş istemci soketi (RAII ile fonksiyonda kapatılır).
 * @param  root_canonical Kanonik kök dizin yolu.
 */
void handle_client_connection(ScopedSocket client_sock, const std::filesystem::path& root_canonical) {
    // Yavaş veya kopuk istemcilerin sunucu iş parçacığını kilitlemesini önlemek için 5 sn zaman aşımı konur.
    const DWORD timeout_ms = 5000;
    setsockopt(
        client_sock.get(),
        SOL_SOCKET,
        SO_RCVTIMEO,
        reinterpret_cast<const char*>(&timeout_ms),
        sizeof(timeout_ms)
    );
    setsockopt(
        client_sock.get(),
        SOL_SOCKET,
        SO_SNDTIMEO,
        reinterpret_cast<const char*>(&timeout_ms),
        sizeof(timeout_ms)
    );

    // HTTP istek başlıklarını en fazla 16 KB olacak şekilde okuyoruz; bellek tüketimi sınırlıdır.
    constexpr size_t kMaxHeaderBytes = 16384;
    std::string request_data;
    request_data.reserve(1024);
    char recv_buf[2048] = {};

    while (request_data.size() < kMaxHeaderBytes) {
        const int received = recv(client_sock.get(), recv_buf, static_cast<int>(sizeof(recv_buf)), 0);
        if (received <= 0) {
            return;
        }
        request_data.append(recv_buf, static_cast<size_t>(received));
        if (request_data.find("\r\n\r\n") != std::string::npos) {
            break;
        }
    }

    const size_t line_end = request_data.find("\r\n");
    if (line_end == std::string::npos) {
        send_simple_response(client_sock.get(), 400, "Bad Request", "400 Bad Request", false);
        return;
    }

    const std::string request_line = request_data.substr(0, line_end);
    const size_t sp1 = request_line.find(' ');
    if (sp1 == std::string::npos) {
        send_simple_response(client_sock.get(), 400, "Bad Request", "400 Bad Request", false);
        return;
    }
    const size_t sp2 = request_line.find(' ', sp1 + 1);
    if (sp2 == std::string::npos) {
        send_simple_response(client_sock.get(), 400, "Bad Request", "400 Bad Request", false);
        return;
    }

    const std::string method = request_line.substr(0, sp1);
    const std::string target = request_line.substr(sp1 + 1, sp2 - sp1 - 1);

    const bool is_get = (method == "GET");
    const bool is_head = (method == "HEAD");
    if (!is_get && !is_head) {
        send_simple_response(
            client_sock.get(),
            405,
            "Method Not Allowed",
            "405 Method Not Allowed",
            false
        );
        return;
    }

    std::filesystem::path resolved_file;
    const int path_status = resolve_safe_path(root_canonical, target, resolved_file);
    if (path_status == 400) {
        send_simple_response(client_sock.get(), 400, "Bad Request", "400 Bad Request", is_head);
        return;
    }
    if (path_status == 403) {
        send_simple_response(client_sock.get(), 403, "Forbidden", "403 Forbidden", is_head);
        return;
    }

    std::error_code ec;
    if (std::filesystem::is_directory(resolved_file, ec)) {
        resolved_file /= L"index.html";
    }

    if (!std::filesystem::exists(resolved_file, ec) || !std::filesystem::is_regular_file(resolved_file, ec)) {
        send_simple_response(client_sock.get(), 404, "Not Found", "404 Not Found", is_head);
        return;
    }

    const uintmax_t file_size = std::filesystem::file_size(resolved_file, ec);
    if (ec) {
        send_simple_response(client_sock.get(), 404, "Not Found", "404 Not Found", is_head);
        return;
    }

    std::ifstream file_stream(resolved_file, std::ios::binary);
    if (!file_stream.is_open()) {
        send_simple_response(client_sock.get(), 404, "Not Found", "404 Not Found", is_head);
        return;
    }

    // Uzantı UTF-8'e çevrilerek ortak C-ABI MIME eşleme tablosu üzerinden tek noktadan çözümlenir.
    const std::string ext_utf8 = resolved_file.extension().string();
    const char* mime_type = boost_wwwroot_mime_type(ext_utf8.c_str());

    char header_buf[512] = {};
    const int header_len = std::snprintf(
        header_buf,
        sizeof(header_buf),
        "HTTP/1.1 200 OK\r\n"
        "Content-Type: %s\r\n"
        "Content-Length: %llu\r\n"
        "X-Content-Type-Options: nosniff\r\n"
        "Connection: close\r\n"
        "\r\n",
        mime_type,
        static_cast<unsigned long long>(file_size)
    );
    if (header_len <= 0 || !send_all(client_sock.get(), header_buf, static_cast<size_t>(header_len))) {
        return;
    }

    if (is_head) {
        return;
    }

    // Büyük medya/ikili dosyaların RAM'i şişirmemesi için 64 KB bloklarla akışlı (streaming) gönderim yapılır.
    constexpr size_t kStreamChunk = 65536;
    std::vector<char> io_buf(kStreamChunk);
    while (file_stream) {
        file_stream.read(io_buf.data(), static_cast<std::streamsize>(io_buf.size()));
        const std::streamsize read_count = file_stream.gcount();
        if (read_count <= 0) {
            break;
        }
        if (!send_all(client_sock.get(), io_buf.data(), static_cast<size_t>(read_count))) {
            break;
        }
    }
}

/**
 * @brief  İki ASCII uzantıyı büyük/küçük harf duyarsız karşılaştırır.
 * @param  a Birinci uzantı (noktasız, küçük/büyük harf karışık olabilir).
 * @param  b İkinci uzantı (küçük harf sabit).
 * @return Eşitse true, değilse false.
 */
bool ascii_iequals(const char* a, const char* b) noexcept {
    while (*a != '\0' && *b != '\0') {
        const unsigned char ca = static_cast<unsigned char>(*a);
        const unsigned char cb = static_cast<unsigned char>(*b);
        if (std::tolower(ca) != std::tolower(cb)) {
            return false;
        }
        ++a;
        ++b;
    }
    return *a == '\0' && *b == '\0';
}

} // namespace

/**
 * @brief  Yerel statik HTTP/1.1 web sunucusunun dahili durum yapısı (opaque handle).
 * @note   Sahiplik: boost_wwwroot_start() tarafından tahsis edilir, boost_wwwroot_stop() ile silinir.
 *         İş parçacığı güvenliği: Durum bayrakları ve dinleme soketi std::atomic ile korunur;
 *         arka plan dinleme döngüsü boost_wwwroot_stop() içinde soket kapatılarak ve join() ile sonlandırılır.
 */
struct BoostWebServer {
    std::filesystem::path root_canonical;
    std::atomic<SOCKET> listen_socket{ INVALID_SOCKET };
    std::atomic<bool> running{ false };
    std::atomic<bool> stop_requested{ false };
    uint16_t bound_port = 0;
    bool wsa_initialized = false;
    std::thread worker_thread;
};

namespace {

/**
 * @brief  Arka plan iş parçacığında çalışan HTTP/1.1 bağlantı kabul (accept) döngüsü.
 * @param  server Çalıştırılan sunucu örneği.
 */
void server_accept_loop(BoostWebServer* server) {
    while (!server->stop_requested.load(std::memory_order_acquire)) {
        const SOCKET listen_sock = server->listen_socket.load(std::memory_order_acquire);
        if (listen_sock == INVALID_SOCKET) {
            break;
        }

        // Kısa aralıklı select() kullanımı, stop_requested bayrağına kilitlenmeden yanıt vermeyi garanti eder.
        fd_set read_fds;
        FD_ZERO(&read_fds);
        FD_SET(listen_sock, &read_fds);

        timeval tv = {};
        tv.tv_sec = 0;
        tv.tv_usec = 100000; // 100 ms

        const int ready = select(0, &read_fds, nullptr, nullptr, &tv);
        if (ready == SOCKET_ERROR) {
            // boost_wwwroot_stop() dinleme soketini kapattığında select() hata dönerek döngüyü temizce bitirir.
            break;
        }
        if (ready == 0) {
            continue;
        }

        if (server->stop_requested.load(std::memory_order_acquire)) {
            break;
        }

        sockaddr_in client_addr = {};
        int addr_len = sizeof(client_addr);
        SOCKET accepted = accept(
            listen_sock,
            reinterpret_cast<sockaddr*>(&client_addr),
            &addr_len
        );
        if (accepted == INVALID_SOCKET) {
            if (server->stop_requested.load(std::memory_order_acquire)) {
                break;
            }
            continue;
        }

        // İstemci isteği doğrudan RAII soket sarmalayıcısı ile işlenir; istisna çıksa bile soket sızmaz.
        try {
            handle_client_connection(ScopedSocket(accepted), server->root_canonical);
        } catch (...) {
            // Tekil bir hatalı istemci isteğinin sunucu dinleme döngüsünü çökertmesi engellenir.
        }
    }

    server->running.store(false, std::memory_order_release);
}

} // namespace

BOOST_EXTERN_C_BEGIN

BOOST_WWWROOT_API BoostWebServerHandle boost_wwwroot_start(
    const char* root_dir_utf8,
    uint16_t port,
    char* err_buf,
    size_t err_cap
) {
    try {
        if (err_buf != nullptr && err_cap > 0) {
            err_buf[0] = '\0';
        }

        if (root_dir_utf8 == nullptr || root_dir_utf8[0] == '\0') {
            write_error_message(err_buf, err_cap, "Gecersiz arguman: root_dir_utf8 bos veya nullptr.");
            return nullptr;
        }

        std::filesystem::path raw_root;
        if (!utf8_to_fs_path(root_dir_utf8, raw_root)) {
            write_error_message(err_buf, err_cap, "Gecersiz UTF-8 kok dizin yolu.");
            return nullptr;
        }

        std::error_code ec;
        if (!std::filesystem::exists(raw_root, ec) || !std::filesystem::is_directory(raw_root, ec)) {
            write_error_message(err_buf, err_cap, "Belirtilen kok dizin mevcut degil veya klasor degil.");
            return nullptr;
        }

        std::filesystem::path canonical_root = std::filesystem::weakly_canonical(raw_root, ec);
        if (ec || canonical_root.empty()) {
            write_error_message(err_buf, err_cap, "Kok dizin kanonik yolu cozumlenemedi.");
            return nullptr;
        }

        auto* server = new BoostWebServer();
        server->root_canonical = std::move(canonical_root);

        WSADATA wsa_data = {};
        const int wsa_rc = WSAStartup(MAKEWORD(2, 2), &wsa_data);
        if (wsa_rc != 0) {
            write_wsa_error(err_buf, err_cap, "WSAStartup", wsa_rc);
            delete server;
            return nullptr;
        }
        server->wsa_initialized = true;

        ScopedSocket sock(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
        if (!sock.valid()) {
            write_wsa_error(err_buf, err_cap, "socket", WSAGetLastError());
            WSACleanup();
            delete server;
            return nullptr;
        }

        if (port != 0) {
            const BOOL reuse = TRUE;
            setsockopt(
                sock.get(),
                SOL_SOCKET,
                SO_REUSEADDR,
                reinterpret_cast<const char*>(&reuse),
                sizeof(reuse)
            );
        }

        sockaddr_in addr = {};
        addr.sin_family = AF_INET;
        // Güvenlik gereği gömülü yerel sunucu yalnızca 127.0.0.1 loopback arayüzünde dinler.
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = htons(port);

        if (bind(sock.get(), reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR) {
            write_wsa_error(err_buf, err_cap, "bind", WSAGetLastError());
            sock.reset();
            WSACleanup();
            delete server;
            return nullptr;
        }

        // port == 0 verildiğinde işletim sisteminin atadığı dinamik port getsockname ile okunur.
        sockaddr_in bound_addr = {};
        int bound_len = sizeof(bound_addr);
        if (getsockname(sock.get(), reinterpret_cast<sockaddr*>(&bound_addr), &bound_len) == SOCKET_ERROR) {
            write_wsa_error(err_buf, err_cap, "getsockname", WSAGetLastError());
            sock.reset();
            WSACleanup();
            delete server;
            return nullptr;
        }
        server->bound_port = ntohs(bound_addr.sin_port);

        if (listen(sock.get(), SOMAXCONN) == SOCKET_ERROR) {
            write_wsa_error(err_buf, err_cap, "listen", WSAGetLastError());
            sock.reset();
            WSACleanup();
            delete server;
            return nullptr;
        }

        server->listen_socket.store(sock.release(), std::memory_order_release);
        server->running.store(true, std::memory_order_release);
        server->worker_thread = std::thread(server_accept_loop, server);

        return server;
    } catch (...) {
        write_error_message(err_buf, err_cap, "boost_wwwroot_start icinde beklenmeyen dahili istisna.");
        return nullptr;
    }
}

BOOST_WWWROOT_API void boost_wwwroot_stop(BoostWebServerHandle server) {
    if (server == nullptr) {
        return;
    }
    try {
        server->stop_requested.store(true, std::memory_order_release);

        // Dinleme soketi atomik olarak alınıp kapatılır; böylece accept/select anında uyanır.
        const SOCKET listen_sock = server->listen_socket.exchange(INVALID_SOCKET, std::memory_order_acq_rel);
        if (listen_sock != INVALID_SOCKET) {
            closesocket(listen_sock);
        }

        if (server->worker_thread.joinable()) {
            server->worker_thread.join();
        }

        server->running.store(false, std::memory_order_release);

        if (server->wsa_initialized) {
            WSACleanup();
            server->wsa_initialized = false;
        }

        delete server;
    } catch (...) {
        // C-ABI sınırında istisna çıkışını önlemek için sessiz kalkan uygulanır.
    }
}

BOOST_WWWROOT_API int32_t boost_wwwroot_is_running(BoostWebServerHandle server) {
    if (server == nullptr) {
        return 0;
    }
    return server->running.load(std::memory_order_acquire) ? 1 : 0;
}

BOOST_WWWROOT_API uint16_t boost_wwwroot_port(BoostWebServerHandle server) {
    if (server == nullptr) {
        return 0;
    }
    return server->bound_port;
}

BOOST_WWWROOT_API const char* boost_wwwroot_mime_type(const char* extension_utf8) {
    if (extension_utf8 == nullptr || extension_utf8[0] == '\0') {
        return "application/octet-stream";
    }

    // Hem ".html" hem "html" biçimlerini desteklemek için baştaki nokta (varsa) atlanır.
    const char* ext = (extension_utf8[0] == '.') ? (extension_utf8 + 1) : extension_utf8;
    if (ext[0] == '\0') {
        return "application/octet-stream";
    }

    if (ascii_iequals(ext, "html") || ascii_iequals(ext, "htm")) {
        return "text/html; charset=utf-8";
    }
    if (ascii_iequals(ext, "css")) {
        return "text/css; charset=utf-8";
    }
    if (ascii_iequals(ext, "js") || ascii_iequals(ext, "mjs")) {
        return "application/javascript; charset=utf-8";
    }
    if (ascii_iequals(ext, "json")) {
        return "application/json; charset=utf-8";
    }
    if (ascii_iequals(ext, "png")) {
        return "image/png";
    }
    if (ascii_iequals(ext, "jpg") || ascii_iequals(ext, "jpeg")) {
        return "image/jpeg";
    }
    if (ascii_iequals(ext, "webp")) {
        return "image/webp";
    }
    if (ascii_iequals(ext, "gif")) {
        return "image/gif";
    }
    if (ascii_iequals(ext, "ico")) {
        return "image/x-icon";
    }
    if (ascii_iequals(ext, "svg")) {
        return "image/svg+xml";
    }
    if (ascii_iequals(ext, "mp4")) {
        return "video/mp4";
    }
    if (ascii_iequals(ext, "webm")) {
        return "video/webm";
    }
    if (ascii_iequals(ext, "woff2")) {
        return "font/woff2";
    }
    if (ascii_iequals(ext, "wasm")) {
        return "application/wasm";
    }
    if (ascii_iequals(ext, "txt")) {
        return "text/plain; charset=utf-8";
    }
    if (ascii_iequals(ext, "xml")) {
        return "application/xml; charset=utf-8";
    }
    if (ascii_iequals(ext, "bst")) {
        return "text/x-boost-source; charset=utf-8";
    }
    if (ascii_iequals(ext, "bsd")) {
        return "application/x-boost-designer+json; charset=utf-8";
    }
    if (ascii_iequals(ext, "bsa")) {
        return "text/x-boost-assembly; charset=utf-8";
    }
    if (ascii_iequals(ext, "bscx")) {
        return "application/x-boost-project+json; charset=utf-8";
    }

    return "application/octet-stream";
}

BOOST_EXTERN_C_END
