//! @file    installer.rs
//! @module  BoostInstaller3.Installer
//! @purpose Bileşen filtreleme, dosya kopyalama planı, geri alma (rollback) korumalı
//!          kurulum, `install_manifest.json` tabanlı temiz kaldırma (`--uninstall`) ve
//!          yalıtılmış geçici dizinde kendi kendine test (`--self-test`) mantığını yürütür.

use std::collections::HashSet;
use std::fmt;
use std::fs;
use std::path::{Path, PathBuf};
use std::time::{SystemTime, UNIX_EPOCH};

use crate::checks;
use crate::manifest::{
    self, InstallManifest, VerificationReport, MANIFEST_FILE_NAME,
};

/// Varsayılan dağıtım kaynak klasörü.
pub const DEFAULT_SOURCE_DIR: &str = r"C:\Boost\dist\win-x64";
/// Varsayılan hedef kurulum klasörü.
pub const DEFAULT_TARGET_DIR: &str = r"C:\BoostApp3";
/// Workspace düzeyinde yedek Supabase yapılandırma konumu.
const FALLBACK_SUPABASE_CONFIG: &str = r"C:\Boost\boost_ide_3\config\supabase_config.json";

/// Kurulabilir Boost IDE 3.0 bileşen kimlikleri.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
pub enum ComponentId {
    Ide,
    Win,
    Security,
    Updater,
    Linux,
    Macos,
}

impl ComponentId {
    /// Desteklenen tüm bileşenlerin kanonik sırası.
    pub const fn all() -> [ComponentId; 6] {
        [
            ComponentId::Ide,
            ComponentId::Win,
            ComponentId::Security,
            ComponentId::Updater,
            ComponentId::Linux,
            ComponentId::Macos,
        ]
    }

    /// CLI ve manifest içinde kullanılan kararlı kısa ad.
    pub const fn as_str(self) -> &'static str {
        match self {
            ComponentId::Ide => "ide",
            ComponentId::Win => "win",
            ComponentId::Security => "security",
            ComponentId::Updater => "updater",
            ComponentId::Linux => "linux",
            ComponentId::Macos => "macos",
        }
    }

    /// Etkileşimli Türkçe sihirbaz için kısa açıklama.
    pub const fn description_tr(self) -> &'static str {
        match self {
            ComponentId::Ide => {
                "Ana IDE, derleyici ve kaynaklar (BoostIDE-3.0.exe, cmp.exe, exe/bib/BCFMLZU.dll, resources)"
            }
            ComponentId::Win => {
                "Windows yerel köprüsü (windows32-cw2-boost.dll ve Windows yardımcı DLL'leri)"
            }
            ComponentId::Security => {
                "Güvenlik ve bütünlük modülleri (security32.dll, security64.dll)"
            }
            ComponentId::Updater => {
                "Supabase güncelleme yapılandırması ve ağ katmanı (config/supabase_config.json)"
            }
            ComponentId::Linux => "Linux çapraz hedef paketi (x86-64 ELF64 araçları)",
            ComponentId::Macos => "macOS çapraz hedef paketi (x86-64 Mach-O64 araçları)",
        }
    }

    /// Metin kimliğini büyük/küçük harf duyarsız çözer.
    pub fn from_token(token: &str) -> Option<ComponentId> {
        match token.trim().to_ascii_lowercase().as_str() {
            "ide" => Some(ComponentId::Ide),
            "win" | "windows" => Some(ComponentId::Win),
            "security" | "sec" => Some(ComponentId::Security),
            "updater" | "update" => Some(ComponentId::Updater),
            "linux" => Some(ComponentId::Linux),
            "macos" | "mac" | "darwin" => Some(ComponentId::Macos),
            _ => None,
        }
    }
}

impl fmt::Display for ComponentId {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.write_str(self.as_str())
    }
}

/// Virgülle ayrılmış bileşen listesini (`ide,win,security,...` veya `all`) ayrıştırır.
/// Tekrarlayan bileşenleri kanonik sırayı koruyarak temizler.
pub fn parse_components(spec: &str) -> Result<Vec<ComponentId>, String> {
    let trimmed = spec.trim();
    if trimmed.is_empty() {
        return Err("Bileşen listesi boş olamaz.".to_string());
    }
    if trimmed.eq_ignore_ascii_case("all") {
        return Ok(ComponentId::all().to_vec());
    }

    let mut seen: HashSet<ComponentId> = HashSet::new();
    let mut selected: Vec<ComponentId> = Vec::new();

    for raw_token in trimmed.split(',') {
        let token = raw_token.trim();
        if token.is_empty() {
            continue;
        }
        if token.eq_ignore_ascii_case("all") {
            return Ok(ComponentId::all().to_vec());
        }
        let id = ComponentId::from_token(token).ok_or_else(|| {
            format!(
                "Bilinmeyen bileşen: '{token}'. Geçerli değerler: ide, win, security, updater, linux, macos, all"
            )
        })?;
        if seen.insert(id) {
            selected.push(id);
        }
    }

    if selected.is_empty() {
        return Err("En az bir geçerli bileşen seçilmelidir.".to_string());
    }

    Ok(selected)
}

