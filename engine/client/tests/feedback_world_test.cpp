#include <engine/client/feedback_world.hpp>

#include <doctest/doctest.h>
#include <fixtures/allocation_counter.hpp>

namespace {

using namespace client;
using namespace core;
using namespace core::literals;

TEST_CASE("feedback_world: built-in cues and custom registration") {
    FeedbackWorld world;
    const BuiltinFeedbackCue builtins[] = {
        BuiltinFeedbackCue::HitLight,    BuiltinFeedbackCue::HitCrit, BuiltinFeedbackCue::DragonRoar,
        BuiltinFeedbackCue::FishingBite, BuiltinFeedbackCue::UITick,  BuiltinFeedbackCue::UIConfirm,
        BuiltinFeedbackCue::UIError,
    };
    for (const BuiltinFeedbackCue cue : builtins) {
        const StrID id = BuiltinFeedbackCueId(cue);
        CHECK(!id.empty());
        CHECK(world.FindCue(id) != nullptr);
    }

    const StrID custom_id = "spell.thunder"_id;
    CHECK(world.RegisterCue(custom_id, FeedbackCueDef{
                                           .low_freq = 0.6f,
                                           .high_freq = 0.9f,
                                           .duration_sec = 0.25f,
                                           .cooldown_sec = 0.1f,
                                           .priority = 5u,
                                       }));
    CHECK(world.Trigger(custom_id, 1u));
    const FeedbackDeviceOutput out = world.DeviceOutput(1u);
    CHECK(out.active);
    CHECK(out.high_freq == doctest::Approx(0.9f));
}

TEST_CASE("feedback_world: cooldown deduplication and adaptive trigger expiry") {
    FeedbackWorld world;
    CHECK(world.Trigger(BuiltinFeedbackCue::DragonRoar, 0u));
    // Immediate repeat within cooldown is suppressed.
    CHECK(!world.Trigger(BuiltinFeedbackCue::DragonRoar, 0u));
    const FeedbackDeviceOutput roar = world.DeviceOutput(0u);
    CHECK(roar.active);
    CHECK(roar.low_freq == doctest::Approx(1.0f));
    CHECK(roar.triggers.left_resistance == doctest::Approx(0.8f));
    CHECK(roar.triggers.right_resistance == doctest::Approx(0.8f));

    // After cooldown expires, re-trigger succeeds.
    world.Update(0.30f);
    CHECK(world.Trigger(BuiltinFeedbackCue::DragonRoar, 0u));
    // Advance past full duration to verify clean expiry.
    world.Update(1.0f);
    CHECK(world.ActiveCount() == 0u);
    CHECK(!world.DeviceOutput(0u).active);
}

TEST_CASE("feedback_world: per-device and master intensity scaling") {
    FeedbackWorld world;
    REQUIRE(world.SetDeviceScale(0u, 0.5f));
    REQUIRE(world.SetDeviceScale(1u, 0.0f));
    CHECK(world.Trigger(BuiltinFeedbackCue::HitCrit, 0u));
    CHECK(world.Trigger(BuiltinFeedbackCue::HitCrit, 1u));

    CHECK(world.DeviceOutput(0u).low_freq == doctest::Approx(0.425f));
    CHECK(!world.DeviceOutput(1u).active);

    world.SetMasterScale(0.0f);
    CHECK(!world.DeviceOutput(0u).active);
    world.SetMasterScale(2.0f);
    CHECK(world.DeviceOutput(0u).low_freq == doctest::Approx(0.85f));
}

TEST_CASE("feedback_world: ADSR haptic envelope shaping") {
    FeedbackCueDef env_cue{};
    env_cue.low_freq = 1.0f;
    env_cue.high_freq = 0.8f;
    env_cue.duration_sec = 0.4f;
    env_cue.cooldown_sec = 0.0f;
    env_cue.priority = 5u;
    env_cue.attack_sec = 0.1f;
    env_cue.sustain_sec = 0.1f;
    env_cue.decay_sec = 0.2f;
    env_cue.sustain_level = 0.5f;

    CHECK(EvalAdsrEnvelope(env_cue, 0.0f) == doctest::Approx(0.0f));
    CHECK(EvalAdsrEnvelope(env_cue, 0.05f) == doctest::Approx(0.5f));
    CHECK(EvalAdsrEnvelope(env_cue, 0.15f) == doctest::Approx(0.5f));
    CHECK(EvalAdsrEnvelope(env_cue, 0.30f) == doctest::Approx(0.25f));
    CHECK(EvalAdsrEnvelope(env_cue, 0.45f) == doctest::Approx(0.0f));

    FeedbackWorld world;
    const StrID id = "haptics.adsr_pulse"_id;
    REQUIRE(world.RegisterCue(id, env_cue));
    REQUIRE(world.Trigger(id, 0u));
    CHECK(world.DeviceOutput(0u).low_freq == doctest::Approx(0.0f));

    world.Update(0.05f);
    CHECK(world.DeviceOutput(0u).low_freq == doctest::Approx(0.5f));
    CHECK(world.DeviceOutput(0u).high_freq == doctest::Approx(0.4f));

    world.Update(0.10f);
    CHECK(world.DeviceOutput(0u).low_freq == doctest::Approx(0.5f));

    world.Update(0.15f);
    CHECK(world.DeviceOutput(0u).low_freq == doctest::Approx(0.25f));

    world.Update(0.20f);
    CHECK(world.ActiveCount() == 0u);
}

TEST_CASE("feedback_world: zero steady-state allocations over 120 frames") {
    FeedbackWorld world;
    REQUIRE(world.SetDeviceScale(0u, 1.0f));
    fixtures::AllocationCounter counter;
    for (u32 frame = 0u; frame < 120u; ++frame) {
        if (frame % 4u == 0u) {
            (void)world.Trigger(BuiltinFeedbackCue::HitLight, 0u);
        }
        if (frame % 15u == 0u) {
            (void)world.Trigger(BuiltinFeedbackCue::FishingBite, 0u);
        }
        world.Update(1.0f / 60.0f);
        (void)world.DeviceOutput(0u);
    }
    const u64 allocs = counter.Finish();
    CHECK_MESSAGE(allocs == 0u, "FeedbackWorld performed heap allocations in steady state");
}

} // namespace
