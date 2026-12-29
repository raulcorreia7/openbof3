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
    if (g_track_spatial_allocs) g_spatial_alloc_count.fetch_add(1u, std::memory_order_relaxed);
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

using namespace sim;
using core::Bounds;
using core::Ray;
using core::Sphere;
using core::Xoshiro256PlusPlus;

PhysicsWorld MakeTestWorld(u32& out_char_id) {
    PhysicsWorld world;
    Heightfield hf{};
    hf.width = hf.depth = 16;
    hf.cell_size = 1.0f;
    hf.heights.resize(256u, 0.0f);
    for (u32 z = 0; z < 16; ++z)
        for (u32 x = 0; x < 16; ++x) hf.heights[z * 16u + x] = static_cast<f32>(x) * 0.2f;
    world.SetHeightfield(std::move(hf));
    (void)world.AddStaticBox({{3.0f, 0.0f, 3.0f}, {4.0f, 0.95f, 6.0f}});
    (void)world.AddStaticBox({{7.0f, 0.0f, 0.0f}, {8.0f, 5.0f, 20.0f}});
    CharacterBody init{};
    init.position = {1.0f, 2.0f, 4.5f};
    out_char_id = world.CreateCharacter(init);
    return world;
}

TEST_CASE("physics_test: runtime ownership, deterministic replay, and mid-run snapshot") {
    SimRuntime active;
    SimRuntime other;
    CHECK((active.Physics() == nullptr && other.Physics() == nullptr));
    auto& phys = active.EnablePhysics();
    const auto cid = phys.CreateCharacter({});
    phys.Step(1.0f / 60.0f);
    CHECK(other.Physics() == nullptr);
    auto& rep = other.EnablePhysics();
    rep.Restore(phys.Snapshot());
    CHECK((rep.CreateCharacter({}) == phys.CreateCharacter({}) && rep.StateHash() == phys.StateHash() &&
           rep.Character(cid) != nullptr && rep.TickIndex() == 1u));

    u32 id1 = 0;
    u32 id2 = 0;
    PhysicsWorld w1 = MakeTestWorld(id1);
    PhysicsWorld w2 = MakeTestWorld(id2);
    constexpr f32 kDt = 1.0f / 60.0f;
    PhysicsSnapshot mid{};
    auto step_pair = [&](PhysicsWorld& w, u32 id, u32 tick) {
        CharacterInput in{};
        in.wish_velocity = {4.0f, 0.0f, 1.5f};
        in.jump = (tick == 40u);
        const std::array<std::pair<u32, CharacterInput>, 1> fin{{{id, in}}};
        w.Step(kDt, fin);
    };
    for (u32 t = 0; t < 180; ++t) {
        step_pair(w1, id1, t);
        step_pair(w2, id2, t);
        if (t == 90u) mid = w1.Snapshot();
    }
    REQUIRE(w1.StateHash() == w2.StateHash());
    const CharacterBody* ch1 = w1.Character(id1);
    REQUIRE((ch1 != nullptr && ch1->position.x < 7.05f && ch1->position.z > 5.0f));

    w2.Restore(mid);
    for (u32 t = 91; t < 180; ++t) step_pair(w2, id2, t);
    CHECK(w1.StateHash() == w2.StateHash());
}

