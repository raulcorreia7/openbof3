#include <engine/sim/physics.hpp>

#include <array>
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {

using namespace engine::sim;

void check(bool cond, const char* msg) {
    if (!cond) throw std::runtime_error(msg);
}

PhysicsWorld make_test_world(u32& out_char_id) {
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
    world.set_heightfield(std::move(hf));

    // Climbable step box at x=[3, 4], height 0.35 (<= 0.45 step_height)
    (void)world.add_static_box(Aabb{Vec3{3.0f, 0.0f, 3.0f}, Vec3{4.0f, 0.95f, 6.0f}});
    // Tall wall at x=[7, 8] spanning z=[0, 20] to test wall slide
    (void)world.add_static_box(Aabb{Vec3{7.0f, 0.0f, 0.0f}, Vec3{8.0f, 5.0f, 20.0f}});

    CharacterBody init{};
    init.position = Vec3{1.0f, 2.0f, 4.5f};
    out_char_id = world.create_character(init);
    return world;
}

void test_deterministic_replay_and_snapshot() {
    u32 id1 = 0;
    u32 id2 = 0;
    PhysicsWorld w1 = make_test_world(id1);
    PhysicsWorld w2 = make_test_world(id2);

    constexpr f32 kDt = 1.0f / 60.0f;
    PhysicsSnapshot mid_snap{};

    for (u32 tick = 0; tick < 180; ++tick) {
        CharacterInput in{};
        in.wish_velocity = Vec3{4.0f, 0.0f, 1.5f};
        in.jump = (tick == 40u);
        const std::array<std::pair<u32, CharacterInput>, 1> frame_in{{{id1, in}}};
        w1.step(kDt, frame_in);

        const std::array<std::pair<u32, CharacterInput>, 1> frame_in2{{{id2, in}}};
        w2.step(kDt, frame_in2);

        if (tick == 90u) {
            mid_snap = w1.snapshot();
        }
    }

    // 1. Two independent runs produce bit-identical state hashes!
    check(w1.state_hash() == w2.state_hash(), "deterministic physics replay diverged!");

    const CharacterBody* ch1 = w1.character(id1);
    check(ch1 != nullptr, "character missing");
    // Wall at x=7.0 stops X progress while Z wall-slides cleanly!
    check(ch1->position.x < 7.05f && ch1->position.z > 5.0f, "wall-slide behavior mismatch");

    // 2. Snapshot/restore mid-run and replay ticks 91..179 must match continuous run bit-for-bit!
    w2.restore(mid_snap);
    for (u32 tick = 91; tick < 180; ++tick) {
        CharacterInput in{};
        in.wish_velocity = Vec3{4.0f, 0.0f, 1.5f};
        in.jump = (tick == 40u);
        const std::array<std::pair<u32, CharacterInput>, 1> frame_in2{{{id2, in}}};
        w2.step(kDt, frame_in2);
    }
    check(w1.state_hash() == w2.state_hash(), "snapshot/restore mid-run replay diverged!");
}

} // namespace

int main() {
    try {
        test_deterministic_replay_and_snapshot();
    } catch (const std::exception& err) {
        std::cerr << err.what() << '\n';
        return 1;
    }
    return 0;
}
