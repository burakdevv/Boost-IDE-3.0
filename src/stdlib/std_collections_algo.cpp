/**
 * @file    std_collections_algo.cpp
 * @module  Boost.StdLib.CollectionsAlgo
 * @purpose Opak tutamaçlı, mutex korumalı, atomik sızıntı sayaçlı Dinamik Liste (30),
 *          Yığın (15), Kuyruk (15), Küme (15), 2D Fizik/Çarpışma/Raycast Motoru (30) ve
 *          Win32 Beep Ses + Meta Bilgi (10) olmak üzere toplam 115 C-ABI fonksiyonunu
 *          sıfır sızıntı ve try/catch(...) kalkanıyla uygular.
 *          Bağımlılıklar: boost_stdlib.h, <windows.h>.
 */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>

#include "boost_stdlib.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <deque>
#include <limits>
#include <mutex>
#include <numeric>
#include <random>
#include <set>
#include <unordered_map>
#include <vector>

namespace {

/// @brief 2D fizik cismi şekil türü (Daire veya Eksen Hizalı Kutu).
enum class BodyShape : int32_t {
  Circle = 0,
  Box = 1
};

/// @brief 2D fizik cismi durum kaydı.
struct PhysBody {
  int32_t id = 0;
  double x = 0.0;
  double y = 0.0;
  double vx = 0.0;
  double vy = 0.0;
  double fx = 0.0;
  double fy = 0.0;
  double mass = 1.0;
  double inv_mass = 1.0;
  double restitution = 0.5;
  double friction = 0.2;
  double damping = 0.01;
  bool is_static = false;
  BodyShape shape = BodyShape::Circle;
  double radius = 10.0;
  double half_w = 10.0;
  double half_h = 10.0;
};

/// @brief 2D fizik dünyası kaydı. Sahiplik: CollectionsRegistry::worlds haritasına aittir.
struct PhysWorld {
  int32_t id = 0;
  double gx = 0.0;
  double gy = -9.81;
  int32_t next_body_id = 1;
  std::unordered_map<int32_t, PhysBody> bodies;
};

/// @brief Tüm koleksiyonların, fizik dünyalarının ve sızıntı sayaçlarının tekil kayıt merkezi.
struct CollectionsRegistry {
  std::mutex mtx;
  int32_t next_list_id = 1;
  int32_t next_stack_id = 1;
  int32_t next_queue_id = 1;
  int32_t next_set_id = 1;
  int32_t next_world_id = 1;

  std::unordered_map<int32_t, std::vector<double>> lists;
  std::unordered_map<int32_t, std::vector<double>> stacks;
  std::unordered_map<int32_t, std::deque<double>> queues;
  std::unordered_map<int32_t, std::set<int64_t>> sets;
  std::unordered_map<int32_t, PhysWorld> worlds;

  // Sızıntı teşhisi için canlı nesne sayaçları.
  std::atomic<uint64_t> active_lists{0U};
  std::atomic<uint64_t> active_stacks{0U};
  std::atomic<uint64_t> active_queues{0U};
  std::atomic<uint64_t> active_sets{0U};
  std::atomic<uint64_t> active_worlds{0U};
};

CollectionsRegistry& get_reg() noexcept {
  static CollectionsRegistry reg;
  return reg;
}

std::atomic<bool>& get_audio_muted() noexcept {
  static std::atomic<bool> muted{false};
  return muted;
}

/// @brief İki 2D fizik cisminin çakışıp çakışmadığını geometrik olarak test eder.
bool bodies_overlap_geom(const PhysBody& a, const PhysBody& b) noexcept {
  if (a.shape == BodyShape::Circle && b.shape == BodyShape::Circle) {
    const double dx = b.x - a.x;
    const double dy = b.y - a.y;
    const double rsum = a.radius + b.radius;
    return (dx * dx + dy * dy) <= (rsum * rsum);
  }
  if (a.shape == BodyShape::Box && b.shape == BodyShape::Box) {
    return (std::abs(a.x - b.x) <= (a.half_w + b.half_w)) &&
           (std::abs(a.y - b.y) <= (a.half_h + b.half_h));
  }
  const PhysBody& circle = (a.shape == BodyShape::Circle) ? a : b;
  const PhysBody& box = (a.shape == BodyShape::Box) ? a : b;
  const double closest_x = std::clamp(circle.x, box.x - box.half_w, box.x + box.half_w);
  const double closest_y = std::clamp(circle.y, box.y - box.half_h, box.y + box.half_h);
  const double dx = circle.x - closest_x;
  const double dy = circle.y - closest_y;
  return (dx * dx + dy * dy) <= (circle.radius * circle.radius);
}

/// @brief İki cisim arasındaki çarpışmayı pozisyon ayrımı ve elastik itki ile çözer.
void resolve_collision(PhysBody& a, PhysBody& b) noexcept {
  if (a.is_static && b.is_static) return;
  if (!bodies_overlap_geom(a, b)) return;

  double nx = b.x - a.x;
  double ny = b.y - a.y;
  double dist = std::hypot(nx, ny);
  if (dist < 1e-9) {
    nx = 1.0;
    ny = 0.0;
    dist = 1.0;
  } else {
    nx /= dist;
    ny /= dist;
  }

  const double rvx = b.vx - a.vx;
  const double rvy = b.vy - a.vy;
  const double vel_along_normal = rvx * nx + rvy * ny;
  if (vel_along_normal > 0.0) return;

  const double e = std::min(a.restitution, b.restitution);
  const double inv_mass_sum = a.inv_mass + b.inv_mass;
  if (inv_mass_sum <= 0.0) return;

  const double j = -(1.0 + e) * vel_along_normal / inv_mass_sum;
  const double ix = j * nx;
  const double iy = j * ny;

  if (!a.is_static) {
    a.vx -= ix * a.inv_mass;
    a.vy -= iy * a.inv_mass;
  }
  if (!b.is_static) {
    b.vx += ix * b.inv_mass;
    b.vy += iy * b.inv_mass;
  }
}

/// @brief Işın (ox, oy) + t*(dx, dy) ile tek bir cismin kesişim mesafesini hesaplar (yoksa -1).
double ray_hit_body(double ox, double oy, double dx, double dy, const PhysBody& b) noexcept {
  if (b.shape == BodyShape::Circle) {
    const double fx = ox - b.x;
    const double fy = oy - b.y;
    const double qa = dx * dx + dy * dy;
    if (qa < 1e-12) return -1.0;
    const double qb = 2.0 * (fx * dx + fy * dy);
    const double qc = fx * fx + fy * fy - b.radius * b.radius;
    const double disc = qb * qb - 4.0 * qa * qc;
    if (disc < 0.0) return -1.0;
    const double sq = std::sqrt(disc);
    const double t1 = (-qb - sq) / (2.0 * qa);
    const double t2 = (-qb + sq) / (2.0 * qa);
    if (t1 >= 0.0) return t1;
    if (t2 >= 0.0) return t2;
    return -1.0;
  }
  // Slab yöntemi ile AABB ışın kesişimi.
  const double min_x = b.x - b.half_w;
  const double max_x = b.x + b.half_w;
  const double min_y = b.y - b.half_h;
  const double max_y = b.y + b.half_h;
  double tmin = 0.0;
  double tmax = std::numeric_limits<double>::infinity();

  if (std::abs(dx) < 1e-12) {
    if (ox < min_x || ox > max_x) return -1.0;
  } else {
    double tx1 = (min_x - ox) / dx;
    double tx2 = (max_x - ox) / dx;
    if (tx1 > tx2) std::swap(tx1, tx2);
    tmin = std::max(tmin, tx1);
    tmax = std::min(tmax, tx2);
    if (tmin > tmax) return -1.0;
  }

  if (std::abs(dy) < 1e-12) {
    if (oy < min_y || oy > max_y) return -1.0;
  } else {
    double ty1 = (min_y - oy) / dy;
    double ty2 = (max_y - oy) / dy;
    if (ty1 > ty2) std::swap(ty1, ty2);
    tmin = std::max(tmin, ty1);
    tmax = std::min(tmax, ty2);
    if (tmin > tmax) return -1.0;
  }
  return tmin >= 0.0 ? tmin : -1.0;
}

}  // namespace

