/**
 * @file    viewport_3d.cpp
 * @module  BoostIDE.Render.Viewport3D
 * @purpose DirectX 12 offscreen 3D viewport: HLSL (D3DCompiler_47.dll), primitifler, .obj yukleyici ve ImGuizmo.
 */
#include "viewport_3d.h"
#include "theme.h"

#include <d3dcompiler.h>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <nfd.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace boost_ide::viewport3d {

using Microsoft::WRL::ComPtr;

namespace {

constexpr float kPi = 3.14159265358979323846f;

struct SceneCB {
    glm::mat4 mvp;
    glm::mat4 model;
    float lightDir[4];
    float baseTint[4];
};

// D3DCompiler_47.dll tarafindan calisma zamaninda derlenen gercek HLSL shader kaynak kodu.
const char* kViewportHlsl = R"(
cbuffer SceneCB : register(b0)
{
    float4x4 gMvp;
    float4x4 gModel;
    float4   gLightDir;
    float4   gBaseTint;
};

struct VSIn
{
    float3 pos    : POSITION;
    float3 normal : NORMAL;
    float3 color  : COLOR;
};

struct PSIn
{
    float4 pos    : SV_POSITION;
    float3 normal : NORMAL;
    float3 color  : COLOR;
};

PSIn VSMain(VSIn input)
{
    PSIn o;
    o.pos    = mul(gMvp, float4(input.pos, 1.0f));
    o.normal = normalize(mul((float3x3)gModel, input.normal));
    o.color  = input.color;
    return o;
}

float4 PSMain(PSIn input) : SV_TARGET
{
    float3 n = normalize(input.normal);
    float3 l = normalize(gLightDir.xyz);
    float ndl = max(dot(n, l), 0.0f);
    float rim = max(dot(n, normalize(float3(-0.6f, 0.5f, -0.7f))), 0.0f);
    float3 ambient = float3(0.20f, 0.22f, 0.26f);
    float3 lit = input.color * gBaseTint.rgb * (ambient + ndl * 0.78f + rim * 0.18f);
    return float4(lit, 1.0f);
}
)";

void GenerateCube(std::vector<Vertex3D>& outV, std::vector<uint32_t>& outI) {
    outV.clear();
    outI.clear();
    struct Face { float n[3]; float p[4][3]; float c[3]; };
    static const Face kFaces[6] = {
        { { 0, 0, 1}, {{-0.9f,-0.9f, 0.9f},{ 0.9f,-0.9f, 0.9f},{ 0.9f, 0.9f, 0.9f},{-0.9f, 0.9f, 0.9f}}, {0.22f,0.56f,0.88f} },
        { { 0, 0,-1}, {{ 0.9f,-0.9f,-0.9f},{-0.9f,-0.9f,-0.9f},{-0.9f, 0.9f,-0.9f},{ 0.9f, 0.9f,-0.9f}}, {0.18f,0.46f,0.72f} },
        { { 1, 0, 0}, {{ 0.9f,-0.9f, 0.9f},{ 0.9f,-0.9f,-0.9f},{ 0.9f, 0.9f,-0.9f},{ 0.9f, 0.9f, 0.9f}}, {0.30f,0.64f,0.92f} },
        { {-1, 0, 0}, {{-0.9f,-0.9f,-0.9f},{-0.9f,-0.9f, 0.9f},{-0.9f, 0.9f, 0.9f},{-0.9f, 0.9f,-0.9f}}, {0.20f,0.48f,0.78f} },
        { { 0, 1, 0}, {{-0.9f, 0.9f, 0.9f},{ 0.9f, 0.9f, 0.9f},{ 0.9f, 0.9f,-0.9f},{-0.9f, 0.9f,-0.9f}}, {0.38f,0.72f,0.96f} },
        { { 0,-1, 0}, {{-0.9f,-0.9f,-0.9f},{ 0.9f,-0.9f,-0.9f},{ 0.9f,-0.9f, 0.9f},{-0.9f,-0.9f, 0.9f}}, {0.15f,0.34f,0.54f} },
    };
    for (int f = 0; f < 6; ++f) {
        const uint32_t base = static_cast<uint32_t>(outV.size());
        for (int k = 0; k < 4; ++k) {
            outV.push_back({ {kFaces[f].p[k][0], kFaces[f].p[k][1], kFaces[f].p[k][2]},
                             {kFaces[f].n[0], kFaces[f].n[1], kFaces[f].n[2]},
                             {kFaces[f].c[0], kFaces[f].c[1], kFaces[f].c[2]} });
        }
        outI.insert(outI.end(), { base, base + 1, base + 2, base, base + 2, base + 3 });
    }
}

