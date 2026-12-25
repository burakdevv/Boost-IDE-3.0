//! # libraries_ui.rs — Topluluk Kütüphane Kayıt Defteri ve Yükleme Modalı
//!
//! @file    libraries_ui.rs
//! @module  UI.Libraries
//! @purpose Herkesin kendi Boost/C++ kütüphanesini yazıp yükleyebilmesini ve
//!          yayınlanan tüm kütüphaneleri IDE içinden görüp indirebilmesini sağlar.
//!
//! Zorunlu kurallar:
//! - 1 adet `.dll` dosyası
//! - 1 adet `README.md` dosyası
//! - 1 adet `rules.txt` dosyası
//! - Boost kaynak kodu URL'si VEYA C++ kaynak kodu URL'si (en az biri zorunlu)

use std::path::{Path, PathBuf};

use gpui::{ClipboardItem, Context, FontWeight, IntoElement, div, prelude::*, px};

use boost_updater::{CommunityLibrary, LibrarySubmissionInput, is_valid_http_url};

/// Windows Gezgini "Yol olarak kopyala" (`"C:\yol\dosya.dll"`) tırnaklarını temizler.
fn strip_path_quotes(raw: &str) -> &str {
    let t = raw.trim();
    if t.len() >= 2 && t.starts_with('"') && t.ends_with('"') {
        t[1..t.len() - 1].trim()
    } else {
        t
    }
}

fn is_existing_file_with_ext(raw: &str, ext_lower: &str) -> bool {
    let clean = strip_path_quotes(raw);
    if clean.is_empty() {
        return false;
    }
    let path = Path::new(clean);
    path.is_file()
        && path
            .extension()
            .and_then(|e| e.to_str())
            .map(|e| e.eq_ignore_ascii_case(ext_lower))
            .unwrap_or(false)
}

fn is_existing_file_named(raw: &str, expected_name: &str) -> bool {
    let clean = strip_path_quotes(raw);
    if clean.is_empty() {
        return false;
    }
    let path = Path::new(clean);
    path.is_file()
        && path
            .file_name()
            .and_then(|n| n.to_str())
            .map(|n| n.eq_ignore_ascii_case(expected_name))
            .unwrap_or(false)
}

use crate::app::{ActiveField, BoostIdeApp};
use crate::theme::{DARK, hex, hex_alpha, radius, spacing};
use crate::updater_bridge::{
    spawn_download_library, spawn_list_libraries, spawn_publish_library,
};

/// Kütüphane modalındaki aktif sekme.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum LibraryTab {
    Browse,
    Upload,
}

/// Topluluk kütüphanesi dosya önizleme penceresi durumu.
pub struct LibraryPreview {
    pub title: String,
    pub content: String,
}

/// Topluluk kütüphaneleri tarayıcısı ve yükleme formu durumu.
pub struct LibrariesModalState {
    pub visible: bool,
    pub tab: LibraryTab,
    pub libraries: Vec<CommunityLibrary>,
    pub loading: bool,
    pub busy: bool,
    pub status_message: String,
    pub is_error: bool,
    pub preview: Option<LibraryPreview>,
    // Yükleme formu alanları:
    pub form_name: String,
    pub form_version: String,
    pub form_summary: String,
    pub form_author: String,
    pub form_dll_path: String,
    pub form_readme_path: String,
    pub form_rules_path: String,
    pub form_boost_url: String,
    pub form_cpp_url: String,
}

impl Default for LibrariesModalState {
    fn default() -> Self {
        Self {
            visible: false,
            tab: LibraryTab::Browse,
            libraries: Vec::new(),
            loading: false,
            busy: false,
            status_message: "Topluluk kütüphaneleri hazır.".to_string(),
            is_error: false,
            preview: None,
            form_name: String::new(),
            form_version: "1.0.0".to_string(),
            form_summary: String::new(),
            form_author: String::new(),
            form_dll_path: String::new(),
            form_readme_path: String::new(),
            form_rules_path: String::new(),
            form_boost_url: String::new(),
            form_cpp_url: String::new(),
        }
    }
}