/// Kurulum işlemi parametreleri.
#[derive(Debug, Clone)]
pub struct InstallOptions {
    pub source_dir: PathBuf,
    pub target_dir: PathBuf,
    pub components: Vec<ComponentId>,
    pub dry_run: bool,
}

/// Kopyalanacak tekil dosya planı.
#[derive(Debug, Clone)]
pub struct PlannedFile {
    pub source_path: PathBuf,
    pub relative_path: String,
    pub component: ComponentId,
}

/// Planlama aşamasının dosya listesi ve eksik dosya uyarıları.
#[derive(Debug, Clone)]
pub struct InstallPlan {
    pub files: Vec<PlannedFile>,
    pub warnings: Vec<String>,
}

/// Başarılı kurulum (veya dry-run) işlem özeti.
#[derive(Debug, Clone)]
pub struct InstallReport {
    pub dry_run: bool,
    pub manifest_path: Option<PathBuf>,
    pub manifest: Option<InstallManifest>,
    pub verification: Option<VerificationReport>,
    pub planned_file_count: usize,
    pub installed_file_count: usize,
    pub total_bytes: u64,
    pub warnings: Vec<String>,
}

/// Temiz kaldırma (`--uninstall`) işlem özeti.
#[derive(Debug, Clone)]
pub struct UninstallReport {
    pub removed_files: usize,
    pub already_missing_files: usize,
    pub removed_dirs: usize,
    pub failed_entries: Vec<String>,
    pub manifest_removed: bool,
}

/// `--self-test` aşamalarının toplu doğrulama sonucu.
#[derive(Debug, Clone)]
pub struct SelfTestReport {
    pub dry_run_files: usize,
    pub installed_files: usize,
    pub manifest_verified: bool,
    pub tamper_detected: bool,
    pub rollback_verified: bool,
    pub uninstall_cleaned: bool,
}

/// Yarım kalan veya bütünlük kontrolü başarısız olan kurulumda hedef dizini
/// işlem öncesi durumuna döndürmek için yedekleme ve oluşturma izi tutar.
/// Sahiplik: Yalnızca aktif kurulum işlemi boyunca yaşar; `commit` çağrılırsa yedekleri siler.
struct RollbackTracker {
    created_dirs: Vec<PathBuf>,
    created_files: Vec<PathBuf>,
    backups: Vec<(PathBuf, PathBuf)>,
    committed: bool,
}

impl RollbackTracker {
    fn new() -> Self {
        Self {
            created_dirs: Vec::new(),
            created_files: Vec::new(),
            backups: Vec::new(),
            committed: false,
        }
    }

    /// Eksik dizinleri en üstten başlayarak kaydedip oluşturur.
    fn ensure_dir(&mut self, dir: &Path) -> Result<(), String> {
        if dir.is_dir() {
            return Ok(());
        }
        let mut missing: Vec<PathBuf> = Vec::new();
        let mut cursor = dir.to_path_buf();
        while !cursor.exists() {
            missing.push(cursor.clone());
            match cursor.parent() {
                Some(parent) if parent != cursor => cursor = parent.to_path_buf(),
                _ => break,
            }
        }
        missing.reverse();

        for path in missing {
            fs::create_dir(&path).map_err(|err| {
                format!("Dizin oluşturulamadı ({}): {err}", path.display())
            })?;
            self.created_dirs.push(path);
        }
        Ok(())
    }

    /// Hedef dosya varsa önce geçici yedeğe kopyalar; yoksa yeni oluşturuldu olarak işaretler.
    fn backup_or_mark_new(&mut self, dest: &Path) -> Result<(), String> {
        if dest.is_file() {
            let backup_path = PathBuf::from(format!(
                "{}.boost_bak_{}_{}",
                dest.display(),
                std::process::id(),
                self.backups.len()
            ));
            fs::copy(dest, &backup_path).map_err(|err| {
                format!("Mevcut dosya yedeklenemedi ({}): {err}", dest.display())
            })?;
            self.backups.push((dest.to_path_buf(), backup_path));
        } else {
            self.created_files.push(dest.to_path_buf());
        }
        Ok(())
    }

    /// İşlem başarılı olduğunda geçici yedek dosyalarını temizler.
    fn commit(&mut self) {
        self.committed = true;
        for (_, backup_path) in self.backups.drain(..) {
            let _ = fs::remove_file(backup_path);
        }
        self.created_files.clear();
        self.created_dirs.clear();
    }

