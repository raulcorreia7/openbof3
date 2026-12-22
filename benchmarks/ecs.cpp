#include <engine/client/interpolation.hpp>
#include <engine/sim/luau_host.hpp>
#include <engine/sim/reactive.hpp>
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

void verify_interpolation_parity() {
    using namespace client;
    std::vector<std::pair<entt::entity, InterpolatedTransform>> out;
    entt::registry empty_reg;
    capture_prev_transforms(empty_reg);
    present_interpolated(empty_reg, kParityAlpha, out, true);
    if (!out.empty()) throw std::runtime_error("interpolation empty parity failed");

    entt::registry reg;
    const auto e_no_prev = reg.create();
    const auto e_move = reg.create();
    const auto e_tele = reg.create();
    reg.emplace<Transform>(e_no_prev, Transform{Vec3{kNoPrevX, 0.0f, 0.0f}});
    reg.emplace<Transform>(e_move, Transform{Vec3{0.0f, 0.0f, 0.0f}});
    reg.emplace<Transform>(e_tele, Transform{Vec3{0.0f, 0.0f, 0.0f}});
    capture_prev_transforms(reg);
    reg.get<Transform>(e_move).position.x = kMovedX;
    reg.get<Transform>(e_tele).position.x = kTeleportedX;
    reg.emplace<Teleported>(e_tele);
    reg.remove<PrevTransform>(e_no_prev);

    present_interpolated(reg, kParityAlpha, out, true);
    if (out.size() != kExpectedParityCount) throw std::runtime_error("interpolation count parity failed");
    if (reg.storage<Teleported>().size() != 0u) throw std::runtime_error("teleported clear parity failed");
    const f32 expected_mid_x = kMovedX * static_cast<f32>(kParityAlpha);
    for (const auto& [e, tr] : out) {
        if (e == e_no_prev && std::abs(tr.position.x - kNoPrevX) > kParityEps)
            throw std::runtime_error("interpolation missing-prev parity failed");
        if (e == e_move && std::abs(tr.position.x - expected_mid_x) > kParityEps)
            throw std::runtime_error("interpolation lerp parity failed");
        if (e == e_tele && std::abs(tr.position.x - kTeleportedX) > kParityEps)
            throw std::runtime_error("interpolation teleport parity failed");
    }
}

void bench_hierarchy_modern(nb::Bench& bench) {
    constexpr usize kBinaryHeapArity = 2u;
    SimWorld world;
    auto& reg = world.registry();
    std::vector<entt::entity> nodes(kModernCount);
    reg.create(nodes.begin(), nodes.end());
    for (usize i = 0; i < kModernCount; ++i) {
        reg.emplace<Transform>(nodes[i], Transform{Vec3{1.0f, 0.0f, 0.0f}});
    }
    for (usize i = 1; i < kModernCount; ++i) {
        if (!attach_child(reg, nodes[i], nodes[(i - 1u) / kBinaryHeapArity])) {
            throw std::runtime_error("hierarchy benchmark attach failed");
        }
    }
    propagate_transforms(reg);

    bench.title("EnTT 4.0 Modernization (4096 nodes / 10k entities)")
        .unit("batch")
        .warmup(kModernWarmupIters)
        .minEpochIterations(kModernMinEpochIters);

    bench.run("propagate_transforms steady-state (4096 nodes)", [&] {
        propagate_transforms(reg);
        nb::doNotOptimizeAway(reg.storage<WorldTransform>().size());
    });

    bench.run("propagate_transforms dirty sort (4096 nodes)", [&] {
        mark_hierarchy_dirty(reg);
        propagate_transforms(reg);
        nb::doNotOptimizeAway(reg.storage<WorldTransform>().size());
    });
}

void bench_interpolation_modern(nb::Bench& bench) {
    using namespace client;
    entt::registry reg;
    std::vector<entt::entity> ents(kModernInterpCount);
    reg.create(ents.begin(), ents.end());
    for (usize i = 0; i < kModernInterpCount; ++i) {
        reg.emplace<Transform>(ents[i], Transform{Vec3{static_cast<f32>(i), 0.0f, 0.0f}});
    }
    capture_prev_transforms(reg);
    std::vector<std::pair<entt::entity, InterpolatedTransform>> presented;
    presented.reserve(kModernInterpCount);

    bench.run("capture_prev_transforms steady-state (10k)", [&] {
        capture_prev_transforms(reg);
        nb::doNotOptimizeAway(reg.storage<PrevTransform>().size());
    });
    bench.run("present_interpolated no-teleported (10k)", [&] {
        present_interpolated(reg, kParityAlpha, presented, false);
        nb::doNotOptimizeAway(presented.data());
    });
}

