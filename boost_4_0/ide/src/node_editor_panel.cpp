/**
 * @file    node_editor_panel.cpp
 * @module  BoostIDE.UI.NodeEditor
 * @purpose Visual Boost build pipeline (`imgui-node-editor` 0.9.3) VS Code Dark Modern stiliyle.
 */
#include "node_editor_panel.h"
#include "theme.h"

#include <imgui.h>
#include <algorithm>

namespace boost_ide::nodes {

namespace ed = ax::NodeEditor;

NodeEditorPanel::~NodeEditorPanel() {
    Shutdown();
}

void NodeEditorPanel::Initialize() {
    if (m_context != nullptr) return;

    ed::Config cfg;
    cfg.SettingsFile = nullptr; // Diskte ekstra NodeEditor.json birakma.
    m_context = ed::CreateEditor(&cfg);

    // VS Code Dark Modern renk uyumu.
    ed::SetCurrentEditor(m_context);
    ed::Style& s = ed::GetStyle();
    s.NodeRounding = 6.0f;
    s.NodeBorderWidth = 1.0f;
    s.HoveredNodeBorderWidth = 2.0f;
    s.SelectedNodeBorderWidth = 2.0f;
    s.NodePadding = ImVec4(10.0f, 8.0f, 10.0f, 8.0f);
    s.Colors[ed::StyleColor_Bg]                = theme::Palette::BgEditor;
    s.Colors[ed::StyleColor_Grid]              = ImVec4(1.0f, 1.0f, 1.0f, 0.05f);
    s.Colors[ed::StyleColor_NodeBg]            = theme::Palette::BgElevated;
    s.Colors[ed::StyleColor_NodeBorder]        = theme::Palette::BorderStrong;
    s.Colors[ed::StyleColor_HovNodeBorder]     = theme::Palette::AccentHover;
    s.Colors[ed::StyleColor_SelNodeBorder]     = theme::Palette::Accent;
    s.Colors[ed::StyleColor_Flow]              = theme::Palette::Success;
    s.Colors[ed::StyleColor_FlowMarker]        = theme::Palette::Success;
    ed::SetCurrentEditor(nullptr);

    // Varsayilan Boost 4.0 derleme hatti dugumleri.
    m_nodes = {
        { 1, "yeni.bst",      "Kaynak Kod (.bst)",    0,  11,  20.0f, 110.0f, IM_COL32(0x56, 0x9C, 0xD6, 0xFF) },
        { 2, "Compiler",      "Boost 4.0 Lex/Parse", 21,  22, 230.0f, 110.0f, IM_COL32(0x00, 0x78, 0xD4, 0xFF) },
        { 3, "bcs.dll",       "Native Runtime SDK",  31,  32, 440.0f, 110.0f, IM_COL32(0x4E, 0xC9, 0xB0, 0xFF) },
        { 4, "EXE / DLL / BIB","Cikti Paketleme",    41,  42, 650.0f, 110.0f, IM_COL32(0x22, 0xC5, 0x5E, 0xFF) },
        { 5, "Supabase",      "Release & Registry",  51,   0, 860.0f, 110.0f, IM_COL32(0xF5, 0x9E, 0x0B, 0xFF) },
    };

    m_links = {
        { 1, 11, 21 },
        { 2, 22, 31 },
        { 3, 32, 41 },
        { 4, 42, 51 },
    };
}

void NodeEditorPanel::Shutdown() noexcept {
    if (m_context != nullptr) {
        ed::DestroyEditor(m_context);
        m_context = nullptr;
    }
}

void NodeEditorPanel::TriggerFlowAnimation() {
    m_running = true;
    m_runTimer = 2.0f;
    m_statusText = "Pipeline calisiyor: yeni.bst -> Compiler -> bcs.dll -> EXE/DLL/BIB -> Supabase";
    if (m_context == nullptr) return;
    ed::SetCurrentEditor(m_context);
    for (const auto& link : m_links) {
        ed::Flow(link.id);
    }
    ed::SetCurrentEditor(nullptr);
}

void NodeEditorPanel::Render(const std::function<void()>& onRunPipeline) {
    if (m_context == nullptr) {
        Initialize();
    }

    if (m_running) {
        m_runTimer -= ImGui::GetIO().DeltaTime;
        if (m_runTimer <= 0.0f) {
            m_running = false;
            m_statusText = "Pipeline akisi tamamlandi.";
        }
    }

    // Ust kontrol cubugu.
    ImGui::PushStyleColor(ImGuiCol_Button, theme::Palette::Success);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.18f, 0.84f, 0.44f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.05f, 0.09f, 0.06f, 1.0f));
    if (ImGui::Button("Pipeline Calistir")) {
        TriggerFlowAnimation();
        if (onRunPipeline) {
            onRunPipeline();
        }
    }
    ImGui::PopStyleColor(3);
    ImGui::SameLine();
    if (ImGui::Button("Gorunumu Sigdir")) {
        ed::SetCurrentEditor(m_context);
        ed::NavigateToContent(0.25f);
        ed::SetCurrentEditor(nullptr);
    }
    ImGui::SameLine();
    ImGui::TextColored(theme::Palette::TextMuted, "%s", m_statusText.c_str());

    ed::SetCurrentEditor(m_context);
    ed::Begin("BoostPipelineEditor", ImVec2(0.0f, 0.0f));

    for (const auto& node : m_nodes) {
        if (!m_positionsInitialized) {
            ed::SetNodePosition(node.id, ImVec2(node.initX, node.initY));
        }

        ed::BeginNode(node.id);
        ImGui::PushID(node.id);

        // Baslik seridi.
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(node.accentRgba));
        ImGui::TextUnformatted(node.title.c_str());
        ImGui::PopStyleColor();
        ImGui::TextColored(theme::Palette::TextMuted, "%s", node.subtitle.c_str());
        ImGui::Spacing();

        if (node.inputPinId != 0) {
            ed::BeginPin(node.inputPinId, ed::PinKind::Input);
            ImGui::Text("-> In");
            ed::EndPin();
        }
        if (node.inputPinId != 0 && node.outputPinId != 0) {
            ImGui::SameLine(110.0f);
        }
        if (node.outputPinId != 0) {
            ed::BeginPin(node.outputPinId, ed::PinKind::Output);
            ImGui::Text("Out ->");
            ed::EndPin();
        }

        ImGui::PopID();
        ed::EndNode();
    }
    m_positionsInitialized = true;

    for (const auto& link : m_links) {
        ed::Link(link.id, link.startPinId, link.endPinId, theme::Palette::Accent, 2.0f);
    }

    // Etkilesimli yeni link olusturma.
    if (ed::BeginCreate(theme::Palette::Accent, 2.0f)) {
        ed::PinId startPin = 0, endPin = 0;
        if (ed::QueryNewLink(&startPin, &endPin)) {
            if (startPin && endPin && startPin != endPin && ed::AcceptNewItem()) {
                m_links.push_back({
                    m_nextLinkId++,
                    static_cast<int>(startPin.Get()),
                    static_cast<int>(endPin.Get())
                });
                m_statusText = "Yeni baglanti olusturuldu.";
            }
        }
    }
    ed::EndCreate();

    // Link / dugum silme destegi (Delete tusu).
    if (ed::BeginDelete()) {
        ed::LinkId deletedLinkId = 0;
        while (ed::QueryDeletedLink(&deletedLinkId)) {
            if (ed::AcceptDeletedItem()) {
                const int id = static_cast<int>(deletedLinkId.Get());
                std::erase_if(m_links, [id](const PipelineLink& l) { return l.id == id; });
            }
        }
    }
    ed::EndDelete();

    ed::End();
    ed::SetCurrentEditor(nullptr);
}

} // namespace boost_ide::nodes
