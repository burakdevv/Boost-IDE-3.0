//! # app.rs — Boost IDE 3.0 Ana GPUI Masaüstü Görünümü
//!
//! @file    app.rs
//! @module  UI.App
//! @purpose Modern Dark temalı tam Boost IDE 3.0 kabuğunu GPUI 0.3.0 ile çizer:
//!          1. Üst araç çubuğu (Start, EXE/DLL/BIB Derle, GUI, Kütüphaneler,
//!             Güncelleme Kontrol, Hesap & Admin Yayınla)
//!          2. Sol Explorer paneli (dosya rozetleri + sağ tık bağlam menüsü)
//!          3. Orta sekme çubuğu (sekme sağ tık) + tam düzenlenebilir sözdizimi
//!             renklendirmeli kod editörü (`Ctrl+A/C/X/V/Z/Y/B/5/S/N/L`, sağ tık)
//!          4. Alt Çıktı / Terminal paneli (sağ tık + canlı `cmp.exe` ve Supabase logları)
//!          5. Sağ Denetçi (Inspector) paneli (Güvenlik DLL'leri, Sunucu & Hesap, Outline)
//!          6. Yumuşak 150–220ms `ease-out` geçişler ve toast bildirimleri
//!          7. Açılış güncelleme modalı, Hesap/Kayıt/Admin Yayıncı modalı ve
//!             Topluluk Kütüphane Yükleme/İndirme modalı

use std::path::PathBuf;
use std::sync::mpsc::{self, Receiver, Sender};
use std::time::Duration;

use gpui::{
    App, ClipboardItem, Context, FocusHandle, Focusable, FontWeight, IntoElement, KeyDownEvent,
    MouseButton, MouseDownEvent, Point, Render, SharedString, Window, div, prelude::*, px,
};

use crate::commands::{BuildTarget, LogEntry, LogLevel, WorkerEvent, spawn_build_job};
use crate::editor::EditorBuffer;
use crate::libraries_ui::{LibrariesModalState, LibraryTab};
use crate::syntax::{BoostLang, tokenize_line};
use crate::theme::{CursorPreset, DARK, SyntaxPreset, file_badge, hex, hex_alpha, radius, spacing};
use crate::transitions::UiTransitions;
use crate::updater_bridge::{
    spawn_apply_update, spawn_publish_release, spawn_supabase_google_login, spawn_supabase_login,
    spawn_supabase_signup, spawn_update_check,
};
use crate::workspace::{OutlineSymbol, Workspace, WorkspaceFile, extract_outline};

/// Editörde açık olan tekil sekme verisi.
struct OpenTab {
    title: String,
    path: PathBuf,
    extension: String,
    buffer: EditorBuffer,
}

/// Bağlam menüsü türü (Explorer, Editör, Sekme, Terminal).
enum ContextMenuKind {
    Explorer {
        path: PathBuf,
        name: String,
        is_text: bool,
    },
    Editor,
    Tab {
        tab_index: usize,
        path: PathBuf,
        name: String,
    },
    Terminal,
}

/// Sağ tık ile açılan bağlam menüsü durumu.
struct ContextMenuState {
    kind: ContextMenuKind,
    position: Point<gpui::Pixels>,
}

/// Klavye girdisinin yönlendirileceği aktif alan.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub(crate) enum ActiveField {
    Editor,
    QuickAppend,
    NewFileName,
    LoginEmail,
    LoginPassword,
    SignUpDisplayName,
    PublishVersion,
    PublishNotes,
    LibName,
    LibVersion,
    LibSummary,
    LibAuthor,
    LibDllPath,
    LibReadmePath,
    LibRulesPath,
    LibBoostUrl,
    LibCppUrl,
}

/// Hesap / Admin Yayıncı modalı sekmesi.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum AccountTab {
    Login,
    SignUp,
    Publish,
}

/// Açılışta ve "Güncelleme Kontrol" tıklamasında gösterilen güncelleme durumu.
struct UpdateModalState {
    visible: bool,
    release_id: Option<String>,
    latest_version: String,
    release_notes: String,
    status_label: String,
    installing: bool,
}

/// Supabase hesap, kayıt ve admin EXE/DLL yayınlama modal durumu.
pub(crate) struct PublisherModalState {
    pub(crate) visible: bool,
    tab: AccountTab,
    pub(crate) email: String,
    password: String,
    display_name: String,
    version: String,
    release_notes: String,
    is_mandatory: bool,
    pub(crate) session: Option<boost_updater::AuthSession>,
    is_admin: bool,
    role_label: String,
    status_message: String,
    is_error: bool,
    busy: bool,
}

/// Boost IDE 3.0 ana uygulama durumu (`Render` uygulayan kök GPUI görünümü).
pub struct BoostIdeApp {
    focus_handle: FocusHandle,
    pub(crate) workspace: Workspace,
    tabs: Vec<OpenTab>,
    active_tab: usize,
    outline: Vec<OutlineSymbol>,
    logs: Vec<LogEntry>,
    pub(crate) worker_tx: Sender<WorkerEvent>,
    worker_rx: Receiver<WorkerEvent>,
    show_sidebar: bool,
    show_terminal: bool,
    show_inspector: bool,
    syntax_preset: SyntaxPreset,
    cursor_preset: CursorPreset,
    context_menu: Option<ContextMenuState>,
    update_modal: UpdateModalState,
    pub(crate) publisher_modal: PublisherModalState,
    pub(crate) libraries_modal: LibrariesModalState,
    pub(crate) transitions: UiTransitions,
    show_new_file_bar: bool,
    new_file_name: String,
    quick_append_text: String,
    pub(crate) active_field: ActiveField,
    form_select_all_field: Option<ActiveField>,
    build_in_flight: bool,
    last_status: String,
}

impl Focusable for BoostIdeApp {
    fn focus_handle(&self, _cx: &App) -> FocusHandle {
        self.focus_handle.clone()
    }
}

impl BoostIdeApp {
    /// Gerçek çalışma alanını yükler, ilk Boost dosyasını açar, yumuşak geçiş
    /// zamanlayıcısını ve açılış Supabase güncelleme kontrolünü başlatır.
    pub fn new(window: &mut Window, cx: &mut Context<Self>) -> Self {
        let workspace = Workspace::load_default();
        let (worker_tx, worker_rx) = mpsc::channel();
        let focus_handle = cx.focus_handle();

        window.focus(&focus_handle, cx);

        let mut logs = Vec::with_capacity(64);
        logs.push(LogEntry::new(
            LogLevel::Success,
            format!(
                "Boost IDE 3.0 (GPUI 0.3.0 / Saf Rust) başlatıldı — Proje: {}",
                workspace.root.display()
            ),
        ));
        logs.push(LogEntry::new(
            LogLevel::Info,
            "Kısayollar: Ctrl+A Seç | Ctrl+C Kopyala | Ctrl+X Kes | Ctrl+V Yapıştır | Ctrl+Z Geri Al | Ctrl+Y Yinele | Ctrl+B Gezgin | Ctrl+5 Çalıştır | Ctrl+L Kütüphaneler",
        ));
        if let Some(cmp) = &workspace.compiler_path {
            logs.push(LogEntry::new(
                LogLevel::Info,
                format!("Derleyici hazır: {}", cmp.display()),
            ));
        } else {
            logs.push(LogEntry::new(
                LogLevel::Warning,
                "cmp.exe bulunamadı. Beklenen: C:\\Boost\\dist\\win-x64\\cmp.exe",
            ));
        }
        for dll in &workspace.security_dlls {
            if dll.present {
                logs.push(LogEntry::new(
                    LogLevel::Success,
                    format!("[Güvenlik DLL] {} hazır ({} KB)", dll.name, dll.size_bytes / 1024),
                ));
            } else {
                logs.push(LogEntry::new(
                    LogLevel::Warning,
                    format!("[Güvenlik DLL] {} henüz bulunamadı", dll.name),
                ));
            }
        }

        let mut tabs = Vec::new();
        let mut outline = Vec::new();
        if let Some(entry) = workspace.default_entry_file().cloned() {
            if let Ok(content) = Workspace::read_file_text(&entry.path) {
                outline = extract_outline(&content);
                tabs.push(OpenTab {
                    title: entry.name,
                    path: entry.path,
                    extension: entry.extension,
                    buffer: EditorBuffer::new(content),
                });
            }
        }

        let initial_email = std::env::var("BOOST_SUPABASE_EMAIL").unwrap_or_default();
        let initial_password = std::env::var("BOOST_SUPABASE_PASSWORD").unwrap_or_default();
        let initial_version = workspace.supabase_config.current_version.clone();

        let mut app = Self {
            focus_handle,
            workspace,
            tabs,
            active_tab: 0,
            outline,
            logs,
            worker_tx,
            worker_rx,
            show_sidebar: true,
            show_terminal: true,
            show_inspector: true,
            syntax_preset: SyntaxPreset::ModernDark,
            cursor_preset: CursorPreset::Bar,
            context_menu: None,
            update_modal: UpdateModalState {
                visible: false,
                release_id: None,
                latest_version: initial_version.clone(),
                release_notes: "Yeni sürüm kontrol ediliyor...".to_string(),
                status_label: "Kontrol ediliyor...".to_string(),
                installing: false,
            },
            publisher_modal: PublisherModalState {
                visible: false,
                tab: AccountTab::Login,
                email: initial_email,
                password: initial_password,
                display_name: String::new(),
                version: initial_version,
                release_notes: "Boost IDE 3.0 tam güncelleme paketi.".to_string(),
                is_mandatory: false,
                session: None,
                is_admin: false,
                role_label: "Misafir".to_string(),
                status_message: "Sunucuya giriş yap veya yeni hesap oluştur.".to_string(),
                is_error: false,
                busy: false,
            },
            libraries_modal: LibrariesModalState::default(),
            transitions: UiTransitions::new(),
            show_new_file_bar: false,
            new_file_name: String::new(),
            quick_append_text: String::new(),
            active_field: ActiveField::Editor,
            form_select_all_field: None,
            build_in_flight: false,
            last_status: "Hazır".to_string(),
        };

        // Arka plan olaylarını topla ve aktif geçiş varsa 16ms, boştayken 80ms aralıkla yenile.
        cx.spawn(async move |this, cx| {
            let mut fast_tick = false;
            loop {
                let wait_ms = if fast_tick { 16 } else { 80 };
                cx.background_executor()
                    .timer(Duration::from_millis(wait_ms))
                    .await;
                let mut next_fast = false;
                let keep_alive = this
                    .update(cx, |view, cx| {
                        let events_dirty = view.drain_worker_events();
                        let anim_dirty = view.transitions.tick_all();
                        next_fast = view.transitions.is_busy();
                        if events_dirty || anim_dirty {
                            cx.notify();
                        }
                    })
                    .is_ok();
                if !keep_alive {
                    break;
                }
                fast_tick = next_fast;
            }
        })
        .detach();

        app.trigger_update_check();
        app
    }

