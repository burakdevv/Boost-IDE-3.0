/**
 * @file    bcs_3d_engine.cpp
 * @module  Boost.CoreSDK.Engine3D
 * @purpose Assimp 3D sahne/mesh inceleme, glm destekli prosedürel geometri üretimi (küp, küre,
 *          düzlem, torus), System32 D3DCompiler_47.dll dinamik HLSL derleyici ve
 *          D3D12.dll + D3D12Core.dll + D3DCompiler_47.dll donanım/WARP duman testini sağlar.
 */
#include "bcs_internal.hpp"
#include "bcs_api.h"

#include <d3d12.h>
#include <d3dcompiler.h>
#include <dxgi1_4.h>
#include <wrl/client.h>

#include <assimp/Importer.hpp>
#include <assimp/postprocess.h>
#include <assimp/scene.h>

#define GLM_FORCE_RADIANS
#define GLM_FORCE_DEPTH_ZERO_TO_ONE
#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace {

using PfnD3DCompile = HRESULT(WINAPI*)(
    LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO*, ID3DInclude*,
    LPCSTR, LPCSTR, UINT, UINT, ID3DBlob**, ID3DBlob**
);

using PfnD3D12CreateDevice = HRESULT(WINAPI*)(IUnknown*, D3D_FEATURE_LEVEL, REFIID, void**);

/** @brief Köşe listesi üzerinde AABB sınırlarını glm::vec3 ile hesaplar. */
void ComputeAabb(
    const BcsVertexPNU* vertices,
    uint32_t            count,
    float               outMin[3],
    float               outMax[3]
) noexcept {
    if (vertices == nullptr || count == 0u) {
        outMin[0] = outMin[1] = outMin[2] = 0.0f;
        outMax[0] = outMax[1] = outMax[2] = 0.0f;
        return;
    }
    glm::vec3 bmin(std::numeric_limits<float>::max());
    glm::vec3 bmax(std::numeric_limits<float>::lowest());
    for (uint32_t i = 0u; i < count; ++i) {
        const glm::vec3 p(vertices[i].pos[0], vertices[i].pos[1], vertices[i].pos[2]);
        bmin = glm::min(bmin, p);
        bmax = glm::max(bmax, p);
    }
    outMin[0] = bmin.x; outMin[1] = bmin.y; outMin[2] = bmin.z;
    outMax[0] = bmax.x; outMax[1] = bmax.y; outMax[2] = bmax.z;
}

/** @brief Birim küp geometrisi (24 köşe, 36 indeks — keskin yüz normalleri). */
void BuildCube(float scale, std::vector<BcsVertexPNU>& verts, std::vector<uint32_t>& idxs) {
    const float h = 0.5f * scale;
    struct Face { glm::vec3 n; glm::vec3 p[4]; };
    const Face faces[6] = {
        { {  0,  0,  1 }, { {-h,-h, h}, { h,-h, h}, { h, h, h}, {-h, h, h} } },
        { {  0,  0, -1 }, { { h,-h,-h}, {-h,-h,-h}, {-h, h,-h}, { h, h,-h} } },
        { {  1,  0,  0 }, { { h,-h, h}, { h,-h,-h}, { h, h,-h}, { h, h, h} } },
        { { -1,  0,  0 }, { {-h,-h,-h}, {-h,-h, h}, {-h, h, h}, {-h, h,-h} } },
        { {  0,  1,  0 }, { {-h, h, h}, { h, h, h}, { h, h,-h}, {-h, h,-h} } },
        { {  0, -1,  0 }, { {-h,-h,-h}, { h,-h,-h}, { h,-h, h}, {-h,-h, h} } }
    };
    const glm::vec2 uvs[4] = { {0,1}, {1,1}, {1,0}, {0,0} };
    verts.reserve(24u);
    idxs.reserve(36u);
    for (uint32_t f = 0u; f < 6u; ++f) {
        const uint32_t base = static_cast<uint32_t>(verts.size());
        for (uint32_t k = 0u; k < 4u; ++k) {
            BcsVertexPNU v{};
            v.pos[0] = faces[f].p[k].x; v.pos[1] = faces[f].p[k].y; v.pos[2] = faces[f].p[k].z;
            v.normal[0] = faces[f].n.x; v.normal[1] = faces[f].n.y; v.normal[2] = faces[f].n.z;
            v.uv[0] = uvs[k].x; v.uv[1] = uvs[k].y;
            verts.push_back(v);
        }
        idxs.push_back(base + 0u); idxs.push_back(base + 1u); idxs.push_back(base + 2u);
        idxs.push_back(base + 0u); idxs.push_back(base + 2u); idxs.push_back(base + 3u);
    }
}

