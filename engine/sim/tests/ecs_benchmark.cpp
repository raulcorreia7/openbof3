#include <engine/sim/world.hpp>

#include <chrono>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {

using namespace engine::sim;
using Clock = std::chrono::steady_clock;

void check(bool cond, const char* msg) {
    if (!cond) throw std::runtime_error(msg);
}

struct Velocity {
    Vec3 delta{0.0f};
};

struct PoisonedTag {};
struct HastedTag {};

void test_100k_entities_and_churn() {
    SimWorld world;
    auto& reg = world.registry();

    constexpr usize kEntityCount = 100'000;
    std::vector<entt::entity> entities(kEntityCount);

    const auto t0 = Clock::now();
    reg.create(entities.begin(), entities.end());
    for (usize i = 0; i < kEntityCount; ++i) {
        const f32 x = static_cast<f32>(i);
        reg.emplace<Transform>(entities[i], Transform{Vec3{x, 0.0f, 0.0f}, Quat{1.0f, 0.0f, 0.0f, 0.0f}, Vec3{1.0f}});
        reg.emplace<Velocity>(entities[i], Velocity{Vec3{1.0f, 2.0f, 3.0f}});
    }
    const auto t1 = Clock::now();

    // Owning group iteration over 100,000 entities
    auto grp = reg.group<Transform, Velocity>();
    f64 sum_x = 0.0;
    const auto t2 = Clock::now();
    for (const entt::entity e : grp) {
        auto& tr = grp.get<Transform>(e);
        const auto& vel = grp.get<Velocity>(e);
        tr.position += vel.delta;
        sum_x += static_cast<f64>(tr.position.x);
    }
    const auto t3 = Clock::now();

    check(grp.size() == kEntityCount, "100k owning group size mismatch");
    const f64 expected_sum =
        static_cast<f64>(kEntityCount) * static_cast<f64>(kEntityCount - 1) / 2.0 + static_cast<f64>(kEntityCount);
    check(std::abs(sum_x - expected_sum) < 1e-1, "100k iteration sum mismatch");

    // High-churn status tag add/remove across 100,000 entities (zero archetype thrash in sparse sets)
    const auto t4 = Clock::now();
    for (usize round = 0; round < 3; ++round) {
        for (usize i = 0; i < kEntityCount; i += 2) {
            reg.emplace_or_replace<PoisonedTag>(entities[i]);
        }
        for (usize i = 1; i < kEntityCount; i += 2) {
            reg.emplace_or_replace<HastedTag>(entities[i]);
        }
        check(reg.view<PoisonedTag>().size() == kEntityCount / 2, "PoisonedTag count mismatch");
        check(reg.view<HastedTag>().size() == kEntityCount / 2, "HastedTag count mismatch");
        reg.clear<PoisonedTag>();
        reg.clear<HastedTag>();
    }
    const auto t5 = Clock::now();

    check(reg.view<PoisonedTag>().empty() && reg.view<HastedTag>().empty(), "tags not cleared");

    const f64 create_ms = std::chrono::duration<f64, std::milli>(t1 - t0).count();
    const f64 iter_ms = std::chrono::duration<f64, std::milli>(t3 - t2).count();
    const f64 churn_ms = std::chrono::duration<f64, std::milli>(t5 - t4).count();

    std::cout << "ecs_benchmark(100k): create=" << create_ms << "ms, group_iter=" << iter_ms
              << "ms, tag_churn_3x=" << churn_ms << "ms\n";
}

} // namespace

int main() {
    try {
        test_100k_entities_and_churn();
    } catch (const std::exception& err) {
        std::cerr << err.what() << '\n';
        return 1;
    }
    return 0;
}
