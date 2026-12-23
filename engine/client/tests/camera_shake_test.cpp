#include <engine/client/camera_shake.hpp>

#include <cmath>
#include <doctest/doctest.h>
#include <fixtures/allocation_counter.hpp>

namespace {

using namespace client;
using namespace core;

TEST_CASE("camera_shake: trauma-squared scaling and determinism") {
    CameraShakeConfig cfg{};
    cfg.trauma_decay_per_sec = 0.0f;
    cfg.seed = 0x12345678u;

    CameraShake a{cfg};
    CameraShake b{cfg};
    a.SetTrauma(1.0f);
    b.SetTrauma(0.5f);
    a.Update(0.123f);
    b.Update(0.123f);

    CHECK(a.Sample().effective_shake == doctest::Approx(1.0f));
    CHECK(b.Sample().effective_shake == doctest::Approx(0.25f));
    CHECK(b.Sample().translation.x == doctest::Approx(a.Sample().translation.x * 0.25f));
    CHECK(b.Sample().rotation_euler_rad.z == doctest::Approx(a.Sample().rotation_euler_rad.z * 0.25f));

    // Identical config + seed + steps produce bit-exact match.
    CameraShake c{cfg};
    c.SetTrauma(1.0f);
    c.Update(0.123f);
    CHECK(c.Sample().translation.x == a.Sample().translation.x);
    CHECK(c.Sample().rotation_euler_rad.z == a.Sample().rotation_euler_rad.z);
}

TEST_CASE("camera_shake: directional hit recoil impulse and decay") {
    CameraShake shake;
    shake.AddRecoilImpulse(Vec3{1.0f, 0.0f, 0.0f}, 4.0f);
    shake.Update(0.05f);
    CHECK(shake.Sample().translation.x > 0.05f);
    CHECK(shake.Sample().translation.y == doctest::Approx(0.0f));

    for (u32 i = 0u; i < 60u; ++i) {
        shake.Update(1.0f / 60.0f);
    }
    CHECK(std::abs(shake.Sample().translation.x) < 0.01f);
}

TEST_CASE("camera_shake: accessibility ScreenShakeScale clamps to [0, 1]") {
    CameraShake shake;
    shake.SetTrauma(0.8f);
    shake.AddRecoilImpulse(Vec3{0.0f, 1.0f, 0.0f}, 3.0f);
    shake.Update(0.04f);

    shake.SetScreenShakeScale(2.5f);
    CHECK(shake.ScreenShakeScale() == doctest::Approx(1.0f));
    const CameraShakeOutput full = shake.Sample();

    shake.SetScreenShakeScale(0.5f);
    CHECK(shake.Sample().effective_shake == doctest::Approx(full.effective_shake * 0.5f));
    CHECK(shake.Sample().translation.y == doctest::Approx(full.translation.y * 0.5f));

    shake.SetScreenShakeScale(0.0f);
    CHECK(shake.Sample().effective_shake == doctest::Approx(0.0f));
    CHECK(shake.Sample().translation.x == doctest::Approx(0.0f));
    CHECK(shake.Sample().translation.y == doctest::Approx(0.0f));
    CHECK(shake.Sample().rotation_euler_rad.z == doctest::Approx(0.0f));

    shake.SetScreenShakeScale(-1.0f);
    CHECK(shake.ScreenShakeScale() == doctest::Approx(0.0f));
}

TEST_CASE("camera_shake: zero steady-state allocations over 120 frames") {
    CameraShake shake;
    fixtures::AllocationCounter counter;
    for (u32 frame = 0u; frame < 120u; ++frame) {
        if (frame % 15u == 0u) {
            shake.AddTrauma(0.6f);
            shake.AddRecoilImpulse(Vec3{1.0f, 0.5f, 0.0f}, 2.0f);
        }
        shake.Update(1.0f / 60.0f);
        (void)shake.Sample();
    }
    const u64 allocs = counter.Finish();
    CHECK_MESSAGE(allocs == 0u, "CameraShake performed heap allocations");
}

} // namespace
