/**
 * @file    code_editor.cpp
 * @module  BoostIDE.UI.CodeEditor
 * @purpose Custom VS Code Dark Modern kod editoru: vurgulama, minimap, duzenleme, undo/redo ve context menu.
 */
#include "code_editor.h"
#include "theme.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <sstream>

namespace boost_ide::editor {

namespace {

ImU32 TokenColor(bcs::TokenKind kind) noexcept {
    // VS Code Dark Modern renk uyumlu sozdizimi vurgusu (abartisiz, yuksek kontrast).
    switch (kind) {
        case bcs::TokenKind::Keyword:      return IM_COL32(0x56, 0x9C, 0xD6, 0xFF); // Mavi
        case bcs::TokenKind::Type:         return IM_COL32(0x4E, 0xC9, 0xB0, 0xFF); // Yumusak Teal
        case bcs::TokenKind::Function:     return IM_COL32(0xDC, 0xDC, 0xAA, 0xFF); // Acik Sari
        case bcs::TokenKind::String:       return IM_COL32(0xCE, 0x91, 0x78, 0xFF); // Terracotta
        case bcs::TokenKind::Number:       return IM_COL32(0xB5, 0xCE, 0xA8, 0xFF); // Soluk Yesil
        case bcs::TokenKind::Comment:      return IM_COL32(0x6A, 0x99, 0x55, 0xFF); // Yorum Yesili
        case bcs::TokenKind::Preprocessor: return IM_COL32(0xC5, 0x86, 0xC0, 0xFF); // Mor
        case bcs::TokenKind::Operator:     return IM_COL32(0xD4, 0xD4, 0xD4, 0xFF);
        case bcs::TokenKind::Punctuation:  return IM_COL32(0xA0, 0xA0, 0xA8, 0xFF);
        default:                           return IM_COL32(0xD4, 0xD4, 0xD4, 0xFF);
    }
}

bool IsWordChar(char c) noexcept {
    const unsigned char u = static_cast<unsigned char>(c);
    return std::isalnum(u) != 0 || c == '_';
}

float MeasurePrefixWidth(const std::string& line, int col, ImFont* font, float fontSize) {
    if (col <= 0 || line.empty()) return 0.0f;
    const int clamped = std::min(col, static_cast<int>(line.size()));
    return font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, line.c_str(), line.c_str() + clamped).x;
}

int ColumnFromX(const std::string& line, float relX, ImFont* font, float fontSize) {
    if (relX <= 0.0f || line.empty()) return 0;
    const int len = static_cast<int>(line.size());
    float prev = 0.0f;
    for (int i = 1; i <= len; ++i) {
        const float w = font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, line.c_str(), line.c_str() + i).x;
        if (relX < (prev + w) * 0.5f) {
            return i - 1;
        }
        prev = w;
    }
    return len;
}

} // namespace

CodeEditor::CodeEditor() {
    m_lines.emplace_back("");
    m_tokenScratch.reserve(128);
}

void CodeEditor::SetText(const std::string& text, const std::string& filePath) {
    m_lines.clear();
    std::string normalized;
    normalized.reserve(text.size());
    for (char c : text) {
        if (c != '\r') normalized.push_back(c);
    }

    size_t start = 0;
    while (true) {
        const size_t nl = normalized.find('\n', start);
        if (nl == std::string::npos) {
            m_lines.push_back(normalized.substr(start));
            break;
        }
        m_lines.push_back(normalized.substr(start, nl - start));
        start = nl + 1;
    }
    if (m_lines.empty()) m_lines.emplace_back("");

    if (!filePath.empty()) {
        m_filePath = filePath;
        m_extension = std::filesystem::path(filePath).extension().string();
        if (m_extension.empty()) m_extension = ".bst";
    }

    m_cursorLine = 0;
    m_cursorCol = 0;
    m_selStart = m_selEnd = {};
    m_undoStack.clear();
    m_redoStack.clear();
    m_dirty = false;
}

std::string CodeEditor::GetText() const {
    std::string out;
    for (size_t i = 0; i < m_lines.size(); ++i) {
        out += m_lines[i];
        if (i + 1 < m_lines.size()) out.push_back('\n');
    }
    return out;
}