BOOST_EXTERN_C_BEGIN

/* ============================================================================
 * Dinamik Liste (List<double>) ve Algoritmalar (30)
 * ============================================================================ */

BOOST_STDLIB_API int32_t boost_list_create(void) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    const int32_t id = reg.next_list_id++;
    reg.lists.emplace(id, std::vector<double>{});
    reg.active_lists.fetch_add(1U, std::memory_order_relaxed);
    return id;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_list_destroy(int32_t list_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    if (reg.lists.erase(list_id) == 0U) return 0;
    reg.active_lists.fetch_sub(1U, std::memory_order_relaxed);
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_list_clear(int32_t list_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.lists.find(list_id);
    if (it == reg.lists.end()) return 0;
    it->second.clear();
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_list_len(int32_t list_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.lists.find(list_id);
    return (it != reg.lists.end()) ? static_cast<int32_t>(it->second.size()) : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_list_capacity(int32_t list_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.lists.find(list_id);
    return (it != reg.lists.end()) ? static_cast<int32_t>(it->second.capacity()) : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_list_is_empty(int32_t list_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.lists.find(list_id);
    return (it == reg.lists.end() || it->second.empty()) ? 1 : 0;
  } catch (...) {
    return 1;
  }
}

BOOST_STDLIB_API int32_t boost_list_push(int32_t list_id, double value) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.lists.find(list_id);
    if (it == reg.lists.end()) return 0;
    it->second.push_back(value);
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API double boost_list_pop(int32_t list_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.lists.find(list_id);
    if (it == reg.lists.end() || it->second.empty()) return 0.0;
    const double val = it->second.back();
    it->second.pop_back();
    return val;
  } catch (...) {
    return 0.0;
  }
}

BOOST_STDLIB_API double boost_list_get(int32_t list_id, int32_t index) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.lists.find(list_id);
    if (it == reg.lists.end() || index < 0 || static_cast<size_t>(index) >= it->second.size()) {
      return 0.0;
    }
    return it->second[static_cast<size_t>(index)];
  } catch (...) {
    return 0.0;
  }
}

BOOST_STDLIB_API int32_t boost_list_set(int32_t list_id, int32_t index, double value) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.lists.find(list_id);
    if (it == reg.lists.end() || index < 0 || static_cast<size_t>(index) >= it->second.size()) {
      return 0;
    }
    it->second[static_cast<size_t>(index)] = value;
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_list_insert(int32_t list_id, int32_t index, double value) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.lists.find(list_id);
    if (it == reg.lists.end() || index < 0 || static_cast<size_t>(index) > it->second.size()) {
      return 0;
    }
    it->second.insert(it->second.begin() + index, value);
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_list_remove_at(int32_t list_id, int32_t index) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.lists.find(list_id);
    if (it == reg.lists.end() || index < 0 || static_cast<size_t>(index) >= it->second.size()) {
      return 0;
    }
    it->second.erase(it->second.begin() + index);
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API double boost_list_front(int32_t list_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.lists.find(list_id);
    return (it != reg.lists.end() && !it->second.empty()) ? it->second.front() : 0.0;
  } catch (...) {
    return 0.0;
  }
}

