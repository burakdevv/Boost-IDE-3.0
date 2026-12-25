//! @file    client.rs
//! @module  boost_updater::client
//! @purpose Supabase Auth, PostgREST ve Storage uçları üzerinden kimlik doğrulama,
//!          sürüm denetimi, ikili dosya yayınlama ve SHA-256 doğrulamalı indirme sağlar.
//!
//! Önemli: Tüm HTTP istekleri senkron `ureq` istemcisi üzerinden çalışır;
//! masaüstü arayüz iş parçacığının (UI thread) donmaması için çağıran katman bu
//! fonksiyonları arka plan iş parçacığında yürütmelidir.

use crate::config::SupabaseConfig;
use crate::semver::SemVer;
use serde::{Deserialize, Serialize};
use sha2::{Digest, Sha256};
use std::fs::{self, File};
use std::io::{BufReader, Read, Write};
use std::path::{Path, PathBuf};
use std::time::Duration;

/// Akışlı SHA-256 ve indirme işlemlerinde kullanılan sabit tampon boyutu (64 KiB).
/// Büyük `.exe` ve `.dll` dosyalarında RAM sıçramasını önler.
const IO_CHUNK_SIZE: usize = 64 * 1024;

/// HTTP bağlantı ve okuma zaman aşımı süreleri.
const CONNECT_TIMEOUT: Duration = Duration::from_secs(15);
const READ_TIMEOUT: Duration = Duration::from_secs(120);
const WRITE_TIMEOUT: Duration = Duration::from_secs(120);

/// Supabase Auth parola girişi veya kaydı sonrası dönen oturum bilgisi.
///
/// Sahiplik: `access_token` yalnızca bellekte tutulmalı, günlüklere (log) yazılmamalıdır.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct AuthSession {
    /// PostgREST ve Storage yazma işlemlerinde `Authorization: Bearer` olarak gönderilen JWT.
    pub access_token: String,
    /// Süresi dolduğunda oturum yenilemek için kullanılan anahtar.
    pub refresh_token: Option<String>,
    /// Genellikle `"bearer"`.
    pub token_type: String,
    /// `access_token` geçerlilik süresi (saniye).
    pub expires_in: Option<u64>,
    /// RLS `owner_id` denetiminde kullanılan `auth.users.id` UUID değeri.
    pub user_id: String,
    /// Oturum sahibinin e-posta adresi.
    pub email: Option<String>,
}

/// `public.boost_ide_releases` tablosundaki tek bir sürüm kaydı.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct ReleaseInfo {
    /// Benzersiz sürüm UUID kimliği.
    pub id: String,
    /// SemVer sürüm dizgesi (örnek: `"3.1.0"`).
    pub version: String,
    /// Dağıtım kanalı (`stable`, `beta`, `nightly`).
    pub channel: String,
    /// Sürüm başlığı.
    pub title: String,
    /// Değişiklik notları (boş olabilir).
    #[serde(default)]
    pub release_notes: String,
    /// Bu sürümü kurabilecek en düşük güncelleyici sürümü.
    #[serde(default = "default_min_updater_version")]
    pub min_updater_version: String,
    /// İstemcilere görünür aktif sürüm bayrağı.
    #[serde(default)]
    pub is_active: bool,
    /// Güncellemenin zorunlu olup olmadığı.
    #[serde(default)]
    pub is_mandatory: bool,
    /// Yayını oluşturan `auth.users.id` sahibi.
    #[serde(default)]
    pub owner_id: Option<String>,
    /// Yayınlanma zamanı (ISO 8601 / `timestamptz`).
    #[serde(default)]
    pub published_at: String,
}

fn default_min_updater_version() -> String {
    "3.0.0".to_string()
}

/// `public.boost_ide_files` tablosundaki tek bir sürüm dosyası kaydı.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct ReleaseFile {
    /// Benzersiz dosya UUID kimliği.
    pub id: String,
    /// Bağlı olduğu `boost_ide_releases.id` kimliği.
    pub release_id: String,
    /// Hedef dosya adı (örnek: `"boost_ide.exe"`).
    pub file_name: String,
    /// Kova içi göreli yol (örnek: `"3.1.0/boost_ide.exe"`).
    pub storage_path: String,
    /// Küçük harf onaltılık (hex) SHA-256 özeti (64 karakter).
    pub sha256: String,
    /// Dosya boyutu (bayt cinsinden).
    pub size_bytes: u64,
    /// DB `CHECK` kısıtıyla uyumlu tür: `exe`, `dll`, `bib`, `asset` veya `manifest`.
    pub file_kind: String,
    /// Güncellemenin başarısı için kritik dosya olup olmadığı.
    #[serde(default = "default_is_critical")]
    pub is_critical: bool,
    /// Kayıt oluşturulma zamanı (ISO 8601 / `timestamptz`).
    #[serde(default)]
    pub created_at: String,
}

fn default_is_critical() -> bool {
    true
}

/// `public.boost_profiles` tablosundaki sunucuya kayıtlı geliştirici/admin profili.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct UserProfile {
    pub id: String,
    pub email: String,
    #[serde(default)]
    pub display_name: String,
    #[serde(default = "default_profile_role")]
    pub role: String,
    #[serde(default)]
    pub registered_from: String,
    #[serde(default)]
    pub created_at: String,
    #[serde(default)]
    pub last_seen_at: String,
}

