//! # updater_bridge.rs — `boost_updater` ve Supabase Arka Plan Köprüsü
//!
//! @file    updater_bridge.rs
//! @module  Infrastructure.UpdaterBridge
//! @purpose `boost_updater` crate'indeki gerçek `SupabaseUpdaterClient` API'sini
//!          (`check_latest_release`, `sign_in_password`, `publish_release_with_files`,
//!          `fetch_release_files`, `download_and_verify_file`, `apply_staged_updates`)
//!          arka plan iş parçacıklarında (`std::thread::spawn`) çalıştırır ve
//!          sonuçları `mpsc::Sender<WorkerEvent>` üzerinden GPUI görünümüne iletir.

use std::path::PathBuf;
use std::sync::mpsc::Sender;
use std::thread;

use boost_updater::{
    AuthSession, CommunityLibrary, LibrarySubmissionInput, SignUpOutcome, SupabaseConfig,
    SupabaseUpdaterClient, apply_staged_updates, cleanup_old_backups, is_newer,
};

use crate::commands::{LogEntry, LogLevel, WorkerEvent};

/// Uzaktan sürüm kontrolünü `boost_updater::SupabaseUpdaterClient` ile arka planda başlatır.
///
/// Neden ayrı thread? Ağ gecikmesi veya zaman aşımı sırasında GPUI render
/// döngüsü hiçbir koşulda durmaz; pencere etkileşimli kalır.
pub fn spawn_update_check(cfg: SupabaseConfig, tx: Sender<WorkerEvent>) {
    thread::spawn(move || {
        let _ = tx.send(WorkerEvent::Log(LogEntry::new(
            LogLevel::Info,
            format!(
                "[Updater] Supabase kontrol ediliyor: {} (kanal: {}, aktif: v{})",
                cfg.supabase_url, cfg.channel, cfg.current_version
            ),
        )));

        let client = match SupabaseUpdaterClient::new(cfg.clone()) {
            Ok(c) => c,
            Err(err) => {
                let _ = tx.send(WorkerEvent::Log(LogEntry::new(
                    LogLevel::Error,
                    format!("[Updater] Yapılandırma hatası: {}", err),
                )));
                let _ = tx.send(WorkerEvent::UpdateCheckFinished {
                    has_update: false,
                    release_id: None,
                    latest_version: cfg.current_version,
                    release_notes: err,
                    summary: "Yapılandırma hatası".to_string(),
                });
                return;
            }
        };

        match client.check_latest_release(&cfg.channel) {
            Ok(Some(release)) => {
                let has_update = is_newer(&release.version, &cfg.current_version);
                let notes = if release.release_notes.trim().is_empty() {
                    format!("{} (kanal: {})", release.title, release.channel)
                } else {
                    release.release_notes.clone()
                };
                let summary = if has_update {
                    format!("Yeni sürüm bulundu: v{} (mevcut: v{})", release.version, cfg.current_version)
                } else {
                    format!("Güncel: v{} (sunucu: v{})", cfg.current_version, release.version)
                };
                let _ = tx.send(WorkerEvent::Log(LogEntry::new(
                    if has_update { LogLevel::Warning } else { LogLevel::Success },
                    format!("[Updater] {}", summary),
                )));
                let _ = tx.send(WorkerEvent::UpdateCheckFinished {
                    has_update,
                    release_id: Some(release.id),
                    latest_version: release.version,
                    release_notes: notes,
                    summary,
                });
            }
            Ok(None) => {
                let msg = format!("'{}' kanalında henüz yayınlanmış aktif sürüm yok.", cfg.channel);
                let _ = tx.send(WorkerEvent::Log(LogEntry::new(
                    LogLevel::Info,
                    format!("[Updater] {}", msg),
                )));
                let _ = tx.send(WorkerEvent::UpdateCheckFinished {
                    has_update: false,
                    release_id: None,
                    latest_version: cfg.current_version,
                    release_notes: msg,
                    summary: "Yayınlanmış sürüm bulunmadı".to_string(),
                });
            }
            Err(err) => {
                let _ = tx.send(WorkerEvent::Log(LogEntry::new(
                    LogLevel::Warning,
                    format!("[Updater] Kontrol tamamlanamadı: {}", err),
                )));
                let _ = tx.send(WorkerEvent::UpdateCheckFinished {
                    has_update: false,
                    release_id: None,
                    latest_version: cfg.current_version,
                    release_notes: err,
                    summary: "Sunucuya erişilemedi (çevrimdışı)".to_string(),
                });
            }
        }
    });
}

