/**
 * @file    frameworks_3d_2d_dll.cpp
 * @module  Engine.Frameworks3D2D
 * @purpose Prosedurel 3B mesh uretimi (kup, kure, duzlem, torus), glm MVP matrisleri,
 *          AMD Radeon RX 580 uyumlu D3D12/D3DCompiler_47 algilama & HLSL derleme
 *          ve 2B yerlesim/easing yardimcilarini saglar. CUDA kullanilmaz.
 */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d12.h>
#include <d3dcompiler.h>
#include <dxgi1_4.h>
#include <wrl/client.h>

#define GLM_FORCE_RADIANS
#define GLM_FORCE_DEPTH_ZERO_TO_ONE
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include "b5_api.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace {

constexpr float kPi = 3.14159265358979323846f;

using Microsoft::WRL::ComPtr;

void build_cube(std::vector<B5Vertex3D>& verts, std::vector<uint32_t>& idx) {
  // 24 kose noktasi (her yuzey icin keskin normaller)
  static const B5Vertex3D kVerts[24] = {
    // +Z on yuz
    {-0.5f,-0.5f, 0.5f,  0, 0, 1, 0,1}, { 0.5f,-0.5f, 0.5f,  0, 0, 1, 1,1},
    { 0.5f, 0.5f, 0.5f,  0, 0, 1, 1,0}, {-0.5f, 0.5f, 0.5f,  0, 0, 1, 0,0},
    // -Z arka yuz
    { 0.5f,-0.5f,-0.5f,  0, 0,-1, 0,1}, {-0.5f,-0.5f,-0.5f,  0, 0,-1, 1,1},
    {-0.5f, 0.5f,-0.5f,  0, 0,-1, 1,0}, { 0.5f, 0.5f,-0.5f,  0, 0,-1, 0,0},
    // +X sag yuz
    { 0.5f,-0.5f, 0.5f,  1, 0, 0, 0,1}, { 0.5f,-0.5f,-0.5f,  1, 0, 0, 1,1},
    { 0.5f, 0.5f,-0.5f,  1, 0, 0, 1,0}, { 0.5f, 0.5f, 0.5f,  1, 0, 0, 0,0},
    // -X sol yuz
    {-0.5f,-0.5f,-0.5f, -1, 0, 0, 0,1}, {-0.5f,-0.5f, 0.5f, -1, 0, 0, 1,1},
    {-0.5f, 0.5f, 0.5f, -1, 0, 0, 1,0}, {-0.5f, 0.5f,-0.5f, -1, 0, 0, 0,0},
    // +Y ust yuz
    {-0.5f, 0.5f, 0.5f,  0, 1, 0, 0,1}, { 0.5f, 0.5f, 0.5f,  0, 1, 0, 1,1},
    { 0.5f, 0.5f,-0.5f,  0, 1, 0, 1,0}, {-0.5f, 0.5f,-0.5f,  0, 1, 0, 0,0},
    // -Y alt yuz
    {-0.5f,-0.5f,-0.5f,  0,-1, 0, 0,1}, { 0.5f,-0.5f,-0.5f,  0,-1, 0, 1,1},
    { 0.5f,-0.5f, 0.5f,  0,-1, 0, 1,0}, {-0.5f,-0.5f, 0.5f,  0,-1, 0, 0,0},
  };
  verts.assign(kVerts, kVerts + 24);
  idx.clear();
  idx.reserve(36);
  for (uint32_t f = 0; f < 6; ++f) {
    const uint32_t b = f * 4;
    idx.push_back(b + 0); idx.push_back(b + 1); idx.push_back(b + 2);
    idx.push_back(b + 0); idx.push_back(b + 2); idx.push_back(b + 3);
  }
}