fn default_profile_role() -> String {
    "developer".to_string()
}

/// Sunucu kayıt (`sign_up`) sonucu: doğrudan oturum açılabilir veya e-posta onayı beklenebilir.
#[derive(Debug, Clone, PartialEq, Eq)]
pub enum SignUpOutcome {
    /// Oturum anında açıldı; `session` kullanılabilir.
    Authenticated(AuthSession),
    /// Hesap `auth.users` tablosunda oluşturuldu ancak Supabase e-posta onayı bekliyor.
    ConfirmationPending { email: String, user_id: Option<String> },
}

/// Supabase `/auth/v1/token` ve `/auth/v1/signup` yanıtları için iç ayrıştırma modeli.
#[derive(Debug, Deserialize)]
struct AuthApiResponse {
    access_token: Option<String>,
    refresh_token: Option<String>,
    token_type: Option<String>,
    expires_in: Option<u64>,
    user: Option<AuthUserPayload>,
}

#[derive(Debug, Deserialize)]
struct AuthUserPayload {
    id: String,
    email: Option<String>,
}

#[derive(Debug, Serialize)]
struct PasswordCredentials<'a> {
    email: &'a str,
    password: &'a str,
}

#[derive(Debug, Serialize)]
struct InsertReleasePayload<'a> {
    version: &'a str,
    channel: &'a str,
    title: &'a str,
    release_notes: &'a str,
    min_updater_version: &'a str,
    is_active: bool,
    is_mandatory: bool,
    owner_id: &'a str,
}

#[derive(Debug, Serialize)]
struct InsertReleaseFilePayload<'a> {
    release_id: &'a str,
    file_name: &'a str,
    storage_path: &'a str,
    sha256: &'a str,
    size_bytes: u64,
    file_kind: &'a str,
    is_critical: bool,
}

/// Yayınlama öncesi yerel dosya üzerinde hesaplanmış doğrulanmış üst veri.
struct PreparedBinary {
    source_path: PathBuf,
    file_name: String,
    storage_path: String,
    sha256: String,
    size_bytes: u64,
    file_kind: &'static str,
    is_critical: bool,
    content_type: &'static str,
}

/// Supabase güncelleyici ve sürüm yayınlayıcı istemcisi.
///
/// Sahiplik: Yapılandırmayı ve yeniden kullanılabilir HTTP bağlantı havuzunu sahiplenir.
/// `ureq::Agent` dahili olarak `Clone + Send + Sync` olduğundan arka plan iş parçacıklarına
/// güvenle taşınabilir.
#[derive(Debug, Clone)]
pub struct SupabaseUpdaterClient {
    pub(crate) config: SupabaseConfig,
    pub(crate) agent: ureq::Agent,
}

impl SupabaseUpdaterClient {
    /// Verilen yapılandırmayı doğrulayarak yeni bir istemci örneği oluşturur.
    pub fn new(config: SupabaseConfig) -> Result<Self, String> {
        config.validate()?;
        let agent = ureq::AgentBuilder::new()
            .timeout_connect(CONNECT_TIMEOUT)
            .timeout_read(READ_TIMEOUT)
            .timeout_write(WRITE_TIMEOUT)
            .build();
        Ok(Self { config, agent })
    }

    /// Varsayılan `supabase_config.json` arama sırasıyla istemci oluşturur.
    pub fn from_default_config() -> Result<Self, String> {
        Self::new(SupabaseConfig::load_default())
    }

    /// Aktif yapılandırmaya salt okunur referans döndürür.
    pub fn config(&self) -> &SupabaseConfig {
        &self.config
    }

    /// E-posta ve parola ile Supabase Auth oturumu açar (`POST /auth/v1/token?grant_type=password`).
    pub fn sign_in_password(&self, email: &str, password: &str) -> Result<AuthSession, String> {
        let email = email.trim();
        if email.is_empty() || password.is_empty() {
            return Err("E-posta ve parola alanları boş olamaz.".to_string());
        }

        let url = format!(
            "{}/auth/v1/token?grant_type=password",
            self.config.normalized_url()
        );
        let body = PasswordCredentials { email, password };
        let response = self
            .agent
            .post(&url)
            .set("apikey", &self.config.publishable_key)
            .set("Content-Type", "application/json")
            .send_json(serde_json::to_value(body).map_err(|e| format!("İstek gövdesi oluşturulamadı: {}", e))?)
            .map_err(|err| format_ureq_error("Supabase giriş isteği başarısız", err))?;

        parse_auth_response(response, "Giriş")
    }

    /// E-posta ve parola ile yeni Supabase Auth hesabı oluşturur (`POST /auth/v1/signup`).
    ///
    /// Projede e-posta onayı açıksa Supabase `access_token` döndürmez; bu durumda
    /// sessizce sahte oturum üretmek yerine açıklayıcı hata döndürülür.
    pub fn sign_up_password(&self, email: &str, password: &str) -> Result<AuthSession, String> {
        let email = email.trim();
        if email.is_empty() || password.is_empty() {
            return Err("E-posta ve parola alanları boş olamaz.".to_string());
        }

        let url = format!("{}/auth/v1/signup", self.config.normalized_url());
        let body = PasswordCredentials { email, password };
        let response = self
            .agent
            .post(&url)
            .set("apikey", &self.config.publishable_key)
            .set("Content-Type", "application/json")
            .send_json(serde_json::to_value(body).map_err(|e| format!("İstek gövdesi oluşturulamadı: {}", e))?)
            .map_err(|err| format_ureq_error("Supabase kayıt isteği başarısız", err))?;

        parse_auth_response(response, "Kayıt")
    }