    /// Arka plan kanalındaki tüm bekleyen olayları UI durumuna işler.
    fn drain_worker_events(&mut self) -> bool {
        let mut changed = false;
        while let Ok(event) = self.worker_rx.try_recv() {
            changed = true;
            match event {
                WorkerEvent::Log(entry) => {
                    self.push_log(entry.level, entry.message);
                }
                WorkerEvent::BuildFinished { ok, label } => {
                    self.build_in_flight = false;
                    self.last_status = if ok {
                        format!("{} tamamlandı", label)
                    } else {
                        format!("{} başarısız", label)
                    };
                    self.transitions
                        .show_toast(self.last_status.clone(), !ok);
                    self.workspace.refresh();
                }
                WorkerEvent::UpdateCheckFinished {
                    has_update,
                    release_id,
                    latest_version,
                    release_notes,
                    summary,
                } => {
                    self.update_modal.release_id = release_id;
                    self.update_modal.latest_version = latest_version;
                    self.update_modal.release_notes = release_notes;
                    self.update_modal.status_label = summary.clone();
                    self.last_status = summary;
                    if has_update {
                        self.close_other_modals();
                        self.update_modal.visible = true;
                        self.transitions.modal_alpha.set_target(1.0);
                    }
                }
                WorkerEvent::UpdateInstallFinished { ok, message } => {
                    self.update_modal.installing = false;
                    self.update_modal.status_label = message.clone();
                    self.last_status = if ok {
                        "Güncelleme kuruldu".to_string()
                    } else {
                        "Güncelleme başarısız".to_string()
                    };
                    self.transitions.show_toast(message, !ok);
                }
                WorkerEvent::LoginFinished {
                    ok,
                    email,
                    session,
                    is_admin,
                    role_label,
                    message,
                } => {
                    self.publisher_modal.busy = false;
                    self.publisher_modal.is_error = !ok;
                    self.publisher_modal.status_message = message.clone();
                    if ok {
                        self.publisher_modal.email = email;
                        self.publisher_modal.session = session;
                        self.publisher_modal.is_admin = is_admin;
                        self.publisher_modal.role_label = role_label;
                        if is_admin {
                            self.publisher_modal.tab = AccountTab::Publish;
                        }
                        self.transitions.show_toast(message, false);
                    } else {
                        self.transitions.show_toast(message, true);
                    }
                }
                WorkerEvent::SignUpFinished {
                    ok,
                    email,
                    session,
                    is_admin,
                    role_label,
                    message,
                } => {
                    self.publisher_modal.busy = false;
                    self.publisher_modal.is_error = !ok;
                    self.publisher_modal.status_message = message.clone();
                    if ok {
                        self.publisher_modal.email = email;
                        if session.is_some() {
                            self.publisher_modal.session = session;
                            self.publisher_modal.is_admin = is_admin;
                        }
                        self.publisher_modal.role_label = role_label;
                    }
                    self.transitions.show_toast(message, !ok);
                }
                WorkerEvent::PublishFinished { ok, message } => {
                    self.publisher_modal.busy = false;
                    self.publisher_modal.is_error = !ok;
                    self.publisher_modal.status_message = message.clone();
                    self.transitions.show_toast(message, !ok);
                }
                WorkerEvent::LibrariesLoaded {
                    ok,
                    libraries,
                    message,
                } => {
                    self.libraries_modal.loading = false;
                    self.libraries_modal.is_error = !ok;
                    self.libraries_modal.status_message = message;
                    if ok {
                        self.libraries_modal.libraries = libraries;
                    }
                }
                WorkerEvent::LibraryPublished {
                    ok,
                    library,
                    message,
                } => {
                    self.libraries_modal.busy = false;
                    self.libraries_modal.is_error = !ok;
                    self.libraries_modal.status_message = message.clone();
                    if ok {
                        if let Some(lib) = library {
                            self.libraries_modal.libraries.insert(0, lib);
                        }
                        self.libraries_modal.form_name.clear();
                        self.libraries_modal.form_summary.clear();
                        self.libraries_modal.form_dll_path.clear();
                        self.libraries_modal.form_readme_path.clear();
                        self.libraries_modal.form_rules_path.clear();
                        self.libraries_modal.form_boost_url.clear();
                        self.libraries_modal.form_cpp_url.clear();
                        self.libraries_modal.tab = LibraryTab::Browse;
                        self.active_field = ActiveField::Editor;
                    }
                    self.transitions.show_toast(message, !ok);
                }
                WorkerEvent::LibraryDownloaded {
                    ok,
                    name,
                    dest_dir,
                    message,
                } => {
                    self.libraries_modal.busy = false;
                    self.libraries_modal.is_error = !ok;
                    self.libraries_modal.status_message = message.clone();
                    if ok {
                        if let Some(dir) = dest_dir {
                            self.last_status = format!("Kuruldu: {} -> {}", name, dir.display());
                        }
                        self.workspace.refresh();
                        self.refresh_libraries_list();
                    }
                    self.transitions.show_toast(message, !ok);
                }
            }
        }
        changed
    }

    fn push_log(&mut self, level: LogLevel, message: impl Into<String>) {
        const MAX_LOGS: usize = 300;
        if self.logs.len() >= MAX_LOGS {
            let drop_count = self.logs.len() - MAX_LOGS + 1;
            self.logs.drain(0..drop_count);
        }
        self.logs.push(LogEntry::new(level, message));
    }

    fn toggle_sidebar(&mut self) {
        self.show_sidebar = !self.show_sidebar;
        self.transitions
            .sidebar
            .set_target(if self.show_sidebar { 1.0 } else { 0.0 });
    }

    fn toggle_inspector(&mut self) {
        self.show_inspector = !self.show_inspector;
        self.transitions
            .inspector
            .set_target(if self.show_inspector { 1.0 } else { 0.0 });
    }

    fn toggle_terminal(&mut self) {
        self.show_terminal = !self.show_terminal;
        self.transitions
            .terminal
            .set_target(if self.show_terminal { 1.0 } else { 0.0 });
    }

    pub(crate) fn close_other_modals(&mut self) {
        self.update_modal.visible = false;
        self.publisher_modal.visible = false;
        self.libraries_modal.visible = false;
        self.context_menu = None;
        self.form_select_all_field = None;
    }

    fn is_modal_open(&self) -> bool {
        self.update_modal.visible || self.publisher_modal.visible || self.libraries_modal.visible
    }

    fn focus_active_account_field(&mut self) {
        self.active_field = match self.publisher_modal.tab {
            AccountTab::Login => ActiveField::LoginEmail,
            AccountTab::SignUp => ActiveField::SignUpDisplayName,
            AccountTab::Publish => ActiveField::PublishVersion,
        };
    }

    fn open_context_menu(&mut self, kind: ContextMenuKind, position: Point<gpui::Pixels>) {
        self.context_menu = Some(ContextMenuState { kind, position });
        self.transitions.context_menu_alpha.set_target(1.0);
    }

    fn open_file(&mut self, file: &WorkspaceFile) {
        if !file.is_text {
            self.push_log(
                LogLevel::Info,
                format!(
                    "[Dosya] İkili dosya seçildi: {} ({} bayt)",
                    file.name, file.size_bytes
                ),
            );
            self.last_status = format!("{} seçildi (ikili)", file.name);
            return;
        }
        if let Some(existing_idx) = self.tabs.iter().position(|t| t.path == file.path) {
            self.active_tab = existing_idx;
            self.rebuild_outline();
            self.last_status = format!("Açıldı: {}", file.name);
            return;
        }
        match Workspace::read_file_text(&file.path) {
            Ok(content) => {
                self.tabs.push(OpenTab {
                    title: file.name.clone(),
                    path: file.path.clone(),
                    extension: file.extension.clone(),
                    buffer: EditorBuffer::new(content),
                });
                self.active_tab = self.tabs.len() - 1;
                self.rebuild_outline();
                self.last_status = format!("Açıldı: {}", file.name);
            }
            Err(err) => self.push_log(LogLevel::Error, err),
        }
    }

    fn close_tab(&mut self, index: usize) {
        if index >= self.tabs.len() {
            return;
        }
        self.tabs.remove(index);
        if self.tabs.is_empty() {
            self.active_tab = 0;
        } else if self.active_tab >= self.tabs.len() {
            self.active_tab = self.tabs.len() - 1;
        }
        self.rebuild_outline();
    }

    fn rebuild_outline(&mut self) {
        if let Some(tab) = self.tabs.get(self.active_tab) {
            self.outline = extract_outline(tab.buffer.content());
        } else {
            self.outline.clear();
        }
    }

    fn save_active_tab(&mut self) {
        self.save_tab_at(self.active_tab);
    }

    fn save_tab_at(&mut self, idx: usize) {
        let Some(tab) = self.tabs.get_mut(idx) else {
            self.push_log(LogLevel::Warning, "Kaydedilecek açık sekme yok.");
            return;
        };
        match Workspace::save_file_text(&tab.path, tab.buffer.content()) {
            Ok(()) => {
                tab.buffer.mark_clean();
                let msg = format!("Kaydedildi: {}", tab.title);
                self.push_log(LogLevel::Success, format!("[Dosya] {}", msg));
                self.last_status = msg.clone();
                self.transitions.show_toast(msg, false);
                self.workspace.refresh();
            }
            Err(err) => {
                self.push_log(LogLevel::Error, err.clone());
                self.transitions.show_toast(err, true);
            }
        }
    }

    fn append_quick_line(&mut self) {
        let text = self.quick_append_text.clone();
        if text.is_empty() {
            return;
        }
        let Some(tab) = self.tabs.get_mut(self.active_tab) else {
            return;
        };
        tab.buffer.append_line(&text);
        self.quick_append_text.clear();
        self.rebuild_outline();
        self.last_status = "Satır eklendi (Ctrl+S ile kaydet)".to_string();
    }

    fn create_file_from_bar(&mut self) {
        let name = self.new_file_name.trim().to_string();
        if name.is_empty() {
            return;
        }
        match self.workspace.create_new_file(&name) {
            Ok(path) => {
                self.new_file_name.clear();
                self.show_new_file_bar = false;
                self.active_field = ActiveField::Editor;
                self.push_log(
                    LogLevel::Success,
                    format!("[Dosya] Oluşturuldu: {}", path.display()),
                );
                if let Some(wf) = self.workspace.files.iter().find(|f| f.path == path).cloned() {
                    self.open_file(&wf);
                }
            }
            Err(err) => self.push_log(LogLevel::Error, err),
        }
    }

    fn run_build(&mut self, target: BuildTarget, explicit_path: Option<PathBuf>) {
        let source = explicit_path
            .or_else(|| self.tabs.get(self.active_tab).map(|t| t.path.clone()))
            .or_else(|| self.workspace.default_entry_file().map(|f| f.path.clone()));
        let Some(src_path) = source else {
            self.push_log(LogLevel::Warning, "Derlenecek kaynak dosya bulunamadı.");
            return;
        };

        self.show_terminal = true;
        self.transitions.terminal.set_target(1.0);
        self.build_in_flight = true;
        self.last_status = format!("{} çalışıyor...", target.label());
        spawn_build_job(
            target,
            self.workspace.compiler_path.clone(),
            src_path,
            self.workspace.root.clone(),
            self.workspace.bcfmlzu_ini_path.clone(),
            self.worker_tx.clone(),
        );
    }

    fn run_project_ctrl5(&mut self) {
        // Değişiklik varsa önce kaydet; ardından EXE derle ve yalnızca başarılıysa çalıştır (yarışsız).
        if let Some(tab) = self.tabs.get(self.active_tab) {
            if tab.buffer.is_dirty() {
                self.save_active_tab();
            }
        }
        self.transitions
            .show_toast("Ctrl+5: Derleme ve çalıştırma başlatıldı.", false);
        self.run_build(BuildTarget::BuildAndRun, None);
    }

    fn trigger_update_check(&mut self) {
        self.update_modal.status_label = "Kontrol ediliyor...".to_string();
        self.last_status = "Güncelleme kontrol ediliyor...".to_string();
        spawn_update_check(self.workspace.supabase_config.clone(), self.worker_tx.clone());
    }

    fn trigger_login(&mut self) {
        self.publisher_modal.busy = true;
        self.publisher_modal.is_error = false;
        self.publisher_modal.status_message = "Oturum açılıyor...".to_string();
        spawn_supabase_login(
            self.workspace.supabase_config.clone(),
            self.publisher_modal.email.clone(),
            self.publisher_modal.password.clone(),
            self.worker_tx.clone(),
        );
    }

    fn trigger_google_login(&mut self) {
        self.publisher_modal.busy = true;
        self.publisher_modal.is_error = false;
        self.publisher_modal.status_message =
            "Tarayıcıda Google girişi bekleniyor...".to_string();
        spawn_supabase_google_login(
            self.workspace.supabase_config.clone(),
            self.worker_tx.clone(),
        );
    }

    fn trigger_signup(&mut self) {
        self.publisher_modal.busy = true;
        self.publisher_modal.is_error = false;
        self.publisher_modal.status_message = "Sunucuya kaydolunuyor...".to_string();
        spawn_supabase_signup(
            self.workspace.supabase_config.clone(),
            self.publisher_modal.email.clone(),
            self.publisher_modal.password.clone(),
            self.publisher_modal.display_name.clone(),
            self.worker_tx.clone(),
        );
    }

    fn trigger_publish(&mut self) {
        let Some(session) = self.publisher_modal.session.clone() else {
            self.publisher_modal.is_error = true;
            self.publisher_modal.status_message =
                "Önce Supabase hesabıyla giriş yapmalısın.".to_string();
            return;
        };
        if !self.publisher_modal.is_admin {
            self.publisher_modal.is_error = true;
            self.publisher_modal.status_message =
                "Tam güncelleme yayınlama yetkisi yalnızca doğrulanmış admin hesaplarına (bro635756@gmail.com, wenitorsoftware@gmail.com) aittir."
                    .to_string();
            self.transitions.show_toast("Admin yetkisi gerekli.", true);
            return;
        }

        // Tam güncelleme paketi: önce çalışan .exe klasörünü tara, sonra dist ve release çıktılarına bak.
        let mut search_dirs: Vec<PathBuf> = Vec::new();
        if let Ok(exe_path) = std::env::current_exe() {
            if let Some(parent) = exe_path.parent() {
                search_dirs.push(parent.to_path_buf());
            }
        }
        search_dirs.push(PathBuf::from(r"C:\Boost\dist\win-x64"));
        search_dirs.push(PathBuf::from(r"C:\Boost\boost_ide_3\target\release"));

        let target_names = [
            "BoostIDE-3.0.exe",
            "BoostInstaller-3.0.exe",
            "boost_ide_gpui.exe",
            "security32.dll",
            "security64.dll",
            "windows32-cw2-boost.dll",
            "cmp.exe",
        ];
        let mut files: Vec<PathBuf> = Vec::new();
        for dir in &search_dirs {
            for name in &target_names {
                let p = dir.join(name);
                if p.is_file()
                    && !files
                        .iter()
                        .any(|existing| existing.file_name().unwrap_or_default() == *name)
                {
                    files.push(p);
                }
            }
        }
        if files.is_empty() {
            if let Some(exe) = self.workspace.files.iter().find(|f| f.extension == "exe") {
                files.push(exe.path.clone());
            }
        }

        self.publisher_modal.busy = true;
        self.publisher_modal.is_error = false;
        self.publisher_modal.status_message = format!(
            "{} dosyalık tam güncelleme paketi sunucuya yükleniyor...",
            files.len()
        );
        spawn_publish_release(
            self.workspace.supabase_config.clone(),
            session,
            self.publisher_modal.version.clone(),
            self.publisher_modal.release_notes.clone(),
            self.publisher_modal.is_mandatory,
            files,
            self.worker_tx.clone(),
        );
    }

