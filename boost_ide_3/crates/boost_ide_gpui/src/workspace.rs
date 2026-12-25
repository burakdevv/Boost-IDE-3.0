//! # workspace.rs — Proje Dosya Sistemi, Outline Çıkarıcı ve Durum Denetleyici
//!
//! @file    workspace.rs
//! @module  Infrastructure.Workspace
//! @purpose `C:\Boost\yeni_proje` (yedek olarak `C:\Boost\tests`) dizinindeki
//!          gerçek Boost proje dosyalarını yükler, dosya okuma/yazma/oluşturma
//!          işlemlerini yürütür, outline sembollerini (`screen`, `panel`, `button`,
//!          `task`, `when`, `buffer`, `shader`) çıkarır ve güvenlik DLL'leri ile
//!          `cmp.exe` derleyicisinin disk üzerindeki durumunu doğrular.

use std::fs;
use std::path::{Path, PathBuf};

pub use boost_updater::SupabaseConfig;

/// Desteklenen varsayılan proje kökü (öncelikli).
pub const DEFAULT_PROJECT_ROOT: &str = r"C:\Boost\yeni_proje";
/// Birincil dizin bulunamazsa kullanılacak yedek proje kökü.
pub const FALLBACK_PROJECT_ROOT: &str = r"C:\Boost\tests";

/// Gezgin (Explorer) panelinde gösterilen tekil dosya kaydı.
#[derive(Debug, Clone)]
pub struct WorkspaceFile {
    /// Dosyanın görünen kısa adı (`yeni.bst` vb.).
    pub name: String,
    /// Küçük harf dosya uzantısı (`bst`, `bsd`, `bsa`, `exe`, `dll`, `bib`...).
    pub extension: String,
    /// Disk üzerindeki tam yol.
    pub path: PathBuf,
    /// Byte cinsinden dosya boyutu.
    pub size_bytes: u64,
    /// Dosyanın editörde metin olarak açılıp açılamayacağı.
    pub is_text: bool,
}

/// Sağ denetçi (Inspector) panelinde gösterilen yapısal sembol kaydı.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct OutlineSymbol {
    /// Sembol türü (`screen`, `panel`, `button`, `task`, `when`, `buffer`, `shader`).
    pub kind: &'static str,
    /// Kaynak kodda çıkarılan ad veya özet ifade.
    pub name: String,
    /// 1-tabanlı satır numarası.
    pub line: usize,
}

/// Güvenlik ve çalışma zamanı DLL durum bilgisi.
#[derive(Debug, Clone)]
pub struct DllStatus {
    /// DLL dosya adı (`security32.dll`, `security64.dll`, `windows32-cw2-boost.dll`).
    pub name: &'static str,
    /// Diskte bulunup bulunmadığı.
    pub present: bool,
    /// Bulunduysa tam yol.
    #[allow(dead_code)]
    pub found_path: Option<PathBuf>,
    /// Bulunduysa byte boyutu.
    pub size_bytes: u64,
}

/// Supabase güncelleme sunucusu yapılandırma özeti artık doğrudan
/// `boost_updater::SupabaseConfig` üzerinden yeniden dışa aktarılır.

/// Proje çalışma alanı yükleme sonucu.
#[derive(Debug, Clone)]
pub struct Workspace {
    /// Aktif proje kök dizini.
    pub root: PathBuf,
    /// Dizindeki sıralı dosyalar (önce kaynaklar, sonra ikili çıktılar).
    pub files: Vec<WorkspaceFile>,
    /// Tespit edilen `cmp.exe` derleyici yolu.
    pub compiler_path: Option<PathBuf>,
    /// Tespit edilen `BCFMLZU.ini` yolu.
    pub bcfmlzu_ini_path: Option<PathBuf>,
    /// Güvenlik DLL'lerinin anlık disk durumu.
    pub security_dlls: Vec<DllStatus>,
    /// Supabase yapılandırması.
    pub supabase_config: SupabaseConfig,
}