void CodeEditor::PushUndo() {
    if (m_undoStack.size() >= 100) {
        m_undoStack.erase(m_undoStack.begin());
    }
    m_undoStack.push_back({ m_lines, m_cursorLine, m_cursorCol });
    m_redoStack.clear();
}

void CodeEditor::EnsureCursorValid() noexcept {
    if (m_lines.empty()) m_lines.emplace_back("");
    m_cursorLine = std::clamp(m_cursorLine, 0, static_cast<int>(m_lines.size()) - 1);
    m_cursorCol  = std::clamp(m_cursorCol, 0, static_cast<int>(m_lines[m_cursorLine].size()));
}

void CodeEditor::GetOrderedSelection(Pos& outMin, Pos& outMax) const noexcept {
    if (m_selStart < m_selEnd) {
        outMin = m_selStart;
        outMax = m_selEnd;
    } else {
        outMin = m_selEnd;
        outMax = m_selStart;
    }
}

void CodeEditor::DeleteSelectionInternal() {
    if (!HasSelection()) return;
    Pos pMin, pMax;
    GetOrderedSelection(pMin, pMax);
    pMin.line = std::clamp(pMin.line, 0, static_cast<int>(m_lines.size()) - 1);
    pMax.line = std::clamp(pMax.line, 0, static_cast<int>(m_lines.size()) - 1);
    pMin.col  = std::clamp(pMin.col, 0, static_cast<int>(m_lines[pMin.line].size()));
    pMax.col  = std::clamp(pMax.col, 0, static_cast<int>(m_lines[pMax.line].size()));

    if (pMin.line == pMax.line) {
        m_lines[pMin.line].erase(pMin.col, pMax.col - pMin.col);
    } else {
        const std::string tail = m_lines[pMax.line].substr(pMax.col);
        m_lines[pMin.line].resize(pMin.col);
        m_lines[pMin.line] += tail;
        m_lines.erase(m_lines.begin() + pMin.line + 1, m_lines.begin() + pMax.line + 1);
    }

    m_cursorLine = pMin.line;
    m_cursorCol  = pMin.col;
    m_selStart = m_selEnd = { m_cursorLine, m_cursorCol };
    m_dirty = true;
}

void CodeEditor::InsertTextInternal(const std::string& text) {
    if (text.empty()) return;
    DeleteSelectionInternal();
    EnsureCursorValid();

    std::string clean;
    clean.reserve(text.size());
    for (char c : text) {
        if (c != '\r') clean.push_back(c);
    }

    std::string& cur = m_lines[m_cursorLine];
    const std::string tail = cur.substr(m_cursorCol);
    cur.resize(m_cursorCol);

    size_t start = 0;
    while (true) {
        const size_t nl = clean.find('\n', start);
        if (nl == std::string::npos) {
            const std::string piece = clean.substr(start);
            m_lines[m_cursorLine] += piece;
            m_cursorCol = static_cast<int>(m_lines[m_cursorLine].size());
            m_lines[m_cursorLine] += tail;
            break;
        }
        m_lines[m_cursorLine] += clean.substr(start, nl - start);
        ++m_cursorLine;
        m_lines.insert(m_lines.begin() + m_cursorLine, "");
        start = nl + 1;
    }

    m_selStart = m_selEnd = { m_cursorLine, m_cursorCol };
    m_dirty = true;
    m_scrollToCursor = true;
}

void CodeEditor::SelectAll() {
    m_selStart = { 0, 0 };
    const int lastLine = static_cast<int>(m_lines.size()) - 1;
    m_selEnd = { lastLine, static_cast<int>(m_lines[lastLine].size()) };
    m_cursorLine = m_selEnd.line;
    m_cursorCol  = m_selEnd.col;
}

void CodeEditor::CopySelection() {
    if (!HasSelection()) {
        // VS Code davranisi: secim yoksa mevcut satiri kopyala.
        EnsureCursorValid();
        ImGui::SetClipboardText((m_lines[m_cursorLine] + "\n").c_str());
        return;
    }
    Pos pMin, pMax;
    GetOrderedSelection(pMin, pMax);
    std::string out;
    if (pMin.line == pMax.line) {
        out = m_lines[pMin.line].substr(pMin.col, pMax.col - pMin.col);
    } else {
        out += m_lines[pMin.line].substr(pMin.col) + "\n";
        for (int i = pMin.line + 1; i < pMax.line; ++i) {
            out += m_lines[i] + "\n";
        }
        out += m_lines[pMax.line].substr(0, pMax.col);
    }
    ImGui::SetClipboardText(out.c_str());
}