    /// Hata durumunda tüm yedekleri geri yükler ve oluşturulan yeni dosya/dizinleri siler.
    fn rollback(&mut self) {
        for (original, backup_path) in self.backups.drain(..).rev() {
            if backup_path.is_file() {
                let _ = fs::remove_file(&original);
                if fs::rename(&backup_path, &original).is_err() {
                    let _ = fs::copy(&backup_path, &original);
                    let _ = fs::remove_file(&backup_path);
                }
            }
        }
        for created in self.created_files.drain(..).rev() {
            let _ = fs::remove_file(created);
        }
        for dir in self.created_dirs.drain(..).rev() {
            let _ = fs::remove_dir(dir);
        }
        self.committed = true;
    }
}

impl Drop for RollbackTracker {
    fn drop(&mut self) {
        // Erken dönüş veya beklenmedik hata halinde hedef klasörü yarım bırakmamak için geri al.
        if !self.committed {
            self.rollback();
        }
    }
}

/// `--self-test` geçici çalışma klasörünü her koşulda temizleyen RAII koruyucusu.
struct TempDirGuard {
    path: PathBuf,
}

impl TempDirGuard {
    fn create(prefix: &str) -> Result<Self, String> {
        let nanos = SystemTime::now()
            .duration_since(UNIX_EPOCH)
            .map(|d| d.as_nanos())
            .unwrap_or(0);
        let path = std::env::temp_dir().join(format!(
            "{prefix}_{}_{nanos}",
            std::process::id()
        ));
        if path.exists() {
            let _ = fs::remove_dir_all(&path);
        }
        fs::create_dir_all(&path).map_err(|err| {
            format!("Geçici test dizini oluşturulamadı ({}): {err}", path.display())
        })?;
        Ok(Self { path })
    }
}

impl Drop for TempDirGuard {
    fn drop(&mut self) {
        let _ = fs::remove_dir_all(&self.path);
    }
}

/// Kaynak dizin içinde büyük/küçük harf duyarsız tekil dosya arar.
/// Dağıtım klasöründe `bcfmlzu.dll` varken şartname `BCFMLZU.dll` istediği için zorunludur.
fn find_file_case_insensitive(dir: &Path, target_name: &str) -> Option<PathBuf> {
    let direct = dir.join(target_name);
    if direct.is_file() {
        return Some(direct);
    }
    let entries = fs::read_dir(dir).ok()?;
    for entry in entries.flatten() {
        let path = entry.path();
        if path.is_file() {
            if let Some(name) = path.file_name().and_then(|n| n.to_str()) {
                if name.eq_ignore_ascii_case(target_name) {
                    return Some(path);
                }
            }
        }
    }
    None
}

/// Bir alt dizindeki tüm dosyaları özyinelemeli olarak plan listesine ekler.
fn collect_directory_recursive(
    root_base: &Path,
    current_dir: &Path,
    component: ComponentId,
    plan: &mut InstallPlan,
    seen_rel_lower: &mut HashSet<String>,
) {
    let Ok(entries) = fs::read_dir(current_dir) else {
        return;
    };

    let mut sorted_paths: Vec<PathBuf> = entries.flatten().map(|e| e.path()).collect();
    sorted_paths.sort();

    for path in sorted_paths {
        if path.is_dir() {
            collect_directory_recursive(root_base, &path, component, plan, seen_rel_lower);
        } else if path.is_file() {
            if let Ok(rel) = path.strip_prefix(root_base) {
                let rel_str = rel.to_string_lossy().replace('\\', "/");
                if let Ok(normalized) = manifest::normalize_relative_path(&rel_str) {
                    if seen_rel_lower.insert(normalized.to_ascii_lowercase()) {
                        plan.files.push(PlannedFile {
                            source_path: path,
                            relative_path: normalized,
                            component,
                        });
                    }
                }
            }
        }
    }
}

/// Kaynak dizinde büyük/küçük harf duyarsız dosya arar ve benzersizse plana ekler.
fn add_named_file(
    dir: &Path,
    name: &str,
    dest_rel: &str,
    component: ComponentId,
    warn_if_missing: bool,
    plan: &mut InstallPlan,
    seen_rel_lower: &mut HashSet<String>,
) {
    if let Some(found) = find_file_case_insensitive(dir, name) {
        let key = dest_rel.to_ascii_lowercase();
        if seen_rel_lower.insert(key) {
            plan.files.push(PlannedFile {
                source_path: found,
                relative_path: dest_rel.to_string(),
                component,
            });
        }
    } else if warn_if_missing {
        plan.warnings.push(format!(
            "Bileşen '{component}' için beklenen dosya kaynakta bulunamadı: {name}"
        ));
    }
}

