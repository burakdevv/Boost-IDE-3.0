//! @file    checks.rs
//! @module  BoostInstaller3.Checks
//! @purpose `boost_updater` istemcisi üzerinden Supabase güncelleme kontrolünü
//!          (`--check-update`) yürütür ve kurulum öncesi kaynak/hedef ortam
//!          doğrulamalarını gerçekleştirir.

use std::fs;
use std::path::{Path, PathBuf};

use boost_updater::{is_newer, SupabaseConfig, SupabaseUpdaterClient};

/// Güncelleme kontrolünün kullanıcıya ve kurulum sihirbazına döndürdüğü özet sonuç.
#[derive(Debug, Clone)]
pub struct UpdateCheckResult {
    pub supabase_url: String,
    pub channel: String,
    pub current_version: String,
    pub latest_version: Option<String>,
    pub update_available: bool,
    pub is_mandatory: bool,
    pub title: Option<String>,
    pub release_notes: Option<String>,
    pub reached_server: bool,
    pub status_message: String,
}

/// Kurulum öncesi kaynak/hedef ortam denetimi sonucu.
#[derive(Debug, Clone)]
pub struct EnvironmentCheckReport {
    pub source_exists: bool,
    pub target_writable: bool,
    pub warnings: Vec<String>,
    pub errors: Vec<String>,
}

impl EnvironmentCheckReport {
    /// Kurulumu durduracak kritik bir hata yoksa `true` döner.
    pub fn is_ok(&self) -> bool {
        self.errors.is_empty()
    }
}

/// Aday dizin sırasına göre `supabase_config.json` dosyasını `boost_updater` ile yükler.
/// Hiçbir adayda dosya bulunamazsa `SupabaseConfig::load_default()` varsayılanına düşer.
pub fn load_supabase_config(source_dir: Option<&Path>, target_dir: Option<&Path>) -> SupabaseConfig {
    let mut candidates: Vec<PathBuf> = Vec::with_capacity(5);
    if let Some(target) = target_dir {
        candidates.push(target.join("config").join("supabase_config.json"));
    }
    if let Some(source) = source_dir {
        candidates.push(source.join("config").join("supabase_config.json"));
    }
    candidates.push(PathBuf::from(r"C:\Boost\boost_ide_3\config\supabase_config.json"));
    candidates.push(PathBuf::from("config").join("supabase_config.json"));

    for path in candidates {
        if path.is_file() {
            if let Ok(cfg) = SupabaseConfig::load_from_file(&path) {
                return cfg;
            }
        }
    }

    SupabaseConfig::load_default()
}

/// `boost_updater::SupabaseUpdaterClient` üzerinden aktif kanalın son sürümünü sorgular.
/// Çevrimdışı ortamda veya henüz yayınlanmış sürüm yokken çökmeden açıklayıcı Türkçe durum döner.
pub fn check_supabase_update(
    source_dir: Option<&Path>,
    target_dir: Option<&Path>,
    current_version_override: Option<&str>,
) -> UpdateCheckResult {
    let config = load_supabase_config(source_dir, target_dir);
    let supabase_url = config.normalized_url().to_string();
    let channel = config.channel.clone();
    let current_version = current_version_override
        .unwrap_or(&config.current_version)
        .trim()
        .to_string();

    let client = match SupabaseUpdaterClient::new(config) {
        Ok(c) => c,
        Err(err) => {
            return UpdateCheckResult {
                supabase_url,
                channel,
                current_version,
                latest_version: None,
                update_available: false,
                is_mandatory: false,
                title: None,
                release_notes: None,
                reached_server: false,
                status_message: format!("Supabase güncelleyici istemcisi başlatılamadı: {err}"),
            };
        }
    };

    match client.check_latest_release(&channel) {
        Ok(Some(release)) => {
            let update_available = is_newer(&release.version, &current_version);
            let status_message = if update_available {
                format!(
                    "Yeni sürüm mevcut: v{} (kurulu: v{}). Güncellensinmi?",
                    release.version, current_version
                )
            } else {
                format!(
                    "Boost IDE güncel: v{} (uzak aktif sürüm: v{}).",
                    current_version, release.version
                )
            };
            let notes = if release.release_notes.trim().is_empty() {
                None
            } else {
                Some(release.release_notes)
            };
            let title = if release.title.trim().is_empty() {
                None
            } else {
                Some(release.title)
            };

            UpdateCheckResult {
                supabase_url,
                channel,
                current_version,
                latest_version: Some(release.version),
                update_available,
                is_mandatory: release.is_mandatory,
                title,
                release_notes: notes,
                reached_server: true,
                status_message,
            }
        }
        Ok(None) => UpdateCheckResult {
            supabase_url,
            channel: channel.clone(),
            current_version: current_version.clone(),
            latest_version: None,
            update_available: false,
            is_mandatory: false,
            title: None,
            release_notes: None,
            reached_server: true,
            status_message: format!(
                "Supabase bağlantısı başarılı; '{channel}' kanalında henüz daha yeni aktif sürüm yok (kurulu: v{current_version}). Güncellensinmi? (Hayır — güncel)"
            ),
        },
        Err(err) => UpdateCheckResult {
            supabase_url: supabase_url.clone(),
            channel,
            current_version: current_version.clone(),
            latest_version: None,
            update_available: false,
            is_mandatory: false,
            title: None,
            release_notes: None,
            reached_server: false,
            status_message: format!(
                "Supabase güncelleme kontrolü başarısız ({supabase_url}): {err}. Çevrimdışı devam ediliyor (v{current_version})."
            ),
        },
    }
}