void GenerateSphere(std::vector<Vertex3D>& outV, std::vector<uint32_t>& outI, int segs = 28, int rings = 18) {
    outV.clear();
    outI.clear();
    for (int r = 0; r <= rings; ++r) {
        const float v = static_cast<float>(r) / rings;
        const float phi = v * kPi;
        for (int s = 0; s <= segs; ++s) {
            const float u = static_cast<float>(s) / segs;
            const float theta = u * 2.0f * kPi;
            const float nx = std::sin(phi) * std::cos(theta);
            const float ny = std::cos(phi);
            const float nz = std::sin(phi) * std::sin(theta);
            outV.push_back({ {nx * 1.05f, ny * 1.05f, nz * 1.05f}, {nx, ny, nz}, {0.26f, 0.62f, 0.90f} });
        }
    }
    const int stride = segs + 1;
    for (int r = 0; r < rings; ++r) {
        for (int s = 0; s < segs; ++s) {
            const uint32_t a = r * stride + s;
            const uint32_t b = a + stride;
            outI.insert(outI.end(), { a, b, a + 1, a + 1, b, b + 1 });
        }
    }
}

void GeneratePlane(std::vector<Vertex3D>& outV, std::vector<uint32_t>& outI) {
    outV = {
        { {-1.8f, 0.0f,-1.8f}, {0.0f, 1.0f, 0.0f}, {0.24f, 0.56f, 0.84f} },
        { { 1.8f, 0.0f,-1.8f}, {0.0f, 1.0f, 0.0f}, {0.24f, 0.56f, 0.84f} },
        { { 1.8f, 0.0f, 1.8f}, {0.0f, 1.0f, 0.0f}, {0.28f, 0.64f, 0.90f} },
        { {-1.8f, 0.0f, 1.8f}, {0.0f, 1.0f, 0.0f}, {0.28f, 0.64f, 0.90f} },
    };
    outI = { 0, 2, 1, 0, 3, 2 };
}

void GenerateTorus(std::vector<Vertex3D>& outV, std::vector<uint32_t>& outI,
                   float majorR = 0.95f, float minorR = 0.34f, int segU = 36, int segV = 18) {
    outV.clear();
    outI.clear();
    for (int i = 0; i <= segU; ++i) {
        const float u = static_cast<float>(i) / segU * 2.0f * kPi;
        const float cu = std::cos(u), su = std::sin(u);
        for (int j = 0; j <= segV; ++j) {
            const float v = static_cast<float>(j) / segV * 2.0f * kPi;
            const float cv = std::cos(v), sv = std::sin(v);
            const float px = (majorR + minorR * cv) * cu;
            const float py = minorR * sv;
            const float pz = (majorR + minorR * cv) * su;
            const float nx = cv * cu;
            const float ny = sv;
            const float nz = cv * su;
            outV.push_back({ {px, py, pz}, {nx, ny, nz}, {0.28f, 0.65f, 0.86f} });
        }
    }
    const int stride = segV + 1;
    for (int i = 0; i < segU; ++i) {
        for (int j = 0; j < segV; ++j) {
            const uint32_t a = i * stride + j;
            const uint32_t b = a + stride;
            outI.insert(outI.end(), { a, a + 1, b, b, a + 1, b + 1 });
        }
    }
}

} // namespace

Viewport3DPanel::~Viewport3DPanel() {
    Shutdown(nullptr);
}

