/**
 * @file    viewport_3d.h
 * @module  BoostIDE.Render.Viewport3D
 * @purpose Gercek D3D12 + D3DCompiler_47.dll offscreen 3D varlik onizleme ve ImGuizmo donusum araci.
 */
#pragma once

#include "dx12_context.h"

#include <glm/glm.hpp>
#include <imgui.h>
#include <ImGuizmo.h>

#include <cstdint>
#include <string>
#include <vector>

namespace boost_ide::viewport3d {

enum class PrimitiveKind : int {
    Cube = 0,
    Sphere,
    Plane,
    Torus,
    CustomObj
};

/// @brief 3D sahne kose verisi (konum + normal + renk).
struct Vertex3D {
    float pos[3];
    float normal[3];
    float color[3];
};

/// @brief Offscreen D3D12 3D sahne ve ImGuizmo etkilesim paneli (RAII).
class Viewport3DPanel {
public:
    Viewport3DPanel() = default;
    ~Viewport3DPanel();

    Viewport3DPanel(const Viewport3DPanel&) = delete;
    Viewport3DPanel& operator=(const Viewport3DPanel&) = delete;

    /// @brief HLSL shaderlari D3DCompiler_47.dll ile derler, root signature ve PSO'lari kurar.
    bool Initialize(dx12::Dx12Context& dx12, std::string& outError);
    void Shutdown(dx12::Dx12Context* dx12) noexcept;

    /// @brief ImGui panelini cizer, gerekirse offscreen D3D12 render pass calistirir.
    void Render(dx12::Dx12Context& dx12, ID3D12GraphicsCommandList* cmdList,
                const ImVec2& availSize);

    const std::string& GetShaderStatus() const noexcept { return m_shaderStatus; }
    bool IsShaderVerified() const noexcept { return m_shaderVerified; }

private:
    bool EnsureRenderTargets(dx12::Dx12Context& dx12, uint32_t w, uint32_t h);
    void BuildPrimitive(dx12::Dx12Context& dx12, PrimitiveKind kind);
    bool LoadObjMesh(dx12::Dx12Context& dx12, const std::string& path, std::string& outError);
    void UploadMesh(dx12::Dx12Context& dx12, const std::vector<Vertex3D>& verts,
                    const std::vector<uint32_t>& indices);
    void RenderSceneOffscreen(ID3D12GraphicsCommandList* cmdList, const glm::mat4& viewProj);
    void PickAssetFile(dx12::Dx12Context& dx12);

    Microsoft::WRL::ComPtr<ID3D12RootSignature>   m_rootSig;
    Microsoft::WRL::ComPtr<ID3D12PipelineState>   m_psoSolid;
    Microsoft::WRL::ComPtr<ID3D12PipelineState>   m_psoWire;
    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap>  m_rtvHeap;
    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap>  m_dsvHeap;

    Microsoft::WRL::ComPtr<ID3D12Resource>        m_colorTex;
    Microsoft::WRL::ComPtr<ID3D12Resource>        m_depthTex;
    D3D12_CPU_DESCRIPTOR_HANDLE                   m_rtvHandle{};
    D3D12_CPU_DESCRIPTOR_HANDLE                   m_dsvHandle{};
    D3D12_CPU_DESCRIPTOR_HANDLE                   m_srvCpuHandle{};
    D3D12_GPU_DESCRIPTOR_HANDLE                   m_srvGpuHandle{};

    Microsoft::WRL::ComPtr<ID3D12Resource>        m_vertexBuffer;
    Microsoft::WRL::ComPtr<ID3D12Resource>        m_indexBuffer;
    Microsoft::WRL::ComPtr<ID3D12Resource>        m_constantBuffer;
    void*                                         m_cbMapped = nullptr;
    D3D12_VERTEX_BUFFER_VIEW                      m_vbView{};
    D3D12_INDEX_BUFFER_VIEW                       m_ibView{};
    uint32_t                                      m_indexCount = 0;

    uint32_t m_rtWidth = 0;
    uint32_t m_rtHeight = 0;
    bool     m_rtInitialized = false;
    bool     m_colorInSrvState = false;
    bool     m_initialized = false;

    // Sahne ve kamera durumu.
    PrimitiveKind m_primitive = PrimitiveKind::Cube;
    bool          m_wireframe = false;
    bool          m_showGrid  = true;
    bool          m_autoSpin  = false;
    float         m_camYaw    = 0.72f;
    float         m_camPitch  = 0.45f;
    float         m_camDist   = 5.2f;
    glm::mat4     m_modelMatrix{ 1.0f };
    ImGuizmo::OPERATION m_gizmoOp   = ImGuizmo::TRANSLATE;
    ImGuizmo::MODE      m_gizmoMode = ImGuizmo::WORLD;

    bool        m_shaderVerified = false;
    std::string m_shaderStatus   = "Shader henuz derlenmedi";
    std::string m_assetMessage   = "Primitive: Cube";
};

} // namespace boost_ide::viewport3d
