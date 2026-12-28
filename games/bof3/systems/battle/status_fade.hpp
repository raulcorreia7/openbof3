#pragma once

#include <bof3/assets/schema/types.hpp>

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

    static constexpr u32 kDefaultPoisonMask = 0x80u;
    static constexpr u16 kAutoRecoverableStatusMask = static_cast<u16>((1u << 5u) | (1u << 6u)); // Confused | Sleeping
    static constexpr Palette kDefaultPoisonPalette{-6, -10, 0, 0};
    static constexpr usize kRecoveryChanceSlots = 4u;
    static constexpr usize kRecoveryPenaltySlots = 8u;
    static constexpr std::array<u8, kRecoveryChanceSlots> kDefaultRecoveryChances{{0x19u, 0x32u, 0x4bu, 0x00u}};
    static constexpr std::array<u8, kRecoveryPenaltySlots> kDefaultRecoveryPenalties{
        {0xc8u, 0x96u, 0x64u, 0x4bu, 0x32u, 0x19u, 0x00u, 0x00u}};
    static constexpr u32 kDefaultRecoveryChanceCount = 3u;
    static constexpr i32 kDefaultRecoveryFallbackRoll = 76;
    static constexpr i32 kDefaultRecoveryLimitBase = 10000;
    static constexpr i32 kDefaultRecoveryPenaltyScale = 50;
    static constexpr u32 kDefaultUsedEffectType = 6u;
    static constexpr i32 kDefaultFlashOffset = 0x100;
    static constexpr i32 kDefaultFlashShadeStep = 8;
    static constexpr u8 kDefaultFadeTerminalCount = 0xFFu;
    static constexpr u32 kDefaultEffectScriptMatchMask = 0x200u;
    static constexpr u8 kDefaultEffectWaitFrames = 0x10u;

    u32 poison_mask{kDefaultPoisonMask};
    Palette poison_palette{kDefaultPoisonPalette};

    // The retail chance table has four entries, but counters 0 and above 2
    // use the fixed fallback roll. Penalties index the status resistance.
    std::array<u8, kRecoveryChanceSlots> recovery_chances{kDefaultRecoveryChances};
    std::array<u8, kRecoveryPenaltySlots> recovery_penalties{kDefaultRecoveryPenalties};
    u32 recovery_chance_count{kDefaultRecoveryChanceCount};
    i32 recovery_fallback_roll{kDefaultRecoveryFallbackRoll};
    i32 recovery_limit_base{kDefaultRecoveryLimitBase};
    i32 recovery_penalty_scale{kDefaultRecoveryPenaltyScale};

    u32 used_effect_type{kDefaultUsedEffectType};
    u32 empty_effect_type{0};
    u32 spawn_initial_count{0};

    u32 flash_initial_count{2};
    i32 flash_initial_offset{kDefaultFlashOffset};
    i32 flash_initial_shade{0};
    i32 flash_shade_step{kDefaultFlashShadeStep};
    u32 flash_reload_count{2};

    u8 fade_initial_count{0};
    u8 fade_terminal_count{kDefaultFadeTerminalCount};

    u32 effect_script_match_mask{kDefaultEffectScriptMatchMask};
    u32 effect_script_matched{0};
    u32 effect_script_fallback{2};
    u8 effect_wait_frames{kDefaultEffectWaitFrames};

    using BeginFn = Startup (*)(u32, const StatusFade&) noexcept;
    using RecoveryChanceFn = bool (*)(u32, i32, const StatusFade&) noexcept;
    using RecoverySuccessFn = bool (*)(u32, i32, const StatusFade&) noexcept;
    using FlashStartFn = FlashStart (*)(const StatusFade&) noexcept;
    using FlashRaiseFn = FlashRaise (*)(u32, i32, const StatusFade&) noexcept;
    using FlashLowerFn = FlashLower (*)(u32, i32, const StatusFade&) noexcept;
    using FadeStepFn = FadeStep (*)(u8, const StatusFade&) noexcept;
    using EffectScriptFn = u32 (*)(u32, const StatusFade&) noexcept;
    using CountdownFn = Countdown (*)(u8, const StatusFade&) noexcept;

    [[nodiscard]] static constexpr Startup BeginDefault(u32 status, const StatusFade& rules) noexcept {
        if ((status & rules.poison_mask) == 0u) return {false, Palette{0, 0, 0, 0}};
        return {true, rules.poison_palette};
    }

    [[nodiscard]] static constexpr bool RecoveryChanceDefault(u32 counter, i32 roll, const StatusFade& rules) noexcept {
        if (counter == 0u) return false;
        if (counter < rules.recovery_chance_count && counter < rules.recovery_chances.size())
            return std::cmp_greater_equal(rules.recovery_chances[counter], roll);
        return roll < rules.recovery_fallback_roll;
    }

    [[nodiscard]] static constexpr bool RecoverySuccessDefault(u32 resistance, i32 roll,
                                                               const StatusFade& rules) noexcept {
        const auto limit = static_cast<i64>(rules.recovery_limit_base) -
                           static_cast<i64>(rules.RecoveryPenalty(resistance)) * rules.recovery_penalty_scale;
        return static_cast<i64>(roll) <= limit;
    }

    [[nodiscard]] static constexpr FlashStart FlashStartDefault(const StatusFade& rules) noexcept {
        return {rules.flash_initial_count, rules.flash_initial_offset, rules.flash_initial_shade};
    }

    [[nodiscard]] static constexpr FlashRaise FlashRaiseDefault(u32 count, i32 shade,
                                                                const StatusFade& rules) noexcept {
        if (count != 0u) return {count - 1u, shade + rules.flash_shade_step, false};
        return {rules.flash_reload_count, shade + rules.flash_shade_step, true};
    }

    [[nodiscard]] static constexpr FlashLower FlashLowerDefault(u32 count, i32 shade,
                                                                const StatusFade& rules) noexcept {
        return {count != 0u ? count - 1u : count, shade - rules.flash_shade_step, count == 0u};
    }

    [[nodiscard]] static constexpr FadeStep FadeStepDefault(u8 count, const StatusFade& rules) noexcept {
        const auto next = static_cast<u8>(count + 1u);
        return {next, next == rules.fade_terminal_count};
    }

    [[nodiscard]] static constexpr u32 EffectScriptDefault(u32 trait_mask, const StatusFade& rules) noexcept {
        return (trait_mask & rules.effect_script_match_mask) != 0u ? rules.effect_script_matched
                                                                   : rules.effect_script_fallback;
    }

    [[nodiscard]] static constexpr Countdown CountdownDefault(u8 count, const StatusFade&) noexcept {
        const auto next = static_cast<u8>(count - 1u);
        return {next, next == 0u};
    }

    BeginFn begin{BeginDefault};
    RecoveryChanceFn recovery_chance{RecoveryChanceDefault};
    RecoverySuccessFn recovery_success{RecoverySuccessDefault};
    FlashStartFn flash_start{FlashStartDefault};
    FlashRaiseFn flash_raise{FlashRaiseDefault};
    FlashLowerFn flash_lower{FlashLowerDefault};
    FadeStepFn fade_step{FadeStepDefault};
    EffectScriptFn effect_script{EffectScriptDefault};
    CountdownFn countdown{CountdownDefault};

    [[nodiscard]] constexpr Startup StartStatus(u32 status) const noexcept { return begin(status, *this); }

    [[nodiscard]] constexpr bool ChancePasses(u32 counter, i32 roll) const noexcept {
        return recovery_chance(counter, roll, *this);
    }

    [[nodiscard]] constexpr bool RecoveryPasses(u32 resistance, i32 roll) const noexcept {
        return recovery_success(resistance, roll, *this);
    }

    // Retail Battle_RecoverParty/Enemy* auto-recovers ONLY Sleep and Confusion.
    [[nodiscard]] static constexpr bool IsAutoRecoverableStatus(u16 status_bit) noexcept {
        return (status_bit & kAutoRecoverableStatusMask) != 0u &&
               (status_bit & static_cast<u16>(~kAutoRecoverableStatusMask)) == 0u;
    }

    // Retail Battle_RollStatusRecovery: counter==0 never recovers; otherwise passes if EITHER
    // the turn-counter percentage roll OR the status-resistance 10000-scale roll succeeds (||, not &&).
    [[nodiscard]] constexpr bool RollRecovery(u32 counter, u32 resistance, i32 chance_roll,
                                              i32 resist_roll) const noexcept {
        if (counter == 0u) return false;
        return ChancePasses(counter, chance_roll) || RecoveryPasses(resistance, resist_roll);
    }

    [[nodiscard]] constexpr u32 RecoveryPenalty(u32 resistance) const noexcept {
        return resistance < recovery_penalties.size() ? recovery_penalties[resistance] : 0u;
    }

    [[nodiscard]] constexpr u32 SpawnEffectType(bool in_use) const noexcept {
        return in_use ? used_effect_type : empty_effect_type;
    }

    [[nodiscard]] constexpr FlashStart StartFlash() const noexcept { return flash_start(*this); }

    [[nodiscard]] constexpr FlashRaise RaiseFlash(u32 count, i32 shade) const noexcept {
        return flash_raise(count, shade, *this);
    }

    [[nodiscard]] constexpr FlashLower LowerFlash(u32 count, i32 shade) const noexcept {
        return flash_lower(count, shade, *this);
    }

    [[nodiscard]] constexpr u8 StartFade() const noexcept { return fade_initial_count; }

    [[nodiscard]] constexpr FadeStep RaiseFade(u8 count) const noexcept { return fade_step(count, *this); }

    [[nodiscard]] constexpr u32 ScriptForEffect(u32 trait_mask) const noexcept {
        return effect_script(trait_mask, *this);
    }

    [[nodiscard]] constexpr u8 EffectWaitCount() const noexcept { return effect_wait_frames; }

    [[nodiscard]] constexpr Countdown StepEffectCountdown(u8 count) const noexcept { return countdown(count, *this); }

    [[nodiscard]] constexpr bool Valid() const noexcept {
        return begin && recovery_chance && recovery_success && flash_start && flash_raise && flash_lower && fade_step &&
               effect_script && countdown && recovery_chance_count <= recovery_chances.size();
    }
};

} // namespace bof3