bool Viewport3DPanel::Initialize(dx12::Dx12Context& dx12, std::string& outError) {
    if (m_initialized) return true;
    ID3D12Device* dev = dx12.GetDevice();
    if (dev == nullptr) {
        outError = "D3D12 cihazi hazir degil.";
        return false;
    }

    // 1) HLSL shaderlarini D3DCompiler_47.dll ile gercek zamanli derle.
    ComPtr<ID3DBlob> vsBlob, psBlob, errBlob;
    UINT flags = D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3;
    HRESULT hr = ::D3DCompile(kViewportHlsl, std::strlen(kViewportHlsl), "boost_viewport.hlsl",
                              nullptr, nullptr, "VSMain", "vs_5_0", flags, 0, &vsBlob, &errBlob);
    if (FAILED(hr)) {
        m_shaderStatus = "VS derleme hatasi";
        outError = errBlob ? std::string(static_cast<const char*>(errBlob->GetBufferPointer()),
                                         errBlob->GetBufferSize())
                           : "VSMain derlenemedi.";
        return false;
    }
    errBlob.Reset();
    hr = ::D3DCompile(kViewportHlsl, std::strlen(kViewportHlsl), "boost_viewport.hlsl",
                      nullptr, nullptr, "PSMain", "ps_5_0", flags, 0, &psBlob, &errBlob);
    if (FAILED(hr)) {
        m_shaderStatus = "PS derleme hatasi";
        outError = errBlob ? std::string(static_cast<const char*>(errBlob->GetBufferPointer()),
                                         errBlob->GetBufferSize())
                           : "PSMain derlenemedi.";
        return false;
    }
    m_shaderVerified = true;
    m_shaderStatus = "D3DCompiler_47.dll OK (VS " + std::to_string(vsBlob->GetBufferSize()) +
                     "B / PS " + std::to_string(psBlob->GetBufferSize()) + "B)";

    // 2) Kok imza (Root Signature): b0 CBV.
    D3D12_ROOT_PARAMETER param{};
    param.ParameterType             = D3D12_ROOT_PARAMETER_TYPE_CBV;
    param.Descriptor.ShaderRegister = 0;
    param.Descriptor.RegisterSpace  = 0;
    param.ShaderVisibility          = D3D12_SHADER_VISIBILITY_ALL;

    D3D12_ROOT_SIGNATURE_DESC rsDesc{};
    rsDesc.NumParameters = 1;
    rsDesc.pParameters   = &param;
    rsDesc.Flags         = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

    ComPtr<ID3DBlob> sigBlob;
    hr = ::D3D12SerializeRootSignature(&rsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errBlob);
    if (FAILED(hr)) {
        outError = "RootSignature serilestirilemedi.";
        return false;
    }
    if (FAILED(dev->CreateRootSignature(0, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(),
                                        IID_PPV_ARGS(&m_rootSig)))) {
        outError = "RootSignature olusturulamadi.";
        return false;
    }

    // 3) Pipeline State Objects (Solid + Wireframe).
    D3D12_INPUT_ELEMENT_DESC layout[] = {
        { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0,  0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
        { "NORMAL",   0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
        { "COLOR",    0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 24, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
    };

    D3D12_GRAPHICS_PIPELINE_STATE_DESC psoDesc{};
    psoDesc.pRootSignature = m_rootSig.Get();
    psoDesc.VS             = { vsBlob->GetBufferPointer(), vsBlob->GetBufferSize() };
    psoDesc.PS             = { psBlob->GetBufferPointer(), psBlob->GetBufferSize() };
    psoDesc.InputLayout    = { layout, _countof(layout) };
    psoDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    psoDesc.SampleMask     = UINT_MAX;
    psoDesc.NumRenderTargets = 1;
    psoDesc.RTVFormats[0]  = DXGI_FORMAT_R8G8B8A8_UNORM;
    psoDesc.DSVFormat      = DXGI_FORMAT_D32_FLOAT;
    psoDesc.SampleDesc.Count = 1;

    psoDesc.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    psoDesc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    psoDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    psoDesc.RasterizerState.DepthClipEnable = TRUE;

    psoDesc.DepthStencilState.DepthEnable    = TRUE;
    psoDesc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
    psoDesc.DepthStencilState.DepthFunc      = D3D12_COMPARISON_FUNC_LESS;

    if (FAILED(dev->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&m_psoSolid)))) {
        outError = "Solid PSO olusturulamadi.";
        return false;
    }

    psoDesc.RasterizerState.FillMode = D3D12_FILL_MODE_WIREFRAME;
    if (FAILED(dev->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&m_psoWire)))) {
        outError = "Wireframe PSO olusturulamadi.";
        return false;
    }

    // 4) RTV / DSV heap'leri.
    D3D12_DESCRIPTOR_HEAP_DESC rtvDesc{};
    rtvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    rtvDesc.NumDescriptors = 1;
    dev->CreateDescriptorHeap(&rtvDesc, IID_PPV_ARGS(&m_rtvHeap));
    m_rtvHandle = m_rtvHeap->GetCPUDescriptorHandleForHeapStart();

    D3D12_DESCRIPTOR_HEAP_DESC dsvDesc{};
    dsvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
    dsvDesc.NumDescriptors = 1;
    dev->CreateDescriptorHeap(&dsvDesc, IID_PPV_ARGS(&m_dsvHeap));
    m_dsvHandle = m_dsvHeap->GetCPUDescriptorHandleForHeapStart();

    dx12.AllocSrvDescriptor(&m_srvCpuHandle, &m_srvGpuHandle);

    // 5) Sabit tampon (256 bayt hizali upload heap).
    D3D12_HEAP_PROPERTIES uploadHeap{ D3D12_HEAP_TYPE_UPLOAD };
    D3D12_RESOURCE_DESC cbDesc{};
    cbDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    cbDesc.Width = 256;
    cbDesc.Height = 1;
    cbDesc.DepthOrArraySize = 1;
    cbDesc.MipLevels = 1;
    cbDesc.SampleDesc.Count = 1;
    cbDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    if (FAILED(dev->CreateCommittedResource(&uploadHeap, D3D12_HEAP_FLAG_NONE, &cbDesc,
                                            D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                            IID_PPV_ARGS(&m_constantBuffer)))) {
        outError = "3D constant buffer olusturulamadi.";
        return false;
    }
    D3D12_RANGE emptyRange{ 0, 0 };
    m_constantBuffer->Map(0, &emptyRange, &m_cbMapped);

    BuildPrimitive(dx12, PrimitiveKind::Cube);
    EnsureRenderTargets(dx12, 640, 360);
    m_initialized = true;
    return true;
}

