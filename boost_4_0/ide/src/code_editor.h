/**
 * @file    code_editor.h
 * @module  BoostIDE.UI.CodeEditor
 * @purpose VS Code Dark Modern kod editoru: sozdizimi vurgusu, satir no, canli minimap, undo/redo ve sag tik menusu.
 */
#pragma once

#include "bcs_bridge.h"

#include <imgui.h>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace boost_ide::editor {

/// @brief Kod editoru sag tik ve kisayol eylem kimlikleri.
enum class EditorAction : uint8_t {
    None = 0,
    GoToDefinition,
    RenameSymbol,
    BuildAndRun,
    BuildExe,
    BuildDll,
    BuildBib,
    BuildCmd,
    BuildBash,
    CommandPalette,
    SaveFile,
};

/// @brief Tek bir acik editor sekmesinin belge ve imlec durumu.
class CodeEditor {
public:
    CodeEditor();

    void SetText(const std::string& text, const std::string& filePath = {});
    std::string GetText() const;

    const std::string& GetFilePath() const noexcept { return m_filePath; }
    const std::string& GetFileExtension() const noexcept { return m_extension; }
    bool IsDirty() const noexcept { return m_dirty; }
    void MarkSaved() noexcept { m_dirty = false; }

    int GetCursorLine() const noexcept { return m_cursorLine; }
    int GetCursorColumn() const noexcept { return m_cursorCol; }
    int GetLineCount() const noexcept { return static_cast<int>(m_lines.size()); }

    /// @brief Kisa yolla veya menuden kullanilabilen temel duzenleme islemleri.
    void SelectAll();
    void CopySelection();
    void CutSelection();
    void PasteClipboard();
    void Undo();
    void Redo();
    void GoToLine(int lineZeroBased);

    /// @brief Secili kelimenin belge icinde tum gecislerini degistirir (Rename Symbol).
    int ReplaceWordAll(const std::string& from, const std::string& to);
    std::string GetWordUnderCursor() const;

    /**
     * @brief  Editoru, satir numaralarini, sagdaki canli minimap'i ve baglam menusunu cizer.
     * @param  id Benzersiz ImGui ID.
     * @param  size Kullanilabilir alan (0,0 ise kalan tum alan).
     * @param  bcs Sozdizimi renklendiricisi (bcs.dll veya yerlesik tokenizer).
     * @param  codeFont Monospace editor fontu.
     * @param  outAction Kullanicinin sag tik/kisayol ile tetikledigi eylem.
     */
    void Render(const char* id, const ImVec2& size, const bcs::BcsBridge& bcs,
                ImFont* codeFont, EditorAction& outAction);

private:
    struct Pos {
        int line = 0;
        int col = 0;
        bool operator==(const Pos& o) const noexcept { return line == o.line && col == o.col; }
        bool operator<(const Pos& o) const noexcept {
            return (line != o.line) ? (line < o.line) : (col < o.col);
        }
    };

    struct UndoEntry {
        std::vector<std::string> lines;
        int cursorLine = 0;
        int cursorCol = 0;
    };

    void PushUndo();
    void EnsureCursorValid() noexcept;
    bool HasSelection() const noexcept { return !(m_selStart == m_selEnd); }
    void GetOrderedSelection(Pos& outMin, Pos& outMax) const noexcept;
    void DeleteSelectionInternal();
    void InsertTextInternal(const std::string& text);
    void HandleKeyboard(bool focused, EditorAction& outAction);
    void RenderMinimap(const ImVec2& pos, const ImVec2& size, float scrollY,
                       float maxScrollY, float lineHeight, const bcs::BcsBridge& bcs);
    void RenderContextMenu(EditorAction& outAction);

    std::vector<std::string> m_lines;
    std::vector<UndoEntry>   m_undoStack;
    std::vector<UndoEntry>   m_redoStack;
    std::string              m_filePath;
    std::string              m_extension = ".bst";

    int  m_cursorLine = 0;
    int  m_cursorCol  = 0;
    Pos  m_selStart{};
    Pos  m_selEnd{};
    bool m_dirty = false;
    bool m_scrollToCursor = false;
    bool m_showRenamePopup = false;
    char m_renameBuf[128]{};
    std::string m_renameTarget;

    // Kareler arasi yeniden kullanilan token tamponu (sicak dongude sifir tahsis).
    mutable std::vector<bcs::SyntaxToken> m_tokenScratch;
};

} // namespace boost_ide::editor