impl Workspace {
    /// Varsayılan öncelik sırasıyla gerçek proje klasörünü yükler.
    pub fn load_default() -> Self {
        let root = if Path::new(DEFAULT_PROJECT_ROOT).is_dir() {
            PathBuf::from(DEFAULT_PROJECT_ROOT)
        } else if Path::new(FALLBACK_PROJECT_ROOT).is_dir() {
            PathBuf::from(FALLBACK_PROJECT_ROOT)
        } else {
            std::env::current_dir().unwrap_or_else(|_| PathBuf::from("."))
        };
        Self::load_from(root)
    }

    /// Belirtilen kök dizinden çalışma alanını tarar.
    pub fn load_from(root: PathBuf) -> Self {
        let files = scan_workspace_files(&root);
        let compiler_path = find_compiler_path();
        let bcfmlzu_ini_path = find_bcfmlzu_ini(&root);
        let security_dlls = inspect_security_dlls(&root);
        let supabase_config = load_supabase_config();
        Self {
            root,
            files,
            compiler_path,
            bcfmlzu_ini_path,
            security_dlls,
            supabase_config,
        }
    }

    /// Dosya listesi ile güvenlik DLL durumlarını yeniden tarar.
    pub fn refresh(&mut self) {
        self.files = scan_workspace_files(&self.root);
        self.compiler_path = find_compiler_path();
        self.bcfmlzu_ini_path = find_bcfmlzu_ini(&self.root);
        self.security_dlls = inspect_security_dlls(&self.root);
    }

    /// Metin tabanlı ilk Boost dosyasını (`yeni.bst` öncelikli) döndürür.
    pub fn default_entry_file(&self) -> Option<&WorkspaceFile> {
        self.files
            .iter()
            .find(|f| f.name.eq_ignore_ascii_case("yeni.bst"))
            .or_else(|| self.files.iter().find(|f| f.extension == "bst"))
            .or_else(|| self.files.iter().find(|f| f.is_text))
    }

    /// Verilen dosyayı UTF-8 metin olarak diskten okur.
    pub fn read_file_text(path: &Path) -> Result<String, String> {
        fs::read_to_string(path).map_err(|err| format!("Dosya okunamadı ({}): {}", path.display(), err))
    }

    /// Metin içeriğini atomik güvenlik gözeterek (üzerine yazma) diske kaydeder.
    pub fn save_file_text(path: &Path, content: &str) -> Result<(), String> {
        if let Some(parent) = path.parent() {
            if !parent.exists() {
                fs::create_dir_all(parent)
                    .map_err(|err| format!("Klasör oluşturulamadı ({}): {}", parent.display(), err))?;
            }
        }
        fs::write(path, content)
            .map_err(|err| format!("Dosya kaydedilemedi ({}): {}", path.display(), err))
    }

    /// Proje kökünde yeni bir Boost kaynak dosyası oluşturur.
    pub fn create_new_file(&mut self, file_name: &str) -> Result<PathBuf, String> {
        let trimmed = file_name.trim();
        if trimmed.is_empty() {
            return Err("Dosya adı boş olamaz.".to_string());
        }
        if trimmed.contains(['\\', '/', ':', '*', '?', '"', '<', '>', '|']) {
            return Err("Dosya adı geçersiz yol karakteri içeriyor.".to_string());
        }
        let path = self.root.join(trimmed);
        if path.exists() {
            return Err(format!("Dosya zaten mevcut: {}", path.display()));
        }
        let template = default_template_for(trimmed);
        Self::save_file_text(&path, template)?;
        self.refresh();
        Ok(path)
    }
}