void CodeEditor::CutSelection() {
    CopySelection();
    PushUndo();
    if (HasSelection()) {
        DeleteSelectionInternal();
    } else if (m_lines.size() > 1) {
        m_lines.erase(m_lines.begin() + m_cursorLine);
        EnsureCursorValid();
        m_selStart = m_selEnd = { m_cursorLine, m_cursorCol };
        m_dirty = true;
    } else {
        m_lines[0].clear();
        m_cursorCol = 0;
        m_dirty = true;
    }
}

void CodeEditor::PasteClipboard() {
    const char* clip = ImGui::GetClipboardText();
    if (clip == nullptr || clip[0] == '\0') return;
    PushUndo();
    InsertTextInternal(clip);
}

void CodeEditor::Undo() {
    if (m_undoStack.empty()) return;
    m_redoStack.push_back({ m_lines, m_cursorLine, m_cursorCol });
    UndoEntry e = std::move(m_undoStack.back());
    m_undoStack.pop_back();
    m_lines = std::move(e.lines);
    m_cursorLine = e.cursorLine;
    m_cursorCol  = e.cursorCol;
    m_selStart = m_selEnd = { m_cursorLine, m_cursorCol };
    EnsureCursorValid();
    m_scrollToCursor = true;
    m_dirty = true;
}

void CodeEditor::Redo() {
    if (m_redoStack.empty()) return;
    m_undoStack.push_back({ m_lines, m_cursorLine, m_cursorCol });
    UndoEntry e = std::move(m_redoStack.back());
    m_redoStack.pop_back();
    m_lines = std::move(e.lines);
    m_cursorLine = e.cursorLine;
    m_cursorCol  = e.cursorCol;
    m_selStart = m_selEnd = { m_cursorLine, m_cursorCol };
    EnsureCursorValid();
    m_scrollToCursor = true;
    m_dirty = true;
}

void CodeEditor::GoToLine(int lineZeroBased) {
    m_cursorLine = std::clamp(lineZeroBased, 0, static_cast<int>(m_lines.size()) - 1);
    m_cursorCol = 0;
    m_selStart = m_selEnd = { m_cursorLine, m_cursorCol };
    m_scrollToCursor = true;
}

std::string CodeEditor::GetWordUnderCursor() const {
    if (m_lines.empty()) return {};
    const std::string& line = m_lines[std::clamp(m_cursorLine, 0, static_cast<int>(m_lines.size()) - 1)];
    if (line.empty()) return {};
    int idx = std::clamp(m_cursorCol, 0, static_cast<int>(line.size()) - 1);
    if (!IsWordChar(line[idx]) && idx > 0 && IsWordChar(line[idx - 1])) {
        --idx;
    }
    if (!IsWordChar(line[idx])) return {};
    int l = idx;
    int r = idx;
    while (l > 0 && IsWordChar(line[l - 1])) --l;
    while (r + 1 < static_cast<int>(line.size()) && IsWordChar(line[r + 1])) ++r;
    return line.substr(l, r - l + 1);
}

int CodeEditor::ReplaceWordAll(const std::string& from, const std::string& to) {
    if (from.empty() || from == to) return 0;
    PushUndo();
    int replacements = 0;
    for (std::string& line : m_lines) {
        size_t pos = 0;
        while ((pos = line.find(from, pos)) != std::string::npos) {
            const bool leftOk  = (pos == 0) || !IsWordChar(line[pos - 1]);
            const bool rightOk = (pos + from.size() >= line.size()) || !IsWordChar(line[pos + from.size()]);
            if (leftOk && rightOk) {
                line.replace(pos, from.size(), to);
                pos += to.size();
                ++replacements;
            } else {
                pos += from.size();
            }
        }
    }
    if (replacements > 0) m_dirty = true;
    return replacements;
}

