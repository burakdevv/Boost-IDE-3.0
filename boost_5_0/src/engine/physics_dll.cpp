/**
 * @file    physics_dll.cpp
 * @module  Engine.Physics
 * @purpose Gercek 3B kati cisim (rigid-body) dunyasi, yercekimi/sekme/zemin duzlemi,
 *          impuls tepkisi ve AABB/kure isin secimi (raycast picking) saglar.
 */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "b5_api.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <mutex>
#include <vector>

namespace {

float dot3(B5Vec3 a, B5Vec3 b) noexcept {
  return a.x * b.x + a.y * b.y + a.z * b.z;
}

B5Vec3 add3(B5Vec3 a, B5Vec3 b) noexcept {
  return { a.x + b.x, a.y + b.y, a.z + b.z };
}

B5Vec3 sub3(B5Vec3 a, B5Vec3 b) noexcept {
  return { a.x - b.x, a.y - b.y, a.z - b.z };
}

B5Vec3 scale3(B5Vec3 a, float s) noexcept {
  return { a.x * s, a.y * s, a.z * s };
}

B5Vec3 normalize3(B5Vec3 v) noexcept {
  const float len_sq = dot3(v, v);
  if (len_sq <= 1e-12f) {
    return { 0.0f, 0.0f, 0.0f };
  }
  const float inv = 1.0f / std::sqrt(len_sq);
  return scale3(v, inv);
}

bool slab_axis(float origin, float dir, float min_v, float max_v,
               float& tmin, float& tmax, int axis, B5Vec3& hit_normal) noexcept {
  if (std::fabs(dir) < 1e-7f) {
    return origin >= min_v && origin <= max_v;
  }
  const float inv_d = 1.0f / dir;
  float t0 = (min_v - origin) * inv_d;
  float t1 = (max_v - origin) * inv_d;
  float sign = -1.0f;
  if (t0 > t1) {
    std::swap(t0, t1);
    sign = 1.0f;
  }
  if (t0 > tmin) {
    tmin = t0;
    hit_normal = { 0.0f, 0.0f, 0.0f };
    if (axis == 0) hit_normal.x = sign;
    else if (axis == 1) hit_normal.y = sign;
    else hit_normal.z = sign;
  }
  if (t1 < tmax) {
    tmax = t1;
  }
  return tmin <= tmax;
}

} // namespace

struct B5PhysWorld {
  float                    gravity_y = -9.81f;
  float                    ground_y  = 0.0f;
  uint32_t                 next_id   = 1;
  std::vector<B5RigidBody> bodies;
  std::mutex               mtx;
};

