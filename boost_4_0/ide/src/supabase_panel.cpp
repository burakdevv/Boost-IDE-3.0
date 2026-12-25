/**
 * @file    supabase_panel.cpp
 * @module  BoostIDE.Net.Supabase
 * @purpose WinHTTP REST/Storage istemcisi, BCrypt SHA-256 + PKCE loopback OAuth, acik HTTP hata mesajlari.
 */
#include "supabase_panel.h"
#include "bcs_bridge.h"
#include "theme.h"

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
#include <bcrypt.h>
#include <shellapi.h>

#include <imgui.h>
#include <nfd.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <thread>

namespace boost_ide::supabase {

using json = nlohmann::json;

namespace {

struct HttpResponse {
    bool        transportOk = false;
    int         statusCode  = 0;
    std::string body;
    std::string transportError;
};

struct ParsedUrl {
    bool         https = true;
    std::wstring host;
    INTERNET_PORT port = INTERNET_DEFAULT_HTTPS_PORT;
    std::wstring pathAndQuery;
};

std::string ToLower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string Trim(const std::string& s) {
    const size_t first = s.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return {};
    const size_t last = s.find_last_not_of(" \t\r\n");
    return s.substr(first, last - first + 1);
}

std::string Base64UrlEncode(const uint8_t* data, size_t len) {
    static constexpr char kTable[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    std::string out;
    out.reserve(((len + 2) / 3) * 4);
    for (size_t i = 0; i < len; i += 3) {
        const uint32_t b0 = data[i];
        const uint32_t b1 = (i + 1 < len) ? data[i + 1] : 0u;
        const uint32_t b2 = (i + 2 < len) ? data[i + 2] : 0u;
        const uint32_t triple = (b0 << 16) | (b1 << 8) | b2;
        out.push_back(kTable[(triple >> 18) & 0x3F]);
        out.push_back(kTable[(triple >> 12) & 0x3F]);
        if (i + 1 < len) out.push_back(kTable[(triple >> 6) & 0x3F]);
        if (i + 2 < len) out.push_back(kTable[triple & 0x3F]);
    }
    return out;
}

bool ComputeSha256Raw(const uint8_t* data, size_t len, std::array<uint8_t, 32>& outHash) {
    BCRYPT_ALG_HANDLE hAlg = nullptr;
    BCRYPT_HASH_HANDLE hHash = nullptr;
    if (::BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0) {
        return false;
    }
    bool ok = false;
    if (::BCryptCreateHash(hAlg, &hHash, nullptr, 0, nullptr, 0, 0) == 0) {
        if (::BCryptHashData(hHash, const_cast<PUCHAR>(data), static_cast<ULONG>(len), 0) == 0 &&
            ::BCryptFinishHash(hHash, outHash.data(), static_cast<ULONG>(outHash.size()), 0) == 0) {
            ok = true;
        }
        ::BCryptDestroyHash(hHash);
    }
    ::BCryptCloseAlgorithmProvider(hAlg, 0);
    return ok;
}

std::string BytesToHex(const std::array<uint8_t, 32>& bytes) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(64);
    for (uint8_t b : bytes) {
        out.push_back(kHex[(b >> 4) & 0xF]);
        out.push_back(kHex[b & 0xF]);
    }
    return out;
}

bool ReadFileBytes(const std::string& path, std::vector<uint8_t>& outBytes, std::string& outErr) {
    std::ifstream ifs(bcs::BcsBridge::Utf8ToWide(path), std::ios::binary | std::ios::ate);
    if (!ifs) {
        outErr = "Dosya acilamadi: " + path;
        return false;
    }
    const std::streamsize sz = ifs.tellg();
    if (sz < 0) {
        outErr = "Dosya boyutu okunamadi: " + path;
        return false;
    }
    outBytes.resize(static_cast<size_t>(sz));
    ifs.seekg(0, std::ios::beg);
    if (sz > 0 && !ifs.read(reinterpret_cast<char*>(outBytes.data()), sz)) {
        outErr = "Dosya icerigi okunamadi: " + path;
        return false;
    }
    return true;
}

bool ParseUrl(const std::string& url, ParsedUrl& out) {
    const std::wstring wurl = bcs::BcsBridge::Utf8ToWide(url);
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t hostBuf[256]{};
    wchar_t pathBuf[2048]{};
    wchar_t extraBuf[1024]{};
    uc.lpszHostName     = hostBuf;
    uc.dwHostNameLength = 256;
    uc.lpszUrlPath      = pathBuf;
    uc.dwUrlPathLength  = 2048;
    uc.lpszExtraInfo    = extraBuf;
    uc.dwExtraInfoLength = 1024;
    if (!::WinHttpCrackUrl(wurl.c_str(), static_cast<DWORD>(wurl.size()), 0, &uc)) {
        return false;
    }
    out.https = (uc.nScheme == INTERNET_SCHEME_HTTPS);
    out.host = hostBuf;
    out.port = uc.nPort;
    out.pathAndQuery = std::wstring(pathBuf) + std::wstring(extraBuf);
    if (out.pathAndQuery.empty()) out.pathAndQuery = L"/";
    return true;
}

HttpResponse WinHttpRequest(const std::string& method,
                            const std::string& url,
                            const std::vector<std::wstring>& headers,
                            const void* bodyData = nullptr,
                            size_t bodySize = 0) {
    HttpResponse res;
    ParsedUrl purl;
    if (!ParseUrl(url, purl)) {
        res.transportError = "Gecersiz URL: " + url;
        return res;
    }

    HINTERNET hSession = ::WinHttpOpen(L"BoostIDE-4.0/WinHTTP",
                                       WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                       WINHTTP_NO_PROXY_NAME,
                                       WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) {
        res.transportError = "WinHttpOpen basarisiz (err=" + std::to_string(::GetLastError()) + ")";
        return res;
    }
    ::WinHttpSetTimeouts(hSession, 8000, 8000, 15000, 15000);

    HINTERNET hConnect = ::WinHttpConnect(hSession, purl.host.c_str(), purl.port, 0);
    if (!hConnect) {
        res.transportError = "Sunucuya baglanilamadi (err=" + std::to_string(::GetLastError()) + ")";
        ::WinHttpCloseHandle(hSession);
        return res;
    }

    const std::wstring wmethod = bcs::BcsBridge::Utf8ToWide(method);
    const DWORD reqFlags = purl.https ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET hRequest = ::WinHttpOpenRequest(hConnect, wmethod.c_str(), purl.pathAndQuery.c_str(),
                                              nullptr, WINHTTP_NO_REFERER,
                                              WINHTTP_DEFAULT_ACCEPT_TYPES, reqFlags);
    if (!hRequest) {
        res.transportError = "HTTP istegi olusturulamadi (err=" + std::to_string(::GetLastError()) + ")";
        ::WinHttpCloseHandle(hConnect);
        ::WinHttpCloseHandle(hSession);
        return res;
    }

    for (const auto& hdr : headers) {
        ::WinHttpAddRequestHeaders(hRequest, hdr.c_str(), static_cast<DWORD>(-1),
                                   WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);
    }

    const BOOL sent = ::WinHttpSendRequest(
        hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
        bodySize > 0 ? const_cast<void*>(bodyData) : WINHTTP_NO_REQUEST_DATA,
        static_cast<DWORD>(bodySize), static_cast<DWORD>(bodySize), 0);

    if (!sent || !::WinHttpReceiveResponse(hRequest, nullptr)) {
        res.transportError = "Ag/TLS hatasi (WinHTTP err=" + std::to_string(::GetLastError()) + ")";
        ::WinHttpCloseHandle(hRequest);
        ::WinHttpCloseHandle(hConnect);
        ::WinHttpCloseHandle(hSession);
        return res;
    }

    DWORD statusCode = 0;
    DWORD statusSize = sizeof(statusCode);
    ::WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                          WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &statusSize,
                          WINHTTP_NO_HEADER_INDEX);
    res.statusCode = static_cast<int>(statusCode);