void CodeEditor::HandleKeyboard(bool focused, EditorAction& outAction) {
    if (!focused) return;
    ImGuiIO& io = ImGui::GetIO();
    const bool ctrl  = io.KeyCtrl;
    const bool shift = io.KeyShift;

    // Kisayol aksiyonlari.
    if (ctrl && shift && ImGui::IsKeyPressed(ImGuiKey_P)) { outAction = EditorAction::CommandPalette; return; }
    if (ctrl && ImGui::IsKeyPressed(ImGuiKey_S)) { outAction = EditorAction::SaveFile; return; }
    if (ctrl && (ImGui::IsKeyPressed(ImGuiKey_5) || ImGui::IsKeyPressed(ImGuiKey_Keypad5))) {
        outAction = EditorAction::BuildAndRun;
        return;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_F12)) { outAction = EditorAction::GoToDefinition; return; }
    if (ImGui::IsKeyPressed(ImGuiKey_F2)) {
        m_renameTarget = GetWordUnderCursor();
        if (!m_renameTarget.empty()) {
            std::snprintf(m_renameBuf, sizeof(m_renameBuf), "%s", m_renameTarget.c_str());
            m_showRenamePopup = true;
        }
        return;
    }

    if (ctrl) {
        if (ImGui::IsKeyPressed(ImGuiKey_A)) { SelectAll(); return; }
        if (ImGui::IsKeyPressed(ImGuiKey_C)) { CopySelection(); return; }
        if (ImGui::IsKeyPressed(ImGuiKey_X)) { CutSelection(); return; }
        if (ImGui::IsKeyPressed(ImGuiKey_V)) { PasteClipboard(); return; }
        if (ImGui::IsKeyPressed(ImGuiKey_Z)) { Undo(); return; }
        if (ImGui::IsKeyPressed(ImGuiKey_Y)) { Redo(); return; }
    }

    auto moveCursor = [&](int newLine, int newCol) {
        m_cursorLine = std::clamp(newLine, 0, static_cast<int>(m_lines.size()) - 1);
        m_cursorCol  = std::clamp(newCol, 0, static_cast<int>(m_lines[m_cursorLine].size()));
        if (!shift) {
            m_selStart = { m_cursorLine, m_cursorCol };
        }
        m_selEnd = { m_cursorLine, m_cursorCol };
        m_scrollToCursor = true;
    };

    if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) {
        if (m_cursorCol > 0) moveCursor(m_cursorLine, m_cursorCol - 1);
        else if (m_cursorLine > 0) moveCursor(m_cursorLine - 1, static_cast<int>(m_lines[m_cursorLine - 1].size()));
    }
    if (ImGui::IsKeyPressed(ImGuiKey_RightArrow)) {
        if (m_cursorCol < static_cast<int>(m_lines[m_cursorLine].size())) moveCursor(m_cursorLine, m_cursorCol + 1);
        else if (m_cursorLine + 1 < static_cast<int>(m_lines.size())) moveCursor(m_cursorLine + 1, 0);
    }
    if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) {
        moveCursor(m_cursorLine - 1, m_cursorCol);
    }
    if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) {
        moveCursor(m_cursorLine + 1, m_cursorCol);
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Home)) {
        moveCursor(m_cursorLine, 0);
    }
    if (ImGui::IsKeyPressed(ImGuiKey_End)) {
        moveCursor(m_cursorLine, static_cast<int>(m_lines[m_cursorLine].size()));
    }
    if (ImGui::IsKeyPressed(ImGuiKey_PageUp)) {
        moveCursor(m_cursorLine - 20, m_cursorCol);
    }
    if (ImGui::IsKeyPressed(ImGuiKey_PageDown)) {
        moveCursor(m_cursorLine + 20, m_cursorCol);
    }

    if (ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter)) {
        PushUndo();
        // Otomatik girinti (mevcut satirin bosluklarini koru).
        std::string indent;
        for (char c : m_lines[m_cursorLine]) {
            if (c == ' ' || c == '\t') indent.push_back(c);
            else break;
        }
        InsertTextInternal("\n" + indent);
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Tab)) {
        PushUndo();
        InsertTextInternal("    ");
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Backspace)) {
        PushUndo();
        if (HasSelection()) {
            DeleteSelectionInternal();
        } else if (m_cursorCol > 0) {
            m_lines[m_cursorLine].erase(m_cursorCol - 1, 1);
            --m_cursorCol;
            m_selStart = m_selEnd = { m_cursorLine, m_cursorCol };
            m_dirty = true;
        } else if (m_cursorLine > 0) {
            const int prevLen = static_cast<int>(m_lines[m_cursorLine - 1].size());
            m_lines[m_cursorLine - 1] += m_lines[m_cursorLine];
            m_lines.erase(m_lines.begin() + m_cursorLine);
            --m_cursorLine;
            m_cursorCol = prevLen;
            m_selStart = m_selEnd = { m_cursorLine, m_cursorCol };
            m_dirty = true;
        }
        m_scrollToCursor = true;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Delete)) {
        PushUndo();
        if (HasSelection()) {
            DeleteSelectionInternal();
        } else if (m_cursorCol < static_cast<int>(m_lines[m_cursorLine].size())) {
            m_lines[m_cursorLine].erase(m_cursorCol, 1);
            m_dirty = true;
        } else if (m_cursorLine + 1 < static_cast<int>(m_lines.size())) {
            m_lines[m_cursorLine] += m_lines[m_cursorLine + 1];
            m_lines.erase(m_lines.begin() + m_cursorLine + 1);
            m_dirty = true;
        }
    }

    // UTF-8 karakter girisi (Turkce harfler dahil).
    if (!ctrl && !io.KeyAlt && io.InputQueueCharacters.Size > 0) {
        std::string utf8;
        for (int i = 0; i < io.InputQueueCharacters.Size; ++i) {
            const ImWchar ch = io.InputQueueCharacters[i];
            if (ch < 32) continue;
            if (ch < 0x80) {
                utf8.push_back(static_cast<char>(ch));
            } else if (ch < 0x800) {
                utf8.push_back(static_cast<char>(0xC0 | (ch >> 6)));
                utf8.push_back(static_cast<char>(0x80 | (ch & 0x3F)));
            } else {
                utf8.push_back(static_cast<char>(0xE0 | (ch >> 12)));
                utf8.push_back(static_cast<char>(0x80 | ((ch >> 6) & 0x3F)));
                utf8.push_back(static_cast<char>(0x80 | (ch & 0x3F)));
            }
        }
        if (!utf8.empty()) {
            PushUndo();
            InsertTextInternal(utf8);
        }
    }
}

