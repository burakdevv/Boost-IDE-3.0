//! @file    config.rs
//! @module  boost_updater::config
//! @purpose `supabase_config.json` yapılandırmasını okur, doğrular ve güvenli varsayılanlarla birleştirir.
//!
//! Güvenlik kilidi: Bu modül ASLA `service_role` veya gizli sunucu anahtarı gömmez;
//! yalnızca istemci tarafında kullanılması amaçlanan yayınlanabilir (`publishable`) anahtarı tutar.

use serde::{Deserialize, Serialize};
use std::fs;
use std::path::{Path, PathBuf};

/// Varsayılan Supabase proje temel adresi.
pub const DEFAULT_SUPABASE_URL: &str = "https://pgfojjiqwneyyxkhchvm.supabase.co";

/// Varsayılan istemci yayınlanabilir (publishable) anahtarı.
/// `service_role` değildir; yalnızca RLS kurallarıyla korunan herkese açık/yetkili uçları çağırır.
pub const DEFAULT_PUBLISHABLE_KEY: &str = "sb_publishable_OHa3cDyOHza4mFKc6Z0-6Q_HLvCe5fx";

/// Güncelleme ikili dosyalarının saklandığı Supabase Storage kovası (bucket).
pub const DEFAULT_BUCKET: &str = "boost-updates";

/// Topluluk kütüphanesi paketlerinin (.dll, README.md, rules.txt) saklandığı Storage kovası.
pub const DEFAULT_LIBRARIES_BUCKET: &str = "boost-libraries";

/// Tam IDE güncellemesi yayınlama yetkisine sahip yönetici (admin) e-posta adresleri.
/// Gerçek yetki denetimi sunucu tarafında `private.is_boost_admin()` RLS politikasıyla yapılır;
/// bu liste yalnızca arayüzde erken bilgilendirme ve rol rozeti amacıyla kullanılır.
pub const ADMIN_EMAILS: &[&str] = &["bro635756@gmail.com", "wenitorsoftware@gmail.com"];

/// Verilen e-posta adresinin yönetici listesinde olup olmadığını büyük/küçük harf duyarsız kontrol eder.
pub fn is_admin_email(email: &str) -> bool {
    let normalized = email.trim().to_ascii_lowercase();
    ADMIN_EMAILS.iter().any(|admin| *admin == normalized)
}

/// Varsayılan sürüm dağıtım kanalı.
pub const DEFAULT_CHANNEL: &str = "stable";

/// Varsayılan yüklü istemci sürümü.
pub const DEFAULT_CURRENT_VERSION: &str = "3.0.0";

/// Varsayılan Supabase proje referans kimliği.
pub const DEFAULT_PROJECT_REF: &str = "pgfojjiqwneyyxkhchvm";

/// Supabase güncelleyici yapılandırma sözleşmesi.
///
/// Sahiplik: Tüm alanlar değer tabanlıdır (`Send + Sync`); okuma sonrası birden fazla
/// iş parçacığı arasında güvenle klonlanıp paylaşılabilir.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(default)]
pub struct SupabaseConfig {
    /// Supabase proje kök URL'si (örnek: `https://<ref>.supabase.co`).
    pub supabase_url: String,
    /// İstemciye açık yayınlanabilir (`publishable`) anahtar.
    pub publishable_key: String,
    /// Güncelleme dosyalarının barındırıldığı Storage kovası.
    pub bucket: String,
    /// Topluluk kütüphanelerinin barındırıldığı Storage kovası.
    pub libraries_bucket: String,
    /// Takip edilen sürüm kanalı (`stable`, `beta`, `nightly` vb.).
    pub channel: String,
    /// Kurulu uygulamanın geçerli SemVer sürüm dizgesi.
    pub current_version: String,
    /// İsteğe bağlı Supabase proje referans kodu.
    #[serde(skip_serializing_if = "Option::is_none")]
    pub project_ref: Option<String>,
}

impl Default for SupabaseConfig {
    fn default() -> Self {
        Self {
            supabase_url: DEFAULT_SUPABASE_URL.to_string(),
            publishable_key: DEFAULT_PUBLISHABLE_KEY.to_string(),
            bucket: DEFAULT_BUCKET.to_string(),
            libraries_bucket: DEFAULT_LIBRARIES_BUCKET.to_string(),
            channel: DEFAULT_CHANNEL.to_string(),
            current_version: DEFAULT_CURRENT_VERSION.to_string(),
            project_ref: Some(DEFAULT_PROJECT_REF.to_string()),
        }
    }
}

