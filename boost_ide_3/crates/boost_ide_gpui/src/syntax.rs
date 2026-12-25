//! # syntax.rs — Boost (.bst, .bsd, .bsa, .bscx) Sözcüksel Çözümleyici
//!
//! @file    syntax.rs
//! @module  Core.Syntax
//! @purpose Boost mantık (`.bst`), tasarım (`.bsd`), düşük seviye grafik (`.bsa`)
//!          ve proje bildirimi (`.bscx`) dosyalarını satır bazlı renkli parçalara
//!          (`Span`) ayırır. Sıfır harici regex bağımlılığı kullanır; O(n) tek geçiş
//!          (single-pass) ile büyük dosyalarda dahi UI thread'i yormaz.

use crate::theme::SyntaxColors;

/// Tek bir sözdizimi parçasının (token) anlamsal türü.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum TokenKind {
    Keyword,
    Function,
    String,
    Number,
    Comment,
    UiNode,
    Special,
    Color,
    Plain,
}

impl TokenKind {
    /// Verilen aktif renk paletine göre token'ın 24-bit RGB rengini döndürür.
    pub const fn color(self, colors: &SyntaxColors) -> u32 {
        match self {
            Self::Keyword => colors.keyword,
            Self::Function => colors.function,
            Self::String => colors.string,
            Self::Number => colors.number,
            Self::Comment => colors.comment,
            Self::UiNode => colors.ui_node,
            Self::Special => colors.special,
            Self::Color => colors.color_literal,
            Self::Plain => colors.plain,
        }
    }
}

/// Satır içinde ardışık, aynı token türüne sahip metin parçası.
/// Sahiplik: Kendi `String` tamponunu taşır; böylece render aşamasında kaynak
/// satır ömrüne (lifetime) bağlı kalmadan güvenle GPUI öğelerine aktarılır.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Span {
    pub kind: TokenKind,
    pub text: String,
}

/// Dil türü; dosya uzantısından belirlenir.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum BoostLang {
    Bst,
    Bsd,
    Bsa,
    Bscx,
    Plain,
}

impl BoostLang {
    /// Dosya uzantısını (`bst`, `bsd`, `bsa`, `bscx` vb.) Boost diline eşler.
    pub fn from_extension(ext: &str) -> Self {
        match ext.to_ascii_lowercase().as_str() {
            "bst" => Self::Bst,
            "bsd" => Self::Bsd,
            "bsa" => Self::Bsa,
            "bscx" | "json" => Self::Bscx,
            _ => Self::Plain,
        }
    }
}

/// Boost kontrol ve bildirim anahtar kelimeleri.
const KEYWORDS: &[&str] = &[
    "make",
    "lock",
    "task",
    "give",
    "show",
    "when",
    "otherwise",
    "repeat",
    "in",
    "end",
    "use",
    "on",
    "animate",
    "and",
    "or",
    "not",
    "true",
    "false",
    "null",
    "if",
    "else",
    "for",
    "while",
    "return",
    "import",
    "export",
];

/// `.bsd` tasarım ve `.bsa` düşük seviye grafik düğümleri ile özellik adları.
const UI_NODES: &[&str] = &[
    "screen",
    "panel",
    "label",
    "button",
    "input",
    "box",
    "window",
    "grid",
    "list",
    "tab",
    "card",
    "buffer",
    "shader",
    "draw",
    "texture",
    "pipeline",
    "size",
    "theme",
    "header",
    "dock",
    "at",
    "pos",
    "fill",
    "color",
    "radius",
    "text",
    "font_size",
    "format",
    "backend",
    "simd",
    "vram_budget",
    "entry",
    "profile",
    "target",
    "fallback",
    "antialias",
];

/// Bilinen Boost stdlib / yerleşik fonksiyon adları (çağrı parantezi olmasa bile vurgulanır).
const BUILTIN_FUNCTIONS: &[&str] = &[
    "bc_lerp",
    "bc_crc32",
    "bc_sha256",
    "boost_stdlib_total_function_count",
    "var_mi",
    "press",
    "click",
    "hover",
    "focus",
];