impl BoostIdeApp {
    /// Kütüphaneler modalını açar ve sunucudaki güncel listeyi çeker.
    pub(crate) fn open_libraries_modal(&mut self, initial_tab: LibraryTab) {
        self.close_other_modals();
        self.libraries_modal.visible = true;
        self.libraries_modal.tab = initial_tab;
        self.libraries_modal.preview = None;
        self.transitions.modal_alpha.set_target(1.0);
        if self.libraries_modal.form_author.trim().is_empty() && !self.publisher_modal.email.is_empty() {
            if let Some(name) = self.publisher_modal.email.split('@').next() {
                self.libraries_modal.form_author = name.to_string();
            }
        }
        if initial_tab == LibraryTab::Upload {
            self.active_field = ActiveField::LibName;
        }
        self.refresh_libraries_list();
    }

    /// Supabase `public.boost_libraries` tablosundan yayınlanmış kütüphaneleri yeniler.
    pub(crate) fn refresh_libraries_list(&mut self) {
        self.libraries_modal.loading = true;
        self.libraries_modal.is_error = false;
        self.libraries_modal.status_message = "Sunucudan kütüphaneler getiriliyor...".to_string();
        spawn_list_libraries(self.workspace.supabase_config.clone(), self.worker_tx.clone());
    }

    /// Yükleme formunu doğrular ve arka planda `boost-libraries` kovasına gönderir.
    pub(crate) fn submit_library_upload(&mut self) {
        let Some(session) = self.publisher_modal.session.clone() else {
            self.libraries_modal.is_error = true;
            self.libraries_modal.status_message =
                "Kütüphane yüklemek için önce Hesap / Sunucu penceresinden giriş yap veya kaydol."
                    .to_string();
            self.transitions
                .show_toast("Önce sunucuya giriş yapmalısın.", true);
            return;
        };

        let input = LibrarySubmissionInput {
            name: self.libraries_modal.form_name.clone(),
            slug: String::new(),
            version: self.libraries_modal.form_version.clone(),
            summary: self.libraries_modal.form_summary.clone(),
            author_name: self.libraries_modal.form_author.clone(),
            dll_path: PathBuf::from(strip_path_quotes(&self.libraries_modal.form_dll_path)),
            readme_path: PathBuf::from(strip_path_quotes(&self.libraries_modal.form_readme_path)),
            rules_path: PathBuf::from(strip_path_quotes(&self.libraries_modal.form_rules_path)),
            boost_source_url: self.libraries_modal.form_boost_url.clone(),
            cpp_source_url: self.libraries_modal.form_cpp_url.clone(),
        };

        if let Err(err) = boost_updater::validate_library_submission(&input) {
            self.libraries_modal.is_error = true;
            self.libraries_modal.status_message = err.clone();
            self.transitions.show_toast(err, true);
            return;
        }

        self.libraries_modal.busy = true;
        self.libraries_modal.is_error = false;
        self.libraries_modal.status_message =
            ".dll, README.md ve rules.txt yükleniyor...".to_string();
        spawn_publish_library(
            self.workspace.supabase_config.clone(),
            session,
            input,
            self.worker_tx.clone(),
        );
    }

