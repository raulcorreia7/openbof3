#include <engine/sim/luau_host.hpp>
#include <engine/sim/world.hpp>

#include <nanobench.h>
#include <stdexcept>
#include <vector>

namespace ecs_bench {

using namespace engine::sim;
namespace nb = ankerl::nanobench;

struct Velocity {
    Vec3 delta{0.0f};
};

struct PoisonedTag {};
struct HastedTag {};

constexpr usize kEntityCount = 100'000;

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
    using namespace engine::sim;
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
}

void bench_dispatch(ankerl::nanobench::Bench& bench) {
    using namespace engine::sim;
    using namespace engine::core::literals;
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
    using namespace engine::sim;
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
