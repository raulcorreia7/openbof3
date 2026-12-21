#include <bof3/bmagic_rules.hpp>
#include <bof3/types.hpp>

#include <array>
#include <doctest/doctest.h>

TEST_CASE("BMagicRules allocates free slots across arbitrary record strides") {
    struct Slot {
        bof3::u8 flags{};
        bof3::u8 padding[11]{};
    };
    std::array<Slot, 4> pool{};

    CHECK(bof3::BMagicRules::alloc_free_slot(&pool[0].flags, sizeof(Slot), pool.size()) == 0u);
    CHECK(bof3::BMagicRules::alloc_free_slot(&pool[0].flags, sizeof(Slot), pool.size()) == 1u);
    pool[0].flags = 0u;
    CHECK(bof3::BMagicRules::alloc_free_slot(&pool[0].flags, sizeof(Slot), pool.size()) == 0u);
    CHECK(bof3::BMagicRules::alloc_free_slot(&pool[0].flags, sizeof(Slot), pool.size()) == 2u);
    CHECK(bof3::BMagicRules::alloc_free_slot(&pool[0].flags, sizeof(Slot), pool.size()) == 3u);
    CHECK(bof3::BMagicRules::alloc_free_slot(&pool[0].flags, sizeof(Slot), pool.size()) == bof3::BMagicRules::kNoSlot);
    CHECK(bof3::BMagicRules::alloc_free_slot(nullptr, sizeof(Slot), pool.size()) == bof3::BMagicRules::kNoSlot);
}

TEST_CASE("BMagicRules palette fade, sparkle wait, and countdown transitions match retail timing") {
    bof3::u8 count = 2u;
    bof3::u8 mode = 1u;
    CHECK_FALSE(bof3::BMagicRules::step_countdown_advance(count, mode, bof3::BMagicRules::kPaletteFadeFrames));
    CHECK(count == 1u);
    CHECK(mode == 1u);
    CHECK(bof3::BMagicRules::step_countdown_advance(count, mode, bof3::BMagicRules::kPaletteFadeFrames));
    CHECK(count == 8u);
    CHECK(mode == 2u);

    count = 1u;
    const auto bright = bof3::BMagicRules::step_palette_fade(bof3::BMagicPaletteFadeDirection::Brighten, count, mode);
    CHECK(bright.delta == 1);
    CHECK(bright.finished);
    CHECK(mode == 3u);

    CHECK_FALSE(
        bof3::BMagicRules::step_wait_below_threshold(5u, bof3::BMagicRules::kSparkleWaitThreshold, count, mode));
    CHECK(bof3::BMagicRules::step_wait_below_threshold(4u, bof3::BMagicRules::kSparkleWaitThreshold, count, mode));
    CHECK(count == 8u);
    CHECK(mode == 4u);

    count = 1u;
    const auto dark = bof3::BMagicRules::step_palette_fade(bof3::BMagicPaletteFadeDirection::Darken, count, mode);
    CHECK(dark.delta == -1);
    CHECK(dark.finished);
    CHECK(mode == 5u);

    CHECK(bof3::BMagicRules::sparkle_launch_delay(5u, 0u) == 1u);
    CHECK(bof3::BMagicRules::sparkle_launch_delay(5u, 3u) == 1u);
    CHECK(bof3::BMagicRules::sparkle_launch_delay(5u, 4u) == 6u);
}

