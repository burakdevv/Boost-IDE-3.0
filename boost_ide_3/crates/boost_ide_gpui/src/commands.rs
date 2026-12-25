//! # commands.rs — Boost IDE 3.0 Yapılandırılmış Komut Kaydı ve Çalıştırıcı
//!
//! @file    commands.rs
//! @module  Application.Commands
//! @purpose Derleme (EXE/DLL/BIB), BCFMLZU inceleme, GUI çalıştırma, dosya
//!          kaydetme/oluşturma, güncelleme kontrolü/yayınlama ve editör görünüm
//!          komutlarını tek bir kayıt defterinde (command registry) toplar.
//!          Uzun süren `cmp.exe` ve harici süreç çağrıları mutlaka ayrı iş
//!          parçacığında (`std::thread::spawn`) çalıştırılarak UI donması önlenir.

use std::path::{Path, PathBuf};
use std::process::Command;
use std::sync::mpsc::Sender;
use std::thread;

/// Terminal / Çıktı panelinde satırların önem seviyesi.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum LogLevel {
    Info,
    Success,
    Warning,
    Error,
}

/// Çıktı paneline eklenen tekil log satırı.
#[derive(Debug, Clone)]
pub struct LogEntry {
    pub level: LogLevel,
    pub message: String,
}

impl LogEntry {
    pub fn new(level: LogLevel, message: impl Into<String>) -> Self {
        Self {
            level,
            message: message.into(),
        }
    }
}

/// IDE içindeki tüm desteklenen eylem kimlikleri.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
pub enum CommandId {
    StartProject,
    BuildExe,
    BuildDll,
    BuildBib,
    InspectBcfmlzu,
    RunGui,
    CheckUpdates,
    OpenPublisher,
    ToggleSidebar,
    ToggleTerminal,
    ToggleInspector,
    SaveFile,
    NewFile,
    SelectAll,
    Copy,
    Cut,
    Paste,
    Undo,
    Redo,
    RunCtrl5,
    OpenLibraries,
    CycleSyntaxPreset,
    CycleCursorPreset,
    RefreshWorkspace,
}

/// Komut kayıt defteri satırı (UI butonları, bağlam menüleri ve `--self-test` tarafından kullanılır).
#[allow(dead_code)]
#[derive(Debug, Clone, Copy)]
pub struct CommandDescriptor {
    pub id: CommandId,
    pub title: &'static str,
    pub category: &'static str,
    pub shortcut: &'static str,
}

