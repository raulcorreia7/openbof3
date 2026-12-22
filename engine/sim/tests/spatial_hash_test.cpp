#include <engine/base/rng.hpp>
#include <engine/sim/spatial_hash.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <doctest/doctest.h>
#include <limits>
#include <new>
#include <vector>

#if !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
namespace {
thread_local bool g_track_spatial_allocs = false;
std::atomic<core::u64> g_spatial_alloc_count{0u};
} // namespace

  #if defined(__GNUC__) || defined(__clang__)
    #define SPATIAL_TEST_NOINLINE __attribute__((noinline))
  #else
    #define SPATIAL_TEST_NOINLINE
  #endif

SPATIAL_TEST_NOINLINE void* operator new(core::usize size) {
    if (g_track_spatial_allocs) {
        g_spatial_alloc_count.fetch_add(1u, std::memory_order_relaxed);
    }
    void* p = std::malloc(size == 0u ? 1u : size);
    if (p == nullptr) throw std::bad_alloc();
    return p;
}
SPATIAL_TEST_NOINLINE void operator delete(void* ptr) noexcept {
    std::free(ptr);
}
SPATIAL_TEST_NOINLINE void operator delete(void* ptr, core::usize) noexcept {
    std::free(ptr);
}
#endif

namespace {

using core::AABB3D;
using core::f32;
using core::Ray3D;
using core::Sphere3D;
using core::u32;
using core::u64;
using core::usize;
using core::Vec3;
using core::Xoshiro256PlusPlus;
using sim::SpatialHashGrid;
using sim::SpatialRayHit;

struct OracleItem {
    entt::entity entity = entt::null;
    AABB3D bounds{};
};

constexpr u64 kOracleSeed = 0x51A71A1C0FFEE123ULL;
constexpr usize kOracleEntityCount = 560u;
constexpr usize kOracleQueryCount = 80u;
constexpr usize kSteadyStateFrames = 120u;
constexpr usize kSteadyStateEntityCount = 256u;
constexpr usize kInitialReserve = 1024u;
constexpr f32 kOracleCellSize = 4.0f;
constexpr f32 kWorldSpan = 48.0f;
constexpr f32 kHalfExtentMin = 0.25f;
constexpr f32 kHalfExtentRange = 3.5f;
constexpr f32 kLargeBoxHalfExtent = 6.5f;
constexpr f32 kQueryHalfExtentMin = 0.5f;
constexpr f32 kQueryHalfExtentRange = 12.0f;
constexpr f32 kQueryRadiusMin = 0.5f;
constexpr f32 kQueryRadiusRange = 14.0f;
constexpr f32 kRayMaxDistMin = 4.0f;
constexpr f32 kRayMaxDistRange = 90.0f;
constexpr f32 kRayDistanceEps = 1e-4f;
constexpr f32 kMinRandomDirLenSq = 1e-6f;
constexpr f32 kCustomCellSize = 2.5f;
constexpr f32 kLargeMultiCellSpan = 9.0f;

[[nodiscard]] f32 rand_range(Xoshiro256PlusPlus& rng, f32 lo, f32 hi) noexcept {
    return lo + (hi - lo) * rng.next_f32();
}

[[nodiscard]] Vec3 rand_vec3(Xoshiro256PlusPlus& rng, f32 lo, f32 hi) noexcept {
    return Vec3{rand_range(rng, lo, hi), rand_range(rng, lo, hi), rand_range(rng, lo, hi)};
}

[[nodiscard]] Vec3 rand_unit_dir(Xoshiro256PlusPlus& rng) noexcept {
    for (;;) {
        const Vec3 v = rand_vec3(rng, -1.0f, 1.0f);
        const f32 len_sq = v.x * v.x + v.y * v.y + v.z * v.z;
        if (len_sq > kMinRandomDirLenSq) {
            return v / std::sqrt(len_sq);
        }
    }
}

[[nodiscard]] AABB3D make_box(Vec3 center, Vec3 half_extents) noexcept {
    return AABB3D{center - half_extents, center + half_extents};
}

void sort_entities(std::vector<entt::entity>& entities) {
    std::ranges::sort(entities,
                      [](entt::entity a, entt::entity b) { return entt::to_integral(a) < entt::to_integral(b); });
}

void check_ray_hits_equal(const std::vector<SpatialRayHit>& actual, const std::vector<SpatialRayHit>& expected) {
    REQUIRE(actual.size() == expected.size());
    for (usize i = 0u; i < actual.size(); ++i) {
        CHECK(actual[i].entity == expected[i].entity);
        CHECK(std::abs(actual[i].distance - expected[i].distance) <= kRayDistanceEps);
    }
}

TEST_CASE("spatial_hash: cell_size sanitization, insert, update, remove, and clear") {
    constexpr f32 kNegativeCellSize = -2.0f;
    const f32 nan = std::numeric_limits<f32>::quiet_NaN();
    const f32 inf = std::numeric_limits<f32>::infinity();

    CHECK(SpatialHashGrid{0.0f}.cell_size() == sim::kDefaultSpatialCellSize);
    CHECK(SpatialHashGrid{kNegativeCellSize}.cell_size() == sim::kDefaultSpatialCellSize);
    CHECK(SpatialHashGrid{nan}.cell_size() == sim::kDefaultSpatialCellSize);
    CHECK(SpatialHashGrid{inf}.cell_size() == sim::kDefaultSpatialCellSize);

    SpatialHashGrid grid{kCustomCellSize};
    CHECK(grid.cell_size() == kCustomCellSize);
    CHECK(grid.entity_count() == 0u);
    CHECK(grid.cell_count() == 0u);

    const auto e1 = static_cast<entt::entity>(1u);
    const auto e2 = static_cast<entt::entity>(2u);

    // Multi-cell box spanning negative and positive coordinates.
    const AABB3D large_box = make_box(Vec3{-1.0f, 0.5f, 0.0f}, Vec3{kLargeMultiCellSpan});
    grid.insert(e1, large_box);
    CHECK(grid.contains(e1));
    CHECK(grid.entity_count() == 1u);
    CHECK(grid.cell_count() > 1u);

    // Deduplicated query returns e1 exactly once even though it spans many cells.
    std::vector<entt::entity> hits;
    grid.query_aabb(large_box, hits);
    REQUIRE(hits.size() == 1u);
    CHECK(hits[0u] == e1);

    // Same-cell fast-path update keeps cell count identical and updates exact bounds.
    const AABB3D small_a = make_box(Vec3{1.0f, 1.0f, 1.0f}, Vec3{0.25f});
    grid.insert(e2, small_a);
    const usize cells_before = grid.cell_count();
    const AABB3D small_b = make_box(Vec3{1.5f, 1.25f, 1.5f}, Vec3{0.2f});
    grid.update(e2, small_b);
    CHECK(grid.cell_count() == cells_before);
    grid.query_aabb(make_box(Vec3{0.8f, 0.8f, 0.8f}, Vec3{0.05f}), hits);
    CHECK(std::ranges::find(hits, e2) == hits.end());
    grid.query_aabb(make_box(Vec3{1.5f, 1.25f, 1.5f}, Vec3{0.05f}), hits);
    CHECK(std::ranges::find(hits, e2) != hits.end());

    // Cross-cell move updates occupancy cleanly.
    constexpr f32 kFarCoord = 50.0f;
    const AABB3D far_box = make_box(Vec3{kFarCoord, -kFarCoord, kFarCoord}, Vec3{0.5f});
    grid.update(e2, far_box);
    grid.query_aabb(small_b, hits);
    CHECK(std::ranges::find(hits, e2) == hits.end());
    grid.query_aabb(far_box, hits);
    REQUIRE(hits.size() == 1u);
    CHECK(hits[0u] == e2);

    // Remove frees cells cleanly.
    grid.remove(e1);
    grid.remove(e2);
    CHECK(!grid.contains(e1));
    CHECK(!grid.contains(e2));
    CHECK(grid.entity_count() == 0u);
    CHECK(grid.cell_count() == 0u);

    // Re-insert into reused free slots and clear.
    grid.insert(e1, small_a);
    grid.insert(e2, far_box);
    CHECK(grid.entity_count() == 2u);
    grid.clear();
    CHECK(grid.entity_count() == 0u);
    CHECK(grid.cell_count() == 0u);
    CHECK(grid.cell_size() == kCustomCellSize);
}

TEST_CASE("spatial_hash: degenerate and non-finite inputs are safe") {
    const f32 nan = std::numeric_limits<f32>::quiet_NaN();
    const f32 inf = std::numeric_limits<f32>::infinity();

    SpatialHashGrid grid{kOracleCellSize};
    const auto e1 = static_cast<entt::entity>(10u);
    const auto e2 = static_cast<entt::entity>(11u);

    grid.insert(entt::null, make_box(Vec3{0.0f}, Vec3{1.0f}));
    grid.insert(e1, AABB3D{Vec3{2.0f}, Vec3{1.0f}});
    grid.insert(e1, AABB3D{Vec3{nan}, Vec3{1.0f}});
    grid.insert(e1, AABB3D{Vec3{-inf}, Vec3{1.0f}});
    CHECK(grid.entity_count() == 0u);

    const AABB3D valid = make_box(Vec3{-2.0f, 3.0f, -4.0f}, Vec3{1.0f});
    grid.insert(e2, valid);
    REQUIRE(grid.contains(e2));

    std::vector<entt::entity> hits;
    grid.query_aabb(AABB3D{Vec3{5.0f}, Vec3{1.0f}}, hits);
    CHECK(hits.empty());
    grid.query_aabb(AABB3D{Vec3{nan}, Vec3{1.0f}}, hits);
    CHECK(hits.empty());
    grid.query_sphere(Sphere3D{Vec3{0.0f}, -1.0f}, hits);
    CHECK(hits.empty());
    grid.query_sphere(Sphere3D{Vec3{nan}, 5.0f}, hits);
    CHECK(hits.empty());

    std::vector<SpatialRayHit> ray_hits;
    constexpr f32 kRayLen = 100.0f;
    grid.raycast(Ray3D{Vec3{0.0f}, Vec3{0.0f}}, kRayLen, ray_hits);
    CHECK(ray_hits.empty());
    grid.raycast(Ray3D{Vec3{0.0f}, Vec3{nan, 1.0f, 0.0f}}, kRayLen, ray_hits);
    CHECK(ray_hits.empty());
    grid.raycast(Ray3D{Vec3{inf, 0.0f, 0.0f}, Vec3{1.0f, 0.0f, 0.0f}}, kRayLen, ray_hits);
    CHECK(ray_hits.empty());
    grid.raycast(Ray3D{Vec3{0.0f}, Vec3{1.0f, 0.0f, 0.0f}}, -1.0f, ray_hits);
    CHECK(ray_hits.empty());
    grid.raycast(Ray3D{Vec3{0.0f}, Vec3{1.0f, 0.0f, 0.0f}}, inf, ray_hits);
    CHECK(ray_hits.empty());

    // Updating an existing entity with invalid bounds removes it safely.
    grid.update(e2, AABB3D{Vec3{nan}, Vec3{1.0f}});
    CHECK(!grid.contains(e2));
    CHECK(grid.entity_count() == 0u);
}

TEST_CASE("spatial_hash: brute-force oracle equivalence on 560 deterministic entities") {
    Xoshiro256PlusPlus rng{kOracleSeed};
    SpatialHashGrid grid{kOracleCellSize};
    std::vector<OracleItem> oracle;
    oracle.reserve(kOracleEntityCount);

    for (usize i = 0u; i < kOracleEntityCount; ++i) {
        const auto entity = static_cast<entt::entity>(i + 1u);
        const Vec3 center = rand_vec3(rng, -kWorldSpan, kWorldSpan);
        const bool make_large = (i % 19u == 0u);
        const Vec3 half =
            make_large ? Vec3{kLargeBoxHalfExtent} : rand_vec3(rng, kHalfExtentMin, kHalfExtentMin + kHalfExtentRange);
        const AABB3D bounds = make_box(center, half);
        grid.insert(entity, bounds);
        oracle.push_back(OracleItem{entity, bounds});
    }

    // Exercise updates and removals before querying.
    constexpr usize kMutateCount = 120u;
    for (usize i = 0u; i < kMutateCount; ++i) {
        const auto idx = static_cast<usize>(rng.range(0u, oracle.size() - 1u));
        const Vec3 center = rand_vec3(rng, -kWorldSpan, kWorldSpan);
        const Vec3 half = rand_vec3(rng, kHalfExtentMin, kHalfExtentMin + kHalfExtentRange);
        oracle[idx].bounds = make_box(center, half);
        grid.update(oracle[idx].entity, oracle[idx].bounds);
    }

    constexpr usize kRemoveCount = 40u;
    for (usize i = 0u; i < kRemoveCount; ++i) {
        const auto idx = static_cast<usize>(rng.range(0u, oracle.size() - 1u));
        grid.remove(oracle[idx].entity);
        oracle[idx] = oracle.back();
        oracle.pop_back();
    }

    std::vector<entt::entity> actual_ids;
    std::vector<entt::entity> expected_ids;
    std::vector<SpatialRayHit> actual_rays;
    std::vector<SpatialRayHit> expected_rays;
    actual_ids.reserve(kInitialReserve);
    expected_ids.reserve(kInitialReserve);
    actual_rays.reserve(kInitialReserve);
    expected_rays.reserve(kInitialReserve);

    for (usize q = 0u; q < kOracleQueryCount; ++q) {
        const AABB3D query_box = make_box(rand_vec3(rng, -kWorldSpan, kWorldSpan),
                                          rand_vec3(rng, kQueryHalfExtentMin, kQueryHalfExtentRange));
        grid.query_aabb(query_box, actual_ids);
        expected_ids.clear();
        for (const OracleItem& item : oracle) {
            if (item.bounds.intersects(query_box)) expected_ids.push_back(item.entity);
        }
        sort_entities(actual_ids);
        sort_entities(expected_ids);
        CHECK(actual_ids == expected_ids);

        const Sphere3D sphere{rand_vec3(rng, -kWorldSpan, kWorldSpan),
                              rand_range(rng, kQueryRadiusMin, kQueryRadiusRange)};
        grid.query_sphere(sphere, actual_ids);
        expected_ids.clear();
        for (const OracleItem& item : oracle) {
            if (sphere.intersects(item.bounds)) expected_ids.push_back(item.entity);
        }
        sort_entities(actual_ids);
        sort_entities(expected_ids);
        CHECK(actual_ids == expected_ids);

        const Ray3D ray{rand_vec3(rng, -kWorldSpan * 1.5f, kWorldSpan * 1.5f), rand_unit_dir(rng)};
        const f32 max_dist = rand_range(rng, kRayMaxDistMin, kRayMaxDistMin + kRayMaxDistRange);
        grid.raycast(ray, max_dist, actual_rays);
        expected_rays.clear();
        for (const OracleItem& item : oracle) {
            if (const auto hit_t = core::intersect_ray_aabb(ray, item.bounds);
                hit_t.has_value() && *hit_t <= max_dist) {
                expected_rays.push_back(SpatialRayHit{item.entity, *hit_t});
            }
        }
        std::ranges::sort(expected_rays, [](const SpatialRayHit& a, const SpatialRayHit& b) {
            if (a.distance != b.distance) return a.distance < b.distance;
            return entt::to_integral(a.entity) < entt::to_integral(b.entity);
        });
        check_ray_hits_equal(actual_rays, expected_rays);
    }
}

TEST_CASE("spatial_hash: raycast handles negative coords, non-unit dirs, and ascending order") {
    constexpr f32 kRayLen = 50.0f;
    constexpr f32 kDirScale = 3.0f;
    SpatialHashGrid grid{kOracleCellSize};
    const auto far_e = static_cast<entt::entity>(1u);
    const auto near_e = static_cast<entt::entity>(2u);
    grid.insert(far_e, make_box(Vec3{-12.0f, 0.0f, 0.0f}, Vec3{1.0f}));
    grid.insert(near_e, make_box(Vec3{-4.0f, 0.0f, 0.0f}, Vec3{1.0f}));

    std::vector<SpatialRayHit> hits;
    grid.raycast(Ray3D{Vec3{2.0f, 0.0f, 0.0f}, Vec3{-kDirScale, 0.0f, 0.0f}}, kRayLen, hits);
    REQUIRE(hits.size() == 2u);
    CHECK(hits[0u].entity == near_e);
    CHECK(std::abs(hits[0u].distance - 5.0f) <= kRayDistanceEps);
    CHECK(hits[1u].entity == far_e);
    CHECK(std::abs(hits[1u].distance - 13.0f) <= kRayDistanceEps);
}

TEST_CASE("spatial_hash: zero steady-state heap allocations over 120 query frames") {
    Xoshiro256PlusPlus rng{kOracleSeed ^ 0xA5A5A5A5ULL};
    SpatialHashGrid grid{kOracleCellSize};
    for (usize i = 0u; i < kSteadyStateEntityCount; ++i) {
        const auto entity = static_cast<entt::entity>(i + 1u);
        grid.insert(entity, make_box(rand_vec3(rng, -kWorldSpan, kWorldSpan), Vec3{kHalfExtentMin + 1.0f}));
    }

    std::vector<entt::entity> entities;
    std::vector<SpatialRayHit> ray_hits;
    entities.reserve(kInitialReserve);
    ray_hits.reserve(kInitialReserve);

    const AABB3D query_box = make_box(Vec3{0.0f}, Vec3{kQueryHalfExtentRange});
    const Sphere3D query_sphere{Vec3{0.0f}, kQueryRadiusRange};
    const Ray3D query_ray{Vec3{-kWorldSpan, 0.0f, 0.0f}, Vec3{1.0f, 0.0f, 0.0f}};
    constexpr f32 kFrameRayLen = kWorldSpan * 2.0f;

    // Warm up query buffers before counting allocations.
    grid.query_aabb(query_box, entities);
    grid.query_sphere(query_sphere, entities);
    grid.raycast(query_ray, kFrameRayLen, ray_hits);

#if !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
    g_spatial_alloc_count.store(0u, std::memory_order_relaxed);
    g_track_spatial_allocs = true;
#endif
    for (usize frame = 0u; frame < kSteadyStateFrames; ++frame) {
        grid.query_aabb(query_box, entities);
        grid.query_sphere(query_sphere, entities);
        grid.raycast(query_ray, kFrameRayLen, ray_hits);
    }
#if !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
    g_track_spatial_allocs = false;
    CHECK(g_spatial_alloc_count.load(std::memory_order_relaxed) == 0u);
#endif
}

} // namespace
