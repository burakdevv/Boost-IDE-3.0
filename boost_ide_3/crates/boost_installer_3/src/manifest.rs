//! @file    manifest.rs
//! @module  BoostInstaller3.Manifest
//! @purpose Kurulum envanterini (`install_manifest.json`) üretir, atomik olarak yazar,
//!          SHA-256 bütünlük özetlerini akışlı (streaming) hesaplar ve dosya yolu
//!          güvenliğini (path traversal koruması) doğrular.

use serde::{Deserialize, Serialize};
use sha2::{Digest, Sha256};
use std::fs::{self, File};
use std::io::{self, Read, Write};
use std::path::{Component, Path, PathBuf};
use std::time::{SystemTime, UNIX_EPOCH};

/// Kurulum aracının ve üretilen manifestin sabit ürün sürümü.
pub const INSTALLER_VERSION: &str = "3.0.0";
/// Manifest dosyasının hedef kurulum dizinindeki standart adı.
pub const MANIFEST_FILE_NAME: &str = "install_manifest.json";
/// Ürün başlığı (manifest ve arayüz çıktılarında tek kaynak).
pub const PRODUCT_NAME: &str = "Boost IDE 3.0";
/// Büyük .exe/.dll dosyalarını düşük bellek tüketimiyle okumak için 64 KB akış tamponu.
const HASH_CHUNK_BYTES: usize = 64 * 1024;

/// Kurulum manifesti içinde tek bir dosyanın bütünlük ve köken kaydını tutar.
/// Sahiplik: Tüm alanlar değer tipindedir (`Clone`, `Eq`); iş parçacıkları arası güvenle taşınır.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct InstalledFileEntry {
    /// Kurulum kök dizinine göre POSIX (`/`) ayraçlı göreli yol.
    pub relative_path: String,
    /// Dosyanın ait olduğu kurulum bileşeni (`ide`, `win`, `security`, vb.).
    pub component: String,
    /// Dosyanın bayt cinsinden gerçek boyutu.
    pub size_bytes: u64,
    /// Dosyanın küçük harf onaltılık (lowercase hex) SHA-256 özeti (64 karakter).
    pub sha256: String,
}

/// Hedef dizine yazılan `install_manifest.json` kök veri sözleşmesi.
/// Kaldırma (`--uninstall`) ve bütünlük denetimi bu kaydı temel alır.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct InstallManifest {
    pub product: String,
    pub version: String,
    /// Kurulumun tamamlandığı Unix zaman damgası (saniye).
    pub installed_at_unix: u64,
    /// Kurulumun tamamlandığı UTC ISO-8601 tarih/saat dizgesi.
    pub installed_at_iso: String,
    pub source_dir: String,
    pub target_dir: String,
    pub components: Vec<String>,
    pub total_files: usize,
    pub total_bytes: u64,
    pub files: Vec<InstalledFileEntry>,
}

/// Kurulum sonrası veya doğrulama sırasında tespit edilen tekil SHA-256 uyuşmazlığı.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct HashMismatch {
    pub relative_path: String,
    pub expected_sha256: String,
    pub actual_sha256: String,
}

/// `verify_manifest` çağrısının ayrıntılı bütünlük doğrulama raporu.
#[derive(Debug, Clone, Default, PartialEq, Eq)]
pub struct VerificationReport {
    pub checked_files: usize,
    pub matched_files: usize,
    pub missing_files: Vec<String>,
    pub mismatched_files: Vec<HashMismatch>,
    pub invalid_paths: Vec<String>,
}

impl VerificationReport {
    /// Tüm dosyalar mevcut, geçerli ve SHA-256 özetleri birebir eşleşiyorsa `true` döner.
    pub fn is_ok(&self) -> bool {
        self.missing_files.is_empty()
            && self.mismatched_files.is_empty()
            && self.invalid_paths.is_empty()
            && self.checked_files == self.matched_files
    }
}