impl SupabaseConfig {
    /// Belirtilen JSON dosyasından yapılandırmayı okur ve alanları doğrular.
    ///
    /// Eksik alanlar `#[serde(default)]` sayesinde güvenli varsayılanlarla doldurulur.
    /// Hata durumunda dosya yolu ve kök neden Türkçe olarak döndürülür.
    pub fn load_from_file(path: &Path) -> Result<Self, String> {
        let raw = fs::read_to_string(path).map_err(|err| {
            format!(
                "Yapılandırma dosyası okunamadı ('{}'): {}",
                path.display(),
                err
            )
        })?;
        // Windows PowerShell ile yazılmış dosyalarda bulunabilecek UTF-8 BOM önekini temizle.
        let cleaned = raw.strip_prefix('\u{feff}').unwrap_or(&raw);
        let config: Self = serde_json::from_str(cleaned).map_err(|err| {
            format!(
                "Yapılandırma JSON biçimi geçersiz ('{}'): {}",
                path.display(),
                err
            )
        })?;
        config.validate()?;
        Ok(config)
    }

    /// Dosya mevcutsa yükler, yoksa varsayılan yapılandırmayı döndürür.
    ///
    /// Dosya mevcut fakat bozuk veya geçersizse sessizce yutmaz; açık hata döndürür.
    pub fn load_or_default(path: &Path) -> Result<Self, String> {
        if path.exists() {
            Self::load_from_file(path)
        } else {
            Ok(Self::default())
        }
    }

    /// Bilinen konumlardan `supabase_config.json` dosyasını arar; bulunamazsa varsayılanı döndürür.
    ///
    /// Arama sırası: `./config/supabase_config.json`, `./supabase_config.json`,
    /// `../config/supabase_config.json`.
    pub fn load_default() -> Self {
        let candidates = [
            PathBuf::from("config/supabase_config.json"),
            PathBuf::from("supabase_config.json"),
            PathBuf::from("../config/supabase_config.json"),
        ];
        for candidate in &candidates {
            if let Ok(cfg) = Self::load_from_file(candidate) {
                return cfg;
            }
        }
        Self::default()
    }

    /// Yapılandırmayı doğrular ve okunaklı JSON olarak hedef dosyaya yazar.
    ///
    /// Üst dizin yoksa otomatik oluşturulur.
    pub fn save_to_file(&self, path: &Path) -> Result<(), String> {
        self.validate()?;
        if let Some(parent) = path.parent() {
            if !parent.as_os_str().is_empty() {
                fs::create_dir_all(parent).map_err(|err| {
                    format!(
                        "Yapılandırma klasörü oluşturulamadı ('{}'): {}",
                        parent.display(),
                        err
                    )
                })?;
            }
        }
        let json = serde_json::to_string_pretty(self)
            .map_err(|err| format!("Yapılandırma JSON olarak serileştirilemedi: {}", err))?;
        fs::write(path, json).map_err(|err| {
            format!(
                "Yapılandırma dosyası yazılamadı ('{}'): {}",
                path.display(),
                err
            )
        })
    }

    /// Zorunlu alanların boş olmadığını ve istemci güvenliğinin korunduğunu doğrular.
    ///
    /// Yanlışlıkla `service_role` veya `sb_secret_` anahtarının istemci config'ine
    /// yerleştirilmesini erken aşamada engeller.
    pub fn validate(&self) -> Result<(), String> {
        let url = self.normalized_url();
        if url.is_empty() || (!url.starts_with("https://") && !url.starts_with("http://")) {
            return Err(format!(
                "Geçersiz supabase_url değeri: '{}' ('https://' veya 'http://' ile başlamalı).",
                self.supabase_url
            ));
        }

        let key = self.publishable_key.trim();
        if key.is_empty() {
            return Err("publishable_key alanı boş olamaz.".to_string());
        }
        let key_lower = key.to_ascii_lowercase();
        if key_lower.starts_with("sb_secret_") || key_lower.contains("service_role") {
            return Err(
                "Güvenlik ihlali: publishable_key alanına 'service_role' veya gizli sunucu anahtarı verilemez."
                    .to_string(),
            );
        }

        if self.bucket.trim().is_empty() {
            return Err("bucket alanı boş olamaz.".to_string());
        }
        if self.libraries_bucket.trim().is_empty() {
            return Err("libraries_bucket alanı boş olamaz.".to_string());
        }
        if self.channel.trim().is_empty() {
            return Err("channel alanı boş olamaz.".to_string());
        }
        if self.current_version.trim().is_empty() {
            return Err("current_version alanı boş olamaz.".to_string());
        }

        Ok(())
    }

    /// Sondaki eğik çizgileri (`/`) temizlenmiş temel Supabase URL'sini döndürür.
    pub fn normalized_url(&self) -> &str {
        self.supabase_url.trim().trim_end_matches('/')
    }