void build_plane(uint32_t segs, std::vector<B5Vertex3D>& verts, std::vector<uint32_t>& idx) {
  segs = std::clamp(segs, 1u, 128u);
  verts.clear();
  idx.clear();
  for (uint32_t z = 0; z <= segs; ++z) {
    for (uint32_t x = 0; x <= segs; ++x) {
      const float u = static_cast<float>(x) / static_cast<float>(segs);
      const float v = static_cast<float>(z) / static_cast<float>(segs);
      verts.push_back({ u - 0.5f, 0.0f, v - 0.5f, 0.0f, 1.0f, 0.0f, u, v });
    }
  }
  const uint32_t row = segs + 1;
  for (uint32_t z = 0; z < segs; ++z) {
    for (uint32_t x = 0; x < segs; ++x) {
      const uint32_t i0 = z * row + x;
      idx.push_back(i0); idx.push_back(i0 + row); idx.push_back(i0 + 1);
      idx.push_back(i0 + 1); idx.push_back(i0 + row); idx.push_back(i0 + row + 1);
    }
  }
}

void build_sphere(uint32_t segs, std::vector<B5Vertex3D>& verts, std::vector<uint32_t>& idx) {
  segs = std::clamp(segs, 6u, 96u);
  const uint32_t rings = segs;
  verts.clear();
  idx.clear();
  for (uint32_t y = 0; y <= rings; ++y) {
    const float v = static_cast<float>(y) / static_cast<float>(rings);
    const float phi = v * kPi;
    for (uint32_t x = 0; x <= segs; ++x) {
      const float u = static_cast<float>(x) / static_cast<float>(segs);
      const float theta = u * 2.0f * kPi;
      const float nx = std::sin(phi) * std::cos(theta);
      const float ny = std::cos(phi);
      const float nz = std::sin(phi) * std::sin(theta);
      verts.push_back({ nx * 0.5f, ny * 0.5f, nz * 0.5f, nx, ny, nz, u, v });
    }
  }
  const uint32_t row = segs + 1;
  for (uint32_t y = 0; y < rings; ++y) {
    for (uint32_t x = 0; x < segs; ++x) {
      const uint32_t i0 = y * row + x;
      idx.push_back(i0); idx.push_back(i0 + row); idx.push_back(i0 + 1);
      idx.push_back(i0 + 1); idx.push_back(i0 + row); idx.push_back(i0 + row + 1);
    }
  }
}

void build_torus(uint32_t segs, std::vector<B5Vertex3D>& verts, std::vector<uint32_t>& idx) {
  segs = std::clamp(segs, 8u, 96u);
  const float R = 0.5f;
  const float r = 0.18f;
  verts.clear();
  idx.clear();
  for (uint32_t i = 0; i <= segs; ++i) {
    const float u = static_cast<float>(i) / static_cast<float>(segs);
    const float a = u * 2.0f * kPi;
    const float ca = std::cos(a), sa = std::sin(a);
    for (uint32_t j = 0; j <= segs; ++j) {
      const float v = static_cast<float>(j) / static_cast<float>(segs);
      const float b = v * 2.0f * kPi;
      const float cb = std::cos(b), sb = std::sin(b);
      const float px = (R + r * cb) * ca;
      const float py = r * sb;
      const float pz = (R + r * cb) * sa;
      const float nx = cb * ca;
      const float ny = sb;
      const float nz = cb * sa;
      verts.push_back({ px, py, pz, nx, ny, nz, u, v });
    }
  }
  const uint32_t row = segs + 1;
  for (uint32_t i = 0; i < segs; ++i) {
    for (uint32_t j = 0; j < segs; ++j) {
      const uint32_t i0 = i * row + j;
      idx.push_back(i0); idx.push_back(i0 + row); idx.push_back(i0 + 1);
      idx.push_back(i0 + 1); idx.push_back(i0 + row); idx.push_back(i0 + row + 1);
    }
  }
}

} // namespace