    fn active_field_mut(&mut self) -> Option<&mut String> {
        match self.active_field {
            ActiveField::QuickAppend => Some(&mut self.quick_append_text),
            ActiveField::NewFileName => Some(&mut self.new_file_name),
            ActiveField::LoginEmail => Some(&mut self.publisher_modal.email),
            ActiveField::LoginPassword => Some(&mut self.publisher_modal.password),
            ActiveField::SignUpDisplayName => Some(&mut self.publisher_modal.display_name),
            ActiveField::PublishVersion => Some(&mut self.publisher_modal.version),
            ActiveField::PublishNotes => Some(&mut self.publisher_modal.release_notes),
            ActiveField::LibName => Some(&mut self.libraries_modal.form_name),
            ActiveField::LibVersion => Some(&mut self.libraries_modal.form_version),
            ActiveField::LibSummary => Some(&mut self.libraries_modal.form_summary),
            ActiveField::LibAuthor => Some(&mut self.libraries_modal.form_author),
            ActiveField::LibDllPath => Some(&mut self.libraries_modal.form_dll_path),
            ActiveField::LibReadmePath => Some(&mut self.libraries_modal.form_readme_path),
            ActiveField::LibRulesPath => Some(&mut self.libraries_modal.form_rules_path),
            ActiveField::LibBoostUrl => Some(&mut self.libraries_modal.form_boost_url),
            ActiveField::LibCppUrl => Some(&mut self.libraries_modal.form_cpp_url),
            ActiveField::Editor => None,
        }
    }

    fn action_select_all(&mut self) {
        if self.active_field == ActiveField::Editor {
            if self.is_modal_open() {
                return;
            }
            if let Some(tab) = self.tabs.get_mut(self.active_tab) {
                tab.buffer.select_all();
                self.last_status = "Tüm kod seçildi (Ctrl+A)".to_string();
                self.transitions.show_toast("Tüm kod seçildi.", false);
            }
        } else {
            self.form_select_all_field = Some(self.active_field);
            self.transitions.show_toast("Alan metni seçildi (Ctrl+A).", false);
        }
    }

    fn action_copy(&mut self, cx: &mut Context<Self>) {
        // Güvenlik: parola alanının düz metnini asla işletim sistemi panosuna kopyalama.
        if self.active_field == ActiveField::LoginPassword {
            self.transitions.show_toast("Parola alanı kopyalanamaz.", true);
            return;
        }
        if let Some(buf) = self.active_field_mut() {
            if !buf.is_empty() {
                let text = buf.clone();
                cx.write_to_clipboard(ClipboardItem::new_string(text));
                self.transitions.show_toast("Alan metni kopyalandı.", false);
            }
            return;
        }
        if self.is_modal_open() {
            return;
        }
        if let Some(tab) = self.tabs.get(self.active_tab) {
            let text = tab.buffer.selected_or_current_line_text();
            cx.write_to_clipboard(ClipboardItem::new_string(text));
            self.last_status = "Panoya kopyalandı (Ctrl+C)".to_string();
            self.transitions.show_toast("Kopyalandı (Ctrl+C)", false);
        }
    }

    fn action_cut(&mut self, cx: &mut Context<Self>) {
        if self.active_field == ActiveField::LoginPassword {
            self.transitions.show_toast("Parola alanı kesilemez.", true);
            return;
        }
        if self.active_field != ActiveField::Editor {
            let field = self.active_field;
            if let Some(buf) = self.active_field_mut() {
                if !buf.is_empty() {
                    let text = std::mem::take(buf);
                    cx.write_to_clipboard(ClipboardItem::new_string(text));
                    if self.form_select_all_field == Some(field) {
                        self.form_select_all_field = None;
                    }
                    self.transitions.show_toast("Alan metni kesildi (Ctrl+X).", false);
                }
            }
            return;
        }
        if self.is_modal_open() {
            return;
        }
        if let Some(tab) = self.tabs.get_mut(self.active_tab) {
            if let Some(text) = tab.buffer.cut_selection() {
                cx.write_to_clipboard(ClipboardItem::new_string(text));
                self.rebuild_outline();
                self.last_status = "Kesildi (Ctrl+X)".to_string();
                self.transitions.show_toast("Kesildi (Ctrl+X)", false);
            }
        }
    }

    fn action_paste(&mut self, cx: &mut Context<Self>) {
        let Some(pasted) = cx.read_from_clipboard().and_then(|item| item.text()) else {
            return;
        };
        if pasted.is_empty() {
            return;
        }
        let field = self.active_field;
        let replace_all = self.form_select_all_field == Some(field);
        if let Some(buf) = self.active_field_mut() {
            let clean = pasted.replace(['\r', '\n'], " ");
            if replace_all {
                *buf = clean;
                self.form_select_all_field = None;
            } else {
                buf.push_str(&clean);
            }
            return;
        }
        if self.is_modal_open() {
            return;
        }
        if let Some(tab) = self.tabs.get_mut(self.active_tab) {
            tab.buffer.insert_text(&pasted);
            self.rebuild_outline();
            self.last_status = "Yapıştırıldı (Ctrl+V)".to_string();
            self.transitions.show_toast("Yapıştırıldı (Ctrl+V)", false);
        }
    }

    fn action_undo(&mut self) {
        if self.active_field == ActiveField::Editor && !self.is_modal_open() {
            if let Some(tab) = self.tabs.get_mut(self.active_tab) {
                if tab.buffer.undo() {
                    self.rebuild_outline();
                    self.last_status = "Geri alındı (Ctrl+Z)".to_string();
                    self.transitions.show_toast("Geri alındı (Ctrl+Z)", false);
                } else {
                    self.transitions.show_toast("Geri alınacak işlem yok.", false);
                }
            }
        }
    }

    fn action_redo(&mut self) {
        if self.active_field == ActiveField::Editor && !self.is_modal_open() {
            if let Some(tab) = self.tabs.get_mut(self.active_tab) {
                if tab.buffer.redo() {
                    self.rebuild_outline();
                    self.last_status = "Yinelendi (Ctrl+Y)".to_string();
                    self.transitions.show_toast("Yinelendi (Ctrl+Y)", false);
                }
            }
        }
    }

    /// Klavye kısayollarını, editör yazımını ve form alanı girdilerini işler.
    fn handle_key_down(&mut self, event: &KeyDownEvent, _window: &mut Window, cx: &mut Context<Self>) {
        let ks = &event.keystroke;
        let key = ks.key.as_str();
        let shift = ks.modifiers.shift;
        // Windows Türkçe Q klavyede AltGr tuşu control+alt bayraklarını birlikte ayarlar;
        // `@`, `{`, `}`, `[`, `]`, `\`, `|` karakterlerinin engellenmemesi için ayrı algılanır.
        let is_alt_gr = ks.modifiers.control && ks.modifiers.alt && ks.key_char.is_some();
        let modal_open = self.is_modal_open();

        // Global Ctrl kısayolları (AltGr hariç).
        if ks.modifiers.control && !ks.modifiers.alt {
            match key {
                "a" | "A" => {
                    self.action_select_all();
                    cx.notify();
                    return;
                }
                "c" | "C" => {
                    self.action_copy(cx);
                    cx.notify();
                    return;
                }
                "x" | "X" => {
                    self.action_cut(cx);
                    cx.notify();
                    return;
                }
                "v" | "V" => {
                    self.action_paste(cx);
                    cx.notify();
                    return;
                }
                "z" | "Z" if !shift && !modal_open => {
                    self.action_undo();
                    cx.notify();
                    return;
                }
                "z" | "Z" if shift && !modal_open => {
                    self.action_redo();
                    cx.notify();
                    return;
                }
                "y" | "Y" if !modal_open => {
                    self.action_redo();
                    cx.notify();
                    return;
                }
                "5" if !modal_open => {
                    self.run_project_ctrl5();
                    cx.notify();
                    return;
                }
                "s" | "S" if !modal_open => {
                    self.save_active_tab();
                    cx.notify();
                    return;
                }
                "b" | "B" if !shift && !modal_open => {
                    self.toggle_sidebar();
                    cx.notify();
                    return;
                }
                "b" | "B" if shift && !modal_open => {
                    self.run_build(BuildTarget::Exe, None);
                    cx.notify();
                    return;
                }
                "`" if !modal_open => {
                    self.toggle_terminal();
                    cx.notify();
                    return;
                }
                "i" | "I" if !modal_open => {
                    self.toggle_inspector();
                    cx.notify();
                    return;
                }
                "n" | "N" if !modal_open => {
                    self.show_new_file_bar = true;
                    self.active_field = ActiveField::NewFileName;
                    cx.notify();
                    return;
                }
                "l" | "L" => {
                    self.open_libraries_modal(LibraryTab::Browse);
                    cx.notify();
                    return;
                }
                _ => {}
            }
        }

        if (key == "f5" || key == "F5") && !modal_open {
            self.run_build(BuildTarget::RunGui, None);
            cx.notify();
            return;
        }
        if (key == "f6" || key == "F6") && !modal_open {
            self.workspace.refresh();
            self.transitions.show_toast("Çalışma alanı yenilendi.", false);
            cx.notify();
            return;
        }
        if key == "escape" || key == "Escape" {
            // En üst katmandan başlayarak kapat: bağlam menüsü -> modal -> yeni dosya çubuğu.
            if self.context_menu.is_some() {
                self.context_menu = None;
                self.transitions.context_menu_alpha.set_target(0.0);
            } else if modal_open {
                self.close_other_modals();
                self.transitions.modal_alpha.set_target(0.0);
                self.active_field = ActiveField::Editor;
            } else if self.show_new_file_bar {
                self.show_new_file_bar = false;
                self.active_field = ActiveField::Editor;
            }
            cx.notify();
            return;
        }

        // Form / metin girdi alanları.
        let current_field = self.active_field;
        let field_selected_all = self.form_select_all_field == Some(current_field);
        if let Some(buf) = self.active_field_mut() {
            if key == "backspace" || key == "Backspace" {
                if field_selected_all {
                    buf.clear();
                    self.form_select_all_field = None;
                } else {
                    buf.pop();
                }
                cx.notify();
                return;
            }
            if key == "delete" || key == "Delete" {
                if field_selected_all {
                    buf.clear();
                    self.form_select_all_field = None;
                    cx.notify();
                }
                return;
            }
            if key == "enter" || key == "Enter" {
                self.form_select_all_field = None;
                match current_field {
                    ActiveField::QuickAppend => self.append_quick_line(),
                    ActiveField::NewFileName => self.create_file_from_bar(),
                    ActiveField::LoginPassword => match self.publisher_modal.tab {
                        AccountTab::SignUp => self.trigger_signup(),
                        _ => self.trigger_login(),
                    },
                    _ => {}
                }
                cx.notify();
                return;
            }
            if is_alt_gr || (!ks.modifiers.control && !ks.modifiers.alt) {
                let inserted = if let Some(ch) = &ks.key_char {
                    Some(ch.as_str())
                } else if key == "space" {
                    Some(" ")
                } else if key.len() == 1 && !is_alt_gr {
                    Some(key)
                } else {
                    None
                };
                if let Some(text) = inserted {
                    if field_selected_all {
                        buf.clear();
                    }
                    buf.push_str(text);
                    if field_selected_all {
                        self.form_select_all_field = None;
                    }
                    cx.notify();
                }
            }
            return;
        }

        // Modal açıkken arka plandaki kod editörüne yazma.
        if modal_open {
            return;
        }

        // Tam kod editörü yazım ve gezinme.
        if let Some(tab) = self.tabs.get_mut(self.active_tab) {
            let mut outline_dirty = false;
            match key {
                "left" | "ArrowLeft" => tab.buffer.move_left(shift),
                "right" | "ArrowRight" => tab.buffer.move_right(shift),
                "up" | "ArrowUp" => tab.buffer.move_up(shift),
                "down" | "ArrowDown" => tab.buffer.move_down(shift),
                "home" | "Home" => tab.buffer.move_home(shift),
                "end" | "End" => tab.buffer.move_end(shift),
                "backspace" | "Backspace" => {
                    tab.buffer.backspace();
                    outline_dirty = true;
                }
                "delete" | "Delete" => {
                    tab.buffer.delete_forward();
                    outline_dirty = true;
                }
                "enter" | "Enter" => {
                    tab.buffer.insert_newline_with_indent();
                    outline_dirty = true;
                }
                "tab" | "Tab" => {
                    tab.buffer.insert_text("    ");
                }
                _ if is_alt_gr || (!ks.modifiers.control && !ks.modifiers.alt) => {
                    if let Some(ch) = &ks.key_char {
                        tab.buffer.insert_text(ch);
                        outline_dirty = true;
                    } else if key == "space" {
                        tab.buffer.insert_text(" ");
                    } else if key.len() == 1 && !is_alt_gr {
                        tab.buffer.insert_text(key);
                        outline_dirty = true;
                    } else {
                        return;
                    }
                }
                _ => return,
            }
            if outline_dirty {
                self.rebuild_outline();
            }
            cx.notify();
        }
    }

