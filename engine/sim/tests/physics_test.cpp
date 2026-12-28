#include <engine/core/random/rng.hpp>
#include <engine/core/strings.hpp>
#include <engine/sim/physics.hpp>
#include <engine/sim/runtime.hpp>
#include <engine/sim/spatial_hash.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <doctest/doctest.h>
#include <limits>
#include <new>
#include <vector>

namespace physics_test_section {

namespace {

using namespace sim;

PhysicsWorld MakeTestWorld(u32& out_char_id) {
    PhysicsWorld world;

    // 16x16 heightfield with gentle ramp on X
    Heightfield hf{};
    hf.width = 16;
    hf.depth = 16;
    hf.cell_size = 1.0f;
    hf.origin = Vec3{0.0f, 0.0f, 0.0f};
    hf.heights.resize(16u * 16u, 0.0f);
    for (u32 z = 0; z < 16; ++z) {
        for (u32 x = 0; x < 16; ++x) {
            hf.heights[z * 16u + x] = static_cast<f32>(x) * 0.2f; // gentle walkable slope
        }
    }
    world.SetHeightfield(std::move(hf));

    // Climbable step box at x=[3, 4], height 0.35 (<= 0.45 step_height)
    (void)world.AddStaticBox(Aabb{Vec3{3.0f, 0.0f, 3.0f}, Vec3{4.0f, 0.95f, 6.0f}});
    // Tall wall at x=[7, 8] spanning z=[0, 20] to test wall slide
    (void)world.AddStaticBox(Aabb{Vec3{7.0f, 0.0f, 0.0f}, Vec3{8.0f, 5.0f, 20.0f}});

    CharacterBody init{};
    init.position = Vec3{1.0f, 2.0f, 4.5f};
    out_char_id = world.CreateCharacter(init);
    return world;
}

TEST_CASE("physics_test: runtime owns optional physics and independent replay state") {
    sim::SimRuntime active;
    sim::SimRuntime other;
    CHECK(active.Physics() == nullptr);
    CHECK(other.Physics() == nullptr);

    auto& physics = active.EnablePhysics();
    CHECK(active.Physics() == &physics);
    const auto id = physics.CreateCharacter({});
    physics.Step(1.0f / 60.0f);
    CHECK(other.Physics() == nullptr);

    auto& replay = other.EnablePhysics();
    replay.Restore(physics.Snapshot());
    const auto next = physics.CreateCharacter({});
    CHECK(replay.CreateCharacter({}) == next);
    CHECK(replay.StateHash() == physics.StateHash());
    CHECK(replay.Character(id) != nullptr);
    CHECK(replay.TickIndex() == 1u);
}

TEST_CASE("physics_test: test_deterministic_replay_and_snapshot") {
    u32 id1 = 0;
    u32 id2 = 0;
    PhysicsWorld w1 = MakeTestWorld(id1);
    PhysicsWorld w2 = MakeTestWorld(id2);

    constexpr f32 kDt = 1.0f / 60.0f;
    PhysicsSnapshot mid_snap{};

    for (u32 tick = 0; tick < 180; ++tick) {
        CharacterInput in{};
        in.wish_velocity = Vec3{4.0f, 0.0f, 1.5f};
        in.jump = (tick == 40u);
        const std::array<std::pair<u32, CharacterInput>, 1> frame_in{{{id1, in}}};
        w1.Step(kDt, frame_in);

        const std::array<std::pair<u32, CharacterInput>, 1> frame_in2{{{id2, in}}};
        w2.Step(kDt, frame_in2);

        if (tick == 90u) {
            mid_snap = w1.Snapshot();
        }
    }

    // 1. Two independent runs produce bit-identical state hashes!
    REQUIRE_MESSAGE(w1.StateHash() == w2.StateHash(), "deterministic physics replay diverged!");

    const CharacterBody* ch1 = w1.Character(id1);
    REQUIRE_MESSAGE(ch1 != nullptr, "character missing");
    // Wall at x=7.0 stops X progress while Z wall-slides cleanly!
    REQUIRE_MESSAGE((ch1->position.x < 7.05f && ch1->position.z > 5.0f), "wall-slide behavior mismatch");

    // 2. Snapshot/restore mid-run and replay ticks 91..179 must match continuous run bit-for-bit!
    w2.Restore(mid_snap);
    for (u32 tick = 91; tick < 180; ++tick) {
        CharacterInput in{};
        in.wish_velocity = Vec3{4.0f, 0.0f, 1.5f};
        in.jump = (tick == 40u);
        const std::array<std::pair<u32, CharacterInput>, 1> frame_in2{{{id2, in}}};
        w2.Step(kDt, frame_in2);
    }
    REQUIRE_MESSAGE(w1.StateHash() == w2.StateHash(), "snapshot/restore mid-run replay diverged!");
}

TEST_CASE("physics_test: engine_physics_box3d_rigid_bodies_raycast_and_overlap") {
    sim::PhysicsWorld world;
    CHECK(core::StrView(sim::PhysicsWorld::BackendName()) == "box3d");

    // Static floor slab at y in [-1, 0]
    const u32 floor_id = world.AddStaticBox(sim::Aabb{{-10.0f, -1.0f, -10.0f}, {10.0f, 0.0f, 10.0f}});
    CHECK(floor_id > 0u);

    // Dynamic sphere dropped from y = 5.0 onto the floor
    sim::RigidBodyDesc ball_desc{};
    ball_desc.kind = sim::BodyKind::Dynamic;
    ball_desc.shape = sim::ShapeKind::Sphere;
    ball_desc.position = {0.0f, 5.0f, 0.0f};
    ball_desc.radius = 0.5f;
    const u32 ball_id = world.CreateRigidBody(ball_desc);
    REQUIRE(ball_id > 0u);

    // Raycast straight down from y = 10 should hit the sphere at y ~ 5.5
    const auto hit = world.Raycast({0.0f, 10.0f, 0.0f}, {0.0f, -1.0f, 0.0f}, 20.0f);
    REQUIRE(hit.hit);
    CHECK(hit.body_id == ball_id);
    CHECK(hit.point.y > 5.0f);

    // Overlap AABB around the sphere should return ball_id
    const auto overlaps = world.OverlapAabb(sim::Aabb{{-1.0f, 4.0f, -1.0f}, {1.0f, 6.0f, 1.0f}});
    CHECK(std::ranges::find(overlaps, ball_id) != overlaps.end());

    // Step simulation: sphere falls under gravity and lands on the static floor (resting around y ~= 0.5)
    for (int i = 0; i < 120; ++i) {
        world.Step(1.0f / 60.0f);
    }
    const auto final_pos = world.BodyPosition(ball_id);
    REQUIRE(final_pos.has_value());
    CHECK(final_pos->y < 1.5f);
    CHECK(final_pos->y > 0.2f);
}

TEST_CASE("physics_test: large broadphase deterministic parity and sorted unique OverlapAabb") {
    constexpr usize kBoxCount = 1024u;
    constexpr usize kCharCount = 64u;
    constexpr f32 kDt = 1.0f / 60.0f;

    auto run_world = []() {
        PhysicsWorld world;
        // Oversized ground slab stays outside the spatial hash grid cell expansion cap.
        (void)world.AddStaticBox(Aabb{Vec3{-60.0f, -1.0f, -60.0f}, Vec3{60.0f, 0.0f, 60.0f}});
        constexpr usize kSide = 32u;
        for (usize i = 0u; i + 1u < kBoxCount; ++i) {
            const f32 gx = static_cast<f32>(i % kSide) * 2.5f - 40.0f;
            const usize row = i / kSide;
            const f32 gz = static_cast<f32>(row) * 2.5f - 40.0f;
            const f32 h = (i % 5u == 0u) ? 0.35f : 2.5f;
            (void)world.AddStaticBox(Aabb{Vec3{gx, 0.0f, gz}, Vec3{gx + 1.0f, h, gz + 1.0f}});
        }

        std::vector<std::pair<u32, CharacterInput>> inputs;
        inputs.reserve(kCharCount);
        for (usize c = 0u; c < kCharCount; ++c) {
            CharacterBody init{};
            init.position = Vec3{static_cast<f32>((c * 3u) % kSide) * 2.5f - 38.3f, 1.5f,
                                 static_cast<f32>((c * 7u) % kSide) * 2.5f - 38.3f};
            const u32 id = world.CreateCharacter(init);
            CharacterInput in{};
            in.wish_velocity = Vec3{(c % 2u) != 0u ? 3.5f : -3.5f, 0.0f, (c % 3u) != 0u ? 2.5f : -2.5f};
            inputs.emplace_back(id, in);
        }
        std::ranges::reverse(inputs);
        // Duplicate ID keeps the first matching input entry.
        inputs.emplace_back(inputs.front().first, CharacterInput{.wish_velocity = Vec3{99.0f, 0.0f, 99.0f}});

        for (u32 tick = 0u; tick < 20u; ++tick) {
            world.Step(kDt, inputs);
        }
        return world.StateHash();
    };

    CHECK(run_world() == run_world());

    PhysicsWorld overlap_world;
    constexpr usize kOverlaps = 128u;
    std::vector<u32> expected_ids;
    expected_ids.reserve(kOverlaps);
    for (usize i = 0u; i < kOverlaps; ++i) {
        const f32 off = static_cast<f32>(i) * 0.01f;
        expected_ids.push_back(
            overlap_world.AddStaticBox(Aabb{Vec3{-1.0f + off, 0.0f, -1.0f + off}, Vec3{1.0f + off, 2.0f, 1.0f + off}}));
    }
    const auto hits = overlap_world.OverlapAabb(Aabb{Vec3{-2.0f, -1.0f, -2.0f}, Vec3{3.0f, 3.0f, 3.0f}});
    CHECK(hits == expected_ids);
}

TEST_CASE("physics_test: rigid bodies participate in Snapshot, Restore, and StateHash") {
    constexpr f32 kDt = 1.0f / 60.0f;
    PhysicsWorld w1;
    PhysicsWorld w2;
    (void)w1.AddStaticBox(Aabb{Vec3{-10.0f, -1.0f, -10.0f}, Vec3{10.0f, 0.0f, 10.0f}});
    (void)w2.AddStaticBox(Aabb{Vec3{-10.0f, -1.0f, -10.0f}, Vec3{10.0f, 0.0f, 10.0f}});

    RigidBodyDesc ball{};
    ball.kind = BodyKind::Dynamic;
    ball.shape = ShapeKind::Sphere;
    ball.position = Vec3{0.0f, 6.0f, 0.0f};
    ball.radius = 0.5f;
    const u32 b1 = w1.CreateRigidBody(ball);
    const u32 b2 = w2.CreateRigidBody(ball);
    REQUIRE(b1 == b2);

    const u64 h_initial = w1.StateHash();
    for (int i = 0; i < 30; ++i) {
        w1.Step(kDt);
        w2.Step(kDt);
    }
    const u64 h_mid = w1.StateHash();
    CHECK(h_mid != h_initial);
    CHECK(w1.StateHash() == w2.StateHash());

    const PhysicsSnapshot mid_snap = w1.Snapshot();
    REQUIRE(mid_snap.rigid_bodies.size() == 1u);
    CHECK(mid_snap.rigid_bodies[0].id == b1);

    // Spawn an extra rigid body after snapshot and advance further; Restore must remove it and restore b1 state.
    RigidBodyDesc box{};
    box.kind = BodyKind::Dynamic;
    box.shape = ShapeKind::Box;
    box.position = Vec3{3.0f, 8.0f, 0.0f};
    const u32 extra_id = w2.CreateRigidBody(box);
    REQUIRE(w2.BodyPosition(extra_id).has_value());

    for (int i = 0; i < 30; ++i) {
        w1.Step(kDt);
        w2.Step(kDt);
    }
    CHECK(w1.StateHash() != w2.StateHash());

    w2.Restore(mid_snap);
    CHECK_FALSE(w2.BodyPosition(extra_id).has_value());
    CHECK(w2.StateHash() == h_mid);
    for (int i = 0; i < 30; ++i) {
        w2.Step(kDt);
    }
    CHECK(w2.StateHash() == w1.StateHash());
    REQUIRE(w1.BodyPosition(b1).has_value());
    REQUIRE(w2.BodyPosition(b2).has_value());
    CHECK(w2.BodyPosition(b2)->y == doctest::Approx(w1.BodyPosition(b1)->y));

    // Restoring into a brand-new world reconstructs rigid bodies with identical state hash.
    PhysicsWorld fresh;
    fresh.Restore(mid_snap);
    CHECK(fresh.StateHash() == h_mid);
    REQUIRE(fresh.BodyPosition(b1).has_value());
}

} // namespace

} // namespace physics_test_section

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