/// Onaylanan sürümün tüm dosyalarını SHA-256 doğrulamalı indirir ve Windows
/// kilitli `.exe`/`.dll` kurallarına uygun olarak `.old` yedekli biçimde kurar.
pub fn spawn_apply_update(cfg: SupabaseConfig, release_id: String, version: String, tx: Sender<WorkerEvent>) {
    thread::spawn(move || {
        let client = match SupabaseUpdaterClient::new(cfg) {
            Ok(c) => c,
            Err(err) => {
                let _ = tx.send(WorkerEvent::UpdateInstallFinished {
                    ok: false,
                    message: format!("Güncelleme istemcisi başlatılamadı: {}", err),
                });
                return;
            }
        };

        let files = match client.fetch_release_files(&release_id) {
            Ok(list) => list,
            Err(err) => {
                let _ = tx.send(WorkerEvent::Log(LogEntry::new(
                    LogLevel::Error,
                    format!("[Updater] Sürüm dosyaları alınamadı: {}", err),
                )));
                let _ = tx.send(WorkerEvent::UpdateInstallFinished { ok: false, message: err });
                return;
            }
        };

        if files.is_empty() {
            let msg = "Bu sürümde indirilecek dosya kaydı bulunamadı.".to_string();
            let _ = tx.send(WorkerEvent::UpdateInstallFinished { ok: false, message: msg });
            return;
        }

        let staging_dir = std::env::temp_dir().join(format!("boost_ide_update_{}", version));
        let target_dir = std::env::current_exe()
            .ok()
            .and_then(|p| p.parent().map(|d| d.to_path_buf()))
            .unwrap_or_else(|| PathBuf::from(r"C:\Boost\boost_ide_3\target\release"));

        let mut staged_pairs = Vec::with_capacity(files.len());
        for rf in &files {
            let _ = tx.send(WorkerEvent::Log(LogEntry::new(
                LogLevel::Info,
                format!("[Updater] İndiriliyor ve SHA-256 doğrulanıyor: {}", rf.file_name),
            )));
            match client.download_and_verify_file(rf, &staging_dir) {
                Ok(local_path) => {
                    staged_pairs.push((local_path, target_dir.join(&rf.file_name)));
                }
                Err(err) => {
                    let _ = tx.send(WorkerEvent::Log(LogEntry::new(
                        LogLevel::Error,
                        format!("[Updater] İndirme/doğrulama hatası ({}): {}", rf.file_name, err),
                    )));
                    let _ = tx.send(WorkerEvent::UpdateInstallFinished { ok: false, message: err });
                    return;
                }
            }
        }

        match apply_staged_updates(&staged_pairs) {
            Ok(count) => {
                let _ = cleanup_old_backups(&target_dir);
                let msg = format!(
                    "v{} güncellendi ({} dosya kuruldu). Yeniden başlatma önerilir.",
                    version, count
                );
                let _ = tx.send(WorkerEvent::Log(LogEntry::new(
                    LogLevel::Success,
                    format!("[Updater] {}", msg),
                )));
                let _ = tx.send(WorkerEvent::UpdateInstallFinished { ok: true, message: msg });
            }
            Err(err) => {
                let _ = tx.send(WorkerEvent::Log(LogEntry::new(
                    LogLevel::Error,
                    format!("[Updater] Dosya değişim hatası (geri alındı): {}", err),
                )));
                let _ = tx.send(WorkerEvent::UpdateInstallFinished { ok: false, message: err });
            }
        }
    });
}

