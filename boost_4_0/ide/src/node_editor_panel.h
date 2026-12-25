/**
 * @file    node_editor_panel.h
 * @module  BoostIDE.UI.NodeEditor
 * @purpose `imgui-node-editor` ile gorsel Boost derleme hatti (yeni.bst -> Compiler -> bcs.dll -> EXE/DLL/BIB -> Supabase).
 */
#pragma once

#include <imgui-node-editor/imgui_node_editor.h>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace boost_ide::nodes {

/// @brief Gorsel derleme hattindaki tek bir dugum ve konumu.
struct PipelineNode {
    int id = 0;
    std::string title;
    std::string subtitle;
    int inputPinId = 0;
    int outputPinId = 0;
    float initX = 0.0f;
    float initY = 0.0f;
    uint32_t accentRgba = 0xFF0078D4;
};

struct PipelineLink {
    int id = 0;
    int startPinId = 0;
    int endPinId = 0;
};

/// @brief `imgui-node-editor` baglamini (RAII) yoneten panel sinifi.
class NodeEditorPanel {
public:
    NodeEditorPanel() = default;
    ~NodeEditorPanel();

    NodeEditorPanel(const NodeEditorPanel&) = delete;
    NodeEditorPanel& operator=(const NodeEditorPanel&) = delete;

    void Initialize();
    void Shutdown() noexcept;

    /// @brief Paneli cizer; kullanici "Pipeline Calistir" dediginde `onRunPipeline` tetiklenir.
    void Render(const std::function<void()>& onRunPipeline);

    /// @brief Derleme tetiklendiginde link uzerinde canli veri akisi animasyonu oynatir.
    void TriggerFlowAnimation();

private:
    ax::NodeEditor::EditorContext* m_context = nullptr;
    std::vector<PipelineNode>      m_nodes;
    std::vector<PipelineLink>      m_links;
    int                            m_nextLinkId = 100;
    bool                           m_positionsInitialized = false;
    bool                           m_running = false;
    float                          m_runTimer = 0.0f;
    std::string                    m_statusText = "Hazir - dugumleri surukle veya yeni baglanti olustur.";
};

} // namespace boost_ide::nodes