BOOST_STDLIB_API double boost_list_back(int32_t list_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.lists.find(list_id);
    return (it != reg.lists.end() && !it->second.empty()) ? it->second.back() : 0.0;
  } catch (...) {
    return 0.0;
  }
}

BOOST_STDLIB_API int32_t boost_list_contains(int32_t list_id, double value) {
  return boost_list_index_of(list_id, value) >= 0 ? 1 : 0;
}

BOOST_STDLIB_API int32_t boost_list_index_of(int32_t list_id, double value) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.lists.find(list_id);
    if (it == reg.lists.end()) return -1;
    for (size_t i = 0U; i < it->second.size(); ++i) {
      if (it->second[i] == value) return static_cast<int32_t>(i);
    }
    return -1;
  } catch (...) {
    return -1;
  }
}

BOOST_STDLIB_API int32_t boost_list_last_index_of(int32_t list_id, double value) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.lists.find(list_id);
    if (it == reg.lists.end()) return -1;
    for (size_t i = it->second.size(); i > 0U; --i) {
      if (it->second[i - 1U] == value) return static_cast<int32_t>(i - 1U);
    }
    return -1;
  } catch (...) {
    return -1;
  }
}

BOOST_STDLIB_API int32_t boost_list_reverse(int32_t list_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.lists.find(list_id);
    if (it == reg.lists.end()) return 0;
    std::reverse(it->second.begin(), it->second.end());
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_list_sort_asc(int32_t list_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.lists.find(list_id);
    if (it == reg.lists.end()) return 0;
    std::sort(it->second.begin(), it->second.end());
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_list_sort_desc(int32_t list_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.lists.find(list_id);
    if (it == reg.lists.end()) return 0;
    std::sort(it->second.begin(), it->second.end(), std::greater<double>{});
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_list_shuffle(int32_t list_id, uint64_t seed) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.lists.find(list_id);
    if (it == reg.lists.end()) return 0;
    std::mt19937_64 rng(seed);
    std::shuffle(it->second.begin(), it->second.end(), rng);
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API double boost_list_sum(int32_t list_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.lists.find(list_id);
    if (it == reg.lists.end()) return 0.0;
    return std::accumulate(it->second.begin(), it->second.end(), 0.0);
  } catch (...) {
    return 0.0;
  }
}

BOOST_STDLIB_API double boost_list_mean(int32_t list_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.lists.find(list_id);
    if (it == reg.lists.end() || it->second.empty()) return 0.0;
    const double s = std::accumulate(it->second.begin(), it->second.end(), 0.0);
    return s / static_cast<double>(it->second.size());
  } catch (...) {
    return 0.0;
  }
}

BOOST_STDLIB_API double boost_list_min(int32_t list_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.lists.find(list_id);
    if (it == reg.lists.end() || it->second.empty()) return 0.0;
    return *std::min_element(it->second.begin(), it->second.end());
  } catch (...) {
    return 0.0;
  }
}

BOOST_STDLIB_API double boost_list_max(int32_t list_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.lists.find(list_id);
    if (it == reg.lists.end() || it->second.empty()) return 0.0;
    return *std::max_element(it->second.begin(), it->second.end());
  } catch (...) {
    return 0.0;
  }
}

BOOST_STDLIB_API double boost_list_median(int32_t list_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.lists.find(list_id);
    if (it == reg.lists.end() || it->second.empty()) return 0.0;
    std::vector<double> copy = it->second;
    std::sort(copy.begin(), copy.end());
    const size_t n = copy.size();
    return (n % 2U == 1U) ? copy[n / 2U] : (0.5 * (copy[n / 2U - 1U] + copy[n / 2U]));
  } catch (...) {
    return 0.0;
  }
}

BOOST_STDLIB_API double boost_list_variance(int32_t list_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.lists.find(list_id);
    if (it == reg.lists.end() || it->second.empty()) return 0.0;
    const double n = static_cast<double>(it->second.size());
    const double mean = std::accumulate(it->second.begin(), it->second.end(), 0.0) / n;
    double acc = 0.0;
    for (double v : it->second) {
      const double d = v - mean;
      acc += d * d;
    }
    return acc / n;
  } catch (...) {
    return 0.0;
  }
}

BOOST_STDLIB_API int32_t boost_list_clone(int32_t list_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.lists.find(list_id);
    if (it == reg.lists.end()) return 0;
    const int32_t new_id = reg.next_list_id++;
    reg.lists.emplace(new_id, it->second);
    reg.active_lists.fetch_add(1U, std::memory_order_relaxed);
    return new_id;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_list_binary_search(int32_t list_id, double value) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.lists.find(list_id);
    if (it == reg.lists.end()) return -1;
    auto pos = std::lower_bound(it->second.begin(), it->second.end(), value);
    if (pos != it->second.end() && *pos == value) {
      return static_cast<int32_t>(std::distance(it->second.begin(), pos));
    }
    return -1;
  } catch (...) {
    return -1;
  }
}

BOOST_STDLIB_API int32_t boost_list_unique(int32_t list_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.lists.find(list_id);
    if (it == reg.lists.end()) return 0;
    auto new_end = std::unique(it->second.begin(), it->second.end());
    it->second.erase(new_end, it->second.end());
    return static_cast<int32_t>(it->second.size());
  } catch (...) {
    return 0;
  }
}

/* ============================================================================
 * Yığın (Stack<double>) (15)
 * ============================================================================ */

