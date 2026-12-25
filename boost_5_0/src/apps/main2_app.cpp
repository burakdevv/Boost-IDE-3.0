/**
 * @file    main2_app.cpp
 * @module  Apps.Main2
 * @purpose Ikincil 3B/2B/Fizik/Medya/Ag motor calistiricisi.
 *          --self-test modu RX 580 D3D12 + HLSL derleme, fizik raycast,
 *          stb_image, miniaudio/MF ve ag/wwwroot kontrollerini yurutur.
 */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "b5_api.h"

#include <cstdio>
#include <cstring>
#include <vector>

namespace {

// Minimal 1x1 kirmizi PNG bayt dizisi (stb_image gercek bellek cozme testi)
static constexpr uint8_t kTinyPng[] = {
  0x89,0x50,0x4E,0x47,0x0D,0x0A,0x1A,0x0A, 0x00,0x00,0x00,0x0D,0x49,0x48,0x44,0x52,
  0x00,0x00,0x00,0x01,0x00,0x00,0x00,0x01, 0x08,0x02,0x00,0x00,0x00,0x90,0x77,0x53,
  0xDE,0x00,0x00,0x00,0x0C,0x49,0x44,0x41, 0x54,0x08,0xD7,0x63,0xF8,0xCF,0xC0,0x00,
  0x00,0x03,0x01,0x01,0x00,0x18,0xDD,0x8D, 0xB0,0x00,0x00,0x00,0x00,0x49,0x45,0x4E,
  0x44,0xAE,0x42,0x60,0x82
};

int run_self_test() {
  int pass = 0, fail = 0;
  auto check = [&](const char* name, bool ok) {
    std::printf("[%s] %s\n", ok ? "PASS" : "FAIL", name);
    ok ? ++pass : ++fail;
  };

  // 1. boostide-physics.dll — gravity + raycast hit/miss on cube
  B5PhysWorldHandle world = b5_phys_create(-9.81f, 0.0f);
  const uint32_t cube_id = b5_phys_add_box(world, { 0.0f, 2.0f, 0.0f }, { 0.5f, 0.5f, 0.5f }, 1.0f, 0.5f, 0u);
  B5RayHit hit{}, miss{};
  b5_phys_raycast_world(world, { 0.0f, 2.0f, 5.0f }, { 0.0f, 0.0f, -1.0f }, &hit);
  b5_phys_raycast_world(world, { 10.0f, 2.0f, 5.0f }, { 0.0f, 0.0f, -1.0f }, &miss);
  b5_phys_step(world, 0.016f);
  B5RigidBody body{};
  b5_phys_get_body(world, cube_id, &body);
  b5_phys_destroy(world);
  check("boostide-physics.dll cube raycast hit/miss + gravity",
        hit.hit == 1u && hit.body_id == cube_id && miss.hit == 0u && body.position.y < 2.0f);

  // 2. 3d-frameworks-2d-frameworks.dll — mesh + glm MVP + D3D12 probe + HLSL compile
  B5MeshInfo minfo{};
  const int32_t mrc = b5_fw_gen_mesh(0, 0, nullptr, 0, nullptr, 0, &minfo);
  float mvp[16]{};
  const int32_t mvprc = b5_fw_build_mvp({ 0, 2, 5 }, { 0, 0, 0 }, { 0, 1, 0 }, 60.0f, 16.0f / 9.0f, 0.1f, 100.0f, mvp);
  B5D3D12Info d3d{};
  const int32_t drc = b5_fw_probe_d3d12(&d3d);
  std::printf("       -> D3D12 adapter: %s (VRAM=%llu MB, FL=0x%X, CUDA=%u)\n",
              d3d.adapter_name, static_cast<unsigned long long>(d3d.dedicated_vram_mb),
              d3d.feature_level_hex, d3d.is_cuda_used);

  static constexpr const char kHlsl[] =
      "float4 PSMain() : SV_TARGET { return float4(0.2, 0.5, 0.9, 1.0); }";
  std::vector<uint8_t> dxbc(16384);
  size_t dxbc_len = 0;
  char err[512]{};
  const int32_t hrc = b5_fw_compile_hlsl(kHlsl, sizeof(kHlsl) - 1, "PSMain", "ps_5_0",
                                         dxbc.data(), dxbc.size(), &dxbc_len, err, sizeof(err));
  check("3d-frameworks-2d-frameworks.dll mesh+MVP+D3D12+HLSL",
        mrc == B5_OK && minfo.vertex_count == 24 && mvprc == B5_OK &&
        drc == B5_OK && d3d.is_cuda_used == 0u && hrc == B5_OK && dxbc_len > 0);

  // 3. assets2d.dll — real PNG RGBA8 decode via stb_image
  B5ImageInfo img{};
  uint8_t* px = b5_img_decode_rgba8_mem(kTinyPng, sizeof(kTinyPng), &img);
  const bool img_ok = (px != nullptr && img.width == 1 && img.height == 1 && px[0] == 255 && px[3] == 255);
  b5_img_free(px);
  check("assets2d.dll stb_image RGBA8 decode (1x1 PNG)", img_ok);

  // 4. assetsvideo.dll — miniaudio + Media Foundation probe
  check("assetsvideo.dll miniaudio + Media Foundation probe", b5_media_self_probe() == B5_OK);

  // 5. http-https-wwwroot-ethernet-internet.dll — Winsock2 + DNS probe
  B5NetStatus ns{};
  const int32_t nrc = b5_net_probe(&ns);
  std::printf("       -> Net host=%s ip=%s adapter=%u internet=%u\n",
              ns.hostname, ns.local_ip, ns.has_adapter, ns.has_internet);
  check("http-https-wwwroot-ethernet-internet.dll probe", nrc == B5_OK && ns.winsock_ok == 1u);

  std::printf("\nmain2.exe self-test summary: %d passed, %d failed\n", pass, fail);
  return fail == 0 ? 0 : 1;
}

} // namespace

int main(int argc, char** argv) {
  SetConsoleOutputCP(CP_UTF8);
  if (argc >= 2 && std::strcmp(argv[1], "--self-test") == 0) {
    return run_self_test();
  }
  std::printf("Boost %s Engine Runner (3D/2D/Physics/Media). Run with --self-test.\n", b5_boost_version());
  return 0;
}