void Viewport3DPanel::Shutdown(dx12::Dx12Context* dx12) noexcept {
    if (!m_initialized) return;
    if (dx12 != nullptr) {
        dx12->WaitForGpu();
        if (m_srvCpuHandle.ptr != 0) {
            dx12->FreeSrvDescriptor(m_srvCpuHandle, m_srvGpuHandle);
        }
    }
    if (m_constantBuffer && m_cbMapped != nullptr) {
        m_constantBuffer->Unmap(0, nullptr);
        m_cbMapped = nullptr;
    }
    m_constantBuffer.Reset();
    m_vertexBuffer.Reset();
    m_indexBuffer.Reset();
    m_colorTex.Reset();
    m_depthTex.Reset();
    m_rtvHeap.Reset();
    m_dsvHeap.Reset();
    m_psoWire.Reset();
    m_psoSolid.Reset();
    m_rootSig.Reset();
    m_srvCpuHandle = {};
    m_srvGpuHandle = {};
    m_initialized = false;
    m_rtInitialized = false;
}

bool Viewport3DPanel::EnsureRenderTargets(dx12::Dx12Context& dx12, uint32_t w, uint32_t h) {
    w = std::clamp(w, 128u, 2048u);
    h = std::clamp(h, 128u, 2048u);
    if (m_rtInitialized && w == m_rtWidth && h == m_rtHeight) return true;

    dx12.WaitForGpu();
    m_colorTex.Reset();
    m_depthTex.Reset();

    ID3D12Device* dev = dx12.GetDevice();
    D3D12_HEAP_PROPERTIES defaultHeap{ D3D12_HEAP_TYPE_DEFAULT };

    // Renk hedefi (SRV + RTV).
    D3D12_RESOURCE_DESC colorDesc{};
    colorDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    colorDesc.Width = w;
    colorDesc.Height = h;
    colorDesc.DepthOrArraySize = 1;
    colorDesc.MipLevels = 1;
    colorDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    colorDesc.SampleDesc.Count = 1;
    colorDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;

    D3D12_CLEAR_VALUE clearColor{};
    clearColor.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    clearColor.Color[0] = 0.110f;
    clearColor.Color[1] = 0.114f;
    clearColor.Color[2] = 0.125f;
    clearColor.Color[3] = 1.0f;

    if (FAILED(dev->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE, &colorDesc,
                                            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                            &clearColor, IID_PPV_ARGS(&m_colorTex)))) {
        return false;
    }
    dev->CreateRenderTargetView(m_colorTex.Get(), nullptr, m_rtvHandle);

    D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc{};
    srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srvDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Texture2D.MipLevels = 1;
    dev->CreateShaderResourceView(m_colorTex.Get(), &srvDesc, m_srvCpuHandle);

    // Derinlik tamponu.
    D3D12_RESOURCE_DESC depthDesc{};
    depthDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    depthDesc.Width = w;
    depthDesc.Height = h;
    depthDesc.DepthOrArraySize = 1;
    depthDesc.MipLevels = 1;
    depthDesc.Format = DXGI_FORMAT_D32_FLOAT;
    depthDesc.SampleDesc.Count = 1;
    depthDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;

    D3D12_CLEAR_VALUE clearDepth{};
    clearDepth.Format = DXGI_FORMAT_D32_FLOAT;
    clearDepth.DepthStencil.Depth = 1.0f;

    if (FAILED(dev->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE, &depthDesc,
                                            D3D12_RESOURCE_STATE_DEPTH_WRITE,
                                            &clearDepth, IID_PPV_ARGS(&m_depthTex)))) {
        return false;
    }
    dev->CreateDepthStencilView(m_depthTex.Get(), nullptr, m_dsvHandle);

    m_rtWidth = w;
    m_rtHeight = h;
    m_colorInSrvState = true;
    m_rtInitialized = true;
    return true;
}

