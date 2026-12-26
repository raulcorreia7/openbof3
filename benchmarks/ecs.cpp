#include <engine/client/render/interpolation.hpp>
#include <engine/sim/dirty_set.hpp>
#include <engine/sim/luau_host.hpp>
#include <engine/sim/world.hpp>

#include <cmath>
#include <nanobench.h>
#include <stdexcept>
#include <utility>
#include <vector>

namespace ecs_bench {

using namespace sim;
namespace nb = ankerl::nanobench;

struct Velocity {
    Vec3 delta{0.0f};
};

struct PoisonedTag {};
struct HastedTag {};

struct BenchPod {
    i32 a = 0;
    f32 b = 0.0f;
};

constexpr usize kEntityCount = 100'000;
constexpr usize kModernCount = 4'096;
constexpr usize kModernInterpCount = 10'000;
constexpr usize kModernReactiveBatch = 256u;
constexpr usize kModernReactiveStride = 32u;
constexpr usize kModernWarmupIters = 10u;
constexpr usize kModernMinEpochIters = 30u;
constexpr f64 kParityAlpha = 0.5;
constexpr f32 kParityEps = 1e-4f;
constexpr f32 kNoPrevX = 5.0f;
constexpr f32 kMovedX = 10.0f;
constexpr f32 kTeleportedX = 100.0f;
constexpr usize kExpectedParityCount = 3u;
constexpr f32 kBenchPodInitB = 1.5f;

void VerifyInterpolationParity() {
    using namespace client;
    std::vector<std::pair<Entity, InterpolatedTransform>> out(8u);
    EntityStore empty_reg;
    CapturePrevTransforms(empty_reg);
    const auto empty_view = PresentInterpolated(empty_reg, kParityAlpha, MutSpan{out}, true);
    if (!empty_view.empty()) throw std::runtime_error("interpolation empty parity failed");

    EntityStore reg;
    const auto e_no_prev = reg.create();
    const auto e_move = reg.create();
    const auto e_tele = reg.create();
    reg.emplace<Transform>(e_no_prev, Transform{Vec3{kNoPrevX, 0.0f, 0.0f}});
    reg.emplace<Transform>(e_move, Transform{Vec3{0.0f, 0.0f, 0.0f}});
    reg.emplace<Transform>(e_tele, Transform{Vec3{0.0f, 0.0f, 0.0f}});
    CapturePrevTransforms(reg);
    reg.get<Transform>(e_move).position.x = kMovedX;
    reg.get<Transform>(e_tele).position.x = kTeleportedX;
    reg.emplace<Teleported>(e_tele);
    reg.remove<PrevTransform>(e_no_prev);

    const auto view_out = PresentInterpolated(reg, kParityAlpha, MutSpan{out}, true);
    if (view_out.size() != kExpectedParityCount) throw std::runtime_error("interpolation count parity failed");
    if (reg.storage<Teleported>().size() != 0u) throw std::runtime_error("teleported clear parity failed");
    const f32 expected_mid_x = kMovedX * static_cast<f32>(kParityAlpha);
    for (const auto& [e, tr] : view_out) {
        if (e == e_no_prev && std::abs(tr.position.x - kNoPrevX) > kParityEps)
            throw std::runtime_error("interpolation missing-prev parity failed");
        if (e == e_move && std::abs(tr.position.x - expected_mid_x) > kParityEps)
            throw std::runtime_error("interpolation lerp parity failed");
        if (e == e_tele && std::abs(tr.position.x - kTeleportedX) > kParityEps)
            throw std::runtime_error("interpolation teleport parity failed");
    }
}

void BenchHierarchyModern(nb::Bench& bench) {
    constexpr usize kBinaryHeapArity = 2u;
    SimWorld world;
    auto& reg = world.Registry();
    std::vector<Entity> nodes(kModernCount);
    for (auto& n : nodes) n = reg.create();
    for (usize i = 0; i < kModernCount; ++i) {
        reg.emplace<Transform>(nodes[i], Transform{Vec3{1.0f, 0.0f, 0.0f}});
    }
    for (usize i = 1; i < kModernCount; ++i) {
        if (!AttachChild(reg, nodes[i], nodes[(i - 1u) / kBinaryHeapArity])) {
            throw std::runtime_error("hierarchy benchmark attach failed");
        }
    }
    PropagateTransforms(reg);

    bench.title("SlotMap EntityStore Modernization (4096 nodes / 10k entities)")
        .unit("batch")
        .warmup(kModernWarmupIters)
        .minEpochIterations(kModernMinEpochIters);

    bench.run("propagate_transforms steady-state (4096 nodes)", [&] {
        PropagateTransforms(reg);
        nb::doNotOptimizeAway(reg.storage<WorldTransform>().size());
    });

    bench.run("propagate_transforms dirty sort (4096 nodes)", [&] {
        MarkHierarchyDirty(reg);
        PropagateTransforms(reg);
        nb::doNotOptimizeAway(reg.storage<WorldTransform>().size());
    });
}

void BenchInterpolationModern(nb::Bench& bench) {
    using namespace client;
    EntityStore reg;
    std::vector<Entity> ents(kModernInterpCount);
    for (auto& e : ents) e = reg.create();
    for (usize i = 0; i < kModernInterpCount; ++i) {
        reg.emplace<Transform>(ents[i], Transform{Vec3{static_cast<f32>(i), 0.0f, 0.0f}});
    }
    CapturePrevTransforms(reg);
    std::vector<std::pair<Entity, InterpolatedTransform>> presented(kModernInterpCount);

    bench.run("capture_prev_transforms steady-state (10k)", [&] {
        CapturePrevTransforms(reg);
        nb::doNotOptimizeAway(reg.storage<PrevTransform>().size());
    });
    bench.run("present_interpolated no-teleported (10k)", [&] {
        const auto res = PresentInterpolated(reg, kParityAlpha, MutSpan{presented}, false);
        nb::doNotOptimizeAway(res.data());
        nb::doNotOptimizeAway(res.size());
    });
}

void BenchDynamicAndReactiveModern(nb::Bench& bench) {
    using namespace core::literals;
    constexpr StrID kPodId = "BenchPod"_id;
    SchemaDesc schema{};
    schema.type_id = kPodId;
    schema.name = "BenchPod";
    schema.size = sizeof(BenchPod);
    schema.align = alignof(BenchPod);
    schema.fields.push_back(FieldDesc{"a", "a"_id, offsetof(BenchPod, a), sizeof(i32), FieldKind::I32});
    schema.fields.push_back(FieldDesc{"b", "b"_id, offsetof(BenchPod, b), sizeof(f32), FieldKind::F32});

    SimWorld world;
    auto& reg = world.Registry();
    auto& dyn = world.DynamicStorage();
    if (!dyn.RegisterComponent(schema)) throw std::runtime_error("BenchPod register failed");
    std::vector<Entity> ents(kModernInterpCount);
    for (auto& e : ents) e = reg.create();
    for (usize i = 0; i < kModernInterpCount; ++i) {
        const BenchPod v{static_cast<i32>(i), kBenchPodInitB};
        (void)dyn.emplace(kPodId, ents[i], ByteSpan{reinterpret_cast<const byte*>(&v), sizeof(v)});
    }

    bench.run("DynamicPodStorage sparse_set lookup (10k)", [&] {
        i64 sum = 0;
        for (const Entity e : ents) {
            sum += static_cast<const BenchPod*>(dyn.get(kPodId, e))->a;
        }
        nb::doNotOptimizeAway(sum);
    });

    for (usize i = 0; i < kModernInterpCount; ++i) reg.emplace<BenchPod>(ents[i], BenchPod{static_cast<i32>(i), 1.0f});
    constexpr StrID kDirtyId = "BenchPodDirty"_id;
    auto& dirty = ObserveUpdate<BenchPod>(reg, kDirtyId);
    bench.run("DirtySet patch+drain 256/10k", [&] {
        for (usize i = 0; i < kModernReactiveBatch; ++i) {
            reg.patch<BenchPod>(ents[i * kModernReactiveStride], [](BenchPod& p) { ++p.a; });
        }
        i64 sum = 0;
        for (const Entity e : dirty) {
            sum += reg.get<BenchPod>(e).a;
        }
        dirty.Clear();
        nb::doNotOptimizeAway(sum);
    });
}

void Populate(EntityStore& reg, std::vector<Entity>& entities) {
    entities.resize(kEntityCount);
    for (auto& e : entities) e = reg.create();
    for (usize i = 0; i < kEntityCount; ++i) {
        const f32 x = static_cast<f32>(i);
        reg.emplace<Transform>(entities[i], Transform{Vec3{x, 0.0f, 0.0f}, Quat{1.0f, 0.0f, 0.0f, 0.0f}, Vec3{1.0f}});
        reg.emplace<Velocity>(entities[i], Velocity{Vec3{1.0f, 2.0f, 3.0f}});
    }
}

} // namespace ecs_bench

