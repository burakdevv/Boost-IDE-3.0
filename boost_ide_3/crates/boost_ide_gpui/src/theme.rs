//! # theme.rs — Boost IDE 3.0 Tasarım Sistemi ve Renk Token'ları
//!
//! @file    theme.rs
//! @module  UI.Theme
//! @purpose VS Code / Zed Modern Dark paletini, 4px/8px ızgara (grid) boşluk
//!          sabitlerini, sözdizimi renklendirme (syntax highlighting) palet
//!          ön ayarlarını ve imleç (cursor) ön ayarlarını tek merkezden sağlar.
//!
//! Tüm renkler sRGB 24-bit tamsayı (0xRRGGBB) olarak tutulur; böylece hem
//! GPUI `rgb()` çağrılarında doğrudan kullanılabilir hem de başsız (headless)
//! `--self-test` kipinde pencere bağlamı olmadan doğrulanabilir.

use gpui::{Hsla, Rgba, rgb};

/// 4px/8px ızgara sistemine bağlı temel boşluk token'ları (mantıksal piksel).
pub mod spacing {
    /// En küçük iç boşluk ve ince ayırıcı birimi.
    pub const XS: f32 = 4.0;
    /// Standart bileşen içi aralık.
    pub const SM: f32 = 8.0;
    /// Kart ve panel içi konforlu boşluk.
    pub const MD: f32 = 12.0;
    /// Bölüm ve modal içi ana dolgu.
    pub const LG: f32 = 16.0;
    /// Büyük yerleşim ayracı.
    #[allow(dead_code)]
    pub const XL: f32 = 24.0;
    /// Üst başlık ve eylem çubuğu yüksekliği.
    pub const TOP_BAR_HEIGHT: f32 = 44.0;
    /// Editör sekme çubuğu yüksekliği.
    pub const TAB_BAR_HEIGHT: f32 = 36.0;
    /// Alt durum çubuğu yüksekliği.
    pub const STATUS_BAR_HEIGHT: f32 = 24.0;
    /// Sol dosya gezgini varsayılan genişliği.
    pub const SIDEBAR_WIDTH: f32 = 256.0;
    /// Sağ denetçi paneli varsayılan genişliği.
    pub const INSPECTOR_WIDTH: f32 = 288.0;
    /// Alt çıktı/terminal paneli varsayılan yüksekliği.
    pub const TERMINAL_HEIGHT: f32 = 216.0;
}

/// Köşe yuvarlatma (border radius) token'ları.
pub mod radius {
    /// Küçük rozet ve düğme kenar yuvarlatması.
    pub const SM: f32 = 4.0;
    /// Panel, girdi kutusu ve açılır menü yuvarlatması.
    pub const MD: f32 = 6.0;
    /// Modal kart yuvarlatması.
    pub const LG: f32 = 8.0;
}

/// VS Code / Zed Modern Dark temel yüzey ve vurgu renkleri.
/// Cyberpunk/neon tonları bilinçli olarak dışarıda bırakılmıştır; yüksek
/// okunabilirlik ve uzun süreli geliştirme konforu hedeflenir.
#[derive(Debug, Clone, Copy)]
pub struct Palette {
    /// Editör ana tuvali ve en derin arka plan (#181818).
    pub bg_canvas: u32,
    /// Yan çubuk, terminal ve başlık çubuğu yüzeyi (#1F1F1F).
    pub bg_panel: u32,
    /// Kart, bağlam menüsü ve yükseltilmiş içerik yüzeyi (#252526).
    pub bg_surface: u32,
    /// Hover, seçili satır ve aktif kontrol yüzeyi (#2B2B2B).
    pub bg_elevated: u32,
    /// İnce 1px yapısal kenarlık (#323234).
    pub border: u32,
    /// Güçlü kenarlık (modal ve menü çerçevesi) (#404044).
    pub border_strong: u32,
    /// Ana okunabilir metin (#E5E7EB).
    pub text_primary: u32,
    /// İkincil açıklama ve etiket metni (#A1A1AA).
    pub text_secondary: u32,
    /// Satır numarası ve pasif metin (#6E7681).
    pub text_muted: u32,
    /// Birincil marka ve eylem vurgusu (#0078D4).
    pub accent: u32,
    /// Birincil vurgu hover tonu (#1A88DF).
    #[allow(dead_code)]
    pub accent_hover: u32,
    /// Başarı ve doğrulanmış durum (#22C55E).
    pub success: u32,
    /// Uyarı ve bekleyen durum (#F59E0B).
    pub warning: u32,
    /// Hata ve kritik uyarı (#EF4444).
    pub danger: u32,
}

/// Varsayılan Boost IDE 3.0 Modern Dark palet sabiti.
pub const DARK: Palette = Palette {
    bg_canvas: 0x181818,
    bg_panel: 0x1F1F1F,
    bg_surface: 0x252526,
    bg_elevated: 0x2B2B2B,
    border: 0x323234,
    border_strong: 0x454549,
    text_primary: 0xE5E7EB,
    text_secondary: 0xA1A1AA,
    text_muted: 0x6E7681,
    accent: 0x0078D4,
    accent_hover: 0x1C8AE0,
    success: 0x22C55E,
    warning: 0xF59E0B,
    danger: 0xEF4444,
};