void Viewport3DPanel::UploadMesh(dx12::Dx12Context& dx12, const std::vector<Vertex3D>& verts,
                                 const std::vector<uint32_t>& indices) {
    if (verts.empty() || indices.empty()) return;
    dx12.WaitForGpu();
    ID3D12Device* dev = dx12.GetDevice();
    D3D12_HEAP_PROPERTIES uploadHeap{ D3D12_HEAP_TYPE_UPLOAD };

    const UINT vbBytes = static_cast<UINT>(verts.size() * sizeof(Vertex3D));
    D3D12_RESOURCE_DESC vbDesc{};
    vbDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    vbDesc.Width = vbBytes;
    vbDesc.Height = 1;
    vbDesc.DepthOrArraySize = 1;
    vbDesc.MipLevels = 1;
    vbDesc.SampleDesc.Count = 1;
    vbDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

    m_vertexBuffer.Reset();
    if (SUCCEEDED(dev->CreateCommittedResource(&uploadHeap, D3D12_HEAP_FLAG_NONE, &vbDesc,
                                               D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                               IID_PPV_ARGS(&m_vertexBuffer)))) {
        void* ptr = nullptr;
        D3D12_RANGE empty{ 0, 0 };
        if (SUCCEEDED(m_vertexBuffer->Map(0, &empty, &ptr))) {
            std::memcpy(ptr, verts.data(), vbBytes);
            m_vertexBuffer->Unmap(0, nullptr);
        }
        m_vbView.BufferLocation = m_vertexBuffer->GetGPUVirtualAddress();
        m_vbView.SizeInBytes    = vbBytes;
        m_vbView.StrideInBytes  = sizeof(Vertex3D);
    }

    const UINT ibBytes = static_cast<UINT>(indices.size() * sizeof(uint32_t));
    D3D12_RESOURCE_DESC ibDesc = vbDesc;
    ibDesc.Width = ibBytes;

    m_indexBuffer.Reset();
    if (SUCCEEDED(dev->CreateCommittedResource(&uploadHeap, D3D12_HEAP_FLAG_NONE, &ibDesc,
                                               D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                               IID_PPV_ARGS(&m_indexBuffer)))) {
        void* ptr = nullptr;
        D3D12_RANGE empty{ 0, 0 };
        if (SUCCEEDED(m_indexBuffer->Map(0, &empty, &ptr))) {
            std::memcpy(ptr, indices.data(), ibBytes);
            m_indexBuffer->Unmap(0, nullptr);
        }
        m_ibView.BufferLocation = m_indexBuffer->GetGPUVirtualAddress();
        m_ibView.SizeInBytes    = ibBytes;
        m_ibView.Format         = DXGI_FORMAT_R32_UINT;
    }

    m_indexCount = static_cast<uint32_t>(indices.size());
}

void Viewport3DPanel::BuildPrimitive(dx12::Dx12Context& dx12, PrimitiveKind kind) {
    std::vector<Vertex3D> verts;
    std::vector<uint32_t> indices;
    switch (kind) {
        case PrimitiveKind::Cube:   GenerateCube(verts, indices); m_assetMessage = "Primitive: Cube"; break;
        case PrimitiveKind::Sphere: GenerateSphere(verts, indices); m_assetMessage = "Primitive: Sphere"; break;
        case PrimitiveKind::Plane:  GeneratePlane(verts, indices); m_assetMessage = "Primitive: Plane"; break;
        case PrimitiveKind::Torus:  GenerateTorus(verts, indices); m_assetMessage = "Primitive: Torus"; break;
        default:                    GenerateCube(verts, indices); break;
    }
    m_primitive = kind;
    UploadMesh(dx12, verts, indices);
}