/// Seçilen bileşenler için benzersiz ve sıralı dosya kopyalama planı üretir.
pub fn build_install_plan(source_dir: &Path, components: &[ComponentId]) -> InstallPlan {
    let mut plan = InstallPlan {
        files: Vec::new(),
        warnings: Vec::new(),
    };
    let mut seen_rel_lower: HashSet<String> = HashSet::new();

    for &component in components {
        match component {
            ComponentId::Ide => {
                // Boost IDE 3.0 ana yürütülebilir ve çekirdek derleyici ikilileri
                add_named_file(source_dir, "BoostIDE-3.0.exe", "BoostIDE-3.0.exe", component, true, &mut plan, &mut seen_rel_lower);
                add_named_file(source_dir, "BoostIDE.exe", "BoostIDE.exe", component, false, &mut plan, &mut seen_rel_lower);
                add_named_file(source_dir, "BoostIDE-RmlUi.exe", "BoostIDE-RmlUi.exe", component, false, &mut plan, &mut seen_rel_lower);
                add_named_file(source_dir, "cmp.exe", "cmp.exe", component, true, &mut plan, &mut seen_rel_lower);
                add_named_file(source_dir, "exe.dll", "exe.dll", component, true, &mut plan, &mut seen_rel_lower);
                add_named_file(source_dir, "bib.dll", "bib.dll", component, true, &mut plan, &mut seen_rel_lower);
                add_named_file(source_dir, "BCFMLZU.dll", "BCFMLZU.dll", component, true, &mut plan, &mut seen_rel_lower);
                add_named_file(source_dir, "BCFMLZU.ini", "BCFMLZU.ini", component, false, &mut plan, &mut seen_rel_lower);
                add_named_file(source_dir, "boost_logo.ico", "boost_logo.ico", component, false, &mut plan, &mut seen_rel_lower);
                add_named_file(source_dir, "RELEASE_NOTES.md", "RELEASE_NOTES.md", component, false, &mut plan, &mut seen_rel_lower);

                // resources/ (cursors, rmlui, logo) dizin ağacı
                let resources_dir = source_dir.join("resources");
                if resources_dir.is_dir() {
                    collect_directory_recursive(
                        source_dir,
                        &resources_dir,
                        component,
                        &mut plan,
                        &mut seen_rel_lower,
                    );
                } else {
                    plan.warnings.push(
                        "Bileşen 'ide' için 'resources/' klasörü kaynakta bulunamadı.".to_string(),
                    );
                }

                // IDE çekirdek kurulumu sırasında Supabase yapılandırması da hazır bulunur.
                add_supabase_config_to_plan(source_dir, component, &mut plan, &mut seen_rel_lower);
            }
            ComponentId::Win => {
                add_named_file(
                    source_dir,
                    "windows32-cw2-boost.dll",
                    "windows32-cw2-boost.dll",
                    component,
                    true,
                    &mut plan,
                    &mut seen_rel_lower,
                );
                for opt_dll in [
                    "WindowsBoost.dll",
                    "LowWindows10.dll",
                    "LowWindows11.dll",
                    "boostwindowshybrid.dll",
                    "32.dll",
                    "64.dll",
                    "86.dll",
                    "boost_c_core.dll",
                    "boost_stdlib.dll",
                    "boostmain.dll",
                    "boost45.dll",
                    "UTF.dll",
                    "shader.dll",
                ] {
                    add_named_file(source_dir, opt_dll, opt_dll, component, false, &mut plan, &mut seen_rel_lower);
                }
            }
            ComponentId::Security => {
                add_named_file(source_dir, "security32.dll", "security32.dll", component, true, &mut plan, &mut seen_rel_lower);
                add_named_file(source_dir, "security64.dll", "security64.dll", component, true, &mut plan, &mut seen_rel_lower);
                add_named_file(source_dir, "hash-bcfmlzu.dll", "hash-bcfmlzu.dll", component, false, &mut plan, &mut seen_rel_lower);
            }
            ComponentId::Updater => {
                add_supabase_config_to_plan(source_dir, component, &mut plan, &mut seen_rel_lower);
                for opt_file in [
                    "boost_updater.exe",
                    "boost_updater.dll",
                    "http.dll",
                    "https.dll",
                    "wwwroot.dll",
                ] {
                    add_named_file(source_dir, opt_file, opt_file, component, false, &mut plan, &mut seen_rel_lower);
                }
            }
            ComponentId::Linux => {
                add_named_file(
                    source_dir,
                    "BoostCrossTarget.dll",
                    "BoostCrossTarget.dll",
                    component,
                    false,
                    &mut plan,
                    &mut seen_rel_lower,
                );
                for sub in ["targets/linux", "linux-x64"] {
                    let sub_path = source_dir.join(sub);
                    if sub_path.is_dir() {
                        collect_directory_recursive(
                            source_dir,
                            &sub_path,
                            component,
                            &mut plan,
                            &mut seen_rel_lower,
                        );
                    }
                }
            }
            ComponentId::Macos => {
                add_named_file(
                    source_dir,
                    "BoostCrossTarget.dll",
                    "BoostCrossTarget.dll",
                    component,
                    false,
                    &mut plan,
                    &mut seen_rel_lower,
                );
                for sub in ["targets/macos", "macos-x64"] {
                    let sub_path = source_dir.join(sub);
                    if sub_path.is_dir() {
                        collect_directory_recursive(
                            source_dir,
                            &sub_path,
                            component,
                            &mut plan,
                            &mut seen_rel_lower,
                        );
                    }
                }
            }
        }
    }

    plan.files
        .sort_by(|a, b| a.relative_path.cmp(&b.relative_path));
    plan
}