    DWORD bytesAvail = 0;
    while (::WinHttpQueryDataAvailable(hRequest, &bytesAvail) && bytesAvail > 0) {
        std::string chunk(bytesAvail, '\0');
        DWORD bytesRead = 0;
        if (!::WinHttpReadData(hRequest, chunk.data(), bytesAvail, &bytesRead) || bytesRead == 0) {
            break;
        }
        res.body.append(chunk.data(), bytesRead);
    }

    res.transportOk = true;
    ::WinHttpCloseHandle(hRequest);
    ::WinHttpCloseHandle(hConnect);
    ::WinHttpCloseHandle(hSession);
    return res;
}

std::string FormatSupabaseError(const char* action, const HttpResponse& res) {
    if (!res.transportOk) {
        return std::string(action) + " -> " + res.transportError;
    }
    std::string detail;
    try {
        const auto j = json::parse(res.body);
        if (j.contains("msg") && j["msg"].is_string())                   detail = j["msg"].get<std::string>();
        else if (j.contains("error_description") && j["error_description"].is_string())
                                                                         detail = j["error_description"].get<std::string>();
        else if (j.contains("message") && j["message"].is_string())       detail = j["message"].get<std::string>();
        else if (j.contains("error") && j["error"].is_string())           detail = j["error"].get<std::string>();
    } catch (...) {
        detail = res.body.substr(0, 200);
    }
    if (detail.empty()) detail = res.body.substr(0, 200);

    std::string hint;
    if (res.statusCode == 400 && detail.find("provider") != std::string::npos) {
        hint = " [Cozum: Supabase Dashboard -> Authentication -> Providers -> Google ac ve Redirect URL ekle.]";
    } else if (res.statusCode == 401) {
        hint = " [Cozum: Oturum gecersiz veya publishable_key hatali.]";
    } else if (res.statusCode == 403) {
        hint = " [Cozum: Yetki reddedildi (RLS/Admin politikasini kontrol et).]";
    } else if (res.statusCode == 422) {
        hint = " [Cozum: E-posta/sifre kurallarini veya mevcut hesap durumunu kontrol et.]";
    }
    return std::string(action) + " | HTTP " + std::to_string(res.statusCode) + ": " + detail + hint;
}

int CompareSemVer(const std::string& a, const std::string& b) {
    auto split = [](const std::string& v) {
        std::array<int, 3> p{ 0, 0, 0 };
        std::sscanf(v.c_str(), "%d.%d.%d", &p[0], &p[1], &p[2]);
        return p;
    };
    const auto pa = split(a);
    const auto pb = split(b);
    for (int i = 0; i < 3; ++i) {
        if (pa[i] != pb[i]) return (pa[i] < pb[i]) ? -1 : 1;
    }
    return 0;
}

} // namespace

SupabasePanel::~SupabasePanel() {
    m_shuttingDown.store(true);
}

bool SupabasePanel::IsAdminEmail(const std::string& email) noexcept {
    const std::string low = ToLower(Trim(email));
    return low == "bro635756@gmail.com" || low == "wenitorsoftware@gmail.com";
}

void SupabasePanel::EnqueueUi(std::function<void()> fn) {
    std::lock_guard<std::mutex> lock(m_queueMutex);
    m_uiQueue.push_back({ std::move(fn) });
}

void SupabasePanel::PollAsyncResults() {
    std::vector<PendingTaskResult> tasks;
    {
        std::lock_guard<std::mutex> lock(m_queueMutex);
        if (m_uiQueue.empty()) return;
        tasks.swap(m_uiQueue);
    }
    for (auto& t : tasks) {
        if (t.apply) t.apply();
    }
}

void SupabasePanel::Initialize(bool autoCheckUpdates) {
    wchar_t exeBuf[MAX_PATH]{};
    ::GetModuleFileNameW(nullptr, exeBuf, MAX_PATH);
    const std::filesystem::path exeDir = std::filesystem::path(exeBuf).parent_path();

    const std::vector<std::filesystem::path> configCandidates = {
        exeDir / L"config" / L"supabase_config.json",
        L"C:\\Boost\\boost_4_0\\ide\\config\\supabase_config.json",
        L"C:\\Boost\\boost_ide_3\\config\\supabase_config.json",
    };

    for (const auto& path : configCandidates) {
        std::ifstream ifs(path);
        if (!ifs) continue;
        try {
            const json j = json::parse(ifs);
            if (j.contains("supabase_url"))     m_config.url = j["supabase_url"].get<std::string>();
            if (j.contains("publishable_key"))  m_config.publishableKey = j["publishable_key"].get<std::string>();
            if (j.contains("bucket"))           m_config.bucket = j["bucket"].get<std::string>();
            if (j.contains("libraries_bucket")) m_config.librariesBucket = j["libraries_bucket"].get<std::string>();
            if (j.contains("channel"))          m_config.channel = j["channel"].get<std::string>();
            if (j.contains("current_version"))  m_config.currentVersion = j["current_version"].get<std::string>();
            m_statusMessage = "Supabase config yuklendi (" + m_config.url + ")";
            break;
        } catch (const std::exception& ex) {
            m_statusMessage = std::string("supabase_config.json okuma hatasi: ") + ex.what();
            m_statusIsError = true;
        }
    }

    if (m_config.publishableKey.empty()) {
        m_statusMessage = "Uyari: config/supabase_config.json icinde publishable_key bulunamadi.";
        m_statusIsError = true;
        return;
    }

    if (autoCheckUpdates) {
        TriggerUpdateCheck();
    }
}