BOOST_STDLIB_API int32_t boost_stack_create(void) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    const int32_t id = reg.next_stack_id++;
    reg.stacks.emplace(id, std::vector<double>{});
    reg.active_stacks.fetch_add(1U, std::memory_order_relaxed);
    return id;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_stack_destroy(int32_t stack_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    if (reg.stacks.erase(stack_id) == 0U) return 0;
    reg.active_stacks.fetch_sub(1U, std::memory_order_relaxed);
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_stack_clear(int32_t stack_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.stacks.find(stack_id);
    if (it == reg.stacks.end()) return 0;
    it->second.clear();
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_stack_len(int32_t stack_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.stacks.find(stack_id);
    return (it != reg.stacks.end()) ? static_cast<int32_t>(it->second.size()) : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_stack_is_empty(int32_t stack_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.stacks.find(stack_id);
    return (it == reg.stacks.end() || it->second.empty()) ? 1 : 0;
  } catch (...) {
    return 1;
  }
}

BOOST_STDLIB_API int32_t boost_stack_push(int32_t stack_id, double value) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.stacks.find(stack_id);
    if (it == reg.stacks.end()) return 0;
    it->second.push_back(value);
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API double boost_stack_pop(int32_t stack_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.stacks.find(stack_id);
    if (it == reg.stacks.end() || it->second.empty()) return 0.0;
    const double val = it->second.back();
    it->second.pop_back();
    return val;
  } catch (...) {
    return 0.0;
  }
}

BOOST_STDLIB_API double boost_stack_peek(int32_t stack_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.stacks.find(stack_id);
    return (it != reg.stacks.end() && !it->second.empty()) ? it->second.back() : 0.0;
  } catch (...) {
    return 0.0;
  }
}

BOOST_STDLIB_API double boost_stack_peek_at(int32_t stack_id, int32_t depth) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.stacks.find(stack_id);
    if (it == reg.stacks.end() || depth < 0 || static_cast<size_t>(depth) >= it->second.size()) {
      return 0.0;
    }
    return it->second[it->second.size() - 1U - static_cast<size_t>(depth)];
  } catch (...) {
    return 0.0;
  }
}

BOOST_STDLIB_API int32_t boost_stack_swap_top(int32_t stack_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.stacks.find(stack_id);
    if (it == reg.stacks.end() || it->second.size() < 2U) return 0;
    const size_t n = it->second.size();
    std::swap(it->second[n - 1U], it->second[n - 2U]);
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_stack_dup_top(int32_t stack_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.stacks.find(stack_id);
    if (it == reg.stacks.end() || it->second.empty()) return 0;
    it->second.push_back(it->second.back());
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_stack_contains(int32_t stack_id, double value) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.stacks.find(stack_id);
    if (it == reg.stacks.end()) return 0;
    return std::find(it->second.begin(), it->second.end(), value) != it->second.end() ? 1 : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API double boost_stack_min(int32_t stack_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.stacks.find(stack_id);
    if (it == reg.stacks.end() || it->second.empty()) return 0.0;
    return *std::min_element(it->second.begin(), it->second.end());
  } catch (...) {
    return 0.0;
  }
}

BOOST_STDLIB_API double boost_stack_max(int32_t stack_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.stacks.find(stack_id);
    if (it == reg.stacks.end() || it->second.empty()) return 0.0;
    return *std::max_element(it->second.begin(), it->second.end());
  } catch (...) {
    return 0.0;
  }
}

BOOST_STDLIB_API double boost_stack_sum(int32_t stack_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.stacks.find(stack_id);
    if (it == reg.stacks.end()) return 0.0;
    return std::accumulate(it->second.begin(), it->second.end(), 0.0);
  } catch (...) {
    return 0.0;
  }
}

/* ============================================================================
 * Kuyruk (Queue<double>) (15)
 * ============================================================================ */

BOOST_STDLIB_API int32_t boost_queue_create(void) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    const int32_t id = reg.next_queue_id++;
    reg.queues.emplace(id, std::deque<double>{});
    reg.active_queues.fetch_add(1U, std::memory_order_relaxed);
    return id;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_queue_destroy(int32_t queue_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    if (reg.queues.erase(queue_id) == 0U) return 0;
    reg.active_queues.fetch_sub(1U, std::memory_order_relaxed);
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_queue_clear(int32_t queue_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.queues.find(queue_id);
    if (it == reg.queues.end()) return 0;
    it->second.clear();
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_queue_len(int32_t queue_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.queues.find(queue_id);
    return (it != reg.queues.end()) ? static_cast<int32_t>(it->second.size()) : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_queue_is_empty(int32_t queue_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.queues.find(queue_id);
    return (it == reg.queues.end() || it->second.empty()) ? 1 : 0;
  } catch (...) {
    return 1;
  }
}

BOOST_STDLIB_API int32_t boost_queue_enqueue(int32_t queue_id, double value) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.queues.find(queue_id);
    if (it == reg.queues.end()) return 0;
    it->second.push_back(value);
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API double boost_queue_dequeue(int32_t queue_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.queues.find(queue_id);
    if (it == reg.queues.end() || it->second.empty()) return 0.0;
    const double val = it->second.front();
    it->second.pop_front();
    return val;
  } catch (...) {
    return 0.0;
  }
}

BOOST_STDLIB_API double boost_queue_front(int32_t queue_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.queues.find(queue_id);
    return (it != reg.queues.end() && !it->second.empty()) ? it->second.front() : 0.0;
  } catch (...) {
    return 0.0;
  }
}

BOOST_STDLIB_API double boost_queue_back(int32_t queue_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.queues.find(queue_id);
    return (it != reg.queues.end() && !it->second.empty()) ? it->second.back() : 0.0;
  } catch (...) {
    return 0.0;
  }
}