    /// Üst araç çubuğu için tek tip Modern Dark eylem düğmesi.
    pub(crate) fn action_button(
        id: &'static str,
        label: &'static str,
        bg_color: u32,
        text_color: u32,
    ) -> gpui::Stateful<gpui::Div> {
        div()
            .id(id)
            .px(px(spacing::SM + 2.0))
            .py(px(spacing::XS + 1.0))
            .rounded(px(radius::SM))
            .bg(hex(bg_color))
            .border_1()
            .border_color(hex_alpha(0xFFFFFF, 0.08))
            .text_xs()
            .font_weight(FontWeight::SEMIBOLD)
            .text_color(hex(text_color))
            .cursor_pointer()
            .hover(move |style| style.bg(hex_alpha(bg_color, 0.85)))
            .child(label)
    }

    /// Üst başlık ve eylem çubuğu.
    fn render_top_bar(&self, cx: &mut Context<Self>) -> impl IntoElement {
        let account_label = if self.publisher_modal.session.is_some() {
            if self.publisher_modal.is_admin {
                "Admin Paneli ✓"
            } else {
                "Hesap / Kayıtlı ✓"
            }
        } else {
            "Giriş / Kaydol"
        };
        let account_color = if self.publisher_modal.is_admin {
            DARK.warning
        } else if self.publisher_modal.session.is_some() {
            DARK.success
        } else {
            DARK.bg_elevated
        };
        let account_text = if self.publisher_modal.session.is_some() {
            0x0E1216
        } else {
            DARK.text_primary
        };

        div()
            .h(px(spacing::TOP_BAR_HEIGHT))
            .w_full()
            .px(px(spacing::MD))
            .flex()
            .items_center()
            .justify_between()
            .bg(hex(DARK.bg_panel))
            .border_b_1()
            .border_color(hex(DARK.border))
            .child(
                div()
                    .flex()
                    .items_center()
                    .gap(px(spacing::SM))
                    .child(
                        div()
                            .px(px(spacing::SM))
                            .py(px(2.0))
                            .rounded(px(radius::SM))
                            .bg(hex(DARK.accent))
                            .text_xs()
                            .font_weight(FontWeight::BOLD)
                            .text_color(hex(0xFFFFFF))
                            .child("B3"),
                    )
                    .child(
                        div()
                            .text_sm()
                            .font_weight(FontWeight::SEMIBOLD)
                            .text_color(hex(DARK.text_primary))
                            .child("Boost IDE 3.0"),
                    )
                    .child(
                        div()
                            .text_xs()
                            .text_color(hex(DARK.text_muted))
                            .child("GPUI 0.3 • Rust"),
                    ),
            )
            .child(
                div()
                    .flex()
                    .items_center()
                    .gap(px(spacing::XS + 2.0))
                    .child(
                        Self::action_button("btn-start", "Start (Ctrl+5)", DARK.success, 0x0B140E)
                            .on_click(cx.listener(|this, _, _, cx| {
                                this.run_project_ctrl5();
                                cx.notify();
                            })),
                    )
                    .child(
                        Self::action_button("btn-exe", "EXE Derle", DARK.accent, 0xFFFFFF)
                            .on_click(cx.listener(|this, _, _, cx| {
                                this.run_build(BuildTarget::Exe, None);
                                cx.notify();
                            })),
                    )
                    .child(
                        Self::action_button("btn-dll", "DLL Derle", DARK.bg_elevated, DARK.text_primary)
                            .on_click(cx.listener(|this, _, _, cx| {
                                this.run_build(BuildTarget::Dll, None);
                                cx.notify();
                            })),
                    )
                    .child(
                        Self::action_button("btn-bib", "BIB Derle", DARK.bg_elevated, DARK.text_primary)
                            .on_click(cx.listener(|this, _, _, cx| {
                                this.run_build(BuildTarget::Bib, None);
                                cx.notify();
                            })),
                    )
                    .child(
                        Self::action_button("btn-libraries", "Kütüphaneler", DARK.bg_elevated, DARK.text_primary)
                            .on_click(cx.listener(|this, _, _, cx| {
                                this.open_libraries_modal(LibraryTab::Browse);
                                cx.notify();
                            })),
                    )
                    .child(
                        Self::action_button("btn-update", "Güncelleme", DARK.bg_elevated, DARK.text_primary)
                            .on_click(cx.listener(|this, _, _, cx| {
                                this.close_other_modals();
                                this.trigger_update_check();
                                this.update_modal.visible = true;
                                this.transitions.modal_alpha.set_target(1.0);
                                cx.notify();
                            })),
                    )
                    .child(
                        Self::action_button("btn-publish", account_label, account_color, account_text)
                            .on_click(cx.listener(|this, _, _, cx| {
                                this.close_other_modals();
                                this.publisher_modal.visible = true;
                                this.transitions.modal_alpha.set_target(1.0);
                                this.focus_active_account_field();
                                cx.notify();
                            })),
                    ),
            )
    }

    /// Sol Explorer dosya ağacı (yumuşak genişlik geçişli + sağ tık menüsü).
    fn render_sidebar(&self, width: f32, cx: &mut Context<Self>) -> impl IntoElement {
        let active_path = self.tabs.get(self.active_tab).map(|t| t.path.clone());
        let files = self.workspace.files.clone();

        div()
            .w(px(width))
            .h_full()
            .overflow_hidden()
            .flex()
            .flex_col()
            .bg(hex(DARK.bg_panel))
            .border_r_1()
            .border_color(hex(DARK.border))
            .child(
                div()
                    .px(px(spacing::MD))
                    .py(px(spacing::SM))
                    .flex()
                    .items_center()
                    .justify_between()
                    .border_b_1()
                    .border_color(hex(DARK.border))
                    .child(
                        div()
                            .text_xs()
                            .font_weight(FontWeight::SEMIBOLD)
                            .text_color(hex(DARK.text_secondary))
                            .child("EXPLORER"),
                    )
                    .child(
                        div()
                            .flex()
                            .items_center()
                            .gap(px(spacing::XS))
                            .child(
                                div()
                                    .id("btn-new-file")
                                    .px(px(6.0))
                                    .py(px(2.0))
                                    .rounded(px(radius::SM))
                                    .bg(hex(DARK.bg_elevated))
                                    .text_xs()
                                    .text_color(hex(DARK.text_primary))
                                    .cursor_pointer()
                                    .hover(|s| s.bg(hex(DARK.border_strong)))
                                    .child("+")
                                    .on_click(cx.listener(|this, _, _, cx| {
                                        this.show_new_file_bar = !this.show_new_file_bar;
                                        if this.show_new_file_bar {
                                            this.active_field = ActiveField::NewFileName;
                                        }
                                        cx.notify();
                                    })),
                            )
                            .child(
                                div()
                                    .id("btn-refresh-ws")
                                    .px(px(6.0))
                                    .py(px(2.0))
                                    .rounded(px(radius::SM))
                                    .bg(hex(DARK.bg_elevated))
                                    .text_xs()
                                    .text_color(hex(DARK.text_primary))
                                    .cursor_pointer()
                                    .hover(|s| s.bg(hex(DARK.border_strong)))
                                    .child("↻")
                                    .on_click(cx.listener(|this, _, _, cx| {
                                        this.workspace.refresh();
                                        this.push_log(LogLevel::Info, "[Explorer] Çalışma alanı yenilendi.");
                                        cx.notify();
                                    })),
                            ),
                    ),
            )
            .when(self.show_new_file_bar, |el| {
                el.child(
                    div()
                        .p(px(spacing::SM))
                        .flex()
                        .items_center()
                        .gap(px(spacing::XS))
                        .border_b_1()
                        .border_color(hex(DARK.border))
                        .bg(hex(DARK.bg_surface))
                        .child(
                            div()
                                .id("new-file-input")
                                .flex_1()
                                .px(px(spacing::SM))
                                .py(px(4.0))
                                .rounded(px(radius::SM))
                                .bg(hex(DARK.bg_canvas))
                                .border_1()
                                .border_color(hex(if self.active_field == ActiveField::NewFileName {
                                    DARK.accent
                                } else {
                                    DARK.border
                                }))
                                .text_xs()
                                .text_color(hex(DARK.text_primary))
                                .cursor_pointer()
                                .child(if self.new_file_name.is_empty() {
                                    "ornek.bst".to_string()
                                } else {
                                    self.new_file_name.clone()
                                })
                                .on_click(cx.listener(|this, _, _, cx| {
                                    this.active_field = ActiveField::NewFileName;
                                    cx.notify();
                                })),
                        )
                        .child(
                            div()
                                .id("new-file-create")
                                .px(px(8.0))
                                .py(px(4.0))
                                .rounded(px(radius::SM))
                                .bg(hex(DARK.accent))
                                .text_xs()
                                .font_weight(FontWeight::SEMIBOLD)
                                .text_color(hex(0xFFFFFF))
                                .cursor_pointer()
                                .child("Ekle")
                                .on_click(cx.listener(|this, _, _, cx| {
                                    this.create_file_from_bar();
                                    cx.notify();
                                })),
                        ),
                )
            })
            .child(
                div()
                    .px(px(spacing::MD))
                    .py(px(spacing::XS + 2.0))
                    .text_xs()
                    .text_color(hex(DARK.text_muted))
                    .child(format!("{}", self.workspace.root.display())),
            )
            .child(
                div()
                    .id("explorer-scroll")
                    .flex_1()
                    .overflow_scroll()
                    .px(px(spacing::XS))
                    .py(px(spacing::XS))
                    .flex()
                    .flex_col()
                    .gap(px(2.0))
                    .children(files.into_iter().enumerate().map(|(idx, file)| {
                        let is_selected = active_path.as_ref() == Some(&file.path);
                        let (badge_txt, badge_color) = file_badge(&file.extension);
                        let file_left = file.clone();
                        let file_right = file.clone();
                        div()
                            .id(("file-row", idx))
                            .w_full()
                            .px(px(spacing::SM))
                            .py(px(5.0))
                            .rounded(px(radius::SM))
                            .flex()
                            .items_center()
                            .gap(px(spacing::SM))
                            .bg(hex(if is_selected { DARK.bg_elevated } else { DARK.bg_panel }))
                            .border_l_2()
                            .border_color(hex(if is_selected { DARK.accent } else { DARK.bg_panel }))
                            .cursor_pointer()
                            .hover(|s| s.bg(hex(DARK.bg_elevated)))
                            .on_click(cx.listener(move |this, _, _, cx| {
                                this.context_menu = None;
                                this.open_file(&file_left);
                                this.active_field = ActiveField::Editor;
                                cx.notify();
                            }))
                            .on_mouse_down(
                                MouseButton::Right,
                                cx.listener(move |this, ev: &MouseDownEvent, _, cx| {
                                    this.open_context_menu(
                                        ContextMenuKind::Explorer {
                                            path: file_right.path.clone(),
                                            name: file_right.name.clone(),
                                            is_text: file_right.is_text,
                                        },
                                        ev.position,
                                    );
                                    cx.notify();
                                }),
                            )
                            .child(
                                div()
                                    .w(px(34.0))
                                    .py(px(1.0))
                                    .rounded(px(3.0))
                                    .bg(hex_alpha(badge_color, 0.2))
                                    .flex()
                                    .justify_center()
                                    .text_xs()
                                    .font_weight(FontWeight::BOLD)
                                    .text_color(hex(badge_color))
                                    .child(badge_txt),
                            )
                            .child(
                                div()
                                    .flex_1()
                                    .text_xs()
                                    .text_color(hex(if is_selected {
                                        DARK.text_primary
                                    } else {
                                        DARK.text_secondary
                                    }))
                                    .child(file.name),
                            )
                    })),
            )
    }

