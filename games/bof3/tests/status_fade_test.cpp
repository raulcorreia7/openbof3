#include <bof3/status_fade.hpp>
#include <bof3/types.hpp>

#include <doctest/doctest.h>
#include <utility>

namespace {

using namespace bof3;

TEST_CASE("StatusFade poison starts the retail palette fade and follows tunable data") {
    StatusFade rules{};
    CHECK(rules.valid());
    const auto poisoned = rules.start_status(0x80u);
    CHECK(poisoned.active);
    CHECK(poisoned.palette.red == -6);
    CHECK(poisoned.palette.green == -10);
    CHECK(poisoned.palette.blue == 0);
    CHECK(poisoned.palette.flags == 0);

    for (bof3::u32 status : {0u, 0x40u, 0x7fu, 0x100u}) CHECK_FALSE(rules.start_status(status).active);
    CHECK(rules.start_status(0x80u | 0x04u).active);

    rules.poison_mask = 0x04u;
    rules.poison_palette = {3, -2, 7, 1};
    CHECK_FALSE(rules.start_status(0x80u).active);
    const auto custom = rules.start_status(0x04u);
    CHECK(custom.active);
    CHECK(custom.palette.red == 3);
    CHECK(custom.palette.green == -2);
    CHECK(custom.palette.blue == 7);
    CHECK(custom.palette.flags == 1);

    CHECK(rules.spawn_effect_type(true) == 6u);
    CHECK(rules.spawn_effect_type(false) == 0u);
    CHECK(rules.spawn_initial_count == 0u);
}

TEST_CASE("StatusFade recovery chances and penalties match retail comparison data") {
    StatusFade rules{};
    const bof3::u8 chances[4] = {0x19, 0x32, 0x4B, 0x00};
    const bof3::u8 penalties[8] = {0xC8, 0x96, 0x64, 0x4B, 0x32, 0x19, 0x00, 0x00};

    CHECK_FALSE(rules.chance_passes(0u, 0));
    for (bof3::u32 counter = 1u; counter <= 255u; ++counter) {
        for (bof3::i32 roll = 0; roll < 100; ++roll) {
            const bool expected = counter < 3u ? std::cmp_greater_equal(chances[counter], roll) : roll < 76;
            CHECK(rules.chance_passes(counter, roll) == expected);
        }
    }
    CHECK(rules.chance_passes(1u, 50));
    CHECK_FALSE(rules.chance_passes(1u, 51));
    CHECK(rules.chance_passes(2u, 75));
    CHECK_FALSE(rules.chance_passes(2u, 76));
    CHECK(rules.chance_passes(3u, 75));
    CHECK_FALSE(rules.chance_passes(3u, 76));

    for (bof3::u32 resistance = 0u; resistance < 8u; ++resistance) {
        const bof3::i32 limit = 10000 - penalties[resistance] * 50;
        const auto expected_limit = bof3::i64{10000} - static_cast<bof3::i64>(penalties[resistance]) * 50;
        CHECK(static_cast<bof3::i64>(limit) == expected_limit);
        CHECK(rules.recovery_penalty(resistance) == penalties[resistance]);
        CHECK(rules.recovery_passes(resistance, limit));
        CHECK_FALSE(rules.recovery_passes(resistance, limit + 1));
        CHECK(rules.recovery_passes(resistance, 0));
    }
    CHECK(rules.recovery_penalty(8u) == 0u);
    CHECK(rules.recovery_passes(8u, 10000));
    CHECK_FALSE(rules.recovery_passes(0u, 1)); // 200 * 50 removes the whole 10,000 basis.
    CHECK(rules.recovery_passes(5u, 8750));
    CHECK_FALSE(rules.recovery_passes(5u, 8751));

    rules.recovery_chances[1] = 10u;
    rules.recovery_penalties[2] = 0u;
    CHECK(rules.chance_passes(1u, 10));
    CHECK_FALSE(rules.chance_passes(1u, 11));
    CHECK(rules.recovery_passes(2u, 9999));
}

TEST_CASE("StatusFade screen flash timing matches retail raise, lower, fade and effect boundaries") {
    StatusFade rules{};
    const auto start = rules.start_flash();
    CHECK(start.count == 2u);
    CHECK(start.offset == 0x100);
    CHECK(start.shade == 0);

    bof3::u32 count = start.count;
    bof3::i32 shade = start.shade;
    const bof3::i32 raised_shades[] = {0, 8, 16};
    const bof3::u32 raised_counts[] = {1u, 0u, 2u};
    const bool raised_advance[] = {false, false, true};
    for (bof3::u32 i = 0; i < 3u; ++i) {
        CHECK(shade == raised_shades[i]);
        const auto step = rules.raise_flash(count, shade);
        CHECK(step.shade == raised_shades[i] + 8);
        CHECK(step.count == raised_counts[i]);
        CHECK(step.advance == raised_advance[i]);
        count = step.count;
        shade = step.shade;
    }
    CHECK(shade == 24);
    const bof3::i32 lowered_shades[] = {24, 16, 8};
    const bof3::u32 lowered_counts[] = {1u, 0u, 0u};
    const bool lowered_finished[] = {false, false, true};
    for (bof3::u32 i = 0; i < 3u; ++i) {
        CHECK(shade == lowered_shades[i]);
        const auto step = rules.lower_flash(count, shade);
        CHECK(step.shade == lowered_shades[i] - 8);
        CHECK(step.count == lowered_counts[i]);
        CHECK(step.finished == lowered_finished[i]);
        count = step.count;
        shade = step.shade;
    }
    CHECK(shade == 0);

    rules.flash_initial_count = 1u;
    rules.flash_initial_offset = 0x200;
    rules.flash_initial_shade = 2;
    rules.flash_shade_step = 4;
    rules.flash_reload_count = 3u;
    const auto custom_start = rules.start_flash();
    CHECK(custom_start.count == 1u);
    CHECK(custom_start.offset == 0x200);
    CHECK(custom_start.shade == 2);
    const auto custom_raise = rules.raise_flash(0u, 10);
    CHECK(custom_raise.count == 3u);
    CHECK(custom_raise.shade == 14);
    CHECK(custom_raise.advance);

    CHECK(rules.start_fade() == 0u);
    bof3::u8 fade = rules.start_fade();
    for (bof3::u32 value = 1u; value <= 255u; ++value) {
        const auto step = rules.raise_fade(fade);
        CHECK(step.count == value);
        CHECK(step.finished == (value == 0xFFu));
        fade = step.count;
    }
    const auto wrapped = rules.raise_fade(0xFFu);
    CHECK(wrapped.count == 0u);
    CHECK_FALSE(wrapped.finished);

    rules.fade_terminal_count = 0x10u;
    fade = 0x0Fu;
    CHECK(rules.raise_fade(fade).finished);
    CHECK(rules.raise_fade(0x0Eu).count == 0x0Fu);
    CHECK_FALSE(rules.raise_fade(0x0Eu).finished);

    rules.effect_script_match_mask = 0x200u;
    rules.effect_script_matched = 0u;
    rules.effect_script_fallback = 2u;
    CHECK(rules.script_for_effect(0x200u) == 0u);
    CHECK(rules.script_for_effect(0x600u) == 0u);
    CHECK(rules.script_for_effect(0x1FFu) == 2u);
    CHECK(rules.effect_wait_count() == 0x10u);

    rules.effect_wait_frames = 0x10u;
    bof3::u8 ticks = rules.effect_wait_count();
    for (bof3::u32 i = 0; i < 16u; ++i) {
        const auto step = rules.step_effect_countdown(ticks);
        CHECK(step.count == static_cast<bof3::u8>(15u - i));
        CHECK(step.finished == (i == 15u));
        ticks = step.count;
    }
    CHECK(ticks == 0u);
    const auto one = rules.step_effect_countdown(1u);
    CHECK(one.count == 0u);
    CHECK(one.finished);
    const auto wrap = rules.step_effect_countdown(0u);
    CHECK(wrap.count == 0xFFu);
    CHECK_FALSE(wrap.finished);
}

TEST_CASE("StatusFade callbacks are replaceable per world without shared state") {
    StatusFade first{};
    StatusFade second{};
    second.begin = [](bof3::u32, const StatusFade&) noexcept -> StatusFade::Startup { return {true, {1, 2, 3, 4}}; };
    second.flash_start = [](const StatusFade&) noexcept -> StatusFade::FlashStart { return {9u, 7, 5}; };
    second.countdown = [](bof3::u8, const StatusFade&) noexcept -> StatusFade::Countdown { return {0u, true}; };
    CHECK(second.valid());
    CHECK_FALSE(first.start_status(0u).active);
    const auto replaced = second.start_status(0u);
    CHECK(replaced.active);
    CHECK(replaced.palette.red == 1);
    CHECK(replaced.palette.flags == 4);
    CHECK(second.start_flash().count == 9u);
    CHECK(second.step_effect_countdown(42u).finished);
    CHECK_FALSE(first.start_flash().count == 9u);
    CHECK_FALSE(first.step_effect_countdown(42u).finished);

    second.begin = nullptr;
    CHECK_FALSE(second.valid());
}

} // namespace