/// Sözdizimi token sınıfları için renk haritası.
/// Sahiplik: Salt kopyalanabilir (Copy) değer yapısı; dinamik tahsis içermez.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct SyntaxColors {
    pub keyword: u32,
    pub function: u32,
    pub string: u32,
    pub number: u32,
    pub comment: u32,
    pub ui_node: u32,
    pub special: u32,
    pub color_literal: u32,
    pub plain: u32,
}

/// Kullanıcı tarafından komut menüsünden seçilebilen sözdizimi renk ön ayarları.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum SyntaxPreset {
    /// Dengeli Zed/VS Code koyu sözdizimi renkleri.
    ModernDark,
    /// Yüksek kontrastlı sunum/okuma odaklı renkler.
    HighContrast,
    /// Yumuşak, göz yormayan nötr tonlar.
    SoftSlate,
}

impl SyntaxPreset {
    /// Ön ayarın arayüzde gösterilecek kısa Türkçe adını döndürür.
    pub const fn label(self) -> &'static str {
        match self {
            Self::ModernDark => "Modern Dark",
            Self::HighContrast => "Yüksek Kontrast",
            Self::SoftSlate => "Yumuşak Slate",
        }
    }

    /// Sıradaki sözdizimi ön ayarına döngüsel geçiş yapar.
    pub const fn next(self) -> Self {
        match self {
            Self::ModernDark => Self::HighContrast,
            Self::HighContrast => Self::SoftSlate,
            Self::SoftSlate => Self::ModernDark,
        }
    }

    /// Aktif ön ayara karşılık gelen 24-bit RGB sözdizimi renk tablosunu üretir.
    pub const fn colors(self) -> SyntaxColors {
        match self {
            Self::ModernDark => SyntaxColors {
                keyword: 0x569CD6,
                function: 0xDCDCAA,
                string: 0xCE9178,
                number: 0xB5CEA8,
                comment: 0x6A9955,
                ui_node: 0x4EC9B0,
                special: 0xC586C0,
                color_literal: 0xF59E0B,
                plain: 0xD4D4D4,
            },
            Self::HighContrast => SyntaxColors {
                keyword: 0x79C0FF,
                function: 0xFFE58F,
                string: 0xFFA657,
                number: 0xA5D6FF,
                comment: 0x8B949E,
                ui_node: 0x56D364,
                special: 0xD2A8FF,
                color_literal: 0xFFCB6B,
                plain: 0xF3F4F6,
            },
            Self::SoftSlate => SyntaxColors {
                keyword: 0x7AA2F7,
                function: 0xE0AF68,
                string: 0x9ECE6A,
                number: 0xFF9E64,
                comment: 0x737AA2,
                ui_node: 0x73DACA,
                special: 0xBB9AF7,
                color_literal: 0xF59E0B,
                plain: 0xC0CAF5,
            },
        }
    }
}

/// Editörde gösterilen imleç biçim ön ayarları.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum CursorPreset {
    /// İnce dikey çubuk (VS Code varsayılanı).
    Bar,
    /// Tam karakter bloğu.
    Block,
    /// Alt çizgi imleci.
    Underline,
}

impl CursorPreset {
    /// İmleç ön ayarının Türkçe etiketini döndürür.
    pub const fn label(self) -> &'static str {
        match self {
            Self::Bar => "Çubuk",
            Self::Block => "Blok",
            Self::Underline => "Alt Çizgi",
        }
    }

    /// Sıradaki imleç ön ayarına geçer.
    pub const fn next(self) -> Self {
        match self {
            Self::Bar => Self::Block,
            Self::Block => Self::Underline,
            Self::Underline => Self::Bar,
        }
    }
}

/// 24-bit RGB tamsayı değerini GPUI `Rgba` türüne dönüştürür.
#[inline]
pub fn hex(color: u32) -> Rgba {
    rgb(color)
}

/// 24-bit RGB tamsayı değerini belirtilen saydamlık (0.0..=1.0) ile `Hsla`'ya çevirir.
#[inline]
pub fn hex_alpha(color: u32, alpha: f32) -> Hsla {
    let mut hsla: Hsla = rgb(color).into();
    hsla.a = alpha.clamp(0.0, 1.0);
    hsla
}

/// Dosya uzantısına göre gezgin (Explorer) rozet metni ve rengini döndürür.
pub fn file_badge(extension: &str) -> (&'static str, u32) {
    match extension.to_ascii_lowercase().as_str() {
        "bst" => ("BST", 0x0078D4),
        "bsd" => ("BSD", 0x4EC9B0),
        "bsa" => ("BSA", 0xC586C0),
        "bscx" => ("CFG", 0xF59E0B),
        "exe" => ("EXE", 0x22C55E),
        "dll" => ("DLL", 0x3B82F6),
        "bib" => ("BIB", 0xEAB308),
        "json" => ("JSON", 0x94A3B8),
        "ini" => ("INI", 0x94A3B8),
        "txt" | "md" => ("TXT", 0x9CA3AF),
        _ => ("FILE", 0x6B7280),
    }
}