void SupabasePanel::TriggerUpdateCheck() {
    if (m_config.publishableKey.empty()) return;
    const SupabaseConfig cfg = m_config;
    std::thread([this, cfg]() {
        const std::string url = cfg.url + "/rest/v1/boost_ide_releases?is_active=eq.true&channel=eq." +
                                cfg.channel + "&order=published_at.desc&limit=1";
        const std::vector<std::wstring> headers = {
            L"apikey: " + bcs::BcsBridge::Utf8ToWide(cfg.publishableKey),
            L"Accept: application/json",
        };
        const HttpResponse res = WinHttpRequest("GET", url, headers);
        if (m_shuttingDown.load()) return;

        EnqueueUi([this, res, cfg]() {
            m_lastHttpStatus = res.statusCode;
            if (!res.transportOk || res.statusCode < 200 || res.statusCode >= 300) {
                m_statusMessage = FormatSupabaseError("Guncelleme kontrolu", res);
                m_statusIsError = true;
                return;
            }
            try {
                const json arr = json::parse(res.body);
                if (arr.is_array() && !arr.empty()) {
                    const auto& row = arr[0];
                    ReleaseInfo info;
                    info.id           = row.value("id", "");
                    info.version      = row.value("version", "");
                    info.channel      = row.value("channel", cfg.channel);
                    info.title        = row.value("title", "Yeni Surum");
                    info.releaseNotes = row.value("release_notes", "");
                    info.isMandatory  = row.value("is_mandatory", false);
                    if (!info.version.empty() && CompareSemVer(info.version, cfg.currentVersion) > 0) {
                        m_latestRelease = std::move(info);
                        m_hasUpdate = true;
                        m_showUpdateModal = true;
                        m_statusMessage = "Yeni surum bulundu: v" + m_latestRelease.version;
                        m_statusIsError = false;
                        return;
                    }
                }
                m_statusMessage = "Guncel (v" + cfg.currentVersion + ")";
                m_statusIsError = false;
            } catch (const std::exception& ex) {
                m_statusMessage = std::string("Guncelleme JSON hatasi: ") + ex.what();
                m_statusIsError = true;
            }
        });
    }).detach();
}

void SupabasePanel::StartEmailAuth(bool isSignUp) {
    const std::string email = Trim(m_emailBuf);
    const std::string password = m_passwordBuf;
    if (email.empty() || password.size() < 6) {
        m_statusMessage = "Gecerli bir e-posta ve en az 6 karakterli sifre gir.";
        m_statusIsError = true;
        return;
    }

    m_busy.store(true);
    const SupabaseConfig cfg = m_config;
    std::thread([this, cfg, email, password, isSignUp]() {
        const std::string endpoint = isSignUp
                                         ? (cfg.url + "/auth/v1/signup")
                                         : (cfg.url + "/auth/v1/token?grant_type=password");
        const json body = { { "email", email }, { "password", password } };
        const std::string bodyStr = body.dump();
        const std::vector<std::wstring> headers = {
            L"apikey: " + bcs::BcsBridge::Utf8ToWide(cfg.publishableKey),
            L"Content-Type: application/json",
            L"Accept: application/json",
        };
        const HttpResponse res = WinHttpRequest("POST", endpoint, headers, bodyStr.data(), bodyStr.size());
        if (m_shuttingDown.load()) return;

        EnqueueUi([this, res, isSignUp, email]() {
            m_busy.store(false);
            m_lastHttpStatus = res.statusCode;
            if (!res.transportOk || res.statusCode < 200 || res.statusCode >= 300) {
                m_statusMessage = FormatSupabaseError(isSignUp ? "Kayit" : "Giris", res);
                m_statusIsError = true;
                return;
            }
            try {
                const json j = json::parse(res.body);
                if (j.contains("access_token") && j["access_token"].is_string()) {
                    m_session.authenticated = true;
                    m_session.accessToken   = j.value("access_token", "");
                    m_session.refreshToken  = j.value("refresh_token", "");
                    if (j.contains("user") && j["user"].is_object()) {
                        m_session.userId = j["user"].value("id", "");
                        m_session.email  = j["user"].value("email", email);
                    } else {
                        m_session.email = email;
                    }
                    m_session.isAdmin = IsAdminEmail(m_session.email);
                    m_statusMessage = "Giris basarili: " + m_session.email +
                                      (m_session.isAdmin ? " [ADMIN]" : "");
                    m_statusIsError = false;
                } else {
                    m_statusMessage = "Kayit olustu (HTTP " + std::to_string(res.statusCode) +
                                      "). E-posta dogrulamasi gerekebilir.";
                    m_statusIsError = false;
                }
            } catch (const std::exception& ex) {
                m_statusMessage = std::string("Auth JSON hatasi: ") + ex.what();
                m_statusIsError = true;
            }
        });
    }).detach();
}