/// Supabase Auth üzerinden e-posta ve parola ile arka planda giriş yapar,
/// profili sunucuda günceller ve admin yetkisini `is_boost_admin` RPC'si ile doğrular.
pub fn spawn_supabase_login(
    cfg: SupabaseConfig,
    email: String,
    password: String,
    tx: Sender<WorkerEvent>,
) {
    thread::spawn(move || {
        let email_trimmed = email.trim().to_string();
        if email_trimmed.is_empty() || password.is_empty() {
            let _ = tx.send(WorkerEvent::LoginFinished {
                ok: false,
                email: email_trimmed,
                session: None,
                is_admin: false,
                role_label: "Misafir".to_string(),
                message: "E-posta ve parola alanları boş bırakılamaz.".to_string(),
            });
            return;
        }

        let _ = tx.send(WorkerEvent::Log(LogEntry::new(
            LogLevel::Info,
            format!("[Supabase Auth] Oturum açılıyor: {}", email_trimmed),
        )));

        let client = match SupabaseUpdaterClient::new(cfg) {
            Ok(c) => c,
            Err(err) => {
                let _ = tx.send(WorkerEvent::LoginFinished {
                    ok: false,
                    email: email_trimmed,
                    session: None,
                    is_admin: false,
                    role_label: "Misafir".to_string(),
                    message: format!("İstemci hatası: {}", err),
                });
                return;
            }
        };

        match client.sign_in_password(&email_trimmed, &password) {
            Ok(session) => {
                // Girişte mevcut özel display_name değerini ezme.
                let profile_res = client.sync_profile_on_login(&session);
                // Güvenlik: RPC başarısız olursa istemci asla kendi kendine admin rozeti vermez.
                let server_is_admin = match client.check_current_user_is_admin(&session) {
                    Ok(flag) => flag,
                    Err(rpc_err) => {
                        let _ = tx.send(WorkerEvent::Log(LogEntry::new(
                            LogLevel::Warning,
                            format!(
                                "[Supabase Auth] Sunucu admin yetki RPC doğrulaması başarısız (admin yetkisi kapalı): {}",
                                rpc_err
                            ),
                        )));
                        false
                    }
                };
                let role_label = if server_is_admin {
                    "Admin".to_string()
                } else {
                    profile_res
                        .as_ref()
                        .map(|p| if p.role == "admin" { "Admin" } else { "Geliştirici" })
                        .unwrap_or("Geliştirici")
                        .to_string()
                };
                let msg = format!(
                    "Oturum açıldı: {} [{}]{}",
                    email_trimmed,
                    role_label,
                    if profile_res.is_ok() {
                        " — sunucu profili senkronize edildi."
                    } else {
                        "."
                    }
                );
                let _ = tx.send(WorkerEvent::Log(LogEntry::new(
                    LogLevel::Success,
                    format!("[Supabase Auth] {}", msg),
                )));
                let _ = tx.send(WorkerEvent::LoginFinished {
                    ok: true,
                    email: email_trimmed,
                    session: Some(session),
                    is_admin: server_is_admin,
                    role_label,
                    message: msg,
                });
            }
            Err(err) => {
                let _ = tx.send(WorkerEvent::Log(LogEntry::new(
                    LogLevel::Error,
                    format!("[Supabase Auth] {}", err),
                )));
                let _ = tx.send(WorkerEvent::LoginFinished {
                    ok: false,
                    email: email_trimmed,
                    session: None,
                    is_admin: false,
                    role_label: "Misafir".to_string(),
                    message: err,
                });
            }
        }
    });
}

