#pragma once

#include <bof3/types.hpp>

#include <array>
#include <utility>

namespace bof3 {

// Battle/03 status fade, status recovery and screen flash/fade timing. Every
// decision receives its inputs explicitly; worlds tune or replace one rule
// without owning the surrounding battle effects, RNG draws or callbacks.
struct StatusFade {
    struct Palette {
        i32 red, green, blue, flags;
    };
    struct Startup {
        bool active{};
        Palette palette{};
    };
    struct FlashStart {
        u32 count;
        i32 offset, shade;
    };
    struct FlashRaise {
        u32 count{};
        i32 shade{};
        bool advance{};
    };
    struct FlashLower {
        u32 count{};
        i32 shade{};
        bool finished{};
    };
    struct FadeStep {
        u8 count{};
        bool finished{};
    };
    struct Countdown {
        u8 count{};
        bool finished{};
    };

    u32 poison_mask{0x80u};
    Palette poison_palette{-6, -10, 0, 0};

    // The retail chance table has four entries, but counters 0 and above 2
    // use the fixed fallback roll. Penalties index the status resistance.
    std::array<u8, 4> recovery_chances{{0x19u, 0x32u, 0x4bu, 0x00u}};
    std::array<u8, 8> recovery_penalties{{0xc8u, 0x96u, 0x64u, 0x4bu, 0x32u, 0x19u, 0x00u, 0x00u}};
    u32 recovery_chance_count{3};
    i32 recovery_fallback_roll{76};
    i32 recovery_limit_base{10000};
    i32 recovery_penalty_scale{50};

    u32 used_effect_type{6};
    u32 empty_effect_type{0};
    u32 spawn_initial_count{0};

    u32 flash_initial_count{2};
    i32 flash_initial_offset{0x100};
    i32 flash_initial_shade{0};
    i32 flash_shade_step{8};
    u32 flash_reload_count{2};

    u8 fade_initial_count{0};
    u8 fade_terminal_count{0xFFu};

    u32 effect_script_match_mask{0x200u};
    u32 effect_script_matched{0};
    u32 effect_script_fallback{2};
    u8 effect_wait_frames{0x10u};

    using BeginFn = Startup (*)(u32, const StatusFade&) noexcept;
    using RecoveryChanceFn = bool (*)(u32, i32, const StatusFade&) noexcept;
    using RecoverySuccessFn = bool (*)(u32, i32, const StatusFade&) noexcept;
    using FlashStartFn = FlashStart (*)(const StatusFade&) noexcept;
    using FlashRaiseFn = FlashRaise (*)(u32, i32, const StatusFade&) noexcept;
    using FlashLowerFn = FlashLower (*)(u32, i32, const StatusFade&) noexcept;
    using FadeStepFn = FadeStep (*)(u8, const StatusFade&) noexcept;
    using EffectScriptFn = u32 (*)(u32, const StatusFade&) noexcept;
    using CountdownFn = Countdown (*)(u8, const StatusFade&) noexcept;

    [[nodiscard]] static constexpr Startup begin_default(u32 status, const StatusFade& rules) noexcept {
        if ((status & rules.poison_mask) == 0u) return {false, Palette{0, 0, 0, 0}};
        return {true, rules.poison_palette};
    }

    [[nodiscard]] static constexpr bool recovery_chance_default(u32 counter, i32 roll,
                                                                const StatusFade& rules) noexcept {
        if (counter == 0u) return false;
        if (counter < rules.recovery_chance_count && counter < rules.recovery_chances.size())
            return std::cmp_greater_equal(rules.recovery_chances[counter], roll);
        return roll < rules.recovery_fallback_roll;
    }

    [[nodiscard]] static constexpr bool recovery_success_default(u32 resistance, i32 roll,
                                                                 const StatusFade& rules) noexcept {
        const auto limit = static_cast<i64>(rules.recovery_limit_base) -
                           static_cast<i64>(rules.recovery_penalty(resistance)) * rules.recovery_penalty_scale;
        return static_cast<i64>(roll) <= limit;
    }