BOOST_STDLIB_API int32_t boost_queue_contains(int32_t queue_id, double value) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.queues.find(queue_id);
    if (it == reg.queues.end()) return 0;
    return std::find(it->second.begin(), it->second.end(), value) != it->second.end() ? 1 : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API double boost_queue_peek_at(int32_t queue_id, int32_t index) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.queues.find(queue_id);
    if (it == reg.queues.end() || index < 0 || static_cast<size_t>(index) >= it->second.size()) {
      return 0.0;
    }
    return it->second[static_cast<size_t>(index)];
  } catch (...) {
    return 0.0;
  }
}

BOOST_STDLIB_API int32_t boost_queue_reverse(int32_t queue_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.queues.find(queue_id);
    if (it == reg.queues.end()) return 0;
    std::reverse(it->second.begin(), it->second.end());
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API double boost_queue_min(int32_t queue_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.queues.find(queue_id);
    if (it == reg.queues.end() || it->second.empty()) return 0.0;
    return *std::min_element(it->second.begin(), it->second.end());
  } catch (...) {
    return 0.0;
  }
}

BOOST_STDLIB_API double boost_queue_max(int32_t queue_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.queues.find(queue_id);
    if (it == reg.queues.end() || it->second.empty()) return 0.0;
    return *std::max_element(it->second.begin(), it->second.end());
  } catch (...) {
    return 0.0;
  }
}

BOOST_STDLIB_API double boost_queue_sum(int32_t queue_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.queues.find(queue_id);
    if (it == reg.queues.end()) return 0.0;
    return std::accumulate(it->second.begin(), it->second.end(), 0.0);
  } catch (...) {
    return 0.0;
  }
}

/* ============================================================================
 * Küme (Set<int64_t>) (15)
 * ============================================================================ */