/// Güncelleme kontrol sonucunu kullanıcıya açık Türkçe satırlarla yazdırır.
pub fn print_update_check_result(result: &UpdateCheckResult) {
    println!("--- Boost IDE 3.0 Güncelleme Kontrolü (Supabase) ---");
    println!("  Sunucu        : {}", result.supabase_url);
    println!("  Kanal         : {}", result.channel);
    println!("  Kurulu Sürüm  : v{}", result.current_version);
    if let Some(latest) = &result.latest_version {
        println!("  Uzak Sürüm    : v{latest}");
    }
    if let Some(title) = &result.title {
        println!("  Başlık        : {title}");
    }
    println!(
        "  Bağlantı      : {}",
        if result.reached_server { "çevrimiçi" } else { "çevrimdışı" }
    );
    println!("  Durum         : {}", result.status_message);
    if result.is_mandatory {
        println!("  Önem          : Zorunlu güncelleme");
    }
    if let Some(notes) = &result.release_notes {
        println!("  Sürüm Notları : {notes}");
    }
    if result.update_available {
        println!("  Onay          : Güncellensinmi? (E/H)");
    }
}

/// Kurulum öncesi kaynak klasör varlığını ve hedef klasörün yazılabilirliğini doğrular.
/// `dry_run` açıkken hedef klasör üzerinde hiçbir dosya veya dizin oluşturulmaz.
pub fn check_environment(
    source_dir: &Path,
    target_dir: &Path,
    dry_run: bool,
) -> EnvironmentCheckReport {
    let mut report = EnvironmentCheckReport {
        source_exists: source_dir.is_dir(),
        target_writable: dry_run,
        warnings: Vec::new(),
        errors: Vec::new(),
    };

    if !report.source_exists {
        report.errors.push(format!(
            "Kaynak dağıtım klasörü bulunamadı: {}",
            source_dir.display()
        ));
    }

    if !dry_run {
        match verify_target_writable(target_dir) {
            Ok(()) => report.target_writable = true,
            Err(err) => {
                report.target_writable = false;
                report.errors.push(err);
            }
        }
    }

    if !cfg!(target_arch = "x86_64") {
        report.warnings.push(
            "Hedef sistem x86_64 dışında görünüyor; Windows win-x64 ikilileri uyumlu olmayabilir."
                .to_string(),
        );
    }

    report
}

/// Hedef dizinde geçici bir yoklama (probe) dosyası oluşturup hemen silerek yazma iznini sınar.
fn verify_target_writable(target_dir: &Path) -> Result<(), String> {
    let created_dir = !target_dir.exists();
    if created_dir {
        fs::create_dir_all(target_dir).map_err(|err| {
            format!(
                "Hedef kurulum dizini oluşturulamadı ({}): {err}",
                target_dir.display()
            )
        })?;
    }

    let probe = target_dir.join(format!(".boost_write_probe_{}", std::process::id()));
    let write_res = fs::write(&probe, b"ok");
    let _ = fs::remove_file(&probe);

    if let Err(err) = write_res {
        if created_dir {
            let _ = fs::remove_dir(target_dir);
        }
        return Err(format!(
            "Hedef kurulum dizinine yazma izni yok ({}): {err}",
            target_dir.display()
        ));
    }

    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::sync::atomic::{AtomicU64, Ordering};

    static CFG_TEST_COUNTER: AtomicU64 = AtomicU64::new(0);

    #[test]
    fn supabase_config_dosyadan_okunur() {
        let seq = CFG_TEST_COUNTER.fetch_add(1, Ordering::Relaxed);
        let dir = std::env::temp_dir().join(format!(
            "boost_installer3_cfg_test_{}_{seq}",
            std::process::id()
        ));
        let _ = fs::remove_dir_all(&dir);
        fs::create_dir_all(dir.join("config")).unwrap();

        let cfg_text = r#"{
            "supabase_url": "https://test.supabase.co",
            "publishable_key": "sb_test_key",
            "bucket": "custom-updates",
            "channel": "beta",
            "current_version": "3.0.0"
        }"#;
        fs::write(dir.join("config/supabase_config.json"), cfg_text).unwrap();

        let loaded = load_supabase_config(Some(&dir), None);
        assert_eq!(loaded.supabase_url, "https://test.supabase.co");
        assert_eq!(loaded.bucket, "custom-updates");
        assert_eq!(loaded.channel, "beta");

        let _ = fs::remove_dir_all(&dir);
    }

    #[test]
    fn boost_updater_semver_kontrolu_baglidir() {
        assert!(is_newer("3.1.0", "3.0.0"));
        assert!(!is_newer("3.0.0", "3.0.0"));
        assert!(!is_newer("2.9.9", "3.0.0"));
    }

    #[test]
    fn ortam_denetimi_eksik_kaynak_ve_dry_run_davranisini_dogrular() {
        let seq = CFG_TEST_COUNTER.fetch_add(1, Ordering::Relaxed);
        let base = std::env::temp_dir().join(format!(
            "boost_installer3_env_test_{}_{seq}",
            std::process::id()
        ));
        let _ = fs::remove_dir_all(&base);
        let missing_src = base.join("yok");
        let dry_target = base.join("hedef_yazilmamali");

        let bad = check_environment(&missing_src, &dry_target, true);
        assert!(!bad.is_ok());
        assert!(!dry_target.exists());

        fs::create_dir_all(&missing_src).unwrap();
        let good = check_environment(&missing_src, &dry_target, true);
        assert!(good.is_ok());
        assert!(!dry_target.exists());

        let _ = fs::remove_dir_all(&base);
    }
}