extern "C" {

B5_PHYSICS_API B5PhysWorldHandle b5_phys_create(float gravity_y, float ground_y) {
  try {
    auto w = std::make_unique<B5PhysWorld>();
    w->gravity_y = gravity_y;
    w->ground_y  = ground_y;
    return w.release();
  } catch (...) {
    return nullptr;
  }
}

B5_PHYSICS_API uint32_t b5_phys_add_box(B5PhysWorldHandle world,
                                        B5Vec3 pos, B5Vec3 half_extents,
                                        float mass, float restitution, uint32_t is_static) {
  if (!world) {
    return 0;
  }
  std::lock_guard<std::mutex> lock(world->mtx);
  B5RigidBody b{};
  b.id           = world->next_id++;
  b.is_static    = is_static ? 1u : 0u;
  b.position     = pos;
  b.velocity     = { 0.0f, 0.0f, 0.0f };
  b.half_extents = { std::max(0.001f, std::fabs(half_extents.x)),
                     std::max(0.001f, std::fabs(half_extents.y)),
                     std::max(0.001f, std::fabs(half_extents.z)) };
  b.mass         = (is_static || mass <= 0.0f) ? 0.0f : mass;
  b.restitution  = std::clamp(restitution, 0.0f, 1.0f);
  world->bodies.push_back(b);
  return b.id;
}

B5_PHYSICS_API int32_t b5_phys_get_body(B5PhysWorldHandle world, uint32_t body_id, B5RigidBody* out_body) {
  if (!world || !out_body || body_id == 0) {
    return B5_ERR_INVALID_ARG;
  }
  std::lock_guard<std::mutex> lock(world->mtx);
  for (const auto& b : world->bodies) {
    if (b.id == body_id) {
      *out_body = b;
      return B5_OK;
    }
  }
  return B5_ERR_NOT_FOUND;
}

B5_PHYSICS_API int32_t b5_phys_apply_impulse(B5PhysWorldHandle world, uint32_t body_id, B5Vec3 impulse) {
  if (!world || body_id == 0) {
    return B5_ERR_INVALID_ARG;
  }
  std::lock_guard<std::mutex> lock(world->mtx);
  for (auto& b : world->bodies) {
    if (b.id == body_id) {
      if (b.is_static || b.mass <= 0.0f) {
        return B5_OK;
      }
      const float inv_mass = 1.0f / b.mass;
      b.velocity = add3(b.velocity, scale3(impulse, inv_mass));
      return B5_OK;
    }
  }
  return B5_ERR_NOT_FOUND;
}

B5_PHYSICS_API void b5_phys_step(B5PhysWorldHandle world, float dt) {
  if (!world || dt <= 0.0f) {
    return;
  }
  // Kararlilik (stability) icin tek adimda maksimum 50 ms siniri uygula.
  const float step = std::min(dt, 0.05f);
  std::lock_guard<std::mutex> lock(world->mtx);

  for (auto& b : world->bodies) {
    if (b.is_static) { continue; }
    b.velocity.y += world->gravity_y * step;
    b.position = add3(b.position, scale3(b.velocity, step));

    // Zemin duzlemi carpismasi ve sekme (restitution)
    const float min_y = world->ground_y + b.half_extents.y;
    if (b.position.y < min_y) {
      b.position.y = min_y;
      if (b.velocity.y < 0.0f) {
        b.velocity.y = -b.velocity.y * b.restitution;
        if (std::fabs(b.velocity.y) < 0.08f) {
          b.velocity.y = 0.0f;
        }
      }
      // Hafif zemin surtunmesi
      b.velocity.x *= 0.96f;
      b.velocity.z *= 0.96f;
    }
  }

  // Basit ciftler arasi AABB itme ve impuls cozumu
  const size_t n = world->bodies.size();
  for (size_t i = 0; i < n; ++i) {
    for (size_t j = i + 1; j < n; ++j) {
      auto& a = world->bodies[i];
      auto& b = world->bodies[j];
      if (a.is_static && b.is_static) { continue; }

      const float dx = b.position.x - a.position.x;
      const float dy = b.position.y - a.position.y;
      const float dz = b.position.z - a.position.z;
      const float ox = (a.half_extents.x + b.half_extents.x) - std::fabs(dx);
      const float oy = (a.half_extents.y + b.half_extents.y) - std::fabs(dy);
      const float oz = (a.half_extents.z + b.half_extents.z) - std::fabs(dz);
      if (ox <= 0.0f || oy <= 0.0f || oz <= 0.0f) { continue; }

      B5Vec3 normal{ 0.0f, 0.0f, 0.0f };
      float pen = ox;
      if (ox <= oy && ox <= oz) {
        normal.x = dx < 0.0f ? -1.0f : 1.0f;
        pen = ox;
      } else if (oy <= ox && oy <= oz) {
        normal.y = dy < 0.0f ? -1.0f : 1.0f;
        pen = oy;
      } else {
        normal.z = dz < 0.0f ? -1.0f : 1.0f;
        pen = oz;
      }

      const float inv_a = a.is_static ? 0.0f : (1.0f / a.mass);
      const float inv_b = b.is_static ? 0.0f : (1.0f / b.mass);
      const float inv_sum = inv_a + inv_b;
      if (inv_sum <= 0.0f) { continue; }

      a.position = sub3(a.position, scale3(normal, pen * (inv_a / inv_sum)));
      b.position = add3(b.position, scale3(normal, pen * (inv_b / inv_sum)));

      const B5Vec3 rv = sub3(b.velocity, a.velocity);
      const float vn = dot3(rv, normal);
      if (vn > 0.0f) { continue; }
      const float e = std::min(a.restitution, b.restitution);
      const float jimp = -(1.0f + e) * vn / inv_sum;
      const B5Vec3 imp = scale3(normal, jimp);
      a.velocity = sub3(a.velocity, scale3(imp, inv_a));
      b.velocity = add3(b.velocity, scale3(imp, inv_b));
    }
  }
}

B5_PHYSICS_API int32_t b5_phys_raycast_aabb(B5Vec3 origin, B5Vec3 dir, B5Aabb box, B5RayHit* out_hit) {
  if (!out_hit) {
    return B5_ERR_INVALID_ARG;
  }
  std::memset(out_hit, 0, sizeof(*out_hit));
  const B5Vec3 d = normalize3(dir);
  if (dot3(d, d) < 1e-6f) {
    return B5_ERR_INVALID_ARG;
  }
  float tmin = 0.0f;
  float tmax = std::numeric_limits<float>::max();
  B5Vec3 normal{ 0.0f, 0.0f, 0.0f };

  if (!slab_axis(origin.x, d.x, box.min_pt.x, box.max_pt.x, tmin, tmax, 0, normal) ||
      !slab_axis(origin.y, d.y, box.min_pt.y, box.max_pt.y, tmin, tmax, 1, normal) ||
      !slab_axis(origin.z, d.z, box.min_pt.z, box.max_pt.z, tmin, tmax, 2, normal)) {
    return B5_OK;
  }
  if (tmax < 0.0f) {
    return B5_OK;
  }
  out_hit->hit      = 1u;
  out_hit->distance = tmin;
  out_hit->point    = add3(origin, scale3(d, tmin));
  out_hit->normal   = normal;
  return B5_OK;
}

B5_PHYSICS_API int32_t b5_phys_raycast_sphere(B5Vec3 origin, B5Vec3 dir, B5Vec3 center, float radius, B5RayHit* out_hit) {
  if (!out_hit || radius < 0.0f) {
    return B5_ERR_INVALID_ARG;
  }
  std::memset(out_hit, 0, sizeof(*out_hit));
  const B5Vec3 d = normalize3(dir);
  if (dot3(d, d) < 1e-6f) {
    return B5_ERR_INVALID_ARG;
  }
  const B5Vec3 oc = sub3(origin, center);
  const float b = dot3(oc, d);
  const float c = dot3(oc, oc) - radius * radius;
  const float disc = b * b - c;
  if (disc < 0.0f) {
    return B5_OK;
  }
  const float sq = std::sqrt(disc);
  float t = -b - sq;
  if (t < 0.0f) {
    t = -b + sq;
  }
  if (t < 0.0f) {
    return B5_OK;
  }
  out_hit->hit      = 1u;
  out_hit->distance = t;
  out_hit->point    = add3(origin, scale3(d, t));
  out_hit->normal   = normalize3(sub3(out_hit->point, center));
  return B5_OK;
}

B5_PHYSICS_API int32_t b5_phys_raycast_world(B5PhysWorldHandle world, B5Vec3 origin, B5Vec3 dir, B5RayHit* out_hit) {
  if (!world || !out_hit) {
    return B5_ERR_INVALID_ARG;
  }
  std::memset(out_hit, 0, sizeof(*out_hit));
  float best_dist = std::numeric_limits<float>::max();

  std::lock_guard<std::mutex> lock(world->mtx);
  for (const auto& body : world->bodies) {
    const B5Aabb box{
      sub3(body.position, body.half_extents),
      add3(body.position, body.half_extents)
    };
    B5RayHit h{};
    if (b5_phys_raycast_aabb(origin, dir, box, &h) == B5_OK && h.hit && h.distance < best_dist) {
      best_dist = h.distance;
      h.body_id = body.id;
      *out_hit  = h;
    }
  }
  return B5_OK;
}

B5_PHYSICS_API void b5_phys_destroy(B5PhysWorldHandle world) {
  delete world;
}

} // extern "C"