    /// Orta sekme çubuğu (sağ tık) ve tam düzenlenebilir sözdizimi renklendirmeli kod editörü.
    fn render_editor_area(&self, cx: &mut Context<Self>) -> impl IntoElement {
        let syntax_colors = self.syntax_preset.colors();
        let active_tab = self.tabs.get(self.active_tab);

        let editor_body = if let Some(tab) = active_tab {
            let lang = BoostLang::from_extension(&tab.extension);
            let lines: Vec<String> = tab.buffer.lines().into_iter().map(|s| s.to_string()).collect();
            let (cur_line, cur_col) = tab.buffer.cursor();
            let active_line = cur_line.min(lines.len().saturating_sub(1));

            div()
                .id("editor-scroll")
                .flex_1()
                .w_full()
                .overflow_scroll()
                .bg(hex(DARK.bg_canvas))
                .py(px(spacing::SM))
                .flex()
                .flex_col()
                .on_mouse_down(
                    MouseButton::Right,
                    cx.listener(|this, ev: &MouseDownEvent, _, cx| {
                        this.active_field = ActiveField::Editor;
                        this.open_context_menu(ContextMenuKind::Editor, ev.position);
                        cx.notify();
                    }),
                )
                .children(lines.into_iter().enumerate().map(|(line_idx, line_text)| {
                    let is_active = line_idx == active_line;
                    let sel_cols = tab.buffer.line_selection_cols(line_idx);
                    let empty_line_selected = matches!(sel_cols, Some((0, 0)));
                    let show_cursor = is_active && self.active_field == ActiveField::Editor;
                    let cursor_glyph = match self.cursor_preset {
                        CursorPreset::Bar => "▏",
                        CursorPreset::Block => "█",
                        CursorPreset::Underline => "▁",
                    };

                    // Tam satırı TEK seferde çözümle; böylece imleç dizge/yorum ortasındayken
                    // sözdizimi renklendirmesi asla bozulmaz ve seçim yalnızca ilgili karakterleri boyar.
                    let full_spans = tokenize_line(&line_text, lang);
                    let mut pieces: Vec<gpui::AnyElement> = Vec::new();
                    let mut char_pos = 0usize;
                    let mut cursor_drawn = false;

                    let push_slice = |out: &mut Vec<gpui::AnyElement>,
                                      text: String,
                                      color: u32,
                                      selected: bool| {
                        if text.is_empty() {
                            return;
                        }
                        let mut el = div().text_color(hex(color)).child(text);
                        if selected {
                            el = el.bg(hex(0x1E3A5F));
                        }
                        out.push(el.into_any_element());
                    };

                    for span in full_spans {
                        let span_len = span.text.chars().count();
                        let span_start = char_pos;
                        let span_end = char_pos + span_len;
                        let color = span.kind.color(&syntax_colors);

                        // Bu span içindeki bölme noktalarını (seçim başı/sonu ve imleç) topla.
                        let mut cuts: Vec<usize> = vec![span_start, span_end];
                        if let Some((s_col, e_col)) = sel_cols {
                            if s_col > span_start && s_col < span_end {
                                cuts.push(s_col);
                            }
                            if e_col > span_start && e_col < span_end {
                                cuts.push(e_col);
                            }
                        }
                        if show_cursor && !cursor_drawn && cur_col >= span_start && cur_col < span_end {
                            if cur_col > span_start {
                                cuts.push(cur_col);
                            }
                        }
                        cuts.sort_unstable();
                        cuts.dedup();

                        let chars: Vec<char> = span.text.chars().collect();
                        for pair in cuts.windows(2) {
                            let a = pair[0];
                            let b = pair[1];
                            if show_cursor && !cursor_drawn && a == cur_col {
                                pieces.push(
                                    div()
                                        .text_color(hex(DARK.accent))
                                        .child(cursor_glyph)
                                        .into_any_element(),
                                );
                                cursor_drawn = true;
                            }
                            let selected = matches!(
                                sel_cols,
                                Some((s_col, e_col)) if s_col < e_col && a >= s_col && b <= e_col
                            );
                            let sub: String = chars[(a - span_start)..(b - span_start)]
                                .iter()
                                .collect();
                            push_slice(&mut pieces, sub, color, selected);
                        }
                        char_pos = span_end;
                    }

                    if show_cursor && !cursor_drawn {
                        pieces.push(
                            div()
                                .text_color(hex(DARK.accent))
                                .child(cursor_glyph)
                                .into_any_element(),
                        );
                    }
                    if empty_line_selected {
                        pieces.push(
                            div()
                                .w(px(10.0))
                                .h(px(16.0))
                                .bg(hex(0x1E3A5F))
                                .into_any_element(),
                        );
                    }

                    let content_el = div()
                        .flex()
                        .items_center()
                        .text_xs()
                        .children(pieces);

                    div()
                        .id(("code-line", line_idx))
                        .w_full()
                        .min_h(px(20.0))
                        .px(px(spacing::SM))
                        .flex()
                        .items_center()
                        .gap(px(spacing::MD))
                        .bg(hex(if is_active {
                            0x22252A
                        } else {
                            DARK.bg_canvas
                        }))
                        .border_l_2()
                        .border_color(hex(if is_active { DARK.accent } else { DARK.bg_canvas }))
                        .on_click(cx.listener(move |this, _, _, cx| {
                            if let Some(t) = this.tabs.get_mut(this.active_tab) {
                                t.buffer.set_active_line(line_idx);
                            }
                            this.active_field = ActiveField::Editor;
                            cx.notify();
                        }))
                        .child(
                            div()
                                .w(px(36.0))
                                .flex()
                                .justify_end()
                                .text_xs()
                                .text_color(hex(if is_active {
                                    DARK.text_primary
                                } else {
                                    DARK.text_muted
                                }))
                                .child(format!("{}", line_idx + 1)),
                        )
                        .child(content_el)
                }))
        } else {
            div()
                .id("editor-empty")
                .flex_1()
                .w_full()
                .flex()
                .items_center()
                .justify_center()
                .bg(hex(DARK.bg_canvas))
                .text_sm()
                .text_color(hex(DARK.text_muted))
                .child("Soldaki Explorer panelinden bir .bst, .bsd veya .bsa dosyası aç.")
        };

        div()
            .flex_1()
            .h_full()
            .flex()
            .flex_col()
            .bg(hex(DARK.bg_canvas))
            .child(
                div()
                    .h(px(spacing::TAB_BAR_HEIGHT))
                    .w_full()
                    .px(px(spacing::SM))
                    .flex()
                    .items_center()
                    .justify_between()
                    .bg(hex(DARK.bg_panel))
                    .border_b_1()
                    .border_color(hex(DARK.border))
                    .child(
                        div()
                            .flex()
                            .items_center()
                            .gap(px(spacing::XS))
                            .children(self.tabs.iter().enumerate().map(|(idx, tab)| {
                                let is_active = idx == self.active_tab;
                                let (_, badge_color) = file_badge(&tab.extension);
                                let tab_path = tab.path.clone();
                                let tab_title = tab.title.clone();
                                div()
                                    .id(("tab-item", idx))
                                    .px(px(spacing::MD))
                                    .py(px(6.0))
                                    .rounded_t(px(radius::SM))
                                    .bg(hex(if is_active { DARK.bg_canvas } else { DARK.bg_panel }))
                                    .border_t_2()
                                    .border_color(hex(if is_active { badge_color } else { DARK.bg_panel }))
                                    .flex()
                                    .items_center()
                                    .gap(px(spacing::XS))
                                    .cursor_pointer()
                                    .text_xs()
                                    .text_color(hex(if is_active {
                                        DARK.text_primary
                                    } else {
                                        DARK.text_secondary
                                    }))
                                    .child(if tab.buffer.is_dirty() {
                                        format!("● {}", tab.title)
                                    } else {
                                        tab.title.clone()
                                    })
                                    .on_click(cx.listener(move |this, _, _, cx| {
                                        this.active_tab = idx;
                                        this.active_field = ActiveField::Editor;
                                        this.rebuild_outline();
                                        cx.notify();
                                    }))
                                    .on_mouse_down(
                                        MouseButton::Right,
                                        cx.listener(move |this, ev: &MouseDownEvent, _, cx| {
                                            this.open_context_menu(
                                                ContextMenuKind::Tab {
                                                    tab_index: idx,
                                                    path: tab_path.clone(),
                                                    name: tab_title.clone(),
                                                },
                                                ev.position,
                                            );
                                            cx.notify();
                                        }),
                                    )
                            })),
                    )
                    .child(
                        div()
                            .flex()
                            .items_center()
                            .gap(px(spacing::XS))
                            .child(
                                Self::action_button("btn-undo", "Geri Al", DARK.bg_elevated, DARK.text_secondary)
                                    .on_click(cx.listener(|this, _, _, cx| {
                                        this.action_undo();
                                        cx.notify();
                                    })),
                            )
                            .child(
                                Self::action_button("btn-preset-syntax", "Palet", DARK.bg_elevated, DARK.text_secondary)
                                    .on_click(cx.listener(|this, _, _, cx| {
                                        this.syntax_preset = this.syntax_preset.next();
                                        this.push_log(
                                            LogLevel::Info,
                                            format!("[Görünüm] Sözdizimi ön ayarı: {}", this.syntax_preset.label()),
                                        );
                                        cx.notify();
                                    })),
                            )
                            .child(
                                Self::action_button("btn-preset-cursor", "İmleç", DARK.bg_elevated, DARK.text_secondary)
                                    .on_click(cx.listener(|this, _, _, cx| {
                                        this.cursor_preset = this.cursor_preset.next();
                                        this.push_log(
                                            LogLevel::Info,
                                            format!("[Görünüm] İmleç ön ayarı: {}", this.cursor_preset.label()),
                                        );
                                        cx.notify();
                                    })),
                            )
                            .child(
                                Self::action_button("btn-save", "Kaydet", DARK.accent, 0xFFFFFF)
                                    .on_click(cx.listener(|this, _, _, cx| {
                                        this.save_active_tab();
                                        cx.notify();
                                    })),
                            ),
                    ),
            )
            .child(editor_body)
            .child(
                div()
                    .h(px(36.0))
                    .w_full()
                    .px(px(spacing::SM))
                    .flex()
                    .items_center()
                    .gap(px(spacing::SM))
                    .bg(hex(DARK.bg_surface))
                    .border_t_1()
                    .border_color(hex(DARK.border))
                    .child(
                        div()
                            .text_xs()
                            .text_color(hex(DARK.text_muted))
                            .child("Hızlı Satır:"),
                    )
                    .child(
                        div()
                            .id("quick-append-input")
                            .flex_1()
                            .px(px(spacing::SM))
                            .py(px(4.0))
                            .rounded(px(radius::SM))
                            .bg(hex(DARK.bg_canvas))
                            .border_1()
                            .border_color(hex(if self.active_field == ActiveField::QuickAppend {
                                DARK.accent
                            } else {
                                DARK.border
                            }))
                            .text_xs()
                            .text_color(hex(DARK.text_primary))
                            .cursor_pointer()
                            .child(if self.quick_append_text.is_empty() {
                                "Satır ekle veya doğrudan yukarıdaki kod alanına tıkla ve yaz...".to_string()
                            } else {
                                self.quick_append_text.clone()
                            })
                            .on_click(cx.listener(|this, _, _, cx| {
                                this.active_field = ActiveField::QuickAppend;
                                cx.notify();
                            })),
                    )
                    .child(
                        Self::action_button("btn-append", "Ekle", DARK.bg_elevated, DARK.text_primary)
                            .on_click(cx.listener(|this, _, _, cx| {
                                this.append_quick_line();
                                cx.notify();
                            })),
                    ),
            )
    }