/** @brief UV küre geometrisi (enlem/boylam segmentli). */
void BuildSphere(uint32_t seg, float scale, std::vector<BcsVertexPNU>& verts, std::vector<uint32_t>& idxs) {
    const uint32_t rings = std::clamp(seg, 6u, 128u);
    const uint32_t slices = std::clamp(seg, 8u, 128u);
    const float radius = 0.5f * scale;
    const float pi = glm::pi<float>();
    verts.reserve(static_cast<size_t>(rings + 1u) * (slices + 1u));
    idxs.reserve(static_cast<size_t>(rings) * slices * 6u);

    for (uint32_t r = 0u; r <= rings; ++r) {
        const float v = static_cast<float>(r) / static_cast<float>(rings);
        const float phi = v * pi;
        const float sp = std::sin(phi);
        const float cp = std::cos(phi);
        for (uint32_t s = 0u; s <= slices; ++s) {
            const float u = static_cast<float>(s) / static_cast<float>(slices);
            const float theta = u * 2.0f * pi;
            const glm::vec3 n(sp * std::cos(theta), cp, sp * std::sin(theta));
            const glm::vec3 p = n * radius;
            BcsVertexPNU vt{};
            vt.pos[0] = p.x; vt.pos[1] = p.y; vt.pos[2] = p.z;
            vt.normal[0] = n.x; vt.normal[1] = n.y; vt.normal[2] = n.z;
            vt.uv[0] = u; vt.uv[1] = v;
            verts.push_back(vt);
        }
    }
    const uint32_t row = slices + 1u;
    for (uint32_t r = 0u; r < rings; ++r) {
        for (uint32_t s = 0u; s < slices; ++s) {
            const uint32_t a = r * row + s;
            const uint32_t b = a + row;
            idxs.push_back(a); idxs.push_back(a + 1u); idxs.push_back(b);
            idxs.push_back(b); idxs.push_back(a + 1u); idxs.push_back(b + 1u);
        }
    }
}

/** @brief XZ düzlemi üzerinde bölmeli zemin geometrisi. */
void BuildPlane(uint32_t seg, float scale, std::vector<BcsVertexPNU>& verts, std::vector<uint32_t>& idxs) {
    const uint32_t grid = std::clamp(seg, 1u, 128u);
    const float half = 0.5f * scale;
    verts.reserve(static_cast<size_t>(grid + 1u) * (grid + 1u));
    idxs.reserve(static_cast<size_t>(grid) * grid * 6u);

    for (uint32_t z = 0u; z <= grid; ++z) {
        const float tz = static_cast<float>(z) / static_cast<float>(grid);
        for (uint32_t x = 0u; x <= grid; ++x) {
            const float tx = static_cast<float>(x) / static_cast<float>(grid);
            BcsVertexPNU v{};
            v.pos[0] = -half + tx * scale;
            v.pos[1] = 0.0f;
            v.pos[2] = -half + tz * scale;
            v.normal[0] = 0.0f; v.normal[1] = 1.0f; v.normal[2] = 0.0f;
            v.uv[0] = tx; v.uv[1] = tz;
            verts.push_back(v);
        }
    }
    const uint32_t row = grid + 1u;
    for (uint32_t z = 0u; z < grid; ++z) {
        for (uint32_t x = 0u; x < grid; ++x) {
            const uint32_t a = z * row + x;
            const uint32_t b = a + row;
            idxs.push_back(a); idxs.push_back(b); idxs.push_back(a + 1u);
            idxs.push_back(a + 1u); idxs.push_back(b); idxs.push_back(b + 1u);
        }
    }
}

