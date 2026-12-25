/**
 * @file    arena_allocator.cpp
 * @module  Boost.Memory (_mym.dll)
 * @purpose Büyüyebilir (growable) doğrusal Arena Allocator ve süreç geneli (process-wide)
 *          atomik aktif bellek/sızıntı sayaçlarının C-ABI gerçekleştirimidir.
 *          Kritik bağımlılıklar: boost_mym.h, <atomic>, <cstddef>, <cstdint>, <cstdlib>, <cstring>.
 */
#include "boost_mym.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace {

/// @brief Başlangıç blok boyutu belirtilmediğinde (0) kullanılan 64 KB varsayılan blok.
constexpr size_t kDefaultBlockBytes = 64u * 1024u;

/// @brief Varsayılan 16 bayt hizalama (SIMD/SSE doğal sınırı; 32 bayt AVX2 için alloc_aligned kullanılır).
constexpr size_t kDefaultAlignment = 16u;

/**
 * @brief Süreç genelindeki tüm arenaları izleyen atomik sızıntı ve tepe bellek (peak) sayaçları.
 * @note  Sahiplik: Modül yaşam döngüsüne bağlı tekil (singleton) sayaç yapısıdır.
 *        İş parçacığı güvenliği (thread-safety): Tüm alanlar kilitsiz (lock-free) std::atomic'tir.
 */
struct GlobalMemoryCounters {
    std::atomic<uint64_t> active_arenas{0u};
    std::atomic<uint64_t> total_arenas_created{0u};
    std::atomic<uint64_t> total_arenas_destroyed{0u};
    std::atomic<uint64_t> active_bytes_allocated{0u};
    std::atomic<uint64_t> peak_bytes_allocated{0u};
    std::atomic<uint64_t> total_alloc_calls{0u};

    /**
     * @brief Tepe bellek (peak) sayacını kilitsiz CAS (compare-exchange) döngüsüyle günceller.
     * @param current_bytes Güncel toplam aktif tahsis miktarı (bayt).
     */
    void UpdatePeak(uint64_t current_bytes) noexcept {
        uint64_t observed = peak_bytes_allocated.load(std::memory_order_relaxed);
        // Mutex kilidi almadan çoklu izlekli yarışlarda en yüksek değeri korumak için CAS seçilir.
        while (current_bytes > observed &&
               !peak_bytes_allocated.compare_exchange_weak(
                   observed, current_bytes, std::memory_order_relaxed)) {
        }
    }
};

GlobalMemoryCounters g_counters{};

/**
 * @brief Arena zincirindeki tek bir bitişik işletim sistemi bellek bloğu.
 * @note  Sahiplik: Bağlı liste halinde BoostArena'ya aittir; boost_arena_destroy() ile
 *        deterministik olarak std::free edilir.
 */
struct ArenaBlock {
    ArenaBlock* next;
    size_t capacity;
    size_t used;
    uint8_t* data;
};

/**
 * @brief  Belirtilen kapasitede tek seferde başlık+veri bitişik bloğu ayırır.
 * @param  capacity Bloğun veri taşıma kapasitesi (bayt, > 0 olmalıdır).
 * @return Yeni ArenaBlock işaretçisi; geçersiz boyut veya bellek yetersizliğinde nullptr.
 */
ArenaBlock* AllocateBlock(size_t capacity) noexcept {
    // Başlık + veri tamponunu tek malloc çağrısında birleştirmek önbellek yerelliğini (cache locality) artırır.
    if (capacity == 0u || capacity > (SIZE_MAX - sizeof(ArenaBlock) - kDefaultAlignment)) {
        return nullptr;
    }

    const size_t total_size = sizeof(ArenaBlock) + kDefaultAlignment + capacity;
    void* raw = std::malloc(total_size);
    if (raw == nullptr) {
        return nullptr;
    }

    auto* block = static_cast<ArenaBlock*>(raw);
    const uintptr_t data_start = reinterpret_cast<uintptr_t>(block + 1);
    const uintptr_t aligned_data = (data_start + (kDefaultAlignment - 1u)) & ~(kDefaultAlignment - 1u);

    block->next = nullptr;
    block->capacity = capacity;
    block->used = 0u;
    block->data = reinterpret_cast<uint8_t*>(aligned_data);
    return block;
}

/**
 * @brief Verilen değerin 2'nin pozitif kuvveti olup olmadığını O(1) bit maskesiyle denetler.
 */
bool IsPowerOfTwo(size_t value) noexcept {
    return value != 0u && (value & (value - 1u)) == 0u;
}

/**
 * @brief  Verilen bellek adresini istenen hizalama sınırına taşma kontrollü yukarı yuvarlar.
 * @param  addr        Yuvarlanacak ham adres.
 * @param  alignment   2'nin kuvveti hizalama değeri (bayt).
 * @param  out_aligned Hizalanmış sonuç adresi.
 * @return Taşma oluşmadan yuvarlandıysa true, taşma riskinde false.
 */