/// Dosya uzantısına göre yeni oluşturulan Boost dosyalarına başlangıç şablonu verir.
fn default_template_for(file_name: &str) -> &'static str {
    let lower = file_name.to_ascii_lowercase();
    if lower.ends_with(".bsd") {
        "// Yeni Boost arayüz tasarımı (.bsd)\nscreen YeniEkran {\n    size: 960x600\n    theme: #181818\n    panel AnaPanel {\n        at: (24, 24)\n        size: 400x240\n        fill: #252526\n        button btn_calistir {\n            text: \"Çalıştır\"\n            at: (48, 80)\n            size: 160x40\n            fill: #0078D4\n            color: #FFFFFF\n        }\n    }\n}\n"
    } else if lower.ends_with(".bsa") {
        "// Yeni Boost düşük seviye grafik tanımı (.bsa)\nbuffer AnaTuval {\n    size: 960x600\n    format: ARGB32\n    backend: d3d11_auto\n    simd: AVX2\n}\n\nshader AnaPixelShader {\n    entry: \"PSMain\"\n    profile: \"ps_5_0\"\n    target: \"d3d11\"\n}\n"
    } else if lower.ends_with(".bscx") {
        "{\n  \"schema\": \"boost.manifest.v1\",\n  \"app_name\": \"YeniBoostUygulamasi\",\n  \"version\": \"3.0.0\",\n  \"target_arch\": \"x64\"\n}\n"
    } else {
        "// Yeni Boost kaynak dosyası (.bst)\n!ui_kit\n\ntask merhaba()\n    show \"Boost IDE 3.0 hazır.\"\nend\n\nmerhaba()\n"
    }
}

/// Proje dizinindeki dosyaları tarayıp kaynak -> config -> ikili sıralamasıyla döndürür.
fn scan_workspace_files(root: &Path) -> Vec<WorkspaceFile> {
    let Ok(entries) = fs::read_dir(root) else {
        return Vec::new();
    };

    let mut files = Vec::new();
    for entry in entries.flatten() {
        let path = entry.path();
        if !path.is_file() {
            continue;
        }
        let name = entry.file_name().to_string_lossy().to_string();
        let extension = path
            .extension()
            .and_then(|e| e.to_str())
            .unwrap_or("")
            .to_ascii_lowercase();
        let size_bytes = entry.metadata().map(|m| m.len()).unwrap_or(0);
        let is_text = matches!(
            extension.as_str(),
            "bst" | "bsd" | "bsa" | "bscx" | "json" | "ini" | "txt" | "md" | "toml"
        );
        files.push(WorkspaceFile {
            name,
            extension,
            path,
            size_bytes,
            is_text,
        });
    }

    // Önce düzenlenebilir kaynaklar, ardından .exe/.dll/.bib çıktıları listelenir.
    files.sort_by(|a, b| {
        let rank = |ext: &str| match ext {
            "bst" => 0,
            "bsd" => 1,
            "bsa" => 2,
            "bscx" => 3,
            "json" | "ini" | "txt" | "md" => 4,
            "exe" => 5,
            "bib" => 6,
            "dll" => 7,
            _ => 8,
        };
        rank(&a.extension)
            .cmp(&rank(&b.extension))
            .then_with(|| a.name.to_ascii_lowercase().cmp(&b.name.to_ascii_lowercase()))
    });
    files
}

/// Bilinen derleme konumlarından çalışan `cmp.exe` yolunu bulur.
fn find_compiler_path() -> Option<PathBuf> {
    let candidates = [
        r"C:\Boost\dist\win-x64\cmp.exe",
        r"C:\Boost\build-release\cmp.exe",
        r"C:\Boost\build\release\cmp.exe",
        r"C:\Boost\build\debug\cmp.exe",
    ];
    candidates
        .iter()
        .map(PathBuf::from)
        .find(|path| path.is_file())
}

/// Proje veya kök dizindeki `BCFMLZU.ini` dosyasını bulur.
fn find_bcfmlzu_ini(root: &Path) -> Option<PathBuf> {
    let candidates = [
        root.join("BCFMLZU.ini"),
        PathBuf::from(r"C:\Boost\BCFMLZU.ini"),
        PathBuf::from(r"C:\Boost\dist\win-x64\BCFMLZU.ini"),
    ];
    candidates.into_iter().find(|path| path.is_file())
}