    /// Storage üzerindeki bir nesne yolu için herkese açık indirme URL'si üretir.
    ///
    /// Başlangıçtaki `/` karakterleri temizlenerek çift eğik çizgi oluşması önlenir.
    pub fn public_object_url(&self, storage_path: &str) -> String {
        let clean_path = storage_path.trim().trim_start_matches('/');
        format!(
            "{}/storage/v1/object/public/{}/{}",
            self.normalized_url(),
            self.bucket.trim(),
            clean_path
        )
    }

    /// Topluluk kütüphanesi Storage kovası üzerindeki bir dosya için herkese açık indirme URL'si üretir.
    pub fn public_library_object_url(&self, storage_path: &str) -> String {
        let clean_path = storage_path.trim().trim_start_matches('/');
        format!(
            "{}/storage/v1/object/public/{}/{}",
            self.normalized_url(),
            self.libraries_bucket.trim(),
            clean_path
        )
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::sync::atomic::{AtomicU64, Ordering};
    use std::time::{SystemTime, UNIX_EPOCH};

    static TEST_COUNTER: AtomicU64 = AtomicU64::new(0);

    fn temp_config_path(label: &str) -> PathBuf {
        let seq = TEST_COUNTER.fetch_add(1, Ordering::Relaxed);
        let nanos = SystemTime::now()
            .duration_since(UNIX_EPOCH)
            .map(|d| d.as_nanos())
            .unwrap_or(0);
        std::env::temp_dir()
            .join(format!(
                "boost_updater_cfg_{}_{}_{}_{}",
                label,
                std::process::id(),
                nanos,
                seq
            ))
            .join("supabase_config.json")
    }

    #[test]
    fn default_config_matches_expected_values() {
        let cfg = SupabaseConfig::default();
        assert_eq!(cfg.supabase_url, "https://pgfojjiqwneyyxkhchvm.supabase.co");
        assert_eq!(
            cfg.publishable_key,
            "sb_publishable_OHa3cDyOHza4mFKc6Z0-6Q_HLvCe5fx"
        );
        assert_eq!(cfg.bucket, "boost-updates");
        assert_eq!(cfg.channel, "stable");
        assert_eq!(cfg.current_version, "3.0.0");
        assert!(cfg.validate().is_ok());
    }

    #[test]
    fn serialization_roundtrip_and_partial_json_defaults() {
        let path = temp_config_path("roundtrip");
        let original = SupabaseConfig {
            channel: "beta".to_string(),
            current_version: "3.1.0-beta.1".to_string(),
            ..SupabaseConfig::default()
        };

        original
            .save_to_file(&path)
            .expect("Yapılandırma diske kaydedilmeli");
        let loaded = SupabaseConfig::load_from_file(&path).expect("Yapılandırma okunmalı");
        assert_eq!(loaded, original);

        // Kısmi JSON okunduğunda eksik alanlar varsayılan değerlerden doldurulmalı.
        fs::write(&path, r#"{"channel":"nightly"}"#).expect("Kısmi JSON yazılmalı");
        let partial = SupabaseConfig::load_from_file(&path).expect("Kısmi JSON yüklenmeli");
        assert_eq!(partial.channel, "nightly");
        assert_eq!(partial.bucket, DEFAULT_BUCKET);
        assert_eq!(partial.supabase_url, DEFAULT_SUPABASE_URL);

        let _ = fs::remove_dir_all(path.parent().expect("Üst dizin mevcut olmalı"));
    }

    #[test]
    fn validation_rejects_secret_and_invalid_url() {
        let bad_key = SupabaseConfig {
            publishable_key: "sb_secret_forbidden_value".to_string(),
            ..SupabaseConfig::default()
        };
        assert!(bad_key.validate().is_err());

        let bad_role = SupabaseConfig {
            publishable_key: "service_role_leak".to_string(),
            ..SupabaseConfig::default()
        };
        assert!(bad_role.validate().is_err());

        let bad_url = SupabaseConfig {
            supabase_url: "ftp://example.com".to_string(),
            ..SupabaseConfig::default()
        };
        assert!(bad_url.validate().is_err());
    }

    #[test]
    fn load_or_default_and_public_url() {
        let missing = temp_config_path("missing");
        let cfg = SupabaseConfig::load_or_default(&missing).expect("Eksik dosya varsayılan dönmeli");
        assert_eq!(cfg, SupabaseConfig::default());

        let with_slash = SupabaseConfig {
            supabase_url: "https://pgfojjiqwneyyxkhchvm.supabase.co/".to_string(),
            ..SupabaseConfig::default()
        };
        assert_eq!(
            with_slash.public_object_url("/3.0.1/boost_ide.exe"),
            "https://pgfojjiqwneyyxkhchvm.supabase.co/storage/v1/object/public/boost-updates/3.0.1/boost_ide.exe"
        );
    }
}