/// `config/supabase_config.json` dosyasını önce kaynak dağıtımdan, yoksa workspace kökünden ekler.
fn add_supabase_config_to_plan(
    source_dir: &Path,
    component: ComponentId,
    plan: &mut InstallPlan,
    seen_rel_lower: &mut HashSet<String>,
) {
    let dest_rel = "config/supabase_config.json";
    let key = dest_rel.to_ascii_lowercase();
    if seen_rel_lower.contains(&key) {
        return;
    }

    let source_candidate = source_dir.join("config").join("supabase_config.json");
    let workspace_candidate = PathBuf::from(FALLBACK_SUPABASE_CONFIG);

    if source_candidate.is_file() {
        seen_rel_lower.insert(key);
        plan.files.push(PlannedFile {
            source_path: source_candidate,
            relative_path: dest_rel.to_string(),
            component,
        });
    } else if workspace_candidate.is_file() {
        seen_rel_lower.insert(key);
        plan.files.push(PlannedFile {
            source_path: workspace_candidate,
            relative_path: dest_rel.to_string(),
            component,
        });
    } else {
        plan.warnings.push(
            "config/supabase_config.json kaynak veya workspace klasöründe bulunamadı.".to_string(),
        );
    }
}

/// Geri alma (rollback) korumalı tam kurulum işlemini yürütür ve SHA-256 manifesti üretir.
pub fn install(options: &InstallOptions) -> Result<InstallReport, String> {
    install_with_fault_injection(options, None)
}

/// Testlerde geri alma (rollback) yolunu gerçekçi simüle etmek için opsiyonel hata kancalı kurulum.
fn install_with_fault_injection(
    options: &InstallOptions,
    fail_after_file_index: Option<usize>,
) -> Result<InstallReport, String> {
    if options.components.is_empty() {
        return Err("Kurulum için en az bir bileşen seçilmelidir.".to_string());
    }

    let env = checks::check_environment(&options.source_dir, &options.target_dir, options.dry_run);
    if !env.is_ok() {
        return Err(env.errors.join("\n"));
    }

    let plan = build_install_plan(&options.source_dir, &options.components);
    let mut warnings = env.warnings;
    warnings.extend(plan.warnings);

    if plan.files.is_empty() {
        return Err(format!(
            "Seçilen bileşenler için '{}' kaynağında kopyalanabilir tek bir dosya bile bulunamadı.",
            options.source_dir.display()
        ));
    }

    if options.dry_run {
        let mut total_bytes: u64 = 0;
        for item in &plan.files {
            if let Ok(meta) = fs::metadata(&item.source_path) {
                total_bytes = total_bytes.saturating_add(meta.len());
            }
        }
        return Ok(InstallReport {
            dry_run: true,
            manifest_path: None,
            manifest: None,
            verification: None,
            planned_file_count: plan.files.len(),
            installed_file_count: 0,
            total_bytes,
            warnings,
        });
    }

    let mut tracker = RollbackTracker::new();
    tracker.ensure_dir(&options.target_dir)?;

    let mut installed_items: Vec<(String, String)> = Vec::with_capacity(plan.files.len());
    for (idx, item) in plan.files.iter().enumerate() {
        if fail_after_file_index == Some(idx) {
            return Err(format!(
                "Simüle edilen kurulum hatası ({}. dosyada tetiklendi); geri alma devrede.",
                idx + 1
            ));
        }

        let dest_path = manifest::safe_join_under_root(&options.target_dir, &item.relative_path)?;
        if let Some(parent) = dest_path.parent() {
            tracker.ensure_dir(parent)?;
        }
        tracker.backup_or_mark_new(&dest_path)?;

        fs::copy(&item.source_path, &dest_path).map_err(|err| {
            format!(
                "Dosya kopyalanamadı ({} -> {}): {err}",
                item.source_path.display(),
                dest_path.display()
            )
        })?;

        installed_items.push((item.relative_path.clone(), item.component.as_str().to_string()));
    }

    let component_names: Vec<String> = options
        .components
        .iter()
        .map(|c| c.as_str().to_string())
        .collect();

    let manifest_data = manifest::build_manifest(
        &options.source_dir,
        &options.target_dir,
        &component_names,
        &installed_items,
    )?;

    let verification = manifest::verify_manifest(&options.target_dir, &manifest_data);
    if !verification.is_ok() {
        return Err(
            "Kurulum sonrası SHA-256 doğrulaması başarısız oldu; değişiklikler geri alındı."
                .to_string(),
        );
    }

    let manifest_path = manifest::write_manifest_atomic(&options.target_dir, &manifest_data)?;
    tracker.commit();

    Ok(InstallReport {
        dry_run: false,
        manifest_path: Some(manifest_path),
        total_bytes: manifest_data.total_bytes,
        installed_file_count: manifest_data.total_files,
        planned_file_count: plan.files.len(),
        manifest: Some(manifest_data),
        verification: Some(verification),
        warnings,
    })
}