/// Varsayılan tarayıcı üzerinden Google OAuth 2.0 PKCE (`S256`) girişini başlatır,
/// profil kaydını senkronize eder ve `private.is_boost_admin` RPC sonucunu döndürür.
pub fn spawn_supabase_google_login(cfg: SupabaseConfig, tx: Sender<WorkerEvent>) {
    thread::spawn(move || {
        let _ = tx.send(WorkerEvent::Log(LogEntry::new(
            LogLevel::Info,
            "[Google Auth] Tarayıcıda Google girişi açılıyor (PKCE + 127.0.0.1 callback)...".to_string(),
        )));

        let client = match SupabaseUpdaterClient::new(cfg) {
            Ok(c) => c,
            Err(err) => {
                let _ = tx.send(WorkerEvent::LoginFinished {
                    ok: false,
                    email: String::new(),
                    session: None,
                    is_admin: false,
                    role_label: "Misafir".to_string(),
                    message: format!("İstemci hatası: {}", err),
                });
                return;
            }
        };

        match client.sign_in_google_oauth_pkce() {
            Ok(session) => {
                let email = session.email.clone().unwrap_or_default();
                let profile_res = client.sync_profile_on_login(&session);
                let server_is_admin = match client.check_current_user_is_admin(&session) {
                    Ok(flag) => flag,
                    Err(rpc_err) => {
                        let _ = tx.send(WorkerEvent::Log(LogEntry::new(
                            LogLevel::Warning,
                            format!("[Google Auth] Admin RPC doğrulaması başarısız (admin kapalı): {}", rpc_err),
                        )));
                        false
                    }
                };
                let role_label = if server_is_admin { "Admin" } else { "Geliştirici" }.to_string();
                let msg = format!(
                    "Google ile oturum açıldı: {} [{}]{}",
                    email,
                    role_label,
                    if profile_res.is_ok() { " — profil senkronize edildi." } else { "." }
                );
                let _ = tx.send(WorkerEvent::Log(LogEntry::new(
                    LogLevel::Success,
                    format!("[Google Auth] {}", msg),
                )));
                let _ = tx.send(WorkerEvent::LoginFinished {
                    ok: true,
                    email,
                    session: Some(session),
                    is_admin: server_is_admin,
                    role_label,
                    message: msg,
                });
            }
            Err(err) => {
                let _ = tx.send(WorkerEvent::Log(LogEntry::new(
                    LogLevel::Error,
                    format!("[Google Auth] {}", err),
                )));
                let _ = tx.send(WorkerEvent::LoginFinished {
                    ok: false,
                    email: String::new(),
                    session: None,
                    is_admin: false,
                    role_label: "Misafir".to_string(),
                    message: err,
                });
            }
        }
    });
}

/// Supabase Auth üzerinden yeni hesap oluşturur ve `public.boost_profiles` kaydını tamamlar.
pub fn spawn_supabase_signup(
    cfg: SupabaseConfig,
    email: String,
    password: String,
    display_name: String,
    tx: Sender<WorkerEvent>,
) {
    thread::spawn(move || {
        let email_trimmed = email.trim().to_string();
        if email_trimmed.is_empty() || password.is_empty() {
            let _ = tx.send(WorkerEvent::SignUpFinished {
                ok: false,
                email: email_trimmed,
                session: None,
                is_admin: false,
                role_label: "Misafir".to_string(),
                message: "Kayıt için e-posta ve parola alanları zorunludur.".to_string(),
            });
            return;
        }

        let _ = tx.send(WorkerEvent::Log(LogEntry::new(
            LogLevel::Info,
            format!("[Sunucu Kayıt] Hesap oluşturuluyor: {}", email_trimmed),
        )));

        let client = match SupabaseUpdaterClient::new(cfg) {
            Ok(c) => c,
            Err(err) => {
                let _ = tx.send(WorkerEvent::SignUpFinished {
                    ok: false,
                    email: email_trimmed,
                    session: None,
                    is_admin: false,
                    role_label: "Misafir".to_string(),
                    message: format!("İstemci hatası: {}", err),
                });
                return;
            }
        };

        match client.sign_up_with_outcome(&email_trimmed, &password) {
            Ok(SignUpOutcome::Authenticated(session)) => {
                let _ = client.register_or_update_profile(&session, &display_name);
                let is_admin = client.check_current_user_is_admin(&session).unwrap_or(false);
                let role_label = if is_admin { "Admin" } else { "Geliştirici" }.to_string();
                let msg = format!(
                    "Sunucuya kaydolundu ve oturum açıldı: {} [{}]",
                    email_trimmed, role_label
                );
                let _ = tx.send(WorkerEvent::Log(LogEntry::new(
                    LogLevel::Success,
                    format!("[Sunucu Kayıt] {}", msg),
                )));
                let _ = tx.send(WorkerEvent::SignUpFinished {
                    ok: true,
                    email: email_trimmed,
                    session: Some(session),
                    is_admin,
                    role_label,
                    message: msg,
                });
            }
            Ok(SignUpOutcome::ConfirmationPending { email, .. }) => {
                let msg = format!(
                    "Kayıt oluşturuldu ({}). E-posta kutundaki onay bağlantısına tıkla, ardından Giriş Yap.",
                    email
                );
                let _ = tx.send(WorkerEvent::Log(LogEntry::new(
                    LogLevel::Success,
                    format!("[Sunucu Kayıt] {}", msg),
                )));
                let _ = tx.send(WorkerEvent::SignUpFinished {
                    ok: true,
                    email,
                    session: None,
                    is_admin: false,
                    role_label: "Onay Bekliyor".to_string(),
                    message: msg,
                });
            }
            Err(err) => {
                let _ = tx.send(WorkerEvent::Log(LogEntry::new(
                    LogLevel::Error,
                    format!("[Sunucu Kayıt] {}", err),
                )));
                let _ = tx.send(WorkerEvent::SignUpFinished {
                    ok: false,
                    email: email_trimmed,
                    session: None,
                    is_admin: false,
                    role_label: "Misafir".to_string(),
                    message: err,
                });
            }
        }
    });
}

