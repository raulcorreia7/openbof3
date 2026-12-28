#pragma once

// Opt-in reward multipliers, difficulty/scaling knobs, and gameplay cheat toggles.
// Defaults strictly preserve unmodified retail BOF3 behavior (bof3-enhanced Wave 2 parity).

#include <engine/core/scalars.hpp>
#include <engine/sim/scaling/constants.hpp>

#include <algorithm>

namespace bof3::extras {

using ::core::i32;
using ::core::i64;
using ::core::u32;

inline constexpr u32 kMaxLevelLockSlots = 32u;

struct RewardOptions {
    // Economy, progression, and rate multipliers.
    i32 leveling_speed = sim::scaling::kLevelingSpeedNeutralPercent;
    i32 zenny_multiplier = 1;
    i32 drop_rate_multiplier = 1;
    i32 item_multiplier = 1;
    i32 fish_multiplier = 1;
    i32 encounter_rate_percent = sim::scaling::kPercent;
    i32 bench_exp_percent = 0;
    i32 ap_cost_percent = sim::scaling::kApCostPercentDefault;
    i32 dragon_ap_percent = sim::scaling::kPercent;
    i32 shop_buy_percent = sim::scaling::kPercent;
    i32 shop_sell_percent = sim::scaling::kPercent;
    i32 fairy_speed = sim::scaling::kFairySpeedMin;
    i32 learn_rate_mode = 0;
    i32 steal_rate_mode = 0;
    i32 escape_rate_mode = 0;
    i32 learn_rate_percent = sim::scaling::kRatePercentDefault;
    i32 steal_rate_percent = sim::scaling::kRatePercentDefault;
    i32 escape_rate_percent = sim::scaling::kRatePercentDefault;

    // Scaling, combat curve, and difficulty knobs.
    i32 rng_mode = 0;
    i32 scaling_curve = 0;
    i32 enemy_pack_scaling = sim::scaling::kEnemyPackDefault;
    i32 boss_scaling_mode = sim::scaling::kBossScalingNative;
    bool overdrive_scaling = false;
    i32 max_level = sim::scaling::kMaxLevelClassic;
    i32 master_penalty_mode = 0;
    i32 master_level_mode = 0;
    i32 post_battle_recovery = 0;
    i32 battle_regen_percent = 0;
    i32 magic_int_scaling = 0;
    i32 healing_int_scaling = 0;
    i32 skill_pwr_scaling = 0;
    i32 crit_agi_scaling = 0;
    i32 turn_speed_scaling = 0;
    i32 spell_crit_percent = 0;
    i32 difficulty_scaling_mode = sim::scaling::kDifficultyModeOff;
    i32 monster_level_scaling = sim::scaling::kAreaScalingDefault;
    i32 monster_level_offset = sim::scaling::kAreaScalingOffsetDefault;
    i32 monster_level_target = sim::scaling::kAreaScalingTargetMin;
    i32 world_tier = sim::scaling::kWorldTierNeutral;
    i32 dragon_trial_director = sim::scaling::kDirectorOff;
    i32 field_step_regen = sim::scaling::kFieldStepRegenOff;
    i32 field_step_regen_percent = 0;
    i32 fishing_tension_mode = 0;
    i32 desert_water_mode = 0;
    u32 level_lock = 0u;

    // Boolean cheat & convenience toggles.
    bool second_wind = false;
    bool shared_training = false;
    bool keep_fishing_lure = false;
    bool no_random_encounters = false;
    bool always_run = false;
    bool master_learn_all = false;
    bool free_skill_notes = false;
    bool always_sort = false;
    bool uncapped_damage = false;
    bool desert_compass = false;
    bool debug_noclip = false;
    bool party_change_anywhere = false;

    constexpr bool operator==(const RewardOptions&) const noexcept = default;

    [[nodiscard]] static constexpr RewardOptions Classic() noexcept { return RewardOptions{}; }

    [[nodiscard]] constexpr bool IsNeutral() const noexcept { return *this == Classic(); }

    [[nodiscard]] constexpr i32 EffectiveEncounterRatePercent() const noexcept {
        return no_random_encounters ? 0 : encounter_rate_percent;
    }

    [[nodiscard]] constexpr bool IsLevelLocked(u32 char_index) const noexcept {
        if (char_index >= kMaxLevelLockSlots) return false;
        return (level_lock & (u32{1u} << char_index)) != 0u;
    }

    constexpr void SetLevelLocked(u32 char_index, bool locked) noexcept {
        if (char_index >= kMaxLevelLockSlots) return;
        const u32 bit = u32{1u} << char_index;
        if (locked) {
            level_lock |= bit;
        } else {
            level_lock &= ~bit;
        }
    }