/// `install_manifest.json` içinde listelenen tüm dosyaları güvenli şekilde kaldırır
/// ve boşalan kurulum alt klasörlerini temizler.
pub fn uninstall(target_dir: &Path) -> Result<UninstallReport, String> {
    let manifest_data = manifest::read_manifest(target_dir)?;
    let mut report = UninstallReport {
        removed_files: 0,
        already_missing_files: 0,
        removed_dirs: 0,
        failed_entries: Vec::new(),
        manifest_removed: false,
    };

    let mut candidate_dirs: HashSet<PathBuf> = HashSet::new();
    for entry in &manifest_data.files {
        let full_path = match manifest::safe_join_under_root(target_dir, &entry.relative_path) {
            Ok(p) => p,
            Err(err) => {
                report.failed_entries.push(err);
                continue;
            }
        };

        // Üst alt dizinleri boşaltıldıklarında kaldırmak için topla.
        let mut cursor = full_path.parent();
        while let Some(dir) = cursor {
            if dir == target_dir {
                break;
            }
            candidate_dirs.insert(dir.to_path_buf());
            cursor = dir.parent();
        }

        if full_path.is_file() {
            match fs::remove_file(&full_path) {
                Ok(()) => report.removed_files += 1,
                Err(err) => report.failed_entries.push(format!(
                    "Dosya silinemedi ({}): {err}",
                    full_path.display()
                )),
            }
        } else {
            report.already_missing_files += 1;
        }
    }

    let manifest_path = target_dir.join(MANIFEST_FILE_NAME);
    if manifest_path.is_file() {
        match fs::remove_file(&manifest_path) {
            Ok(()) => report.manifest_removed = true,
            Err(err) => report.failed_entries.push(format!(
                "Manifest silinemedi ({}): {err}",
                manifest_path.display()
            )),
        }
    }

    // Derin alt dizinlerin önce silinmesi için yol uzunluğuna göre azalan sırala.
    let mut sorted_dirs: Vec<PathBuf> = candidate_dirs.into_iter().collect();
    sorted_dirs.sort_by(|a, b| b.as_os_str().len().cmp(&a.as_os_str().len()));
    for dir in sorted_dirs {
        if fs::remove_dir(&dir).is_ok() {
            report.removed_dirs += 1;
        }
    }

    // Hedef kurulum kökü tamamen boş kaldıysa onu da kaldır.
    if fs::remove_dir(target_dir).is_ok() {
        report.removed_dirs += 1;
    }

    Ok(report)
}