/// Tek bir kaynak satırını belirtilen Boost diline göre renkli `Span` dizisine böler.
///
/// Parametreler:
/// - `line`: Satır sonu karakteri (`\n`) olmayan ham satır metni.
/// - `lang`: Dosya uzantısından seçilen `BoostLang`.
///
/// Dönüş: Satırdaki tüm karakterleri sırasıyla ve kayıpsız içeren `Vec<Span>`.
/// Yan etki: Yoktur (tamamen saf/pure fonksiyon).
pub fn tokenize_line(line: &str, lang: BoostLang) -> Vec<Span> {
    if matches!(lang, BoostLang::Plain) || line.is_empty() {
        return vec![Span {
            kind: TokenKind::Plain,
            text: line.to_string(),
        }];
    }

    let bytes = line.as_bytes();
    let len = bytes.len();
    let mut i = 0;
    let mut spans: Vec<Span> = Vec::with_capacity(8);

    while i < len {
        let ch = bytes[i];

        // 1) Satır içi yorumlar: `// ...` veya `; ...` (ini/bscx/bst uyumlu).
        if (ch == b'/' && i + 1 < len && bytes[i + 1] == b'/') || (lang == BoostLang::Bscx && ch == b'#') {
            push_span(&mut spans, TokenKind::Comment, &line[i..]);
            break;
        }

        // 2) Boost paket direktifleri: `!paket_adi` veya `$pack_paketadi`.
        if (ch == b'!' || ch == b'$') && i + 1 < len && is_ident_start(bytes[i + 1]) {
            let start = i;
            i += 1;
            while i < len && is_ident_continue(bytes[i]) {
                i += 1;
            }
            push_span(&mut spans, TokenKind::Special, &line[start..i]);
            continue;
        }

        // 3) Onaltılık renk değişmezi: `#RRGGBB` veya `#RGB` / `#RRGGBBAA`.
        if ch == b'#' {
            let start = i;
            let mut j = i + 1;
            while j < len && bytes[j].is_ascii_hexdigit() {
                j += 1;
            }
            let hex_len = j - (start + 1);
            if matches!(hex_len, 3 | 4 | 6 | 8) && (j == len || !is_ident_continue(bytes[j])) {
                push_span(&mut spans, TokenKind::Color, &line[start..j]);
                i = j;
                continue;
            }
        }

        // 4) Çift/tek tırnaklı dizgeler (kaçış karakteri destekli).
        if ch == b'"' || ch == b'\'' {
            let quote = ch;
            let start = i;
            i += 1;
            while i < len {
                if bytes[i] == b'\\' && i + 1 < len {
                    i += 2;
                    continue;
                }
                if bytes[i] == quote {
                    i += 1;
                    break;
                }
                i += 1;
            }
            push_span(&mut spans, TokenKind::String, &line[start..i]);
            continue;
        }

        // 5) Sayısal sabitler ve `960x600`, `64MB` gibi boyut sonekleri.
        if ch.is_ascii_digit() {
            let start = i;
            i += 1;
            while i < len && (bytes[i].is_ascii_alphanumeric() || bytes[i] == b'.' || bytes[i] == b'_') {
                i += 1;
            }
            push_span(&mut spans, TokenKind::Number, &line[start..i]);
            continue;
        }

        // 6) Ok işareti (`->`) ve yapısal operatörler.
        if ch == b'-' && i + 1 < len && bytes[i + 1] == b'>' {
            push_span(&mut spans, TokenKind::Special, "->");
            i += 2;
            continue;
        }

        // 7) Tanımlayıcılar (UTF-8 çok baytlı harfleri bozmamak için karakter sınırı korunur).
        if is_ident_start(ch) {
            let start = i;
            while i < len && is_ident_continue(bytes[i]) {
                i += 1;
            }
            let word = &line[start..i];
            let next_non_space = line[i..].bytes().find(|b| !b.is_ascii_whitespace());

            let kind = if KEYWORDS.contains(&word) {
                TokenKind::Keyword
            } else if UI_NODES.contains(&word) && (lang != BoostLang::Bscx || next_non_space == Some(b':')) {
                TokenKind::UiNode
            } else if lang == BoostLang::Bscx && next_non_space == Some(b':') {
                TokenKind::UiNode
            } else if next_non_space == Some(b'(') || BUILTIN_FUNCTIONS.contains(&word) {
                TokenKind::Function
            } else {
                TokenKind::Plain
            };
            push_span(&mut spans, kind, word);
            continue;
        }

        // 8) Diğer UTF-8 karakterleri güvenli şekilde tek karakter olarak kopyala.
        let ch_utf8 = line[i..].chars().next().unwrap_or(' ');
        let next = i + ch_utf8.len_utf8();
        let kind = match ch_utf8 {
            '{' | '}' | '(' | ')' | '[' | ']' | ':' | '=' | '+' | '*' | '/' | '>' | '<' | '.' => {
                if matches!(ch_utf8, '{' | '}' | '(' | ')' | '[' | ']') {
                    TokenKind::Special
                } else {
                    TokenKind::Plain
                }
            }
            _ => TokenKind::Plain,
        };
        push_span(&mut spans, kind, &line[i..next]);
        i = next;
    }

    spans
}

