//! @file    libraries.rs
//! @module  boost_updater::libraries
//! @purpose Topluluk Boost kütüphanesi kayıt defteri (registry): herkesin
//!          kendi kütüphanesini yazıp yüklemesi ve IDE içinde görüp indirmesi.
//!
//! Zorunlu kurallar (hem istemci hem veritabanı CHECK/Trigger ile doğrulanır):
//! 1. Geçerli ve boş olmayan 1 adet `.dll` dosyası (SHA-256 doğrulamalı).
//! 2. Dosya adı tam olarak `README.md` olan 1 dokümantasyon dosyası.
//! 3. Dosya adı tam olarak `rules.txt` olan 1 kural/kullanım dosyası.
//! 4. En az bir kaynak kodu bağlantısı: Boost kaynak kodu linki VEYA C++ kaynak kodu linki (`https://` / `http://`).

use crate::client::{
    compute_file_sha256_and_size, encode_url_component, format_ureq_error,
    stream_response_and_hash, validate_safe_file_name, validate_sha256_hex, AuthSession,
    SupabaseUpdaterClient,
};
use crate::semver::SemVer;
use serde::{Deserialize, Serialize};
use std::fs::{self, File};
use std::path::{Path, PathBuf};

/// `public.boost_libraries` tablosundaki yayınlanmış topluluk kütüphanesi kaydı.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct CommunityLibrary {
    pub id: String,
    pub owner_id: String,
    pub slug: String,
    pub name: String,
    pub version: String,
    #[serde(default)]
    pub summary: String,
    pub author_name: String,
    pub dll_file_name: String,
    pub dll_storage_path: String,
    pub dll_sha256: String,
    pub dll_size_bytes: u64,
    pub readme_file_name: String,
    pub readme_storage_path: String,
    #[serde(default)]
    pub readme_content: String,
    pub rules_file_name: String,
    pub rules_storage_path: String,
    #[serde(default)]
    pub rules_content: String,
    #[serde(default)]
    pub boost_source_url: Option<String>,
    #[serde(default)]
    pub cpp_source_url: Option<String>,
    #[serde(default)]
    pub downloads_count: u64,
    #[serde(default = "default_true")]
    pub is_published: bool,
    #[serde(default)]
    pub created_at: String,
    #[serde(default)]
    pub updated_at: String,
}

fn default_true() -> bool {
    true
}

/// Geliştiricinin IDE kütüphane yükleme alanından doldurduğu ham başvuru verisi.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct LibrarySubmissionInput {
    pub name: String,
    pub slug: String,
    pub version: String,
    pub summary: String,
    pub author_name: String,
    pub dll_path: PathBuf,
    pub readme_path: PathBuf,
    pub rules_path: PathBuf,
    pub boost_source_url: String,
    pub cpp_source_url: String,
}

/// Tüm zorunlu dosya ve URL kurallarından geçmiş, yüklemeye hazır doğrulama çıktısı.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct ValidatedLibrarySubmission {
    pub name: String,
    pub slug: String,
    pub version: String,
    pub summary: String,
    pub author_name: String,
    pub dll_path: PathBuf,
    pub dll_file_name: String,
    pub dll_sha256: String,
    pub dll_size_bytes: u64,
    pub readme_path: PathBuf,
    pub readme_content: String,
    pub rules_path: PathBuf,
    pub rules_content: String,
    pub boost_source_url: Option<String>,
    pub cpp_source_url: Option<String>,
}

