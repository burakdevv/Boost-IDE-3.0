//! # main.rs — Boost IDE 3.0 İnce Giriş Noktası (Thin Entry)
//!
//! @file    main.rs
//! @module  Entry
//! @purpose `--self-test` başsız (headless) doğrulama kipini yönetir veya
//!          `gpui_platform::application()` ile 1380x860 ortalanmış koyu temalı
//!          Boost IDE 3.0 masaüstü penceresini açar. İş mantığı içermez.

mod app;
mod commands;
mod editor;
mod libraries_ui;
mod syntax;
mod theme;
mod transitions;
mod updater_bridge;
mod workspace;

use gpui::{
    App, Bounds, TitlebarOptions, WindowBounds, WindowOptions, prelude::*, px, size,
};

use crate::app::BoostIdeApp;
use crate::commands::{COMMAND_REGISTRY, CommandId, find_command};
use crate::syntax::{BoostLang, TokenKind, tokenize_line};
use crate::workspace::{Workspace, extract_outline};

/// Başsız (headless) QA doğrulaması: sözdizimi renklendirici, çalışma alanı
/// yükleyici ve komut kayıt defterinin sağlığını pencere açmadan test eder.
fn run_self_test() -> Result<(), String> {
    // 1) Sözcüksel çözümleyici doğrulaması (.bst / .bsd / .bsa / .bscx).
    let bst_line = "make x = bc_lerp(0, 10, 0.5) // test";
    let bst_spans = tokenize_line(bst_line, BoostLang::Bst);
    let joined: String = bst_spans.iter().map(|s| s.text.as_str()).collect();
    if joined != bst_line {
        return Err("Sözdizimi çözümleyici satır bütünlüğünü koruyamadı.".to_string());
    }
    if !bst_spans.iter().any(|s| s.kind == TokenKind::Keyword)
        || !bst_spans.iter().any(|s| s.kind == TokenKind::Function)
        || !bst_spans.iter().any(|s| s.kind == TokenKind::Comment)
    {
        return Err("Sözdizimi çözümleyici beklenen token türlerini üretemedi.".to_string());
    }

    let bsd_spans = tokenize_line("button ok { fill: #0078D4 }", BoostLang::Bsd);
    if !bsd_spans.iter().any(|s| s.kind == TokenKind::UiNode)
        || !bsd_spans.iter().any(|s| s.kind == TokenKind::Color)
    {
        return Err(".bsd token doğrulaması başarısız.".to_string());
    }

    // 2) Çalışma alanı ve outline çıkarıcı doğrulaması.
    let ws = Workspace::load_default();
    if !ws.root.exists() {
        return Err(format!("Çalışma alanı dizini mevcut değil: {}", ws.root.display()));
    }
    let outline_sample = "screen S {\n panel P {\n button B {}\n }\n}\ntask T()\n when 1 == 1\n end\nend\nbuffer Buf {}\nshader Sh {}\n";
    let symbols = extract_outline(outline_sample);
    if symbols.len() != 7 {
        return Err(format!("Outline çıkarıcı 7 yerine {} sembol buldu.", symbols.len()));
    }

    // 3) Komut kayıt defteri doğrulaması.
    let required = [
        CommandId::StartProject,
        CommandId::BuildExe,
        CommandId::BuildDll,
        CommandId::BuildBib,
        CommandId::InspectBcfmlzu,
        CommandId::RunGui,
        CommandId::CheckUpdates,
        CommandId::OpenPublisher,
        CommandId::SaveFile,
        CommandId::NewFile,
        CommandId::SelectAll,
        CommandId::Copy,
        CommandId::Cut,
        CommandId::Paste,
        CommandId::Undo,
        CommandId::Redo,
        CommandId::RunCtrl5,
        CommandId::OpenLibraries,
    ];
    for id in required {
        if find_command(id).is_none() {
            return Err(format!("Komut kayıt defterinde eksik komut: {:?}", id));
        }
    }

    println!(
        "SELF_TEST_OK: root={} files={} dlls={} commands={} outline={}",
        ws.root.display(),
        ws.files.len(),
        ws.security_dlls.len(),
        COMMAND_REGISTRY.len(),
        symbols.len()
    );
    Ok(())
}

fn main() {
    // Başsız doğrulama bayrağı varsa pencere açmadan hızlıca denetle ve çık.
    if std::env::args().any(|arg| arg == "--self-test") {
        if let Err(err) = run_self_test() {
            eprintln!("SELF_TEST_FAIL: {}", err);
            std::process::exit(1);
        }
        return;
    }

    gpui_platform::application()
        .with_quit_mode(gpui::QuitMode::LastWindowClosed)
        .run(|cx: &mut App| {
            let bounds = Bounds::centered(None, size(px(1380.0), px(860.0)), cx);
            cx.open_window(
                WindowOptions {
                    window_bounds: Some(WindowBounds::Windowed(bounds)),
                    titlebar: Some(TitlebarOptions {
                        title: Some("Boost IDE 3.0".into()),
                        appears_transparent: false,
                        traffic_light_position: None,
                    }),
                    focus: true,
                    show: true,
                    ..Default::default()
                },
                |window, cx| cx.new(|cx| BoostIdeApp::new(window, cx)),
            )
            .detach_and_log_err(cx);
            cx.activate(true);
        });
}