/// Verilen dosyadan 64 KB bloklar halinde okuyarak SHA-256 özetini ve bayt boyutunu hesaplar.
/// Büyük ikililerin (binary) tamamını RAM'e yüklememek için akışlı (streaming) okuma kullanılır.
pub fn compute_file_sha256(path: &Path) -> io::Result<(String, u64)> {
    let mut file = File::open(path)?;
    let mut hasher = Sha256::new();
    let mut buffer = vec![0u8; HASH_CHUNK_BYTES];
    let mut total_bytes: u64 = 0;

    loop {
        let read_count = file.read(&mut buffer)?;
        if read_count == 0 {
            break;
        }
        hasher.update(&buffer[..read_count]);
        total_bytes = total_bytes.saturating_add(read_count as u64);
    }

    let digest = hasher.finalize();
    Ok((hex::encode(digest), total_bytes))
}

/// Sistem saatinden güncel Unix zaman damgasını saniye cinsinden döndürür.
pub fn current_unix_timestamp() -> u64 {
    SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .map(|d| d.as_secs())
        .unwrap_or(0)
}

/// Unix saniye damgasını harici tarih kütüphanesi eklemeden UTC ISO-8601 biçimine çevirir.
/// Howard Hinnant'ın kesin Gregoryen takvim dönüşüm algoritmasını kullanır.
pub fn unix_to_iso8601(unix_secs: u64) -> String {
    let days = (unix_secs / 86_400) as i64;
    let secs_of_day = unix_secs % 86_400;
    let hour = secs_of_day / 3_600;
    let minute = (secs_of_day % 3_600) / 60;
    let second = secs_of_day % 60;

    // 1970-01-01 gün ofsetini 0000-03-01 tabanlı sivil döneme kaydırır.
    let z = days + 719_468;
    let era = if z >= 0 { z } else { z - 146_096 } / 146_097;
    let doe = (z - era * 146_097) as u64; // [0, 146096]
    let yoe = (doe - doe / 1_460 + doe / 36_524 - doe / 146_096) / 365; // [0, 399]
    let mut year = yoe as i64 + era * 400;
    let doy = doe - (365 * yoe + yoe / 4 - yoe / 100); // [0, 365]
    let mp = (5 * doy + 2) / 153; // [0, 11]
    let day = doy - (153 * mp + 2) / 5 + 1; // [1, 31]
    let month = if mp < 10 { mp + 3 } else { mp - 9 }; // [1, 12]
    if month <= 2 {
        year += 1;
    }

    format!(
        "{year:04}-{month:02}-{day:02}T{hour:02}:{minute:02}:{second:02}Z"
    )
}

/// Göreli dosya yolunu POSIX (`/`) biçimine getirir ve dizin kaçışını (`..`) engeller.
/// Kaldırma (`--uninstall`) sırasında kurulum klasörü dışındaki dosyaların silinmesini önler.
pub fn normalize_relative_path(raw: &str) -> Result<String, String> {
    let trimmed = raw.trim();
    if trimmed.is_empty() {
        return Err("Boş göreli dosya yolu kabul edilemez.".to_string());
    }

    let unified = trimmed.replace('\\', "/");
    if unified.starts_with('/') {
        return Err(format!("Mutlak yol kullanılamaz: {raw}"));
    }

    // Windows sürücü ön ekini (ör. "C:/...") path bileşen ayrıştırmasından önce yakala.
    let bytes = unified.as_bytes();
    if bytes.len() >= 2 && bytes[0].is_ascii_alphabetic() && bytes[1] == b':' {
        return Err(format!("Sürücü köklü mutlak yol kullanılamaz: {raw}"));
    }

    let mut clean_parts: Vec<&str> = Vec::new();
    for part in unified.split('/') {
        match part {
            "" | "." => continue,
            ".." => {
                return Err(format!(
                    "Güvenlik ihlali: Göreli yol üst dizine çıkamaz ('..'): {raw}"
                ));
            }
            segment => clean_parts.push(segment),
        }
    }

    if clean_parts.is_empty() {
        return Err(format!("Geçerli dosya bileşeni bulunamadı: {raw}"));
    }

    Ok(clean_parts.join("/"))
}

