#include <engine/client/interpolation.hpp>
#include <engine/core/clock.hpp>
#include <engine/sim/world.hpp>

#include <chrono>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {

using namespace engine::client;
using namespace engine::core;
using namespace engine::sim;

void check(bool cond, const char* msg) {
    if (!cond) throw std::runtime_error(msg);
}

void run_interpolation_profile(u32 sim_hz, u32 present_hz) {
    SimWorld world;
    auto& reg = world.registry();

    const entt::entity mover = reg.create();
    reg.emplace<Transform>(mover, Transform{Vec3{0.0f, 0.0f, 0.0f}});
    capture_prev_transforms(reg);

    const auto sim_step = std::chrono::nanoseconds(1'000'000'000LL / sim_hz);
    const auto present_step = std::chrono::nanoseconds(1'000'000'000LL / present_hz);
    FixedStepClock clock{sim_step};

    std::vector<std::pair<entt::entity, InterpolatedTransform>> presented;
    f32 last_x = -1.0f;

    // 1. Continuous smooth motion over 12 presentation frames: position.x must advance monotonically!
    for (u32 frame = 0; frame < 12; ++frame) {
        const u64 steps = clock.advance(present_step);
        for (u64 s = 0; s < steps; ++s) {
            capture_prev_transforms(reg);
            reg.get<Transform>(mover).position.x += 10.0f;
        }
        const f64 alpha = static_cast<f64>(clock.remainder().count()) / static_cast<f64>(clock.step_duration().count());
        present_interpolated(reg, alpha, presented);
        check(presented.size() == 1u, "expected 1 presented entity");
        const f32 x = presented[0].second.position.x;
        check(x >= last_x - 1e-4f, "interpolated x moved backwards during continuous motion");
        last_x = x;
    }
    check(last_x > 0.0f, "entity did not advance during interpolated simulation");

    // 2. Teleported camera/entity cut: instant snap to x = 1000.0 with ZERO intermediate warp-smear!
    capture_prev_transforms(reg);
    reg.get<Transform>(mover).position.x = 1000.0f;
    reg.emplace_or_replace<Teleported>(mover);

    // Sample at mid-step alpha = 0.25 -> must snap directly to 1000.0 (not 0.25 * 1000)!
    present_interpolated(reg, 0.25, presented, true);
    check(std::abs(presented[0].second.position.x - 1000.0f) < 1e-4f,
          "Teleported entity exhibited warp-smear instead of instant snap");
    check(!reg.all_of<Teleported>(mover), "Teleported tag was not cleared after presentation snapshot");

    // 3. Subsequent movement after teleport resumes smooth interpolation cleanly!
    capture_prev_transforms(reg);
    reg.get<Transform>(mover).position.x = 1020.0f;
    present_interpolated(reg, 0.5, presented, true);
    check(std::abs(presented[0].second.position.x - 1010.0f) < 1e-4f,
          "post-teleport interpolation did not resume smoothly");
}

} // namespace

int main() {
    try {
        run_interpolation_profile(30u, 120u);
        run_interpolation_profile(60u, 240u);
    } catch (const std::exception& err) {
        std::cerr << err.what() << '\n';
        return 1;
    }
    return 0;
}