TEST_CASE("physics_test: box3d rigid bodies, raycast, overlap, broadphase parity, and snapshot") {
    constexpr f32 kDt = 1.0f / 60.0f;
    PhysicsWorld w1;
    PhysicsWorld w2;
    CHECK(core::StrView(PhysicsWorld::BackendName()) == "box3d");
    const u32 floor = w1.AddStaticBox({{-10.0f, -1.0f, -10.0f}, {10.0f, 0.0f, 10.0f}});
    (void)w2.AddStaticBox({{-10.0f, -1.0f, -10.0f}, {10.0f, 0.0f, 10.0f}});
    CHECK(floor > 0u);

    RigidBodyDesc ball{};
    ball.kind = BodyKind::Dynamic;
    ball.shape = ShapeKind::Sphere;
    ball.position = {0.0f, 6.0f, 0.0f};
    ball.radius = 0.5f;
    const u32 b1 = w1.CreateRigidBody(ball);
    const u32 b2 = w2.CreateRigidBody(ball);
    REQUIRE((b1 > 0u && b1 == b2));

    const auto hit = w1.Raycast({0.0f, 10.0f, 0.0f}, {0.0f, -1.0f, 0.0f}, 20.0f);
    CHECK((hit.hit && hit.body_id == b1 && hit.point.y > 6.0f));
    const auto ov = w1.OverlapAabb({{-1.0f, 5.0f, -1.0f}, {1.0f, 7.0f, 1.0f}});
    CHECK(std::ranges::find(ov, b1) != ov.end());

    const u64 h_init = w1.StateHash();
    for (int i = 0; i < 30; ++i) {
        w1.Step(kDt);
        w2.Step(kDt);
    }
    const u64 h_mid = w1.StateHash();
    CHECK((h_mid != h_init && h_mid == w2.StateHash()));
    const PhysicsSnapshot snap = w1.Snapshot();
    REQUIRE((snap.rigid_bodies.size() == 1u && snap.rigid_bodies[0].id == b1));

    RigidBodyDesc box{};
    box.kind = BodyKind::Dynamic;
    box.shape = ShapeKind::Box;
    box.position = {3.0f, 8.0f, 0.0f};
    const u32 extra = w2.CreateRigidBody(box);
    REQUIRE(w2.BodyPosition(extra).has_value());

    for (int i = 0; i < 90; ++i) {
        w1.Step(kDt);
        w2.Step(kDt);
    }
    CHECK((w1.StateHash() != w2.StateHash() && w1.BodyPosition(b1)->y < 1.5f && w1.BodyPosition(b1)->y > 0.2f));

    w2.Restore(snap);
    CHECK((!w2.BodyPosition(extra).has_value() && w2.StateHash() == h_mid));
    for (int i = 0; i < 90; ++i) w2.Step(kDt);
    CHECK((w2.StateHash() == w1.StateHash() && w2.BodyPosition(b2)->y == doctest::Approx(w1.BodyPosition(b1)->y)));

    PhysicsWorld fresh;
    fresh.Restore(snap);
    CHECK((fresh.StateHash() == h_mid && fresh.BodyPosition(b1).has_value()));

    // Large broadphase parity & sorted unique OverlapAabb.
    auto run_large = []() {
        PhysicsWorld w;
        (void)w.AddStaticBox({{-60.0f, -1.0f, -60.0f}, {60.0f, 0.0f, 60.0f}});
        for (usize i = 0u; i + 1u < 1024u; ++i) {
            const f32 gx = static_cast<f32>(i % 32u) * 2.5f - 40.0f;
            const usize row = i / 32u;
            const f32 gz = static_cast<f32>(row) * 2.5f - 40.0f;
            (void)w.AddStaticBox({{gx, 0.0f, gz}, {gx + 1.0f, (i % 5u == 0u) ? 0.35f : 2.5f, gz + 1.0f}});
        }
        std::vector<std::pair<u32, CharacterInput>> inputs;
        for (usize c = 0u; c < 64u; ++c) {
            CharacterBody init{};
            init.position = {static_cast<f32>((c * 3u) % 32u) * 2.5f - 38.3f, 1.5f,
                             static_cast<f32>((c * 7u) % 32u) * 2.5f - 38.3f};
            CharacterInput in{};
            in.wish_velocity = {(c % 2u) ? 3.5f : -3.5f, 0.0f, (c % 3u) ? 2.5f : -2.5f};
            inputs.emplace_back(w.CreateCharacter(init), in);
        }
        std::ranges::reverse(inputs);
        inputs.emplace_back(inputs.front().first, CharacterInput{.wish_velocity = {99.0f, 0.0f, 99.0f}});
        for (u32 t = 0u; t < 20u; ++t) w.Step(kDt, inputs);
        return w.StateHash();
    };
    CHECK(run_large() == run_large());

    PhysicsWorld ovw;
    std::vector<u32> exp_ids;
    for (usize i = 0u; i < 128u; ++i) {
        const f32 o = static_cast<f32>(i) * 0.01f;
        exp_ids.push_back(ovw.AddStaticBox({{-1.0f + o, 0.0f, -1.0f + o}, {1.0f + o, 2.0f, 1.0f + o}}));
    }
    CHECK(ovw.OverlapAabb({{-2.0f, -1.0f, -2.0f}, {3.0f, 3.0f, 3.0f}}) == exp_ids);
}