/// `security32.dll`, `security64.dll` ve `windows32-cw2-boost.dll` dosyalarının
/// gerçek disk varlığını çalışma alanı, IDE çıktı klasörleri ve dist altında tarar.
pub fn inspect_security_dlls(project_root: &Path) -> Vec<DllStatus> {
    let dll_names = [
        "security32.dll",
        "security64.dll",
        "windows32-cw2-boost.dll",
    ];
    let search_dirs = [
        project_root.to_path_buf(),
        PathBuf::from(r"C:\Boost\boost_ide_3\target\release"),
        PathBuf::from(r"C:\Boost\boost_ide_3\target\debug"),
        PathBuf::from(r"C:\Boost\dist\win-x64"),
        PathBuf::from(r"C:\Boost\build-release"),
    ];

    dll_names
        .iter()
        .map(|name| {
            let mut found = None;
            let mut size_bytes = 0;
            for dir in &search_dirs {
                let candidate = dir.join(name);
                if candidate.is_file() {
                    size_bytes = fs::metadata(&candidate).map(|m| m.len()).unwrap_or(0);
                    found = Some(candidate);
                    break;
                }
            }
            DllStatus {
                name,
                present: found.is_some(),
                found_path: found,
                size_bytes,
            }
        })
        .collect()
}

/// `C:\Boost\boost_ide_3\config\supabase_config.json` (veya göreli konum) üzerinden
/// `boost_updater::SupabaseConfig` ayarlarını okur.
pub fn load_supabase_config() -> SupabaseConfig {
    let explicit = PathBuf::from(r"C:\Boost\boost_ide_3\config\supabase_config.json");
    if let Ok(cfg) = SupabaseConfig::load_from_file(&explicit) {
        return cfg;
    }
    SupabaseConfig::load_default()
}

/// Aktif kaynak dosyasından yapısal outline sembollerini çıkarır.
/// Desteklenen anahtarlar: `screen`, `panel`, `button`, `task`, `when`, `buffer`, `shader`.
pub fn extract_outline(content: &str) -> Vec<OutlineSymbol> {
    let tracked = [
        "screen", "panel", "button", "task", "when", "buffer", "shader",
    ];
    let mut symbols = Vec::new();

    for (idx, raw_line) in content.lines().enumerate() {
        let trimmed = raw_line.trim();
        if trimmed.is_empty() || trimmed.starts_with("//") {
            continue;
        }
        let mut parts = trimmed.split_whitespace();
        let Some(first) = parts.next() else {
            continue;
        };
        if let Some(&kind) = tracked.iter().find(|&&k| k == first) {
            let rest = trimmed[first.len()..].trim();
            let raw_name = rest
                .split(['{', '(', '-', ':'])
                .next()
                .unwrap_or("")
                .trim();
            let name = if raw_name.is_empty() {
                format!("satır {}", idx + 1)
            } else if raw_name.len() > 36 {
                // Uzun `when` koşullarını denetçi panelinde taşmaması için kısalt.
                format!("{}…", raw_name.chars().take(35).collect::<String>())
            } else {
                raw_name.to_string()
            };
            symbols.push(OutlineSymbol {
                kind,
                name,
                line: idx + 1,
            });
        }
    }
    symbols
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn outline_extracts_all_required_symbol_kinds() {
        let src = r#"
// yorum satırı yoksayılmalı
screen AnaEkran {
    panel UstBar {
        button btn_baslat { text: "Başlat" }
    }
}
task hesapla(x)
    when x > 0
        give x
    end
end
buffer AnaTuval { size: 960x600 }
shader KartPS { entry: "PSMain" }
"#;
        let outline = extract_outline(src);
        let kinds: Vec<&str> = outline.iter().map(|s| s.kind).collect();
        assert_eq!(
            kinds,
            vec!["screen", "panel", "button", "task", "when", "buffer", "shader"]
        );
        assert_eq!(outline[0].name, "AnaEkran");
        assert_eq!(outline[3].name, "hesapla");
    }

    #[test]
    fn default_workspace_loads_or_falls_back_gracefully() {
        let ws = Workspace::load_default();
        assert!(ws.root.exists());
        assert_eq!(ws.security_dlls.len(), 3);
    }
}