    /// E-posta ve parola ile yeni Supabase Auth hesabı oluşturur ve e-posta onayı
    /// gerektirip gerektirmediğini açık bir `SignUpOutcome` olarak döndürür.
    pub fn sign_up_with_outcome(&self, email: &str, password: &str) -> Result<SignUpOutcome, String> {
        let email = email.trim();
        if email.is_empty() || password.is_empty() {
            return Err("E-posta ve parola alanları boş olamaz.".to_string());
        }
        if password.len() < 6 {
            return Err("Parola en az 6 karakter olmalıdır.".to_string());
        }

        let url = format!("{}/auth/v1/signup", self.config.normalized_url());
        let body = PasswordCredentials { email, password };
        let response = self
            .agent
            .post(&url)
            .set("apikey", &self.config.publishable_key)
            .set("Content-Type", "application/json")
            .send_json(
                serde_json::to_value(body)
                    .map_err(|e| format!("İstek gövdesi oluşturulamadı: {}", e))?,
            )
            .map_err(|err| format_ureq_error("Supabase kayıt isteği başarısız", err))?;

        let payload: AuthApiResponse = response
            .into_json()
            .map_err(|err| format!("Kayıt yanıtı ayrıştırılamadı: {}", err))?;

        if let (Some(access_token), Some(user)) = (payload.access_token, payload.user.as_ref()) {
            return Ok(SignUpOutcome::Authenticated(AuthSession {
                access_token,
                refresh_token: payload.refresh_token,
                token_type: payload.token_type.unwrap_or_else(|| "bearer".to_string()),
                expires_in: payload.expires_in,
                user_id: user.id.clone(),
                email: user.email.clone(),
            }));
        }

        Ok(SignUpOutcome::ConfirmationPending {
            email: payload
                .user
                .as_ref()
                .and_then(|u| u.email.clone())
                .unwrap_or_else(|| email.to_string()),
            user_id: payload.user.map(|u| u.id),
        })
    }

    /// Sunucuda oturum açan kullanıcının doğrulanmış Boost yöneticisi (`private.is_boost_admin()`)
    /// olup olmadığını RPC üzerinden denetler.
    pub fn check_current_user_is_admin(&self, session: &AuthSession) -> Result<bool, String> {
        let url = format!("{}/rest/v1/rpc/is_boost_admin", self.config.normalized_url());
        let bearer = format!("Bearer {}", session.access_token);
        let response = self
            .agent
            .post(&url)
            .set("apikey", &self.config.publishable_key)
            .set("Authorization", &bearer)
            .set("Content-Type", "application/json")
            .send_string("{}")
            .map_err(|err| format_ureq_error("Admin yetki kontrolü başarısız", err))?;

        response
            .into_json::<bool>()
            .map_err(|err| format!("Admin yetki yanıtı ayrıştırılamadı: {}", err))
    }

    /// Kullanıcının `public.boost_profiles` tablosundaki sunucu kaydını günceller veya oluşturur.
    /// `overwrite_display_name == false` olduğunda mevcut özel görünen ad korunur.
    /// Not: `role` alanı sunucudan geri okunur; istemci kendi rolünü yükseltemez.
    pub fn register_or_update_profile(
        &self,
        session: &AuthSession,
        display_name: &str,
    ) -> Result<UserProfile, String> {
        self.sync_profile(session, display_name, true)
    }

    /// Giriş sırasında profili oluşturur veya yalnızca eksik görünen adı tamamlar (özel adı ezmez).
    pub fn sync_profile_on_login(&self, session: &AuthSession) -> Result<UserProfile, String> {
        let email = session
            .email
            .as_deref()
            .unwrap_or("")
            .trim()
            .to_ascii_lowercase();
        let fallback = email.split('@').next().unwrap_or("boost_dev").to_string();
        self.sync_profile(session, &fallback, false)
    }