void BenchEcs(ankerl::nanobench::Bench& bench) {
    using namespace ecs_bench;
    using namespace sim;
    bench.title("ECS 100k Entities").unit("batch").warmup(10).minEpochIterations(20);

    SimWorld world;
    auto& reg = world.Registry();
    std::vector<Entity> entities;
    entities.reserve(kEntityCount);

    bench.run("recreate 100k entities + Transform/Velocity", [&] {
        reg.clear();
        Populate(reg, entities);
        nb::doNotOptimizeAway(reg.view<Transform>().size());
    });

    {
        auto grp = reg.view<Transform, Velocity>();
        f64 sum_x = 0.0;
        bench.run("view iterate Transform+Velocity (100k)", [&] {
            sum_x = 0.0;
            for (const Entity e : grp) {
                auto& tr = grp.get<Transform>(e);
                const auto& vel = grp.get<Velocity>(e);
                tr.position += vel.delta;
                sum_x += static_cast<f64>(tr.position.x);
            }
            nb::doNotOptimizeAway(sum_x);
        });
    }

    bench.run("tag churn 3x add/clear (100k)", [&] {
        for (usize round = 0; round < 3; ++round) {
            for (usize i = 0; i < kEntityCount; i += 2) {
                reg.emplace_or_replace<PoisonedTag>(entities[i]);
            }
            for (usize i = 1; i < kEntityCount; i += 2) {
                reg.emplace_or_replace<HastedTag>(entities[i]);
            }
            reg.clear<PoisonedTag>();
            reg.clear<HastedTag>();
        }
        nb::doNotOptimizeAway(reg.view<PoisonedTag>().size() + reg.view<HastedTag>().size());
    });

    VerifyInterpolationParity();
    BenchHierarchyModern(bench);
    BenchInterpolationModern(bench);
    BenchDynamicAndReactiveModern(bench);
}