/// Kök dizin altında güvenli şekilde birleştirilmiş tam dosya yolunu döndürür.
/// Hem metin tabanlı hem `std::path::Component` tabanlı çift katmanlı doğrulama uygular.
pub fn safe_join_under_root(root: &Path, relative_path: &str) -> Result<PathBuf, String> {
    let normalized = normalize_relative_path(relative_path)?;
    let mut joined = root.to_path_buf();

    for component in Path::new(&normalized).components() {
        match component {
            Component::Normal(segment) => joined.push(segment),
            _ => {
                return Err(format!(
                    "Güvenlik ihlali: Geçersiz yol bileşeni reddedildi: {relative_path}"
                ));
            }
        }
    }

    Ok(joined)
}

/// Kurulan `(göreli_yol, bileşen_adı)` listesinden gerçek SHA-256 özetli manifest oluşturur.
/// Sonuç deterministik karşılaştırma ve sürüm farkı kontrolü için `relative_path` göre sıralanır.
pub fn build_manifest(
    source_dir: &Path,
    target_dir: &Path,
    components: &[String],
    installed_items: &[(String, String)],
) -> Result<InstallManifest, String> {
    let mut entries: Vec<InstalledFileEntry> = Vec::with_capacity(installed_items.len());
    let mut total_bytes: u64 = 0;

    for (raw_rel, component_name) in installed_items {
        let normalized_rel = normalize_relative_path(raw_rel)?;
        let full_path = safe_join_under_root(target_dir, &normalized_rel)?;
        let (sha256, size_bytes) = compute_file_sha256(&full_path).map_err(|err| {
            format!(
                "SHA-256 hesaplanamadı ({}): {err}",
                full_path.display()
            )
        })?;

        total_bytes = total_bytes.saturating_add(size_bytes);
        entries.push(InstalledFileEntry {
            relative_path: normalized_rel,
            component: component_name.clone(),
            size_bytes,
            sha256,
        });
    }

    entries.sort_by(|a, b| a.relative_path.cmp(&b.relative_path));

    let installed_at_unix = current_unix_timestamp();
    let installed_at_iso = unix_to_iso8601(installed_at_unix);

    Ok(InstallManifest {
        product: PRODUCT_NAME.to_string(),
        version: INSTALLER_VERSION.to_string(),
        installed_at_unix,
        installed_at_iso,
        source_dir: source_dir.display().to_string(),
        target_dir: target_dir.display().to_string(),
        components: components.to_vec(),
        total_files: entries.len(),
        total_bytes,
        files: entries,
    })
}

/// Manifesti önce geçici `.tmp` dosyasına yazıp diske zorlayarak (sync) atomik şekilde taşır.
/// Böylece elektrik kesintisi veya yarım yazma durumunda bozuk `install_manifest.json` oluşmaz.
pub fn write_manifest_atomic(
    target_dir: &Path,
    manifest: &InstallManifest,
) -> Result<PathBuf, String> {
    fs::create_dir_all(target_dir).map_err(|err| {
        format!(
            "Hedef dizin oluşturulamadı ({}): {err}",
            target_dir.display()
        )
    })?;

    let final_path = target_dir.join(MANIFEST_FILE_NAME);
    let temp_path = target_dir.join(format!("{MANIFEST_FILE_NAME}.tmp"));

    let json = serde_json::to_string_pretty(manifest)
        .map_err(|err| format!("Manifest JSON serileştirilemedi: {err}"))?;

    let mut file = File::create(&temp_path).map_err(|err| {
        format!(
            "Geçici manifest dosyası oluşturulamadı ({}): {err}",
            temp_path.display()
        )
    })?;

    if let Err(err) = file
        .write_all(json.as_bytes())
        .and_then(|()| file.write_all(b"\n"))
        .and_then(|()| file.sync_all())
    {
        drop(file);
        let _ = fs::remove_file(&temp_path);
        return Err(format!("Manifest diske yazılamadı: {err}"));
    }
    drop(file);

    // Windows üzerinde `rename` hedef dosya mevcutsa bazen hata verir; önce eskiyi kaldır.
    if final_path.exists() {
        fs::remove_file(&final_path).map_err(|err| {
            let _ = fs::remove_file(&temp_path);
            format!(
                "Mevcut manifest güncellenmek üzere kaldırılamadı ({}): {err}",
                final_path.display()
            )
        })?;
    }

    fs::rename(&temp_path, &final_path).map_err(|err| {
        let _ = fs::remove_file(&temp_path);
        format!(
            "Geçici manifest nihai konuma taşınamadı ({}): {err}",
            final_path.display()
        )
    })?;

    Ok(final_path)
}