    fn sync_profile(
        &self,
        session: &AuthSession,
        display_name: &str,
        overwrite_display_name: bool,
    ) -> Result<UserProfile, String> {
        let email = session
            .email
            .as_deref()
            .unwrap_or("")
            .trim()
            .to_ascii_lowercase();
        if email.is_empty() {
            return Err("Profil kaydı için oturum e-posta adresi eksik.".to_string());
        }
        let bearer = format!("Bearer {}", session.access_token);

        // Girişte mevcut özel display_name değerini korumak için önce mevcut satırı oku.
        if !overwrite_display_name {
            let fetch_url = format!(
                "{}/rest/v1/boost_profiles?id=eq.{}&limit=1",
                self.config.normalized_url(),
                encode_url_component(&session.user_id)
            );
            if let Ok(resp) = self
                .agent
                .get(&fetch_url)
                .set("apikey", &self.config.publishable_key)
                .set("Authorization", &bearer)
                .set("Accept", "application/json")
                .call()
            {
                if let Ok(existing) = resp.into_json::<Vec<UserProfile>>() {
                    if let Some(profile) = existing.into_iter().next() {
                        if !profile.display_name.trim().is_empty() {
                            return Ok(profile);
                        }
                    }
                }
            }
        }

        let clean_display = if display_name.trim().is_empty() {
            email.split('@').next().unwrap_or("boost_dev").to_string()
        } else {
            display_name.trim().to_string()
        };

        let url = format!(
            "{}/rest/v1/boost_profiles?on_conflict=id",
            self.config.normalized_url()
        );
        let payload = serde_json::json!({
            "id": session.user_id,
            "email": email,
            "display_name": clean_display,
            "registered_from": "boost_ide_3"
        });

        let response = self
            .agent
            .post(&url)
            .set("apikey", &self.config.publishable_key)
            .set("Authorization", &bearer)
            .set("Content-Type", "application/json")
            .set("Prefer", "resolution=merge-duplicates,return=representation")
            .send_json(payload)
            .map_err(|err| format_ureq_error("Sunucu profil kaydı başarısız", err))?;

        let rows: Vec<UserProfile> = response
            .into_json()
            .map_err(|err| format!("Profil yanıtı ayrıştırılamadı: {}", err))?;

        rows.into_iter()
            .next()
            .ok_or_else(|| "Sunucu profil satırı döndürmedi.".to_string())
    }

    /// Belirtilen kanaldaki en güncel aktif sürüm kaydını getirir.
    ///
    /// Uç nokta: `GET /rest/v1/boost_ide_releases?is_active=eq.true&channel=eq.{channel}&order=published_at.desc&limit=1`
    pub fn check_latest_release(&self, channel: &str) -> Result<Option<ReleaseInfo>, String> {
        let channel = channel.trim();
        if channel.is_empty() {
            return Err("Kanal adı boş olamaz.".to_string());
        }

        let encoded_channel = encode_url_component(channel);
        let url = format!(
            "{}/rest/v1/boost_ide_releases?is_active=eq.true&channel=eq.{}&order=published_at.desc&limit=1",
            self.config.normalized_url(),
            encoded_channel
        );

        let response = self
            .agent
            .get(&url)
            .set("apikey", &self.config.publishable_key)
            .set("Accept", "application/json")
            .call()
            .map_err(|err| format_ureq_error("Son sürüm sorgusu başarısız", err))?;

        let releases: Vec<ReleaseInfo> = response
            .into_json()
            .map_err(|err| format!("Sürüm yanıtı ayrıştırılamadı: {}", err))?;

        Ok(releases.into_iter().next())
    }

    /// Belirtilen sürüm kimliğine ait tüm güncelleme dosyası kayıtlarını getirir.
    ///
    /// Uç nokta: `GET /rest/v1/boost_ide_files?release_id=eq.{id}`
    pub fn fetch_release_files(&self, release_id: &str) -> Result<Vec<ReleaseFile>, String> {
        let release_id = release_id.trim();
        if release_id.is_empty() {
            return Err("release_id boş olamaz.".to_string());
        }

        let encoded_id = encode_url_component(release_id);
        let url = format!(
            "{}/rest/v1/boost_ide_files?release_id=eq.{}&order=file_name.asc",
            self.config.normalized_url(),
            encoded_id
        );

        let response = self
            .agent
            .get(&url)
            .set("apikey", &self.config.publishable_key)
            .set("Accept", "application/json")
            .call()
            .map_err(|err| format_ureq_error("Sürüm dosyaları sorgusu başarısız", err))?;

        response
            .into_json()
            .map_err(|err| format!("Sürüm dosyası yanıtı ayrıştırılamadı: {}", err))
    }

    /// İkili dosyaları doğrulayıp Storage'a yükler, ardından sürüm ve dosya kayıtlarını veritabanına ekler.
    ///
    /// Sıra:
    /// 1. Her dosya için akışlı SHA-256 özeti, bayt boyutu ve `file_kind` (`exe`/`dll`/`bib`/`manifest`/`asset`) hesaplanır.
    /// 2. Her dosya `/storage/v1/object/{bucket}/{version}/{filename}` adresine `x-upsert: true` ve Bearer token ile yüklenir.
    /// 3. `/rest/v1/boost_ide_releases` tablosuna RLS uyumlu `owner_id` ile sürüm satırı eklenir.
    /// 4. `/rest/v1/boost_ide_files` tablosuna tüm dosya satırları toplu eklenir.
    pub fn publish_release_with_files(
        &self,
        session: &AuthSession,
        version: &str,
        title: &str,
        notes: &str,
        files: &[PathBuf],
    ) -> Result<ReleaseInfo, String> {
        self.publish_release_with_options(session, version, title, notes, false, files)
    }