    constexpr void Clamp() noexcept {
        leveling_speed = std::clamp<i32>(leveling_speed, sim::scaling::kLevelingSpeedMinPercent,
                                         sim::scaling::kLevelingSpeedMaxPercent);
        zenny_multiplier =
            std::clamp<i32>(zenny_multiplier, sim::scaling::kMinCheatMultiplier, sim::scaling::kMaxCheatMultiplier);
        drop_rate_multiplier =
            std::clamp<i32>(drop_rate_multiplier, sim::scaling::kMinCheatMultiplier, sim::scaling::kMaxCheatMultiplier);
        item_multiplier =
            std::clamp<i32>(item_multiplier, sim::scaling::kMinCheatMultiplier, sim::scaling::kMaxCheatMultiplier);
        fish_multiplier =
            std::clamp<i32>(fish_multiplier, sim::scaling::kMinCheatMultiplier, sim::scaling::kMaxFishMultiplier);
        encounter_rate_percent = std::clamp<i32>(encounter_rate_percent, sim::scaling::kEncounterRateMinPercent,
                                                 sim::scaling::kEncounterRateMaxPercent);
        bench_exp_percent =
            std::clamp<i32>(bench_exp_percent, sim::scaling::kBenchExpMinPercent, sim::scaling::kBenchExpMaxPercent);
        ap_cost_percent =
            std::clamp<i32>(ap_cost_percent, sim::scaling::kApCostPercentMin, sim::scaling::kApCostPercentMax);
        dragon_ap_percent =
            std::clamp<i32>(dragon_ap_percent, sim::scaling::kApCostPercentMin, sim::scaling::kApCostPercentMax);
        shop_buy_percent =
            std::clamp<i32>(shop_buy_percent, sim::scaling::kShopPricePercentMin, sim::scaling::kShopPricePercentMax);
        shop_sell_percent =
            std::clamp<i32>(shop_sell_percent, sim::scaling::kShopPricePercentMin, sim::scaling::kShopPricePercentMax);
        fairy_speed = std::clamp<i32>(fairy_speed, sim::scaling::kFairySpeedMin, sim::scaling::kFairySpeedMax);
        learn_rate_percent =
            std::clamp<i32>(learn_rate_percent, sim::scaling::kRatePercentMin, sim::scaling::kLearnRatePercentMax);
        steal_rate_percent =
            std::clamp<i32>(steal_rate_percent, sim::scaling::kRatePercentMin, sim::scaling::kStealRatePercentMax);
        escape_rate_percent =
            std::clamp<i32>(escape_rate_percent, sim::scaling::kRatePercentMin, sim::scaling::kEscapeRatePercentMax);
        rng_mode = std::clamp<i32>(rng_mode, 0, sim::scaling::kMaxRngMode);
        scaling_curve = std::clamp<i32>(scaling_curve, 0, sim::scaling::kMaxScaleCurve);
        enemy_pack_scaling = std::clamp<i32>(enemy_pack_scaling, 0, sim::scaling::kMaxEnemyPackScaling);
        boss_scaling_mode = std::clamp<i32>(boss_scaling_mode, 0, sim::scaling::kMaxBossScalingMode);
        max_level = std::clamp<i32>(max_level, sim::scaling::kMaxLevelClassic, sim::scaling::kMaxLevelUnlocked);
        magic_int_scaling = std::clamp<i32>(magic_int_scaling, sim::scaling::kCombatScalingMinPercent,
                                            sim::scaling::kCombatScalingMaxPercent);
        healing_int_scaling = std::clamp<i32>(healing_int_scaling, sim::scaling::kCombatScalingMinPercent,
                                              sim::scaling::kCombatScalingMaxPercent);
        skill_pwr_scaling = std::clamp<i32>(skill_pwr_scaling, sim::scaling::kCombatScalingMinPercent,
                                            sim::scaling::kCombatScalingMaxPercent);
        crit_agi_scaling = std::clamp<i32>(crit_agi_scaling, sim::scaling::kCombatScalingMinPercent,
                                           sim::scaling::kCombatScalingMaxPercent);
        turn_speed_scaling = std::clamp<i32>(turn_speed_scaling, sim::scaling::kCombatScalingMinPercent,
                                             sim::scaling::kCombatScalingMaxPercent);
        spell_crit_percent =
            std::clamp<i32>(spell_crit_percent, sim::scaling::kSpellCritPercentMin, sim::scaling::kSpellCritPercentMax);
        difficulty_scaling_mode = std::clamp<i32>(difficulty_scaling_mode, 0, sim::scaling::kMaxDifficultyMode);
        monster_level_scaling =
            std::clamp<i32>(monster_level_scaling, sim::scaling::kAreaScalingOff, sim::scaling::kAreaScalingCustom);
        monster_level_offset = std::clamp<i32>(monster_level_offset, sim::scaling::kAreaScalingOffsetMin,
                                               sim::scaling::kAreaScalingOffsetMax);
        monster_level_target = std::clamp<i32>(monster_level_target, sim::scaling::kAreaScalingTargetMin,
                                               sim::scaling::kAreaScalingTargetMax);
        world_tier = std::clamp<i32>(world_tier, sim::scaling::kWorldTierMin, sim::scaling::kWorldTierMax);
        dragon_trial_director = std::clamp<i32>(dragon_trial_director, 0, sim::scaling::kMaxDirectorMode);
        field_step_regen =
            std::clamp<i32>(field_step_regen, sim::scaling::kFieldStepRegenOff, sim::scaling::kFieldStepRegenCustom);
        field_step_regen_percent = std::clamp<i32>(field_step_regen_percent, sim::scaling::kFieldStepRegenPercentMin,
                                                   sim::scaling::kFieldStepRegenPercentMax);
    }
};

[[nodiscard]] constexpr i64 ScaleByPercent(i64 base, i32 percent) noexcept {
    if (base <= 0 || percent <= 0) return 0;
    return (base * static_cast<i64>(percent)) / static_cast<i64>(sim::scaling::kPercent);
}

} // namespace bof3::extras