    /// Topluluk kütüphanesi yükleme ve tarama modalını çizer.
    pub(crate) fn render_libraries_modal(&self, cx: &mut Context<Self>) -> impl IntoElement {
        let alpha = self.transitions.modal_alpha.value().clamp(0.15, 1.0);
        let tab = self.libraries_modal.tab;
        let has_dll = is_existing_file_with_ext(&self.libraries_modal.form_dll_path, "dll");
        let has_readme = is_existing_file_named(&self.libraries_modal.form_readme_path, "README.md");
        let has_rules = is_existing_file_named(&self.libraries_modal.form_rules_path, "rules.txt");
        let has_source = is_valid_http_url(&self.libraries_modal.form_boost_url)
            || is_valid_http_url(&self.libraries_modal.form_cpp_url);

        let logged_in = self.publisher_modal.session.is_some();

        let modal_field = |id: &'static str,
                           label: &'static str,
                           value: String,
                           placeholder: &'static str,
                           field: ActiveField,
                           cx: &mut Context<Self>| {
            let focused = self.active_field == field;
            div()
                .flex()
                .flex_col()
                .gap(px(3.0))
                .child(
                    div()
                        .text_xs()
                        .text_color(hex(DARK.text_secondary))
                        .child(label),
                )
                .child(
                    div()
                        .id(id)
                        .w_full()
                        .px(px(spacing::SM))
                        .py(px(5.0))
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

        let rule_badge = |ok: bool, text: &'static str| {
            div()
                .px(px(8.0))
                .py(px(3.0))
                .rounded(px(radius::SM))
                .bg(hex_alpha(if ok { DARK.success } else { DARK.warning }, 0.16))
                .border_1()
                .border_color(hex_alpha(if ok { DARK.success } else { DARK.warning }, 0.45))
                .text_xs()
                .text_color(hex(if ok { DARK.success } else { DARK.warning }))
                .child(format!("{} {}", if ok { "✓" } else { "•" }, text))
        };

        let body = match tab {
            LibraryTab::Browse => div()
                .flex_1()
                .overflow_hidden()
                .flex()
                .flex_col()
                .gap(px(spacing::SM))
                .child(
                    div()
                        .flex()
                        .items_center()
                        .justify_between()
                        .child(
                            div()
                                .text_xs()
                                .text_color(hex(DARK.text_secondary))
                                .child(format!(
                                    "Yayınlanmış kütüphaneler ({})",
                                    self.libraries_modal.libraries.len()
                                )),
                        )
                        .child(
                            Self::action_button("btn-lib-refresh", "Listeyi Yenile", DARK.bg_elevated, DARK.text_primary)
                                .on_click(cx.listener(|this, _, _, cx| {
                                    this.refresh_libraries_list();
                                    cx.notify();
                                })),
                        ),
                )
                .when_some(self.libraries_modal.preview.as_ref(), |el, prev| {
                    el.child(
                        div()
                            .max_h(px(160.0))
                            .p(px(spacing::SM))
                            .rounded(px(radius::MD))
                            .bg(hex(DARK.bg_canvas))
                            .border_1()
                            .border_color(hex(DARK.accent))
                            .flex()
                            .flex_col()
                            .gap(px(4.0))
                            .child(
                                div()
                                    .flex()
                                    .items_center()
                                    .justify_between()
                                    .child(
                                        div()
                                            .text_xs()
                                            .font_weight(FontWeight::BOLD)
                                            .text_color(hex(DARK.accent))
                                            .child(prev.title.clone()),
                                    )
                                    .child(
                                        div()
                                            .id("btn-lib-preview-close")
                                            .px(px(6.0))
                                            .py(px(1.0))
                                            .rounded(px(radius::SM))
                                            .bg(hex(DARK.bg_elevated))
                                            .text_xs()
                                            .text_color(hex(DARK.text_secondary))
                                            .cursor_pointer()
                                            .child("Kapat")
                                            .on_click(cx.listener(|this, _, _, cx| {
                                                this.libraries_modal.preview = None;
                                                cx.notify();
                                            })),
                                    ),
                            )
                            .child(
                                div()
                                    .id("lib-preview-scroll")
                                    .flex_1()
                                    .overflow_scroll()
                                    .text_xs()
                                    .text_color(hex(DARK.text_primary))
                                    .child(prev.content.clone()),
                            ),
                    )
                })
                .child(
                    div()
                        .id("lib-list-scroll")
                        .flex_1()
                        .overflow_scroll()
                        .flex()
                        .flex_col()
                        .gap(px(spacing::SM))
                        .when(self.libraries_modal.libraries.is_empty(), |el| {
                            el.child(
                                div()
                                    .p(px(spacing::LG))
                                    .rounded(px(radius::MD))
                                    .bg(hex(DARK.bg_canvas))
                                    .border_1()
                                    .border_color(hex(DARK.border))
                                    .text_xs()
                                    .text_color(hex(DARK.text_muted))
                                    .child(if self.libraries_modal.loading {
                                        "Topluluk kütüphaneleri yükleniyor..."
                                    } else {
                                        "Henüz yayınlanmış topluluk kütüphanesi yok. 'Kütüphane Yükle' sekmesinden ilk .dll + README.md + rules.txt paketini paylaşabilirsin!"
                                    }),
                            )
                        })
                        .children(self.libraries_modal.libraries.iter().enumerate().map(|(idx, lib)| {
                            let lib_dl = lib.clone();
                            let lib_readme_title = format!("{} — README.md", lib.name);
                            let lib_readme_body = lib.readme_content.clone();
                            let lib_rules_title = format!("{} — rules.txt", lib.name);
                            let lib_rules_body = lib.rules_content.clone();
                            let boost_url = lib.boost_source_url.clone().unwrap_or_default();
                            let cpp_url = lib.cpp_source_url.clone().unwrap_or_default();
                            let sha_short: String = lib.dll_sha256.chars().take(12).collect();

                            div()
                                .id(("lib-card", idx))
                                .p(px(spacing::MD))
                                .rounded(px(radius::MD))
                                .bg(hex(DARK.bg_canvas))
                                .border_1()
                                .border_color(hex(DARK.border))
                                .flex()
                                .flex_col()
                                .gap(px(spacing::XS + 2.0))
                                .child(
                                    div()
                                        .flex()
                                        .items_center()
                                        .justify_between()
                                        .child(
                                            div()
                                                .flex()
                                                .items_center()
                                                .gap(px(spacing::SM))
                                                .child(
                                                    div()
                                                        .text_sm()
                                                        .font_weight(FontWeight::BOLD)
                                                        .text_color(hex(DARK.text_primary))
                                                        .child(lib.name.clone()),
                                                )
                                                .child(
                                                    div()
                                                        .px(px(6.0))
                                                        .py(px(1.0))
                                                        .rounded(px(radius::SM))
                                                        .bg(hex_alpha(DARK.accent, 0.2))
                                                        .text_xs()
                                                        .text_color(hex(DARK.accent))
                                                        .child(format!("v{}", lib.version)),
                                                ),
                                        )
                                        .child(
                                            div()
                                                .text_xs()
                                                .text_color(hex(DARK.text_muted))
                                                .child(format!(
                                                    "Yazar: {} • {} indirme",
                                                    lib.author_name, lib.downloads_count
                                                )),
                                        ),
                                )
                                .when(!lib.summary.trim().is_empty(), |el| {
                                    el.child(
                                        div()
                                            .text_xs()
                                            .text_color(hex(DARK.text_secondary))
                                            .child(lib.summary.clone()),
                                    )
                                })
                                .child(
                                    div()
                                        .flex()
                                        .flex_wrap()
                                        .gap(px(6.0))
                                        .text_xs()
                                        .child(rule_badge(true, "DLL"))
                                        .child(rule_badge(true, "README.md"))
                                        .child(rule_badge(true, "rules.txt"))
                                        .child(
                                            div()
                                                .text_xs()
                                                .text_color(hex(DARK.text_muted))
                                                .child(format!(
                                                    "{} ({} KB) • sha256:{}…",
                                                    lib.dll_file_name,
                                                    (lib.dll_size_bytes / 1024).max(1),
                                                    sha_short
                                                )),
                                        ),
                                )
                                .child(
                                    div()
                                        .flex()
                                        .flex_wrap()
                                        .items_center()
                                        .gap(px(6.0))
                                        .child(
                                            div()
                                                .id(("lib-dl-btn", idx))
                                                .px(px(10.0))
                                                .py(px(4.0))
                                                .rounded(px(radius::SM))
                                                .bg(hex(DARK.success))
                                                .text_xs()
                                                .font_weight(FontWeight::SEMIBOLD)
                                                .text_color(hex(0x0B140E))
                                                .cursor_pointer()
                                                .child("İndir / Kur")
                                                .on_click(cx.listener(move |this, _, _, cx| {
                                                    let dest = this.workspace.root.join("libraries");
                                                    this.libraries_modal.busy = true;
                                                    this.libraries_modal.status_message = format!(
                                                        "'{}' indiriliyor ve SHA-256 doğrulanıyor...",
                                                        lib_dl.name
                                                    );
                                                    spawn_download_library(
                                                        this.workspace.supabase_config.clone(),
                                                        lib_dl.clone(),
                                                        dest,
                                                        this.publisher_modal.session.clone(),
                                                        this.worker_tx.clone(),
                                                    );
                                                    cx.notify();
                                                })),
                                        )
                                        .child(
                                            div()
                                                .id(("lib-readme-btn", idx))
                                                .px(px(8.0))
                                                .py(px(4.0))
                                                .rounded(px(radius::SM))
                                                .bg(hex(DARK.bg_elevated))
                                                .text_xs()
                                                .text_color(hex(DARK.text_primary))
                                                .cursor_pointer()
                                                .child("README.md")
                                                .on_click(cx.listener(move |this, _, _, cx| {
                                                    this.libraries_modal.preview = Some(LibraryPreview {
                                                        title: lib_readme_title.clone(),
                                                        content: lib_readme_body.clone(),
                                                    });
                                                    cx.notify();
                                                })),
                                        )
                                        .child(
                                            div()
                                                .id(("lib-rules-btn", idx))
                                                .px(px(8.0))
                                                .py(px(4.0))
                                                .rounded(px(radius::SM))
                                                .bg(hex(DARK.bg_elevated))
                                                .text_xs()
                                                .text_color(hex(DARK.text_primary))
                                                .cursor_pointer()
                                                .child("rules.txt")
                                                .on_click(cx.listener(move |this, _, _, cx| {
                                                    this.libraries_modal.preview = Some(LibraryPreview {
                                                        title: lib_rules_title.clone(),
                                                        content: lib_rules_body.clone(),
                                                    });
                                                    cx.notify();
                                                })),
                                        )
                                        .when(!boost_url.is_empty(), |el| {
                                            let url_copy = boost_url.clone();
                                            el.child(
                                                div()
                                                    .id(("lib-boost-url", idx))
                                                    .px(px(8.0))
                                                    .py(px(4.0))
                                                    .rounded(px(radius::SM))
                                                    .bg(hex_alpha(DARK.accent, 0.2))
                                                    .text_xs()
                                                    .text_color(hex(DARK.accent))
                                                    .cursor_pointer()
                                                    .child("Boost Kaynak Linkini Kopyala")
                                                    .on_click(cx.listener(move |this, _, _, cx| {
                                                        cx.write_to_clipboard(ClipboardItem::new_string(url_copy.clone()));
                                                        this.transitions.show_toast("Boost kaynak kodu linki kopyalandı.", false);
                                                        cx.notify();
                                                    })),
                                            )
                                        })
                                        .when(!cpp_url.is_empty(), |el| {
                                            let url_copy = cpp_url.clone();
                                            el.child(
                                                div()
                                                    .id(("lib-cpp-url", idx))
                                                    .px(px(8.0))
                                                    .py(px(4.0))
                                                    .rounded(px(radius::SM))
                                                    .bg(hex_alpha(DARK.accent, 0.2))
                                                    .text_xs()
                                                    .text_color(hex(DARK.accent))
                                                    .cursor_pointer()
                                                    .child("C++ Kaynak Linkini Kopyala")
                                                    .on_click(cx.listener(move |this, _, _, cx| {
                                                        cx.write_to_clipboard(ClipboardItem::new_string(url_copy.clone()));
                                                        this.transitions.show_toast("C++ kaynak kodu linki kopyalandı.", false);
                                                        cx.notify();
                                                    })),
                                            )
                                        }),
                                )
                        })),
                )
                .into_any_element(),
            LibraryTab::Upload => div()
                .id("lib-upload-scroll")
                .flex_1()
                .overflow_scroll()
                .flex()
                .flex_col()
                .gap(px(spacing::SM))
                .child(
                    div()
                        .p(px(spacing::SM))
                        .rounded(px(radius::MD))
                        .bg(hex(DARK.bg_canvas))
                        .border_1()
                        .border_color(hex(DARK.border))
                        .flex()
                        .flex_wrap()
                        .gap(px(6.0))
                        .child(rule_badge(has_dll, "1x .dll zorunlu"))
                        .child(rule_badge(has_readme, "README.md zorunlu"))
                        .child(rule_badge(has_rules, "rules.txt zorunlu"))
                        .child(rule_badge(has_source, "Boost veya C++ kaynak linki zorunlu")),
                )
                .when(!logged_in, |el| {
                    el.child(
                        div()
                            .p(px(spacing::SM))
                            .rounded(px(radius::SM))
                            .bg(hex_alpha(DARK.warning, 0.14))
                            .border_1()
                            .border_color(hex(DARK.warning))
                            .flex()
                            .items_center()
                            .justify_between()
                            .child(
                                div()
                                    .text_xs()
                                    .text_color(hex(DARK.warning))
                                    .child("Kütüphane yüklemek için önce sunucu hesabınla giriş yap veya kaydol."),
                            )
                            .child(
                                Self::action_button("btn-lib-goto-login", "Giriş Yap / Kaydol", DARK.warning, 0x1A1305)
                                    .on_click(cx.listener(|this, _, _, cx| {
                                        this.libraries_modal.visible = false;
                                        this.publisher_modal.visible = true;
                                        this.active_field = ActiveField::LoginEmail;
                                        cx.notify();
                                    })),
                            ),
                    )
                })
                .child(
                    div()
                        .flex()
                        .gap(px(spacing::SM))
                        .child(div().flex_1().child(modal_field(
                            "lib-f-name",
                            "Kütüphane Adı *",
                            self.libraries_modal.form_name.clone(),
                            "Örn: Boost Ses Motoru",
                            ActiveField::LibName,
                            cx,
                        )))
                        .child(div().w(px(120.0)).child(modal_field(
                            "lib-f-ver",
                            "Sürüm (SemVer) *",
                            self.libraries_modal.form_version.clone(),
                            "1.0.0",
                            ActiveField::LibVersion,
                            cx,
                        )))
                        .child(div().w(px(180.0)).child(modal_field(
                            "lib-f-author",
                            "Yazar *",
                            self.libraries_modal.form_author.clone(),
                            "Geliştirici adı",
                            ActiveField::LibAuthor,
                            cx,
                        ))),
                )
                .child(modal_field(
                    "lib-f-summary",
                    "Kısa Açıklama",
                    self.libraries_modal.form_summary.clone(),
                    "Bu kütüphane ne işe yarar? (Ctrl+V ile yapıştırabilirsin)",
                    ActiveField::LibSummary,
                    cx,
                ))
                .child(modal_field(
                    "lib-f-dll",
                    "Zorunlu .dll Dosya Yolu *",
                    self.libraries_modal.form_dll_path.clone(),
                    r"C:\yol\benim_kutuphanem.dll",
                    ActiveField::LibDllPath,
                    cx,
                ))
                .child(
                    div()
                        .flex()
                        .gap(px(spacing::SM))
                        .child(div().flex_1().child(modal_field(
                            "lib-f-readme",
                            "Zorunlu README.md Yolu *",
                            self.libraries_modal.form_readme_path.clone(),
                            r"C:\yol\README.md",
                            ActiveField::LibReadmePath,
                            cx,
                        )))
                        .child(div().flex_1().child(modal_field(
                            "lib-f-rules",
                            "Zorunlu rules.txt Yolu *",
                            self.libraries_modal.form_rules_path.clone(),
                            r"C:\yol\rules.txt",
                            ActiveField::LibRulesPath,
                            cx,
                        ))),
                )
                .child(
                    div()
                        .flex()
                        .gap(px(spacing::SM))
                        .child(div().flex_1().child(modal_field(
                            "lib-f-boost-url",
                            "Boost Kaynak Kodu Linki (Boost veya C++ zorunlu)",
                            self.libraries_modal.form_boost_url.clone(),
                            "https://github.com/kullanici/boost-lib",
                            ActiveField::LibBoostUrl,
                            cx,
                        )))
                        .child(div().flex_1().child(modal_field(
                            "lib-f-cpp-url",
                            "C++ Kaynak Kodu Linki (Boost veya C++ zorunlu)",
                            self.libraries_modal.form_cpp_url.clone(),
                            "https://github.com/kullanici/cpp-lib",
                            ActiveField::LibCppUrl,
                            cx,
                        ))),
                )
                .child(
                    div()
                        .flex()
                        .justify_end()
                        .gap(px(spacing::SM))
                        .child(
                            Self::action_button(
                                "btn-lib-publish",
                                "Kütüphaneyi Doğrula ve Yayınla",
                                if logged_in && !self.libraries_modal.busy {
                                    DARK.success
                                } else {
                                    DARK.bg_elevated
                                },
                                if logged_in && !self.libraries_modal.busy {
                                    0x0B140E
                                } else {
                                    DARK.text_muted
                                },
                            )
                            .on_click(cx.listener(|this, _, _, cx| {
                                this.submit_library_upload();
                                cx.notify();
                            })),
                        ),
                )
                .into_any_element(),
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
                    .w(px(820.0))
                    .h(px(620.0))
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
                                    .gap(px(spacing::SM))
                                    .child(
                                        div()
                                            .text_sm()
                                            .font_weight(FontWeight::BOLD)
                                            .text_color(hex(DARK.text_primary))
                                            .child("Topluluk Kütüphane Alanı"),
                                    )
                                    .child(
                                        Self::action_button(
                                            "btn-lib-tab-browse",
                                            "Kütüphaneler",
                                            if tab == LibraryTab::Browse {
                                                DARK.accent
                                            } else {
                                                DARK.bg_elevated
                                            },
                                            if tab == LibraryTab::Browse {
                                                0xFFFFFF
                                            } else {
                                                DARK.text_secondary
                                            },
                                        )
                                        .on_click(cx.listener(|this, _, _, cx| {
                                            this.libraries_modal.tab = LibraryTab::Browse;
                                            this.active_field = ActiveField::Editor;
                                            this.refresh_libraries_list();
                                            cx.notify();
                                        })),
                                    )
                                    .child(
                                        Self::action_button(
                                            "btn-lib-tab-upload",
                                            "Kütüphane Yükle (+)",
                                            if tab == LibraryTab::Upload {
                                                DARK.accent
                                            } else {
                                                DARK.bg_elevated
                                            },
                                            if tab == LibraryTab::Upload {
                                                0xFFFFFF
                                            } else {
                                                DARK.text_secondary
                                            },
                                        )
                                        .on_click(cx.listener(|this, _, _, cx| {
                                            this.libraries_modal.tab = LibraryTab::Upload;
                                            this.active_field = ActiveField::LibName;
                                            cx.notify();
                                        })),
                                    ),
                            )
                            .child(
                                Self::action_button("btn-lib-close", "Kapat", DARK.bg_elevated, DARK.text_secondary)
                                    .on_click(cx.listener(|this, _, _, cx| {
                                        this.libraries_modal.visible = false;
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
                            .border_color(hex(if self.libraries_modal.is_error {
                                DARK.danger
                            } else {
                                DARK.border
                            }))
                            .text_xs()
                            .text_color(hex(if self.libraries_modal.is_error {
                                DARK.danger
                            } else {
                                DARK.text_secondary
                            }))
                            .child(self.libraries_modal.status_message.clone()),
                    ),
            )
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::fs;

    #[test]
    fn strip_path_quotes_and_file_checks_work() {
        assert_eq!(strip_path_quotes(r#""C:\foo bar\lib.dll""#), r"C:\foo bar\lib.dll");
        assert_eq!(strip_path_quotes(r"  C:\foo\lib.dll  "), r"C:\foo\lib.dll");

        let dir = std::env::temp_dir().join(format!("boost_lib_ui_test_{}", std::process::id()));
        let _ = fs::remove_dir_all(&dir);
        fs::create_dir_all(&dir).unwrap();

        let dll = dir.join("test.dll");
        let readme = dir.join("README.md");
        let wrong_readme = dir.join("my_readme.md");
        let rules = dir.join("rules.txt");
        fs::write(&dll, b"MZ").unwrap();
        fs::write(&readme, "# Test readme icerigi").unwrap();
        fs::write(&wrong_readme, "# Yanlis ad").unwrap();
        fs::write(&rules, "Kural metni en az on karakter").unwrap();

        assert!(is_existing_file_with_ext(&format!("\"{}\"", dll.display()), "dll"));
        assert!(!is_existing_file_with_ext(&dir.join("missing.dll").display().to_string(), "dll"));
        assert!(is_existing_file_named(&readme.display().to_string(), "README.md"));
        assert!(!is_existing_file_named(&wrong_readme.display().to_string(), "README.md"));
        assert!(is_existing_file_named(&rules.display().to_string(), "rules.txt"));

        let _ = fs::remove_dir_all(&dir);
    }
}