    /// Tam sürüm yayınlama seçenekleriyle (`is_mandatory` dahil) dosyaları yükler ve veritabanına yazar.
    pub fn publish_release_with_options(
        &self,
        session: &AuthSession,
        version: &str,
        title: &str,
        notes: &str,
        is_mandatory: bool,
        files: &[PathBuf],
    ) -> Result<ReleaseInfo, String> {
        let version = version.trim();
        let title = title.trim();
        // Geçersiz SemVer dizgesinin canlı veritabanına yazılmasını yükleme öncesi engelle.
        SemVer::parse(version)?;

        if title.is_empty() {
            return Err("Sürüm başlığı boş olamaz.".to_string());
        }
        if session.access_token.trim().is_empty() {
            return Err("Yayınlama için geçerli bir access_token gereklidir.".to_string());
        }
        if session.user_id.trim().is_empty() {
            return Err("RLS owner_id doğrulaması için oturum user_id değeri gereklidir.".to_string());
        }
        if files.is_empty() {
            return Err("Yayınlamak için en az bir dosya belirtilmelidir.".to_string());
        }

        // 1. Aşama: Ağ çağrısı başlatmadan önce tüm yerel dosyaları doğrula ve özetlerini hesapla.
        let mut prepared = Vec::with_capacity(files.len());
        for path in files {
            let metadata = fs::metadata(path).map_err(|err| {
                format!("Dosya bilgisi okunamadı ('{}'): {}", path.display(), err)
            })?;
            if !metadata.is_file() {
                return Err(format!(
                    "Yayınlanacak yol normal bir dosya değil: '{}'.",
                    path.display()
                ));
            }
            let file_name = path
                .file_name()
                .and_then(|name| name.to_str())
                .ok_or_else(|| format!("Geçerli UTF-8 dosya adı alınamadı: '{}'.", path.display()))?
                .to_string();
            validate_safe_file_name(&file_name)?;

            let (sha256, size_bytes) = compute_file_sha256_and_size(path)?;
            let file_kind = detect_file_kind(path);
            let is_critical = matches!(file_kind, "exe" | "dll" | "bib" | "manifest");
            let content_type = detect_content_type(file_kind);
            let storage_path = format!("{}/{}", version, file_name);

            prepared.push(PreparedBinary {
                source_path: path.clone(),
                file_name,
                storage_path,
                sha256,
                size_bytes,
                file_kind,
                is_critical,
                content_type,
            });
        }

        // 2. Aşama: Doğrulanan her dosyayı Supabase Storage kovasına akışlı yükle.
        let bearer = format!("Bearer {}", session.access_token);
        let encoded_bucket = encode_url_component(self.config.bucket.trim());
        let encoded_version = encode_url_component(version);

        for item in &prepared {
            let encoded_name = encode_url_component(&item.file_name);
            let upload_url = format!(
                "{}/storage/v1/object/{}/{}/{}",
                self.config.normalized_url(),
                encoded_bucket,
                encoded_version,
                encoded_name
            );
            let file_handle = File::open(&item.source_path).map_err(|err| {
                format!(
                    "Yükleme için dosya açılamadı ('{}'): {}",
                    item.source_path.display(),
                    err
                )
            })?;
            // Büyük ikililerde belleğe tüm dosyayı almadan akışlı aktarım yap.
            self.agent
                .post(&upload_url)
                .set("apikey", &self.config.publishable_key)
                .set("Authorization", &bearer)
                .set("x-upsert", "true")
                .set("Content-Type", item.content_type)
                .set("Content-Length", &item.size_bytes.to_string())
                .send(file_handle)
                .map_err(|err| {
                    format_ureq_error(
                        &format!("Storage yüklemesi başarısız ('{}')", item.file_name),
                        err,
                    )
                })?;
        }

        // 3. Aşama: Sürüm üst bilgisini önce PASİF (`is_active: false`) ekle; tüm dosya satırları
        // başarıyla yazılmadan istemcilere boş/yarım sürüm görünmesini engelle.
        let releases_url = format!("{}/rest/v1/boost_ide_releases", self.config.normalized_url());
        let release_payload = InsertReleasePayload {
            version,
            channel: self.config.channel.trim(),
            title,
            release_notes: notes,
            min_updater_version: self.config.current_version.trim(),
            is_active: false,
            is_mandatory,
            owner_id: session.user_id.trim(),
        };

        let release_response = self
            .agent
            .post(&releases_url)
            .set("apikey", &self.config.publishable_key)
            .set("Authorization", &bearer)
            .set("Content-Type", "application/json")
            .set("Prefer", "return=representation")
            .send_json(
                serde_json::to_value(release_payload)
                    .map_err(|e| format!("Sürüm JSON gövdesi üretilemedi: {}", e))?,
            )
            .map_err(|err| format_ureq_error("Sürüm kaydı eklenemedi", err))?;

        let inserted_releases: Vec<ReleaseInfo> = release_response
            .into_json()
            .map_err(|err| format!("Eklenen sürüm yanıtı ayrıştırılamadı: {}", err))?;
        let mut created_release = inserted_releases
            .into_iter()
            .next()
            .ok_or_else(|| "Sunucu sürüm kaydı oluşturdu ancak satır verisi döndürmedi.".to_string())?;

        // 4. Aşama: Her dosya satırını oluşturulan `release_id` ile toplu ekle.
        let files_url = format!("{}/rest/v1/boost_ide_files", self.config.normalized_url());
        let file_rows: Vec<InsertReleaseFilePayload<'_>> = prepared
            .iter()
            .map(|item| InsertReleaseFilePayload {
                release_id: &created_release.id,
                file_name: &item.file_name,
                storage_path: &item.storage_path,
                sha256: &item.sha256,
                size_bytes: item.size_bytes,
                file_kind: item.file_kind,
                is_critical: item.is_critical,
            })
            .collect();

        self.agent
            .post(&files_url)
            .set("apikey", &self.config.publishable_key)
            .set("Authorization", &bearer)
            .set("Content-Type", "application/json")
            .set("Prefer", "return=minimal")
            .send_json(
                serde_json::to_value(file_rows)
                    .map_err(|e| format!("Dosya satırı JSON gövdesi üretilemedi: {}", e))?,
            )
            .map_err(|err| format_ureq_error("Sürüm dosya kayıtları eklenemedi", err))?;

        // 5. Aşama: Dosyalar eksiksiz eklendiğine göre sürümü aktifleştir.
        let activate_url = format!(
            "{}/rest/v1/boost_ide_releases?id=eq.{}",
            self.config.normalized_url(),
            encode_url_component(&created_release.id)
        );
        self.agent
            .patch(&activate_url)
            .set("apikey", &self.config.publishable_key)
            .set("Authorization", &bearer)
            .set("Content-Type", "application/json")
            .set("Prefer", "return=minimal")
            .send_json(serde_json::json!({ "is_active": true }))
            .map_err(|err| format_ureq_error("Sürüm aktifleştirilemedi", err))?;
        created_release.is_active = true;

        Ok(created_release)
    }