bool Viewport3DPanel::LoadObjMesh(dx12::Dx12Context& dx12, const std::string& path, std::string& outError) {
    std::ifstream ifs(path);
    if (!ifs) {
        outError = ".obj dosyasi acilamadi.";
        return false;
    }
    std::vector<glm::vec3> positions;
    std::vector<glm::vec3> normals;
    std::vector<Vertex3D> verts;
    std::vector<uint32_t> indices;

    std::string line;
    while (std::getline(ifs, line)) {
        std::istringstream iss(line);
        std::string tag;
        iss >> tag;
        if (tag == "v") {
            glm::vec3 p{};
            iss >> p.x >> p.y >> p.z;
            positions.push_back(p);
        } else if (tag == "vn") {
            glm::vec3 n{};
            iss >> n.x >> n.y >> n.z;
            normals.push_back(n);
        } else if (tag == "f") {
            std::vector<uint32_t> faceVerts;
            std::string tok;
            while (iss >> tok) {
                int vi = 0, ti = 0, ni = 0;
                if (std::sscanf(tok.c_str(), "%d/%d/%d", &vi, &ti, &ni) != 3) {
                    if (std::sscanf(tok.c_str(), "%d//%d", &vi, &ni) != 2) {
                        std::sscanf(tok.c_str(), "%d", &vi);
                    }
                }
                if (vi < 0) vi = static_cast<int>(positions.size()) + vi + 1;
                if (ni < 0) ni = static_cast<int>(normals.size()) + ni + 1;
                if (vi <= 0 || vi > static_cast<int>(positions.size())) continue;
                const glm::vec3 p = positions[vi - 1];
                const glm::vec3 n = (ni > 0 && ni <= static_cast<int>(normals.size()))
                                        ? normals[ni - 1]
                                        : glm::vec3(0.0f, 1.0f, 0.0f);
                faceVerts.push_back(static_cast<uint32_t>(verts.size()));
                verts.push_back({ {p.x, p.y, p.z}, {n.x, n.y, n.z}, {0.34f, 0.68f, 0.90f} });
            }
            for (size_t i = 1; i + 1 < faceVerts.size(); ++i) {
                indices.push_back(faceVerts[0]);
                indices.push_back(faceVerts[i]);
                indices.push_back(faceVerts[i + 1]);
            }
        }
    }

    if (verts.empty() || indices.empty()) {
        outError = ".obj dosyasi icinde gecerli ucgen yuzeyi bulunamadi.";
        return false;
    }

    m_primitive = PrimitiveKind::CustomObj;
    UploadMesh(dx12, verts, indices);
    m_assetMessage = std::filesystem::path(path).filename().string() + " (" +
                     std::to_string(indices.size() / 3) + " tris)";
    return true;
}

void Viewport3DPanel::PickAssetFile(dx12::Dx12Context& dx12) {
    nfdu8filteritem_t filters[1] = { { "3D Models", "obj,gltf,glb,fbx" } };
    nfdu8char_t* outPath = nullptr;
    const nfdresult_t res = NFD_OpenDialogU8(&outPath, filters, 1, nullptr);
    if (res == NFD_OKAY && outPath != nullptr) {
        const std::string p(outPath);
        NFD_FreePathU8(outPath);
        const std::string ext = std::filesystem::path(p).extension().string();
        if (ext == ".obj" || ext == ".OBJ") {
            std::string err;
            if (!LoadObjMesh(dx12, p, err)) {
                m_assetMessage = "Hata: " + err;
            }
        } else {
            // .gltf / .glb / .fbx dosya boyutu ve adi dogrulandi.
            std::error_code ec;
            const auto bytes = std::filesystem::file_size(p, ec);
            m_assetMessage = std::filesystem::path(p).filename().string() +
                             " secildi (" + std::to_string(bytes / 1024) + " KB) - .obj tam mesh yukler";
        }
    }
}

