/**
 * @file    en_en.cpp
 * @module  Boost.I18n.EN (EN-en.dll)
 * @purpose Boost IDE'nin tüm menü, araç çubuğu, durum mesajları, manifest alanları,
 *          sözdizimi renk seçicisi, BCFMLZU denetçisi, terminal ve "Tasarım Modu ile
 *          kodsuz tasarım" bileşeni için TR-tr.dll ile %100 anahtar eşlenikli İngilizce
 *          (EN-en) yerelleştirme sözlüğünü sıfır heap tahsisli ve O(log N) ikili arama
 *          (binary search) ile C-ABI üzerinden sunar.
 *          Bağımlılıklar: boost_codetext.h, <array>, <cstddef>, <string_view>.
 */
#include "boost_codetext.h"

#include <array>
#include <cstddef>
#include <string_view>

namespace {

/**
 * @brief  Tek bir yerelleştirme anahtar-değer kaydı.
 * @note   Salt-okunur statik metin işaretçileri taşır; yaşam süresi program ömrüne
 *         eşittir ve iş parçacığı güvenlidir (thread-safe, immutable).
 */
struct I18nEntry {
    std::string_view key;
    const char* value;
};

/**
 * @brief  Boost IDE İngilizce (EN-en) sözlük tablosu (katı ASCII alfabetik sırada).
 * @note   TR-tr.dll ile birebir aynı anahtar kümesine sahiptir; derleme zamanı
 *         static_assert ile sıralama ve benzersizlik garanti altına alınır.
 */
constexpr auto kEnEntries = std::to_array<I18nEntry>({
    {"app.name", "Boost IDE"},
    {"app.subtitle", "Boost Development & Visual Design Studio"},
    {"app.title", "Boost IDE — Code & Visual Design Studio"},
    {"app.version", "Boost v1.0"},

    {"bcfmlzu.arch", "Architecture"},
    {"bcfmlzu.bit_count", "Zero-Unit Bit Count"},
    {"bcfmlzu.crc64", "CRC-64 Checksum"},
    {"bcfmlzu.hash_invalid", "Integrity Mismatch"},
    {"bcfmlzu.hash_valid", "Integrity Verified"},
    {"bcfmlzu.machine_bytes", "Machine Code Bytes"},
    {"bcfmlzu.magic", "Package Signature"},
    {"bcfmlzu.sha256", "SHA-256 Digest"},
    {"bcfmlzu.title", "BCFMLZU Package Inspector"},

    {"common.apply", "Apply"},
    {"common.cancel", "Cancel"},
    {"common.close", "Close"},
    {"common.disabled", "Disabled"},
    {"common.enabled", "Enabled"},
    {"common.no", "No"},
    {"common.ok", "OK"},
    {"common.refresh", "Refresh"},
    {"common.reset", "Reset"},
    {"common.save", "Save"},
    {"common.search", "Search"},
    {"common.yes", "Yes"},

    {"designer.add_box", "Add Box (box)"},
    {"designer.add_button", "Add Button (button)"},
    {"designer.add_input", "Add Input (input)"},
    {"designer.add_label", "Add Label (label)"},
    {"designer.add_panel", "Add Panel (panel)"},
    {"designer.apply_to_code", "Sync to Code (.bsd)"},
    {"designer.back_to_code", "Back to Code Editor"},
    {"designer.canvas", "Design Canvas"},
    {"designer.delete_widget", "Delete Widget"},
    {"designer.duplicate_widget", "Duplicate Widget"},
    {"designer.empty_hint", "Select a widget from the left palette to add it to the canvas."},
    {"designer.grid_snap", "Grid Snap (8px)"},
    {"designer.inspector", "Property Inspector"},
    {"designer.nocode_button", "No-Code Design with Design Mode"},
    {"designer.prop.dock", "Dock"},
    {"designer.prop.fill", "Fill Color (fill)"},
    {"designer.prop.font_size", "Font Size (font_size)"},
    {"designer.prop.height", "Height"},
    {"designer.prop.name", "Widget Name"},
    {"designer.prop.position", "Position (at)"},
    {"designer.prop.radius", "Corner Radius (radius)"},
    {"designer.prop.size", "Size (size)"},
    {"designer.prop.text", "Label Text"},
    {"designer.prop.text_color", "Text Color (color)"},
    {"designer.prop.width", "Width"},
    {"designer.prop.x", "X Position"},
    {"designer.prop.y", "Y Position"},
    {"designer.screen_header", "Screen Header"},
    {"designer.screen_name", "Screen Name"},
    {"designer.screen_size", "Canvas Size"},
    {"designer.screen_theme", "Theme Color"},
    {"designer.title", "Visual Design Mode (.bsd)"},
    {"designer.toolbox", "Widget Toolbox"},
    {"designer.widget.box", "Box"},
    {"designer.widget.button", "Button"},
    {"designer.widget.input", "Text Input"},
    {"designer.widget.label", "Label"},
    {"designer.widget.panel", "Panel"},

    {"dialog.confirm_close", "There are unsaved changes. Do you want to save before closing?"},
    {"dialog.error_title", "Boost IDE — Error"},
    {"dialog.info_title", "Boost IDE — Information"},
    {"dialog.open_file_title", "Open Boost Source File"},
    {"dialog.save_file_title", "Save Boost Source File"},
    {"dialog.warning_title", "Boost IDE — Warning"},

    {"editor.autocomplete", "Completion Suggestions"},
    {"editor.col", "Col"},
    {"editor.encoding", "UTF-8"},
    {"editor.eol_crlf", "CRLF"},
    {"editor.eol_lf", "LF"},
    {"editor.file_type", "File Type"},
    {"editor.fold_collapse", "Collapse Block"},
    {"editor.fold_expand", "Expand Block"},
    {"editor.line", "Ln"},
    {"editor.modified", "Modified"},
    {"editor.no_file", "No file open"},
    {"editor.readonly", "Read-Only"},
    {"editor.selection", "Selection"},
    {"editor.tab_size", "Indent: 4 Spaces"},
    {"editor.untitled", "Untitled.bst"},

    {"lang.code", "EN-en"},
    {"lang.en", "English (EN-en)"},
    {"lang.name", "English"},
    {"lang.switch", "Switch Language"},
    {"lang.tr", "Turkish (TR-tr)"},

    {"manifest.app_name", "Application Name"},
    {"manifest.arch.w11", "Windows 11 Native (w11)"},
    {"manifest.arch.x64", "64-bit (x64)"},
    {"manifest.arch.x86", "32-bit (x86)"},
    {"manifest.backend.auto", "Auto (GPU + CPU Fallback)"},
    {"manifest.backend.cpu", "CPU Software (AVX2)"},
    {"manifest.backend.d3d11", "Direct3D 11 GPU"},
    {"manifest.enable_cpu_fallback", "Enable CPU Fallback"},
    {"manifest.enable_gpu", "Enable GPU Acceleration"},
    {"manifest.load", "Load Manifest"},
    {"manifest.perm_console", "Console Output Permission"},
    {"manifest.perm_filesystem", "Filesystem Permission"},
    {"manifest.perm_network", "Network Access Permission"},
    {"manifest.permissions", "Application Permissions"},
    {"manifest.render_backend", "Render Backend"},
    {"manifest.reset", "Reset Defaults"},
    {"manifest.save", "Save Manifest"},
    {"manifest.section.general", "General Information"},
    {"manifest.section.graphics", "Graphics & Hardware"},
    {"manifest.section.platform", "Windows Platform"},
    {"manifest.target_arch", "Target Architecture"},
    {"manifest.title", "Project Manifest"},
    {"manifest.version", "Version"},
    {"manifest.win11_mica", "Windows 11 Mica Backdrop"},

    {"menu.build", "Build"},
    {"menu.build.bcfmlzu", "Emit BCFMLZU Package"},
    {"menu.build.clean", "Clean Build Outputs"},
    {"menu.build.compile", "Compile"},
    {"menu.build.inspect_bcfmlzu", "Inspect BCFMLZU Integrity"},
    {"menu.build.pack_bib", "Pack Intermediate (.bib)"},
    {"menu.build.pack_dll", "Build Library (.dll)"},
    {"menu.build.pack_exe", "Build Executable (.exe)"},
    {"menu.build.run", "Build and Run"},
    {"menu.build.stop", "Stop Execution"},
    {"menu.design", "Design"},
    {"menu.design.export_bsd", "Export as .bsd"},
    {"menu.design.open_mode", "No-Code Design with Design Mode"},
    {"menu.design.snap_grid", "Snap to Grid (8px)"},
    {"menu.edit", "Edit"},
    {"menu.edit.autocomplete", "Code Completion Suggestions"},
    {"menu.edit.copy", "Copy"},
    {"menu.edit.cut", "Cut"},
    {"menu.edit.delete", "Delete"},
    {"menu.edit.duplicate", "Duplicate"},
    {"menu.edit.find", "Find"},
    {"menu.edit.fold_all", "Fold All Blocks"},
    {"menu.edit.format", "Format Code"},
    {"menu.edit.goto_line", "Go to Line"},
    {"menu.edit.paste", "Paste"},
    {"menu.edit.redo", "Redo"},
    {"menu.edit.replace", "Replace"},
    {"menu.edit.select_all", "Select All"},
    {"menu.edit.undo", "Undo"},
    {"menu.edit.unfold_all", "Unfold All Blocks"},
    {"menu.file", "File"},
    {"menu.file.close", "Close File"},
    {"menu.file.exit", "Exit"},
    {"menu.file.new", "New File"},
    {"menu.file.new_bsa", "New Hardware Script (.bsa)"},
    {"menu.file.new_bscx", "New Manifest (.bscx)"},
    {"menu.file.new_bsd", "New UI Design (.bsd)"},
    {"menu.file.new_bst", "New Boost Script (.bst)"},
    {"menu.file.open", "Open File..."},
    {"menu.file.open_folder", "Open Workspace..."},
    {"menu.file.recent", "Recent Files"},
    {"menu.file.save", "Save"},
    {"menu.file.save_all", "Save All"},
    {"menu.file.save_as", "Save As..."},
    {"menu.help", "Help"},
    {"menu.help.about", "About Boost IDE"},
    {"menu.help.docs", "Boost Language Reference"},
    {"menu.help.shortcuts", "Keyboard Shortcuts"},
    {"menu.project", "Project"},
    {"menu.project.manifest", "Project Manifest (.bscx)"},
    {"menu.project.properties", "Project Settings"},
    {"menu.project.reload", "Reload Workspace"},
    {"menu.tools", "Tools"},
    {"menu.tools.bash", "Bash Shell"},
    {"menu.tools.cmd", "Windows CMD"},
    {"menu.tools.node", "Node.js Runner"},
    {"menu.tools.powershell", "PowerShell"},
    {"menu.tools.syntax_colors", "Syntax Colors"},
    {"menu.view", "View"},
    {"menu.view.code_mode", "Code Editor Mode"},
    {"menu.view.console", "Output & Terminal"},
    {"menu.view.design_mode", "Visual Design Mode"},
    {"menu.view.explorer", "File Explorer"},
    {"menu.view.inspector", "Property Inspector"},
    {"menu.view.language", "Interface Language"},
    {"menu.view.manifest", "Manifest Panel"},
    {"menu.view.outline", "Symbol Outline"},
    {"menu.view.split_mode", "Split Code + Design"},
    {"menu.view.syntax_colors", "Syntax Color Picker"},

    {"panel.console", "Output Console"},
    {"panel.designer", "Visual Designer"},
    {"panel.editor", "Code Editor"},
    {"panel.explorer", "File Explorer"},
    {"panel.inspector", "Inspector"},
    {"panel.manifest", "Manifest"},
    {"panel.outline", "Outline"},
    {"panel.problems", "Problems"},
    {"panel.syntax_colors", "Syntax Colors"},
    {"panel.terminal", "Terminal"},

    {"status.backend_cpu", "Backend: CPU (AVX2)"},
    {"status.backend_gpu", "Backend: Direct3D 11 GPU"},
    {"status.bcfmlzu_failed", "BCFMLZU packaging failed."},
    {"status.bcfmlzu_ok", "BCFMLZU package emitted and verified."},
    {"status.build_failed", "Build failed."},
    {"status.build_ok", "Build completed successfully."},
    {"status.building", "Building..."},
    {"status.color_updated", "Syntax color updated."},
    {"status.design_mode_active", "Visual Design Mode active"},
    {"status.design_synced", "Visual design synced to .bsd file."},
    {"status.error", "An error occurred."},
    {"status.file_created", "New file created."},
    {"status.file_load_failed", "Failed to open file."},
    {"status.file_loaded", "File loaded."},
    {"status.file_save_failed", "Failed to save file."},
    {"status.file_saved", "File saved."},
    {"status.language_changed", "Interface language switched to English (EN-en)."},
    {"status.manifest_load_failed", "Failed to load manifest."},
    {"status.manifest_loaded", "Project manifest loaded."},
    {"status.manifest_save_failed", "Failed to save manifest."},
    {"status.manifest_saved", "Project manifest saved."},
    {"status.ready", "Ready"},
    {"status.run_failed", "Execution finished with error."},
    {"status.run_ok", "Program executed successfully."},
    {"status.running", "Running..."},
    {"status.saved", "Saved"},
    {"status.stopped", "Execution stopped."},
    {"status.unsaved_changes", "Unsaved changes"},
    {"status.workspace_loaded", "Workspace loaded."},

    {"syntax.apply", "Apply Color"},
    {"syntax.category.command", "Command"},
    {"syntax.category.comment", "Comment"},
    {"syntax.category.default", "Default"},
    {"syntax.category.environment", "Environment"},
    {"syntax.category.function", "Function"},
    {"syntax.category.number", "Number"},
    {"syntax.category.special", "Special"},
    {"syntax.category.string", "String"},
    {"syntax.category.ui_node", "UI Node"},
    {"syntax.color_wheel", "Color Wheel"},
    {"syntax.hex_code", "Hex Color Code"},
    {"syntax.reset_defaults", "Reset to Default Colors"},
    {"syntax.title", "Syntax Colors"},

    {"terminal.clear", "Clear Output"},
    {"terminal.command_placeholder", "Enter command..."},
    {"terminal.run", "Run Command"},

    {"toolbar.build", "Build"},
    {"toolbar.build_run", "Build & Run"},
    {"toolbar.code_mode", "Code Mode"},
    {"toolbar.design_mode", "No-Code Design with Design Mode"},
    {"toolbar.language", "Lang: EN"},
    {"toolbar.manifest", "Manifest"},
    {"toolbar.new_file", "New"},
    {"toolbar.open_file", "Open"},
    {"toolbar.package", "Package"},
    {"toolbar.redo", "Redo"},
    {"toolbar.run", "Run"},
    {"toolbar.save", "Save"},
    {"toolbar.settings", "Settings"},
    {"toolbar.stop", "Stop"},
    {"toolbar.syntax_colors", "Colors"},
    {"toolbar.terminal", "Terminal"},
    {"toolbar.undo", "Undo"}
});

/**
 * @brief  Sözlük tablosunun kesin artan (strictly ascending) ASCII sırasında olduğunu
 *         derleme zamanında doğrular; yinelenen veya sırasız anahtarları engeller.
 */
template <size_t N>
constexpr bool IsStrictlySorted(const std::array<I18nEntry, N>& entries) noexcept {
    for (size_t i = 1u; i < N; ++i) {
        if (!(entries[i - 1u].key < entries[i].key)) {
            return false;
        }
    }
    return true;
}

static_assert(IsStrictlySorted(kEnEntries),
              "EN-en sözlük anahtarları kesin artan ASCII alfabetik sırada olmalıdır.");

/**
 * @brief  Sıralı İngilizce sözlükte O(log N) ikili arama (binary search) yapar.
 * @param  key Aranacak anahtar görünümü.
 * @return Eşleşme varsa statik UTF-8 çeviri metni, yoksa nullptr.
 */
const char* LookupEnValue(std::string_view key) noexcept {
    size_t low = 0u;
    size_t high = kEnEntries.size();
    while (low < high) {
        // Taşmasız orta indeks hesabı (low + high taşmasını önler).
        const size_t mid = low + ((high - low) / 2u);
        const int cmp = kEnEntries[mid].key.compare(key);
        if (cmp == 0) {
            return kEnEntries[mid].value;
        }
        if (cmp < 0) {
            low = mid + 1u;
        } else {
            high = mid;
        }
    }
    return nullptr;
}

} // namespace

BOOST_EXTERN_C_BEGIN

/**
 * @brief  Verilen sözlük anahtarının İngilizce (EN-en) karşılığını döndürür.
 * @param  key Anahtar adı (ör. "menu.file", "status.ready", "designer.nocode_button").
 * @return Statik UTF-8 İngilizce metin; anahtar bulunamazsa anahtarın kendisi,
 *         nullptr geçilirse boş metin ("") döner (serbest bırakılmaz).
 */
BOOST_I18N_EN_API const char* boost_i18n_en_get(const char* key) {
    try {
        if (key == nullptr) {
            return "";
        }
        const char* found = LookupEnValue(std::string_view(key));
        return (found != nullptr) ? found : key;
    } catch (...) {
        return (key != nullptr) ? key : "";
    }
}

BOOST_EXTERN_C_END
