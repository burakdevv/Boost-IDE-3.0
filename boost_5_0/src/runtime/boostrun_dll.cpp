/**
 * @file    boostrun_dll.cpp
 * @module  Runtime.BoostRun
 * @purpose boost.dll, memory.dll, boostsecurity.dll, bibrun.dll, dllrun.dll ve fiber.dll
 *          bilesenlerini tek bir birlesik calisma zamaninda (runtime orchestrator) toplar.
 */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "b5_api.h"

#include <atomic>
#include <cstring>

namespace {

std::atomic<bool> g_started{false};

void noop_fiber(void* p) {
  auto* counter = static_cast<int32_t*>(p);
  if (counter) { *counter += 1; }
}

} // namespace

extern "C" {

B5_BOOSTRUN_API int32_t b5_runtime_start(void) {
  const int32_t rc = b5_boost_init();
  if (rc != B5_OK) {
    return rc;
  }
  g_started.store(true, std::memory_order_release);
  return B5_OK;
}

B5_BOOSTRUN_API int32_t b5_runtime_status(B5RuntimeStatus* out_status) {
  if (!out_status) {
    return B5_ERR_INVALID_ARG;
  }
  std::memset(out_status, 0, sizeof(*out_status));
  out_status->initialized = g_started.load(std::memory_order_acquire) ? 1u : 0u;
  std::strncpy(out_status->version, b5_boost_version(), sizeof(out_status->version) - 1);
  out_status->core_ok = (std::strcmp(out_status->version, B5_VERSION_STRING) == 0) ? 1u : 0u;

  // Bellek testi
  B5ArenaHandle a = b5_arena_create(256);
  if (a && b5_arena_alloc(a, 32, 16) != nullptr) {
    out_status->memory_ok = 1u;
  }
  b5_arena_destroy(a);
  out_status->live_leaks = b5_mem_leak_count();

  // Guvenlik testi
  char hex[65]{};
  out_status->security_ok = (b5_sec_sha256_hex(reinterpret_cast<const uint8_t*>("b5"), 2, hex) == B5_OK) ? 1u : 0u;

  // VM testi
  const uint8_t bc[1] = { static_cast<uint8_t>(B5_OP_HALT) };
  B5VmResult vm{};
  out_status->bibrun_ok = (b5_bibrun_exec_buffer(bc, 1, &vm) == B5_OK && vm.halted_cleanly == 1u) ? 1u : 0u;

  // Dinamik DLL testi
  B5DynLibHandle self = b5_dllrun_load("boost.dll");
  if (self && b5_dllrun_sym(self, "b5_boost_version") != nullptr) {
    out_status->dllrun_ok = 1u;
  }
  b5_dllrun_unload(self);

  // Fiber testi
  int32_t fc = 0;
  void* ptrs[1] = { &fc };
  if (b5_fiber_run_cooperative(1, noop_fiber, ptrs, 1) == B5_OK && fc == 1) {
    out_status->fiber_ok = 1u;
  }

  return B5_OK;
}

B5_BOOSTRUN_API int32_t b5_runtime_run_bib(const char* bib_path_utf8, B5VmResult* out_res) {
  return b5_bibrun_verify_and_run(bib_path_utf8, out_res);
}

B5_BOOSTRUN_API int32_t b5_runtime_stop(void) {
  b5_boost_shutdown();
  g_started.store(false, std::memory_order_release);
  return B5_OK;
}

} // extern "C"