void BenchDispatch(ankerl::nanobench::Bench& bench) {
    using namespace sim;
    using namespace core::literals;
    namespace nb = ankerl::nanobench;
    constexpr usize kBatchSize = 512;
    SimWorld world;
    auto& bus = world.EventsBus();
    bus.reserve<FrameEndEvent>(kBatchSize);
    u64 sum = 0;
    auto subscription = bus.Subscribe<FrameEndEvent>([&](const auto& event) { sum += event.frame_index; });
    bench.title("World notifications").unit("event").batch(kBatchSize).warmup(10).minEpochIterations(30);
    bench.run("typed immediate, one listener", [&] {
        for (usize i = 0; i < kBatchSize; ++i) bus.Trigger<FrameEndEvent>(i, 0u);
        nb::doNotOptimizeAway(sum);
    });
    bench.run("typed queued and flushed, one listener", [&] {
        for (usize i = 0; i < kBatchSize; ++i) bus.Emit<FrameEndEvent>(i, 0u);
        bus.Flush();
        nb::doNotOptimizeAway(sum);
    });
    auto& scheduler = world.Scheduler();
    scheduler.RegisterSystem(SimPhase::Sim, "step"_id, [&](EntityStore&, f64) { ++sum; });
    bench.title("World scheduling").unit("tick").batch(1).warmup(100).minEpochIterations(10000);
    auto tick = [&] {
        world.Tick(1.0 / 60.0);
        nb::doNotOptimizeAway(sum);
    };
    bench.run("seven phases, one native system", tick);
    scheduler.SetOverride("step"_id, "owner"_id, 1, [&](EntityStore&, f64) { ++sum; }, true);
    bench.run("seven phases, one replacement", tick);
}

void BenchScriptFields(ankerl::nanobench::Bench& bench) {
    using namespace sim;
    SimWorld world;
    LuauHost luau{world};
    const auto init = luau.EvalModChunk("stats", "setup", R"luau(
        assert(ecs.define_component("Stats", { hp = "i32", speed = "f64" }))
        local actor = ecs.create()
        local stats = { hp = 0, speed = 0 }
        assert(systems.register("Sim", "update", function(dt)
            for i = 1, 512 do
                stats.hp = i
                stats.speed = i + dt
                assert(ecs.set_component(actor, "Stats", stats))
            end
        end))
    )luau");
    if (!init) throw std::runtime_error(init.error().message);
    world.Tick(1.0 / 60.0);
    const auto bytes = luau.MemoryUsed();
    bench.title("Script components").unit("update").batch(512).warmup(10).minEpochIterations(30);
    bench.run("Luau update two fields", [&] { world.Tick(1.0 / 60.0); });
    if (luau.MemoryUsed() != bytes) throw std::runtime_error("Script storage changed during steady updates");
}
