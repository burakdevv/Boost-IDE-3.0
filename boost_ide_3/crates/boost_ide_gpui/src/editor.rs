//! # editor.rs — Boost IDE 3.0 Tam Kod Düzenleme Tamponu, Seçim ve Undo/Redo Motoru
//!
//! @file    editor.rs
//! @module  Core.Editor
//! @purpose Çok satırlı UTF-8 metin düzenleme, imleç (line/col) hareketi, seçim
//!          aralığı (`Ctrl+A`, `Shift+Ok`), kes/kopyala/yapıştır (`Ctrl+X/C/V`)
//!          ve sınırlı geçmişli Geri Al / Yinele (`Ctrl+Z`, `Ctrl+Y`) yığınını
//!          UI katmanından bağımsız, deterministik ve test edilebilir biçimde sağlar.

/// Undo/Redo yığınında saklanan tekil tampon anlık görüntüsü.
#[derive(Debug, Clone, PartialEq, Eq)]
struct EditorSnapshot {
    content: String,
    cursor_line: usize,
    cursor_col: usize,
    selection_anchor: Option<(usize, usize)>,
}

/// Undo geçmişi üst sınırı (uzun oturumlarda bellek artışını sınırlar).
const MAX_UNDO_HISTORY: usize = 150;

/// Tek bir sekmenin düzenlenebilir metin, imleç, seçim ve geçmiş durumu.
#[derive(Debug, Clone)]
pub struct EditorBuffer {
    content: String,
    cursor_line: usize,
    cursor_col: usize,
    selection_anchor: Option<(usize, usize)>,
    undo_stack: Vec<EditorSnapshot>,
    redo_stack: Vec<EditorSnapshot>,
    dirty: bool,
}

impl EditorBuffer {
    /// Mevcut dosya içeriğinden temiz bir editör tamponu oluşturur.
    pub fn new(content: String) -> Self {
        Self {
            content: normalize_newlines(&content),
            cursor_line: 0,
            cursor_col: 0,
            selection_anchor: None,
            undo_stack: Vec::new(),
            redo_stack: Vec::new(),
            dirty: false,
        }
    }

    pub fn content(&self) -> &str {
        &self.content
    }

    pub fn is_dirty(&self) -> bool {
        self.dirty
    }

    pub fn mark_clean(&mut self) {
        self.dirty = false;
    }

    pub fn cursor(&self) -> (usize, usize) {
        (self.cursor_line, self.cursor_col)
    }

    #[allow(dead_code)]
    pub fn active_line(&self) -> usize {
        self.cursor_line
    }

    pub fn set_active_line(&mut self, line: usize) {
        let count = self.line_count();
        self.cursor_line = line.min(count.saturating_sub(1));
        self.cursor_col = self.line_char_len(self.cursor_line);
        self.selection_anchor = None;
    }

    pub fn line_count(&self) -> usize {
        self.content.split('\n').count().max(1)
    }

    pub fn lines(&self) -> Vec<&str> {
        self.content.split('\n').collect()
    }

    pub fn line_char_len(&self, line: usize) -> usize {
        self.content
            .split('\n')
            .nth(line)
            .map(|l| l.chars().count())
            .unwrap_or(0)
    }

    /// Satır/sütun (karakter indeksi) konumunu güvenli UTF-8 bayt ofsetine çevirir.
    fn pos_to_byte(&self, line: usize, col: usize) -> usize {
        let mut current_line = 0usize;
        let mut byte_idx = 0usize;
        for segment in self.content.split('\n') {
            if current_line == line {
                let col_bytes = segment
                    .char_indices()
                    .nth(col)
                    .map(|(i, _)| i)
                    .unwrap_or(segment.len());
                return byte_idx + col_bytes;
            }
            byte_idx += segment.len() + 1; // '\n'
            current_line += 1;
        }
        self.content.len()
    }

    /// Bayt ofsetini (line, col) karakter koordinatına çevirir.
    fn byte_to_pos(&self, byte_idx: usize) -> (usize, usize) {
        let clamped = byte_idx.min(self.content.len());
        let prefix = &self.content[..clamped];
        let line = prefix.bytes().filter(|&b| b == b'\n').count();
        let line_start = prefix.rfind('\n').map(|i| i + 1).unwrap_or(0);
        let col = prefix[line_start..].chars().count();
        (line, col)
    }

    /// Aktif seçimin sıralı `(start, end)` bayt aralığını döndürür.
    pub fn selection_byte_range(&self) -> Option<(usize, usize)> {
        let anchor = self.selection_anchor?;
        let a = self.pos_to_byte(anchor.0, anchor.1);
        let b = self.pos_to_byte(self.cursor_line, self.cursor_col);
        if a == b {
            None
        } else if a < b {
            Some((a, b))
        } else {
            Some((b, a))
        }
    }