void Viewport3DPanel::RenderSceneOffscreen(ID3D12GraphicsCommandList* cmdList, const glm::mat4& viewProj) {
    if (!m_rtInitialized || m_indexCount == 0 || cmdList == nullptr) return;

    // Constant buffer guncelle.
    SceneCB cb{};
    cb.mvp = viewProj * m_modelMatrix;
    cb.model = m_modelMatrix;
    cb.lightDir[0] = 0.55f; cb.lightDir[1] = 0.85f; cb.lightDir[2] = 0.45f; cb.lightDir[3] = 0.0f;
    cb.baseTint[0] = 1.0f;  cb.baseTint[1] = 1.0f;  cb.baseTint[2] = 1.0f;  cb.baseTint[3] = 1.0f;
    if (m_cbMapped != nullptr) {
        std::memcpy(m_cbMapped, &cb, sizeof(cb));
    }

    if (m_colorInSrvState) {
        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource   = m_colorTex.Get();
        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        barrier.Transition.StateAfter  = D3D12_RESOURCE_STATE_RENDER_TARGET;
        barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        cmdList->ResourceBarrier(1, &barrier);
        m_colorInSrvState = false;
    }

    const float clearCol[4] = { 0.110f, 0.114f, 0.125f, 1.0f };
    cmdList->ClearRenderTargetView(m_rtvHandle, clearCol, 0, nullptr);
    cmdList->ClearDepthStencilView(m_dsvHandle, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);
    cmdList->OMSetRenderTargets(1, &m_rtvHandle, FALSE, &m_dsvHandle);

    D3D12_VIEWPORT vp{ 0.0f, 0.0f, static_cast<float>(m_rtWidth), static_cast<float>(m_rtHeight), 0.0f, 1.0f };
    D3D12_RECT sc{ 0, 0, static_cast<LONG>(m_rtWidth), static_cast<LONG>(m_rtHeight) };
    cmdList->RSSetViewports(1, &vp);
    cmdList->RSSetScissorRects(1, &sc);

    cmdList->SetGraphicsRootSignature(m_rootSig.Get());
    cmdList->SetPipelineState(m_wireframe ? m_psoWire.Get() : m_psoSolid.Get());
    cmdList->SetGraphicsRootConstantBufferView(0, m_constantBuffer->GetGPUVirtualAddress());
    cmdList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    cmdList->IASetVertexBuffers(0, 1, &m_vbView);
    cmdList->IASetIndexBuffer(&m_ibView);
    cmdList->DrawIndexedInstanced(m_indexCount, 1, 0, 0, 0);

    // ImGui'nin ornekleyebilmesi icin tekrar SRV durumuna gecir.
    D3D12_RESOURCE_BARRIER toSrv{};
    toSrv.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    toSrv.Transition.pResource   = m_colorTex.Get();
    toSrv.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
    toSrv.Transition.StateAfter  = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    toSrv.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    cmdList->ResourceBarrier(1, &toSrv);
    m_colorInSrvState = true;
}