/// EXE ve güvenlik DLL dosyalarını `boost_updater::SupabaseUpdaterClient::publish_release_with_options`
/// üzerinden Supabase Storage ve veritabanına arka plan thread'inde yayınlar (yalnızca adminler).
pub fn spawn_publish_release(
    cfg: SupabaseConfig,
    session: AuthSession,
    version: String,
    release_notes: String,
    is_mandatory: bool,
    files: Vec<PathBuf>,
    tx: Sender<WorkerEvent>,
) {
    thread::spawn(move || {
        let existing: Vec<PathBuf> = files.into_iter().filter(|p| p.is_file()).collect();
        let _ = tx.send(WorkerEvent::Log(LogEntry::new(
            LogLevel::Info,
            format!(
                "[Yayınla] v{} için {} dosya Supabase Storage ({}) hedefine yükleniyor...",
                version,
                existing.len(),
                cfg.bucket
            ),
        )));

        if existing.is_empty() {
            let msg = "Yüklenecek derlenmiş EXE veya DLL dosyası bulunamadı.".to_string();
            let _ = tx.send(WorkerEvent::Log(LogEntry::new(
                LogLevel::Error,
                format!("[Yayınla] {}", msg),
            )));
            let _ = tx.send(WorkerEvent::PublishFinished { ok: false, message: msg });
            return;
        }

        let client = match SupabaseUpdaterClient::new(cfg) {
            Ok(c) => c,
            Err(err) => {
                let _ = tx.send(WorkerEvent::PublishFinished {
                    ok: false,
                    message: format!("İstemci hatası: {}", err),
                });
                return;
            }
        };

        let title = format!("Boost IDE {} (Tam Güncelleme)", version);
        match client.publish_release_with_options(
            &session,
            &version,
            &title,
            &release_notes,
            is_mandatory,
            &existing,
        ) {
            Ok(created) => {
                let msg = format!(
                    "v{} başarıyla yayınlandı ({} dosya, ID: {}).",
                    created.version,
                    existing.len(),
                    created.id
                );
                let _ = tx.send(WorkerEvent::Log(LogEntry::new(
                    LogLevel::Success,
                    format!("[Yayınla] {}", msg),
                )));
                let _ = tx.send(WorkerEvent::PublishFinished { ok: true, message: msg });
            }
            Err(err) => {
                let msg = format!("Yayınlama hatası: {}", err);
                let _ = tx.send(WorkerEvent::Log(LogEntry::new(
                    LogLevel::Error,
                    format!("[Yayınla] {}", msg),
                )));
                let _ = tx.send(WorkerEvent::PublishFinished { ok: false, message: msg });
            }
        }
    });
}

/// Topluluk kütüphanelerini Supabase `public.boost_libraries` tablosundan arka planda yükler.
pub fn spawn_list_libraries(cfg: SupabaseConfig, tx: Sender<WorkerEvent>) {
    thread::spawn(move || {
        let client = match SupabaseUpdaterClient::new(cfg) {
            Ok(c) => c,
            Err(err) => {
                let _ = tx.send(WorkerEvent::LibrariesLoaded {
                    ok: false,
                    libraries: Vec::new(),
                    message: format!("İstemci hatası: {}", err),
                });
                return;
            }
        };
        match client.list_libraries() {
            Ok(list) => {
                let msg = format!("{} topluluk kütüphanesi listelendi.", list.len());
                let _ = tx.send(WorkerEvent::Log(LogEntry::new(
                    LogLevel::Info,
                    format!("[Kütüphaneler] {}", msg),
                )));
                let _ = tx.send(WorkerEvent::LibrariesLoaded {
                    ok: true,
                    libraries: list,
                    message: msg,
                });
            }
            Err(err) => {
                let _ = tx.send(WorkerEvent::Log(LogEntry::new(
                    LogLevel::Warning,
                    format!("[Kütüphaneler] Liste alınamadı: {}", err),
                )));
                let _ = tx.send(WorkerEvent::LibrariesLoaded {
                    ok: false,
                    libraries: Vec::new(),
                    message: err,
                });
            }
        }
    });
}