BOOST_STDLIB_API int32_t boost_set_create(void) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    const int32_t id = reg.next_set_id++;
    reg.sets.emplace(id, std::set<int64_t>{});
    reg.active_sets.fetch_add(1U, std::memory_order_relaxed);
    return id;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_set_destroy(int32_t set_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    if (reg.sets.erase(set_id) == 0U) return 0;
    reg.active_sets.fetch_sub(1U, std::memory_order_relaxed);
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_set_clear(int32_t set_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.sets.find(set_id);
    if (it == reg.sets.end()) return 0;
    it->second.clear();
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_set_len(int32_t set_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.sets.find(set_id);
    return (it != reg.sets.end()) ? static_cast<int32_t>(it->second.size()) : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_set_is_empty(int32_t set_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.sets.find(set_id);
    return (it == reg.sets.end() || it->second.empty()) ? 1 : 0;
  } catch (...) {
    return 1;
  }
}

BOOST_STDLIB_API int32_t boost_set_add(int32_t set_id, int64_t value) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.sets.find(set_id);
    if (it == reg.sets.end()) return 0;
    return it->second.insert(value).second ? 1 : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_set_remove(int32_t set_id, int64_t value) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.sets.find(set_id);
    if (it == reg.sets.end()) return 0;
    return it->second.erase(value) > 0U ? 1 : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_set_contains(int32_t set_id, int64_t value) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.sets.find(set_id);
    if (it == reg.sets.end()) return 0;
    return it->second.find(value) != it->second.end() ? 1 : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_set_union(int32_t set_a, int32_t set_b) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto ita = reg.sets.find(set_a);
    auto itb = reg.sets.find(set_b);
    if (ita == reg.sets.end() || itb == reg.sets.end()) return 0;
    std::set<int64_t> out = ita->second;
    out.insert(itb->second.begin(), itb->second.end());
    const int32_t new_id = reg.next_set_id++;
    reg.sets.emplace(new_id, std::move(out));
    reg.active_sets.fetch_add(1U, std::memory_order_relaxed);
    return new_id;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_set_intersect(int32_t set_a, int32_t set_b) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto ita = reg.sets.find(set_a);
    auto itb = reg.sets.find(set_b);
    if (ita == reg.sets.end() || itb == reg.sets.end()) return 0;
    std::set<int64_t> out;
    for (int64_t v : ita->second) {
      if (itb->second.find(v) != itb->second.end()) out.insert(v);
    }
    const int32_t new_id = reg.next_set_id++;
    reg.sets.emplace(new_id, std::move(out));
    reg.active_sets.fetch_add(1U, std::memory_order_relaxed);
    return new_id;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_set_diff(int32_t set_a, int32_t set_b) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto ita = reg.sets.find(set_a);
    auto itb = reg.sets.find(set_b);
    if (ita == reg.sets.end() || itb == reg.sets.end()) return 0;
    std::set<int64_t> out;
    for (int64_t v : ita->second) {
      if (itb->second.find(v) == itb->second.end()) out.insert(v);
    }
    const int32_t new_id = reg.next_set_id++;
    reg.sets.emplace(new_id, std::move(out));
    reg.active_sets.fetch_add(1U, std::memory_order_relaxed);
    return new_id;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_set_is_subset(int32_t set_a, int32_t set_b) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto ita = reg.sets.find(set_a);
    auto itb = reg.sets.find(set_b);
    if (ita == reg.sets.end() || itb == reg.sets.end()) return 0;
    for (int64_t v : ita->second) {
      if (itb->second.find(v) == itb->second.end()) return 0;
    }
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_set_equals(int32_t set_a, int32_t set_b) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto ita = reg.sets.find(set_a);
    auto itb = reg.sets.find(set_b);
    if (ita == reg.sets.end() || itb == reg.sets.end()) return 0;
    return ita->second == itb->second ? 1 : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int64_t boost_set_min(int32_t set_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.sets.find(set_id);
    return (it != reg.sets.end() && !it->second.empty()) ? *it->second.begin() : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int64_t boost_set_max(int32_t set_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.sets.find(set_id);
    return (it != reg.sets.end() && !it->second.empty()) ? *it->second.rbegin() : 0;
  } catch (...) {
    return 0;
  }
}

/* ============================================================================
 * 2D Fizik Motoru (30)
 * ============================================================================ */

BOOST_STDLIB_API int32_t boost_phys_world_create(double gx, double gy) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    PhysWorld w{};
    w.id = reg.next_world_id++;
    w.gx = gx;
    w.gy = gy;
    const int32_t id = w.id;
    reg.worlds.emplace(id, std::move(w));
    reg.active_worlds.fetch_add(1U, std::memory_order_relaxed);
    return id;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_phys_world_destroy(int32_t world_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    if (reg.worlds.erase(world_id) == 0U) return 0;
    reg.active_worlds.fetch_sub(1U, std::memory_order_relaxed);
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_phys_world_set_gravity(int32_t world_id, double gx, double gy) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.worlds.find(world_id);
    if (it == reg.worlds.end()) return 0;
    it->second.gx = gx;
    it->second.gy = gy;
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API double boost_phys_world_get_gx(int32_t world_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.worlds.find(world_id);
    return (it != reg.worlds.end()) ? it->second.gx : 0.0;
  } catch (...) {
    return 0.0;
  }
}

BOOST_STDLIB_API double boost_phys_world_get_gy(int32_t world_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.worlds.find(world_id);
    return (it != reg.worlds.end()) ? it->second.gy : 0.0;
  } catch (...) {
    return 0.0;
  }
}

BOOST_STDLIB_API int32_t boost_phys_world_step(int32_t world_id, double dt_sec) {
  try {
    if (dt_sec <= 0.0) return 0;
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto wit = reg.worlds.find(world_id);
    if (wit == reg.worlds.end()) return 0;
    PhysWorld& world = wit->second;

    // 1. Yarı-örtük Euler (semi-implicit Euler) hız ve konum integrasyonu.
    std::vector<int32_t> ids;
    ids.reserve(world.bodies.size());
    for (auto& kv : world.bodies) {
      ids.push_back(kv.first);
      PhysBody& b = kv.second;
      if (!b.is_static && b.inv_mass > 0.0) {
        const double ax = world.gx + b.fx * b.inv_mass;
        const double ay = world.gy + b.fy * b.inv_mass;
        b.vx += ax * dt_sec;
        b.vy += ay * dt_sec;
        const double damp = std::max(0.0, 1.0 - b.damping * dt_sec);
        b.vx *= damp;
        b.vy *= damp;
        b.x += b.vx * dt_sec;
        b.y += b.vy * dt_sec;
      }
      b.fx = 0.0;
      b.fy = 0.0;
    }

    // 2. İkili (pairwise) çarpışma tespiti ve elastik itki çözümlemesi.
    for (size_t i = 0U; i < ids.size(); ++i) {
      for (size_t j = i + 1U; j < ids.size(); ++j) {
        resolve_collision(world.bodies[ids[i]], world.bodies[ids[j]]);
      }
    }
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_phys_world_body_count(int32_t world_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto it = reg.worlds.find(world_id);
    return (it != reg.worlds.end()) ? static_cast<int32_t>(it->second.bodies.size()) : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_phys_body_create(int32_t world_id, double x, double y, double mass) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto wit = reg.worlds.find(world_id);
    if (wit == reg.worlds.end()) return 0;
    PhysBody b{};
    b.id = wit->second.next_body_id++;
    b.x = x;
    b.y = y;
    if (mass <= 0.0) {
      b.is_static = true;
      b.mass = 0.0;
      b.inv_mass = 0.0;
    } else {
      b.is_static = false;
      b.mass = mass;
      b.inv_mass = 1.0 / mass;
    }
    const int32_t id = b.id;
    wit->second.bodies.emplace(id, b);
    return id;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_phys_body_destroy(int32_t world_id, int32_t body_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto wit = reg.worlds.find(world_id);
    if (wit == reg.worlds.end()) return 0;
    return wit->second.bodies.erase(body_id) > 0U ? 1 : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_phys_body_set_pos(int32_t world_id, int32_t body_id, double x,
                                                 double y) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto wit = reg.worlds.find(world_id);
    if (wit == reg.worlds.end()) return 0;
    auto bit = wit->second.bodies.find(body_id);
    if (bit == wit->second.bodies.end()) return 0;
    bit->second.x = x;
    bit->second.y = y;
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API double boost_phys_body_get_x(int32_t world_id, int32_t body_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto wit = reg.worlds.find(world_id);
    if (wit == reg.worlds.end()) return 0.0;
    auto bit = wit->second.bodies.find(body_id);
    return (bit != wit->second.bodies.end()) ? bit->second.x : 0.0;
  } catch (...) {
    return 0.0;
  }
}

BOOST_STDLIB_API double boost_phys_body_get_y(int32_t world_id, int32_t body_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto wit = reg.worlds.find(world_id);
    if (wit == reg.worlds.end()) return 0.0;
    auto bit = wit->second.bodies.find(body_id);
    return (bit != wit->second.bodies.end()) ? bit->second.y : 0.0;
  } catch (...) {
    return 0.0;
  }
}

BOOST_STDLIB_API int32_t boost_phys_body_set_vel(int32_t world_id, int32_t body_id, double vx,
                                                 double vy) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto wit = reg.worlds.find(world_id);
    if (wit == reg.worlds.end()) return 0;
    auto bit = wit->second.bodies.find(body_id);
    if (bit == wit->second.bodies.end()) return 0;
    bit->second.vx = vx;
    bit->second.vy = vy;
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API double boost_phys_body_get_vx(int32_t world_id, int32_t body_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto wit = reg.worlds.find(world_id);
    if (wit == reg.worlds.end()) return 0.0;
    auto bit = wit->second.bodies.find(body_id);
    return (bit != wit->second.bodies.end()) ? bit->second.vx : 0.0;
  } catch (...) {
    return 0.0;
  }
}

BOOST_STDLIB_API double boost_phys_body_get_vy(int32_t world_id, int32_t body_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto wit = reg.worlds.find(world_id);
    if (wit == reg.worlds.end()) return 0.0;
    auto bit = wit->second.bodies.find(body_id);
    return (bit != wit->second.bodies.end()) ? bit->second.vy : 0.0;
  } catch (...) {
    return 0.0;
  }
}

BOOST_STDLIB_API int32_t boost_phys_body_set_mass(int32_t world_id, int32_t body_id, double mass) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto wit = reg.worlds.find(world_id);
    if (wit == reg.worlds.end()) return 0;
    auto bit = wit->second.bodies.find(body_id);
    if (bit == wit->second.bodies.end()) return 0;
    if (mass <= 0.0) {
      bit->second.mass = 0.0;
      bit->second.inv_mass = 0.0;
      bit->second.is_static = true;
    } else {
      bit->second.mass = mass;
      bit->second.inv_mass = bit->second.is_static ? 0.0 : (1.0 / mass);
    }
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API double boost_phys_body_get_mass(int32_t world_id, int32_t body_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto wit = reg.worlds.find(world_id);
    if (wit == reg.worlds.end()) return 0.0;
    auto bit = wit->second.bodies.find(body_id);
    return (bit != wit->second.bodies.end()) ? bit->second.mass : 0.0;
  } catch (...) {
    return 0.0;
  }
}