void CodeEditor::RenderMinimap(const ImVec2& pos, const ImVec2& size, float scrollY,
                               float maxScrollY, float lineHeight, const bcs::BcsBridge& bcs) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(pos, ImVec2(pos.x + size.x, pos.y + size.y), IM_COL32(0x1B, 0x1B, 0x1C, 0xFF));
    dl->AddLine(pos, ImVec2(pos.x, pos.y + size.y), theme::Palette::ColBorderU32, 1.0f);

    const float totalLines = static_cast<float>(std::max<size_t>(m_lines.size(), 1));
    const float miniLineH = 3.0f;
    const float maxVisibleMini = size.y / miniLineH;
    const float contentRatio = (totalLines > maxVisibleMini) ? (maxVisibleMini / totalLines) : 1.0f;

    // Gorunen kod bolgesi cercevesi (slider).
    const float viewRatio = (maxScrollY > 0.0f)
                                ? std::clamp(size.y / (maxScrollY + size.y), 0.06f, 1.0f)
                                : 1.0f;
    const float thumbH = std::max(24.0f, size.y * viewRatio);
    const float scrollNorm = (maxScrollY > 0.0f) ? std::clamp(scrollY / maxScrollY, 0.0f, 1.0f) : 0.0f;
    const float thumbY = pos.y + scrollNorm * (size.y - thumbH);
    dl->AddRectFilled(ImVec2(pos.x, thumbY), ImVec2(pos.x + size.x, thumbY + thumbH),
                      IM_COL32(0xFF, 0xFF, 0xFF, 0x18));

    // Satir tokenlarini minyatur yatay cizgiler halinde ciz.
    const size_t maxDraw = std::min(m_lines.size(), static_cast<size_t>(size.y / miniLineH) + 1);
    const float xBase = pos.x + 8.0f;
    const float maxBarW = size.x - 16.0f;
    for (size_t i = 0; i < maxDraw; ++i) {
        const size_t lineIdx = (contentRatio < 1.0f)
                                   ? static_cast<size_t>(static_cast<float>(i) / contentRatio)
                                   : i;
        if (lineIdx >= m_lines.size()) break;
        const std::string& line = m_lines[lineIdx];
        if (line.empty()) continue;

        bcs.TokenizeLine(line, m_extension, m_tokenScratch);
        const float y = pos.y + 4.0f + static_cast<float>(i) * miniLineH;
        for (const auto& tok : m_tokenScratch) {
            if (tok.length == 0) continue;
            const float x0 = xBase + std::min(maxBarW, static_cast<float>(tok.start) * 1.15f);
            const float x1 = xBase + std::min(maxBarW, static_cast<float>(tok.start + tok.length) * 1.15f);
            if (x1 <= x0) continue;
            ImU32 col = TokenColor(tok.kind);
            // Minimap uzerinde daha sakin gorunum icin %55 alfa.
            col = (col & 0x00FFFFFFu) | 0x8Cu << 24;
            dl->AddRectFilled(ImVec2(x0, y), ImVec2(x1, y + 1.8f), col);
        }
    }

    // Minimap tiklanir/suruklenirse editoru o satira kaydir.
    ImGui::SetCursorScreenPos(pos);
    ImGui::InvisibleButton("##MinimapDrag", size);
    if (ImGui::IsItemActive() && maxScrollY > 0.0f) {
        const float localY = ImGui::GetMousePos().y - pos.y;
        const float frac = std::clamp(localY / size.y, 0.0f, 1.0f);
        ImGui::SetScrollY(frac * maxScrollY);
    }
    (void)lineHeight;
}

