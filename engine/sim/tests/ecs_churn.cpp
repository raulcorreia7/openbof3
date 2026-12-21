#include <engine/sim/world.hpp>

#include <cmath>
#include <doctest/doctest.h>
#include <vector>

namespace ecs_churn_test {

using engine::Vec3;

struct Velocity {
    Vec3 delta{0.0f};
};

struct PoisonedTag {};
struct HastedTag {};

} // namespace ecs_churn_test

namespace {

using namespace engine::sim;
using namespace ecs_churn_test;

TEST_CASE("ecs_churn: owning groups and sparse tags on 100k entities") {
    SimWorld world;
    auto& reg = world.registry();

    constexpr usize kEntityCount = 100'000;
    std::vector<entt::entity> entities(kEntityCount);

    reg.create(entities.begin(), entities.end());
    for (usize i = 0; i < kEntityCount; ++i) {
        const f32 x = static_cast<f32>(i);
        reg.emplace<Transform>(entities[i], Transform{Vec3{x, 0.0f, 0.0f}, Quat{1.0f, 0.0f, 0.0f, 0.0f}, Vec3{1.0f}});
        reg.emplace<Velocity>(entities[i], Velocity{Vec3{1.0f, 2.0f, 3.0f}});
    }

    auto grp = reg.group<Transform, Velocity>();
    f64 sum_x = 0.0;
    for (const entt::entity e : grp) {
        auto& tr = grp.get<Transform>(e);
        const auto& vel = grp.get<Velocity>(e);
        tr.position += vel.delta;
        sum_x += static_cast<f64>(tr.position.x);
    }

    REQUIRE_MESSAGE(grp.size() == kEntityCount, "100k owning group size mismatch");
    const f64 expected_sum =
        static_cast<f64>(kEntityCount) * static_cast<f64>(kEntityCount - 1) / 2.0 + static_cast<f64>(kEntityCount);
    REQUIRE_MESSAGE(std::abs(sum_x - expected_sum) < 1e-1, "100k iteration sum mismatch");

    for (usize round = 0; round < 3; ++round) {
        for (usize i = 0; i < kEntityCount; i += 2) {
            reg.emplace_or_replace<PoisonedTag>(entities[i]);
        }
        for (usize i = 1; i < kEntityCount; i += 2) {
            reg.emplace_or_replace<HastedTag>(entities[i]);
        }
        REQUIRE_MESSAGE(reg.view<PoisonedTag>().size() == kEntityCount / 2, "PoisonedTag count mismatch");
        REQUIRE_MESSAGE(reg.view<HastedTag>().size() == kEntityCount / 2, "HastedTag count mismatch");
        reg.clear<PoisonedTag>();
        reg.clear<HastedTag>();
    }

    REQUIRE_MESSAGE((reg.view<PoisonedTag>().empty() && reg.view<HastedTag>().empty()), "tags not cleared");
}

} // namespace