bool AlignUpAddress(uintptr_t addr, size_t alignment, uintptr_t& out_aligned) noexcept {
    const uintptr_t mask = static_cast<uintptr_t>(alignment - 1u);
    if (addr > (UINTPTR_MAX - mask)) {
        return false;
    }
    out_aligned = (addr + mask) & ~mask;
    return true;
}

} // namespace

/**
 * @brief Opak C-ABI BoostArenaHandle tutamacının arkasındaki somut arena veri yapısı.
 * @note  Sahiplik: Tüm ArenaBlock zincirinin tek sahibidir.
 *        İş parçacığı güvenliği (thread-safety): Tek izlekli hızlı tahsis (zero-lock) içindir;
 *        aynı arena örneğine eşzamanlı erişim için harici kilit gerekir.
 */
struct BoostArena {
    ArenaBlock* head;
    ArenaBlock* current;
    size_t default_block_size;
    size_t total_used_bytes;
    size_t total_capacity_bytes;
};

BOOST_EXTERN_C_BEGIN

/**
 * @brief Yeni bir büyüyebilir Arena Allocator örneği oluşturur ve sayaçları günceller.
 */
BOOST_MYM_API BoostArenaHandle boost_arena_create(size_t initial_block_bytes) {
    try {
        const size_t block_size = (initial_block_bytes == 0u) ? kDefaultBlockBytes : initial_block_bytes;

        auto* arena = static_cast<BoostArena*>(std::malloc(sizeof(BoostArena)));
        if (arena == nullptr) {
            return nullptr;
        }

        ArenaBlock* first_block = AllocateBlock(block_size);
        if (first_block == nullptr) {
            std::free(arena);
            return nullptr;
        }

        arena->head = first_block;
        arena->current = first_block;
        arena->default_block_size = block_size;
        arena->total_used_bytes = 0u;
        arena->total_capacity_bytes = first_block->capacity;

        g_counters.active_arenas.fetch_add(1u, std::memory_order_relaxed);
        g_counters.total_arenas_created.fetch_add(1u, std::memory_order_relaxed);
        return arena;
    } catch (...) {
        return nullptr;
    }
}

/**
 * @brief Arenadan belirtilen 2'nin kuvveti hizalama (örn. 16 veya 32 AVX2) ile sıfırlanmış bellek ayırır.
 */
BOOST_MYM_API void* boost_arena_alloc_aligned(BoostArenaHandle arena, size_t size_bytes, size_t alignment) {
    try {
        if (arena == nullptr) {
            return nullptr;
        }

        const size_t effective_align = (alignment == 0u) ? kDefaultAlignment : alignment;
        if (!IsPowerOfTwo(effective_align)) {
            return nullptr;
        }

        // 0 baytlık istekler geçerli tekil adres dönebilmek için en az 1 bayt yer kaplar.
        const size_t request_bytes = (size_bytes == 0u) ? 1u : size_bytes;

        // Önce mevcut ve reset sonrası sıcak tutulan sonraki bloklarda uygun boşluk aranır.
        ArenaBlock* block = arena->current;
        if (block == nullptr) {
            return nullptr;
        }

        while (block != nullptr) {
            const uintptr_t base_addr = reinterpret_cast<uintptr_t>(block->data);
            const uintptr_t cursor_addr = base_addr + block->used;
            uintptr_t aligned_addr = 0u;
            if (!AlignUpAddress(cursor_addr, effective_align, aligned_addr)) {
                return nullptr;
            }

            const size_t padding = static_cast<size_t>(aligned_addr - cursor_addr);
            if (request_bytes <= block->capacity &&
                padding <= (block->capacity - request_bytes) &&
                block->used <= (block->capacity - padding - request_bytes)) {
                const size_t advance = padding + request_bytes;
                block->used += advance;
                arena->total_used_bytes += advance;
                arena->current = block;

                const uint64_t advance_u64 = static_cast<uint64_t>(advance);
                const uint64_t now_active =
                    g_counters.active_bytes_allocated.fetch_add(advance_u64, std::memory_order_relaxed) + advance_u64;
                g_counters.UpdatePeak(now_active);
                g_counters.total_alloc_calls.fetch_add(1u, std::memory_order_relaxed);

                // Sıfırlanmış bellek dönmek AST düğümlerinde başlatılmamış alan (uninitialized read) riskini bitirir.
                void* result = reinterpret_cast<void*>(aligned_addr);
                std::memset(result, 0, request_bytes);
                return result;
            }

            if (block->next == nullptr) {
                break;
            }
            block = block->next;
        }

        // Mevcut bloklarda yer kalmadıysa yeni blok büyütülerek zincirin sonuna eklenir.
        size_t needed_capacity = arena->default_block_size;
        if (request_bytes > (SIZE_MAX - effective_align)) {
            return nullptr;
        }
        const size_t min_required = request_bytes + effective_align;
        if (min_required > needed_capacity) {
            needed_capacity = min_required;
        }

        ArenaBlock* new_block = AllocateBlock(needed_capacity);
        if (new_block == nullptr) {
            return nullptr;
        }

        const uintptr_t base_addr = reinterpret_cast<uintptr_t>(new_block->data);
        uintptr_t aligned_addr = 0u;
        if (!AlignUpAddress(base_addr, effective_align, aligned_addr)) {
            std::free(new_block);
            return nullptr;
        }

        const size_t padding = static_cast<size_t>(aligned_addr - base_addr);
        if (padding > (new_block->capacity - request_bytes)) {
            std::free(new_block);
            return nullptr;
        }

        const size_t advance = padding + request_bytes;

        block->next = new_block;
        arena->current = new_block;
        arena->total_capacity_bytes += new_block->capacity;
        new_block->used = advance;
        arena->total_used_bytes += advance;

        const uint64_t advance_u64 = static_cast<uint64_t>(advance);
        const uint64_t now_active =
            g_counters.active_bytes_allocated.fetch_add(advance_u64, std::memory_order_relaxed) + advance_u64;
        g_counters.UpdatePeak(now_active);
        g_counters.total_alloc_calls.fetch_add(1u, std::memory_order_relaxed);

        void* result = reinterpret_cast<void*>(aligned_addr);
        std::memset(result, 0, request_bytes);
        return result;
    } catch (...) {
        return nullptr;
    }
}