    [[nodiscard]] static constexpr FlashStart flash_start_default(const StatusFade& rules) noexcept {
        return {rules.flash_initial_count, rules.flash_initial_offset, rules.flash_initial_shade};
    }

    [[nodiscard]] static constexpr FlashRaise flash_raise_default(u32 count, i32 shade,
                                                                  const StatusFade& rules) noexcept {
        if (count != 0u) return {count - 1u, shade + rules.flash_shade_step, false};
        return {rules.flash_reload_count, shade + rules.flash_shade_step, true};
    }

    [[nodiscard]] static constexpr FlashLower flash_lower_default(u32 count, i32 shade,
                                                                  const StatusFade& rules) noexcept {
        return {count != 0u ? count - 1u : count, shade - rules.flash_shade_step, count == 0u};
    }

    [[nodiscard]] static constexpr FadeStep fade_step_default(u8 count, const StatusFade& rules) noexcept {
        const auto next = static_cast<u8>(count + 1u);
        return {next, next == rules.fade_terminal_count};
    }

    [[nodiscard]] static constexpr u32 effect_script_default(u32 trait_mask, const StatusFade& rules) noexcept {
        return (trait_mask & rules.effect_script_match_mask) != 0u ? rules.effect_script_matched
                                                                   : rules.effect_script_fallback;
    }

    [[nodiscard]] static constexpr Countdown countdown_default(u8 count, const StatusFade&) noexcept {
        const auto next = static_cast<u8>(count - 1u);
        return {next, next == 0u};
    }

    BeginFn begin{begin_default};
    RecoveryChanceFn recovery_chance{recovery_chance_default};
    RecoverySuccessFn recovery_success{recovery_success_default};
    FlashStartFn flash_start{flash_start_default};
    FlashRaiseFn flash_raise{flash_raise_default};
    FlashLowerFn flash_lower{flash_lower_default};
    FadeStepFn fade_step{fade_step_default};
    EffectScriptFn effect_script{effect_script_default};
    CountdownFn countdown{countdown_default};

    [[nodiscard]] constexpr Startup start_status(u32 status) const noexcept { return begin(status, *this); }

    [[nodiscard]] constexpr bool chance_passes(u32 counter, i32 roll) const noexcept {
        return recovery_chance(counter, roll, *this);
    }

    [[nodiscard]] constexpr bool recovery_passes(u32 resistance, i32 roll) const noexcept {
        return recovery_success(resistance, roll, *this);
    }

    [[nodiscard]] constexpr u32 recovery_penalty(u32 resistance) const noexcept {
        return resistance < recovery_penalties.size() ? recovery_penalties[resistance] : 0u;
    }

    [[nodiscard]] constexpr u32 spawn_effect_type(bool in_use) const noexcept {
        return in_use ? used_effect_type : empty_effect_type;
    }

    [[nodiscard]] constexpr FlashStart start_flash() const noexcept { return flash_start(*this); }

    [[nodiscard]] constexpr FlashRaise raise_flash(u32 count, i32 shade) const noexcept {
        return flash_raise(count, shade, *this);
    }

    [[nodiscard]] constexpr FlashLower lower_flash(u32 count, i32 shade) const noexcept {
        return flash_lower(count, shade, *this);
    }

    [[nodiscard]] constexpr u8 start_fade() const noexcept { return fade_initial_count; }

    [[nodiscard]] constexpr FadeStep raise_fade(u8 count) const noexcept { return fade_step(count, *this); }

    [[nodiscard]] constexpr u32 script_for_effect(u32 trait_mask) const noexcept {
        return effect_script(trait_mask, *this);
    }

    [[nodiscard]] constexpr u8 effect_wait_count() const noexcept { return effect_wait_frames; }

    [[nodiscard]] constexpr Countdown step_effect_countdown(u8 count) const noexcept { return countdown(count, *this); }

    [[nodiscard]] constexpr bool valid() const noexcept {
        return begin && recovery_chance && recovery_success && flash_start && flash_raise && flash_lower && fade_step &&
               effect_script && countdown && recovery_chance_count <= recovery_chances.size();
    }
};

} // namespace bof3