    /// Alt Çıktı / Terminal paneli (yumuşak yükseklik geçişi + sağ tık menüsü).
    fn render_terminal(&self, height: f32, cx: &mut Context<Self>) -> impl IntoElement {
        div()
            .h(px(height))
            .w_full()
            .overflow_hidden()
            .flex()
            .flex_col()
            .bg(hex(DARK.bg_panel))
            .border_t_1()
            .border_color(hex(DARK.border))
            .on_mouse_down(
                MouseButton::Right,
                cx.listener(|this, ev: &MouseDownEvent, _, cx| {
                    this.open_context_menu(ContextMenuKind::Terminal, ev.position);
                    cx.notify();
                }),
            )
            .child(
                div()
                    .px(px(spacing::MD))
                    .py(px(spacing::XS + 2.0))
                    .flex()
                    .items_center()
                    .justify_between()
                    .border_b_1()
                    .border_color(hex(DARK.border))
                    .child(
                        div()
                            .flex()
                            .items_center()
                            .gap(px(spacing::SM))
                            .child(
                                div()
                                    .text_xs()
                                    .font_weight(FontWeight::SEMIBOLD)
                                    .text_color(hex(DARK.text_primary))
                                    .child("ÇIKTI / TERMİNAL"),
                            )
                            .child(
                                div()
                                    .text_xs()
                                    .text_color(hex(if self.build_in_flight {
                                        DARK.warning
                                    } else {
                                        DARK.text_muted
                                    }))
                                    .child(if self.build_in_flight {
                                        "İşlem sürüyor..."
                                    } else {
                                        "Boşta"
                                    }),
                            ),
                    )
                    .child(
                        div()
                            .flex()
                            .items_center()
                            .gap(px(spacing::XS))
                            .child(
                                Self::action_button("btn-bcfmlzu", "BCFMLZU İncele", DARK.bg_elevated, DARK.text_secondary)
                                    .on_click(cx.listener(|this, _, _, cx| {
                                        this.run_build(BuildTarget::InspectBcfmlzu, None);
                                        cx.notify();
                                    })),
                            )
                            .child(
                                Self::action_button("btn-clear-logs", "Temizle", DARK.bg_elevated, DARK.text_secondary)
                                    .on_click(cx.listener(|this, _, _, cx| {
                                        this.logs.clear();
                                        this.push_log(LogLevel::Info, "Çıktı paneli temizlendi.");
                                        cx.notify();
                                    })),
                            ),
                    ),
            )
            .child(
                div()
                    .id("terminal-scroll")
                    .flex_1()
                    .overflow_scroll()
                    .p(px(spacing::SM))
                    .flex()
                    .flex_col()
                    .gap(px(2.0))
                    .children(self.logs.iter().map(|entry| {
                        let color = match entry.level {
                            LogLevel::Info => DARK.text_secondary,
                            LogLevel::Success => DARK.success,
                            LogLevel::Warning => DARK.warning,
                            LogLevel::Error => DARK.danger,
                        };
                        let prefix = match entry.level {
                            LogLevel::Info => "INFO",
                            LogLevel::Success => "OK  ",
                            LogLevel::Warning => "WARN",
                            LogLevel::Error => "ERR ",
                        };
                        div()
                            .flex()
                            .gap(px(spacing::SM))
                            .text_xs()
                            .child(
                                div()
                                    .w(px(36.0))
                                    .font_weight(FontWeight::BOLD)
                                    .text_color(hex(color))
                                    .child(prefix),
                            )
                            .child(
                                div()
                                    .flex_1()
                                    .text_color(hex(if entry.level == LogLevel::Info {
                                        DARK.text_primary
                                    } else {
                                        color
                                    }))
                                    .child(entry.message.clone()),
                            )
                    })),
            )
    }

    /// Sağ Denetçi (Inspector) paneli.
    fn render_inspector(&self, width: f32, cx: &mut Context<Self>) -> impl IntoElement {
        div()
            .w(px(width))
            .h_full()
            .overflow_hidden()
            .flex()
            .flex_col()
            .bg(hex(DARK.bg_panel))
            .border_l_1()
            .border_color(hex(DARK.border))
            .child(
                div()
                    .px(px(spacing::MD))
                    .py(px(spacing::SM))
                    .border_b_1()
                    .border_color(hex(DARK.border))
                    .text_xs()
                    .font_weight(FontWeight::SEMIBOLD)
                    .text_color(hex(DARK.text_secondary))
                    .child("DENETÇİ (INSPECTOR)"),
            )
            .child(
                div()
                    .id("inspector-scroll")
                    .flex_1()
                    .overflow_scroll()
                    .p(px(spacing::MD))
                    .flex()
                    .flex_col()
                    .gap(px(spacing::MD))
                    // 1) Sunucu Hesabı & Admin durumu
                    .child(
                        div()
                            .p(px(spacing::SM))
                            .rounded(px(radius::MD))
                            .bg(hex(DARK.bg_surface))
                            .border_1()
                            .border_color(hex(DARK.border))
                            .flex()
                            .flex_col()
                            .gap(px(spacing::XS))
                            .child(
                                div()
                                    .text_xs()
                                    .font_weight(FontWeight::SEMIBOLD)
                                    .text_color(hex(DARK.text_primary))
                                    .child("Sunucu Hesabı"),
                            )
                            .child(
                                div()
                                    .text_xs()
                                    .text_color(hex(if self.publisher_modal.is_admin {
                                        DARK.warning
                                    } else if self.publisher_modal.session.is_some() {
                                        DARK.success
                                    } else {
                                        DARK.text_muted
                                    }))
                                    .child(if self.publisher_modal.session.is_some() {
                                        format!("{} [{}]", self.publisher_modal.email, self.publisher_modal.role_label)
                                    } else {
                                        "Bağlı değil (Giriş / Kaydol)".to_string()
                                    }),
                            )
                            .child(
                                div()
                                    .text_xs()
                                    .text_color(hex(DARK.text_secondary))
                                    .child(self.workspace.supabase_config.supabase_url.clone()),
                            )
                            .child(
                                div()
                                    .text_xs()
                                    .text_color(hex(DARK.text_muted))
                                    .child(self.update_modal.status_label.clone()),
                            ),
                    )
                    // 2) Güvenlik DLL'leri
                    .child(
                        div()
                            .p(px(spacing::SM))
                            .rounded(px(radius::MD))
                            .bg(hex(DARK.bg_surface))
                            .border_1()
                            .border_color(hex(DARK.border))
                            .flex()
                            .flex_col()
                            .gap(px(spacing::XS + 2.0))
                            .child(
                                div()
                                    .text_xs()
                                    .font_weight(FontWeight::SEMIBOLD)
                                    .text_color(hex(DARK.text_primary))
                                    .child("Güvenlik DLL'leri"),
                            )
                            .children(self.workspace.security_dlls.iter().map(|dll| {
                                div()
                                    .flex()
                                    .items_center()
                                    .justify_between()
                                    .text_xs()
                                    .child(div().text_color(hex(DARK.text_secondary)).child(dll.name))
                                    .child(
                                        div()
                                            .px(px(6.0))
                                            .py(px(1.0))
                                            .rounded(px(radius::SM))
                                            .bg(hex_alpha(
                                                if dll.present { DARK.success } else { DARK.warning },
                                                0.18,
                                            ))
                                            .text_color(hex(if dll.present {
                                                DARK.success
                                            } else {
                                                DARK.warning
                                            }))
                                            .child(if dll.present { "Hazır" } else { "Eksik" }),
                                    )
                            })),
                    )
                    // 3) Outline Sembolleri
                    .child(
                        div()
                            .p(px(spacing::SM))
                            .rounded(px(radius::MD))
                            .bg(hex(DARK.bg_surface))
                            .border_1()
                            .border_color(hex(DARK.border))
                            .flex()
                            .flex_col()
                            .gap(px(spacing::XS))
                            .child(
                                div()
                                    .text_xs()
                                    .font_weight(FontWeight::SEMIBOLD)
                                    .text_color(hex(DARK.text_primary))
                                    .child(format!("Outline Sembolleri ({})", self.outline.len())),
                            )
                            .when(self.outline.is_empty(), |el| {
                                el.child(
                                    div()
                                        .text_xs()
                                        .text_color(hex(DARK.text_muted))
                                        .child("Bu dosyada sembol yok."),
                                )
                            })
                            .children(self.outline.iter().enumerate().map(|(idx, sym)| {
                                let target_line = sym.line.saturating_sub(1);
                                let badge_col = match sym.kind {
                                    "screen" | "panel" | "button" => 0x4EC9B0,
                                    "task" | "when" => 0x569CD6,
                                    "buffer" | "shader" => 0xC586C0,
                                    _ => DARK.text_secondary,
                                };
                                div()
                                    .id(("outline-sym", idx))
                                    .px(px(6.0))
                                    .py(px(3.0))
                                    .rounded(px(radius::SM))
                                    .flex()
                                    .items_center()
                                    .justify_between()
                                    .cursor_pointer()
                                    .hover(|s| s.bg(hex(DARK.bg_elevated)))
                                    .on_click(cx.listener(move |this, _, _, cx| {
                                        if let Some(tab) = this.tabs.get_mut(this.active_tab) {
                                            tab.buffer.set_active_line(target_line);
                                        }
                                        this.active_field = ActiveField::Editor;
                                        cx.notify();
                                    }))
                                    .child(
                                        div()
                                            .flex()
                                            .items_center()
                                            .gap(px(6.0))
                                            .child(
                                                div()
                                                    .text_xs()
                                                    .font_weight(FontWeight::BOLD)
                                                    .text_color(hex(badge_col))
                                                    .child(sym.kind),
                                            )
                                            .child(
                                                div()
                                                    .text_xs()
                                                    .text_color(hex(DARK.text_primary))
                                                    .child(sym.name.clone()),
                                            ),
                                    )
                                    .child(
                                        div()
                                            .text_xs()
                                            .text_color(hex(DARK.text_muted))
                                            .child(format!(":{}", sym.line)),
                                    )
                            })),
                    ),
            )
    }

    /// Alt durum çubuğu (imleç satır/sütun göstergesi + panel geçişleri).
    fn render_status_bar(&self, cx: &mut Context<Self>) -> impl IntoElement {
        let cursor_info = self
            .tabs
            .get(self.active_tab)
            .map(|t| {
                let (l, c) = t.buffer.cursor();
                if t.buffer.has_selection() {
                    format!("Sat {}, Süt {} • Seçili", l + 1, c + 1)
                } else {
                    format!("Sat {}, Süt {}", l + 1, c + 1)
                }
            })
            .unwrap_or_else(|| "Sat -, Süt -".to_string());

        div()
            .h(px(spacing::STATUS_BAR_HEIGHT))
            .w_full()
            .px(px(spacing::MD))
            .flex()
            .items_center()
            .justify_between()
            .bg(hex(DARK.accent))
            .text_xs()
            .text_color(hex(0xFFFFFF))
            .child(
                div()
                    .flex()
                    .items_center()
                    .gap(px(spacing::MD))
                    .child(format!("Boost v{}", self.workspace.supabase_config.current_version))
                    .child(self.last_status.clone()),
            )
            .child(
                div()
                    .flex()
                    .items_center()
                    .gap(px(spacing::MD))
                    .child(cursor_info)
                    .child(
                        div()
                            .id("status-toggle-sidebar")
                            .cursor_pointer()
                            .child(if self.show_sidebar { "Explorer: Açık" } else { "Explorer: Kapalı" })
                            .on_click(cx.listener(|this, _, _, cx| {
                                this.toggle_sidebar();
                                cx.notify();
                            })),
                    )
                    .child(
                        div()
                            .id("status-toggle-term")
                            .cursor_pointer()
                            .child(if self.show_terminal { "Terminal: Açık" } else { "Terminal: Kapalı" })
                            .on_click(cx.listener(|this, _, _, cx| {
                                this.toggle_terminal();
                                cx.notify();
                            })),
                    )
                    .child(
                        div()
                            .id("status-toggle-insp")
                            .cursor_pointer()
                            .child(if self.show_inspector { "Denetçi: Açık" } else { "Denetçi: Kapalı" })
                            .on_click(cx.listener(|this, _, _, cx| {
                                this.toggle_inspector();
                                cx.notify();
                            })),
                    ),
            )
    }