/**
 * @brief Arenadan varsayılan 16 bayt hizalama ile doğrusal bellek ayırır.
 */
BOOST_MYM_API void* boost_arena_alloc(BoostArenaHandle arena, size_t size_bytes) {
    return boost_arena_alloc_aligned(arena, size_bytes, kDefaultAlignment);
}

/**
 * @brief Arenanın tüm blok imleçlerini O(blok) sürede sıfırlar; işletim sistemi bloklarını sıcak tutar.
 */
BOOST_MYM_API void boost_arena_reset(BoostArenaHandle arena) {
    try {
        if (arena == nullptr) {
            return;
        }

        if (arena->total_used_bytes > 0u) {
            g_counters.active_bytes_allocated.fetch_sub(
                static_cast<uint64_t>(arena->total_used_bytes),
                std::memory_order_relaxed
            );
            arena->total_used_bytes = 0u;
        }

        // Ayrılmış blokları serbest bırakmak yerine başa sarmak tekrarlı derleme geçişlerinde malloc maliyetini sıfırlar.
        ArenaBlock* block = arena->head;
        while (block != nullptr) {
            block->used = 0u;
            block = block->next;
        }
        arena->current = arena->head;
    } catch (...) {
        // C-ABI sınırında istisna yutulur.
    }
}

/**
 * @brief Arenayı ve sahip olduğu tüm bellek bloklarını deterministik olarak serbest bırakır.
 */
BOOST_MYM_API void boost_arena_destroy(BoostArenaHandle arena) {
    try {
        if (arena == nullptr) {
            return;
        }

        if (arena->total_used_bytes > 0u) {
            g_counters.active_bytes_allocated.fetch_sub(
                static_cast<uint64_t>(arena->total_used_bytes),
                std::memory_order_relaxed
            );
            arena->total_used_bytes = 0u;
        }

        ArenaBlock* block = arena->head;
        while (block != nullptr) {
            ArenaBlock* next_block = block->next;
            std::free(block);
            block = next_block;
        }

        std::free(arena);
        g_counters.active_arenas.fetch_sub(1u, std::memory_order_relaxed);
        g_counters.total_arenas_destroyed.fetch_add(1u, std::memory_order_relaxed);
    } catch (...) {
        // C-ABI sınırında istisna yutulur.
    }
}

/**
 * @brief Arenada aktif olarak kullanılan toplam bayt miktarını döndürür.
 */
BOOST_MYM_API size_t boost_arena_used_bytes(BoostArenaHandle arena) {
    try {
        return (arena != nullptr) ? arena->total_used_bytes : 0u;
    } catch (...) {
        return 0u;
    }
}

/**
 * @brief Arenanın sahip olduğu toplam ayrılmış kapasiteyi (bayt) döndürür.
 */
BOOST_MYM_API size_t boost_arena_capacity_bytes(BoostArenaHandle arena) {
    try {
        return (arena != nullptr) ? arena->total_capacity_bytes : 0u;
    } catch (...) {
        return 0u;
    }
}

/**
 * @brief Tüm arenalara ait süreç geneli aktif bellek ve sızıntı sayaçlarını anlık olarak okur.
 */
BOOST_MYM_API void boost_mym_get_stats(BoostMymStats* out_stats) {
    try {
        if (out_stats == nullptr) {
            return;
        }

        out_stats->active_arenas = g_counters.active_arenas.load(std::memory_order_relaxed);
        out_stats->total_arenas_created = g_counters.total_arenas_created.load(std::memory_order_relaxed);
        out_stats->total_arenas_destroyed = g_counters.total_arenas_destroyed.load(std::memory_order_relaxed);
        out_stats->active_bytes_allocated = g_counters.active_bytes_allocated.load(std::memory_order_relaxed);
        out_stats->peak_bytes_allocated = g_counters.peak_bytes_allocated.load(std::memory_order_relaxed);
        out_stats->total_alloc_calls = g_counters.total_alloc_calls.load(std::memory_order_relaxed);
    } catch (...) {
        // C-ABI sınırında istisna yutulur.
    }
}

BOOST_EXTERN_C_END