    /// Belirli bir satırın seçili karakter sütun aralığını (`[start_col, end_col)`) döndürür.
    pub fn line_selection_cols(&self, line_idx: usize) -> Option<(usize, usize)> {
        let (sel_start, sel_end) = self.selection_byte_range()?;
        let line_start = self.pos_to_byte(line_idx, 0);
        let line_len_chars = self.line_char_len(line_idx);
        let line_end = self.pos_to_byte(line_idx, line_len_chars);

        // Boş satır seçimin içindeyse satır başı vurgusunu göstermek için Some((0, 0)) döndür.
        if line_len_chars == 0 {
            if sel_start <= line_start && sel_end > line_start {
                return Some((0, 0));
            }
            return None;
        }
        // Yarı-açık aralık [sel_start, sel_end): satır sonundan başlayan seçim önceki satırı boyamaz.
        if sel_end <= line_start || sel_start >= line_end {
            return None;
        }
        let s_byte = sel_start.max(line_start);
        let e_byte = sel_end.min(line_end);
        let s_col = self.content[line_start..s_byte].chars().count();
        let e_col = self.content[line_start..e_byte].chars().count();
        if s_col == e_col {
            None
        } else {
            Some((s_col, e_col))
        }
    }

    pub fn has_selection(&self) -> bool {
        self.selection_byte_range().is_some()
    }

    fn push_undo(&mut self) {
        let snap = EditorSnapshot {
            content: self.content.clone(),
            cursor_line: self.cursor_line,
            cursor_col: self.cursor_col,
            selection_anchor: self.selection_anchor,
        };
        if self.undo_stack.len() >= MAX_UNDO_HISTORY {
            self.undo_stack.remove(0);
        }
        self.undo_stack.push(snap);
        self.redo_stack.clear();
    }

    /// `Ctrl+A`: tüm metni seçer.
    pub fn select_all(&mut self) {
        let last_line = self.line_count().saturating_sub(1);
        let last_col = self.line_char_len(last_line);
        self.selection_anchor = Some((0, 0));
        self.cursor_line = last_line;
        self.cursor_col = last_col;
    }

    /// `Ctrl+C`: seçili metni, seçim yoksa imlecin bulunduğu satırı döndürür.
    pub fn selected_or_current_line_text(&self) -> String {
        if let Some((start, end)) = self.selection_byte_range() {
            return self.content[start..end].to_string();
        }
        self.content
            .split('\n')
            .nth(self.cursor_line)
            .unwrap_or("")
            .to_string()
    }

    /// `Ctrl+X`: seçili metni silip döndürür; seçim yoksa boş döner.
    pub fn cut_selection(&mut self) -> Option<String> {
        let (start, end) = self.selection_byte_range()?;
        let text = self.content[start..end].to_string();
        self.push_undo();
        self.content.replace_range(start..end, "");
        let (line, col) = self.byte_to_pos(start);
        self.cursor_line = line;
        self.cursor_col = col;
        self.selection_anchor = None;
        self.dirty = true;
        Some(text)
    }

    /// İmlece veya seçimin yerine metin ekler (`Ctrl+V` ve normal yazım için).
    pub fn insert_text(&mut self, raw: &str) {
        if raw.is_empty() {
            return;
        }
        let text = normalize_newlines(raw);
        self.push_undo();
        let insert_at = if let Some((start, end)) = self.selection_byte_range() {
            self.content.replace_range(start..end, &text);
            start + text.len()
        } else {
            let at = self.pos_to_byte(self.cursor_line, self.cursor_col);
            self.content.insert_str(at, &text);
            at + text.len()
        };
        let (line, col) = self.byte_to_pos(insert_at);
        self.cursor_line = line;
        self.cursor_col = col;
        self.selection_anchor = None;
        self.dirty = true;
    }

    /// `Enter`: aktif satırın girintisini koruyarak yeni satır açar.
    pub fn insert_newline_with_indent(&mut self) {
        let indent = self
            .content
            .split('\n')
            .nth(self.cursor_line)
            .map(|l| {
                l.chars()
                    .take_while(|c| *c == ' ' || *c == '\t')
                    .collect::<String>()
            })
            .unwrap_or_default();
        self.insert_text(&format!("\n{}", indent));
    }