namespace spatial_hash_test_section {

namespace {

using core::Bounds;
using core::f32;
using core::Ray;
using core::Sphere;
using core::u32;
using core::u64;
using core::usize;
using core::Vec3;
using core::Xoshiro256PlusPlus;
using sim::kInvalidSpatialId;
using sim::SpatialHashGrid;
using sim::SpatialRayHit;

struct OracleItem {
    u64 id = kInvalidSpatialId;
    Bounds bounds{};
};

constexpr u64 kOracleSeed = 0x51A71A1C0FFEE123ULL;
constexpr usize kOracleEntryCount = 560u;
constexpr usize kOracleQueryCount = 80u;
constexpr usize kSteadyStateFrames = 120u;
constexpr usize kSteadyStateEntryCount = 256u;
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

[[nodiscard]] f32 RandRange(Xoshiro256PlusPlus& rng, f32 lo, f32 hi) noexcept {
    return lo + (hi - lo) * rng.NextF32();
}

[[nodiscard]] Vec3 RandVec3(Xoshiro256PlusPlus& rng, f32 lo, f32 hi) noexcept {
    return Vec3{RandRange(rng, lo, hi), RandRange(rng, lo, hi), RandRange(rng, lo, hi)};
}

[[nodiscard]] Vec3 RandUnitDir(Xoshiro256PlusPlus& rng) noexcept {
    for (;;) {
        const Vec3 v = RandVec3(rng, -1.0f, 1.0f);
        const f32 len_sq = v.x * v.x + v.y * v.y + v.z * v.z;
        if (len_sq > kMinRandomDirLenSq) {
            return v / std::sqrt(len_sq);
        }
    }
}

[[nodiscard]] Bounds MakeBox(Vec3 center, Vec3 half_extents) noexcept {
    return Bounds{center - half_extents, center + half_extents};
}

void SortIds(std::vector<u64>& ids) {
    std::ranges::sort(ids);
}

void CheckRayHitsEqual(const std::vector<SpatialRayHit>& actual, const std::vector<SpatialRayHit>& expected) {
    REQUIRE(actual.size() == expected.size());
    for (usize i = 0u; i < actual.size(); ++i) {
        CHECK(actual[i].id == expected[i].id);
        CHECK(std::abs(actual[i].distance - expected[i].distance) <= kRayDistanceEps);
    }
}

TEST_CASE("spatial_hash: cell_size sanitization, insert, update, remove, and clear") {
    constexpr f32 kNegativeCellSize = -2.0f;
    const f32 nan = std::numeric_limits<f32>::quiet_NaN();
    const f32 inf = std::numeric_limits<f32>::infinity();

    CHECK(SpatialHashGrid{0.0f}.CellSize() == sim::kDefaultSpatialCellSize);
    CHECK(SpatialHashGrid{kNegativeCellSize}.CellSize() == sim::kDefaultSpatialCellSize);
    CHECK(SpatialHashGrid{nan}.CellSize() == sim::kDefaultSpatialCellSize);
    CHECK(SpatialHashGrid{inf}.CellSize() == sim::kDefaultSpatialCellSize);

    SpatialHashGrid grid{kCustomCellSize};
    CHECK(grid.CellSize() == kCustomCellSize);
    CHECK(grid.EntryCount() == 0u);
    CHECK(grid.CellCount() == 0u);

    constexpr u64 kId1 = 1u;
    constexpr u64 kId2 = 2u;

    // Multi-cell box spanning negative and positive coordinates.
    const Bounds large_box = MakeBox(Vec3{-1.0f, 0.5f, 0.0f}, Vec3{kLargeMultiCellSpan});
    grid.insert(kId1, large_box);
    CHECK(grid.contains(kId1));
    CHECK(grid.EntryCount() == 1u);
    CHECK(grid.CellCount() > 1u);

    // Deduplicated query returns kId1 exactly once even though it spans many cells.
    std::vector<u64> hits;
    grid.QueryAabb(large_box, hits);
    REQUIRE(hits.size() == 1u);
    CHECK(hits[0u] == kId1);

    // Same-cell fast-path update keeps cell count identical and updates exact bounds.
    const Bounds small_a = MakeBox(Vec3{1.0f, 1.0f, 1.0f}, Vec3{0.25f});
    grid.insert(kId2, small_a);
    const usize cells_before = grid.CellCount();
    const Bounds small_b = MakeBox(Vec3{1.5f, 1.25f, 1.5f}, Vec3{0.2f});
    grid.Update(kId2, small_b);
    CHECK(grid.CellCount() == cells_before);
    grid.QueryAabb(MakeBox(Vec3{0.8f, 0.8f, 0.8f}, Vec3{0.05f}), hits);
    CHECK(std::ranges::find(hits, kId2) == hits.end());
    grid.QueryAabb(MakeBox(Vec3{1.5f, 1.25f, 1.5f}, Vec3{0.05f}), hits);
    CHECK(std::ranges::find(hits, kId2) != hits.end());

    // Cross-cell move updates occupancy cleanly.
    constexpr f32 kFarCoord = 50.0f;
    const Bounds far_box = MakeBox(Vec3{kFarCoord, -kFarCoord, kFarCoord}, Vec3{0.5f});
    grid.Update(kId2, far_box);
    grid.QueryAabb(small_b, hits);
    CHECK(std::ranges::find(hits, kId2) == hits.end());
    grid.QueryAabb(far_box, hits);
    REQUIRE(hits.size() == 1u);
    CHECK(hits[0u] == kId2);

    // Remove frees cells cleanly.
    grid.Remove(kId1);
    grid.Remove(kId2);
    CHECK(!grid.contains(kId1));
    CHECK(!grid.contains(kId2));
    CHECK(grid.EntryCount() == 0u);
    CHECK(grid.CellCount() == 0u);

    // Re-insert into reused free slots and clear.
    grid.insert(kId1, small_a);
    grid.insert(kId2, far_box);
    CHECK(grid.EntryCount() == 2u);
    grid.clear();
    CHECK(grid.EntryCount() == 0u);
    CHECK(grid.CellCount() == 0u);
    CHECK(grid.CellSize() == kCustomCellSize);
}

TEST_CASE("spatial_hash: degenerate and non-finite inputs are safe") {
    const f32 nan = std::numeric_limits<f32>::quiet_NaN();
    const f32 inf = std::numeric_limits<f32>::infinity();

    SpatialHashGrid grid{kOracleCellSize};
    constexpr u64 kId1 = 10u;
    constexpr u64 kId2 = 11u;

    grid.insert(kInvalidSpatialId, MakeBox(Vec3{0.0f}, Vec3{1.0f}));
    grid.insert(kId1, Bounds{Vec3{2.0f}, Vec3{1.0f}});
    grid.insert(kId1, Bounds{Vec3{nan}, Vec3{1.0f}});
    grid.insert(kId1, Bounds{Vec3{-inf}, Vec3{1.0f}});
    CHECK(grid.EntryCount() == 0u);

    const Bounds valid = MakeBox(Vec3{-2.0f, 3.0f, -4.0f}, Vec3{1.0f});
    grid.insert(kId2, valid);
    REQUIRE(grid.contains(kId2));

    std::vector<u64> hits;
    grid.QueryAabb(Bounds{Vec3{5.0f}, Vec3{1.0f}}, hits);
    CHECK(hits.empty());
    grid.QueryAabb(Bounds{Vec3{nan}, Vec3{1.0f}}, hits);
    CHECK(hits.empty());
    grid.QuerySphere(Sphere{Vec3{0.0f}, -1.0f}, hits);
    CHECK(hits.empty());
    grid.QuerySphere(Sphere{Vec3{nan}, 5.0f}, hits);
    CHECK(hits.empty());

    std::vector<SpatialRayHit> ray_hits;
    constexpr f32 kRayLen = 100.0f;
    grid.Raycast(Ray{Vec3{0.0f}, Vec3{0.0f}}, kRayLen, ray_hits);
    CHECK(ray_hits.empty());
    grid.Raycast(Ray{Vec3{0.0f}, Vec3{nan, 1.0f, 0.0f}}, kRayLen, ray_hits);
    CHECK(ray_hits.empty());
    grid.Raycast(Ray{Vec3{inf, 0.0f, 0.0f}, Vec3{1.0f, 0.0f, 0.0f}}, kRayLen, ray_hits);
    CHECK(ray_hits.empty());
    grid.Raycast(Ray{Vec3{0.0f}, Vec3{1.0f, 0.0f, 0.0f}}, -1.0f, ray_hits);
    CHECK(ray_hits.empty());
    grid.Raycast(Ray{Vec3{0.0f}, Vec3{1.0f, 0.0f, 0.0f}}, inf, ray_hits);
    CHECK(ray_hits.empty());

    // Updating an existing entry with invalid bounds removes it safely.
    grid.Update(kId2, Bounds{Vec3{nan}, Vec3{1.0f}});
    CHECK(!grid.contains(kId2));
    CHECK(grid.EntryCount() == 0u);
}

TEST_CASE("spatial_hash: brute-force oracle equivalence on 560 deterministic entries") {
    Xoshiro256PlusPlus rng{kOracleSeed};
    SpatialHashGrid grid{kOracleCellSize};
    std::vector<OracleItem> oracle;
    oracle.reserve(kOracleEntryCount);

    for (usize i = 0u; i < kOracleEntryCount; ++i) {
        const u64 id = static_cast<u64>(i + 1u);
        const Vec3 center = RandVec3(rng, -kWorldSpan, kWorldSpan);
        const bool make_large = (i % 19u == 0u);
        const Vec3 half =
            make_large ? Vec3{kLargeBoxHalfExtent} : RandVec3(rng, kHalfExtentMin, kHalfExtentMin + kHalfExtentRange);
        const Bounds bounds = MakeBox(center, half);
        grid.insert(id, bounds);
        oracle.push_back(OracleItem{id, bounds});
    }

    // Exercise updates and removals before querying.
    constexpr usize kMutateCount = 120u;
    for (usize i = 0u; i < kMutateCount; ++i) {
        const auto idx = static_cast<usize>(rng.Range(0u, oracle.size() - 1u));
        const Vec3 center = RandVec3(rng, -kWorldSpan, kWorldSpan);
        const Vec3 half = RandVec3(rng, kHalfExtentMin, kHalfExtentMin + kHalfExtentRange);
        oracle[idx].bounds = MakeBox(center, half);
        grid.Update(oracle[idx].id, oracle[idx].bounds);
    }

    constexpr usize kRemoveCount = 40u;
    for (usize i = 0u; i < kRemoveCount; ++i) {
        const auto idx = static_cast<usize>(rng.Range(0u, oracle.size() - 1u));
        grid.Remove(oracle[idx].id);
        oracle[idx] = oracle.back();
        oracle.pop_back();
    }

    std::vector<u64> actual_ids;
    std::vector<u64> expected_ids;
    std::vector<SpatialRayHit> actual_rays;
    std::vector<SpatialRayHit> expected_rays;
    actual_ids.reserve(kInitialReserve);
    expected_ids.reserve(kInitialReserve);
    actual_rays.reserve(kInitialReserve);
    expected_rays.reserve(kInitialReserve);

    for (usize q = 0u; q < kOracleQueryCount; ++q) {
        const Bounds query_box =
            MakeBox(RandVec3(rng, -kWorldSpan, kWorldSpan), RandVec3(rng, kQueryHalfExtentMin, kQueryHalfExtentRange));
        grid.QueryAabb(query_box, actual_ids);
        expected_ids.clear();
        for (const OracleItem& item : oracle) {
            if (item.bounds.Intersects(query_box)) expected_ids.push_back(item.id);
        }
        SortIds(actual_ids);
        SortIds(expected_ids);
        CHECK(actual_ids == expected_ids);

        const Sphere sphere{RandVec3(rng, -kWorldSpan, kWorldSpan), RandRange(rng, kQueryRadiusMin, kQueryRadiusRange)};
        grid.QuerySphere(sphere, actual_ids);
        expected_ids.clear();
        for (const OracleItem& item : oracle) {
            if (sphere.Intersects(item.bounds)) expected_ids.push_back(item.id);
        }
        SortIds(actual_ids);
        SortIds(expected_ids);
        CHECK(actual_ids == expected_ids);

        const Ray ray{RandVec3(rng, -kWorldSpan * 1.5f, kWorldSpan * 1.5f), RandUnitDir(rng)};
        const f32 max_dist = RandRange(rng, kRayMaxDistMin, kRayMaxDistMin + kRayMaxDistRange);
        grid.Raycast(ray, max_dist, actual_rays);
        expected_rays.clear();
        for (const OracleItem& item : oracle) {
            if (const auto hit_t = core::IntersectRayAabb(ray, item.bounds); hit_t.has_value() && *hit_t <= max_dist) {
                expected_rays.push_back(SpatialRayHit{item.id, *hit_t});
            }
        }
        std::ranges::sort(expected_rays, [](const SpatialRayHit& a, const SpatialRayHit& b) {
            if (a.distance != b.distance) return a.distance < b.distance;
            return a.id < b.id;
        });
        CheckRayHitsEqual(actual_rays, expected_rays);
    }
}

TEST_CASE("spatial_hash: raycast handles negative coords, non-unit dirs, and ascending order") {
    constexpr f32 kRayLen = 50.0f;
    constexpr f32 kDirScale = 3.0f;
    SpatialHashGrid grid{kOracleCellSize};
    constexpr u64 kFarId = 1u;
    constexpr u64 kNearId = 2u;
    grid.insert(kFarId, MakeBox(Vec3{-12.0f, 0.0f, 0.0f}, Vec3{1.0f}));
    grid.insert(kNearId, MakeBox(Vec3{-4.0f, 0.0f, 0.0f}, Vec3{1.0f}));

    std::vector<SpatialRayHit> hits;
    grid.Raycast(Ray{Vec3{2.0f, 0.0f, 0.0f}, Vec3{-kDirScale, 0.0f, 0.0f}}, kRayLen, hits);
    REQUIRE(hits.size() == 2u);
    CHECK(hits[0u].id == kNearId);
    CHECK(std::abs(hits[0u].distance - 5.0f) <= kRayDistanceEps);
    CHECK(hits[1u].id == kFarId);
    CHECK(std::abs(hits[1u].distance - 13.0f) <= kRayDistanceEps);
}

TEST_CASE("spatial_hash: zero steady-state heap allocations over 120 query frames") {
    Xoshiro256PlusPlus rng{kOracleSeed ^ 0xA5A5A5A5ULL};
    SpatialHashGrid grid{kOracleCellSize};
    for (usize i = 0u; i < kSteadyStateEntryCount; ++i) {
        const u64 id = static_cast<u64>(i + 1u);
        grid.insert(id, MakeBox(RandVec3(rng, -kWorldSpan, kWorldSpan), Vec3{kHalfExtentMin + 1.0f}));
    }

    std::vector<u64> ids;
    std::vector<SpatialRayHit> ray_hits;
    ids.reserve(kInitialReserve);
    ray_hits.reserve(kInitialReserve);

    const Bounds query_box = MakeBox(Vec3{0.0f}, Vec3{kQueryHalfExtentRange});
    const Sphere query_sphere{Vec3{0.0f}, kQueryRadiusRange};
    const Ray query_ray{Vec3{-kWorldSpan, 0.0f, 0.0f}, Vec3{1.0f, 0.0f, 0.0f}};
    constexpr f32 kFrameRayLen = kWorldSpan * 2.0f;

    // Warm up query buffers before counting allocations.
    grid.QueryAabb(query_box, ids);
    grid.QuerySphere(query_sphere, ids);
    grid.Raycast(query_ray, kFrameRayLen, ray_hits);

#if !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
    g_spatial_alloc_count.store(0u, std::memory_order_relaxed);
    g_track_spatial_allocs = true;
#endif
    for (usize frame = 0u; frame < kSteadyStateFrames; ++frame) {
        grid.QueryAabb(query_box, ids);
        grid.QuerySphere(query_sphere, ids);
        grid.Raycast(query_ray, kFrameRayLen, ray_hits);
    }
#if !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
    g_track_spatial_allocs = false;
    CHECK(g_spatial_alloc_count.load(std::memory_order_relaxed) == 0u);
#endif
}

TEST_CASE("spatial_hash: huge finite AABB is cell-span capped without OOM and remains queryable") {
    SpatialHashGrid grid{1.0f};
    constexpr u64 kGiantId = 777u;
    constexpr u64 kSmallId = 778u;

    // 2e6 x 2e6 x 2e6 world units at cell_size=1.0 would otherwise attempt 8e18 cell inserts.
    const Bounds giant{Vec3{-1.0e6f, -1.0e6f, -1.0e6f}, Vec3{1.0e6f, 1.0e6f, 1.0e6f}};
    grid.insert(kGiantId, giant);
    CHECK(grid.contains(kGiantId));
    CHECK(grid.EntryCount() == 1u);
    CHECK(grid.CellCount() == 0u);

    std::vector<u64> hits;
    grid.QueryAabb(MakeBox(Vec3{5.0f, 5.0f, 5.0f}, Vec3{1.0f}), hits);
    REQUIRE(hits.size() == 1u);
    CHECK(hits[0] == kGiantId);

    grid.QuerySphere(Sphere{Vec3{-100.0f, 20.0f, 30.0f}, 2.0f}, hits);
    REQUIRE(hits.size() == 1u);
    CHECK(hits[0] == kGiantId);

    std::vector<SpatialRayHit> ray_hits;
    grid.Raycast(Ray{Vec3{0.0f, 0.0f, 0.0f}, Vec3{1.0f, 0.0f, 0.0f}}, 100.0f, ray_hits);
    REQUIRE(ray_hits.size() == 1u);
    CHECK(ray_hits[0].id == kGiantId);

    // Combining oversized and normal entries returns each matching id once without duplicates.
    grid.insert(kSmallId, MakeBox(Vec3{5.0f, 5.0f, 5.0f}, Vec3{0.5f}));
    CHECK(grid.CellCount() <= sim::kSpatialMaxCellsPerEntry);
    grid.QueryAabb(MakeBox(Vec3{5.0f, 5.0f, 5.0f}, Vec3{1.0f}), hits);
    SortIds(hits);
    CHECK(hits == std::vector<u64>{kGiantId, kSmallId});

    // Shrinking the oversized box transitions it cleanly into cell buckets, then removing clears everything.
    grid.Update(kGiantId, MakeBox(Vec3{10.0f, 0.0f, 0.0f}, Vec3{0.5f}));
    CHECK(grid.CellCount() > 0u);
    grid.QueryAabb(MakeBox(Vec3{5.0f, 5.0f, 5.0f}, Vec3{1.0f}), hits);
    CHECK(hits == std::vector<u64>{kSmallId});

    grid.Remove(kGiantId);
    grid.Remove(kSmallId);
    CHECK(grid.EntryCount() == 0u);
    CHECK(grid.CellCount() == 0u);
}

} // namespace

} // namespace spatial_hash_test_section