[[nodiscard]] f32 RandRange(Xoshiro256PlusPlus& rng, f32 lo, f32 hi) noexcept {
    return lo + (hi - lo) * rng.NextF32();
}
[[nodiscard]] Vec3 RandVec3(Xoshiro256PlusPlus& rng, f32 lo, f32 hi) noexcept {
    return {RandRange(rng, lo, hi), RandRange(rng, lo, hi), RandRange(rng, lo, hi)};
}
[[nodiscard]] Vec3 RandUnitDir(Xoshiro256PlusPlus& rng) noexcept {
    for (;;) {
        const Vec3 v = RandVec3(rng, -1.0f, 1.0f);
        const f32 lsq = v.x * v.x + v.y * v.y + v.z * v.z;
        if (lsq > 1e-6f) return v / std::sqrt(lsq);
    }
}
[[nodiscard]] Bounds MakeBox(Vec3 c, Vec3 h) noexcept {
    return {c - h, c + h};
}

TEST_CASE("spatial_hash: sanitization, lifecycle, degenerate inputs, raycast order, and huge AABB") {
    const f32 nan = std::numeric_limits<f32>::quiet_NaN();
    const f32 inf = std::numeric_limits<f32>::infinity();
    for (const f32 bad : {0.0f, -2.0f, nan, inf}) CHECK(SpatialHashGrid{bad}.CellSize() == kDefaultSpatialCellSize);

    SpatialHashGrid grid{2.5f};
    const Bounds large = MakeBox({-1.0f, 0.5f, 0.0f}, Vec3{9.0f});
    grid.insert(1u, large);
    CHECK((grid.contains(1u) && grid.EntryCount() == 1u && grid.CellCount() > 1u));
    std::vector<u64> hits;
    grid.QueryAabb(large, hits);
    CHECK(hits == std::vector<u64>{1u});

    const Bounds sa = MakeBox(Vec3{1.0f}, Vec3{0.25f});
    const Bounds sb = MakeBox({1.5f, 1.25f, 1.5f}, Vec3{0.2f});
    grid.insert(2u, sa);
    const usize cells_before = grid.CellCount();
    grid.Update(2u, sb);
    CHECK(grid.CellCount() == cells_before);
    grid.QueryAabb(MakeBox(Vec3{0.8f}, Vec3{0.05f}), hits);
    CHECK(std::ranges::find(hits, 2u) == hits.end());
    grid.QueryAabb(MakeBox({1.5f, 1.25f, 1.5f}, Vec3{0.05f}), hits);
    CHECK(std::ranges::find(hits, 2u) != hits.end());

    const Bounds far_b = MakeBox({50.0f, -50.0f, 50.0f}, Vec3{0.5f});
    grid.Update(2u, far_b);
    grid.QueryAabb(far_b, hits);
    CHECK(hits == std::vector<u64>{2u});
    grid.Remove(1u);
    grid.Remove(2u);
    CHECK((grid.EntryCount() == 0u && grid.CellCount() == 0u));
    grid.insert(1u, sa);
    grid.clear();
    CHECK((grid.EntryCount() == 0u && grid.CellSize() == 2.5f));

    // Degenerate/non-finite inputs are safe.
    SpatialHashGrid g2{4.0f};
    g2.insert(kInvalidSpatialId, MakeBox(Vec3{0.0f}, Vec3{1.0f}));
    g2.insert(10u, {Vec3{2.0f}, Vec3{1.0f}});
    g2.insert(10u, {Vec3{nan}, Vec3{1.0f}});
    g2.insert(10u, {Vec3{-inf}, Vec3{1.0f}});
    CHECK(g2.EntryCount() == 0u);
    g2.insert(11u, MakeBox({-2.0f, 3.0f, -4.0f}, Vec3{1.0f}));
    g2.QueryAabb({Vec3{5.0f}, Vec3{1.0f}}, hits);
    CHECK(hits.empty());
    g2.QuerySphere({Vec3{0.0f}, -1.0f}, hits);
    CHECK(hits.empty());
    std::vector<SpatialRayHit> rhits;
    const std::array<std::pair<Ray, f32>, 5> bad_rays{{
        {Ray{Vec3{0.0f}, Vec3{0.0f}}, 100.0f},
        {Ray{Vec3{0.0f}, {nan, 1.0f, 0.0f}}, 100.0f},
        {Ray{{inf, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}}, 100.0f},
        {Ray{Vec3{0.0f}, {1.0f, 0.0f, 0.0f}}, -1.0f},
        {Ray{Vec3{0.0f}, {1.0f, 0.0f, 0.0f}}, inf},
    }};
    for (const auto& [r, d] : bad_rays) {
        g2.Raycast(r, d, rhits);
        CHECK(rhits.empty());
    }
    g2.Update(11u, {Vec3{nan}, Vec3{1.0f}});
    CHECK(g2.EntryCount() == 0u);

    // Negative coords, non-unit dirs, ascending ray order.
    g2.insert(1u, MakeBox({-12.0f, 0.0f, 0.0f}, Vec3{1.0f}));
    g2.insert(2u, MakeBox({-4.0f, 0.0f, 0.0f}, Vec3{1.0f}));
    g2.Raycast({{2.0f, 0.0f, 0.0f}, {-3.0f, 0.0f, 0.0f}}, 50.0f, rhits);
    REQUIRE((rhits.size() == 2u && rhits[0].id == 2u && rhits[1].id == 1u));
    CHECK((std::abs(rhits[0].distance - 5.0f) <= 1e-4f && std::abs(rhits[1].distance - 13.0f) <= 1e-4f));

    // Huge finite AABB is cell-span capped without OOM.
    SpatialHashGrid g3{1.0f};
    g3.insert(777u, {Vec3{-1.0e6f}, Vec3{1.0e6f}});
    CHECK((g3.contains(777u) && g3.CellCount() == 0u));
    g3.insert(778u, MakeBox(Vec3{5.0f}, Vec3{0.5f}));
    CHECK(g3.CellCount() <= kSpatialMaxCellsPerEntry);
    g3.QueryAabb(MakeBox(Vec3{5.0f}, Vec3{1.0f}), hits);
    std::ranges::sort(hits);
    CHECK(hits == std::vector<u64>{777u, 778u});
    g3.QuerySphere({{-100.0f, 20.0f, 30.0f}, 2.0f}, hits);
    CHECK(hits == std::vector<u64>{777u});
    g3.Raycast({Vec3{0.0f}, {1.0f, 0.0f, 0.0f}}, 100.0f, rhits);
    CHECK((rhits.size() == 1u && rhits[0].id == 777u));
    g3.Update(777u, MakeBox({10.0f, 0.0f, 0.0f}, Vec3{0.5f}));
    CHECK(g3.CellCount() > 0u);
    g3.Remove(777u);
    g3.Remove(778u);
    CHECK((g3.EntryCount() == 0u && g3.CellCount() == 0u));
}