extern "C" {

B5_FW3D2D_API int32_t b5_fw_gen_mesh(int32_t kind, uint32_t segments,
                                     B5Vertex3D* out_verts, uint32_t vert_cap,
                                     uint32_t* out_indices, uint32_t idx_cap,
                                     B5MeshInfo* out_info) {
  if (!out_info) {
    return B5_ERR_INVALID_ARG;
  }
  std::vector<B5Vertex3D> verts;
  std::vector<uint32_t> idx;
  switch (kind) {
    case 0: build_cube(verts, idx); break;
    case 1: build_sphere(segments == 0 ? 16 : segments, verts, idx); break;
    case 2: build_plane(segments == 0 ? 4 : segments, verts, idx); break;
    case 3: build_torus(segments == 0 ? 16 : segments, verts, idx); break;
    default: return B5_ERR_INVALID_ARG;
  }
  out_info->vertex_count = static_cast<uint32_t>(verts.size());
  out_info->index_count  = static_cast<uint32_t>(idx.size());
  if (!out_verts && !out_indices) {
    return B5_OK; // Boyut sorgulama modu (size query)
  }
  if (!out_verts || !out_indices || vert_cap < verts.size() || idx_cap < idx.size()) {
    return B5_ERR_BUFFER_SMALL;
  }
  std::memcpy(out_verts, verts.data(), verts.size() * sizeof(B5Vertex3D));
  std::memcpy(out_indices, idx.data(), idx.size() * sizeof(uint32_t));
  return B5_OK;
}

B5_FW3D2D_API int32_t b5_fw_build_mvp(B5Vec3 eye, B5Vec3 target, B5Vec3 up,
                                      float fov_deg, float aspect, float znear, float zfar,
                                      float out_mvp16[16]) {
  if (!out_mvp16 || aspect <= 0.0f || znear <= 0.0f || zfar <= znear) {
    return B5_ERR_INVALID_ARG;
  }
  const glm::mat4 view = glm::lookAtRH(
      glm::vec3(eye.x, eye.y, eye.z),
      glm::vec3(target.x, target.y, target.z),
      glm::vec3(up.x, up.y, up.z));
  const glm::mat4 proj = glm::perspectiveRH_ZO(glm::radians(fov_deg), aspect, znear, zfar);
  const glm::mat4 mvp  = proj * view;
  std::memcpy(out_mvp16, glm::value_ptr(mvp), sizeof(float) * 16);
  return B5_OK;
}

B5_FW3D2D_API int32_t b5_fw_probe_d3d12(B5D3D12Info* out_info) {
  if (!out_info) {
    return B5_ERR_INVALID_ARG;
  }
  std::memset(out_info, 0, sizeof(*out_info));
  out_info->is_cuda_used = 0u; // RX 580: CUDA kesinlikle kullanilmaz.

  HMODULE h_d3d12 = LoadLibraryW(L"d3d12.dll");
  if (h_d3d12) {
    out_info->d3d12_loaded = 1u;
  }
  HMODULE h_core = LoadLibraryW(L"D3D12Core.dll");
  if (h_core) {
    out_info->d3d12_core_loaded = 1u;
  }
  HMODULE h_comp = LoadLibraryW(L"d3dcompiler_47.dll");
  if (h_comp) {
    out_info->d3dcompiler_loaded = 1u;
  }

  ComPtr<IDXGIFactory4> factory;
  if (SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) {
    ComPtr<IDXGIAdapter1> adapter;
    SIZE_T best_vram = 0;
    for (UINT i = 0; factory->EnumAdapters1(i, &adapter) != DXGI_ERROR_NOT_FOUND; ++i) {
      DXGI_ADAPTER_DESC1 desc{};
      if (SUCCEEDED(adapter->GetDesc1(&desc))) {
        if ((desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0) {
          adapter.Reset();
          continue;
        }
        if (desc.DedicatedVideoMemory > best_vram) {
          best_vram = desc.DedicatedVideoMemory;
          out_info->dedicated_vram_mb = static_cast<uint64_t>(desc.DedicatedVideoMemory / (1024ull * 1024ull));
          WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1,
                              out_info->adapter_name, static_cast<int>(sizeof(out_info->adapter_name)),
                              nullptr, nullptr);
          // D3D12 cihaz olusturma denemesi (RX 580 FL 12_0 veya 11_0)
          ComPtr<ID3D12Device> dev;
          if (SUCCEEDED(D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(&dev)))) {
            out_info->feature_level_hex = static_cast<uint32_t>(D3D_FEATURE_LEVEL_12_0);
          } else if (SUCCEEDED(D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&dev)))) {
            out_info->feature_level_hex = static_cast<uint32_t>(D3D_FEATURE_LEVEL_11_0);
          }
        }
      }
      adapter.Reset();
    }
  }

  if (h_comp) { FreeLibrary(h_comp); }
  if (h_core) { FreeLibrary(h_core); }
  if (h_d3d12) { FreeLibrary(h_d3d12); }

  return (out_info->d3d12_loaded && out_info->d3dcompiler_loaded) ? B5_OK : B5_ERR_RUNTIME;
}