/// Türkçe karakterleri ASCII'ye çevirerek veritabanı `slug` kısıtıyla uyumlu ad üretir.
pub fn slugify_library_name(input: &str) -> String {
    let mut out = String::with_capacity(input.len());
    let mut prev_dash = true;
    for ch in input.trim().chars() {
        let mapped = match ch {
            'ç' | 'Ç' => Some('c'),
            'ğ' | 'Ğ' => Some('g'),
            'ı' | 'İ' => Some('i'),
            'ö' | 'Ö' => Some('o'),
            'ş' | 'Ş' => Some('s'),
            'ü' | 'Ü' => Some('u'),
            c if c.is_ascii_alphanumeric() => Some(c.to_ascii_lowercase()),
            '_' => Some('_'),
            _ => None,
        };
        match mapped {
            Some(c) => {
                out.push(c);
                prev_dash = false;
            }
            None if !prev_dash && out.len() < 60 => {
                out.push('-');
                prev_dash = true;
            }
            None => {}
        }
        if out.len() >= 62 {
            break;
        }
    }
    out.trim_matches(|c| c == '-' || c == '_').to_string()
}

/// Verilen metnin geçerli bir `http://` veya `https://` URL'si (ana bilgisayar adı dahil) olup olmadığını denetler.
pub fn is_valid_http_url(raw: &str) -> bool {
    let trimmed = raw.trim();
    let rest = if let Some(r) = trimmed.strip_prefix("https://") {
        r
    } else if let Some(r) = trimmed.strip_prefix("http://") {
        r
    } else {
        return false;
    };
    if rest.is_empty() || trimmed.chars().any(char::is_whitespace) {
        return false;
    }
    let host_port = rest.split(['/', '?', '#']).next().unwrap_or("");
    let host = host_port.split(':').next().unwrap_or("");
    if host.is_empty() || host.starts_with('.') || host.ends_with('.') {
        return false;
    }
    host.eq_ignore_ascii_case("localhost")
        || (host.contains('.') && host.chars().all(|c| c.is_ascii_alphanumeric() || c == '.' || c == '-'))
}

fn validate_http_url(label: &str, raw: &str) -> Result<Option<String>, String> {
    let trimmed = raw.trim();
    if trimmed.is_empty() {
        return Ok(None);
    }
    if !is_valid_http_url(trimmed) {
        return Err(format!(
            "{} geçerli bir 'https://' veya 'http://' alan adı bağlantısı olmalıdır (örnek: https://github.com/kullanici/proje).",
            label
        ));
    }
    Ok(Some(trimmed.to_string()))
}