TEST_CASE("spatial_hash: brute-force oracle equivalence and zero steady-state allocations") {
    constexpr f32 kSpan = 48.0f;
    Xoshiro256PlusPlus rng{0x51A71A1C0FFEE123ULL};
    SpatialHashGrid grid{4.0f};
    struct Item {
        u64 id;
        Bounds b;
    };
    std::vector<Item> oracle;
    oracle.reserve(560u);
    for (usize i = 0u; i < 560u; ++i) {
        const Bounds b =
            MakeBox(RandVec3(rng, -kSpan, kSpan), (i % 19u == 0u) ? Vec3{6.5f} : RandVec3(rng, 0.25f, 3.75f));
        grid.insert(i + 1u, b);
        oracle.push_back({i + 1u, b});
    }
    for (usize i = 0u; i < 120u; ++i) {
        const auto idx = static_cast<usize>(rng.Range(0u, oracle.size() - 1u));
        oracle[idx].b = MakeBox(RandVec3(rng, -kSpan, kSpan), RandVec3(rng, 0.25f, 3.75f));
        grid.Update(oracle[idx].id, oracle[idx].b);
    }
    for (usize i = 0u; i < 40u; ++i) {
        const auto idx = static_cast<usize>(rng.Range(0u, oracle.size() - 1u));
        grid.Remove(oracle[idx].id);
        oracle[idx] = oracle.back();
        oracle.pop_back();
    }

    std::vector<u64> got;
    std::vector<u64> exp;
    std::vector<SpatialRayHit> rgot;
    std::vector<SpatialRayHit> rexp;
    got.reserve(1024u);
    exp.reserve(1024u);
    rgot.reserve(1024u);
    rexp.reserve(1024u);
    for (usize q = 0u; q < 80u; ++q) {
        const Bounds qb = MakeBox(RandVec3(rng, -kSpan, kSpan), RandVec3(rng, 0.5f, 12.0f));
        grid.QueryAabb(qb, got);
        exp.clear();
        for (const auto& it : oracle)
            if (it.b.Intersects(qb)) exp.push_back(it.id);
        std::ranges::sort(got);
        std::ranges::sort(exp);
        CHECK(got == exp);

        const Sphere qs{RandVec3(rng, -kSpan, kSpan), RandRange(rng, 0.5f, 14.0f)};
        grid.QuerySphere(qs, got);
        exp.clear();
        for (const auto& it : oracle)
            if (qs.Intersects(it.b)) exp.push_back(it.id);
        std::ranges::sort(got);
        std::ranges::sort(exp);
        CHECK(got == exp);

        const Ray ray{RandVec3(rng, -kSpan * 1.5f, kSpan * 1.5f), RandUnitDir(rng)};
        const f32 md = RandRange(rng, 4.0f, 94.0f);
        grid.Raycast(ray, md, rgot);
        rexp.clear();
        for (const auto& it : oracle) {
            if (const auto t = core::IntersectRayAabb(ray, it.b); t.has_value() && *t <= md)
                rexp.push_back({it.id, *t});
        }
        std::ranges::sort(rexp, [](const auto& a, const auto& b) {
            return a.distance != b.distance ? a.distance < b.distance : a.id < b.id;
        });
        REQUIRE(rgot.size() == rexp.size());
        for (usize i = 0u; i < rgot.size(); ++i) {
            CHECK((rgot[i].id == rexp[i].id && std::abs(rgot[i].distance - rexp[i].distance) <= 1e-4f));
        }
    }

    // Zero steady-state heap allocations over 120 query frames.
    const Bounds qb = MakeBox(Vec3{0.0f}, Vec3{12.0f});
    const Sphere qs{Vec3{0.0f}, 14.0f};
    const Ray qr{{-kSpan, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}};
    grid.QueryAabb(qb, got);
    grid.QuerySphere(qs, got);
    grid.Raycast(qr, kSpan * 2.0f, rgot);
#if !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
    g_spatial_alloc_count.store(0u, std::memory_order_relaxed);
    g_track_spatial_allocs = true;
#endif
    for (usize f = 0u; f < 120u; ++f) {
        grid.QueryAabb(qb, got);
        grid.QuerySphere(qs, got);
        grid.Raycast(qr, kSpan * 2.0f, rgot);
    }
#if !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
    g_track_spatial_allocs = false;
    CHECK(g_spatial_alloc_count.load(std::memory_order_relaxed) == 0u);
#endif
}

} // namespace