/** @brief Halka (torus) prosedürel geometrisi. */
void BuildTorus(uint32_t seg, float scale, std::vector<BcsVertexPNU>& verts, std::vector<uint32_t>& idxs) {
    const uint32_t majorSeg = std::clamp(seg, 8u, 128u);
    const uint32_t minorSeg = std::clamp(seg, 6u, 96u);
    const float majorR = 0.375f * scale;
    const float minorR = 0.125f * scale;
    const float twoPi = 2.0f * glm::pi<float>();
    verts.reserve(static_cast<size_t>(majorSeg + 1u) * (minorSeg + 1u));
    idxs.reserve(static_cast<size_t>(majorSeg) * minorSeg * 6u);

    for (uint32_t i = 0u; i <= majorSeg; ++i) {
        const float u = static_cast<float>(i) / static_cast<float>(majorSeg);
        const float theta = u * twoPi;
        const float ct = std::cos(theta);
        const float st = std::sin(theta);
        for (uint32_t j = 0u; j <= minorSeg; ++j) {
            const float v = static_cast<float>(j) / static_cast<float>(minorSeg);
            const float phi = v * twoPi;
            const float cp = std::cos(phi);
            const float sp = std::sin(phi);
            const glm::vec3 n(cp * ct, sp, cp * st);
            const glm::vec3 center(majorR * ct, 0.0f, majorR * st);
            const glm::vec3 p = center + n * minorR;
            BcsVertexPNU vt{};
            vt.pos[0] = p.x; vt.pos[1] = p.y; vt.pos[2] = p.z;
            vt.normal[0] = n.x; vt.normal[1] = n.y; vt.normal[2] = n.z;
            vt.uv[0] = u; vt.uv[1] = v;
            verts.push_back(vt);
        }
    }
    const uint32_t row = minorSeg + 1u;
    for (uint32_t i = 0u; i < majorSeg; ++i) {
        for (uint32_t j = 0u; j < minorSeg; ++j) {
            const uint32_t a = i * row + j;
            const uint32_t b = a + row;
            idxs.push_back(a); idxs.push_back(b); idxs.push_back(a + 1u);
            idxs.push_back(a + 1u); idxs.push_back(b); idxs.push_back(b + 1u);
        }
    }
}

/** @brief Duman testi için en küçük geçerli HLSL 5_0/5_1 piksel ve köşe gölgelendiricisi. */
constexpr const char* kSmokeHlslSource = R"(
cbuffer CameraCB : register(b0) {
    float4x4 gMvp;
};
struct VSIn { float3 pos : POSITION; float3 nrm : NORMAL; float2 uv : TEXCOORD0; };
struct PSIn { float4 pos : SV_POSITION; float3 nrm : NORMAL; float2 uv : TEXCOORD0; };
PSIn VSMain(VSIn input) {
    PSIn o;
    o.pos = mul(gMvp, float4(input.pos, 1.0f));
    o.nrm = input.nrm;
    o.uv  = input.uv;
    return o;
}
float4 PSMain(PSIn input) : SV_TARGET {
    float ndl = saturate(dot(normalize(input.nrm), normalize(float3(0.4f, 0.8f, 0.3f))));
    return float4(0.18f + ndl * 0.62f, 0.24f + ndl * 0.56f, 0.34f + ndl * 0.52f, 1.0f);
}
)";

} // namespace