/// Kütüphane yükleme öncesinde zorunlu `.dll`, `README.md`, `rules.txt` ve kaynak linkini doğrular.
pub fn validate_library_submission(
    input: &LibrarySubmissionInput,
) -> Result<ValidatedLibrarySubmission, String> {
    let name = input.name.trim().to_string();
    if name.chars().count() < 2 || name.chars().count() > 80 {
        return Err("Kütüphane adı 2 ile 80 karakter arasında olmalıdır.".to_string());
    }

    let slug = if input.slug.trim().is_empty() {
        slugify_library_name(&name)
    } else {
        slugify_library_name(&input.slug)
    };
    if slug.len() < 2
        || slug.len() > 63
        || !slug
            .bytes()
            .next()
            .map(|b| b.is_ascii_alphanumeric())
            .unwrap_or(false)
        || !slug
            .bytes()
            .all(|b| b.is_ascii_lowercase() || b.is_ascii_digit() || b == b'-' || b == b'_')
    {
        return Err(format!(
            "Geçersiz kütüphane kimliği (slug): '{}' (yalnızca küçük harf, rakam, '-' ve '_').",
            slug
        ));
    }

    let version = input.version.trim().to_string();
    SemVer::parse(&version)?;

    let summary = input.summary.trim().to_string();
    if summary.chars().count() > 600 {
        return Err("Kütüphane özeti en fazla 600 karakter olabilir.".to_string());
    }

    let author_name = input.author_name.trim().to_string();
    if author_name.chars().count() < 2 || author_name.chars().count() > 80 {
        return Err("Yazar adı 2 ile 80 karakter arasında olmalıdır.".to_string());
    }

    // 1) Zorunlu .dll dosyası doğrulaması.
    if !input.dll_path.is_file() {
        return Err(format!(
            "Zorunlu .dll dosyası bulunamadı: '{}'.",
            input.dll_path.display()
        ));
    }
    let dll_file_name = input
        .dll_path
        .file_name()
        .and_then(|n| n.to_str())
        .ok_or_else(|| "DLL dosya adı geçerli UTF-8 değil.".to_string())?
        .to_string();
    validate_safe_file_name(&dll_file_name)?;
    if !dll_file_name.to_ascii_lowercase().ends_with(".dll") {
        return Err(format!(
            "Kütüphane ikilisi '.dll' uzantılı olmalıdır (verilen: '{}').",
            dll_file_name
        ));
    }
    let (dll_sha256, dll_size_bytes) = compute_file_sha256_and_size(&input.dll_path)?;
    if dll_size_bytes == 0 {
        return Err("Zorunlu .dll dosyası boş (0 bayt) olamaz.".to_string());
    }

    // 2) Zorunlu README.md dosyası doğrulaması.
    if !input.readme_path.is_file() {
        return Err(format!(
            "Zorunlu README.md dosyası bulunamadı: '{}'.",
            input.readme_path.display()
        ));
    }
    let readme_name = input
        .readme_path
        .file_name()
        .and_then(|n| n.to_str())
        .unwrap_or("");
    if !readme_name.eq_ignore_ascii_case("README.md") {
        return Err(format!(
            "Dokümantasyon dosyasının adı tam olarak 'README.md' olmalıdır (verilen: '{}').",
            readme_name
        ));
    }
    let readme_content = fs::read_to_string(&input.readme_path).map_err(|err| {
        format!(
            "README.md okunamadı ('{}'): {}",
            input.readme_path.display(),
            err
        )
    })?;
    if readme_content.trim().chars().count() < 10 {
        return Err("README.md en az 10 karakter açıklama içermelidir.".to_string());
    }

    // 3) Zorunlu rules.txt dosyası doğrulaması.
    if !input.rules_path.is_file() {
        return Err(format!(
            "Zorunlu rules.txt dosyası bulunamadı: '{}'.",
            input.rules_path.display()
        ));
    }
    let rules_name = input
        .rules_path
        .file_name()
        .and_then(|n| n.to_str())
        .unwrap_or("");
    if !rules_name.eq_ignore_ascii_case("rules.txt") {
        return Err(format!(
            "Kural dosyasının adı tam olarak 'rules.txt' olmalıdır (verilen: '{}').",
            rules_name
        ));
    }
    let rules_content = fs::read_to_string(&input.rules_path).map_err(|err| {
        format!(
            "rules.txt okunamadı ('{}'): {}",
            input.rules_path.display(),
            err
        )
    })?;
    if rules_content.trim().chars().count() < 10 {
        return Err("rules.txt en az 10 karakter kullanım/kural bilgisi içermelidir.".to_string());
    }

    // 4) Zorunlu kaynak kodu linki (Boost kaynak kodu VEYA C++ kaynak kodu).
    let boost_source_url = validate_http_url("Boost kaynak kodu linki", &input.boost_source_url)?;
    let cpp_source_url = validate_http_url("C++ kaynak kodu linki", &input.cpp_source_url)?;
    if boost_source_url.is_none() && cpp_source_url.is_none() {
        return Err(
            "Boost kaynak kodu linki veya C++ kaynak kodu linkinden en az biri zorunludur."
                .to_string(),
        );
    }

    Ok(ValidatedLibrarySubmission {
        name,
        slug,
        version,
        summary,
        author_name,
        dll_path: input.dll_path.clone(),
        dll_file_name,
        dll_sha256,
        dll_size_bytes,
        readme_path: input.readme_path.clone(),
        readme_content,
        rules_path: input.rules_path.clone(),
        rules_content,
        boost_source_url,
        cpp_source_url,
    })
}