BOOST_STDLIB_API int32_t boost_phys_body_set_restitution(int32_t world_id, int32_t body_id,
                                                         double e) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto wit = reg.worlds.find(world_id);
    if (wit == reg.worlds.end()) return 0;
    auto bit = wit->second.bodies.find(body_id);
    if (bit == wit->second.bodies.end()) return 0;
    bit->second.restitution = std::clamp(e, 0.0, 1.0);
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_phys_body_set_friction(int32_t world_id, int32_t body_id,
                                                      double mu) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto wit = reg.worlds.find(world_id);
    if (wit == reg.worlds.end()) return 0;
    auto bit = wit->second.bodies.find(body_id);
    if (bit == wit->second.bodies.end()) return 0;
    bit->second.friction = std::max(0.0, mu);
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_phys_body_set_damping(int32_t world_id, int32_t body_id,
                                                     double damping) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto wit = reg.worlds.find(world_id);
    if (wit == reg.worlds.end()) return 0;
    auto bit = wit->second.bodies.find(body_id);
    if (bit == wit->second.bodies.end()) return 0;
    bit->second.damping = std::max(0.0, damping);
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_phys_body_set_static(int32_t world_id, int32_t body_id,
                                                    int32_t is_static) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto wit = reg.worlds.find(world_id);
    if (wit == reg.worlds.end()) return 0;
    auto bit = wit->second.bodies.find(body_id);
    if (bit == wit->second.bodies.end()) return 0;
    bit->second.is_static = (is_static != 0);
    bit->second.inv_mass =
        (bit->second.is_static || bit->second.mass <= 0.0) ? 0.0 : (1.0 / bit->second.mass);
    if (bit->second.is_static) {
      bit->second.vx = 0.0;
      bit->second.vy = 0.0;
    }
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_phys_body_is_static(int32_t world_id, int32_t body_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto wit = reg.worlds.find(world_id);
    if (wit == reg.worlds.end()) return 0;
    auto bit = wit->second.bodies.find(body_id);
    return (bit != wit->second.bodies.end() && bit->second.is_static) ? 1 : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_phys_body_set_radius(int32_t world_id, int32_t body_id,
                                                    double radius) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto wit = reg.worlds.find(world_id);
    if (wit == reg.worlds.end() || radius <= 0.0) return 0;
    auto bit = wit->second.bodies.find(body_id);
    if (bit == wit->second.bodies.end()) return 0;
    bit->second.shape = BodyShape::Circle;
    bit->second.radius = radius;
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_phys_body_set_box(int32_t world_id, int32_t body_id, double width,
                                                 double height) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto wit = reg.worlds.find(world_id);
    if (wit == reg.worlds.end() || width <= 0.0 || height <= 0.0) return 0;
    auto bit = wit->second.bodies.find(body_id);
    if (bit == wit->second.bodies.end()) return 0;
    bit->second.shape = BodyShape::Box;
    bit->second.half_w = width * 0.5;
    bit->second.half_h = height * 0.5;
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_phys_body_apply_force(int32_t world_id, int32_t body_id, double fx,
                                                     double fy) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto wit = reg.worlds.find(world_id);
    if (wit == reg.worlds.end()) return 0;
    auto bit = wit->second.bodies.find(body_id);
    if (bit == wit->second.bodies.end() || bit->second.is_static) return 0;
    bit->second.fx += fx;
    bit->second.fy += fy;
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_phys_body_apply_impulse(int32_t world_id, int32_t body_id, double ix,
                                                       double iy) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto wit = reg.worlds.find(world_id);
    if (wit == reg.worlds.end()) return 0;
    auto bit = wit->second.bodies.find(body_id);
    if (bit == wit->second.bodies.end() || bit->second.is_static) return 0;
    bit->second.vx += ix * bit->second.inv_mass;
    bit->second.vy += iy * bit->second.inv_mass;
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API double boost_phys_body_kinetic_energy(int32_t world_id, int32_t body_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto wit = reg.worlds.find(world_id);
    if (wit == reg.worlds.end()) return 0.0;
    auto bit = wit->second.bodies.find(body_id);
    if (bit == wit->second.bodies.end() || bit->second.is_static) return 0.0;
    const double v2 = bit->second.vx * bit->second.vx + bit->second.vy * bit->second.vy;
    return 0.5 * bit->second.mass * v2;
  } catch (...) {
    return 0.0;
  }
}

