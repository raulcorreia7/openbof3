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
        const StrID id = builtin_feedback_cue_id(cue);
        CHECK(!id.empty());
        CHECK(world.find_cue(id) != nullptr);
    }

    const StrID custom_id = "spell.thunder"_id;
    CHECK(world.register_cue(custom_id, FeedbackCueDef{
                                            .low_freq = 0.6f,
                                            .high_freq = 0.9f,
                                            .duration_sec = 0.25f,
                                            .cooldown_sec = 0.1f,
                                            .priority = 5u,
                                        }));
    CHECK(world.trigger(custom_id, 1u));
    const FeedbackDeviceOutput out = world.device_output(1u);
    CHECK(out.active);
    CHECK(out.high_freq == doctest::Approx(0.9f));
}

TEST_CASE("feedback_world: cooldown deduplication and adaptive trigger expiry") {
    FeedbackWorld world;
    CHECK(world.trigger(BuiltinFeedbackCue::DragonRoar, 0u));
    // Immediate repeat within cooldown is suppressed.
    CHECK(!world.trigger(BuiltinFeedbackCue::DragonRoar, 0u));
    const FeedbackDeviceOutput roar = world.device_output(0u);
    CHECK(roar.active);
    CHECK(roar.low_freq == doctest::Approx(1.0f));
    CHECK(roar.triggers.left_resistance == doctest::Approx(0.8f));
    CHECK(roar.triggers.right_resistance == doctest::Approx(0.8f));

    // After cooldown expires, re-trigger succeeds.
    world.update(0.30f);
    CHECK(world.trigger(BuiltinFeedbackCue::DragonRoar, 0u));
    // Advance past full duration to verify clean expiry.
    world.update(1.0f);
    CHECK(world.active_count() == 0u);
    CHECK(!world.device_output(0u).active);
}

TEST_CASE("feedback_world: per-device and master intensity scaling") {
    FeedbackWorld world;
    REQUIRE(world.set_device_scale(0u, 0.5f));
    REQUIRE(world.set_device_scale(1u, 0.0f));
    CHECK(world.trigger(BuiltinFeedbackCue::HitCrit, 0u));
    CHECK(world.trigger(BuiltinFeedbackCue::HitCrit, 1u));

    CHECK(world.device_output(0u).low_freq == doctest::Approx(0.425f));
    CHECK(!world.device_output(1u).active);

    world.set_master_scale(0.0f);
    CHECK(!world.device_output(0u).active);
    world.set_master_scale(2.0f);
    CHECK(world.device_output(0u).low_freq == doctest::Approx(0.85f));
}

TEST_CASE("feedback_world: zero steady-state allocations over 120 frames") {
    FeedbackWorld world;
    REQUIRE(world.set_device_scale(0u, 1.0f));
    fixtures::AllocationCounter counter;
    for (u32 frame = 0u; frame < 120u; ++frame) {
        if (frame % 4u == 0u) {
            (void)world.trigger(BuiltinFeedbackCue::HitLight, 0u);
        }
        if (frame % 15u == 0u) {
            (void)world.trigger(BuiltinFeedbackCue::FishingBite, 0u);
        }
        world.update(1.0f / 60.0f);
        (void)world.device_output(0u);
    }
    const u64 allocs = counter.finish();
    CHECK_MESSAGE(allocs == 0u, "FeedbackWorld performed heap allocations in steady state");
}

} // namespace