/// Hedef dizindeki `install_manifest.json` dosyasını okur ve yapısal olarak ayrıştırır.
pub fn read_manifest(target_dir: &Path) -> Result<InstallManifest, String> {
    let manifest_path = target_dir.join(MANIFEST_FILE_NAME);
    let content = fs::read_to_string(&manifest_path).map_err(|err| {
        format!(
            "Kurulum manifesti okunamadı ({}): {err}",
            manifest_path.display()
        )
    })?;

    serde_json::from_str::<InstallManifest>(&content).map_err(|err| {
        format!(
            "Kurulum manifesti geçersiz JSON biçiminde ({}): {err}",
            manifest_path.display()
        )
    })
}

/// Diskteki her dosyanın manifestteki SHA-256 özetiyle birebir eşleştiğini doğrular.
pub fn verify_manifest(target_dir: &Path, manifest: &InstallManifest) -> VerificationReport {
    let mut report = VerificationReport {
        checked_files: manifest.files.len(),
        ..VerificationReport::default()
    };

    for entry in &manifest.files {
        let full_path = match safe_join_under_root(target_dir, &entry.relative_path) {
            Ok(path) => path,
            Err(_) => {
                report.invalid_paths.push(entry.relative_path.clone());
                continue;
            }
        };

        if !full_path.is_file() {
            report.missing_files.push(entry.relative_path.clone());
            continue;
        }

        match compute_file_sha256(&full_path) {
            Ok((actual_hash, _)) if actual_hash.eq_ignore_ascii_case(&entry.sha256) => {
                report.matched_files += 1;
            }
            Ok((actual_hash, _)) => {
                report.mismatched_files.push(HashMismatch {
                    relative_path: entry.relative_path.clone(),
                    expected_sha256: entry.sha256.clone(),
                    actual_sha256: actual_hash,
                });
            }
            Err(_) => {
                report.missing_files.push(entry.relative_path.clone());
            }
        }
    }

    report
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::sync::atomic::{AtomicU64, Ordering};

    static TEST_COUNTER: AtomicU64 = AtomicU64::new(0);

    fn make_temp_dir(label: &str) -> PathBuf {
        let seq = TEST_COUNTER.fetch_add(1, Ordering::Relaxed);
        let dir = std::env::temp_dir().join(format!(
            "boost_installer3_manifest_test_{label}_{}_{seq}",
            std::process::id()
        ));
        let _ = fs::remove_dir_all(&dir);
        fs::create_dir_all(&dir).expect("geçici test dizini oluşturulmalı");
        dir
    }

    #[test]
    fn sha256_bilinen_vektorleri_dogrular() {
        let dir = make_temp_dir("sha256");

        let empty_path = dir.join("empty.bin");
        fs::write(&empty_path, b"").expect("boş dosya yazılmalı");
        let (empty_hash, empty_size) =
            compute_file_sha256(&empty_path).expect("boş dosya özeti alınmalı");
        assert_eq!(empty_size, 0);
        assert_eq!(
            empty_hash,
            "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"
        );

        let abc_path = dir.join("abc.txt");
        fs::write(&abc_path, b"abc").expect("abc dosyası yazılmalı");
        let (abc_hash, abc_size) =
            compute_file_sha256(&abc_path).expect("abc özeti alınmalı");
        assert_eq!(abc_size, 3);
        assert_eq!(
            abc_hash,
            "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"
        );

        // Birden fazla 64 KB akış bloğunu kapsayan dosya doğrulaması.
        let big_path = dir.join("big.bin");
        let payload = vec![0x5Au8; HASH_CHUNK_BYTES * 2 + 137];
        fs::write(&big_path, &payload).expect("büyük dosya yazılmalı");
        let (big_hash, big_size) =
            compute_file_sha256(&big_path).expect("büyük dosya özeti alınmalı");
        assert_eq!(big_size, payload.len() as u64);
        assert_eq!(big_hash.len(), 64);

        let _ = fs::remove_dir_all(&dir);
    }

    #[test]
    fn iso8601_donusumu_epoch_ve_sabit_tarihte_dogrudur() {
        assert_eq!(unix_to_iso8601(0), "1970-01-01T00:00:00Z");
        assert_eq!(unix_to_iso8601(1_704_067_200), "2024-01-01T00:00:00Z");
        assert_eq!(unix_to_iso8601(1_735_689_600 + 3_661), "2025-01-01T01:01:01Z");
    }

    #[test]
    fn goreli_yol_normalizasyonu_ve_traversal_engeli_calisir() {
        assert_eq!(
            normalize_relative_path(r"resources\cursors\boost_default.cur").unwrap(),
            "resources/cursors/boost_default.cur"
        );
        assert!(normalize_relative_path("../escape.dll").is_err());
        assert!(normalize_relative_path("resources/../../escape.dll").is_err());
        assert!(normalize_relative_path(r"C:\Windows\System32\cmd.exe").is_err());
        assert!(normalize_relative_path("/etc/passwd").is_err());
        assert!(normalize_relative_path("").is_err());
    }

    #[test]
    fn manifest_uretim_yazma_okuma_ve_bozulma_tespiti_calisir() {
        let dir = make_temp_dir("roundtrip");
        let src_dir = dir.join("src");
        let target_dir = dir.join("target");
        fs::create_dir_all(target_dir.join("config")).expect("config dizini oluşturulmalı");

        fs::write(target_dir.join("BoostIDE-3.0.exe"), b"MZ-BOOST-IDE-3").unwrap();
        fs::write(
            target_dir.join("config/supabase_config.json"),
            br#"{"current_version":"3.0.0"}"#,
        )
        .unwrap();

        let items = vec![
            ("config\\supabase_config.json".to_string(), "updater".to_string()),
            ("BoostIDE-3.0.exe".to_string(), "ide".to_string()),
        ];
        let components = vec!["ide".to_string(), "updater".to_string()];

        let manifest = build_manifest(&src_dir, &target_dir, &components, &items)
            .expect("manifest üretilmeli");
        assert_eq!(manifest.version, "3.0.0");
        assert_eq!(manifest.total_files, 2);
        // Sıralama deterministik olmalı.
        assert_eq!(manifest.files[0].relative_path, "BoostIDE-3.0.exe");
        assert_eq!(manifest.files[1].relative_path, "config/supabase_config.json");

        let manifest_path =
            write_manifest_atomic(&target_dir, &manifest).expect("manifest yazılmalı");
        assert!(manifest_path.is_file());

        let loaded = read_manifest(&target_dir).expect("manifest okunmalı");
        assert_eq!(loaded, manifest);

        let clean_report = verify_manifest(&target_dir, &loaded);
        assert!(clean_report.is_ok());

        // Bozulma (tamper) ve eksik dosya algılaması.
        fs::write(target_dir.join("BoostIDE-3.0.exe"), b"MZ-BOZULDU").unwrap();
        fs::remove_file(target_dir.join("config/supabase_config.json")).unwrap();
        let bad_report = verify_manifest(&target_dir, &loaded);
        assert!(!bad_report.is_ok());
        assert_eq!(bad_report.mismatched_files.len(), 1);
        assert_eq!(bad_report.mismatched_files[0].relative_path, "BoostIDE-3.0.exe");
        assert_eq!(bad_report.missing_files, vec!["config/supabase_config.json"]);

        let _ = fs::remove_dir_all(&dir);
    }
}
