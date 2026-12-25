/**
 * @file    fiber_dll.cpp
 * @module  Core.Fiber
 * @purpose Windows Fiber (CreateFiber/SwitchToFiber) tabanli isbirlikci gorev yurutucu
 *          ve Ryzen 5 5600 uyumlu guvenli is parcacigi havuzu (thread pool) saglar.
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
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <queue>
#include <thread>
#include <vector>

namespace {

struct CoopState {
  LPVOID                 main_fiber = nullptr;
  std::vector<LPVOID>    fibers;
  size_t                 current = 0;
};

thread_local CoopState* tl_coop = nullptr;

struct CoopTask {
  B5FiberFn fn = nullptr;
  void*     user_data = nullptr;
  uint32_t  steps = 1;
};

VOID WINAPI fiber_trampoline(LPVOID param) {
  auto* task = static_cast<CoopTask*>(param);
  if (task && task->fn) {
    for (uint32_t s = 0; s < task->steps; ++s) {
      task->fn(task->user_data);
      b5_fiber_yield();
    }
  }
  if (tl_coop && tl_coop->main_fiber) {
    SwitchToFiber(tl_coop->main_fiber);
  }
}

struct PoolJob {
  B5FiberFn fn = nullptr;
  void*     user_data = nullptr;
};

} // namespace

struct B5FiberPool {
  std::vector<std::thread> workers;
  std::queue<PoolJob>      jobs;
  std::mutex               mtx;
  std::condition_variable  cv;
  std::condition_variable  cv_done;
  std::atomic<uint64_t>    completed{0};
  size_t                   in_flight = 0;
  bool                     stopping = false;
};

extern "C" {

B5_FIBER_API void b5_fiber_yield(void) {
  if (!tl_coop || !tl_coop->main_fiber) {
    return;
  }
  SwitchToFiber(tl_coop->main_fiber);
}

B5_FIBER_API int32_t b5_fiber_run_cooperative(uint32_t fiber_count,
                                              B5FiberFn fn,
                                              void** user_datas,
                                              uint32_t steps_per_fiber) {
  if (fiber_count == 0 || !fn || steps_per_fiber == 0) {
    return B5_ERR_INVALID_ARG;
  }
  bool converted_here = false;
  LPVOID main_fiber = nullptr;
  if (IsThreadAFiber()) {
    main_fiber = GetCurrentFiber();
  } else {
    main_fiber = ConvertThreadToFiber(nullptr);
    converted_here = (main_fiber != nullptr);
  }
  if (!main_fiber) {
    return B5_ERR_RUNTIME;
  }

  CoopState state;
  state.main_fiber = main_fiber;
  std::vector<CoopTask> tasks(fiber_count);
  state.fibers.reserve(fiber_count);

  for (uint32_t i = 0; i < fiber_count; ++i) {
    tasks[i].fn = fn;
    tasks[i].user_data = user_datas ? user_datas[i] : nullptr;
    tasks[i].steps = steps_per_fiber;
    LPVOID f = CreateFiber(0, fiber_trampoline, &tasks[i]);
    if (!f) {
      for (LPVOID prev : state.fibers) { DeleteFiber(prev); }
      if (converted_here) { ConvertFiberToThread(); }
      return B5_ERR_OUT_OF_MEMORY;
    }
    state.fibers.push_back(f);
  }

  tl_coop = &state;
  // Tum fiber-lari round-robin duzeninde adim adim yurut.
  for (uint32_t round = 0; round < steps_per_fiber; ++round) {
    for (uint32_t i = 0; i < fiber_count; ++i) {
      state.current = i;
      SwitchToFiber(state.fibers[i]);
    }
  }
  // Tamamlanma gecisi (final switch) ile fiber stack-lerini temizle.
  for (uint32_t i = 0; i < fiber_count; ++i) {
    state.current = i;
    SwitchToFiber(state.fibers[i]);
  }
  tl_coop = nullptr;

  for (LPVOID f : state.fibers) {
    DeleteFiber(f);
  }
  if (converted_here) {
    ConvertFiberToThread();
  }
  return B5_OK;
}

B5_FIBER_API B5FiberPoolHandle b5_fiber_pool_create(uint32_t worker_count) {
  // amd.txt kurali: OS/UI icin en az 2 izlek rezerve et (maks 10).
  const uint32_t logical = std::thread::hardware_concurrency();
  const uint32_t safe_max = (logical > 2u) ? (logical - 2u > 10u ? 10u : logical - 2u) : 1u;
  const uint32_t count = (worker_count == 0) ? safe_max : (worker_count > safe_max ? safe_max : worker_count);

  try {
    auto pool = std::make_unique<B5FiberPool>();
    pool->workers.reserve(count);
    for (uint32_t i = 0; i < count; ++i) {
      pool->workers.emplace_back([raw = pool.get()]() {
        for (;;) {
          PoolJob job;
          {
            std::unique_lock<std::mutex> lock(raw->mtx);
            raw->cv.wait(lock, [raw]() { return raw->stopping || !raw->jobs.empty(); });
            if (raw->stopping && raw->jobs.empty()) {
              return;
            }
            job = raw->jobs.front();
            raw->jobs.pop();
            raw->in_flight += 1;
          }
          if (job.fn) {
            job.fn(job.user_data);
          }
          raw->completed.fetch_add(1, std::memory_order_relaxed);
          {
            std::lock_guard<std::mutex> lock(raw->mtx);
            raw->in_flight -= 1;
            if (raw->jobs.empty() && raw->in_flight == 0) {
              raw->cv_done.notify_all();
            }
          }
        }
      });
    }
    return pool.release();
  } catch (...) {
    return nullptr;
  }
}

B5_FIBER_API int32_t b5_fiber_pool_submit(B5FiberPoolHandle pool, B5FiberFn fn, void* user_data) {
  if (!pool || !fn) {
    return B5_ERR_INVALID_ARG;
  }
  {
    std::lock_guard<std::mutex> lock(pool->mtx);
    if (pool->stopping) {
      return B5_ERR_RUNTIME;
    }
    pool->jobs.push({ fn, user_data });
  }
  pool->cv.notify_one();
  return B5_OK;
}

B5_FIBER_API void b5_fiber_pool_wait_all(B5FiberPoolHandle pool) {
  if (!pool) {
    return;
  }
  std::unique_lock<std::mutex> lock(pool->mtx);
  pool->cv_done.wait(lock, [pool]() { return pool->jobs.empty() && pool->in_flight == 0; });
}

B5_FIBER_API uint32_t b5_fiber_pool_workers(B5FiberPoolHandle pool) {
  return pool ? static_cast<uint32_t>(pool->workers.size()) : 0u;
}

B5_FIBER_API uint64_t b5_fiber_pool_completed_count(B5FiberPoolHandle pool) {
  return pool ? pool->completed.load(std::memory_order_relaxed) : 0ull;
}

B5_FIBER_API void b5_fiber_pool_destroy(B5FiberPoolHandle pool) {
  if (!pool) {
    return;
  }
  {
    std::lock_guard<std::mutex> lock(pool->mtx);
    pool->stopping = true;
  }
  pool->cv.notify_all();
  for (std::thread& t : pool->workers) {
    if (t.joinable()) {
      t.join();
    }
  }
  delete pool;
}

} // extern "C"