/// IDE'nin sabit komut kayıt tablosu.
pub const COMMAND_REGISTRY: &[CommandDescriptor] = &[
    CommandDescriptor {
        id: CommandId::StartProject,
        title: "Start",
        category: "Çalıştır",
        shortcut: "F5",
    },
    CommandDescriptor {
        id: CommandId::BuildExe,
        title: "EXE Derle",
        category: "Derle",
        shortcut: "Ctrl+Shift+B",
    },
    CommandDescriptor {
        id: CommandId::BuildDll,
        title: "DLL Derle",
        category: "Derle",
        shortcut: "Ctrl+Alt+D",
    },
    CommandDescriptor {
        id: CommandId::BuildBib,
        title: "BIB Derle",
        category: "Derle",
        shortcut: "Ctrl+Alt+B",
    },
    CommandDescriptor {
        id: CommandId::InspectBcfmlzu,
        title: "BCFMLZU İncele",
        category: "Paket",
        shortcut: "",
    },
    CommandDescriptor {
        id: CommandId::RunGui,
        title: "GUI Çalıştır",
        category: "Çalıştır",
        shortcut: "Ctrl+F5",
    },
    CommandDescriptor {
        id: CommandId::CheckUpdates,
        title: "Güncelleme Kontrol",
        category: "Güncelleme",
        shortcut: "",
    },
    CommandDescriptor {
        id: CommandId::OpenPublisher,
        title: "EXE Yayınla (Güncelle)",
        category: "Güncelleme",
        shortcut: "",
    },
    CommandDescriptor {
        id: CommandId::ToggleSidebar,
        title: "Gezgini Aç/Kapat",
        category: "Görünüm",
        shortcut: "Ctrl+B",
    },
    CommandDescriptor {
        id: CommandId::ToggleTerminal,
        title: "Terminali Aç/Kapat",
        category: "Görünüm",
        shortcut: "Ctrl+`",
    },
    CommandDescriptor {
        id: CommandId::ToggleInspector,
        title: "Denetçiyi Aç/Kapat",
        category: "Görünüm",
        shortcut: "Ctrl+I",
    },
    CommandDescriptor {
        id: CommandId::SaveFile,
        title: "Dosyayı Kaydet",
        category: "Dosya",
        shortcut: "Ctrl+S",
    },
    CommandDescriptor {
        id: CommandId::NewFile,
        title: "Yeni Dosya",
        category: "Dosya",
        shortcut: "Ctrl+N",
    },
    CommandDescriptor {
        id: CommandId::SelectAll,
        title: "Tümünü Seç",
        category: "Düzenle",
        shortcut: "Ctrl+A",
    },
    CommandDescriptor {
        id: CommandId::Copy,
        title: "Kopyala",
        category: "Düzenle",
        shortcut: "Ctrl+C",
    },
    CommandDescriptor {
        id: CommandId::Cut,
        title: "Kes",
        category: "Düzenle",
        shortcut: "Ctrl+X",
    },
    CommandDescriptor {
        id: CommandId::Paste,
        title: "Yapıştır",
        category: "Düzenle",
        shortcut: "Ctrl+V",
    },
    CommandDescriptor {
        id: CommandId::Undo,
        title: "Geri Al",
        category: "Düzenle",
        shortcut: "Ctrl+Z",
    },
    CommandDescriptor {
        id: CommandId::Redo,
        title: "Yinele",
        category: "Düzenle",
        shortcut: "Ctrl+Y",
    },
    CommandDescriptor {
        id: CommandId::RunCtrl5,
        title: "Derle ve Çalıştır",
        category: "Çalıştır",
        shortcut: "Ctrl+5",
    },
    CommandDescriptor {
        id: CommandId::OpenLibraries,
        title: "Topluluk Kütüphaneleri",
        category: "Kütüphane",
        shortcut: "Ctrl+L",
    },
    CommandDescriptor {
        id: CommandId::CycleSyntaxPreset,
        title: "Sözdizimi Renk Ön Ayarı",
        category: "Görünüm",
        shortcut: "",
    },
    CommandDescriptor {
        id: CommandId::CycleCursorPreset,
        title: "İmleç Ön Ayarı",
        category: "Görünüm",
        shortcut: "",
    },
    CommandDescriptor {
        id: CommandId::RefreshWorkspace,
        title: "Çalışma Alanını Yenile",
        category: "Dosya",
        shortcut: "F6",
    },
];

/// Komut kayıt defterinden belirli bir `CommandId` bilgisini arar.
pub fn find_command(id: CommandId) -> Option<&'static CommandDescriptor> {
    COMMAND_REGISTRY.iter().find(|cmd| cmd.id == id)
}