void bench_dynamic_and_reactive_modern(nb::Bench& bench) {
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
    auto& reg = world.registry();
    auto& dyn = world.dynamic_storage();
    if (!dyn.register_component(schema)) throw std::runtime_error("BenchPod register failed");
    std::vector<entt::entity> ents(kModernInterpCount);
    reg.create(ents.begin(), ents.end());
    for (usize i = 0; i < kModernInterpCount; ++i) {
        const BenchPod v{static_cast<i32>(i), kBenchPodInitB};
        (void)dyn.emplace(kPodId, ents[i], ByteSpan{reinterpret_cast<const byte*>(&v), sizeof(v)});
    }

    bench.run("DynamicPodStorage sparse_set lookup (10k)", [&] {
        i64 sum = 0;
        for (const entt::entity e : ents) {
            sum += static_cast<const BenchPod*>(dyn.get(kPodId, e))->a;
        }
        nb::doNotOptimizeAway(sum);
    });

    for (usize i = 0; i < kModernInterpCount; ++i) reg.emplace<BenchPod>(ents[i], BenchPod{static_cast<i32>(i), 1.0f});
    constexpr StrID kDirtyId = "BenchPodDirty"_id;
    auto& dirty = observe_update<BenchPod>(reg, kDirtyId);
    bench.run("entt::reactive patch+drain 256/10k", [&] {
        for (usize i = 0; i < kModernReactiveBatch; ++i) {
            reg.patch<BenchPod>(ents[i * kModernReactiveStride], [](BenchPod& p) { ++p.a; });
        }
        i64 sum = 0;
        for (const auto [e, p] : std::as_const(dirty).view<const BenchPod>().each()) {
            (void)e;
            sum += p.a;
        }
        dirty.clear();
        nb::doNotOptimizeAway(sum);
    });
}

void populate(entt::registry& reg, std::vector<entt::entity>& entities) {
    entities.resize(kEntityCount);
    reg.create(entities.begin(), entities.end());
    for (usize i = 0; i < kEntityCount; ++i) {
        const f32 x = static_cast<f32>(i);
        reg.emplace<Transform>(entities[i], Transform{Vec3{x, 0.0f, 0.0f}, Quat{1.0f, 0.0f, 0.0f, 0.0f}, Vec3{1.0f}});
        reg.emplace<Velocity>(entities[i], Velocity{Vec3{1.0f, 2.0f, 3.0f}});
    }
}

} // namespace ecs_bench

void bench_ecs(ankerl::nanobench::Bench& bench) {
    using namespace ecs_bench;
    using namespace sim;
    bench.title("ECS 100k Entities").unit("batch").warmup(10).minEpochIterations(20);

    SimWorld world;
    auto& reg = world.registry();
    std::vector<entt::entity> entities;
    entities.reserve(kEntityCount);

    bench.run("recreate 100k entities + Transform/Velocity", [&] {
        reg.clear();
        populate(reg, entities);
        nb::doNotOptimizeAway(reg.view<Transform>().size());
    });

    {
        auto grp = reg.group<Transform, Velocity>();
        f64 sum_x = 0.0;
        bench.run("owning group iterate Transform+Velocity (100k)", [&] {
            sum_x = 0.0;
            for (const entt::entity e : grp) {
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

    verify_interpolation_parity();
    bench_hierarchy_modern(bench);
    bench_interpolation_modern(bench);
    bench_dynamic_and_reactive_modern(bench);
}

void bench_dispatch(ankerl::nanobench::Bench& bench) {
    using namespace sim;
    using namespace core::literals;
    namespace nb = ankerl::nanobench;
    constexpr usize batch_size = 512;
    SimWorld world;
    auto& bus = world.event_bus();
    bus.reserve<FrameEndEvent>(batch_size);
    u64 sum = 0;
    auto subscription = bus.subscribe<FrameEndEvent>([&](const auto& event) { sum += event.frame_index; });
    bench.title("World notifications").unit("event").batch(batch_size).warmup(10).minEpochIterations(30);
    bench.run("typed immediate, one listener", [&] {
        for (usize i = 0; i < batch_size; ++i) bus.trigger<FrameEndEvent>(i, 0u);
        nb::doNotOptimizeAway(sum);
    });
    bench.run("typed queued and flushed, one listener", [&] {
        for (usize i = 0; i < batch_size; ++i) bus.emit<FrameEndEvent>(i, 0u);
        bus.flush();
        nb::doNotOptimizeAway(sum);
    });
    auto& scheduler = world.scheduler();
    scheduler.register_system(SimPhase::Sim, "step"_id, [&](entt::registry&, f64) { ++sum; });
    bench.title("World scheduling").unit("tick").batch(1).warmup(100).minEpochIterations(10000);
    auto tick = [&] {
        world.tick(1.0 / 60.0);
        nb::doNotOptimizeAway(sum);
    };
    bench.run("seven phases, one native system", tick);
    scheduler.set_override("step"_id, "owner"_id, 1, [&](entt::registry&, f64) { ++sum; }, true);
    bench.run("seven phases, one replacement", tick);
}

void bench_script_fields(ankerl::nanobench::Bench& bench) {
    using namespace sim;
    SimWorld world;
    LuauHost luau{world};
    const auto init = luau.eval_mod_chunk("stats", "setup", R"luau(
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
    world.tick(1.0 / 60.0);
    const auto bytes = luau.memory_used();
    bench.title("Script components").unit("update").batch(512).warmup(10).minEpochIterations(30);
    bench.run("Luau update two fields", [&] { world.tick(1.0 / 60.0); });
    if (luau.memory_used() != bytes) throw std::runtime_error("Script storage changed during steady updates");
}