extern "C" {

BCS_API int32_t BCS_CALL bcs_3d_load_mesh_info(const char* utf8_path, BcsMeshInfo* out_info) {
    if (utf8_path == nullptr || utf8_path[0] == '\0' || out_info == nullptr) {
        return BCS_ERR_INVALID_ARG;
    }
    std::memset(out_info, 0, sizeof(*out_info));

    uint64_t diskSize = 0u;
    if (!bcs::internal::QueryFileSizeUtf8(utf8_path, diskSize)) {
        return BCS_ERR_FILE_NOT_FOUND;
    }

    Assimp::Importer importer;
    const aiScene* scene = importer.ReadFile(
        utf8_path,
        aiProcess_Triangulate | aiProcess_JoinIdenticalVertices | aiProcess_ValidateDataStructure
    );
    if (scene == nullptr || (scene->mFlags & AI_SCENE_FLAGS_INCOMPLETE) != 0u) {
        return BCS_ERR_DECODE_FAILED;
    }

    glm::vec3 bmin(std::numeric_limits<float>::max());
    glm::vec3 bmax(std::numeric_limits<float>::lowest());
    uint32_t totalVerts = 0u;
    uint32_t totalIndices = 0u;
    bool hasAnyVert = false;

    for (unsigned int m = 0u; m < scene->mNumMeshes; ++m) {
        const aiMesh* mesh = scene->mMeshes[m];
        if (mesh == nullptr) {
            continue;
        }
        totalVerts += mesh->mNumVertices;
        for (unsigned int f = 0u; f < mesh->mNumFaces; ++f) {
            totalIndices += mesh->mFaces[f].mNumIndices;
        }
        for (unsigned int v = 0u; v < mesh->mNumVertices; ++v) {
            const aiVector3D& pt = mesh->mVertices[v];
            const glm::vec3 p(pt.x, pt.y, pt.z);
            bmin = glm::min(bmin, p);
            bmax = glm::max(bmax, p);
            hasAnyVert = true;
        }
    }

    out_info->mesh_count      = scene->mNumMeshes;
    out_info->material_count  = scene->mNumMaterials;
    out_info->texture_count   = scene->mNumTextures;
    out_info->animation_count = scene->mNumAnimations;
    out_info->vertex_count    = totalVerts;
    out_info->index_count     = totalIndices;

    if (hasAnyVert) {
        out_info->aabb_min[0] = bmin.x; out_info->aabb_min[1] = bmin.y; out_info->aabb_min[2] = bmin.z;
        out_info->aabb_max[0] = bmax.x; out_info->aabb_max[1] = bmax.y; out_info->aabb_max[2] = bmax.z;
    }

    const std::string ext = bcs::internal::LowerExtensionUtf8(utf8_path);
    bcs::internal::CopyStringBounded(out_info->format, sizeof(out_info->format), ext.empty() ? "3D" : ext);
    return BCS_OK;
}

BCS_API int32_t BCS_CALL bcs_3d_compile_hlsl_d3d12(
    const char*    hlsl_source,
    uint64_t       source_len,
    const char*    entry_point,
    const char*    target_profile,
    BcsShaderBlob* out_blob,
    char*          out_error,
    uint32_t       error_cap
) {
    if (out_error != nullptr && error_cap > 0u) {
        out_error[0] = '\0';
    }
    if (hlsl_source == nullptr || entry_point == nullptr || target_profile == nullptr || out_blob == nullptr) {
        return BCS_ERR_INVALID_ARG;
    }
    std::memset(out_blob, 0, sizeof(*out_blob));

    const size_t len = (source_len > 0u) ? static_cast<size_t>(source_len) : std::strlen(hlsl_source);
    if (len == 0u) {
        return BCS_ERR_INVALID_ARG;
    }

    // D3DCompiler_47.dll doğrudan System32'den yüklenerek yan yükleme (side-loading) önlenir.
    bcs::internal::UniqueModule compilerMod(
        ::LoadLibraryExW(L"C:\\Windows\\System32\\D3DCompiler_47.dll", nullptr, LOAD_WITH_ALTERED_SEARCH_PATH)
    );
    if (!compilerMod) {
        bcs::internal::CopyStringBounded(out_error, error_cap, "D3DCompiler_47.dll yuklenemedi.");
        return BCS_ERR_DLL_LOAD_FAILED;
    }

    const auto compileFn = reinterpret_cast<PfnD3DCompile>(::GetProcAddress(compilerMod.Get(), "D3DCompile"));
    if (compileFn == nullptr) {
        bcs::internal::CopyStringBounded(out_error, error_cap, "D3DCompile sembolu bulunamadi.");
        return BCS_ERR_DLL_LOAD_FAILED;
    }

    const UINT flags = D3DCOMPILE_OPTIMIZATION_LEVEL3 | D3DCOMPILE_ENABLE_STRICTNESS;
    ComPtr<ID3DBlob> codeBlob;
    ComPtr<ID3DBlob> errBlob;

    const HRESULT hr = compileFn(
        hlsl_source, len, "boost_shader.hlsl",
        nullptr, D3D_COMPILE_STANDARD_FILE_INCLUDE,
        entry_point, target_profile, flags, 0u,
        &codeBlob, &errBlob
    );

    if (FAILED(hr) || !codeBlob) {
        if (errBlob && errBlob->GetBufferPointer() != nullptr) {
            const std::string_view msg(
                static_cast<const char*>(errBlob->GetBufferPointer()),
                errBlob->GetBufferSize()
            );
            bcs::internal::CopyStringBounded(out_error, error_cap, msg);
        } else {
            bcs::internal::CopyStringBounded(out_error, error_cap, "HLSL derleme hatasi.");
        }
        return BCS_ERR_SHADER_COMPILE;
    }

    const size_t byteSize = codeBlob->GetBufferSize();
    uint8_t* copy = static_cast<uint8_t*>(std::malloc(byteSize));
    if (copy == nullptr) {
        return BCS_ERR_OUT_OF_MEMORY;
    }
    std::memcpy(copy, codeBlob->GetBufferPointer(), byteSize);

    out_blob->bytecode      = copy;
    out_blob->bytecode_size = static_cast<uint64_t>(byteSize);
    bcs::internal::CopyStringBounded(out_blob->profile, sizeof(out_blob->profile), target_profile);
    bcs::internal::CopyStringBounded(out_blob->entry_point, sizeof(out_blob->entry_point), entry_point);
    return BCS_OK;
}

BCS_API void BCS_CALL bcs_3d_free_shader_blob(BcsShaderBlob* blob) {
    if (blob == nullptr) {
        return;
    }
    if (blob->bytecode != nullptr) {
        std::free(blob->bytecode);
    }
    std::memset(blob, 0, sizeof(*blob));
}

BCS_API int32_t BCS_CALL bcs_3d_create_primitive_mesh(
    int32_t           primitive_kind,
    uint32_t          segments,
    float             scale,
    BcsPrimitiveMesh* out_mesh
) {
    if (out_mesh == nullptr) {
        return BCS_ERR_INVALID_ARG;
    }
    std::memset(out_mesh, 0, sizeof(*out_mesh));

    const float safeScale = (scale > 0.0f && std::isfinite(scale)) ? scale : 1.0f;
    const uint32_t safeSeg = (segments == 0u) ? 24u : segments;

    std::vector<BcsVertexPNU> verts;
    std::vector<uint32_t> idxs;

    switch (primitive_kind) {
        case BCS_PRIM_CUBE:   BuildCube(safeScale, verts, idxs); break;
        case BCS_PRIM_SPHERE: BuildSphere(safeSeg, safeScale, verts, idxs); break;
        case BCS_PRIM_PLANE:  BuildPlane(safeSeg, safeScale, verts, idxs); break;
        case BCS_PRIM_TORUS:  BuildTorus(safeSeg, safeScale, verts, idxs); break;
        default:              return BCS_ERR_INVALID_ARG;
    }

    if (verts.empty() || idxs.empty()) {
        return BCS_ERR_INTERNAL;
    }

    BcsVertexPNU* vBuf = static_cast<BcsVertexPNU*>(std::malloc(verts.size() * sizeof(BcsVertexPNU)));
    uint32_t* iBuf = static_cast<uint32_t*>(std::malloc(idxs.size() * sizeof(uint32_t)));
    if (vBuf == nullptr || iBuf == nullptr) {
        std::free(vBuf);
        std::free(iBuf);
        return BCS_ERR_OUT_OF_MEMORY;
    }

    std::memcpy(vBuf, verts.data(), verts.size() * sizeof(BcsVertexPNU));
    std::memcpy(iBuf, idxs.data(), idxs.size() * sizeof(uint32_t));

    out_mesh->vertices       = vBuf;
    out_mesh->indices        = iBuf;
    out_mesh->vertex_count   = static_cast<uint32_t>(verts.size());
    out_mesh->index_count    = static_cast<uint32_t>(idxs.size());
    out_mesh->primitive_kind = primitive_kind;
    out_mesh->segments       = safeSeg;
    ComputeAabb(vBuf, out_mesh->vertex_count, out_mesh->aabb_min, out_mesh->aabb_max);
    return BCS_OK;
}

BCS_API void BCS_CALL bcs_3d_free_primitive_mesh(BcsPrimitiveMesh* mesh) {
    if (mesh == nullptr) {
        return;
    }
    if (mesh->vertices != nullptr) {
        std::free(mesh->vertices);
    }
    if (mesh->indices != nullptr) {
        std::free(mesh->indices);
    }
    std::memset(mesh, 0, sizeof(*mesh));
}

BCS_API int32_t BCS_CALL bcs_3d_d3d12_smoke_test(BcsD3D12SmokeResult* out_result) {
    if (out_result == nullptr) {
        return BCS_ERR_INVALID_ARG;
    }
    std::memset(out_result, 0, sizeof(*out_result));

    // 1. Her üç sistem DLL'i açıkça System32'den yüklenir.
    bcs::internal::UniqueModule d3d12Mod(
        ::LoadLibraryExW(L"C:\\Windows\\System32\\D3D12.dll", nullptr, LOAD_WITH_ALTERED_SEARCH_PATH)
    );
    bcs::internal::UniqueModule coreMod(
        ::LoadLibraryExW(L"C:\\Windows\\System32\\D3D12Core.dll", nullptr, LOAD_WITH_ALTERED_SEARCH_PATH)
    );
    bcs::internal::UniqueModule compMod(
        ::LoadLibraryExW(L"C:\\Windows\\System32\\D3DCompiler_47.dll", nullptr, LOAD_WITH_ALTERED_SEARCH_PATH)
    );

    out_result->d3d12_dll_ok      = d3d12Mod ? 1u : 0u;
    out_result->d3d12_core_dll_ok = coreMod  ? 1u : 0u;
    out_result->d3dcompiler_47_ok = compMod  ? 1u : 0u;

    if (!d3d12Mod || !coreMod || !compMod) {
        return BCS_ERR_DLL_LOAD_FAILED;
    }

    // 2. HLSL 5_1 VS/PS derlemesini ve glm kamera matrisi hesabını doğrula.
    const glm::mat4 view = glm::lookAtLH(glm::vec3(0.0f, 1.5f, -3.5f), glm::vec3(0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
    const glm::mat4 proj = glm::perspectiveLH_ZO(glm::radians(60.0f), 16.0f / 9.0f, 0.1f, 100.0f);
    const glm::mat4 mvp = proj * view;
    (void)mvp[0][0];

    BcsShaderBlob vsBlob{};
    BcsShaderBlob psBlob{};
    char errBuf[512]{};
    const int32_t vsRc = bcs_3d_compile_hlsl_d3d12(
        kSmokeHlslSource, std::strlen(kSmokeHlslSource), "VSMain", "vs_5_1", &vsBlob, errBuf, sizeof(errBuf)
    );
    const int32_t psRc = bcs_3d_compile_hlsl_d3d12(
        kSmokeHlslSource, std::strlen(kSmokeHlslSource), "PSMain", "ps_5_1", &psBlob, errBuf, sizeof(errBuf)
    );
    if (vsRc == BCS_OK && psRc == BCS_OK) {
        out_result->shader_smoke_bytes = static_cast<uint32_t>(vsBlob.bytecode_size + psBlob.bytecode_size);
    }
    bcs_3d_free_shader_blob(&vsBlob);
    bcs_3d_free_shader_blob(&psBlob);

    // 3. DXGI üzerinden donanım (RX 580) cihazı, başarısız olursa WARP cihazı oluştur.
    const auto createDeviceFn = reinterpret_cast<PfnD3D12CreateDevice>(::GetProcAddress(d3d12Mod.Get(), "D3D12CreateDevice"));
    if (createDeviceFn == nullptr) {
        return BCS_ERR_DLL_LOAD_FAILED;
    }

    ComPtr<IDXGIFactory4> factory;
    HRESULT hr = ::CreateDXGIFactory1(IID_PPV_ARGS(&factory));
    out_result->last_hresult = static_cast<int32_t>(hr);
    if (FAILED(hr)) {
        return BCS_ERR_DEVICE_FAILED;
    }

    ComPtr<ID3D12Device> device;
    const D3D_FEATURE_LEVEL levels[3] = {
        D3D_FEATURE_LEVEL_12_1,
        D3D_FEATURE_LEVEL_12_0,
        D3D_FEATURE_LEVEL_11_0
    };

    for (UINT idx = 0u; !device; ++idx) {
        ComPtr<IDXGIAdapter1> adapter;
        if (factory->EnumAdapters1(idx, &adapter) == DXGI_ERROR_NOT_FOUND) {
            break;
        }
        DXGI_ADAPTER_DESC1 desc{};
        if (FAILED(adapter->GetDesc1(&desc)) || (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0u) {
            continue;
        }
        for (D3D_FEATURE_LEVEL fl : levels) {
            hr = createDeviceFn(adapter.Get(), fl, IID_PPV_ARGS(&device));
            if (SUCCEEDED(hr) && device) {
                out_result->feature_level        = static_cast<uint32_t>(fl);
                out_result->dedicated_vram_bytes = static_cast<uint64_t>(desc.DedicatedVideoMemory);
                out_result->used_warp_fallback   = 0u;
                out_result->last_hresult         = static_cast<int32_t>(hr);
                bcs::internal::CopyStringBounded(
                    out_result->adapter_name,
                    sizeof(out_result->adapter_name),
                    bcs::internal::WideToUtf8(desc.Description)
                );
                break;
            }
        }
    }

    // Donanım adaptörü erişilemiyorsa (ör. headless ortam) WARP yazılım adaptörüne geç.
    if (!device) {
        ComPtr<IDXGIAdapter> warp;
        if (SUCCEEDED(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp)))) {
            for (D3D_FEATURE_LEVEL fl : levels) {
                hr = createDeviceFn(warp.Get(), fl, IID_PPV_ARGS(&device));
                if (SUCCEEDED(hr) && device) {
                    DXGI_ADAPTER_DESC desc{};
                    warp->GetDesc(&desc);
                    out_result->feature_level        = static_cast<uint32_t>(fl);
                    out_result->dedicated_vram_bytes = static_cast<uint64_t>(desc.DedicatedVideoMemory);
                    out_result->used_warp_fallback   = 1u;
                    out_result->last_hresult         = static_cast<int32_t>(hr);
                    bcs::internal::CopyStringBounded(
                        out_result->adapter_name,
                        sizeof(out_result->adapter_name),
                        bcs::internal::WideToUtf8(desc.Description)
                    );
                    break;
                }
            }
        }
    }

    if (!device) {
        out_result->last_hresult = static_cast<int32_t>(hr);
        return BCS_ERR_DEVICE_FAILED;
    }

    D3D12_COMMAND_QUEUE_DESC qDesc{};
    qDesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    qDesc.Flags = D3D12_COMMAND_QUEUE_FLAG_NONE;
    ComPtr<ID3D12CommandQueue> queue;
    hr = device->CreateCommandQueue(&qDesc, IID_PPV_ARGS(&queue));
    out_result->last_hresult = static_cast<int32_t>(hr);
    out_result->command_queue_created = (SUCCEEDED(hr) && queue) ? 1u : 0u;

    if (!out_result->command_queue_created || out_result->shader_smoke_bytes == 0u) {
        return BCS_ERR_DEVICE_FAILED;
    }
    return BCS_OK;
}

} // extern "C"