/// Arka plan görevlerinin UI thread'ine güvenli mesaj iletmek için kullandığı kanal olayı.
#[derive(Debug, Clone)]
pub enum WorkerEvent {
    /// Çıktı paneline eklenecek tekil log satırı.
    Log(LogEntry),
    /// Derleme/çalıştırma tamamlandığında çalışma alanını yenileme isteği.
    BuildFinished { ok: bool, label: String },
    /// Supabase güncelleme kontrol sonucu.
    UpdateCheckFinished {
        has_update: bool,
        release_id: Option<String>,
        latest_version: String,
        release_notes: String,
        summary: String,
    },
    /// Supabase güncelleme indirme ve kurulum sonucu.
    UpdateInstallFinished { ok: bool, message: String },
    /// Supabase oturum açma veya kayıt sonucu.
    LoginFinished {
        ok: bool,
        email: String,
        session: Option<boost_updater::AuthSession>,
        is_admin: bool,
        role_label: String,
        message: String,
    },
    /// Supabase sunucu kayıt (`sign_up`) sonucu.
    SignUpFinished {
        ok: bool,
        email: String,
        session: Option<boost_updater::AuthSession>,
        is_admin: bool,
        role_label: String,
        message: String,
    },
    /// Supabase paket yayınlama sonucu.
    PublishFinished { ok: bool, message: String },
    /// Topluluk kütüphanesi listesi yüklendi.
    LibrariesLoaded {
        ok: bool,
        libraries: Vec<boost_updater::CommunityLibrary>,
        message: String,
    },
    /// Topluluk kütüphanesi yükleme sonucu.
    LibraryPublished {
        ok: bool,
        library: Option<boost_updater::CommunityLibrary>,
        message: String,
    },
    /// Topluluk kütüphanesi indirme/kurulum sonucu.
    LibraryDownloaded {
        ok: bool,
        name: String,
        dest_dir: Option<PathBuf>,
        message: String,
    },
}

/// Derleme hedef türü (`cmp.exe` argüman eşlemesi).
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum BuildTarget {
    Exe,
    Dll,
    Bib,
    InspectBcfmlzu,
    RunGui,
    /// `Ctrl+5`: Önce EXE derler; yalnızca derleme başarılıysa üretilen EXE'yi çalıştırır.
    BuildAndRun,
}

impl BuildTarget {
    /// Türkçe başlık etiketi.
    pub const fn label(self) -> &'static str {
        match self {
            Self::Exe => "EXE Derleme",
            Self::Dll => "DLL Derleme",
            Self::Bib => "BIB Paketleme",
            Self::InspectBcfmlzu => "BCFMLZU İnceleme",
            Self::RunGui => "GUI Çalıştırma",
            Self::BuildAndRun => "Derle ve Çalıştır",
        }
    }
}