    /// Tüm sağ tık bağlam menülerini pencere boyutuna göre sınırlandırarak çizer
    /// (Explorer, Editör, Sekme, Terminal).
    fn render_context_menu(
        &self,
        menu: &ContextMenuState,
        viewport: gpui::Size<gpui::Pixels>,
        cx: &mut Context<Self>,
    ) -> impl IntoElement {
        const MENU_W: f32 = 232.0;
        let est_rows: f32 = match &menu.kind {
            ContextMenuKind::Explorer { .. } | ContextMenuKind::Editor => 9.0,
            ContextMenuKind::Tab { .. } | ContextMenuKind::Terminal => 5.0,
        };
        let menu_h = 16.0 + est_rows * 28.0;
        let max_x = (f32::from(viewport.width) - MENU_W - 8.0).max(4.0);
        let max_y = (f32::from(viewport.height) - menu_h - 8.0).max(4.0);
        let x = f32::from(menu.position.x).clamp(4.0, max_x);
        let y = f32::from(menu.position.y).clamp(4.0, max_y);
        let alpha = self.transitions.context_menu_alpha.value().clamp(0.15, 1.0);

        let card = div()
            .id("ctx-menu-card")
            .absolute()
            .left(px(x))
            .top(px(y))
            .w(px(MENU_W))
            .p(px(spacing::XS))
            .rounded(px(radius::MD))
            .bg(hex_alpha(DARK.bg_surface, 0.98 * alpha))
            .border_1()
            .border_color(hex(DARK.border_strong))
            .shadow_lg()
            .flex()
            .flex_col()
            .gap(px(2.0))
            // Menü içi tıklamaların arka plan kapatma katmanına kabarmasını (bubble) engelle.
            .on_mouse_down(MouseButton::Left, |_, _, cx| cx.stop_propagation())
            .on_mouse_down(MouseButton::Right, |_, _, cx| cx.stop_propagation());

        let body = match &menu.kind {
            ContextMenuKind::Explorer { path, name, is_text } => {
                let open_path = path.clone();
                let exe_path = path.clone();
                let dll_path = path.clone();
                let bib_path = path.clone();
                let gui_path = path.clone();
                let copy_path = path.display().to_string();
                let is_text = *is_text;
                card.child(Self::menu_header(name.clone()))
                    .child(
                        Self::menu_row("ctx-open", if is_text { "Aç" } else { "Bilgiyi Göster" }).on_click(
                            cx.listener(move |this, _, _, cx| {
                                if let Some(wf) = this.workspace.files.iter().find(|f| f.path == open_path).cloned() {
                                    this.open_file(&wf);
                                }
                                this.context_menu = None;
                                cx.notify();
                            }),
                        ),
                    )
                    .child(Self::menu_row("ctx-exe", "EXE Derle").on_click(cx.listener(move |this, _, _, cx| {
                        this.run_build(BuildTarget::Exe, Some(exe_path.clone()));
                        this.context_menu = None;
                        cx.notify();
                    })))
                    .child(Self::menu_row("ctx-dll", "DLL Derle").on_click(cx.listener(move |this, _, _, cx| {
                        this.run_build(BuildTarget::Dll, Some(dll_path.clone()));
                        this.context_menu = None;
                        cx.notify();
                    })))
                    .child(Self::menu_row("ctx-bib", "BIB Derle").on_click(cx.listener(move |this, _, _, cx| {
                        this.run_build(BuildTarget::Bib, Some(bib_path.clone()));
                        this.context_menu = None;
                        cx.notify();
                    })))
                    .child(Self::menu_row("ctx-gui", "GUI Çalıştır").on_click(cx.listener(move |this, _, _, cx| {
                        this.run_build(BuildTarget::RunGui, Some(gui_path.clone()));
                        this.context_menu = None;
                        cx.notify();
                    })))
                    .child(Self::menu_row("ctx-copy-path", "Tam Yolu Kopyala").on_click(cx.listener(move |this, _, _, cx| {
                        cx.write_to_clipboard(ClipboardItem::new_string(copy_path.clone()));
                        this.transitions.show_toast("Dosya yolu kopyalandı.", false);
                        this.context_menu = None;
                        cx.notify();
                    })))
                    .child(Self::menu_row("ctx-new-file", "Yeni Dosya (Ctrl+N)").on_click(cx.listener(|this, _, _, cx| {
                        this.show_new_file_bar = true;
                        this.active_field = ActiveField::NewFileName;
                        this.context_menu = None;
                        cx.notify();
                    })))
                    .child(Self::menu_row("ctx-refresh", "Yenile (F6)").on_click(cx.listener(|this, _, _, cx| {
                        this.workspace.refresh();
                        this.context_menu = None;
                        this.push_log(LogLevel::Info, "[Explorer] Dosya listesi yenilendi.");
                        cx.notify();
                    })))
            }
            ContextMenuKind::Editor => card
                .child(Self::menu_header("Editör"))
                .child(Self::menu_row("ctx-ed-selall", "Tümünü Seç (Ctrl+A)").on_click(cx.listener(|this, _, _, cx| {
                    this.action_select_all();
                    this.context_menu = None;
                    cx.notify();
                })))
                .child(Self::menu_row("ctx-ed-copy", "Kopyala (Ctrl+C)").on_click(cx.listener(|this, _, _, cx| {
                    this.action_copy(cx);
                    this.context_menu = None;
                    cx.notify();
                })))
                .child(Self::menu_row("ctx-ed-cut", "Kes (Ctrl+X)").on_click(cx.listener(|this, _, _, cx| {
                    this.action_cut(cx);
                    this.context_menu = None;
                    cx.notify();
                })))
                .child(Self::menu_row("ctx-ed-paste", "Yapıştır (Ctrl+V)").on_click(cx.listener(|this, _, _, cx| {
                    this.action_paste(cx);
                    this.context_menu = None;
                    cx.notify();
                })))
                .child(Self::menu_row("ctx-ed-undo", "Geri Al (Ctrl+Z)").on_click(cx.listener(|this, _, _, cx| {
                    this.action_undo();
                    this.context_menu = None;
                    cx.notify();
                })))
                .child(Self::menu_row("ctx-ed-redo", "Yinele (Ctrl+Y)").on_click(cx.listener(|this, _, _, cx| {
                    this.action_redo();
                    this.context_menu = None;
                    cx.notify();
                })))
                .child(Self::menu_row("ctx-ed-save", "Kaydet (Ctrl+S)").on_click(cx.listener(|this, _, _, cx| {
                    this.save_active_tab();
                    this.context_menu = None;
                    cx.notify();
                })))
                .child(Self::menu_row("ctx-ed-run5", "Derle ve Çalıştır (Ctrl+5)").on_click(cx.listener(|this, _, _, cx| {
                    this.run_project_ctrl5();
                    this.context_menu = None;
                    cx.notify();
                }))),
            ContextMenuKind::Tab {
                tab_index,
                path,
                name,
            } => {
                let idx = *tab_index;
                let copy_path = path.display().to_string();
                card.child(Self::menu_header(name.clone()))
                    .child(Self::menu_row("ctx-tab-save", "Sekmeyi Kaydet").on_click(cx.listener(move |this, _, _, cx| {
                        this.save_tab_at(idx);
                        this.context_menu = None;
                        cx.notify();
                    })))
                    .child(Self::menu_row("ctx-tab-copy", "Dosya Yolunu Kopyala").on_click(cx.listener(move |this, _, _, cx| {
                        cx.write_to_clipboard(ClipboardItem::new_string(copy_path.clone()));
                        this.transitions.show_toast("Sekme yolu kopyalandı.", false);
                        this.context_menu = None;
                        cx.notify();
                    })))
                    .child(Self::menu_row("ctx-tab-others", "Diğer Sekmeleri Kapat").on_click(cx.listener(move |this, _, _, cx| {
                        if idx < this.tabs.len() {
                            let kept = this.tabs.remove(idx);
                            this.tabs.clear();
                            this.tabs.push(kept);
                            this.active_tab = 0;
                            this.rebuild_outline();
                        }
                        this.context_menu = None;
                        cx.notify();
                    })))
                    .child(Self::menu_row("ctx-tab-close", "Sekmeyi Kapat").on_click(cx.listener(move |this, _, _, cx| {
                        this.close_tab(idx);
                        this.context_menu = None;
                        cx.notify();
                    })))
            }
            ContextMenuKind::Terminal => card
                .child(Self::menu_header("Çıktı / Terminal"))
                .child(Self::menu_row("ctx-term-last", "Son Logu Kopyala").on_click(cx.listener(|this, _, _, cx| {
                    if let Some(last) = this.logs.last() {
                        cx.write_to_clipboard(ClipboardItem::new_string(last.message.clone()));
                        this.transitions.show_toast("Son log kopyalandı.", false);
                    }
                    this.context_menu = None;
                    cx.notify();
                })))
                .child(Self::menu_row("ctx-term-all", "Tüm Logları Kopyala").on_click(cx.listener(|this, _, _, cx| {
                    let all = this
                        .logs
                        .iter()
                        .map(|e| e.message.as_str())
                        .collect::<Vec<_>>()
                        .join("\n");
                    cx.write_to_clipboard(ClipboardItem::new_string(all));
                    this.transitions.show_toast("Tüm terminal logları kopyalandı.", false);
                    this.context_menu = None;
                    cx.notify();
                })))
                .child(Self::menu_row("ctx-term-bcf", "BCFMLZU İncele").on_click(cx.listener(|this, _, _, cx| {
                    this.run_build(BuildTarget::InspectBcfmlzu, None);
                    this.context_menu = None;
                    cx.notify();
                })))
                .child(Self::menu_row("ctx-term-clear", "Terminali Temizle").on_click(cx.listener(|this, _, _, cx| {
                    this.logs.clear();
                    this.push_log(LogLevel::Info, "Çıktı paneli temizlendi.");
                    this.context_menu = None;
                    cx.notify();
                }))),
        };

        // Backdrop ve menü kartını kardeş (sibling) olarak çiz; böylece menü öğesine
        // tıklama `mouse_down` anında menüyü yok etmeden `on_click`'i güvenle tetikler.
        div()
            .id("ctx-menu-overlay")
            .absolute()
            .inset_0()
            .child(
                div()
                    .id("ctx-menu-backdrop")
                    .absolute()
                    .inset_0()
                    .on_mouse_down(
                        MouseButton::Left,
                        cx.listener(|this, _, _, cx| {
                            this.context_menu = None;
                            this.transitions.context_menu_alpha.set_target(0.0);
                            cx.notify();
                        }),
                    )
                    .on_mouse_down(
                        MouseButton::Right,
                        cx.listener(|this, _, _, cx| {
                            this.context_menu = None;
                            this.transitions.context_menu_alpha.set_target(0.0);
                            cx.notify();
                        }),
                    ),
            )
            .child(body)
    }

    fn menu_header(label: impl Into<String>) -> gpui::Div {
        div()
            .px(px(spacing::SM))
            .py(px(4.0))
            .border_b_1()
            .border_color(hex(DARK.border))
            .text_xs()
            .font_weight(FontWeight::SEMIBOLD)
            .text_color(hex(DARK.text_muted))
            .child(label.into())
    }

    fn menu_row(id: &'static str, label: &'static str) -> gpui::Stateful<gpui::Div> {
        div()
            .id(id)
            .w_full()
            .px(px(spacing::SM))
            .py(px(5.0))
            .rounded(px(radius::SM))
            .text_xs()
            .text_color(hex(DARK.text_primary))
            .cursor_pointer()
            .hover(|s| s.bg(hex(DARK.accent)).text_color(hex(0xFFFFFF)))
            .child(label)
    }

    /// Açılış ve kontrol sonrası `"Yeni sürüm mevcut — Güncellensinmi?"` modalı.
    fn render_update_modal(&self, cx: &mut Context<Self>) -> impl IntoElement {
        let alpha = self.transitions.modal_alpha.value().clamp(0.15, 1.0);
        div()
            .absolute()
            .inset_0()
            .bg(hex_alpha(0x000000, 0.58 * alpha))
            .flex()
            .items_center()
            .justify_center()
            .child(
                div()
                    .w(px(480.0))
                    .p(px(spacing::LG))
                    .rounded(px(radius::LG))
                    .bg(hex(DARK.bg_surface))
                    .border_1()
                    .border_color(hex(DARK.border_strong))
                    .shadow_lg()
                    .flex()
                    .flex_col()
                    .gap(px(spacing::MD))
                    .child(
                        div()
                            .flex()
                            .items_center()
                            .justify_between()
                            .child(
                                div()
                                    .text_sm()
                                    .font_weight(FontWeight::BOLD)
                                    .text_color(hex(DARK.text_primary))
                                    .child("Yeni sürüm mevcut — Güncellensinmi?"),
                            )
                            .child(
                                div()
                                    .px(px(8.0))
                                    .py(px(2.0))
                                    .rounded(px(radius::SM))
                                    .bg(hex_alpha(DARK.accent, 0.2))
                                    .text_xs()
                                    .font_weight(FontWeight::SEMIBOLD)
                                    .text_color(hex(DARK.accent))
                                    .child(format!("v{}", self.update_modal.latest_version)),
                            ),
                    )
                    .child(
                        div()
                            .text_xs()
                            .text_color(hex(DARK.text_secondary))
                            .child(self.update_modal.status_label.clone()),
                    )
                    .child(
                        div()
                            .p(px(spacing::SM))
                            .rounded(px(radius::MD))
                            .bg(hex(DARK.bg_canvas))
                            .border_1()
                            .border_color(hex(DARK.border))
                            .text_xs()
                            .text_color(hex(DARK.text_primary))
                            .child(self.update_modal.release_notes.clone()),
                    )
                    .child(
                        div()
                            .flex()
                            .justify_end()
                            .gap(px(spacing::SM))
                            .child(
                                Self::action_button("btn-upd-later", "Sonra", DARK.bg_elevated, DARK.text_primary)
                                    .on_click(cx.listener(|this, _, _, cx| {
                                        this.update_modal.visible = false;
                                        cx.notify();
                                    })),
                            )
                            .child(
                                Self::action_button("btn-upd-yes", "Evet, Güncelle", DARK.success, 0x0B140E)
                                    .on_click(cx.listener(|this, _, _, cx| {
                                        if let Some(release_id) = this.update_modal.release_id.clone() {
                                            this.update_modal.installing = true;
                                            this.update_modal.status_label =
                                                "İndiriliyor ve doğrulanıyor...".to_string();
                                            spawn_apply_update(
                                                this.workspace.supabase_config.clone(),
                                                release_id,
                                                this.update_modal.latest_version.clone(),
                                                this.worker_tx.clone(),
                                            );
                                        }
                                        this.update_modal.visible = false;
                                        this.show_terminal = true;
                                        this.transitions.terminal.set_target(1.0);
                                        cx.notify();
                                    })),
                            ),
                    ),
            )
    }