    /// `Backspace`: seçimi veya imlecin solundaki karakteri siler.
    pub fn backspace(&mut self) {
        if let Some((start, end)) = self.selection_byte_range() {
            self.push_undo();
            self.content.replace_range(start..end, "");
            let (line, col) = self.byte_to_pos(start);
            self.cursor_line = line;
            self.cursor_col = col;
            self.selection_anchor = None;
            self.dirty = true;
            return;
        }
        let cur = self.pos_to_byte(self.cursor_line, self.cursor_col);
        if cur == 0 {
            return;
        }
        let prev = self.content[..cur]
            .char_indices()
            .next_back()
            .map(|(i, _)| i)
            .unwrap_or(0);
        self.push_undo();
        self.content.replace_range(prev..cur, "");
        let (line, col) = self.byte_to_pos(prev);
        self.cursor_line = line;
        self.cursor_col = col;
        self.dirty = true;
    }

    /// `Delete`: seçimi veya imlecin sağındaki karakteri siler.
    pub fn delete_forward(&mut self) {
        if let Some((start, end)) = self.selection_byte_range() {
            self.push_undo();
            self.content.replace_range(start..end, "");
            let (line, col) = self.byte_to_pos(start);
            self.cursor_line = line;
            self.cursor_col = col;
            self.selection_anchor = None;
            self.dirty = true;
            return;
        }
        let cur = self.pos_to_byte(self.cursor_line, self.cursor_col);
        if cur >= self.content.len() {
            return;
        }
        let next = cur
            + self.content[cur..]
                .chars()
                .next()
                .map(|c| c.len_utf8())
                .unwrap_or(0);
        self.push_undo();
        self.content.replace_range(cur..next, "");
        self.dirty = true;
    }

    /// `Ctrl+Z`: son düzenleme işlemini geri alır.
    pub fn undo(&mut self) -> bool {
        let Some(prev) = self.undo_stack.pop() else {
            return false;
        };
        let current = EditorSnapshot {
            content: std::mem::replace(&mut self.content, prev.content),
            cursor_line: self.cursor_line,
            cursor_col: self.cursor_col,
            selection_anchor: self.selection_anchor,
        };
        self.redo_stack.push(current);
        self.cursor_line = prev.cursor_line;
        self.cursor_col = prev.cursor_col;
        self.selection_anchor = prev.selection_anchor;
        self.dirty = true;
        true
    }

    /// `Ctrl+Y` / `Ctrl+Shift+Z`: geri alınan işlemi yeniden uygular.
    pub fn redo(&mut self) -> bool {
        let Some(next) = self.redo_stack.pop() else {
            return false;
        };
        let current = EditorSnapshot {
            content: std::mem::replace(&mut self.content, next.content),
            cursor_line: self.cursor_line,
            cursor_col: self.cursor_col,
            selection_anchor: self.selection_anchor,
        };
        self.undo_stack.push(current);
        self.cursor_line = next.cursor_line;
        self.cursor_col = next.cursor_col;
        self.selection_anchor = next.selection_anchor;
        self.dirty = true;
        true
    }

    pub fn move_left(&mut self, extend_selection: bool) {
        self.prepare_selection(extend_selection);
        if self.cursor_col > 0 {
            self.cursor_col -= 1;
        } else if self.cursor_line > 0 {
            self.cursor_line -= 1;
            self.cursor_col = self.line_char_len(self.cursor_line);
        }
        self.finalize_selection(extend_selection);
    }

    pub fn move_right(&mut self, extend_selection: bool) {
        self.prepare_selection(extend_selection);
        let len = self.line_char_len(self.cursor_line);
        if self.cursor_col < len {
            self.cursor_col += 1;
        } else if self.cursor_line + 1 < self.line_count() {
            self.cursor_line += 1;
            self.cursor_col = 0;
        }
        self.finalize_selection(extend_selection);
    }

    pub fn move_up(&mut self, extend_selection: bool) {
        self.prepare_selection(extend_selection);
        if self.cursor_line > 0 {
            self.cursor_line -= 1;
            self.cursor_col = self.cursor_col.min(self.line_char_len(self.cursor_line));
        } else {
            self.cursor_col = 0;
        }
        self.finalize_selection(extend_selection);
    }

    pub fn move_down(&mut self, extend_selection: bool) {
        self.prepare_selection(extend_selection);
        let last = self.line_count().saturating_sub(1);
        if self.cursor_line < last {
            self.cursor_line += 1;
            self.cursor_col = self.cursor_col.min(self.line_char_len(self.cursor_line));
        } else {
            self.cursor_col = self.line_char_len(last);
        }
        self.finalize_selection(extend_selection);
    }

