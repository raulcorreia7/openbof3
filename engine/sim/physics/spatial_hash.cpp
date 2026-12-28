#include <engine/sim/spatial_hash.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace sim {
namespace {

using namespace core;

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

[[nodiscard]] bool IsFiniteVec3(Vec3 v) noexcept {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}
[[nodiscard]] bool IsFiniteAabb(const Bounds& b) noexcept {
    return b.Valid() && IsFiniteVec3(b.min) && IsFiniteVec3(b.max);
}
[[nodiscard]] i32 FloorCell(f64 v, f64 cs) noexcept {
    return static_cast<i32>(
        std::clamp(std::floor(v / cs), static_cast<f64>(kMinCellInt), static_cast<f64>(kMaxCellInt)));
}
template <typename Fn> void ForEachCell(const IVec3& lo, const IVec3& hi, Fn&& fn) {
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
[[nodiscard]] u64 RangeVolume(const IVec3& lo, const IVec3& hi) noexcept {
    constexpr u64 kMaxU64 = std::numeric_limits<u64>::max();
    u64 vol = 1u;
    for (i32 a = 0; a < kAxes; ++a) {
        const i64 span = static_cast<i64>(hi[a]) - static_cast<i64>(lo[a]) + 1;
        if (span <= 0) return 0u;
        vol = (vol > kMaxU64 / static_cast<u64>(span)) ? kMaxU64 : vol * static_cast<u64>(span);
    }
    return vol;
}
template <typename Fn> void VisitCell(const auto& cells, const auto& entries, const IVec3& c, u64 stamp, Fn&& fn) {
    const auto it = cells.find(c);
    if (it == cells.end()) return;
    for (const usize slot : it->second) {
        const auto& e = entries[slot];
        if (e.query_stamp == stamp) continue;
        e.query_stamp = stamp;
        if (e.id != kInvalidSpatialId) fn(e);
    }
}
template <typename Pred>
void QueryRange(const auto& cells, const auto& entries, const IVec3& lo, const IVec3& hi, u64 stamp, Pred&& matches,
                std::vector<u64>& out) {
    if (lo.x > hi.x || lo.y > hi.y || lo.z > hi.z) return;
    if (RangeVolume(lo, hi) > entries.size()) {
        for (const auto& e : entries) {
            if (e.id == kInvalidSpatialId || e.query_stamp == stamp) continue;
            e.query_stamp = stamp;
            if (matches(e.bounds)) out.push_back(e.id);
        }
        return;
    }
    ForEachCell(lo, hi, [&](const IVec3& c) {
        VisitCell(cells, entries, c, stamp, [&](const auto& e) {
            if (matches(e.bounds)) out.push_back(e.id);
        });
    });
}

template <typename Pred>
void QueryOversized(const std::vector<usize>& oversized_slots, const auto& entries, u64 stamp, Pred&& matches,
                    std::vector<u64>& out) {
    for (const usize slot : oversized_slots) {
        const auto& e = entries[slot];
        if (e.id == kInvalidSpatialId || e.query_stamp == stamp) continue;
        e.query_stamp = stamp;
        if (matches(e.bounds)) out.push_back(e.id);
    }
}
[[nodiscard]] bool ClipRay(const DVec3& o, const DVec3& d, const IVec3& lo, const IVec3& hi, f64 cs, f64 md, f64& t0,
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
[[nodiscard]] DDAState InitDda(const DVec3& orig, const DVec3& dir, f64 cs, f64 t_start) noexcept {
    DDAState s{};
    for (i32 a = 0; a < kAxes; ++a) {
        const f64 start = orig[a] + dir[a] * t_start;
        s.cell[a] = FloorCell(start, cs);
        if (dir[a] == 0.0) continue;
        const i32 sgn = (dir[a] > 0.0) ? 1 : -1;
        s.step[a] = sgn;
        s.t_max[a] = t_start + ((static_cast<f64>(s.cell[a]) + (sgn > 0 ? 1.0 : 0.0)) * cs - start) / dir[a];
        s.t_delta[a] = static_cast<f64>(sgn) * cs / dir[a];
    }
    return s;
}
[[nodiscard]] bool StepDda(DDAState& s, f64 t_limit, const IVec3& lo, const IVec3& hi) noexcept {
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
    : m_cell_size((cell_size > 0.0f && std::isfinite(cell_size)) ? cell_size : kDefaultSpatialCellSize) {}

IVec3 SpatialHashGrid::WorldToCell(Vec3 p) const noexcept {
    const auto cs = static_cast<f64>(m_cell_size);
    return IVec3{FloorCell(p.x, cs), FloorCell(p.y, cs), FloorCell(p.z, cs)};
}

u64 SpatialHashGrid::NextQueryStamp() const noexcept {
    if (m_query_stamp == std::numeric_limits<u64>::max()) {
        for (const Entry& e : m_entries) e.query_stamp = 0u;
        m_query_stamp = 0u;
    }
    return ++m_query_stamp;
}

void SpatialHashGrid::LinkSlot(usize slot, const IVec3& min_c, const IVec3& max_c) {
    ForEachCell(min_c, max_c, [&](const IVec3& c) { m_cells[c].push_back(slot); });
    m_occupied_min_cell = m_has_occupied_bounds ? math::Min(m_occupied_min_cell, min_c) : min_c;
    m_occupied_max_cell = m_has_occupied_bounds ? math::Max(m_occupied_max_cell, max_c) : max_c;
    m_has_occupied_bounds = true;
}

void SpatialHashGrid::UnlinkSlot(usize slot, const IVec3& min_c, const IVec3& max_c) {
    ForEachCell(min_c, max_c, [&](const IVec3& c) {
        const auto it = m_cells.find(c);
        if (it == m_cells.end()) return;
        std::vector<usize>& b = it->second;
        if (const auto pos = std::ranges::find(b, slot); pos != b.end()) {
            *pos = b.back();
            b.pop_back();
        }
        if (b.empty()) m_cells.erase(it);
    });
}

void SpatialHashGrid::LinkOversized(usize slot) {
    m_oversized_slots.push_back(slot);
}

void SpatialHashGrid::UnlinkOversized(usize slot) noexcept {
    if (const auto pos = std::ranges::find(m_oversized_slots, slot); pos != m_oversized_slots.end()) {
        *pos = m_oversized_slots.back();
        m_oversized_slots.pop_back();
    }
}

void SpatialHashGrid::insert(u64 id, const Bounds& bounds) {
    if (id == kInvalidSpatialId || !IsFiniteAabb(bounds)) return;
    Update(id, bounds);
}

void SpatialHashGrid::Update(u64 id, const Bounds& bounds) {
    if (id == kInvalidSpatialId) return;
    const auto it = m_id_to_slot.find(id);
    if (!IsFiniteAabb(bounds)) {
        if (it != m_id_to_slot.end()) Remove(id);
        return;
    }
    const IVec3 min_c = WorldToCell(bounds.min);
    const IVec3 max_c = WorldToCell(bounds.max);
    const bool oversized = RangeVolume(min_c, max_c) > kSpatialMaxCellsPerEntry;
    const Entry next{id, bounds, min_c, max_c, 0u, oversized};
    if (it == m_id_to_slot.end()) {
        usize slot = m_entries.size();
        if (m_free_slots.empty())
            m_entries.push_back(next);
        else {
            slot = m_free_slots.back();
            m_free_slots.pop_back();
            m_entries[slot] = next;
        }
        if (oversized)
            LinkOversized(slot);
        else
            LinkSlot(slot, min_c, max_c);
        m_id_to_slot.emplace(id, slot);
        return;
    }
    Entry& e = m_entries[it->second];
    if (oversized && e.oversized) {
        e.bounds = bounds;
        return;
    }
    if (!oversized && !e.oversized && min_c == e.min_cell && max_c == e.max_cell) {
        e.bounds = bounds;
        return;
    }
    if (e.oversized)
        UnlinkOversized(it->second);
    else
        UnlinkSlot(it->second, e.min_cell, e.max_cell);
    e = next;
    if (oversized)
        LinkOversized(it->second);
    else
        LinkSlot(it->second, min_c, max_c);
    if (m_cells.empty()) m_has_occupied_bounds = false;
}

void SpatialHashGrid::Remove(u64 id) {
    const auto it = m_id_to_slot.find(id);
    if (it == m_id_to_slot.end()) return;
    Entry& e = m_entries[it->second];
    if (e.oversized)
        UnlinkOversized(it->second);
    else
        UnlinkSlot(it->second, e.min_cell, e.max_cell);
    e.id = kInvalidSpatialId;
    e.query_stamp = 0u;
    e.oversized = false;
    m_free_slots.push_back(it->second);
    m_id_to_slot.erase(it);
    if (m_cells.empty()) m_has_occupied_bounds = false;
}
void SpatialHashGrid::clear() noexcept {
    m_cells.clear();
    m_id_to_slot.clear();
    m_entries.clear();
    m_free_slots.clear();
    m_oversized_slots.clear();
    m_occupied_min_cell = m_occupied_max_cell = IVec3{0};
    m_has_occupied_bounds = false;
    m_query_stamp = 0u;
}
void SpatialHashGrid::QueryAabb(const Bounds& box, std::vector<u64>& out) const {
    out.clear();
    if ((!m_has_occupied_bounds && m_oversized_slots.empty()) || !IsFiniteAabb(box)) return;
    const u64 stamp = NextQueryStamp();
    const auto matches = [&](const Bounds& b) { return b.Intersects(box); };
    if (m_has_occupied_bounds) {
        QueryRange(m_cells, m_entries, math::Max(WorldToCell(box.min), m_occupied_min_cell),
                   math::Min(WorldToCell(box.max), m_occupied_max_cell), stamp, matches, out);
    }
    QueryOversized(m_oversized_slots, m_entries, stamp, matches, out);
}
void SpatialHashGrid::QuerySphere(const Sphere& sphere, std::vector<u64>& out) const {
    out.clear();
    if ((!m_has_occupied_bounds && m_oversized_slots.empty()) || !(sphere.radius >= 0.0f) ||
        !std::isfinite(sphere.radius) || !IsFiniteVec3(sphere.center))
        return;
    const Bounds box{sphere.center - Vec3{sphere.radius}, sphere.center + Vec3{sphere.radius}};
    if (!IsFiniteAabb(box)) return;
    const u64 stamp = NextQueryStamp();
    const auto matches = [&](const Bounds& b) { return sphere.Intersects(b); };
    if (m_has_occupied_bounds) {
        QueryRange(m_cells, m_entries, math::Max(WorldToCell(box.min), m_occupied_min_cell),
                   math::Min(WorldToCell(box.max), m_occupied_max_cell), stamp, matches, out);
    }
    QueryOversized(m_oversized_slots, m_entries, stamp, matches, out);
}

void SpatialHashGrid::Raycast(const Ray& ray, f32 max_distance, std::vector<SpatialRayHit>& out) const {
    out.clear();
    if ((!m_has_occupied_bounds && m_oversized_slots.empty()) || !(max_distance >= 0.0f) ||
        !std::isfinite(max_distance) || !IsFiniteVec3(ray.origin) || !IsFiniteVec3(ray.dir)) {
        return;
    }
    const DVec3 raw_dir{ray.dir};
    const f64 len_sq = math::Dot(raw_dir, raw_dir);
    if (!(len_sq > kRayMinDirLenSq) || !std::isfinite(len_sq)) return;
    const DVec3 orig{ray.origin};
    const DVec3 dir = raw_dir / std::sqrt(len_sq);
    const Ray unit{ray.origin, Vec3{dir}};
    const u64 stamp = NextQueryStamp();
    if (m_has_occupied_bounds) {
        const auto cs = static_cast<f64>(m_cell_size);
        f64 t0 = 0.0;
        f64 t1 = 0.0;
        if (ClipRay(orig, dir, m_occupied_min_cell, m_occupied_max_cell, cs, max_distance, t0, t1)) {
            const f64 t_limit = t1 + kRayDistEps * std::max(1.0, cs);
            DDAState dda = InitDda(orig, dir, cs, std::max(0.0, t0 - kRayClipPad * cs));
            for (u32 step = 0u; step < kSpatialRayMaxSteps; ++step) {
                VisitCell(m_cells, m_entries, dda.cell, stamp, [&](const Entry& e) {
                    if (const Opt<f32> t = IntersectRayAabb(unit, e.bounds); t.has_value() && *t <= max_distance) {
                        out.push_back(SpatialRayHit{e.id, *t});
                    }
                });
                if (!StepDda(dda, t_limit, m_occupied_min_cell, m_occupied_max_cell)) break;
            }
        }
    }
    for (const usize slot : m_oversized_slots) {
        const Entry& e = m_entries[slot];
        if (e.id == kInvalidSpatialId || e.query_stamp == stamp) continue;
        e.query_stamp = stamp;
        if (const Opt<f32> t = IntersectRayAabb(unit, e.bounds); t.has_value() && *t <= max_distance) {
            out.push_back(SpatialRayHit{e.id, *t});
        }
    }
    std::ranges::sort(out, [](const SpatialRayHit& a, const SpatialRayHit& b) {
        return (a.distance != b.distance) ? (a.distance < b.distance) : (a.id < b.id);
    });
}

} // namespace sim
