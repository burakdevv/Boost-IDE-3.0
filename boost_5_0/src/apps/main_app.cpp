/**
 * @file    main_app.cpp
 * @module  Apps.Main
 * @purpose Birincil Boost 5.0 konsol calisma zamani. --self-test modu tum cekirdek
 *          DLL-leri ve 4 adet .bib konteynerini dogrular ve calistirir.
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

namespace {

std::string path_to_utf8(const std::filesystem::path& p) {
  const std::wstring w = p.wstring();
  if (w.empty()) { return {}; }
  const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
  if (n <= 1) { return {}; }
  std::string s(static_cast<size_t>(n - 1), '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, s.data(), n, nullptr, nullptr);
  return s;
}

std::filesystem::path exe_dir() {
  wchar_t buf[MAX_PATH]{};
  GetModuleFileNameW(nullptr, buf, MAX_PATH);
  return std::filesystem::path(buf).parent_path();
}

void fiber_inc(void* p) {
  auto* v = static_cast<int*>(p);
  if (v) { *v += 1; }
}

int run_self_test() {
  int pass = 0, fail = 0;
  auto check = [&](const char* name, bool ok) {
    std::printf("[%s] %s\n", ok ? "PASS" : "FAIL", name);
    ok ? ++pass : ++fail;
  };

  check("boost.dll init + version", b5_boost_init() == B5_OK && std::strcmp(b5_boost_version(), "5.0.0") == 0);

  const int64_t leaks0 = b5_mem_leak_count();
  void* mem = b5_mem_alloc(256, 32);
  b5_mem_free(mem);
  check("memory.dll alloc/free/leak==0", mem != nullptr && b5_mem_leak_count() == leaks0);

  uint8_t kdf[32]{};
  const int32_t krc = b5_sec_pbkdf2_sha256(
      reinterpret_cast<const uint8_t*>("pass"), 4,
      reinterpret_cast<const uint8_t*>("salt"), 4, 1000, kdf, sizeof(kdf));
  check("boostsecurity.dll PBKDF2-HMAC-SHA256", krc == B5_OK);

  B5Arch32Desc d32{};
  check("32.dll compat desc", b5_arch32_get_desc(&d32) == B5_OK && d32.pointer_size == 4);

  B5CpuFeatures cpu{};
  check("64.dll CPUID AVX2 check", b5_arch64_detect_cpu(&cpu) == B5_OK && cpu.logical_threads >= 1);
  std::printf("       -> CPU: %s (%u threads, AVX2=%u, SSE4.2=%u)\n",
              cpu.brand, cpu.logical_threads, cpu.has_avx2, cpu.has_sse42);

  int c1 = 0, c2 = 0;
  void* ud[2] = { &c1, &c2 };
  const int32_t frc = b5_fiber_run_cooperative(2, fiber_inc, ud, 3);
  check("fiber.dll cooperative 2x3 steps", frc == B5_OK && c1 == 3 && c2 == 3);

  b5_langs_set("tr-TR");
  const bool tr = std::strcmp(b5_langs_tr("action.verify"), "Doğrula") == 0;
  b5_langs_set("en-EN");
  const bool en = std::strcmp(b5_langs_tr("action.verify"), "Verify") == 0;
  check("langs.dll tr-TR / en-EN", tr && en);

  B5PackConfig pcfg{};
  const int32_t prc = b5_packs_load_config(nullptr, &pcfg);
  check("packs.dll cli-wenitor.config load",
        prc == B5_OK && std::strstr(pcfg.supabase_url, "supabase.co") != nullptr);

  B5DynLibHandle dyn = b5_dllrun_load("boost.dll");
  char ver[32]{};
  const int32_t drc = b5_dllrun_call_cstr_void(dyn, "b5_boost_version", ver, sizeof(ver));
  b5_dllrun_unload(dyn);
  check("dllrun.dll dynamic invoke boost.dll", drc == B5_OK && std::strcmp(ver, "5.0.0") == 0);

  // 4 adet .bib dosyasini dogrula ve bibrun.dll VM uzerinde calistir
  const auto dir = exe_dir();
  static constexpr const char* kBibs[] = {
    "boost-3d.bib", "boost-2d.bib", "windows.bib", "boost.bib"
  };
  for (const char* name : kBibs) {
    const auto p = path_to_utf8(dir / name);
    B5VmResult vm{};
    const int32_t vrc = b5_bibrun_verify_and_run(p.c_str(), &vm);
    const bool ok = (vrc == B5_OK && vm.halted_cleanly == 1u && vm.show_count >= 1u);
    if (ok) {
      std::printf("       -> %s: \"%s\" (crc64=0x%016llx)\n",
                  name, vm.last_output, static_cast<unsigned long long>(vm.crc64));
    }
    check(name, ok);
  }

  b5_boost_shutdown();
  std::printf("\nmain.exe self-test summary: %d passed, %d failed\n", pass, fail);
  return fail == 0 ? 0 : 1;
}

} // namespace

int main(int argc, char** argv) {
  SetConsoleOutputCP(CP_UTF8);
  if (argc >= 2 && std::strcmp(argv[1], "--self-test") == 0) {
    return run_self_test();
  }
  std::printf("Boost %s Runtime Ready. Run with --self-test to verify core stack.\n", b5_boost_version());
  return 0;
}