    /// Herkese açık Storage URL'sinden dosyayı `dest_dir` içine indirir ve SHA-256 ile doğrular.
    ///
    /// İndirme önce geçici `.part` dosyasına akışlı yazılır ve aynı geçişte özeti hesaplanır.
    /// Boyut veya SHA-256 uyuşmazsa geçici dosya hemen silinir ve hata döndürülür.
    pub fn download_and_verify_file(
        &self,
        file: &ReleaseFile,
        dest_dir: &Path,
    ) -> Result<PathBuf, String> {
        validate_safe_file_name(&file.file_name)?;
        validate_sha256_hex(&file.sha256)?;

        fs::create_dir_all(dest_dir).map_err(|err| {
            format!(
                "İndirme klasörü oluşturulamadı ('{}'): {}",
                dest_dir.display(),
                err
            )
        })?;

        let final_path = dest_dir.join(&file.file_name);
        let temp_path = dest_dir.join(format!("{}.part", file.file_name));

        let encoded_path = file
            .storage_path
            .trim()
            .trim_start_matches('/')
            .split('/')
            .map(encode_url_component)
            .collect::<Vec<_>>()
            .join("/");
        let download_url = self.config.public_object_url(&encoded_path);

        let response = self
            .agent
            .get(&download_url)
            .call()
            .map_err(|err| {
                format_ureq_error(
                    &format!("Dosya indirilemedi ('{}')", file.file_name),
                    err,
                )
            })?;

        let write_result = stream_response_and_hash(response.into_reader(), &temp_path);
        let (actual_sha256, actual_size) = match write_result {
            Ok(result) => result,
            Err(err) => {
                let _ = fs::remove_file(&temp_path);
                return Err(format!(
                    "Dosya diske yazılırken hata oluştu ('{}'): {}",
                    file.file_name, err
                ));
            }
        };

        if actual_size != file.size_bytes {
            let _ = fs::remove_file(&temp_path);
            return Err(format!(
                "Dosya boyutu uyuşmazlığı ('{}'): beklenen {} bayt, indirilen {} bayt.",
                file.file_name, file.size_bytes, actual_size
            ));
        }

        if !actual_sha256.eq_ignore_ascii_case(file.sha256.trim()) {
            let _ = fs::remove_file(&temp_path);
            return Err(format!(
                "SHA-256 bütünlük doğrulaması başarısız ('{}'): beklenen {}, hesaplanan {}.",
                file.file_name,
                file.sha256.trim(),
                actual_sha256
            ));
        }

        // Windows'ta `fs::rename` mevcut hedef dosyanın üzerine yazmayabileceği için önce eskiyi temizle.
        if final_path.exists() {
            fs::remove_file(&final_path).map_err(|err| {
                let _ = fs::remove_file(&temp_path);
                format!(
                    "Önceki geçici dosya kaldırılamadı ('{}'): {}",
                    final_path.display(),
                    err
                )
            })?;
        }

        fs::rename(&temp_path, &final_path).map_err(|err| {
            let _ = fs::remove_file(&temp_path);
            format!(
                "Doğrulanmış dosya yerine taşınamadı ('{}' -> '{}'): {}",
                temp_path.display(),
                final_path.display(),
                err
            )
        })?;

        Ok(final_path)
    }
}

/// Dosyayı 64 KiB bloklarla okuyarak SHA-256 özetini (küçük harf hex) ve toplam boyutunu hesaplar.
pub fn compute_file_sha256_and_size(path: &Path) -> Result<(String, u64), String> {
    let file = File::open(path)
        .map_err(|err| format!("Özet için dosya açılamadı ('{}'): {}", path.display(), err))?;
    let mut reader = BufReader::with_capacity(IO_CHUNK_SIZE, file);
    let mut hasher = Sha256::new();
    let mut buffer = vec![0u8; IO_CHUNK_SIZE];
    let mut total_bytes: u64 = 0;

    loop {
        let bytes_read = reader
            .read(&mut buffer)
            .map_err(|err| format!("Dosya okuma hatası ('{}'): {}", path.display(), err))?;
        if bytes_read == 0 {
            break;
        }
        hasher.update(&buffer[..bytes_read]);
        total_bytes += bytes_read as u64;
    }

    Ok((hex::encode(hasher.finalize()), total_bytes))
}