TEST_CASE("BMagicRules ring expand/end and buff spike spin/orbit match retail curves") {
    const auto ebon = bof3::BMagicRules::ring_spec(bof3::BMagicRingSpell::Ebonfire);
    const auto flare = bof3::BMagicRules::ring_spec(bof3::BMagicRingSpell::Flare);
    CHECK(ebon.effect_id == 52u);
    CHECK_FALSE(ebon.apply_damage_before_sound);
    CHECK(flare.effect_id == 22u);
    CHECK(flare.apply_damage_before_sound);

    bof3::u8 radius = 15u;
    bof3::u8 shade = 15u;
    bof3::u8 mode = 1u;
    CHECK(bof3::BMagicRules::step_ring_expand(radius, shade, mode, ebon.expand_limit));
    CHECK(radius == 16u);
    CHECK(shade == 16u);
    CHECK(mode == 2u);

    CHECK_FALSE(bof3::BMagicRules::step_ring_end(4u, radius, shade));
    CHECK(radius == 16u);
    CHECK(shade == 16u);
    CHECK_FALSE(bof3::BMagicRules::step_ring_end(3u, radius, shade));
    CHECK(radius == 15u);
    CHECK(shade == 16u);
    shade = 1u;
    CHECK(bof3::BMagicRules::step_ring_end(0u, radius, shade));
    CHECK(shade == 0u);

    bof3::i32 var0 = 4;
    bof3::i32 var1 = 0;
    bof3::i32 var2 = 0;
    bof3::i32 var5 = 0;
    bof3::u8 arg_count = 10u;
    bof3::u8 timer = 1u;
    bof3::u8 step = 3u;
    const auto spin = bof3::BMagicRules::step_buff_spike_spin(var0, var1, var2, var5, arg_count, timer, 0u, step);
    CHECK(spin.glow_mask == 0x40u);
    CHECK(spin.play_sound);
    CHECK(spin.advanced);
    CHECK(arg_count == 14u);
    CHECK(var1 == 8);
    CHECK(var2 == 8);
    CHECK(var5 == 8);
    CHECK(step == 4u);

    bof3::i32 orbit_var1 = 8;
    bof3::u8 orbit_arg = 0u;
    bof3::u8 orbit_phase = 30u;
    bof3::u8 orbit_timer = 15u;
    const auto orbit = bof3::BMagicRules::step_buff_spike_orbit(4, orbit_var1, orbit_arg, orbit_phase, orbit_timer);
    CHECK(orbit_var1 == 12);
    CHECK(orbit_arg == 4u);
    CHECK(orbit_phase == 32u);
    CHECK(orbit.angle == 0);
    CHECK(orbit.radius == (15 * 12) + 0xB0);
    CHECK(orbit.finished);
}

TEST_CASE("BMagicRules Jolt/Lightning release increments param.timer every frame") {
    bof3::u8 arg_count = 1u;
    bof3::u8 param_timer = 0u;
    bof3::u8 timer = 9u;
    bof3::u8 step = 0u;
    CHECK(bof3::BMagicRules::step_countdown_pick_random(arg_count, param_timer, timer, step, 0xABu));
    CHECK(param_timer == 0x0Bu);
    CHECK(arg_count == 0u);
    CHECK(timer == 0u);
    CHECK(step == 1u);

    for (bof3::i32 tick = 0; tick < 3; ++tick) {
        CHECK_FALSE(bof3::BMagicRules::step_bolt_rise(param_timer, timer, arg_count, step));
    }
    CHECK(bof3::BMagicRules::step_bolt_rise(param_timer, timer, arg_count, step));
    CHECK(param_timer == 0x0Fu);
    CHECK(arg_count == 8u);
    CHECK(step == 2u);

    for (bof3::u32 tick = 0u; tick < 7u; ++tick) {
        CHECK_FALSE(bof3::BMagicRules::step_release_target(param_timer, arg_count, step));
        CHECK(param_timer == static_cast<bof3::u8>(0x10u + tick));
        CHECK(arg_count == static_cast<bof3::u8>(7u - tick));
    }
    CHECK(bof3::BMagicRules::step_release_target(param_timer, arg_count, step));
    CHECK(param_timer == 0x17u);
    CHECK(arg_count == 0u);
    CHECK(step == 3u);
    CHECK(bof3::BMagicRules::target_battler_id(true, 4u) == 7u);
    CHECK(bof3::BMagicRules::target_battler_id(false, 2u) == 2u);
}

TEST_CASE("BMagicRules group heal specs and zero-tick completion") {
    const auto vit = bof3::BMagicRules::group_heal_spec(bof3::BMagicGroupHealSpell::Vitalize);
    const auto vig = bof3::BMagicRules::group_heal_spec(bof3::BMagicGroupHealSpell::Vigor);
    CHECK(vit.fade_handler_id == 0x26u);
    CHECK(vit.task_variant == 0u);
    CHECK(vig.fade_handler_id == 0x24u);
    CHECK(vig.task_variant == 1u);
    CHECK(bof3::BMagicRules::should_finish_on_zero_tick(0u, 0u));
    CHECK_FALSE(bof3::BMagicRules::should_finish_on_zero_tick(1u, 0u));
    CHECK_FALSE(bof3::BMagicRules::should_finish_on_zero_tick(0u, 1u));
}