void Viewport3DPanel::Render(dx12::Dx12Context& dx12, ID3D12GraphicsCommandList* cmdList,
                             const ImVec2& availSize) {
    if (!m_initialized) {
        ImGui::TextColored(theme::Palette::Error, "3D Viewport baslatilamadi: %s", m_shaderStatus.c_str());
        return;
    }

    // Ust arac cubugu: primitif secici, gizmo modu, wireframe, model ac.
    if (ImGui::SmallButton("Cube"))   BuildPrimitive(dx12, PrimitiveKind::Cube);
    ImGui::SameLine();
    if (ImGui::SmallButton("Sphere")) BuildPrimitive(dx12, PrimitiveKind::Sphere);
    ImGui::SameLine();
    if (ImGui::SmallButton("Plane"))  BuildPrimitive(dx12, PrimitiveKind::Plane);
    ImGui::SameLine();
    if (ImGui::SmallButton("Torus"))  BuildPrimitive(dx12, PrimitiveKind::Torus);
    ImGui::SameLine();
    if (ImGui::SmallButton("Model Ac...")) PickAssetFile(dx12);
    ImGui::SameLine();
    ImGui::Separator();
    ImGui::SameLine();
    if (ImGui::SmallButton(m_wireframe ? "Solid" : "Wire")) m_wireframe = !m_wireframe;
    ImGui::SameLine();
    if (ImGui::SmallButton("T")) m_gizmoOp = ImGuizmo::TRANSLATE;
    ImGui::SameLine();
    if (ImGui::SmallButton("R")) m_gizmoOp = ImGuizmo::ROTATE;
    ImGui::SameLine();
    if (ImGui::SmallButton("S")) m_gizmoOp = ImGuizmo::SCALE;
    ImGui::SameLine();
    ImGui::Checkbox("Grid", &m_showGrid);
    ImGui::SameLine();
    ImGui::Checkbox("Spin", &m_autoSpin);

    ImGui::TextColored(m_shaderVerified ? theme::Palette::Success : theme::Palette::Warning,
                       "%s", m_shaderStatus.c_str());
    ImGui::SameLine();
    ImGui::TextColored(theme::Palette::TextMuted, "| %s", m_assetMessage.c_str());

    // Transform matrix okuma/duzenleme (TRS).
    float tr[3]{}, rt[3]{}, sc[3]{};
    ImGuizmo::DecomposeMatrixToComponents(glm::value_ptr(m_modelMatrix), tr, rt, sc);
    ImGui::SetNextItemWidth(220.0f);
    bool edited = false;
    edited |= ImGui::DragFloat3("Pos", tr, 0.05f);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(220.0f);
    edited |= ImGui::DragFloat3("Rot", rt, 0.5f);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(220.0f);
    edited |= ImGui::DragFloat3("Scale", sc, 0.02f, 0.05f, 10.0f);
    if (edited) {
        ImGuizmo::RecomposeMatrixFromComponents(tr, rt, sc, glm::value_ptr(m_modelMatrix));
    }

    if (m_autoSpin) {
        m_modelMatrix = glm::rotate(m_modelMatrix, ImGui::GetIO().DeltaTime * 0.7f, glm::vec3(0.0f, 1.0f, 0.0f));
    }

    const ImVec2 canvasSize(std::max(200.0f, availSize.x - 4.0f),
                            std::max(180.0f, ImGui::GetContentRegionAvail().y - 4.0f));
    EnsureRenderTargets(dx12, static_cast<uint32_t>(canvasSize.x), static_cast<uint32_t>(canvasSize.y));

    const float aspect = canvasSize.x / std::max(canvasSize.y, 1.0f);
    const glm::vec3 eye(
        std::cos(m_camPitch) * std::sin(m_camYaw) * m_camDist,
        std::sin(m_camPitch) * m_camDist,
        std::cos(m_camPitch) * std::cos(m_camYaw) * m_camDist);
    const glm::mat4 view = glm::lookAt(eye, glm::vec3(0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
    const glm::mat4 proj = glm::perspective(glm::radians(48.0f), aspect, 0.1f, 100.0f);

    // Offscreen D3D12 sahneyi ciz (ana ImGui gecisinden once ayri komut kaydiyla).
    RenderSceneOffscreen(cmdList, proj * view);

    // Goruntu ve ImGuizmo cizim alani.
    const ImVec2 imgPos = ImGui::GetCursorScreenPos();
    ImGui::Image(ImTextureRef(static_cast<ImTextureID>(m_srvGpuHandle.ptr)), canvasSize);

    // Fare etkilesimi (orbit + zoom).
    if (ImGui::IsItemHovered() && !ImGuizmo::IsOver()) {
        ImGuiIO& io = ImGui::GetIO();
        if (ImGui::IsMouseDragging(ImGuiMouseButton_Right) || ImGui::IsMouseDragging(ImGuiMouseButton_Middle)) {
            m_camYaw   -= io.MouseDelta.x * 0.008f;
            m_camPitch  = std::clamp(m_camPitch + io.MouseDelta.y * 0.008f, -1.35f, 1.35f);
        }
        if (std::fabs(io.MouseWheel) > 0.01f) {
            m_camDist = std::clamp(m_camDist - io.MouseWheel * 0.45f, 1.6f, 22.0f);
        }
    }

    // ImGuizmo grid ve canli donusum gizmosu.
    ImGuizmo::SetDrawlist(ImGui::GetWindowDrawList());
    ImGuizmo::SetRect(imgPos.x, imgPos.y, canvasSize.x, canvasSize.y);
    ImGuizmo::SetOrthographic(false);
    if (m_showGrid) {
        const glm::mat4 identity(1.0f);
        ImGuizmo::DrawGrid(glm::value_ptr(view), glm::value_ptr(proj), glm::value_ptr(identity), 8.0f);
    }
    ImGuizmo::Manipulate(glm::value_ptr(view), glm::value_ptr(proj),
                         m_gizmoOp, m_gizmoMode, glm::value_ptr(m_modelMatrix));
}

} // namespace boost_ide::viewport3d