void CodeEditor::RenderContextMenu(EditorAction& outAction) {
    ImGui::PushStyleColor(ImGuiCol_PopupBg, theme::Palette::BgElevated);
    ImGui::PushStyleColor(ImGuiCol_Border, theme::Palette::BorderStrong);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(6.0f, 6.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8.0f, 4.0f));

    if (ImGui::BeginPopupContextWindow("##EditorContextMenu", ImGuiPopupFlags_MouseButtonRight)) {
        if (ImGui::MenuItem("Go to Definition", "F12"))          outAction = EditorAction::GoToDefinition;
        if (ImGui::MenuItem("Rename Symbol", "F2")) {
            m_renameTarget = GetWordUnderCursor();
            if (!m_renameTarget.empty()) {
                std::snprintf(m_renameBuf, sizeof(m_renameBuf), "%s", m_renameTarget.c_str());
                m_showRenamePopup = true;
            }
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Start / Build & Run", "Ctrl+5"))    outAction = EditorAction::BuildAndRun;
        if (ImGui::MenuItem("Build EXE"))                        outAction = EditorAction::BuildExe;
        if (ImGui::MenuItem("Build DLL"))                        outAction = EditorAction::BuildDll;
        if (ImGui::MenuItem("Build BIB"))                        outAction = EditorAction::BuildBib;
        if (ImGui::MenuItem("CMD Build"))                        outAction = EditorAction::BuildCmd;
        if (ImGui::MenuItem("Bash Build"))                       outAction = EditorAction::BuildBash;
        ImGui::Separator();
        if (ImGui::MenuItem("Cut", "Ctrl+X"))                    CutSelection();
        if (ImGui::MenuItem("Copy", "Ctrl+C"))                   CopySelection();
        if (ImGui::MenuItem("Paste", "Ctrl+V"))                  PasteClipboard();
        ImGui::Separator();
        if (ImGui::MenuItem("Command Palette...", "Ctrl+Shift+P")) outAction = EditorAction::CommandPalette;
        ImGui::EndPopup();
    }

    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(2);
}