/// Verilen dosyanın SHA-256 özetinin beklenen hex değerle eşleşip eşleşmediğini kontrol eder.
pub fn verify_file_sha256(path: &Path, expected_hex: &str) -> Result<bool, String> {
    validate_sha256_hex(expected_hex)?;
    let (actual_hex, _) = compute_file_sha256_and_size(path)?;
    Ok(actual_hex.eq_ignore_ascii_case(expected_hex.trim()))
}

/// Dosya uzantısını veritabanı `CHECK` kısıtıyla uyumlu `file_kind` değerine eşler.
///
/// İzinli değerler: `exe`, `dll`, `bib`, `manifest`, `asset`.
pub fn detect_file_kind(path: &Path) -> &'static str {
    let ext = path
        .extension()
        .and_then(|e| e.to_str())
        .map(|e| e.to_ascii_lowercase());
    match ext.as_deref() {
        Some("exe") => "exe",
        Some("dll") => "dll",
        Some("bib") => "bib",
        Some("manifest") | Some("json") => "manifest",
        _ => "asset",
    }
}

fn detect_content_type(file_kind: &str) -> &'static str {
    match file_kind {
        "manifest" => "application/json",
        _ => "application/octet-stream",
    }
}

pub(crate) fn validate_sha256_hex(value: &str) -> Result<(), String> {
    let trimmed = value.trim();
    if trimmed.len() != 64 || !trimmed.bytes().all(|b| b.is_ascii_hexdigit()) {
        return Err(format!(
            "Geçersiz SHA-256 özeti (64 hex karakter bekleniyor): '{}'.",
            value
        ));
    }
    Ok(())
}

/// Dizin dışına çıkma (`path traversal`) saldırılarını engellemek için yalnızca yalın dosya adını kabul eder.
pub(crate) fn validate_safe_file_name(file_name: &str) -> Result<(), String> {
    let trimmed = file_name.trim();
    if trimmed.is_empty()
        || trimmed == "."
        || trimmed == ".."
        || trimmed.contains('/')
        || trimmed.contains('\\')
        || trimmed.contains(':')
        || trimmed.contains('\0')
    {
        return Err(format!("Güvenli olmayan dosya adı reddedildi: '{}'.", file_name));
    }
    Ok(())
}

pub(crate) fn stream_response_and_hash(mut reader: impl Read, temp_path: &Path) -> Result<(String, u64), String> {
    let mut output = File::create(temp_path)
        .map_err(|err| format!("Geçici dosya oluşturulamadı ('{}'): {}", temp_path.display(), err))?;
    let mut hasher = Sha256::new();
    let mut buffer = vec![0u8; IO_CHUNK_SIZE];
    let mut total_bytes: u64 = 0;

    loop {
        let bytes_read = reader
            .read(&mut buffer)
            .map_err(|err| format!("Ağ akışı okuma hatası: {}", err))?;
        if bytes_read == 0 {
            break;
        }
        output
            .write_all(&buffer[..bytes_read])
            .map_err(|err| format!("Geçici dosya yazma hatası: {}", err))?;
        hasher.update(&buffer[..bytes_read]);
        total_bytes += bytes_read as u64;
    }

    output
        .flush()
        .map_err(|err| format!("Geçici dosya tamponu boşaltılamadı: {}", err))?;

    Ok((hex::encode(hasher.finalize()), total_bytes))
}

pub(crate) fn parse_auth_response(response: ureq::Response, action_label: &str) -> Result<AuthSession, String> {
    let payload: AuthApiResponse = response
        .into_json()
        .map_err(|err| format!("{} yanıtı ayrıştırılamadı: {}", action_label, err))?;

    let access_token = payload.access_token.ok_or_else(|| {
        format!(
            "{} tamamlandı ancak access_token döndürülmedi (e-posta onayı gerekiyor olabilir).",
            action_label
        )
    })?;
    let user = payload
        .user
        .ok_or_else(|| format!("{} yanıtında user nesnesi eksik.", action_label))?;

    Ok(AuthSession {
        access_token,
        refresh_token: payload.refresh_token,
        token_type: payload.token_type.unwrap_or_else(|| "bearer".to_string()),
        expires_in: payload.expires_in,
        user_id: user.id,
        email: user.email,
    })
}

pub(crate) fn format_ureq_error(context: &str, err: ureq::Error) -> String {
    match err {
        ureq::Error::Status(status, response) => {
            let body = response.into_string().unwrap_or_default();
            let detail = extract_supabase_error_detail(&body);
            if detail.is_empty() {
                format!("{}: HTTP {}", context, status)
            } else {
                format!("{}: HTTP {} — {}", context, status, detail)
            }
        }
        ureq::Error::Transport(transport) => format!("{}: ağ hatası — {}", context, transport),
    }
}

fn extract_supabase_error_detail(body: &str) -> String {
    if let Ok(value) = serde_json::from_str::<serde_json::Value>(body) {
        for key in ["error_description", "msg", "message", "error"] {
            if let Some(text) = value.get(key).and_then(|v| v.as_str()) {
                if !text.trim().is_empty() {
                    return text.trim().to_string();
                }
            }
        }
    }
    body.trim().to_string()
}

