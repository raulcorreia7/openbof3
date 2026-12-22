#include <engine/sim/spatial_hash.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace sim {
namespace {

using namespace core;
using DVec3 = glm::dvec3;

constexpr f64 kRayMinDirLenSq = 1e-16;
constexpr f64 kRayClipPad = 1e-4;
constexpr f64 kRayDistEps = 1e-4;
constexpr f64 kInf = std::numeric_limits<f64>::infinity();
constexpr i32 kMaxCellInt = std::numeric_limits<i32>::max();
constexpr i32 kMinCellInt = std::numeric_limits<i32>::min();
constexpr i32 kAxes = 3;

struct DDAState {
    IVec3 cell{};
    IVec3 step{};
    DVec3 t_max{kInf};
    DVec3 t_delta{kInf};
};

[[nodiscard]] bool is_finite_vec3(Vec3 v) noexcept {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}
[[nodiscard]] bool is_finite_aabb(const AABB3D& b) noexcept {
    return b.valid() && is_finite_vec3(b.min) && is_finite_vec3(b.max);
}
[[nodiscard]] i32 floor_cell(f64 v, f64 cs) noexcept {
    return static_cast<i32>(
        std::clamp(std::floor(v / cs), static_cast<f64>(kMinCellInt), static_cast<f64>(kMaxCellInt)));
}
template <typename Fn> void for_each_cell(const IVec3& lo, const IVec3& hi, Fn&& fn) {
    for (i32 z = lo.z; z <= hi.z; ++z) {
        for (i32 y = lo.y; y <= hi.y; ++y) {
            for (i32 x = lo.x; x <= hi.x; ++x) {
                fn(IVec3{x, y, z});
                if (x == kMaxCellInt) break;
            }
            if (y == kMaxCellInt) break;
        }
        if (z == kMaxCellInt) break;
    }
}
[[nodiscard]] u64 range_volume(const IVec3& lo, const IVec3& hi) noexcept {
    constexpr u64 kMaxU64 = std::numeric_limits<u64>::max();
    u64 vol = 1u;
    for (i32 a = 0; a < kAxes; ++a) {
        const i64 span = static_cast<i64>(hi[a]) - static_cast<i64>(lo[a]) + 1;
        if (span <= 0) return 0u;
        vol = (vol > kMaxU64 / static_cast<u64>(span)) ? kMaxU64 : vol * static_cast<u64>(span);
    }
    return vol;
}
template <typename Fn> void visit_cell(const auto& cells, const auto& entries, const IVec3& c, u64 stamp, Fn&& fn) {
    const auto it = cells.find(c);
    if (it == cells.end()) return;
    for (const usize slot : it->second) {
        const auto& e = entries[slot];
        if (e.query_stamp == stamp) continue;
        e.query_stamp = stamp;
        if (e.entity != entt::null) fn(e);
    }
}
template <typename Pred>
void query_range(const auto& cells, const auto& entries, const IVec3& lo, const IVec3& hi, u64 stamp, Pred&& matches,
                 std::vector<entt::entity>& out) {
    if (lo.x > hi.x || lo.y > hi.y || lo.z > hi.z) return;
    if (range_volume(lo, hi) > entries.size()) {
        for (const auto& e : entries)
            if (e.entity != entt::null && matches(e.bounds)) out.push_back(e.entity);
        return;
    }
    for_each_cell(lo, hi, [&](const IVec3& c) {
        visit_cell(cells, entries, c, stamp, [&](const auto& e) {
            if (matches(e.bounds)) out.push_back(e.entity);
        });
    });
}
[[nodiscard]] bool clip_ray(const DVec3& o, const DVec3& d, const IVec3& lo, const IVec3& hi, f64 cs, f64 md, f64& t0,
                            f64& t1) noexcept {
    t0 = 0.0;
    t1 = md;
    for (i32 a = 0; a < kAxes; ++a) {
        const f64 bmin = static_cast<f64>(lo[a]) * cs;
        const f64 bmax = (static_cast<f64>(hi[a]) + 1.0) * cs;
        if (d[a] == 0.0) {
            if (o[a] < bmin || o[a] > bmax) return false;
            continue;
        }
        const f64 inv = 1.0 / d[a];
        t0 = std::max(t0, std::min((bmin - o[a]) * inv, (bmax - o[a]) * inv));
        t1 = std::min(t1, std::max((bmin - o[a]) * inv, (bmax - o[a]) * inv));
        if (t0 > t1) return false;
    }
    return true;
}
[[nodiscard]] DDAState init_dda(const DVec3& orig, const DVec3& dir, f64 cs, f64 t_start) noexcept {
    DDAState s{};
    for (i32 a = 0; a < kAxes; ++a) {
        const f64 start = orig[a] + dir[a] * t_start;
        s.cell[a] = floor_cell(start, cs);
        if (dir[a] == 0.0) continue;
        const i32 sgn = (dir[a] > 0.0) ? 1 : -1;
        s.step[a] = sgn;
        s.t_max[a] = t_start + ((static_cast<f64>(s.cell[a]) + (sgn > 0 ? 1.0 : 0.0)) * cs - start) / dir[a];
        s.t_delta[a] = static_cast<f64>(sgn) * cs / dir[a];
    }
    return s;
}
[[nodiscard]] bool step_dda(DDAState& s, f64 t_limit, const IVec3& lo, const IVec3& hi) noexcept {
    i32 a = (s.t_max.y < s.t_max.x) ? 1 : 0;
    if (s.t_max.z < s.t_max[a]) a = 2;
    const i32 st = s.step[a];
    if (s.t_max[a] > t_limit || (st > 0 && s.cell[a] == kMaxCellInt) || (st < 0 && s.cell[a] == kMinCellInt))
        return false;
    s.cell[a] += st;
    if ((st > 0 && s.cell[a] > hi[a]) || (st < 0 && s.cell[a] < lo[a])) return false;
    s.t_max[a] += s.t_delta[a];
    return true;
}

} // namespace