/// Kullanıcı tarafından hazırlanan topluluk kütüphanesini (.dll + README.md + rules.txt + kaynak URL) yükler.
pub fn spawn_publish_library(
    cfg: SupabaseConfig,
    session: AuthSession,
    input: LibrarySubmissionInput,
    tx: Sender<WorkerEvent>,
) {
    thread::spawn(move || {
        let _ = tx.send(WorkerEvent::Log(LogEntry::new(
            LogLevel::Info,
            format!("[Kütüphane Yükle] '{}' doğrulanıyor ve sunucuya gönderiliyor...", input.name),
        )));
        let client = match SupabaseUpdaterClient::new(cfg) {
            Ok(c) => c,
            Err(err) => {
                let _ = tx.send(WorkerEvent::LibraryPublished {
                    ok: false,
                    library: None,
                    message: format!("İstemci hatası: {}", err),
                });
                return;
            }
        };
        match client.publish_library(&session, &input) {
            Ok(lib) => {
                let msg = format!(
                    "Kütüphane yayınlandı: {} v{} (DLL: {}, SHA-256 doğrulandı).",
                    lib.name, lib.version, lib.dll_file_name
                );
                let _ = tx.send(WorkerEvent::Log(LogEntry::new(
                    LogLevel::Success,
                    format!("[Kütüphane Yükle] {}", msg),
                )));
                let _ = tx.send(WorkerEvent::LibraryPublished {
                    ok: true,
                    library: Some(lib),
                    message: msg,
                });
            }
            Err(err) => {
                let _ = tx.send(WorkerEvent::Log(LogEntry::new(
                    LogLevel::Error,
                    format!("[Kütüphane Yükle] {}", err),
                )));
                let _ = tx.send(WorkerEvent::LibraryPublished {
                    ok: false,
                    library: None,
                    message: err,
                });
            }
        }
    });
}

/// Seçilen topluluk kütüphanesini proje `libraries/<slug>/` klasörüne indirir ve SHA-256 doğrular.
pub fn spawn_download_library(
    cfg: SupabaseConfig,
    lib: CommunityLibrary,
    dest_root: PathBuf,
    session: Option<AuthSession>,
    tx: Sender<WorkerEvent>,
) {
    thread::spawn(move || {
        let name = lib.name.clone();
        let _ = tx.send(WorkerEvent::Log(LogEntry::new(
            LogLevel::Info,
            format!("[Kütüphane İndir] '{}' indiriliyor...", name),
        )));
        let client = match SupabaseUpdaterClient::new(cfg) {
            Ok(c) => c,
            Err(err) => {
                let _ = tx.send(WorkerEvent::LibraryDownloaded {
                    ok: false,
                    name,
                    dest_dir: None,
                    message: format!("İstemci hatası: {}", err),
                });
                return;
            }
        };
        match client.download_library(&lib, &dest_root, session.as_ref()) {
            Ok(dir) => {
                let msg = format!("'{}' kuruldu: {}", name, dir.display());
                let _ = tx.send(WorkerEvent::Log(LogEntry::new(
                    LogLevel::Success,
                    format!("[Kütüphane İndir] {}", msg),
                )));
                let _ = tx.send(WorkerEvent::LibraryDownloaded {
                    ok: true,
                    name,
                    dest_dir: Some(dir),
                    message: msg,
                });
            }
            Err(err) => {
                let _ = tx.send(WorkerEvent::Log(LogEntry::new(
                    LogLevel::Error,
                    format!("[Kütüphane İndir] {}", err),
                )));
                let _ = tx.send(WorkerEvent::LibraryDownloaded {
                    ok: false,
                    name,
                    dest_dir: None,
                    message: err,
                });
            }
        }
    });
}