void SupabasePanel::StartGooglePkceAuth() {
    m_busy.store(true);
    m_statusMessage = "Google OAuth saglayici durumu kontrol ediliyor...";
    m_statusIsError = false;
    const SupabaseConfig cfg = m_config;

    std::thread([this, cfg]() {
        // 1) Pre-flight: Google Provider Supabase tarafinda acik mi kontrol et (sessiz hata YASAK!).
        const std::vector<std::wstring> headers = {
            L"apikey: " + bcs::BcsBridge::Utf8ToWide(cfg.publishableKey),
            L"Accept: application/json",
        };
        const HttpResponse settingsRes = WinHttpRequest("GET", cfg.url + "/auth/v1/settings", headers);
        if (m_shuttingDown.load()) return;

        if (!settingsRes.transportOk || settingsRes.statusCode < 200 || settingsRes.statusCode >= 300) {
            EnqueueUi([this, settingsRes]() {
                m_busy.store(false);
                m_lastHttpStatus = settingsRes.statusCode;
                m_statusMessage = FormatSupabaseError("Google OAuth settings kontrolu", settingsRes);
                m_statusIsError = true;
            });
            return;
        }

        bool googleEnabled = false;
        try {
            const json sj = json::parse(settingsRes.body);
            if (sj.contains("external") && sj["external"].is_object()) {
                googleEnabled = sj["external"].value("google", false);
            }
        } catch (...) {
            googleEnabled = false;
        }

        if (!googleEnabled) {
            EnqueueUi([this]() {
                m_busy.store(false);
                m_lastHttpStatus = 400;
                m_statusMessage = "Google OAuth hatasi (external.google=false): Supabase Dashboard -> Authentication -> Providers -> Google henuz etkinlestirilmemis. Client ID/Secret ve Redirect URL ekledikten sonra tekrar dene.";
                m_statusIsError = true;
            });
            return;
        }

        // 2) PKCE verifier + SHA-256 code_challenge uret.
        std::array<uint8_t, 32> rawVerifier{};
        ::BCryptGenRandom(nullptr, rawVerifier.data(), static_cast<ULONG>(rawVerifier.size()),
                          BCRYPT_USE_SYSTEM_PREFERRED_RNG);
        const std::string verifier = Base64UrlEncode(rawVerifier.data(), rawVerifier.size());
        std::array<uint8_t, 32> digest{};
        ComputeSha256Raw(reinterpret_cast<const uint8_t*>(verifier.data()), verifier.size(), digest);
        const std::string challenge = Base64UrlEncode(digest.data(), digest.size());

        // 3) 127.0.0.1:<port>/callback loopback dinleyicisi baslat.
        WSADATA wsa{};
        if (::WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
            EnqueueUi([this]() {
                m_busy.store(false);
                m_statusMessage = "Winsock2 baslatilamadi.";
                m_statusIsError = true;
            });
            return;
        }

        SOCKET listenSock = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = ::htonl(INADDR_LOOPBACK);
        addr.sin_port = 0; // Bos port sec.
        if (listenSock == INVALID_SOCKET ||
            ::bind(listenSock, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR ||
            ::listen(listenSock, 1) == SOCKET_ERROR) {
            if (listenSock != INVALID_SOCKET) ::closesocket(listenSock);
            ::WSACleanup();
            EnqueueUi([this]() {
                m_busy.store(false);
                m_statusMessage = "Loopback HTTP sunucusu acilamadi.";
                m_statusIsError = true;
            });
            return;
        }

        int addrLen = sizeof(addr);
        ::getsockname(listenSock, reinterpret_cast<sockaddr*>(&addr), &addrLen);
        const uint16_t port = ::ntohs(addr.sin_port);
        const std::string redirectUrl = "http://127.0.0.1:" + std::to_string(port) + "/callback";
        const std::string authUrl = cfg.url + "/auth/v1/authorize?provider=google&redirect_to=" +
                                    redirectUrl + "&code_challenge=" + challenge +
                                    "&code_challenge_method=S256";

        ::ShellExecuteW(nullptr, L"open", bcs::BcsBridge::Utf8ToWide(authUrl).c_str(),
                        nullptr, nullptr, SW_SHOWNORMAL);

        EnqueueUi([this, redirectUrl]() {
            m_statusMessage = "Tarayici acildi. Callback bekleniyor: " + redirectUrl;
            m_statusIsError = false;
        });

        // 120 sn zaman asimi.
        fd_set fds;
        FD_ZERO(&fds);
        FD_SET(listenSock, &fds);
        timeval tv{ 120, 0 };
        const int sel = ::select(0, &fds, nullptr, nullptr, &tv);
        if (sel <= 0) {
            ::closesocket(listenSock);
            ::WSACleanup();
            EnqueueUi([this]() {
                m_busy.store(false);
                m_statusMessage = "Google OAuth zaman asimina ugradi (120 sn icinde callback gelmedi).";
                m_statusIsError = true;
            });
            return;
        }

        SOCKET client = ::accept(listenSock, nullptr, nullptr);
        std::string req;
        if (client != INVALID_SOCKET) {
            char buf[4096]{};
            const int got = ::recv(client, buf, sizeof(buf) - 1, 0);
            if (got > 0) req.assign(buf, got);
            const char* htmlResp =
                "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nConnection: close\r\n\r\n"
                "<html><body style='background:#181818;color:#ccc;font-family:Segoe UI,sans-serif;padding:40px;'>"
                "<h2>Boost IDE 4.0</h2><p>Oturum yaniti alindi. Bu sekmeyi kapatabilirsin.</p></body></html>";
            ::send(client, htmlResp, static_cast<int>(std::strlen(htmlResp)), 0);
            ::closesocket(client);
        }
        ::closesocket(listenSock);
        ::WSACleanup();

        // HTTP isteginden `code=` parametresini cikar.
        std::string code;
        const size_t codePos = req.find("code=");
        if (codePos != std::string::npos) {
            const size_t valStart = codePos + 5;
            size_t valEnd = req.find_first_of("& \r\n", valStart);
            if (valEnd == std::string::npos) valEnd = req.size();
            code = req.substr(valStart, valEnd - valStart);
        }

        if (code.empty()) {
            std::string errText = "Google OAuth callback icinde 'code' parametresi bulunamadi.";
            const size_t errPos = req.find("error_description=");
            if (errPos != std::string::npos) {
                const size_t s = errPos + 18;
                const size_t e = req.find_first_of("& \r\n", s);
                errText = "Google OAuth hatasi: " + req.substr(s, e - s);
            }
            EnqueueUi([this, errText]() {
                m_busy.store(false);
                m_statusMessage = errText;
                m_statusIsError = true;
            });
            return;
        }

        // PKCE token takasi.
        const json body = { { "auth_code", code }, { "code_verifier", verifier } };
        const std::string bodyStr = body.dump();
        const std::vector<std::wstring> tokHeaders = {
            L"apikey: " + bcs::BcsBridge::Utf8ToWide(cfg.publishableKey),
            L"Content-Type: application/json",
            L"Accept: application/json",
        };
        const HttpResponse tokRes = WinHttpRequest("POST", cfg.url + "/auth/v1/token?grant_type=pkce",
                                                   tokHeaders, bodyStr.data(), bodyStr.size());
        EnqueueUi([this, tokRes]() {
            m_busy.store(false);
            m_lastHttpStatus = tokRes.statusCode;
            if (!tokRes.transportOk || tokRes.statusCode < 200 || tokRes.statusCode >= 300) {
                m_statusMessage = FormatSupabaseError("Google PKCE token takasi", tokRes);
                m_statusIsError = true;
                return;
            }
            try {
                const json j = json::parse(tokRes.body);
                m_session.authenticated = true;
                m_session.accessToken   = j.value("access_token", "");
                m_session.refreshToken  = j.value("refresh_token", "");
                if (j.contains("user") && j["user"].is_object()) {
                    m_session.userId = j["user"].value("id", "");
                    m_session.email  = j["user"].value("email", "");
                }
                m_session.isAdmin = IsAdminEmail(m_session.email);
                m_statusMessage = "Google ile giris yapildi: " + m_session.email;
                m_statusIsError = false;
            } catch (const std::exception& ex) {
                m_statusMessage = std::string("PKCE JSON hatasi: ") + ex.what();
                m_statusIsError = true;
            }
        });
    }).detach();
}

void SupabasePanel::TriggerRefreshLibraries() {
    if (m_config.publishableKey.empty()) return;
    m_busy.store(true);
    const SupabaseConfig cfg = m_config;
    std::thread([this, cfg]() {
        const std::string url = cfg.url + "/rest/v1/boost_libraries?is_published=eq.true&order=created_at.desc";
        const std::vector<std::wstring> headers = {
            L"apikey: " + bcs::BcsBridge::Utf8ToWide(cfg.publishableKey),
            L"Accept: application/json",
        };
        const HttpResponse res = WinHttpRequest("GET", url, headers);
        if (m_shuttingDown.load()) return;

        EnqueueUi([this, res]() {
            m_busy.store(false);
            m_lastHttpStatus = res.statusCode;
            if (!res.transportOk || res.statusCode < 200 || res.statusCode >= 300) {
                m_statusMessage = FormatSupabaseError("Kutuphane listesi", res);
                m_statusIsError = true;
                return;
            }
            try {
                const json arr = json::parse(res.body);
                m_libraries.clear();
                if (arr.is_array()) {
                    for (const auto& row : arr) {
                        CommunityLibraryItem item;
                        item.id                = row.value("id", "");
                        item.slug              = row.value("slug", "");
                        item.name              = row.value("name", "");
                        item.version           = row.value("version", "");
                        item.summary           = row.value("summary", "");
                        item.authorName        = row.value("author_name", "");
                        item.dllFileName       = row.value("dll_file_name", "");
                        item.dllStoragePath    = row.value("dll_storage_path", "");
                        item.dllSha256         = row.value("dll_sha256", "");
                        item.dllSizeBytes      = row.value("dll_size_bytes", static_cast<uint64_t>(0));
                        item.readmeStoragePath = row.value("readme_storage_path", "");
                        item.rulesStoragePath  = row.value("rules_storage_path", "");
                        if (row.contains("boost_source_url") && row["boost_source_url"].is_string())
                            item.boostSourceUrl = row["boost_source_url"].get<std::string>();
                        if (row.contains("cpp_source_url") && row["cpp_source_url"].is_string())
                            item.cppSourceUrl = row["cpp_source_url"].get<std::string>();
                        item.downloadsCount    = row.value("downloads_count", static_cast<uint64_t>(0));
                        m_libraries.push_back(std::move(item));
                    }
                }
                m_statusMessage = std::to_string(m_libraries.size()) + " topluluk kutuphanesi yuklendi.";
                m_statusIsError = false;
            } catch (const std::exception& ex) {
                m_statusMessage = std::string("Kutuphane JSON hatasi: ") + ex.what();
                m_statusIsError = true;
            }
        });
    }).detach();
}

bool SupabasePanel::ValidateLibraryForm(std::string& outError) const {
    if (!m_session.authenticated) {
        outError = "Kutuphane yuklemek icin once giris yapmalisin.";
        return false;
    }
    if (Trim(m_libNameBuf).empty() || Trim(m_libSlugBuf).empty() || Trim(m_libVersionBuf).empty()) {
        outError = "Ad, slug ve surum alanlari zorunludur.";
        return false;
    }
    const std::filesystem::path dllPath(bcs::BcsBridge::Utf8ToWide(m_libDllPathBuf));
    const std::filesystem::path readmePath(bcs::BcsBridge::Utf8ToWide(m_libReadmePathBuf));
    const std::filesystem::path rulesPath(bcs::BcsBridge::Utf8ToWide(m_libRulesPathBuf));
    std::error_code ec;
    if (!std::filesystem::exists(dllPath, ec) || ToLower(dllPath.extension().string()) != ".dll") {
        outError = "Gecerli ve mevcut bir .dll dosyasi secmelisin.";
        return false;
    }
    if (!std::filesystem::exists(readmePath, ec) || readmePath.filename().string() != "README.md") {
        outError = "Dosya adi tam olarak 'README.md' olan mevcut bir dosya zorunludur.";
        return false;
    }
    if (!std::filesystem::exists(rulesPath, ec) || rulesPath.filename().string() != "rules.txt") {
        outError = "Dosya adi tam olarak 'rules.txt' olan mevcut bir dosya zorunludur.";
        return false;
    }
    const std::string bUrl = Trim(m_libBoostUrlBuf);
    const std::string cUrl = Trim(m_libCppUrlBuf);
    auto isHttp = [](const std::string& u) {
        return u.rfind("https://", 0) == 0 || u.rfind("http://", 0) == 0;
    };
    if (!isHttp(bUrl) && !isHttp(cUrl)) {
        outError = "En az bir gecerli kaynak kodu URL'si (Boost veya C++, https:// / http://) zorunludur.";
        return false;
    }
    return true;
}

void SupabasePanel::StartUploadLibrary() {
    std::string valErr;
    if (!ValidateLibraryForm(valErr)) {
        m_statusMessage = valErr;
        m_statusIsError = true;
        return;
    }

    m_busy.store(true);
    const SupabaseConfig cfg = m_config;
    const AuthSession sess = m_session;
    const std::string name = Trim(m_libNameBuf);
    const std::string slug = ToLower(Trim(m_libSlugBuf));
    const std::string version = Trim(m_libVersionBuf);
    const std::string summary = Trim(m_libSummaryBuf);
    const std::string author = Trim(m_libAuthorBuf).empty() ? sess.email : Trim(m_libAuthorBuf);
    const std::string dllPath = m_libDllPathBuf;
    const std::string readmePath = m_libReadmePathBuf;
    const std::string rulesPath = m_libRulesPathBuf;
    const std::string boostUrl = Trim(m_libBoostUrlBuf);
    const std::string cppUrl = Trim(m_libCppUrlBuf);

    std::thread([this, cfg, sess, name, slug, version, summary, author,
                 dllPath, readmePath, rulesPath, boostUrl, cppUrl]() {
        std::vector<uint8_t> dllBytes, readmeBytes, rulesBytes;
        std::string ioErr;
        if (!ReadFileBytes(dllPath, dllBytes, ioErr) ||
            !ReadFileBytes(readmePath, readmeBytes, ioErr) ||
            !ReadFileBytes(rulesPath, rulesBytes, ioErr)) {
            EnqueueUi([this, ioErr]() {
                m_busy.store(false);
                m_statusMessage = ioErr;
                m_statusIsError = true;
            });
            return;
        }

        std::array<uint8_t, 32> shaRaw{};
        ComputeSha256Raw(dllBytes.data(), dllBytes.size(), shaRaw);
        const std::string shaHex = BytesToHex(shaRaw);

        const std::string dllName = std::filesystem::path(bcs::BcsBridge::Utf8ToWide(dllPath)).filename().string();
        const std::string prefix = slug + "/" + version + "/";
        const std::string dllObj = prefix + dllName;
        const std::string readmeObj = prefix + "README.md";
        const std::string rulesObj = prefix + "rules.txt";

        auto upload = [&](const std::string& objPath, const std::vector<uint8_t>& data, const wchar_t* ctype) {
            const std::string url = cfg.url + "/storage/v1/object/" + cfg.librariesBucket + "/" + objPath;
            const std::vector<std::wstring> hdrs = {
                L"apikey: " + bcs::BcsBridge::Utf8ToWide(cfg.publishableKey),
                L"Authorization: Bearer " + bcs::BcsBridge::Utf8ToWide(sess.accessToken),
                L"x-upsert: true",
                std::wstring(L"Content-Type: ") + ctype,
            };
            return WinHttpRequest("POST", url, hdrs, data.data(), data.size());
        };

        auto r1 = upload(dllObj, dllBytes, L"application/octet-stream");
        if (!r1.transportOk || r1.statusCode >= 300) {
            EnqueueUi([this, r1]() { m_busy.store(false); m_statusMessage = FormatSupabaseError("DLL yukleme", r1); m_statusIsError = true; });
            return;
        }
        auto r2 = upload(readmeObj, readmeBytes, L"text/markdown; charset=utf-8");
        if (!r2.transportOk || r2.statusCode >= 300) {
            EnqueueUi([this, r2]() { m_busy.store(false); m_statusMessage = FormatSupabaseError("README.md yukleme", r2); m_statusIsError = true; });
            return;
        }
        auto r3 = upload(rulesObj, rulesBytes, L"text/plain; charset=utf-8");
        if (!r3.transportOk || r3.statusCode >= 300) {
            EnqueueUi([this, r3]() { m_busy.store(false); m_statusMessage = FormatSupabaseError("rules.txt yukleme", r3); m_statusIsError = true; });
            return;
        }

        json payload = {
            { "owner_id", sess.userId },
            { "slug", slug },
            { "name", name },
            { "version", version },
            { "summary", summary },
            { "author_name", author },
            { "dll_file_name", dllName },
            { "dll_storage_path", dllObj },
            { "dll_sha256", shaHex },
            { "dll_size_bytes", static_cast<uint64_t>(dllBytes.size()) },
            { "readme_file_name", "README.md" },
            { "readme_storage_path", readmeObj },
            { "readme_content", std::string(reinterpret_cast<const char*>(readmeBytes.data()), readmeBytes.size()) },
            { "rules_file_name", "rules.txt" },
            { "rules_storage_path", rulesObj },
            { "rules_content", std::string(reinterpret_cast<const char*>(rulesBytes.data()), rulesBytes.size()) },
            { "is_published", true },
        };
        if (!boostUrl.empty()) payload["boost_source_url"] = boostUrl;
        if (!cppUrl.empty())   payload["cpp_source_url"]   = cppUrl;

        const std::string bodyStr = payload.dump();
        const std::vector<std::wstring> hdrs = {
            L"apikey: " + bcs::BcsBridge::Utf8ToWide(cfg.publishableKey),
            L"Authorization: Bearer " + bcs::BcsBridge::Utf8ToWide(sess.accessToken),
            L"Content-Type: application/json",
            L"Prefer: return=representation",
        };
        const HttpResponse r4 = WinHttpRequest("POST", cfg.url + "/rest/v1/boost_libraries",
                                               hdrs, bodyStr.data(), bodyStr.size());
        EnqueueUi([this, r4, name, version]() {
            m_busy.store(false);
            m_lastHttpStatus = r4.statusCode;
            if (!r4.transportOk || r4.statusCode >= 300) {
                m_statusMessage = FormatSupabaseError("Kutuphane DB kaydi", r4);
                m_statusIsError = true;
                return;
            }
            m_statusMessage = "Kutuphane yayinlandi: " + name + " v" + version;
            m_statusIsError = false;
            TriggerRefreshLibraries();
        });
    }).detach();
}

void SupabasePanel::StartDownloadLibrary(const CommunityLibraryItem& lib, const std::string& targetDir) {
    m_busy.store(true);
    const SupabaseConfig cfg = m_config;
    std::thread([this, cfg, lib, targetDir]() {
        auto downloadTo = [&](const std::string& storagePath, const std::string& fileName) -> std::string {
            const std::string url = cfg.url + "/storage/v1/object/public/" + cfg.librariesBucket + "/" + storagePath;
            const HttpResponse r = WinHttpRequest("GET", url, {});
            if (!r.transportOk || r.statusCode < 200 || r.statusCode >= 300) {
                return FormatSupabaseError(fileName.c_str(), r);
            }
            const std::filesystem::path outPath = std::filesystem::path(bcs::BcsBridge::Utf8ToWide(targetDir)) /
                                                  bcs::BcsBridge::Utf8ToWide(fileName);
            std::ofstream ofs(outPath, std::ios::binary | std::ios::trunc);
            if (!ofs) return "Dosya yazilamadi: " + fileName;
            ofs.write(r.body.data(), static_cast<std::streamsize>(r.body.size()));
            return {};
        };

        std::string err = downloadTo(lib.dllStoragePath, lib.dllFileName);
        if (err.empty()) err = downloadTo(lib.readmeStoragePath, "README.md");
        if (err.empty()) err = downloadTo(lib.rulesStoragePath, "rules.txt");

        EnqueueUi([this, err, lib, targetDir]() {
            m_busy.store(false);
            if (!err.empty()) {
                m_statusMessage = err;
                m_statusIsError = true;
            } else {
                m_statusMessage = lib.name + " indirildi -> " + targetDir;
                m_statusIsError = false;
            }
        });
    }).detach();
}

void SupabasePanel::StartPublishRelease() {
    if (!m_session.authenticated || !m_session.isAdmin) {
        m_statusMessage = "Yalnizca dogrulanmis admin hesaplari surum yayinlayabilir.";
        m_statusIsError = true;
        return;
    }
    const std::string filePath = Trim(m_relFilePathBuf);
    if (filePath.empty()) {
        m_statusMessage = "Yayinlanacak EXE/DLL/paket dosyasini sec.";
        m_statusIsError = true;
        return;
    }
    m_busy.store(true);
    const SupabaseConfig cfg = m_config;
    const AuthSession sess = m_session;
    const std::string version = Trim(m_relVersionBuf);
    const std::string title = Trim(m_relTitleBuf);
    const std::string notes = Trim(m_relNotesBuf);
    const bool mandatory = m_relMandatory;

    std::thread([this, cfg, sess, filePath, version, title, notes, mandatory]() {
        std::vector<uint8_t> bytes;
        std::string ioErr;
        if (!ReadFileBytes(filePath, bytes, ioErr)) {
            EnqueueUi([this, ioErr]() { m_busy.store(false); m_statusMessage = ioErr; m_statusIsError = true; });
            return;
        }
        std::array<uint8_t, 32> shaRaw{};
        ComputeSha256Raw(bytes.data(), bytes.size(), shaRaw);
        const std::string shaHex = BytesToHex(shaRaw);
        const std::string fileName = std::filesystem::path(bcs::BcsBridge::Utf8ToWide(filePath)).filename().string();
        const std::string storagePath = version + "/" + fileName;

        const std::vector<std::wstring> uploadHdrs = {
            L"apikey: " + bcs::BcsBridge::Utf8ToWide(cfg.publishableKey),
            L"Authorization: Bearer " + bcs::BcsBridge::Utf8ToWide(sess.accessToken),
            L"x-upsert: true",
            L"Content-Type: application/octet-stream",
        };
        const HttpResponse rUp = WinHttpRequest(
            "POST", cfg.url + "/storage/v1/object/" + cfg.bucket + "/" + storagePath,
            uploadHdrs, bytes.data(), bytes.size());
        if (!rUp.transportOk || rUp.statusCode >= 300) {
            EnqueueUi([this, rUp]() { m_busy.store(false); m_statusMessage = FormatSupabaseError("Release Storage yukleme", rUp); m_statusIsError = true; });
            return;
        }

        const json relBody = {
            { "version", version },
            { "channel", cfg.channel },
            { "title", title },
            { "release_notes", notes },
            { "min_updater_version", "3.0.0" },
            { "is_active", true },
            { "is_mandatory", mandatory },
            { "owner_id", sess.userId },
        };
        const std::string relStr = relBody.dump();
        const std::vector<std::wstring> dbHdrs = {
            L"apikey: " + bcs::BcsBridge::Utf8ToWide(cfg.publishableKey),
            L"Authorization: Bearer " + bcs::BcsBridge::Utf8ToWide(sess.accessToken),
            L"Content-Type: application/json",
            L"Prefer: return=representation",
        };
        const HttpResponse rRel = WinHttpRequest("POST", cfg.url + "/rest/v1/boost_ide_releases",
                                                 dbHdrs, relStr.data(), relStr.size());
        if (!rRel.transportOk || rRel.statusCode >= 300) {
            EnqueueUi([this, rRel]() { m_busy.store(false); m_statusMessage = FormatSupabaseError("Release DB kaydi", rRel); m_statusIsError = true; });
            return;
        }

        std::string releaseId;
        try {
            const json arr = json::parse(rRel.body);
            if (arr.is_array() && !arr.empty()) releaseId = arr[0].value("id", "");
        } catch (...) {}

        if (!releaseId.empty()) {
            const std::string ext = ToLower(std::filesystem::path(fileName).extension().string());
            const std::string kind = (ext == ".dll") ? "dll" : (ext == ".bib") ? "bib" : "exe";
            const json fileRow = json::array({ {
                { "release_id", releaseId },
                { "file_name", fileName },
                { "storage_path", storagePath },
                { "sha256", shaHex },
                { "size_bytes", static_cast<uint64_t>(bytes.size()) },
                { "file_kind", kind },
                { "is_critical", true },
            } });
            const std::string fileStr = fileRow.dump();
            WinHttpRequest("POST", cfg.url + "/rest/v1/boost_ide_files", dbHdrs, fileStr.data(), fileStr.size());
        }

        EnqueueUi([this, version]() {
            m_busy.store(false);
            m_statusMessage = "Admin surumu yayinlandi: v" + version;
            m_statusIsError = false;
        });
    }).detach();
}

void SupabasePanel::RenderUpdateModal() {
    if (m_showUpdateModal) {
        ImGui::OpenPopup("Guncellensinmi?");
        m_showUpdateModal = false;
    }
    if (ImGui::BeginPopupModal("Guncellensinmi?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextColored(theme::Palette::Accent, "Yeni Boost IDE surumu hazir: v%s", m_latestRelease.version.c_str());
        ImGui::Text("Mevcut surum: v%s  |  Kanal: %s", m_config.currentVersion.c_str(), m_latestRelease.channel.c_str());
        ImGui::Separator();
        ImGui::TextWrapped("%s", m_latestRelease.title.c_str());
        if (!m_latestRelease.releaseNotes.empty()) {
            ImGui::Spacing();
            ImGui::TextColored(theme::Palette::TextMuted, "%s", m_latestRelease.releaseNotes.c_str());
        }
        ImGui::Spacing();
        if (ImGui::Button("Guncelle (Indirme Sayfasi)", ImVec2(200, 0))) {
            const std::string url = m_config.url + "/storage/v1/object/public/" + m_config.bucket + "/";
            ::ShellExecuteW(nullptr, L"open", bcs::BcsBridge::Utf8ToWide(url).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Daha Sonra", ImVec2(120, 0))) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

void SupabasePanel::Render() {
    PollAsyncResults();

    ImGui::TextColored(m_statusIsError ? theme::Palette::Error : theme::Palette::Success,
                       "%s", m_statusMessage.c_str());
    if (m_lastHttpStatus > 0) {
        ImGui::SameLine();
        ImGui::TextColored(theme::Palette::TextMuted, "(HTTP %d)", m_lastHttpStatus);
    }
    ImGui::TextColored(theme::Palette::TextDisabled, "Proje: %s | Publishable Key: %s",
                       m_config.url.c_str(),
                       m_config.publishableKey.empty() ? "EKSIK" : "yuklu (service_role YOK)");
    ImGui::Separator();

    if (ImGui::BeginTabBar("##SupabaseTabs")) {
        // 1) Hesap & Giris
        if (ImGui::BeginTabItem("Hesap & Giris")) {
            if (m_session.authenticated) {
                ImGui::TextColored(theme::Palette::Success, "Oturum acik: %s", m_session.email.c_str());
                ImGui::TextColored(theme::Palette::TextMuted, "User ID: %s | Admin: %s",
                                   m_session.userId.c_str(), m_session.isAdmin ? "EVET" : "Hayir");
                if (ImGui::Button("Cikis Yap")) {
                    m_session = {};
                    m_statusMessage = "Oturum kapatildi.";
                    m_statusIsError = false;
                }
            } else {
                ImGui::SetNextItemWidth(300.0f);
                ImGui::InputText("E-posta", m_emailBuf, sizeof(m_emailBuf));
                ImGui::SetNextItemWidth(300.0f);
                ImGui::InputText("Sifre", m_passwordBuf, sizeof(m_passwordBuf), ImGuiInputTextFlags_Password);
                ImGui::BeginDisabled(m_busy.load());
                if (ImGui::Button("Giris Yap")) StartEmailAuth(false);
                ImGui::SameLine();
                if (ImGui::Button("Kayit Ol")) StartEmailAuth(true);
                ImGui::SameLine();
                ImGui::PushStyleColor(ImGuiCol_Button, theme::Palette::Accent);
                if (ImGui::Button("Google ile Giris (PKCE)")) StartGooglePkceAuth();
                ImGui::PopStyleColor();
                ImGui::EndDisabled();
            }
            ImGui::Spacing();
            if (ImGui::Button("Guncelleme Kontrol Et")) {
                TriggerUpdateCheck();
            }
            ImGui::EndTabItem();
        }

        // 2) Topluluk Kutuphaneleri
        if (ImGui::BeginTabItem("Topluluk Kutuphaneleri")) {
            ImGui::BeginDisabled(m_busy.load());
            if (ImGui::Button("Listeyi Yenile")) TriggerRefreshLibraries();
            ImGui::EndDisabled();
            ImGui::Separator();

            if (ImGui::BeginTable("##LibTable", 5, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY, ImVec2(0, 180))) {
                ImGui::TableSetupColumn("Ad");
                ImGui::TableSetupColumn("Surum");
                ImGui::TableSetupColumn("Yazar");
                ImGui::TableSetupColumn("DLL");
                ImGui::TableSetupColumn("Islem");
                ImGui::TableHeadersRow();
                for (const auto& lib : m_libraries) {
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0); ImGui::TextUnformatted(lib.name.c_str());
                    ImGui::TableSetColumnIndex(1); ImGui::TextUnformatted(lib.version.c_str());
                    ImGui::TableSetColumnIndex(2); ImGui::TextUnformatted(lib.authorName.c_str());
                    ImGui::TableSetColumnIndex(3); ImGui::Text("%s (%llu B)", lib.dllFileName.c_str(), static_cast<unsigned long long>(lib.dllSizeBytes));
                    ImGui::TableSetColumnIndex(4);
                    ImGui::PushID(lib.id.c_str());
                    if (ImGui::SmallButton("Indir...")) {
                        nfdu8char_t* folder = nullptr;
                        if (NFD_PickFolderU8(&folder, nullptr) == NFD_OKAY && folder != nullptr) {
                            StartDownloadLibrary(lib, folder);
                            NFD_FreePathU8(folder);
                        }
                    }
                    ImGui::PopID();
                }
                ImGui::EndTable();
            }

            ImGui::Spacing();
            ImGui::TextColored(theme::Palette::TextBright, "Yeni Kutuphane Yukle (.dll + README.md + rules.txt + kaynak URL zorunlu)");
            ImGui::InputText("Ad##Lib", m_libNameBuf, sizeof(m_libNameBuf));
            ImGui::InputText("Slug##Lib", m_libSlugBuf, sizeof(m_libSlugBuf));
            ImGui::InputText("Surum##Lib", m_libVersionBuf, sizeof(m_libVersionBuf));
            ImGui::InputText("Ozet##Lib", m_libSummaryBuf, sizeof(m_libSummaryBuf));
            ImGui::InputText("Yazar##Lib", m_libAuthorBuf, sizeof(m_libAuthorBuf));
            ImGui::InputText("DLL Yolu", m_libDllPathBuf, sizeof(m_libDllPathBuf));
            ImGui::SameLine();
            if (ImGui::SmallButton("Sec##Dll")) {
                nfdu8filteritem_t f[1] = { { "DLL", "dll" } };
                nfdu8char_t* p = nullptr;
                if (NFD_OpenDialogU8(&p, f, 1, nullptr) == NFD_OKAY && p) {
                    std::snprintf(m_libDllPathBuf, sizeof(m_libDllPathBuf), "%s", p);
                    NFD_FreePathU8(p);
                }
            }
            ImGui::InputText("README.md Yolu", m_libReadmePathBuf, sizeof(m_libReadmePathBuf));
            ImGui::SameLine();
            if (ImGui::SmallButton("Sec##Readme")) {
                nfdu8filteritem_t f[1] = { { "Markdown", "md" } };
                nfdu8char_t* p = nullptr;
                if (NFD_OpenDialogU8(&p, f, 1, nullptr) == NFD_OKAY && p) {
                    std::snprintf(m_libReadmePathBuf, sizeof(m_libReadmePathBuf), "%s", p);
                    NFD_FreePathU8(p);
                }
            }
            ImGui::InputText("rules.txt Yolu", m_libRulesPathBuf, sizeof(m_libRulesPathBuf));
            ImGui::SameLine();
            if (ImGui::SmallButton("Sec##Rules")) {
                nfdu8filteritem_t f[1] = { { "Text", "txt" } };
                nfdu8char_t* p = nullptr;
                if (NFD_OpenDialogU8(&p, f, 1, nullptr) == NFD_OKAY && p) {
                    std::snprintf(m_libRulesPathBuf, sizeof(m_libRulesPathBuf), "%s", p);
                    NFD_FreePathU8(p);
                }
            }
            ImGui::InputText("Boost Kaynak URL", m_libBoostUrlBuf, sizeof(m_libBoostUrlBuf));
            ImGui::InputText("C++ Kaynak URL", m_libCppUrlBuf, sizeof(m_libCppUrlBuf));
            ImGui::BeginDisabled(m_busy.load());
            if (ImGui::Button("Dogrula ve Kutuphaneyi Yayinla")) StartUploadLibrary();
            ImGui::EndDisabled();
            ImGui::EndTabItem();
        }

        // 3) Admin Release Publisher
        if (ImGui::BeginTabItem("Admin Yayin")) {
            if (!m_session.isAdmin) {
                ImGui::TextColored(theme::Palette::Warning,
                                   "Bu bolum yalnizca dogrulanmis bro635756@gmail.com / wenitorsoftware@gmail.com hesaplari icindir.");
            } else {
                ImGui::InputText("Surum##Rel", m_relVersionBuf, sizeof(m_relVersionBuf));
                ImGui::InputText("Baslik##Rel", m_relTitleBuf, sizeof(m_relTitleBuf));
                ImGui::InputTextMultiline("Notlar##Rel", m_relNotesBuf, sizeof(m_relNotesBuf), ImVec2(-1, 68));
                ImGui::InputText("Paket Dosyasi", m_relFilePathBuf, sizeof(m_relFilePathBuf));
                ImGui::SameLine();
                if (ImGui::SmallButton("Sec##RelFile")) {
                    nfdu8filteritem_t f[1] = { { "Binaries", "exe,dll,bib,zip" } };
                    nfdu8char_t* p = nullptr;
                    if (NFD_OpenDialogU8(&p, f, 1, nullptr) == NFD_OKAY && p) {
                        std::snprintf(m_relFilePathBuf, sizeof(m_relFilePathBuf), "%s", p);
                        NFD_FreePathU8(p);
                    }
                }
                ImGui::Checkbox("Zorunlu Guncelleme", &m_relMandatory);
                ImGui::BeginDisabled(m_busy.load());
                if (ImGui::Button("Supabase'e Yayinla")) StartPublishRelease();
                ImGui::EndDisabled();
            }
            ImGui::EndTabItem();
        }

        ImGui::EndTabBar();
    }
}

} // namespace boost_ide::supabase