impl SupabaseUpdaterClient {
    /// Yayınlanmış tüm topluluk kütüphanelerini en yeniden eskiye listeler.
    pub fn list_libraries(&self) -> Result<Vec<CommunityLibrary>, String> {
        let url = format!(
            "{}/rest/v1/boost_libraries?is_published=eq.true&order=created_at.desc",
            self.config.normalized_url()
        );
        let response = self
            .agent
            .get(&url)
            .set("apikey", &self.config.publishable_key)
            .set("Accept", "application/json")
            .call()
            .map_err(|err| format_ureq_error("Topluluk kütüphaneleri sorgusu başarısız", err))?;

        response
            .into_json()
            .map_err(|err| format!("Kütüphane listesi ayrıştırılamadı: {}", err))
    }

    /// Doğrulanan kütüphane paketini (`.dll`, `README.md`, `rules.txt` + kaynak URL)
    /// `boost-libraries` Storage kovasına yükler ve `public.boost_libraries` tablosuna kaydeder.
    pub fn publish_library(
        &self,
        session: &AuthSession,
        input: &LibrarySubmissionInput,
    ) -> Result<CommunityLibrary, String> {
        if session.access_token.trim().is_empty() || session.user_id.trim().is_empty() {
            return Err("Kütüphane yüklemek için önce Supabase hesabıyla giriş yapmalısın.".to_string());
        }

        let validated = validate_library_submission(input)?;
        let bucket = self.config.libraries_bucket.trim();
        let owner_id = session.user_id.trim();
        let prefix = format!("{}/{}/{}", owner_id, validated.slug, validated.version);

        let dll_storage_path = format!("{}/{}", prefix, validated.dll_file_name);
        let readme_storage_path = format!("{}/README.md", prefix);
        let rules_storage_path = format!("{}/rules.txt", prefix);

        // 1) Üç zorunlu dosyayı da akışlı olarak Storage kovasına yükle.
        self.upload_library_file(
            session,
            bucket,
            &dll_storage_path,
            &validated.dll_path,
            "application/octet-stream",
            validated.dll_size_bytes,
        )?;
        let readme_size = fs::metadata(&validated.readme_path)
            .map_err(|e| format!("README.md boyutu okunamadı: {}", e))?
            .len();
        self.upload_library_file(
            session,
            bucket,
            &readme_storage_path,
            &validated.readme_path,
            "text/markdown; charset=utf-8",
            readme_size,
        )?;
        let rules_size = fs::metadata(&validated.rules_path)
            .map_err(|e| format!("rules.txt boyutu okunamadı: {}", e))?
            .len();
        self.upload_library_file(
            session,
            bucket,
            &rules_storage_path,
            &validated.rules_path,
            "text/plain; charset=utf-8",
            rules_size,
        )?;

        // 2) Veritabanı satırını ekle (sunucu trigger'ı 3 dosyanın varlığını ve kaynak linkini doğrular).
        let insert_url = format!("{}/rest/v1/boost_libraries", self.config.normalized_url());
        let bearer = format!("Bearer {}", session.access_token);
        let payload = serde_json::json!({
            "owner_id": owner_id,
            "slug": validated.slug,
            "name": validated.name,
            "version": validated.version,
            "summary": validated.summary,
            "author_name": validated.author_name,
            "dll_file_name": validated.dll_file_name,
            "dll_storage_path": dll_storage_path,
            "dll_sha256": validated.dll_sha256,
            "dll_size_bytes": validated.dll_size_bytes,
            "readme_file_name": "README.md",
            "readme_storage_path": readme_storage_path,
            "readme_content": validated.readme_content,
            "rules_file_name": "rules.txt",
            "rules_storage_path": rules_storage_path,
            "rules_content": validated.rules_content,
            "boost_source_url": validated.boost_source_url,
            "cpp_source_url": validated.cpp_source_url,
            "is_published": true
        });

        let response = self
            .agent
            .post(&insert_url)
            .set("apikey", &self.config.publishable_key)
            .set("Authorization", &bearer)
            .set("Content-Type", "application/json")
            .set("Prefer", "return=representation")
            .send_json(payload)
            .map_err(|err| format_ureq_error("Kütüphane veritabanına kaydedilemedi", err))?;

        let rows: Vec<CommunityLibrary> = response
            .into_json()
            .map_err(|err| format!("Kaydedilen kütüphane yanıtı ayrıştırılamadı: {}", err))?;

        rows.into_iter()
            .next()
            .ok_or_else(|| "Sunucu kütüphane kaydını döndürmedi.".to_string())
    }

