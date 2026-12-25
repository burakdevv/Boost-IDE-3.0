/**
 * @file    ccr_main.cpp
 * @module  Apps.CCR
 * @purpose Boost 5.0 komut satiri calistiricisi (--self-test, --gen-bibs, --build,
 *          --fetch-packs, --check-update).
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
#include <filesystem>
#include <string>
#include <vector>

namespace {

std::filesystem::path utf8_to_path(const char* s) {
  if (!s || !*s) { return {}; }
  const int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
  if (n <= 1) { return {}; }
  std::wstring w(static_cast<size_t>(n - 1), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s, -1, w.data(), n);
  return std::filesystem::path(w);
}

std::string path_to_utf8(const std::filesystem::path& p) {
  const std::wstring w = p.wstring();
  if (w.empty()) { return {}; }
  const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
  if (n <= 1) { return {}; }
  std::string s(static_cast<size_t>(n - 1), '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, s.data(), n, nullptr, nullptr);
  return s;
}

void push_u16(std::vector<uint8_t>& b, uint16_t v) {
  b.push_back(static_cast<uint8_t>(v & 0xFF));
  b.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
}

void push_i64(std::vector<uint8_t>& b, int64_t v) {
  for (int i = 0; i < 8; ++i) {
    b.push_back(static_cast<uint8_t>((static_cast<uint64_t>(v) >> (i * 8)) & 0xFF));
  }
}

std::vector<uint8_t> build_demo_bytecode(const char* banner, int64_t a, int64_t b) {
  std::vector<uint8_t> bc;
  // SET r0, a ; SET r1, b ; ADD r2, r0, r1 ; SHOW banner ; HALT
  bc.push_back(static_cast<uint8_t>(B5_OP_SET)); bc.push_back(0); push_i64(bc, a);
  bc.push_back(static_cast<uint8_t>(B5_OP_SET)); bc.push_back(1); push_i64(bc, b);
  bc.push_back(static_cast<uint8_t>(B5_OP_ADD)); bc.push_back(2); bc.push_back(0); bc.push_back(1);
  bc.push_back(static_cast<uint8_t>(B5_OP_SHOW));
  const size_t slen = std::strlen(banner);
  push_u16(bc, static_cast<uint16_t>(slen));
  bc.insert(bc.end(), banner, banner + slen);
  bc.push_back(static_cast<uint8_t>(B5_OP_HALT));
  return bc;
}

int gen_bibs(const std::string& out_dir_str) {
  const auto out_dir = utf8_to_path(out_dir_str.c_str());
  std::error_code ec;
  std::filesystem::create_directories(out_dir, ec);

  struct BibSpec {
    const char* file;
    const char* name;
    const char* banner;
    const char* meta;
    int64_t     a;
    int64_t     b;
  };

  static constexpr BibSpec kSpecs[] = {
    { "boost-3d.bib", "boost-3d", "BOOST-3D RX580 D3D12 READY",
      "module=boost-3d\napi=d3d12,glm\nfeatures=cube,sphere,plane,torus,mvp,hlsl\n", 12, 24 },
    { "boost-2d.bib", "boost-2d", "BOOST-2D LAYOUT READY",
      "module=boost-2d\napi=stb_image,layout\nfeatures=split,ease_out_cubic,rgba8\n", 8, 16 },
    { "windows.bib",  "windows",  "WINDOWS 11 x64 WIN32 READY",
      "module=windows\napi=win32,bcrypt,winhttp,fiber\narch=x64-avx2\n", 11, 64 },
    { "boost.bib",    "boost",    "BOOST 5.0 CORE READY",
      "module=boost\nversion=5.0.0\nruntime=bibrun,dllrun,memory,security\n", 5, 0 }
  };

  int failures = 0;
  for (const auto& s : kSpecs) {
    const auto path = path_to_utf8(out_dir / s.file);
    const auto bc = build_demo_bytecode(s.banner, s.a, s.b);
    const int32_t wrc = b5_bib_write_file(path.c_str(), s.name, bc.data(), bc.size(),
                                          s.meta, std::strlen(s.meta));
    B5BibHeaderInfo info{};
    const int32_t vrc = b5_bib_verify_file(path.c_str(), &info);
    if (wrc == B5_OK && vrc == B5_OK && info.verified == 1u) {
      std::printf("[OK] %s  crc64=0x%016llx  sha256=%.16s...  bytes=%llu\n",
                  s.file,
                  static_cast<unsigned long long>(info.crc64),
                  info.sha256_hex,
                  static_cast<unsigned long long>(info.payload_size));
    } else {
      std::printf("[FAIL] %s  wrc=%d vrc=%d\n", s.file, wrc, vrc);
      ++failures;
    }
  }
  return failures == 0 ? 0 : 1;
}

int run_self_test() {
  int pass = 0, fail = 0;
  auto check = [&](const char* name, bool cond) {
    std::printf("[%s] %s\n", cond ? "PASS" : "FAIL", name);
    cond ? ++pass : ++fail;
  };

  // 1. Version & core
  check("boost.version == 5.0.0", std::strcmp(b5_boost_version(), "5.0.0") == 0);

  // 2. Memory arena + pool + leak check
  const int64_t leaks_before = b5_mem_leak_count();
  B5ArenaHandle arena = b5_arena_create(4096);
  void* p = b5_arena_alloc(arena, 128, 32);
  b5_arena_destroy(arena);
  B5PoolHandle pool = b5_pool_create(64, 8);
  uint32_t idx = 0;
  void* s = b5_pool_alloc(pool, &idx);
  const int32_t frc = b5_pool_free(pool, idx);
  b5_pool_destroy(pool);
  check("memory arena/pool/zero-leak", p && s && frc == B5_OK && b5_mem_leak_count() == leaks_before);

  // 3. 32.dll & 64.dll
  B5Arch32Desc d32{};
  const uint32_t crc32 = b5_arch32_crc32(reinterpret_cast<const uint8_t*>("123456789"), 9);
  check("32.dll desc + CRC32(123456789)==0xCBF43926",
        b5_arch32_get_desc(&d32) == B5_OK && crc32 == 0xCBF43926u);

  B5CpuFeatures cpu{};
  const uint64_t crc64 = b5_arch64_crc64_ecma(reinterpret_cast<const uint8_t*>("123456789"), 9);
  float va[8]{ 1,2,3,4,5,6,7,8 }, vb[8]{ 8,7,6,5,4,3,2,1 }, vo[8]{};
  b5_arch64_vec_add_f32(va, vb, vo, 8);
  check("64.dll CPUID + AVX2 vec_add + CRC64",
        b5_arch64_detect_cpu(&cpu) == B5_OK && crc64 != 0 && vo[0] == 9.0f && vo[7] == 9.0f);

  // 4. boostsecurity.dll
  char hex[65]{};
  b5_sec_sha256_hex(reinterpret_cast<const uint8_t*>("abc"), 3, hex);
  const bool sha_ok = std::strcmp(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad") == 0;
  uint8_t mac[32]{}, rnd[16]{};
  const int32_t hrc = b5_sec_hmac_sha256(reinterpret_cast<const uint8_t*>("k"), 1,
                                         reinterpret_cast<const uint8_t*>("m"), 1, mac);
  const int32_t rrc = b5_sec_csprng(rnd, sizeof(rnd));
  check("boostsecurity.dll SHA-256 + HMAC + CSPRNG", sha_ok && hrc == B5_OK && rrc == B5_OK);

  // 5. codesboost.dll + compiler.dll + machinecompile.dll
  const char* sample = "task main\npanel root\nset x = 42\nshow \"Merhaba\"\n";
  B5SyntaxToken toks[64]{};
  B5OutlineSymbol syms[16]{};
  const int32_t tn = b5_codes_tokenize(sample, std::strlen(sample), toks, 64);
  const int32_t sn = b5_codes_extract_outline(sample, std::strlen(sample), syms, 16);
  char ir[1024]{}, cpp[2048]{};
  size_t ir_len = 0, cpp_len = 0;
  const int32_t irc = b5_comp_emit_ir(sample, std::strlen(sample), ir, sizeof(ir), &ir_len);
  const int32_t crc = b5_comp_transpile_cpp20(sample, std::strlen(sample), "demo", cpp, sizeof(cpp), &cpp_len);
  check("codesboost + compiler (tokenize, outline, IR, C++20)",
        tn > 4 && sn >= 2 && irc == B5_OK && crc == B5_OK);

  char bits[256]{};
  uint8_t dec[32]{};
  size_t blen = 0, dlen = 0;
  const char* msg = "BOOST5";
  const int32_t erc = b5_mc_encode_zero_unit(reinterpret_cast<const uint8_t*>(msg), 6, bits, sizeof(bits), &blen);
  const int32_t drc = b5_mc_decode_zero_unit(bits, blen, dec, sizeof(dec), &dlen);
  check("machinecompile Zero-Unit round-trip", erc == B5_OK && drc == B5_OK && dlen == 6 && std::memcmp(dec, msg, 6) == 0);

  // 6. sdk verify stack (compiler, zero-unit, bcfmlzu, cmd-runner)
  B5SdkStackReport rep{};
  const int32_t sdk_rc = b5_sdk_verify_stack(&rep);
  std::printf("       -> %s\n", rep.summary);
  check("cmd-runner-sdk verify_stack", sdk_rc == B5_OK);

  // 7. i18n langs switcher
  b5_langs_set("tr-TR");
  const bool tr_ok = std::strcmp(b5_langs_tr("menu.file"), "Dosya") == 0;
  b5_langs_set("en-EN");
  const bool en_ok = std::strcmp(b5_langs_tr("menu.file"), "File") == 0;
  b5_langs_set("tr-TR");
  check("langs.dll dynamic tr-TR <-> en-EN", tr_ok && en_ok);

  // 8. PE64 EXE/DLL emit & verify in temp dir
  const auto tmp = std::filesystem::temp_directory_path();
  const auto test_exe = path_to_utf8(tmp / "b5_test_emit.exe");
  const auto test_dll = path_to_utf8(tmp / "b5_test_emit.dll");
  B5Pe64Check chk_e{}, chk_d{};
  const bool exe_ok = (b5_exe_emit_pe64(test_exe.c_str(), 0, 3) == B5_OK) &&
                      (b5_exe_verify_pe64(test_exe.c_str(), &chk_e) == B5_OK) && chk_e.is_valid_pe64;
  const bool dll_ok = (b5_dll_emit_pe64(test_dll.c_str(), "b5_test.dll", "b5_entry") == B5_OK) &&
                      (b5_dll_verify_pe64(test_dll.c_str(), &chk_d) == B5_OK) && chk_d.is_dll;
  std::error_code ec;
  std::filesystem::remove(tmp / "b5_test_emit.exe", ec);
  std::filesystem::remove(tmp / "b5_test_emit.dll", ec);
  check("exe.dll & dll.dll PE64 emit + verify", exe_ok && dll_ok);

  // 9. VM exec test
  const auto bc = build_demo_bytecode("VM_OK", 19, 23);
  B5VmResult vm{};
  const int32_t vrc = b5_bibrun_exec_buffer(bc.data(), bc.size(), &vm);
  check("bibrun.dll VM (SET/ADD/SHOW/HALT -> r2=42)",
        vrc == B5_OK && vm.halted_cleanly && vm.regs[2] == 42 && std::strcmp(vm.last_output, "VM_OK") == 0);

  // 10. Runtime orchestrator
  b5_runtime_start();
  B5RuntimeStatus rs{};
  b5_runtime_status(&rs);
  b5_runtime_stop();
  check("boostrun.dll unified status",
        rs.core_ok && rs.memory_ok && rs.security_ok && rs.bibrun_ok && rs.dllrun_ok && rs.fiber_ok);

  std::printf("\nccr self-test summary: %d passed, %d failed\n", pass, fail);
  return fail == 0 ? 0 : 1;
}

int fetch_packs() {
  std::vector<char> buf(256 * 1024, '\0');
  int32_t status = 0;
  const int32_t rc = b5_packs_fetch_libraries(nullptr, buf.data(), buf.size(), &status);
  std::printf("HTTP %d (rc=%d)\n%s\n", status, rc, buf.data());
  return (rc == B5_OK && status == 200) ? 0 : 1;
}

int check_update() {
  std::vector<char> buf(64 * 1024, '\0');
  char ver[64]{};
  int32_t status = 0;
  const int32_t rc = b5_packs_check_update(nullptr, buf.data(), buf.size(), ver, sizeof(ver), &status);
  std::printf("HTTP %d (rc=%d) version=%s\n%s\n", status, rc, ver, buf.data());
  return (rc == B5_OK && status == 200) ? 0 : 1;
}

} // namespace

int main(int argc, char** argv) {
  SetConsoleOutputCP(CP_UTF8);
  if (argc < 2) {
    std::printf("Boost 5.0 CCR CLI\n"
                "  --self-test\n"
                "  --gen-bibs <out_dir>\n"
                "  --build <file.bst> <exe|dll|bib>\n"
                "  --fetch-packs\n"
                "  --check-update\n");
    return 0;
  }

  const std::string cmd = argv[1];
  if (cmd == "--self-test") {
    return run_self_test();
  }
  if (cmd == "--gen-bibs") {
    const std::string dir = (argc >= 3) ? argv[2] : ".";
    return gen_bibs(dir);
  }
  if (cmd == "--build" && argc >= 4) {
    const std::string src = argv[2];
    const std::string kind = argv[3];
    const auto stem = path_to_utf8(utf8_to_path(src.c_str()).replace_extension(""));
    int32_t rc = B5_ERR_INVALID_ARG;
    if (kind == "bib") { rc = b5_sdk_build_bib(src.c_str(), (stem + ".bib").c_str()); }
    else if (kind == "exe") { rc = b5_sdk_build_exe(src.c_str(), (stem + ".exe").c_str()); }
    else if (kind == "dll") { rc = b5_sdk_build_dll(src.c_str(), (stem + ".dll").c_str()); }
    std::printf("build %s -> %s : rc=%d\n", src.c_str(), kind.c_str(), rc);
    return rc == B5_OK ? 0 : 1;
  }
  if (cmd == "--fetch-packs") {
    return fetch_packs();
  }
  if (cmd == "--check-update") {
    return check_update();
  }
  std::fprintf(stderr, "Unknown argument: %s\n", cmd.c_str());
  return 2;
}