void CodeEditor::Render(const char* id, const ImVec2& size, const bcs::BcsBridge& bcs,
                        ImFont* codeFont, EditorAction& outAction) {
    outAction = EditorAction::None;
    ImFont* font = (codeFont != nullptr) ? codeFont : ImGui::GetFont();
    const float fontSize = (font->LegacySize > 0.0f) ? font->LegacySize : ImGui::GetFontSize();
    const float lineHeight = fontSize + 6.0f;
    const float minimapWidth = 88.0f;

    ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::Palette::BgEditor);
    ImGui::BeginChild(id, size, false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const float codeAreaW = std::max(120.0f, avail.x - minimapWidth);
    const float codeAreaH = std::max(60.0f, avail.y);

    // Ana kod kaydirma alani.
    ImGui::BeginChild("##CodeScroll", ImVec2(codeAreaW, codeAreaH), false,
                      ImGuiWindowFlags_HorizontalScrollbar);

    const bool focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
    const float gutterW = 54.0f;
    const float textStartPad = 12.0f;
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const float scrollY = ImGui::GetScrollY();
    const float maxScrollY = ImGui::GetScrollMaxY();
    const float contentH = std::max(codeAreaH, static_cast<float>(m_lines.size()) * lineHeight + 24.0f);

    float maxLineW = codeAreaW;
    for (const auto& l : m_lines) {
        maxLineW = std::max(maxLineW, gutterW + textStartPad + static_cast<float>(l.size()) * (fontSize * 0.62f) + 48.0f);
    }

    ImDrawList* dl = ImGui::GetWindowDrawList();

    // Fare tiklama / surukleme ile imlec ve secim kontrolu.
    const ImVec2 hitOrigin(origin.x + gutterW, origin.y);
    ImGui::SetCursorScreenPos(hitOrigin);
    ImGui::InvisibleButton("##CodeHit", ImVec2(maxLineW - gutterW, contentH));
    const bool hitHovered = ImGui::IsItemHovered();
    if (hitHovered) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_TextInput);
    }
    if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
        const ImVec2 mp = ImGui::GetMousePos();
        const int line = std::clamp(static_cast<int>((mp.y - origin.y) / lineHeight),
                                    0, static_cast<int>(m_lines.size()) - 1);
        const int col = ColumnFromX(m_lines[line], mp.x - (origin.x + gutterW + textStartPad), font, fontSize);
        m_cursorLine = line;
        m_cursorCol  = col;
        m_selStart = m_selEnd = { line, col };
        ImGui::SetWindowFocus();
    } else if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 2.0f)) {
        const ImVec2 mp = ImGui::GetMousePos();
        const int line = std::clamp(static_cast<int>((mp.y - origin.y) / lineHeight),
                                    0, static_cast<int>(m_lines.size()) - 1);
        const int col = ColumnFromX(m_lines[line], mp.x - (origin.x + gutterW + textStartPad), font, fontSize);
        m_cursorLine = line;
        m_cursorCol  = col;
        m_selEnd = { line, col };
    }

    HandleKeyboard(focused || hitHovered, outAction);
    RenderContextMenu(outAction);

    // Gorunen satir araligini hesapla (sanallastirma: buyuk dosyalarda sifir takilma).
    const int firstVisible = std::max(0, static_cast<int>(scrollY / lineHeight) - 1);
    const int lastVisible  = std::min(static_cast<int>(m_lines.size()) - 1,
                                      static_cast<int>((scrollY + codeAreaH) / lineHeight) + 2);

    Pos selMin{}, selMax{};
    const bool hasSel = HasSelection();
    if (hasSel) GetOrderedSelection(selMin, selMax);

    // Satir arka planlari (aktif satir vurgusu).
    for (int i = firstVisible; i <= lastVisible; ++i) {
        const float y = origin.y + static_cast<float>(i) * lineHeight;
        if (i == m_cursorLine) {
            dl->AddRectFilled(ImVec2(origin.x, y), ImVec2(origin.x + maxLineW, y + lineHeight),
                              IM_COL32(0x28, 0x28, 0x2A, 0xFF));
            dl->AddRectFilled(ImVec2(origin.x, y), ImVec2(origin.x + 2.0f, y + lineHeight),
                              theme::Palette::ColAccentU32);
        }

        // Secim vurgusu.
        if (hasSel && i >= selMin.line && i <= selMax.line) {
            const int c0 = (i == selMin.line) ? selMin.col : 0;
            const int c1 = (i == selMax.line) ? selMax.col : static_cast<int>(m_lines[i].size());
            const float x0 = origin.x + gutterW + textStartPad + MeasurePrefixWidth(m_lines[i], c0, font, fontSize);
            const float x1 = origin.x + gutterW + textStartPad + MeasurePrefixWidth(m_lines[i], c1, font, fontSize);
            const float finalX1 = (i < selMax.line) ? std::max(x1, x0 + 8.0f) : x1;
            dl->AddRectFilled(ImVec2(x0, y), ImVec2(finalX1, y + lineHeight),
                              IM_COL32(0x26, 0x4F, 0x78, 0xAA));
        }
    }

    // Satir numaralari gutter alani.
    dl->AddRectFilled(ImVec2(origin.x, origin.y + scrollY),
                      ImVec2(origin.x + gutterW, origin.y + scrollY + codeAreaH),
                      IM_COL32(0x1F, 0x1F, 0x1F, 0xFF));
    dl->AddLine(ImVec2(origin.x + gutterW, origin.y + scrollY),
                ImVec2(origin.x + gutterW, origin.y + scrollY + codeAreaH),
                theme::Palette::ColBorderU32, 1.0f);

    for (int i = firstVisible; i <= lastVisible; ++i) {
        const float y = origin.y + static_cast<float>(i) * lineHeight + 2.0f;
        char numBuf[16]{};
        std::snprintf(numBuf, sizeof(numBuf), "%4d", i + 1);
        const ImU32 numCol = (i == m_cursorLine) ? IM_COL32(0xE0, 0xE0, 0xE0, 0xFF)
                                                 : IM_COL32(0x6E, 0x76, 0x81, 0xFF);
        dl->AddText(font, fontSize, ImVec2(origin.x + 8.0f, y), numCol, numBuf);

        // Satir token renklendirmesi.
        const std::string& line = m_lines[i];
        if (!line.empty()) {
            bcs.TokenizeLine(line, m_extension, m_tokenScratch);
            const float textBaseX = origin.x + gutterW + textStartPad;
            if (m_tokenScratch.empty()) {
                dl->AddText(font, fontSize, ImVec2(textBaseX, y), IM_COL32(0xD4, 0xD4, 0xD4, 0xFF),
                            line.c_str(), line.c_str() + line.size());
            } else {
                for (const auto& tok : m_tokenScratch) {
                    if (tok.start >= line.size() || tok.length == 0) continue;
                    const uint32_t endIdx = std::min(tok.start + tok.length, static_cast<uint32_t>(line.size()));
                    const float x = textBaseX + MeasurePrefixWidth(line, static_cast<int>(tok.start), font, fontSize);
                    dl->AddText(font, fontSize, ImVec2(x, y), TokenColor(tok.kind),
                                line.c_str() + tok.start, line.c_str() + endIdx);
                }
            }
        }
    }

    // Yanip sonen imlec (caret).
    const double t = ImGui::GetTime();
    if (std::fmod(t, 1.0) < 0.55) {
        const float cx = origin.x + gutterW + textStartPad +
                         MeasurePrefixWidth(m_lines[m_cursorLine], m_cursorCol, font, fontSize);
        const float cy = origin.y + static_cast<float>(m_cursorLine) * lineHeight + 1.0f;
        dl->AddLine(ImVec2(cx, cy), ImVec2(cx, cy + lineHeight - 2.0f),
                    IM_COL32(0xAE, 0xAF, 0xAD, 0xFF), 1.8f);
    }

    if (m_scrollToCursor) {
        const float targetY = static_cast<float>(m_cursorLine) * lineHeight;
        if (targetY < scrollY) {
            ImGui::SetScrollY(targetY);
        } else if (targetY + lineHeight > scrollY + codeAreaH) {
            ImGui::SetScrollY(targetY + lineHeight - codeAreaH + lineHeight);
        }
        m_scrollToCursor = false;
    }

    ImGui::EndChild();

    // Sagdaki canli VS Code minimap.
    ImGui::SameLine(0.0f, 0.0f);
    const ImVec2 minimapPos = ImGui::GetCursorScreenPos();
    RenderMinimap(minimapPos, ImVec2(minimapWidth, codeAreaH), scrollY, maxScrollY, lineHeight, bcs);

    // Rename Symbol (F2) diyalogu.
    if (m_showRenamePopup) {
        ImGui::OpenPopup("Sembolu Yeniden Adlandir (F2)");
        m_showRenamePopup = false;
    }
    if (ImGui::BeginPopupModal("Sembolu Yeniden Adlandir (F2)", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("Eski: %s", m_renameTarget.c_str());
        ImGui::SetNextItemWidth(260.0f);
        const bool enter = ImGui::InputText("##RenameInput", m_renameBuf, sizeof(m_renameBuf),
                                            ImGuiInputTextFlags_EnterReturnsTrue);
        if (ImGui::Button("Degistir", ImVec2(120, 0)) || enter) {
            ReplaceWordAll(m_renameTarget, m_renameBuf);
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Iptal", ImVec2(120, 0))) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    ImGui::EndChild();
    ImGui::PopStyleColor();
}

} // namespace boost_ide::editor