    fn upload_library_file(
        &self,
        session: &AuthSession,
        bucket: &str,
        storage_path: &str,
        local_path: &Path,
        content_type: &str,
        size_bytes: u64,
    ) -> Result<(), String> {
        let encoded_bucket = encode_url_component(bucket);
        let encoded_path = storage_path
            .trim_start_matches('/')
            .split('/')
            .map(encode_url_component)
            .collect::<Vec<_>>()
            .join("/");
        let upload_url = format!(
            "{}/storage/v1/object/{}/{}",
            self.config.normalized_url(),
            encoded_bucket,
            encoded_path
        );
        let file = File::open(local_path).map_err(|err| {
            format!(
                "Yükleme dosyası açılamadı ('{}'): {}",
                local_path.display(),
                err
            )
        })?;
        let bearer = format!("Bearer {}", session.access_token);
        self.agent
            .post(&upload_url)
            .set("apikey", &self.config.publishable_key)
            .set("Authorization", &bearer)
            .set("x-upsert", "true")
            .set("Content-Type", content_type)
            .set("Content-Length", &size_bytes.to_string())
            .send(file)
            .map_err(|err| {
                format_ureq_error(
                    &format!("Kütüphane dosyası yüklenemedi ('{}')", storage_path),
                    err,
                )
            })?;
        Ok(())
    }