/// Ardışık aynı türdeki token'ları birleştirerek GPUI çocuk öğe sayısını azaltır.
/// Bu optimizasyon büyük `.bst`/`.bsd` dosyalarında layout maliyetini belirgin düşürür.
fn push_span(spans: &mut Vec<Span>, kind: TokenKind, slice: &str) {
    if slice.is_empty() {
        return;
    }
    if let Some(last) = spans.last_mut() {
        if last.kind == kind {
            last.text.push_str(slice);
            return;
        }
    }
    spans.push(Span {
        kind,
        text: slice.to_string(),
    });
}

#[inline]
fn is_ident_start(byte: u8) -> bool {
    byte.is_ascii_alphabetic() || byte == b'_'
}

#[inline]
fn is_ident_continue(byte: u8) -> bool {
    byte.is_ascii_alphanumeric() || byte == b'_'
}

#[cfg(test)]
mod tests {
    use super::*;

    fn joined_text(spans: &[Span]) -> String {
        spans.iter().map(|s| s.text.as_str()).collect()
    }

    #[test]
    fn bst_tokenize_preserves_full_line_and_classes() {
        let line = "make skor = bc_lerp(0, 100, 0.5) // hesaplama";
        let spans = tokenize_line(line, BoostLang::Bst);
        assert_eq!(joined_text(&spans), line);
        assert!(spans.iter().any(|s| s.kind == TokenKind::Keyword && s.text == "make"));
        assert!(spans.iter().any(|s| s.kind == TokenKind::Function && s.text == "bc_lerp"));
        assert!(spans.iter().any(|s| s.kind == TokenKind::Number && s.text == "0.5"));
        assert!(spans.iter().any(|s| s.kind == TokenKind::Comment && s.text.contains("hesaplama")));
    }

    #[test]
    fn bst_tokenize_handles_package_directives_and_colors() {
        let line = "!ui_kit $pack_win_pe64_pack animate box.fill -> #0078D4 in 180";
        let spans = tokenize_line(line, BoostLang::Bst);
        assert_eq!(joined_text(&spans), line);
        assert!(spans.iter().any(|s| s.kind == TokenKind::Special && s.text == "!ui_kit"));
        assert!(spans.iter().any(|s| s.kind == TokenKind::Special && s.text == "$pack_win_pe64_pack"));
        assert!(spans.iter().any(|s| s.kind == TokenKind::Color && s.text == "#0078D4"));
        assert!(spans.iter().any(|s| s.kind == TokenKind::Number && s.text == "180"));
    }

    #[test]
    fn bsd_tokenize_marks_ui_nodes_and_strings() {
        let line = r#"    button btn_ok { text: "Kaydet" fill: #22C55E }"#;
        let spans = tokenize_line(line, BoostLang::Bsd);
        assert_eq!(joined_text(&spans), line);
        assert!(spans.iter().any(|s| s.kind == TokenKind::UiNode && s.text == "button"));
        assert!(spans.iter().any(|s| s.kind == TokenKind::String && s.text == "\"Kaydet\""));
        assert!(spans.iter().any(|s| s.kind == TokenKind::Color && s.text == "#22C55E"));
    }

    #[test]
    fn bsa_tokenize_marks_buffer_and_shader() {
        let line = "shader YuvarlakKartSDF { size: 960x600 }";
        let spans = tokenize_line(line, BoostLang::Bsa);
        assert_eq!(joined_text(&spans), line);
        assert!(spans.iter().any(|s| s.kind == TokenKind::UiNode && s.text == "shader"));
        assert!(spans.iter().any(|s| s.kind == TokenKind::Number && s.text == "960x600"));
    }

    #[test]
    fn turkish_utf8_comments_and_strings_do_not_panic() {
        let line = r#"show "Şğüöçıİ Türkçe metin" // Çözümleme testi"#;
        let spans = tokenize_line(line, BoostLang::Bst);
        assert_eq!(joined_text(&spans), line);
    }

    #[test]
    fn bscx_tokenize_handles_json_strings_and_booleans() {
        let line = r#"  "enable_gpu": true, "backend_id": 0"#;
        let spans = tokenize_line(line, BoostLang::Bscx);
        assert_eq!(joined_text(&spans), line);
        assert!(spans.iter().any(|s| s.kind == TokenKind::String && s.text == "\"enable_gpu\""));
        assert!(spans.iter().any(|s| s.kind == TokenKind::Keyword && s.text == "true"));
        assert!(spans.iter().any(|s| s.kind == TokenKind::Number && s.text == "0"));
    }
}