/// Verilen derleme veya çalıştırma görevini ayrı bir iş parçacığında (`std::thread::spawn`) başlatır.
///
/// Neden ayrı thread? `cmp.exe` PE64/BIB üretimi veya GUI süreci başlatma sırasında
/// UI thread asla bloke edilmez; tüm stdout/stderr satırları `mpsc::Sender<WorkerEvent>`
/// üzerinden ana görünüme aktarılır.
pub fn spawn_build_job(
    target: BuildTarget,
    compiler_path: Option<PathBuf>,
    source_path: PathBuf,
    working_dir: PathBuf,
    bcfmlzu_ini: Option<PathBuf>,
    tx: Sender<WorkerEvent>,
) {
    thread::spawn(move || {
        let Some(cmp_exe) = compiler_path else {
            let _ = tx.send(WorkerEvent::Log(LogEntry::new(
                LogLevel::Error,
                format!("[{}] cmp.exe bulunamadı. Beklenen: C:\\Boost\\dist\\win-x64\\cmp.exe", target.label()),
            )));
            let _ = tx.send(WorkerEvent::BuildFinished {
                ok: false,
                label: target.label().to_string(),
            });
            return;
        };

        let effective_src = resolve_build_source(&source_path, &working_dir, target);
        let mut cmd = Command::new(&cmp_exe);
        cmd.current_dir(&working_dir);

        let desc = match target {
            BuildTarget::Exe | BuildTarget::BuildAndRun => {
                cmd.arg(&effective_src);
                format!("{} {}", cmp_exe.display(), effective_src.display())
            }
            BuildTarget::Dll => {
                cmd.arg(&effective_src).arg("--dll");
                format!("{} {} --dll", cmp_exe.display(), effective_src.display())
            }
            BuildTarget::Bib => {
                cmd.arg(&effective_src).arg("--bib");
                format!("{} {} --bib", cmp_exe.display(), effective_src.display())
            }
            BuildTarget::InspectBcfmlzu => {
                let target_bib = find_first_bib(&working_dir).unwrap_or_else(|| effective_src.clone());
                cmd.arg("--inspect-bib").arg(&target_bib);
                let ini_note = bcfmlzu_ini
                    .as_ref()
                    .map(|p| format!(" (BCFMLZU: {})", p.display()))
                    .unwrap_or_default();
                format!("{} --inspect-bib {}{}", cmp_exe.display(), target_bib.display(), ini_note)
            }
            BuildTarget::RunGui => {
                // Mevcut derlenmiş EXE varsa doğrudan çalıştır; yoksa `cmp.exe` ile GUI hedefini başlat.
                if let Some(exe_path) = matching_exe(&effective_src, &working_dir) {
                    match Command::new(&exe_path).current_dir(&working_dir).spawn() {
                        Ok(child) => {
                            let _ = tx.send(WorkerEvent::Log(LogEntry::new(
                                LogLevel::Success,
                                format!("[GUI] Çalıştırıldı: {} (PID: {})", exe_path.display(), child.id()),
                            )));
                            let _ = tx.send(WorkerEvent::BuildFinished {
                                ok: true,
                                label: target.label().to_string(),
                            });
                        }
                        Err(err) => {
                            let _ = tx.send(WorkerEvent::Log(LogEntry::new(
                                LogLevel::Error,
                                format!("[GUI] Başlatma hatası ({}): {}", exe_path.display(), err),
                            )));
                            let _ = tx.send(WorkerEvent::BuildFinished {
                                ok: false,
                                label: target.label().to_string(),
                            });
                        }
                    }
                    return;
                }
                cmd.arg(&effective_src).arg("--run");
                format!("{} {} --run", cmp_exe.display(), effective_src.display())
            }
        };

        let _ = tx.send(WorkerEvent::Log(LogEntry::new(
            LogLevel::Info,
            format!("[{}] Çalıştırılıyor: {}", target.label(), desc),
        )));

        match cmd.output() {
            Ok(output) => {
                let stdout = String::from_utf8_lossy(&output.stdout);
                let stderr = String::from_utf8_lossy(&output.stderr);
                for line in stdout.lines().filter(|l| !l.trim().is_empty()) {
                    let _ = tx.send(WorkerEvent::Log(LogEntry::new(LogLevel::Info, line.to_string())));
                }
                for line in stderr.lines().filter(|l| !l.trim().is_empty()) {
                    let _ = tx.send(WorkerEvent::Log(LogEntry::new(LogLevel::Warning, line.to_string())));
                }
                let ok = output.status.success();
                let level = if ok { LogLevel::Success } else { LogLevel::Error };
                let code = output.status.code().unwrap_or(-1);
                let _ = tx.send(WorkerEvent::Log(LogEntry::new(
                    level,
                    format!(
                        "[{}] {} (çıkış kodu: {}).",
                        target.label(),
                        if ok { "Tamamlandı" } else { "Başarısız oldu" },
                        code
                    ),
                )));

                // Ctrl+5 (`BuildAndRun`): derleme başarılıysa EXE'yi sıralı (yarışsız) başlat.
                if ok && target == BuildTarget::BuildAndRun {
                    if let Some(exe_path) = matching_exe(&effective_src, &working_dir) {
                        match Command::new(&exe_path).current_dir(&working_dir).spawn() {
                            Ok(child) => {
                                let _ = tx.send(WorkerEvent::Log(LogEntry::new(
                                    LogLevel::Success,
                                    format!(
                                        "[Ctrl+5] Başlatıldı: {} (PID: {})",
                                        exe_path.display(),
                                        child.id()
                                    ),
                                )));
                            }
                            Err(err) => {
                                let _ = tx.send(WorkerEvent::Log(LogEntry::new(
                                    LogLevel::Error,
                                    format!(
                                        "[Ctrl+5] EXE başlatılamadı ({}): {}",
                                        exe_path.display(),
                                        err
                                    ),
                                )));
                                let _ = tx.send(WorkerEvent::BuildFinished {
                                    ok: false,
                                    label: target.label().to_string(),
                                });
                                return;
                            }
                        }
                    } else {
                        let _ = tx.send(WorkerEvent::Log(LogEntry::new(
                            LogLevel::Warning,
                            format!(
                                "[Ctrl+5] Derleme tamamlandı ancak çalıştırılabilir .exe bulunamadı ({}).",
                                working_dir.display()
                            ),
                        )));
                    }
                }

                let _ = tx.send(WorkerEvent::BuildFinished {
                    ok,
                    label: target.label().to_string(),
                });
            }
            Err(err) => {
                let _ = tx.send(WorkerEvent::Log(LogEntry::new(
                    LogLevel::Error,
                    format!("[{}] Süreç başlatılamadı: {}", target.label(), err),
                )));
                let _ = tx.send(WorkerEvent::BuildFinished {
                    ok: false,
                    label: target.label().to_string(),
                });
            }
        }
    });
}