SpatialHashGrid::SpatialHashGrid(f32 cell_size) noexcept
    : cell_size_((cell_size > 0.0f && std::isfinite(cell_size)) ? cell_size : kDefaultSpatialCellSize) {}

IVec3 SpatialHashGrid::world_to_cell(Vec3 p) const noexcept {
    const auto cs = static_cast<f64>(cell_size_);
    return IVec3{floor_cell(p.x, cs), floor_cell(p.y, cs), floor_cell(p.z, cs)};
}

u64 SpatialHashGrid::next_query_stamp() const noexcept {
    if (query_stamp_ == std::numeric_limits<u64>::max()) {
        for (const Entry& e : entries_) e.query_stamp = 0u;
        query_stamp_ = 0u;
    }
    return ++query_stamp_;
}

void SpatialHashGrid::link_slot(usize slot, const IVec3& min_c, const IVec3& max_c) {
    for_each_cell(min_c, max_c, [&](const IVec3& c) { cells_[c].push_back(slot); });
    occupied_min_cell_ = has_occupied_bounds_ ? glm::min(occupied_min_cell_, min_c) : min_c;
    occupied_max_cell_ = has_occupied_bounds_ ? glm::max(occupied_max_cell_, max_c) : max_c;
    has_occupied_bounds_ = true;
}

void SpatialHashGrid::unlink_slot(usize slot, const IVec3& min_c, const IVec3& max_c) {
    for_each_cell(min_c, max_c, [&](const IVec3& c) {
        const auto it = cells_.find(c);
        if (it == cells_.end()) return;
        std::vector<usize>& b = it->second;
        if (const auto pos = std::ranges::find(b, slot); pos != b.end()) {
            *pos = b.back();
            b.pop_back();
        }
        if (b.empty()) cells_.erase(it);
    });
}

void SpatialHashGrid::insert(entt::entity entity, const AABB3D& bounds) {
    if (entity == entt::null || !is_finite_aabb(bounds)) return;
    update(entity, bounds);
}

void SpatialHashGrid::update(entt::entity entity, const AABB3D& bounds) {
    if (entity == entt::null) return;
    const auto it = entity_to_slot_.find(entity);
    if (!is_finite_aabb(bounds)) {
        if (it != entity_to_slot_.end()) remove(entity);
        return;
    }
    const IVec3 min_c = world_to_cell(bounds.min);
    const IVec3 max_c = world_to_cell(bounds.max);
    const Entry next{entity, bounds, min_c, max_c, 0u};
    if (it == entity_to_slot_.end()) {
        usize slot = entries_.size();
        if (free_slots_.empty())
            entries_.push_back(next);
        else {
            slot = free_slots_.back();
            free_slots_.pop_back();
            entries_[slot] = next;
        }
        link_slot(slot, min_c, max_c);
        entity_to_slot_.emplace(entity, slot);
        return;
    }
    Entry& e = entries_[it->second];
    if (min_c == e.min_cell && max_c == e.max_cell) {
        e.bounds = bounds;
        return;
    }
    unlink_slot(it->second, e.min_cell, e.max_cell);
    e = next;
    link_slot(it->second, min_c, max_c);
}

