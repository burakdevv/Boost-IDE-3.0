/**
 * @file    boost_mym.h
 * @module  Boost.Memory (_mym.dll)
 * @purpose Yüksek hızlı, sıfır parçalanmalı (zero-fragmentation) Arena Allocator ve
 *          süreç geneli (process-wide) aktif bellek/sızıntı izleme sayaçlarını C-ABI
 *          üzerinden sunar. Bağımlılıklar: <stddef.h>, <stdint.h>, boost_export.h.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>
#include "boost_export.h"

BOOST_EXTERN_C_BEGIN

/**
 * @brief Opak (opaque) arena tutamacı.
 * @note  İç veri düzeni ABI kararlılığı için DLL sınırının arkasında gizlidir.
 *        Sahiplik (ownership): boost_arena_create() ile üretilir, boost_arena_destroy() ile
 *        deterministik olarak serbest bırakılır.
 */
typedef struct BoostArena BoostArena;
typedef BoostArena* BoostArenaHandle;

/**
 * @brief _mym.dll tarafından tutulan süreç geneli (process-wide) atomik bellek istatistikleri.
 * @note  Tüm alanlar 64-bit işaretsiz sabit genişliktedir; C ve C++20 hizalaması özdeştir.
 */
typedef struct BoostMymStats {
    uint64_t active_arenas;
    uint64_t total_arenas_created;
    uint64_t total_arenas_destroyed;
    uint64_t active_bytes_allocated;
    uint64_t peak_bytes_allocated;
    uint64_t total_alloc_calls;
} BoostMymStats;

/**
 * @brief  Yeni bir büyüyebilir (growable) Arena Allocator örneği oluşturur.
 * @param  initial_block_bytes İlk bellek bloğu boyutu (0 verilirse varsayılan 64 KB kullanılır).
 * @return Geçerli arena tutamacı; bellek yetersizse nullptr.
 */
BOOST_MYM_API BoostArenaHandle boost_arena_create(size_t initial_block_bytes);

/**
 * @brief  Arenadan varsayılan hizalamayla (16 bayt) doğrusal bellek ayırır.
 * @param  arena      Hedef arena tutamacı (dış kilit olmadan tek izlek kullanımına uygundur).
 * @param  size_bytes Ayrılacak bayt miktarı.
 * @return Başlangıç adresi (sıfırlanmış bellek); geçersiz arena veya bellek hatasında nullptr.
 */
BOOST_MYM_API void* boost_arena_alloc(BoostArenaHandle arena, size_t size_bytes);

/**
 * @brief  Arenadan belirtilen 2'nin kuvveti hizalama (alignment) ile bellek ayırır.
 * @param  arena      Hedef arena tutamacı.
 * @param  size_bytes Ayrılacak bayt miktarı.
 * @param  alignment  İstenen hizalama (2'nin kuvveti olmalıdır; ör. 8, 16, 32 AVX2 hizası).
 * @return Hizalanmış bellek adresi (sıfırlanmış); geçersiz parametre veya bellek hatasında nullptr.
 */
BOOST_MYM_API void* boost_arena_alloc_aligned(BoostArenaHandle arena, size_t size_bytes, size_t alignment);

/**
 * @brief  Arenanın tüm blok işaretçilerini başa sararak tahsisleri O(blok) sürede sıfırlar;
 *         ayrılmış işletim sistemi bloklarını yeniden kullanım için elde tutar.
 * @param  arena Sıfırlanacak arena tutamacı (nullptr güvenle yok sayılır).
 */
BOOST_MYM_API void boost_arena_reset(BoostArenaHandle arena);

/**
 * @brief  Arenayı ve bağlı tüm bellek bloklarını deterministik olarak serbest bırakır.
 * @param  arena Yok edilecek arena tutamacı (nullptr güvenle yok sayılır).
 * @note   Arenadan alınan tüm ham işaretçiler bu çağrıdan sonra geçersiz (dangling) olur.
 */
BOOST_MYM_API void boost_arena_destroy(BoostArenaHandle arena);

/**
 * @brief  Arenada halihazırda kullanılan toplam bayt miktarını döndürür.
 * @param  arena Sorgulanacak arena tutamacı (nullptr ise 0 döner).
 */
BOOST_MYM_API size_t boost_arena_used_bytes(BoostArenaHandle arena);

/**
 * @brief  Arenanın sahip olduğu toplam ayrılmış kapasiteyi (bayt) döndürür.
 * @param  arena Sorgulanacak arena tutamacı (nullptr ise 0 döner).
 */
BOOST_MYM_API size_t boost_arena_capacity_bytes(BoostArenaHandle arena);

/**
 * @brief  Tüm arenalara ait anlık aktif bellek ve sızıntı izleme sayaçlarını doldurur.
 * @param  out_stats İstatistiklerin yazılacağı hedef yapı (nullptr ise işlem yapılmaz).
 * @note   Atomik (atomic) sayaçlardan okunduğu için çoklu izlekten güvenle çağrılabilir.
 */
BOOST_MYM_API void boost_mym_get_stats(BoostMymStats* out_stats);

BOOST_EXTERN_C_END