/// Aktif dosya `.bst` değilse proje klasöründeki uygun `.bst` giriş dosyasını seçer.
fn resolve_build_source(source: &Path, working_dir: &Path, target: BuildTarget) -> PathBuf {
    let ext = source
        .extension()
        .and_then(|e| e.to_str())
        .unwrap_or("")
        .to_ascii_lowercase();
    if ext == "bst" || target == BuildTarget::InspectBcfmlzu {
        return source.to_path_buf();
    }
    let yeni_bst = working_dir.join("yeni.bst");
    if yeni_bst.is_file() {
        return yeni_bst;
    }
    if let Ok(entries) = std::fs::read_dir(working_dir) {
        for entry in entries.flatten() {
            let path = entry.path();
            if path.extension().and_then(|e| e.to_str()).map(|e| e.eq_ignore_ascii_case("bst")).unwrap_or(false) {
                return path;
            }
        }
    }
    source.to_path_buf()
}

/// Proje dizinindeki ilk `.bib` dosyasını bulur.
fn find_first_bib(working_dir: &Path) -> Option<PathBuf> {
    let default_bib = working_dir.join("boostcode.bib");
    if default_bib.is_file() {
        return Some(default_bib);
    }
    std::fs::read_dir(working_dir)
        .ok()?
        .flatten()
        .map(|e| e.path())
        .find(|p| p.extension().and_then(|e| e.to_str()).map(|e| e.eq_ignore_ascii_case("bib")).unwrap_or(false))
}

/// Seçili `.bst` dosyasına karşılık gelen `.exe` çıktısını (varsa) döndürür.
fn matching_exe(source: &Path, working_dir: &Path) -> Option<PathBuf> {
    if source.extension().and_then(|e| e.to_str()).map(|e| e.eq_ignore_ascii_case("exe")).unwrap_or(false)
        && source.is_file()
    {
        return Some(source.to_path_buf());
    }
    if let Some(stem) = source.file_stem() {
        let candidate = working_dir.join(format!("{}.exe", stem.to_string_lossy()));
        if candidate.is_file() {
            return Some(candidate);
        }
    }
    let fallback = working_dir.join("yeni.exe");
    if fallback.is_file() {
        return Some(fallback);
    }
    None
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn command_registry_contains_core_ide_actions() {
        assert!(find_command(CommandId::BuildExe).is_some());
        assert!(find_command(CommandId::BuildDll).is_some());
        assert!(find_command(CommandId::BuildBib).is_some());
        assert!(find_command(CommandId::RunGui).is_some());
        assert!(find_command(CommandId::CheckUpdates).is_some());
        assert!(find_command(CommandId::OpenPublisher).is_some());
        assert!(find_command(CommandId::SaveFile).is_some());
        assert!(find_command(CommandId::NewFile).is_some());
    }
}