    /// Topluluk kütüphanesinin `.dll` (SHA-256 doğrulamalı), `README.md`, `rules.txt`
    /// ve `library_manifest.json` dosyalarını `dest_root/<slug>/` dizinine indirir.
    pub fn download_library(
        &self,
        lib: &CommunityLibrary,
        dest_root: &Path,
        session: Option<&AuthSession>,
    ) -> Result<PathBuf, String> {
        validate_safe_file_name(&lib.slug)?;
        validate_safe_file_name(&lib.dll_file_name)?;
        validate_sha256_hex(&lib.dll_sha256)?;

        let lib_dir = dest_root.join(&lib.slug);
        fs::create_dir_all(&lib_dir).map_err(|err| {
            format!(
                "Kütüphane klasörü oluşturulamadı ('{}'): {}",
                lib_dir.display(),
                err
            )
        })?;

        // 1) DLL dosyasını SHA-256 doğrulamalı indir.
        let encoded_dll = lib
            .dll_storage_path
            .trim_start_matches('/')
            .split('/')
            .map(encode_url_component)
            .collect::<Vec<_>>()
            .join("/");
        let dll_url = self.config.public_library_object_url(&encoded_dll);
        let response = self
            .agent
            .get(&dll_url)
            .call()
            .map_err(|err| format_ureq_error("Kütüphane DLL indirilemedi", err))?;

        let dll_part = lib_dir.join(format!("{}.part", lib.dll_file_name));
        let dll_final = lib_dir.join(&lib.dll_file_name);
        let (actual_sha, actual_size) = stream_response_and_hash(response.into_reader(), &dll_part)?;
        if actual_size != lib.dll_size_bytes || !actual_sha.eq_ignore_ascii_case(&lib.dll_sha256) {
            let _ = fs::remove_file(&dll_part);
            return Err(format!(
                "Kütüphane DLL bütünlük doğrulaması başarısız ('{}').",
                lib.dll_file_name
            ));
        }
        if dll_final.exists() {
            let _ = fs::remove_file(&dll_final);
        }
        fs::rename(&dll_part, &dll_final).map_err(|err| {
            format!("İndirilen DLL yerine taşınamadı ('{}'): {}", dll_final.display(), err)
        })?;

        // 2) README.md ve rules.txt dosyalarını indir (yalnızca dolu ise DB içeriğini yedek olarak kullan).
        let readme_path = lib_dir.join("README.md");
        if let Err(storage_err) = self.download_public_library_text(&lib.readme_storage_path, &readme_path) {
            if lib.readme_content.trim().is_empty() {
                return Err(format!("README.md indirilemedi ve yedek içerik boş: {}", storage_err));
            }
            fs::write(&readme_path, &lib.readme_content)
                .map_err(|e| format!("README.md yazılamadı: {}", e))?;
        }
        let rules_path = lib_dir.join("rules.txt");
        if let Err(storage_err) = self.download_public_library_text(&lib.rules_storage_path, &rules_path) {
            if lib.rules_content.trim().is_empty() {
                return Err(format!("rules.txt indirilemedi ve yedek içerik boş: {}", storage_err));
            }
            fs::write(&rules_path, &lib.rules_content)
                .map_err(|e| format!("rules.txt yazılamadı: {}", e))?;
        }

        // 3) Kaynak kodu bağlantılarıyla birlikte yerel manifest yaz.
        let manifest = serde_json::json!({
            "id": lib.id,
            "slug": lib.slug,
            "name": lib.name,
            "version": lib.version,
            "author_name": lib.author_name,
            "dll_file_name": lib.dll_file_name,
            "dll_sha256": lib.dll_sha256,
            "boost_source_url": lib.boost_source_url,
            "cpp_source_url": lib.cpp_source_url
        });
        let manifest_json = serde_json::to_string_pretty(&manifest)
            .map_err(|e| format!("Manifest JSON üretilemedi: {}", e))?;
        fs::write(lib_dir.join("library_manifest.json"), manifest_json)
            .map_err(|e| format!("library_manifest.json yazılamadı: {}", e))?;

        // 4) İndirme sayacını artırmak için olay satırı ekle (hata durumunda kurulumu bozmaz).
        let dl_url = format!("{}/rest/v1/boost_library_downloads", self.config.normalized_url());
        let mut req = self
            .agent
            .post(&dl_url)
            .set("apikey", &self.config.publishable_key)
            .set("Content-Type", "application/json")
            .set("Prefer", "return=minimal");
        let mut dl_body = serde_json::json!({ "library_id": lib.id });
        if let Some(s) = session {
            req = req.set("Authorization", &format!("Bearer {}", s.access_token));
            dl_body["downloader_id"] = serde_json::Value::String(s.user_id.clone());
        }
        let _ = req.send_json(dl_body);

        Ok(lib_dir)
    }