/// Geçici yalıtılmış klasörde tüm kurulum yaşam döngüsünü sınar:
/// 1) Dry-run plan/bütünlük denetimi
/// 2) Gerçek kurulum + SHA-256 manifest üretimi ve doğrulaması
/// 3) Bozuk dosya (tamper) algılama
/// 4) Yarıda kesilen güncellemede geri alma (rollback)
/// 5) `install_manifest.json` ile temiz kaldırma
pub fn run_self_test() -> Result<SelfTestReport, String> {
    let temp = TempDirGuard::create("boost_installer3_selftest")?;
    let source_dir = temp.path.join("dist_source");
    let target_dir = temp.path.join("install_target");

    // Tüm çekirdek Boost IDE 3.0 bileşenlerini sentetik olarak hazırla.
    fs::create_dir_all(source_dir.join("config"))
        .map_err(|e| format!("Test config dizini oluşturulamadı: {e}"))?;
    fs::create_dir_all(source_dir.join("resources/cursors"))
        .map_err(|e| format!("Test cursors dizini oluşturulamadı: {e}"))?;
    fs::create_dir_all(source_dir.join("resources/rmlui"))
        .map_err(|e| format!("Test rmlui dizini oluşturulamadı: {e}"))?;
    fs::create_dir_all(source_dir.join("resources/logo"))
        .map_err(|e| format!("Test logo dizini oluşturulamadı: {e}"))?;

    let synthetic_files: [(&str, &[u8]); 13] = [
        ("BoostIDE-3.0.exe", b"MZ-BOOST-IDE-3.0-SELFTEST"),
        ("BoostIDE.exe", b"MZ-BOOST-IDE-LEGACY-SELFTEST"),
        ("cmp.exe", b"MZ-BOOST-CMP-SELFTEST"),
        ("exe.dll", b"MZ-BOOST-EXE-DLL-SELFTEST"),
        ("bib.dll", b"MZ-BOOST-BIB-DLL-SELFTEST"),
        ("BCFMLZU.dll", b"MZ-BOOST-BCFMLZU-DLL-SELFTEST"),
        ("security32.dll", b"MZ-BOOST-SEC32-SELFTEST"),
        ("security64.dll", b"MZ-BOOST-SEC64-SELFTEST"),
        ("windows32-cw2-boost.dll", b"MZ-BOOST-WIN32-CW2-SELFTEST"),
        (
            "config/supabase_config.json",
            br#"{"supabase_url":"https://pgfojjiqwneyyxkhchvm.supabase.co","publishable_key":"sb_publishable_OHa3cDyOHza4mFKc6Z0-6Q_HLvCe5fx","bucket":"boost-updates","channel":"stable","current_version":"3.0.0"}"#,
        ),
        ("resources/cursors/boost_default.cur", b"CUR-DEFAULT"),
        ("resources/rmlui/boost_ide.rml", b"<rml><body>Boost IDE 3.0</body></rml>"),
        ("resources/logo/boost_logo.ico", b"ICO-BOOST"),
    ];

    for (rel, content) in synthetic_files {
        fs::write(source_dir.join(rel), content)
            .map_err(|e| format!("Test kaynak dosyası yazılamadı ({rel}): {e}"))?;
    }

    let all_components = ComponentId::all().to_vec();

    // 1) Dry-run bütünlük kontrolü
    let dry_report = install(&InstallOptions {
        source_dir: source_dir.clone(),
        target_dir: target_dir.clone(),
        components: all_components.clone(),
        dry_run: true,
    })?;
    if dry_report.planned_file_count != synthetic_files.len() || target_dir.exists() {
        return Err("Dry-run testi beklenmedik dosya sayısı üretti veya hedefe yazdı.".to_string());
    }

    // 2) Gerçek kurulum + SHA-256 manifest üretimi ve doğrulaması
    let real_report = install(&InstallOptions {
        source_dir: source_dir.clone(),
        target_dir: target_dir.clone(),
        components: all_components.clone(),
        dry_run: false,
    })?;
    let manifest_data = real_report
        .manifest
        .ok_or_else(|| "Kurulum raporu manifest üretmedi.".to_string())?;
    let manifest_verified = real_report
        .verification
        .as_ref()
        .map(VerificationReport::is_ok)
        .unwrap_or(false);
    if !manifest_verified {
        return Err("Gerçek kurulum SHA-256 manifest doğrulaması başarısız.".to_string());
    }

    // 3) Bozuk dosya (tamper) algılama testi
    let sec64_target = target_dir.join("security64.dll");
    let original_sec64 = fs::read(&sec64_target)
        .map_err(|e| format!("security64.dll okunamadı: {e}"))?;
    fs::write(&sec64_target, b"TAMPERED-BYTES")
        .map_err(|e| format!("security64.dll bozma testi yazılamadı: {e}"))?;
    let tamper_report = manifest::verify_manifest(&target_dir, &manifest_data);
    let tamper_detected = tamper_report.mismatched_files.len() == 1
        && tamper_report.mismatched_files[0].relative_path == "security64.dll";
    // Sonraki rollback testinden önce orijinal baytları geri koy.
    fs::write(&sec64_target, &original_sec64)
        .map_err(|e| format!("security64.dll geri yüklenemedi: {e}"))?;
    if !tamper_detected {
        return Err("SHA-256 doğrulayıcısı değiştirilmiş security64.dll dosyasını yakalayamadı.".to_string());
    }

    // 4) Geri alma (rollback) testi: güncellenen kaynağa yeni bir dosya + farklı içerik ekle,
    // ortada hata enjekte et ve eski durumun eksiksiz korunduğunu doğrula.
    let sentinel_path = target_dir.join("sentinel_new.dll");
    fs::write(source_dir.join("BoostIDE-3.0.exe"), b"MZ-BROKEN-UPGRADE")
        .map_err(|e| format!("Rollback kaynak güncellemesi yazılamadı: {e}"))?;
    fs::write(source_dir.join("security32.dll"), b"MZ-BROKEN-SEC32")
        .map_err(|e| format!("Rollback sec32 güncellemesi yazılamadı: {e}"))?;
    let _ = fs::remove_file(&sentinel_path);

    let rollback_attempt = install_with_fault_injection(
        &InstallOptions {
            source_dir: source_dir.clone(),
            target_dir: target_dir.clone(),
            components: all_components,
            dry_run: false,
        },
        Some(4),
    );
    if rollback_attempt.is_ok() {
        return Err("Hata enjeksiyonlu rollback testi beklenmedik şekilde başarılı döndü.".to_string());
    }
    let post_rollback_verify = manifest::verify_manifest(&target_dir, &manifest_data);
    let rollback_verified = post_rollback_verify.is_ok();
    if !rollback_verified {
        return Err("Rollback sonrası hedef dizin orijinal SHA-256 durumuna dönmedi.".to_string());
    }

    // 5) Temiz kaldırma testi
    let uninstall_report = uninstall(&target_dir)?;
    let uninstall_cleaned = uninstall_report.removed_files == synthetic_files.len()
        && uninstall_report.manifest_removed
        && uninstall_report.failed_entries.is_empty()
        && !target_dir.exists();
    if !uninstall_cleaned {
        return Err("Kaldırma testi hedef dizindeki tüm kurulu dosyaları temizleyemedi.".to_string());
    }

    Ok(SelfTestReport {
        dry_run_files: dry_report.planned_file_count,
        installed_files: real_report.installed_file_count,
        manifest_verified,
        tamper_detected,
        rollback_verified,
        uninstall_cleaned,
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn bilesen_filtreleme_ve_hata_kontrolu_calisir() {
        let subset = parse_components("ide, security, win, ide").expect("geçerli liste ayrışmalı");
        assert_eq!(
            subset,
            vec![ComponentId::Ide, ComponentId::Security, ComponentId::Win]
        );

        let all = parse_components("all").expect("all kısayolu çalışmalı");
        assert_eq!(all.len(), 6);

        assert!(parse_components("").is_err());
        assert!(parse_components("ide,bilinmeyen").is_err());
    }

    #[test]
    fn bilesen_planlama_case_insensitive_eslestirir_ve_filtreler() {
        let temp = TempDirGuard::create("boost_installer3_plan_test").unwrap();
        fs::write(temp.path.join("bcfmlzu.dll"), b"dll-content").unwrap();
        fs::write(temp.path.join("security32.dll"), b"s32").unwrap();
        fs::write(temp.path.join("security64.dll"), b"s64").unwrap();
        fs::write(temp.path.join("windows32-cw2-boost.dll"), b"cw2").unwrap();

        let only_security = build_install_plan(&temp.path, &[ComponentId::Security]);
        let names: Vec<&str> = only_security
            .files
            .iter()
            .map(|f| f.relative_path.as_str())
            .collect();
        assert_eq!(names, vec!["security32.dll", "security64.dll"]);

        let only_ide = build_install_plan(&temp.path, &[ComponentId::Ide]);
        assert!(only_ide
            .files
            .iter()
            .any(|f| f.relative_path == "BCFMLZU.dll"));
        assert!(!only_ide
            .files
            .iter()
            .any(|f| f.relative_path == "security64.dll"));
    }

    #[test]
    fn kurulum_ve_temiz_kaldirma_dongusu_eksiksiz_calisir() {
        let temp = TempDirGuard::create("boost_installer3_lifecycle_test").unwrap();
        let src = temp.path.join("src");
        let target = temp.path.join("target");
        fs::create_dir_all(src.join("resources/cursors")).unwrap();
        fs::create_dir_all(src.join("config")).unwrap();

        fs::write(src.join("BoostIDE-3.0.exe"), b"IDE3").unwrap();
        fs::write(src.join("cmp.exe"), b"CMP").unwrap();
        fs::write(src.join("exe.dll"), b"EXE").unwrap();
        fs::write(src.join("bib.dll"), b"BIB").unwrap();
        fs::write(src.join("bcfmlzu.dll"), b"BCF").unwrap();
        fs::write(src.join("security32.dll"), b"SEC32").unwrap();
        fs::write(src.join("security64.dll"), b"SEC64").unwrap();
        fs::write(src.join("windows32-cw2-boost.dll"), b"CW2").unwrap();
        fs::write(src.join("resources/cursors/default.cur"), b"CUR").unwrap();
        fs::write(
            src.join("config/supabase_config.json"),
            br#"{"supabase_url":"https://pgfojjiqwneyyxkhchvm.supabase.co","publishable_key":"sb_publishable_OHa3cDyOHza4mFKc6Z0-6Q_HLvCe5fx"}"#,
        )
        .unwrap();

        let report = install(&InstallOptions {
            source_dir: src,
            target_dir: target.clone(),
            components: vec![ComponentId::Ide, ComponentId::Win, ComponentId::Security],
            dry_run: false,
        })
        .expect("kurulum başarılı olmalı");

        assert_eq!(report.installed_file_count, 10);
        assert!(target.join("install_manifest.json").is_file());
        assert!(report.verification.unwrap().is_ok());

        let removed = uninstall(&target).expect("kaldırma başarılı olmalı");
        assert_eq!(removed.removed_files, 10);
        assert!(removed.manifest_removed);
        assert!(removed.failed_entries.is_empty());
        assert!(!target.exists());
    }

    #[test]
    fn self_test_tum_asamalari_gecer() {
        let report = run_self_test().expect("self-test başarıyla geçmeli");
        assert!(report.manifest_verified);
        assert!(report.tamper_detected);
        assert!(report.rollback_verified);
        assert!(report.uninstall_cleaned);
        assert_eq!(report.dry_run_files, report.installed_files);
    }
}
