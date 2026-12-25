/**
 * @file    supabase_panel.h
 * @module  BoostIDE.Net.Supabase
 * @purpose Gercek WinHTTP Supabase istemcisi: Email/Google PKCE giris, guncelleme kontrolu, Admin yayin ve Topluluk Kutuphaneleri.
 */
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace boost_ide::supabase {

struct SupabaseConfig {
    std::string url = "https://pgfojjiqwneyyxkhchvm.supabase.co";
    std::string publishableKey;
    std::string bucket = "boost-updates";
    std::string librariesBucket = "boost-libraries";
    std::string channel = "stable";
    std::string currentVersion = "4.0.0";
};

struct AuthSession {
    bool        authenticated = false;
    std::string accessToken;
    std::string refreshToken;
    std::string userId;
    std::string email;
    bool        isAdmin = false;
};

struct ReleaseInfo {
    std::string id;
    std::string version;
    std::string channel;
    std::string title;
    std::string releaseNotes;
    bool        isMandatory = false;
};

struct CommunityLibraryItem {
    std::string id;
    std::string slug;
    std::string name;
    std::string version;
    std::string summary;
    std::string authorName;
    std::string dllFileName;
    std::string dllStoragePath;
    std::string dllSha256;
    uint64_t    dllSizeBytes = 0;
    std::string readmeStoragePath;
    std::string rulesStoragePath;
    std::string boostSourceUrl;
    std::string cppSourceUrl;
    uint64_t    downloadsCount = 0;
};

/// @brief Tum ag isteklerini arka plan thread'inde yuruten thread-safe Supabase paneli.
class SupabasePanel {
public:
    SupabasePanel() = default;
    ~SupabasePanel();

    SupabasePanel(const SupabasePanel&) = delete;
    SupabasePanel& operator=(const SupabasePanel&) = delete;

    /// @brief `config/supabase_config.json` dosyasini okur (yalnizca publishable key, service_role YOK).
    void Initialize(bool autoCheckUpdates);

    /// @brief Arka plan iscilerinden gelen sonuclari UI thread'inde guvenle isler.
    void PollAsyncResults();

    /// @brief Supabase hesap, admin yayin ve topluluk kutuphaneleri panelini cizer.
    void Render();

    /// @brief Acilis "Guncellensinmi?" modalini cizer (yeni surum bulunduysa).
    void RenderUpdateModal();

    const AuthSession& GetSession() const noexcept { return m_session; }
    const std::string& GetLastStatus() const noexcept { return m_statusMessage; }
    bool IsBusy() const noexcept { return m_busy.load(); }

    void TriggerUpdateCheck();
    void TriggerRefreshLibraries();

private:
    struct PendingTaskResult {
        std::function<void()> apply;
    };

    void EnqueueUi(std::function<void()> fn);
    void StartEmailAuth(bool isSignUp);
    void StartGooglePkceAuth();
    void StartPublishRelease();
    void StartUploadLibrary();
    void StartDownloadLibrary(const CommunityLibraryItem& lib, const std::string& targetDir);

    bool ValidateLibraryForm(std::string& outError) const;
    static bool IsAdminEmail(const std::string& email) noexcept;

    SupabaseConfig m_config;
    AuthSession    m_session;
    ReleaseInfo    m_latestRelease;
    bool           m_hasUpdate = false;
    bool           m_showUpdateModal = false;

    std::vector<CommunityLibraryItem> m_libraries;
    std::atomic<bool>                 m_busy{ false };
    std::atomic<bool>                 m_shuttingDown{ false };
    std::mutex                        m_queueMutex;
    std::vector<PendingTaskResult>    m_uiQueue;

    std::string m_statusMessage = "Supabase hazir (oturum acilmadi).";
    int         m_lastHttpStatus = 0;
    bool        m_statusIsError = false;

    // Form giris tamponlari.
    char m_emailBuf[128]{};
    char m_passwordBuf[128]{};

    // Admin release yayin formu.
    char m_relVersionBuf[32] = "4.0.1";
    char m_relTitleBuf[128]  = "Boost IDE 4.0.1";
    char m_relNotesBuf[512]  = "Performans ve kararlılık iyileştirmeleri.";
    char m_relFilePathBuf[512]{};
    bool m_relMandatory = false;

    // Topluluk kutuphanesi yukleme formu.
    char m_libNameBuf[128]{};
    char m_libSlugBuf[128]{};
    char m_libVersionBuf[32] = "1.0.0";
    char m_libSummaryBuf[256]{};
    char m_libAuthorBuf[128]{};
    char m_libDllPathBuf[512]{};
    char m_libReadmePathBuf[512]{};
    char m_libRulesPathBuf[512]{};
    char m_libBoostUrlBuf[256]{};
    char m_libCppUrlBuf[256]{};
};

} // namespace boost_ide::supabase