B5_FW3D2D_API int32_t b5_fw_compile_hlsl(const char* hlsl_src, size_t src_len,
                                         const char* entry_point, const char* profile,
                                         uint8_t* out_dxbc, size_t dxbc_cap, size_t* out_dxbc_len,
                                         char* out_err, size_t err_cap) {
  if (!hlsl_src || src_len == 0 || !entry_point || !profile) {
    return B5_ERR_INVALID_ARG;
  }
  ComPtr<ID3DBlob> code_blob;
  ComPtr<ID3DBlob> err_blob;
  const HRESULT hr = D3DCompile(
      hlsl_src, src_len, "boost5_shader.hlsl",
      nullptr, nullptr, entry_point, profile,
      D3DCOMPILE_OPTIMIZATION_LEVEL2, 0,
      &code_blob, &err_blob);

  if (FAILED(hr)) {
    if (out_err && err_cap > 0 && err_blob) {
      const size_t n = std::min(err_blob->GetBufferSize(), err_cap - 1);
      std::memcpy(out_err, err_blob->GetBufferPointer(), n);
      out_err[n] = '\0';
    }
    return B5_ERR_FORMAT;
  }
  const size_t sz = code_blob->GetBufferSize();
  if (out_dxbc_len) {
    *out_dxbc_len = sz;
  }
  if (out_dxbc) {
    if (dxbc_cap < sz) {
      return B5_ERR_BUFFER_SMALL;
    }
    std::memcpy(out_dxbc, code_blob->GetBufferPointer(), sz);
  }
  return B5_OK;
}

B5_FW3D2D_API float b5_fw_ease_out_cubic(float t) {
  const float c = std::clamp(t, 0.0f, 1.0f);
  const float u = 1.0f - c;
  return 1.0f - (u * u * u);
}

B5_FW3D2D_API int32_t b5_fw_layout_split_h(B5Rect2D parent, float ratio, float gap,
                                           B5Rect2D* out_left, B5Rect2D* out_right) {
  if (!out_left || !out_right) {
    return B5_ERR_INVALID_ARG;
  }
  const float r = std::clamp(ratio, 0.05f, 0.95f);
  const float g = std::max(0.0f, gap);
  const float usable = std::max(0.0f, parent.w - g);
  const float lw = usable * r;
  *out_left  = { parent.x, parent.y, lw, parent.h };
  *out_right = { parent.x + lw + g, parent.y, usable - lw, parent.h };
  return B5_OK;
}

B5_FW3D2D_API int32_t b5_fw_layout_split_v(B5Rect2D parent, float ratio, float gap,
                                           B5Rect2D* out_top, B5Rect2D* out_bottom) {
  if (!out_top || !out_bottom) {
    return B5_ERR_INVALID_ARG;
  }
  const float r = std::clamp(ratio, 0.05f, 0.95f);
  const float g = std::max(0.0f, gap);
  const float usable = std::max(0.0f, parent.h - g);
  const float th = usable * r;
  *out_top    = { parent.x, parent.y, parent.w, th };
  *out_bottom = { parent.x, parent.y + th + g, parent.w, usable - th };
  return B5_OK;
}

} // extern "C"