    pub fn move_home(&mut self, extend_selection: bool) {
        self.prepare_selection(extend_selection);
        self.cursor_col = 0;
        self.finalize_selection(extend_selection);
    }

    pub fn move_end(&mut self, extend_selection: bool) {
        self.prepare_selection(extend_selection);
        self.cursor_col = self.line_char_len(self.cursor_line);
        self.finalize_selection(extend_selection);
    }

    fn prepare_selection(&mut self, extend: bool) {
        if extend && self.selection_anchor.is_none() {
            self.selection_anchor = Some((self.cursor_line, self.cursor_col));
        }
    }

    fn finalize_selection(&mut self, extend: bool) {
        if !extend {
            self.selection_anchor = None;
        }
    }

    pub fn append_line(&mut self, line: &str) {
        self.push_undo();
        if !self.content.is_empty() && !self.content.ends_with('\n') {
            self.content.push('\n');
        }
        self.content.push_str(&normalize_newlines(line));
        self.content.push('\n');
        let last = self.line_count().saturating_sub(1);
        self.cursor_line = last;
        self.cursor_col = self.line_char_len(last);
        self.selection_anchor = None;
        self.dirty = true;
    }
}

fn normalize_newlines(s: &str) -> String {
    s.replace("\r\n", "\n").replace('\r', "\n")
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn select_all_copy_paste_and_undo_redo_work() {
        let mut buf = EditorBuffer::new("make a = 1\nshow a".to_string());
        buf.select_all();
        assert_eq!(buf.selected_or_current_line_text(), "make a = 1\nshow a");

        // Yapıştırma seçili metnin yerini almalı.
        buf.insert_text("make çğıöşü = 42");
        assert_eq!(buf.content(), "make çğıöşü = 42");
        assert!(buf.is_dirty());

        // Geri al (Ctrl+Z) ve Yinele (Ctrl+Y).
        assert!(buf.undo());
        assert_eq!(buf.content(), "make a = 1\nshow a");
        assert!(buf.redo());
        assert_eq!(buf.content(), "make çğıöşü = 42");
    }

    #[test]
    fn turkish_utf8_backspace_delete_and_cut_never_panic() {
        let mut buf = EditorBuffer::new("şeker\nçay".to_string());
        buf.move_end(false);
        buf.backspace();
        assert_eq!(buf.content(), "şeke\nçay");
        buf.move_home(false);
        buf.delete_forward();
        assert_eq!(buf.content(), "eke\nçay");

        buf.select_all();
        let cut = buf.cut_selection().expect("Seçim kesilmeli");
        assert_eq!(cut, "eke\nçay");
        assert_eq!(buf.content(), "");
        buf.backspace();
        buf.delete_forward();
        assert!(buf.undo());
        assert_eq!(buf.content(), "eke\nçay");
    }

    #[test]
    fn newline_preserves_leading_indentation() {
        let mut buf = EditorBuffer::new("task test()\n    show \"hi\"".to_string());
        buf.set_active_line(1);
        buf.insert_newline_with_indent();
        buf.insert_text("give 1");
        assert_eq!(buf.content(), "task test()\n    show \"hi\"\n    give 1");
    }

    #[test]
    fn empty_buffer_edge_cases() {
        let mut buf = EditorBuffer::new(String::new());
        assert_eq!(buf.line_count(), 1);
        assert!(!buf.undo());
        assert!(!buf.redo());
        assert_eq!(buf.selected_or_current_line_text(), "");
        buf.select_all();
        assert!(!buf.has_selection());
        buf.insert_text("show \"ok\"");
        assert_eq!(buf.content(), "show \"ok\"");
    }

    #[test]
    fn line_selection_cols_is_half_open_and_accurate() {
        let mut buf = EditorBuffer::new("abc\n\nşeker".to_string());
        // Satır 0 sonundan (col 3) satır 2 col 2'ye kadar seç.
        buf.set_active_line(0);
        buf.move_end(false);
        buf.move_down(true);
        buf.move_down(true);
        buf.move_right(true);
        buf.move_right(true);
        // Satır 0 sonunda başlayan seçim satır 0'ı seçili göstermemeli.
        assert_eq!(buf.line_selection_cols(0), None);
        // Satır 1 (boş) seçimin içinde olduğu için vurgulanmalı.
        assert_eq!(buf.line_selection_cols(1), Some((0, 0)));
        // Satır 2 yalnızca ilk 2 karakter ("şe") seçili olmalı.
        assert_eq!(buf.line_selection_cols(2), Some((0, 2)));
        assert_eq!(buf.selected_or_current_line_text(), "\n\nşe");
    }
}