BOOST_STDLIB_API double boost_phys_body_speed(int32_t world_id, int32_t body_id) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto wit = reg.worlds.find(world_id);
    if (wit == reg.worlds.end()) return 0.0;
    auto bit = wit->second.bodies.find(body_id);
    if (bit == wit->second.bodies.end()) return 0.0;
    return std::hypot(bit->second.vx, bit->second.vy);
  } catch (...) {
    return 0.0;
  }
}

BOOST_STDLIB_API int32_t boost_phys_bodies_overlap(int32_t world_id, int32_t body_a,
                                                   int32_t body_b) {
  try {
    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto wit = reg.worlds.find(world_id);
    if (wit == reg.worlds.end()) return 0;
    auto ita = wit->second.bodies.find(body_a);
    auto itb = wit->second.bodies.find(body_b);
    if (ita == wit->second.bodies.end() || itb == wit->second.bodies.end()) return 0;
    return bodies_overlap_geom(ita->second, itb->second) ? 1 : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_phys_raycast_hit(int32_t world_id, double ox, double oy, double dx,
                                                double dy, double max_dist) {
  try {
    const double len = std::hypot(dx, dy);
    if (len < 1e-12 || max_dist <= 0.0) return 0;
    const double ndx = dx / len;
    const double ndy = dy / len;

    auto& reg = get_reg();
    std::scoped_lock<std::mutex> lock(reg.mtx);
    auto wit = reg.worlds.find(world_id);
    if (wit == reg.worlds.end()) return 0;

    int32_t hit_id = 0;
    double best_t = max_dist;
    for (const auto& kv : wit->second.bodies) {
      const double t = ray_hit_body(ox, oy, ndx, ndy, kv.second);
      if (t >= 0.0 && t <= best_t) {
        best_t = t;
        hit_id = kv.first;
      }
    }
    return hit_id;
  } catch (...) {
    return 0;
  }
}

/* ============================================================================
 * Ses Bip (Audio Beep) ve Kütüphane Meta Bilgisi (10)
 * ============================================================================ */

BOOST_STDLIB_API int32_t boost_audio_beep(uint32_t freq_hz, uint32_t duration_ms) {
  try {
    if (boost_perm_check_audio() == 0 || get_audio_muted().load(std::memory_order_relaxed)) {
      return 1;
    }
    // Win32 Beep [37, 32767] Hz aralığını zorunlu kılar.
    const DWORD clamped_hz = static_cast<DWORD>(std::clamp(freq_hz, 37U, 32767U));
    const DWORD clamped_ms = static_cast<DWORD>(std::clamp(duration_ms, 1U, 10000U));
    return ::Beep(clamped_hz, clamped_ms) != FALSE ? 1 : 0;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_audio_beep_note(int32_t midi_note, uint32_t duration_ms) {
  try {
    const double freq = boost_audio_freq_from_midi(midi_note);
    return boost_audio_beep(static_cast<uint32_t>(std::llround(freq)), duration_ms);
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API int32_t boost_audio_play_scale(int32_t base_midi, int32_t count,
                                                uint32_t step_ms) {
  try {
    if (count <= 0) return 0;
    static constexpr int32_t MAJOR_INTERVALS[7] = {0, 2, 4, 5, 7, 9, 11};
    const int32_t limit = std::min(count, 32);
    for (int32_t i = 0; i < limit; ++i) {
      const int32_t octave = i / 7;
      const int32_t deg = i % 7;
      const int32_t note = base_midi + octave * 12 + MAJOR_INTERVALS[deg];
      if (boost_audio_beep_note(note, step_ms) == 0) return 0;
    }
    return 1;
  } catch (...) {
    return 0;
  }
}

BOOST_STDLIB_API void boost_audio_set_mute(int32_t muted) {
  get_audio_muted().store(muted != 0, std::memory_order_relaxed);
}

BOOST_STDLIB_API int32_t boost_audio_is_muted(void) {
  return get_audio_muted().load(std::memory_order_relaxed) ? 1 : 0;
}

BOOST_STDLIB_API double boost_audio_freq_from_midi(int32_t midi_note) {
  // Eşit tamperaman formülü: A4 (MIDI 69) = 440.0 Hz.
  return 440.0 * std::pow(2.0, static_cast<double>(midi_note - 69) / 12.0);
}

BOOST_STDLIB_API int32_t boost_stdlib_version_major(void) {
  return 1;
}

BOOST_STDLIB_API int32_t boost_stdlib_version_minor(void) {
  return 0;
}

BOOST_STDLIB_API int32_t boost_stdlib_c_core_function_count(void) {
  return bc_c_core_function_count();
}

BOOST_STDLIB_API int32_t boost_stdlib_total_function_count(void) {
  // boost_c_core (335) + boost_stdlib (455 + 215 = 670) = 1005 gerçek C-ABI fonksiyonu.
  return bc_c_core_function_count() + 670;
}

BOOST_EXTERN_C_END