    fn download_public_library_text(&self, storage_path: &str, dest: &Path) -> Result<(), String> {
        let encoded = storage_path
            .trim_start_matches('/')
            .split('/')
            .map(encode_url_component)
            .collect::<Vec<_>>()
            .join("/");
        let url = self.config.public_library_object_url(&encoded);
        let response = self
            .agent
            .get(&url)
            .call()
            .map_err(|err| format_ureq_error("Metin dosyası indirilemedi", err))?;
        let text = response
            .into_string()
            .map_err(|err| format!("Metin içeriği okunamadı: {}", err))?;
        fs::write(dest, text).map_err(|err| format!("Dosya diske yazılamadı: {}", err))
    }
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
            "boost_lib_test_{}_{}_{}_{}",
            label,
            std::process::id(),
            nanos,
            seq
        ));
        fs::create_dir_all(&dir).expect("Geçici klasör oluşturulmalı");
        dir
    }

    #[test]
    fn slugify_handles_turkish_characters() {
        assert_eq!(slugify_library_name("Türkçe Grafik Kütüphanesi!"), "turkce-grafik-kutuphanesi");
        assert_eq!(slugify_library_name("boost_math_2d"), "boost_math_2d");
    }

    #[test]
    fn validate_library_enforces_all_required_files_and_source_links() {
        let dir = temp_dir("valid");
        let dll = dir.join("sample_lib.dll");
        let readme = dir.join("README.md");
        let rules = dir.join("rules.txt");
        fs::write(&dll, b"MZ-TEST-DLL-CONTENT").unwrap();
        fs::write(&readme, "# Sample Lib\nBu bir test README dosyasıdır.").unwrap();
        fs::write(&rules, "Kural 1: Güvenli C-ABI kullanın.").unwrap();

        let valid = LibrarySubmissionInput {
            name: "Örnek Kütüphane".to_string(),
            slug: String::new(),
            version: "1.0.0".to_string(),
            summary: "Test amaçlı Boost kütüphanesi".to_string(),
            author_name: "Burak".to_string(),
            dll_path: dll.clone(),
            readme_path: readme.clone(),
            rules_path: rules.clone(),
            boost_source_url: "https://github.com/burakdevv/boost-sample".to_string(),
            cpp_source_url: String::new(),
        };
        let ok = validate_library_submission(&valid).expect("Geçerli başvuru onaylanmalı");
        assert_eq!(ok.slug, "ornek-kutuphane");
        assert_eq!(ok.dll_sha256.len(), 64);

        // Kaynak linki yoksa reddedilmeli.
        let mut no_links = valid.clone();
        no_links.boost_source_url.clear();
        no_links.cpp_source_url.clear();
        assert!(validate_library_submission(&no_links).is_err());

        // Yalnızca C++ linki varsa kabul edilmeli.
        let mut only_cpp = valid.clone();
        only_cpp.boost_source_url.clear();
        only_cpp.cpp_source_url = "https://github.com/burakdevv/cpp-sample".to_string();
        assert!(validate_library_submission(&only_cpp).is_ok());

        // README.md adı yanlışsa reddedilmeli.
        let bad_readme = dir.join("READ.md");
        fs::write(&bad_readme, "# Yanlis adli readme icerigi").unwrap();
        let mut wrong_readme = valid.clone();
        wrong_readme.readme_path = bad_readme;
        assert!(validate_library_submission(&wrong_readme).is_err());

        // rules.txt adı yanlışsa reddedilmeli.
        let bad_rules = dir.join("kural.txt");
        fs::write(&bad_rules, "Yanlis adli kural dosyasi icerigi").unwrap();
        let mut wrong_rules = valid.clone();
        wrong_rules.rules_path = bad_rules;
        assert!(validate_library_submission(&wrong_rules).is_err());

        // .dll dışı dosya reddedilmeli.
        let bad_dll = dir.join("sample.exe");
        fs::write(&bad_dll, b"MZ-NOT-A-DLL").unwrap();
        let mut wrong_dll = valid.clone();
        wrong_dll.dll_path = bad_dll;
        assert!(validate_library_submission(&wrong_dll).is_err());

        // Boş veya alan adı olmayan URL reddedilmeli.
        let mut bare_url = valid.clone();
        bare_url.boost_source_url = "https://".to_string();
        bare_url.cpp_source_url.clear();
        assert!(validate_library_submission(&bare_url).is_err());

        let mut spaces_url = valid.clone();
        spaces_url.boost_source_url = "https://github.com/my repo".to_string();
        spaces_url.cpp_source_url.clear();
        assert!(validate_library_submission(&spaces_url).is_err());

        assert!(is_valid_http_url("https://github.com/burakdevv/Boost-IDE-3.0"));
        assert!(is_valid_http_url("http://localhost:8080/repo"));
        assert!(!is_valid_http_url("https://"));
        assert!(!is_valid_http_url("https://nodot"));
        assert!(!is_valid_http_url("ftp://github.com/a/b"));

        // Boş DLL reddedilmeli.
        let empty_dll = dir.join("empty.dll");
        fs::write(&empty_dll, b"").unwrap();
        let mut zero_dll = valid;
        zero_dll.dll_path = empty_dll;
        assert!(validate_library_submission(&zero_dll).is_err());

        let _ = fs::remove_dir_all(&dir);
    }
}