    /// Sunucu Giriş, Kayıt ve Admin Tam Güncelleme Yayınlama modalı.
    fn render_publisher_modal(&self, cx: &mut Context<Self>) -> impl IntoElement {
        let alpha = self.transitions.modal_alpha.value().clamp(0.15, 1.0);
        let masked_password = "•".repeat(self.publisher_modal.password.chars().count());
        let logged_in = self.publisher_modal.session.is_some();
        let is_admin = self.publisher_modal.is_admin;
        let tab = self.publisher_modal.tab;

        let field_box = |id: &'static str,
                         label: &'static str,
                         value: String,
                         placeholder: &'static str,
                         field: ActiveField,
                         cx: &mut Context<Self>| {
            let focused = self.active_field == field;
            div()
                .flex()
                .flex_col()
                .gap(px(4.0))
                .child(div().text_xs().text_color(hex(DARK.text_secondary)).child(label))
                .child(
                    div()
                        .id(id)
                        .w_full()
                        .px(px(spacing::SM))
                        .py(px(6.0))
                        .rounded(px(radius::SM))
                        .bg(hex(DARK.bg_canvas))
                        .border_1()
                        .border_color(hex(if focused { DARK.accent } else { DARK.border }))
                        .text_xs()
                        .text_color(hex(if value.is_empty() {
                            DARK.text_muted
                        } else {
                            DARK.text_primary
                        }))
                        .cursor_pointer()
                        .child(if value.is_empty() {
                            placeholder.to_string()
                        } else {
                            value
                        })
                        .on_click(cx.listener(move |this, _, _, cx| {
                            this.active_field = field;
                            cx.notify();
                        })),
                )
        };

        let body = match tab {
            AccountTab::Login => div()
                .flex()
                .flex_col()
                .gap(px(spacing::SM))
                .child(field_box(
                    "pub-email",
                    "E-posta",
                    self.publisher_modal.email.clone(),
                    "bro635756@gmail.com veya kendi e-postan",
                    ActiveField::LoginEmail,
                    cx,
                ))
                .child(field_box(
                    "pub-password",
                    "Parola",
                    masked_password,
                    "••••••••",
                    ActiveField::LoginPassword,
                    cx,
                ))
                .child(
                    div()
                        .flex()
                        .items_center()
                        .justify_between()
                        .gap(px(spacing::SM))
                        .child(
                            Self::action_button("btn-pub-google", "Google ile Giriş Yap", DARK.bg_elevated, 0xFFFFFF)
                                .on_click(cx.listener(|this, _, _, cx| {
                                    this.trigger_google_login();
                                    cx.notify();
                                })),
                        )
                        .child(
                            Self::action_button("btn-pub-login", "Sunucuya Giriş Yap", DARK.accent, 0xFFFFFF)
                                .on_click(cx.listener(|this, _, _, cx| {
                                    this.trigger_login();
                                    cx.notify();
                                })),
                        ),
                ),
            AccountTab::SignUp => div()
                .flex()
                .flex_col()
                .gap(px(spacing::SM))
                .child(field_box(
                    "signup-display",
                    "Görünen Ad",
                    self.publisher_modal.display_name.clone(),
                    "Burak / Geliştirici Adı",
                    ActiveField::SignUpDisplayName,
                    cx,
                ))
                .child(field_box(
                    "signup-email",
                    "E-posta",
                    self.publisher_modal.email.clone(),
                    "ornek@gmail.com",
                    ActiveField::LoginEmail,
                    cx,
                ))
                .child(field_box(
                    "signup-password",
                    "Parola (en az 6 karakter)",
                    masked_password,
                    "••••••••",
                    ActiveField::LoginPassword,
                    cx,
                ))
                .child(
                    div()
                        .flex()
                        .justify_end()
                        .child(
                            Self::action_button("btn-pub-signup", "Sunucuya Kaydol", DARK.success, 0x0B140E)
                                .on_click(cx.listener(|this, _, _, cx| {
                                    this.trigger_signup();
                                    cx.notify();
                                })),
                        ),
                ),
            AccountTab::Publish => div()
                .flex()
                .flex_col()
                .gap(px(spacing::SM))
                .child(
                    div()
                        .p(px(spacing::SM))
                        .rounded(px(radius::SM))
                        .bg(hex_alpha(if is_admin { DARK.success } else { DARK.warning }, 0.14))
                        .border_1()
                        .border_color(hex(if is_admin { DARK.success } else { DARK.warning }))
                        .text_xs()
                        .text_color(hex(if is_admin { DARK.success } else { DARK.warning }))
                        .child(if is_admin {
                            format!(
                                "✓ Doğrulanmış Admin: {} — Tam güncelleme yayınlamaya yetkili.",
                                self.publisher_modal.email
                            )
                        } else {
                            "Yalnızca bro635756@gmail.com ve wenitorsoftware@gmail.com doğrulanmış admin hesapları tam güncelleme atabilir (RLS sunucu korumalı)."
                                .to_string()
                        }),
                )
                .child(field_box(
                    "pub-version",
                    "Yayın Sürümü (SemVer)",
                    self.publisher_modal.version.clone(),
                    "3.1.0",
                    ActiveField::PublishVersion,
                    cx,
                ))
                .child(field_box(
                    "pub-notes",
                    "Sürüm Notları",
                    self.publisher_modal.release_notes.clone(),
                    "Yenilikler ve düzeltmeler...",
                    ActiveField::PublishNotes,
                    cx,
                ))
                .child(
                    div()
                        .flex()
                        .items_center()
                        .justify_between()
                        .child(
                            div()
                                .id("btn-pub-mandatory")
                                .px(px(8.0))
                                .py(px(4.0))
                                .rounded(px(radius::SM))
                                .bg(hex(DARK.bg_canvas))
                                .border_1()
                                .border_color(hex(if self.publisher_modal.is_mandatory {
                                    DARK.warning
                                } else {
                                    DARK.border
                                }))
                                .text_xs()
                                .text_color(hex(DARK.text_primary))
                                .cursor_pointer()
                                .child(if self.publisher_modal.is_mandatory {
                                    "☑ Zorunlu Güncelleme"
                                } else {
                                    "☐ İsteğe Bağlı Güncelleme"
                                })
                                .on_click(cx.listener(|this, _, _, cx| {
                                    this.publisher_modal.is_mandatory = !this.publisher_modal.is_mandatory;
                                    cx.notify();
                                })),
                        )
                        .child(
                            Self::action_button(
                                "btn-pub-upload",
                                "Tam Güncelleme Yayınla",
                                if is_admin && logged_in {
                                    DARK.warning
                                } else {
                                    DARK.bg_elevated
                                },
                                if is_admin && logged_in {
                                    0x1A1305
                                } else {
                                    DARK.text_muted
                                },
                            )
                            .on_click(cx.listener(|this, _, _, cx| {
                                this.trigger_publish();
                                cx.notify();
                            })),
                        ),
                ),
        };

        div()
            .absolute()
            .inset_0()
            .bg(hex_alpha(0x000000, 0.58 * alpha))
            .flex()
            .items_center()
            .justify_center()
            .child(
                div()
                    .w(px(560.0))
                    .p(px(spacing::LG))
                    .rounded(px(radius::LG))
                    .bg(hex(DARK.bg_surface))
                    .border_1()
                    .border_color(hex(DARK.border_strong))
                    .shadow_lg()
                    .flex()
                    .flex_col()
                    .gap(px(spacing::MD))
                    .child(
                        div()
                            .flex()
                            .items_center()
                            .justify_between()
                            .child(
                                div()
                                    .flex()
                                    .items_center()
                                    .gap(px(6.0))
                                    .child(
                                        Self::action_button(
                                            "acc-tab-login",
                                            "Giriş Yap",
                                            if tab == AccountTab::Login { DARK.accent } else { DARK.bg_elevated },
                                            if tab == AccountTab::Login { 0xFFFFFF } else { DARK.text_secondary },
                                        )
                                        .on_click(cx.listener(|this, _, _, cx| {
                                            this.publisher_modal.tab = AccountTab::Login;
                                            this.active_field = ActiveField::LoginEmail;
                                            cx.notify();
                                        })),
                                    )
                                    .child(
                                        Self::action_button(
                                            "acc-tab-signup",
                                            "Sunucuya Kaydol",
                                            if tab == AccountTab::SignUp { DARK.accent } else { DARK.bg_elevated },
                                            if tab == AccountTab::SignUp { 0xFFFFFF } else { DARK.text_secondary },
                                        )
                                        .on_click(cx.listener(|this, _, _, cx| {
                                            this.publisher_modal.tab = AccountTab::SignUp;
                                            this.active_field = ActiveField::SignUpDisplayName;
                                            cx.notify();
                                        })),
                                    )
                                    .child(
                                        Self::action_button(
                                            "acc-tab-publish",
                                            "Admin Güncelle",
                                            if tab == AccountTab::Publish { DARK.warning } else { DARK.bg_elevated },
                                            if tab == AccountTab::Publish { 0x1A1305 } else { DARK.text_secondary },
                                        )
                                        .on_click(cx.listener(|this, _, _, cx| {
                                            this.publisher_modal.tab = AccountTab::Publish;
                                            this.active_field = ActiveField::PublishVersion;
                                            cx.notify();
                                        })),
                                    ),
                            )
                            .child(
                                Self::action_button("btn-pub-close", "Kapat", DARK.bg_elevated, DARK.text_secondary)
                                    .on_click(cx.listener(|this, _, _, cx| {
                                        this.publisher_modal.visible = false;
                                        this.active_field = ActiveField::Editor;
                                        cx.notify();
                                    })),
                            ),
                    )
                    .child(body)
                    .child(
                        div()
                            .p(px(spacing::SM))
                            .rounded(px(radius::SM))
                            .bg(hex(DARK.bg_canvas))
                            .border_1()
                            .border_color(hex(if self.publisher_modal.is_error {
                                DARK.danger
                            } else if logged_in {
                                DARK.success
                            } else {
                                DARK.border
                            }))
                            .text_xs()
                            .text_color(hex(if self.publisher_modal.is_error {
                                DARK.danger
                            } else if logged_in {
                                DARK.success
                            } else {
                                DARK.text_secondary
                            }))
                            .child(self.publisher_modal.status_message.clone()),
                    ),
            )
    }

    /// Yumuşak fade-in/out bildirim kapsülü (toast).
    fn render_toast(&self) -> Option<impl IntoElement> {
        let toast = self.transitions.toast.as_ref()?;
        let opacity = toast.opacity()?;
        let color = if toast.is_error { DARK.danger } else { DARK.success };
        Some(
            div()
                .absolute()
                .right(px(spacing::LG))
                .bottom(px(spacing::STATUS_BAR_HEIGHT + spacing::MD))
                .px(px(spacing::MD))
                .py(px(spacing::SM))
                .rounded(px(radius::MD))
                .bg(hex_alpha(DARK.bg_surface, 0.96 * opacity))
                .border_1()
                .border_color(hex_alpha(color, 0.8 * opacity))
                .shadow_lg()
                .text_xs()
                .font_weight(FontWeight::SEMIBOLD)
                .text_color(hex_alpha(DARK.text_primary, opacity))
                .child(toast.message.clone()),
        )
    }
}

impl Render for BoostIdeApp {
    fn render(&mut self, window: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        let root_title: SharedString = "Boost IDE 3.0".into();
        let viewport = window.viewport_size();
        let sidebar_w = spacing::SIDEBAR_WIDTH * self.transitions.sidebar.value();
        let inspector_w = spacing::INSPECTOR_WIDTH * self.transitions.inspector.value();
        let terminal_h = spacing::TERMINAL_HEIGHT * self.transitions.terminal.value();

        div()
            .id("boost-ide-root")
            .track_focus(&self.focus_handle)
            .on_key_down(cx.listener(Self::handle_key_down))
            .size_full()
            .relative()
            .flex()
            .flex_col()
            .bg(hex(DARK.bg_canvas))
            .text_color(hex(DARK.text_primary))
            .debug_selector(move || root_title.to_string())
            .child(self.render_top_bar(cx))
            .child(
                div()
                    .flex_1()
                    .w_full()
                    .flex()
                    .overflow_hidden()
                    .when(sidebar_w > 4.0, |el| el.child(self.render_sidebar(sidebar_w, cx)))
                    .child(
                        div()
                            .flex_1()
                            .h_full()
                            .flex()
                            .flex_col()
                            .overflow_hidden()
                            .child(self.render_editor_area(cx))
                            .when(terminal_h > 4.0, |el| el.child(self.render_terminal(terminal_h, cx))),
                    )
                    .when(inspector_w > 4.0, |el| el.child(self.render_inspector(inspector_w, cx))),
            )
            .child(self.render_status_bar(cx))
            .when_some(self.context_menu.as_ref(), |el, menu| {
                el.child(self.render_context_menu(menu, viewport, cx))
            })
            .when(self.update_modal.visible, |el| {
                el.child(self.render_update_modal(cx))
            })
            .when(self.publisher_modal.visible, |el| {
                el.child(self.render_publisher_modal(cx))
            })
            .when(self.libraries_modal.visible, |el| {
                el.child(self.render_libraries_modal(cx))
            })
            .when_some(self.render_toast(), |el, toast| el.child(toast))
    }
}
