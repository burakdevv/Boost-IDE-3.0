/**
 * @file    memory_dll.cpp
 * @module  Core.Memory
 * @purpose Arena ayirici (arena allocator), sabit boyutlu yuva havuzu (fixed-slot pool)
 *          ve atomik canli bayt/sizinti sayaci (atomic live-bytes & leak counter) saglar.
 * @note    Sahiplik: Her tutamac (handle) kendi tamponunun sahibidir; b5_*_destroy ile kapatilir.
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
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <malloc.h>
#include <memory>
#include <mutex>
#include <vector>

namespace {

// Tum DLL icindeki genel bellek istatistikleri atomik olarak tutulur (thread-safe).
std::atomic<uint64_t> g_live_bytes{0};
std::atomic<uint64_t> g_peak_bytes{0};
std::atomic<uint64_t> g_total_allocs{0};
std::atomic<uint64_t> g_total_frees{0};
std::atomic<int64_t>  g_live_allocs{0};

constexpr uint64_t kAllocMagic = 0xB550A110C5ECBEEFULL;

struct AllocHeader {
  uint64_t magic;
  size_t   size;
  size_t   alignment;
  void*    raw_ptr;
};

void record_alloc(size_t bytes) noexcept {
  const uint64_t live = g_live_bytes.fetch_add(bytes, std::memory_order_relaxed) + bytes;
  uint64_t peak = g_peak_bytes.load(std::memory_order_relaxed);
  // Tepe degeri kilit kullanmadan CAS dongusuyle guncelle.
  while (live > peak && !g_peak_bytes.compare_exchange_weak(
      peak, live, std::memory_order_relaxed, std::memory_order_relaxed)) {}
  g_total_allocs.fetch_add(1, std::memory_order_relaxed);
  g_live_allocs.fetch_add(1, std::memory_order_relaxed);
}

void record_free(size_t bytes) noexcept {
  g_live_bytes.fetch_sub(bytes, std::memory_order_relaxed);
  g_total_frees.fetch_add(1, std::memory_order_relaxed);
  g_live_allocs.fetch_sub(1, std::memory_order_relaxed);
}

size_t normalize_alignment(size_t alignment) noexcept {
  if (alignment < alignof(std::max_align_t)) {
    alignment = alignof(std::max_align_t);
  }
  // Hizalama degeri 2'nin kuvveti degilse yukari yuvarla.
  size_t p = 1;
  while (p < alignment && p <= (SIZE_MAX >> 1)) {
    p <<= 1;
  }
  return p;
}

size_t align_up_size(size_t value, size_t alignment) noexcept {
  return (value + alignment - 1) & ~(alignment - 1);
}

} // namespace

/**
 * @brief Dogrusal arena ayirici (linear arena allocator).
 *        Sahiplik: Tampon std::vector ile yonetilir; harici muteks is parcacigi guvenligi saglar.
 */
struct B5Arena {
  std::vector<uint8_t> storage;
  size_t               offset = 0;
  std::mutex           mtx;
};

/**
 * @brief Sabit boyutlu nesneler icin O(1) serbest listeli (free-list) bellek havuzu.
 */
struct B5Pool {
  std::vector<uint8_t>  storage;
  std::vector<uint32_t> next_free;
  std::vector<uint8_t>  in_use;
  size_t                slot_stride = 0;
  uint32_t              capacity = 0;
  uint32_t              used = 0;
  uint32_t              free_head = UINT32_MAX;
  std::mutex            mtx;
};