/// URL yolu veya sorgu bileşenini RFC 3986 uyumlu biçimde yüzde-kodlar (percent-encoding).
pub(crate) fn encode_url_component(input: &str) -> String {
    let mut encoded = String::with_capacity(input.len());
    for byte in input.bytes() {
        let unreserved = byte.is_ascii_alphanumeric() || matches!(byte, b'-' | b'_' | b'.' | b'~');
        if unreserved {
            encoded.push(byte as char);
        } else {
            encoded.push('%');
            let upper = hex::encode_upper([byte]);
            encoded.push_str(&upper);
        }
    }
    encoded
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::sync::atomic::{AtomicU64, Ordering};
    use std::time::{SystemTime, UNIX_EPOCH};

    static TEST_COUNTER: AtomicU64 = AtomicU64::new(0);

    fn temp_dir(label: &str) -> PathBuf {
        let seq = TEST_COUNTER.fetch_add(1, Ordering::Relaxed);
        let nanos = SystemTime::now()
            .duration_since(UNIX_EPOCH)
            .map(|d| d.as_nanos())
            .unwrap_or(0);
        let dir = std::env::temp_dir().join(format!(
            "boost_updater_client_{}_{}_{}_{}",
            label,
            std::process::id(),
            nanos,
            seq
        ));
        fs::create_dir_all(&dir).expect("Geçici test klasörü oluşturulmalı");
        dir
    }

    #[test]
    fn sha256_streaming_and_verification_work_across_chunks() {
        let dir = temp_dir("sha256");
        let file_path = dir.join("payload.bin");
        // 64 KiB sınırını aşan gerçek bir tamponla çok bloklu akış yolunu doğrula.
        let mut content = Vec::with_capacity(IO_CHUNK_SIZE * 2 + 137);
        for i in 0..(IO_CHUNK_SIZE * 2 + 137) {
            content.push((i % 251) as u8);
        }
        fs::write(&file_path, &content).expect("Test dosyası yazılmalı");

        let expected = hex::encode(Sha256::digest(&content));
        let (actual, size) =
            compute_file_sha256_and_size(&file_path).expect("SHA-256 hesaplanmalı");

        assert_eq!(size, content.len() as u64);
        assert_eq!(actual, expected);
        assert!(verify_file_sha256(&file_path, &expected).expect("Doğrulama çalışmalı"));
        assert!(
            verify_file_sha256(&file_path, &expected.to_ascii_uppercase())
                .expect("Büyük harf hex desteklenmeli")
        );

        let wrong = "0".repeat(64);
        assert!(!verify_file_sha256(&file_path, &wrong).expect("Yanlış özet false dönmeli"));
        assert!(verify_file_sha256(&file_path, "kisa-hex").is_err());

        let _ = fs::remove_dir_all(&dir);
    }

    #[test]
    fn file_kind_and_safe_filename_validation() {
        assert_eq!(detect_file_kind(Path::new("boost_ide.exe")), "exe");
        assert_eq!(detect_file_kind(Path::new("boost_security64.DLL")), "dll");
        assert_eq!(detect_file_kind(Path::new("std.bib")), "bib");
        assert_eq!(detect_file_kind(Path::new("release.json")), "manifest");
        assert_eq!(detect_file_kind(Path::new("icon.png")), "asset");

        assert!(validate_safe_file_name("boost_ide.exe").is_ok());
        assert!(validate_safe_file_name("../evil.exe").is_err());
        assert!(validate_safe_file_name("sub\\evil.dll").is_err());
        assert!(validate_safe_file_name("C:evil.exe").is_err());
        assert!(validate_safe_file_name("").is_err());
    }

    #[test]
    fn deserialize_release_and_file_models() {
        let release_json = r#"{
            "id": "11111111-1111-1111-1111-111111111111",
            "version": "3.1.0",
            "channel": "stable",
            "title": "Boost IDE 3.1.0",
            "release_notes": "Performans iyileştirmeleri",
            "min_updater_version": "3.0.0",
            "is_active": true,
            "is_mandatory": false,
            "owner_id": "22222222-2222-2222-2222-222222222222",
            "published_at": "2026-12-25T19:00:00Z"
        }"#;
        let release: ReleaseInfo =
            serde_json::from_str(release_json).expect("ReleaseInfo ayrıştırılmalı");
        assert_eq!(release.version, "3.1.0");
        assert!(release.is_active);

        let file_json = r#"{
            "id": "33333333-3333-3333-3333-333333333333",
            "release_id": "11111111-1111-1111-1111-111111111111",
            "file_name": "boost_ide.exe",
            "storage_path": "3.1.0/boost_ide.exe",
            "sha256": "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",
            "size_bytes": 4096,
            "file_kind": "exe",
            "is_critical": true,
            "created_at": "2026-12-25T19:01:00Z"
        }"#;
        let file: ReleaseFile = serde_json::from_str(file_json).expect("ReleaseFile ayrıştırılmalı");
        assert_eq!(file.file_kind, "exe");
        assert_eq!(file.size_bytes, 4096);
    }

    #[test]
    fn url_encoding_and_error_detail_extraction() {
        assert_eq!(
            encode_url_component("boost ide+3.1.exe"),
            "boost%20ide%2B3.1.exe"
        );
        assert_eq!(
            extract_supabase_error_detail(r#"{"error_description":"Invalid login credentials"}"#),
            "Invalid login credentials"
        );
        assert_eq!(
            extract_supabase_error_detail(r#"{"message":"new row violates row-level security"}"#),
            "new row violates row-level security"
        );
    }
}