void SpatialHashGrid::remove(entt::entity entity) {
    const auto it = entity_to_slot_.find(entity);
    if (it == entity_to_slot_.end()) return;
    Entry& e = entries_[it->second];
    unlink_slot(it->second, e.min_cell, e.max_cell);
    e.entity = entt::null;
    e.query_stamp = 0u;
    free_slots_.push_back(it->second);
    entity_to_slot_.erase(it);
    if (entity_to_slot_.empty()) has_occupied_bounds_ = false;
}
void SpatialHashGrid::clear() noexcept {
    cells_.clear();
    entity_to_slot_.clear();
    entries_.clear();
    free_slots_.clear();
    occupied_min_cell_ = occupied_max_cell_ = IVec3{0};
    has_occupied_bounds_ = false;
    query_stamp_ = 0u;
}
void SpatialHashGrid::query_aabb(const AABB3D& box, std::vector<entt::entity>& out) const {
    out.clear();
    if (!has_occupied_bounds_ || !is_finite_aabb(box)) return;
    query_range(
        cells_, entries_, glm::max(world_to_cell(box.min), occupied_min_cell_),
        glm::min(world_to_cell(box.max), occupied_max_cell_), next_query_stamp(),
        [&](const AABB3D& b) { return b.intersects(box); }, out);
}
void SpatialHashGrid::query_sphere(const Sphere3D& sphere, std::vector<entt::entity>& out) const {
    out.clear();
    if (!has_occupied_bounds_ || !(sphere.radius >= 0.0f) || !std::isfinite(sphere.radius) ||
        !is_finite_vec3(sphere.center))
        return;
    const AABB3D box{sphere.center - Vec3{sphere.radius}, sphere.center + Vec3{sphere.radius}};
    if (!is_finite_aabb(box)) return;
    query_range(
        cells_, entries_, glm::max(world_to_cell(box.min), occupied_min_cell_),
        glm::min(world_to_cell(box.max), occupied_max_cell_), next_query_stamp(),
        [&](const AABB3D& b) { return sphere.intersects(b); }, out);
}

void SpatialHashGrid::raycast(const Ray3D& ray, f32 max_distance, std::vector<SpatialRayHit>& out) const {
    out.clear();
    if (!has_occupied_bounds_ || !(max_distance >= 0.0f) || !std::isfinite(max_distance) ||
        !is_finite_vec3(ray.origin) || !is_finite_vec3(ray.dir)) {
        return;
    }
    const DVec3 raw_dir{ray.dir};
    const f64 len_sq = glm::dot(raw_dir, raw_dir);
    if (!(len_sq > kRayMinDirLenSq) || !std::isfinite(len_sq)) return;
    const DVec3 orig{ray.origin};
    const DVec3 dir = raw_dir / std::sqrt(len_sq);
    const auto cs = static_cast<f64>(cell_size_);
    f64 t0 = 0.0;
    f64 t1 = 0.0;
    if (!clip_ray(orig, dir, occupied_min_cell_, occupied_max_cell_, cs, max_distance, t0, t1)) return;
    const Ray3D unit{ray.origin, Vec3{dir}};
    const f64 t_limit = t1 + kRayDistEps * std::max(1.0, cs);
    DDAState dda = init_dda(orig, dir, cs, std::max(0.0, t0 - kRayClipPad * cs));
    const u64 stamp = next_query_stamp();
    for (u32 step = 0u; step < kSpatialRayMaxSteps; ++step) {
        visit_cell(cells_, entries_, dda.cell, stamp, [&](const Entry& e) {
            if (const Opt<f32> t = intersect_ray_aabb(unit, e.bounds); t.has_value() && *t <= max_distance) {
                out.push_back(SpatialRayHit{e.entity, *t});
            }
        });
        if (!step_dda(dda, t_limit, occupied_min_cell_, occupied_max_cell_)) break;
    }
    std::ranges::sort(out, [](const SpatialRayHit& a, const SpatialRayHit& b) {
        return (a.distance != b.distance) ? (a.distance < b.distance)
                                          : (entt::to_integral(a.entity) < entt::to_integral(b.entity));
    });
}

} // namespace sim