extern "C" {

B5_MEMORY_API B5ArenaHandle b5_arena_create(size_t capacity_bytes) {
  if (capacity_bytes == 0) {
    return nullptr;
  }
  try {
    auto arena = std::make_unique<B5Arena>();
    arena->storage.resize(capacity_bytes, 0);
    record_alloc(capacity_bytes);
    return arena.release();
  } catch (...) {
    return nullptr;
  }
}

B5_MEMORY_API void* b5_arena_alloc(B5ArenaHandle arena, size_t size, size_t alignment) {
  if (!arena || size == 0) {
    return nullptr;
  }
  const size_t align = normalize_alignment(alignment);
  std::lock_guard<std::mutex> lock(arena->mtx);
  const uintptr_t base = reinterpret_cast<uintptr_t>(arena->storage.data());
  const uintptr_t cur  = base + arena->offset;
  const uintptr_t aligned = (cur + align - 1) & ~(static_cast<uintptr_t>(align) - 1);
  const size_t padding = static_cast<size_t>(aligned - cur);
  if (padding > arena->storage.size() - arena->offset) {
    return nullptr;
  }
  if (size > arena->storage.size() - arena->offset - padding) {
    return nullptr;
  }
  arena->offset += padding + size;
  return reinterpret_cast<void*>(aligned);
}

B5_MEMORY_API void b5_arena_reset(B5ArenaHandle arena) {
  if (!arena) {
    return;
  }
  std::lock_guard<std::mutex> lock(arena->mtx);
  arena->offset = 0;
}

B5_MEMORY_API size_t b5_arena_used(B5ArenaHandle arena) {
  if (!arena) {
    return 0;
  }
  std::lock_guard<std::mutex> lock(arena->mtx);
  return arena->offset;
}

B5_MEMORY_API size_t b5_arena_capacity(B5ArenaHandle arena) {
  if (!arena) {
    return 0;
  }
  return arena->storage.size();
}

B5_MEMORY_API void b5_arena_destroy(B5ArenaHandle arena) {
  if (!arena) {
    return;
  }
  record_free(arena->storage.size());
  delete arena;
}

B5_MEMORY_API B5PoolHandle b5_pool_create(size_t slot_size, uint32_t slot_count) {
  if (slot_size == 0 || slot_count == 0) {
    return nullptr;
  }
  try {
    const size_t stride = align_up_size(slot_size, alignof(std::max_align_t));
    if (stride > SIZE_MAX / slot_count) {
      return nullptr;
    }
    const size_t total = stride * slot_count;
    auto pool = std::make_unique<B5Pool>();
    pool->slot_stride = stride;
    pool->capacity = slot_count;
    pool->storage.resize(total, 0);
    pool->next_free.resize(slot_count);
    pool->in_use.resize(slot_count, 0);
    // Serbest liste indisi O(1) tahsis ve iyi cache yerelligi (cache locality) saglar.
    for (uint32_t i = 0; i + 1 < slot_count; ++i) {
      pool->next_free[i] = i + 1;
    }
    pool->next_free[slot_count - 1] = UINT32_MAX;
    pool->free_head = 0;
    record_alloc(total);
    return pool.release();
  } catch (...) {
    return nullptr;
  }
}

B5_MEMORY_API void* b5_pool_alloc(B5PoolHandle pool, uint32_t* out_index) {
  if (!pool) {
    return nullptr;
  }
  std::lock_guard<std::mutex> lock(pool->mtx);
  if (pool->free_head == UINT32_MAX) {
    return nullptr;
  }
  const uint32_t idx = pool->free_head;
  pool->free_head = pool->next_free[idx];
  pool->in_use[idx] = 1;
  pool->used += 1;
  if (out_index) {
    *out_index = idx;
  }
  return pool->storage.data() + (static_cast<size_t>(idx) * pool->slot_stride);
}

B5_MEMORY_API int32_t b5_pool_free(B5PoolHandle pool, uint32_t index) {
  if (!pool || index >= pool->capacity) {
    return B5_ERR_INVALID_ARG;
  }
  std::lock_guard<std::mutex> lock(pool->mtx);
  // Cift serbest birakma (double-free) girisimini yakala ve reddet.
  if (pool->in_use[index] == 0) {
    return B5_ERR_INVALID_ARG;
  }
  pool->in_use[index] = 0;
  pool->next_free[index] = pool->free_head;
  pool->free_head = index;
  pool->used -= 1;
  return B5_OK;
}

B5_MEMORY_API uint32_t b5_pool_used_count(B5PoolHandle pool) {
  if (!pool) {
    return 0;
  }
  std::lock_guard<std::mutex> lock(pool->mtx);
  return pool->used;
}

B5_MEMORY_API uint32_t b5_pool_capacity(B5PoolHandle pool) {
  return pool ? pool->capacity : 0;
}

B5_MEMORY_API void b5_pool_destroy(B5PoolHandle pool) {
  if (!pool) {
    return;
  }
  record_free(pool->storage.size());
  delete pool;
}

B5_MEMORY_API void* b5_mem_alloc(size_t size, size_t alignment) {
  if (size == 0) {
    return nullptr;
  }
  const size_t align = normalize_alignment(alignment);
  const size_t header_room = sizeof(AllocHeader) + align;
  if (size > SIZE_MAX - header_room) {
    return nullptr;
  }
  void* raw = std::malloc(size + header_room);
  if (!raw) {
    return nullptr;
  }
  const uintptr_t after_header = reinterpret_cast<uintptr_t>(raw) + sizeof(AllocHeader);
  const uintptr_t user_addr = (after_header + align - 1) & ~(static_cast<uintptr_t>(align) - 1);
  auto* hdr = reinterpret_cast<AllocHeader*>(user_addr - sizeof(AllocHeader));
  hdr->magic = kAllocMagic;
  hdr->size = size;
  hdr->alignment = align;
  hdr->raw_ptr = raw;
  record_alloc(size);
  return reinterpret_cast<void*>(user_addr);
}

B5_MEMORY_API void b5_mem_free(void* ptr) {
  if (!ptr) {
    return;
  }
  auto* hdr = reinterpret_cast<AllocHeader*>(reinterpret_cast<uintptr_t>(ptr) - sizeof(AllocHeader));
  if (hdr->magic != kAllocMagic) {
    return;
  }
  const size_t sz = hdr->size;
  void* raw = hdr->raw_ptr;
  hdr->magic = 0;
  record_free(sz);
  std::free(raw);
}

B5_MEMORY_API void b5_mem_get_stats(B5MemoryStats* out_stats) {
  if (!out_stats) {
    return;
  }
  out_stats->live_bytes   = g_live_bytes.load(std::memory_order_relaxed);
  out_stats->peak_bytes   = g_peak_bytes.load(std::memory_order_relaxed);
  out_stats->total_allocs = g_total_allocs.load(std::memory_order_relaxed);
  out_stats->total_frees  = g_total_frees.load(std::memory_order_relaxed);
  out_stats->live_allocs  = g_live_allocs.load(std::memory_order_relaxed);
}

B5_MEMORY_API int64_t b5_mem_leak_count(void) {
  return g_live_allocs.load(std::memory_order_relaxed);
}

} // extern "C"
