#pragma once

// Opt-in player-facing gameplay and QoL settings plus fixed-capacity zero-alloc HUD toast state.
// Defaults strictly preserve unmodified classic behavior.

#include <bof3/extras/gameplay_fixes.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include <algorithm>
#include <array>
#include <cstring>

namespace bof3::extras {

using ::core::i32;
using ::core::StrView;
using ::core::u32;
using ::core::u8;
using ::core::usize;

inline constexpr u32 kQuickSaveSlot = 14u;
inline constexpr u32 kAutoSaveSlot = 15u;
inline constexpr i32 kMinEncounterRatePct = 0;
inline constexpr i32 kMaxEncounterRatePct = 400;
inline constexpr i32 kMinRewardMultPct = 25;
inline constexpr i32 kMaxRewardMultPct = 1000;
inline constexpr i32 kMinBenchExpPct = 0;
inline constexpr i32 kMaxBenchExpPct = 100;
inline constexpr i32 kMinApCostPct = 25;
inline constexpr i32 kMaxApCostPct = 200;
inline constexpr i32 kMinDragonApPct = 25;
inline constexpr i32 kMaxDragonApPct = 200;
inline constexpr i32 kMinFishMultiplier = 1;
inline constexpr i32 kMaxFishMultiplier = 10;
inline constexpr u8 kMaxFishingTensionMode = 2u;
inline constexpr u8 kMaxMasterLevelMode = 2u;
inline constexpr u8 kMaxMasterPenaltyMode = 2u;
inline constexpr u8 kMaxDesertWaterMode = 2u;
inline constexpr u8 kMaxFairySpeed = 3u;
inline constexpr u8 kMaxEnemyTicketPreset = 4u;
inline constexpr i32 kMinWorldTier = 0;
inline constexpr i32 kMaxWorldTier = 20;
inline constexpr u8 kMaxScaleCurveId = 4u;
inline constexpr u32 kDefaultToastTicks = 120u;

struct EnhancedSettings {
    u32 party_limit = 3u;         // 3 = classic active party + reserve; 0 = unlimited active party.
    i32 encounter_rate_pct = 100; // 0 = disabled, 25..400%.
    i32 exp_mult_pct = 100;       // 25..1000%.
    i32 currency_mult_pct = 100;  // 25..1000%.
    bool auto_battle = false;
    bool auto_save_enabled = false;
    bool show_dragon_tier_badge = true;
    bool show_boss_hp_bar = false;
    bool vanilla_caps = false;
    bool diorama_details = false;
    bool reduced_motion = false;
    bool flash_reduction = false;
    i32 bench_exp_pct = 0;   // 0..100%.
    i32 ap_cost_pct = 100;   // 25..200%.
    i32 dragon_ap_pct = 100; // 25..200%.
    i32 fish_multiplier = 1; // 1..10x.
    bool keep_fishing_lure = false;
    u8 fishing_tension_mode = 0u; // 0 = classic, 1 = relaxed, 2 = forgiving.
    bool free_skill_notes = false;
    bool master_learn_all = false;
    u8 master_level_mode = 0u;   // 0 = classic, 1 = scaled, 2 = fast.
    u8 master_penalty_mode = 0u; // 0 = classic, 1 = halved, 2 = none.
    u8 desert_water_mode = 0u;   // 0 = classic, 1 = generous, 2 = unlimited.
    bool desert_compass = false;
    u8 fairy_speed = 0u; // 0 = classic, 1..3 = accelerated.
    bool fast_story = false;
    bool second_wind = false;
    bool shared_training = false;
    u8 enemy_ticket_preset = 0u; // 0 = Off, 1 = Auto, 2 = Tactical, 3 = Aggressive, 4 = Custom.
    i32 world_tier = 0;          // 0..20 Dragon Trial tier.
    u8 scale_curve = 0u;         // 0 = Off, 1 = Balanced, 2 = Dynamic, 3 = Challenge, 4 = Overdrive.
    bool adaptive_director = false;
    GameplayFixes fixes{};

    [[nodiscard]] constexpr GameplayFixes EffectiveFixes() const noexcept { return fixes.Effective(vanilla_caps); }

    constexpr void Clamp() noexcept {
        encounter_rate_pct = std::clamp(encounter_rate_pct, kMinEncounterRatePct, kMaxEncounterRatePct);
        exp_mult_pct = std::clamp(exp_mult_pct, kMinRewardMultPct, kMaxRewardMultPct);
        currency_mult_pct = std::clamp(currency_mult_pct, kMinRewardMultPct, kMaxRewardMultPct);
        bench_exp_pct = std::clamp(bench_exp_pct, kMinBenchExpPct, kMaxBenchExpPct);
        ap_cost_pct = std::clamp(ap_cost_pct, kMinApCostPct, kMaxApCostPct);
        dragon_ap_pct = std::clamp(dragon_ap_pct, kMinDragonApPct, kMaxDragonApPct);
        fish_multiplier = std::clamp(fish_multiplier, kMinFishMultiplier, kMaxFishMultiplier);
        fishing_tension_mode = std::min(fishing_tension_mode, kMaxFishingTensionMode);
        master_level_mode = std::min(master_level_mode, kMaxMasterLevelMode);
        master_penalty_mode = std::min(master_penalty_mode, kMaxMasterPenaltyMode);
        desert_water_mode = std::min(desert_water_mode, kMaxDesertWaterMode);
        fairy_speed = std::min(fairy_speed, kMaxFairySpeed);
        enemy_ticket_preset = std::min(enemy_ticket_preset, kMaxEnemyTicketPreset);
        world_tier = std::clamp(world_tier, kMinWorldTier, kMaxWorldTier);
        scale_curve = std::min(scale_curve, kMaxScaleCurveId);
    }
};

struct HudToastState {
    static constexpr usize kCapacity = 96u;
    std::array<char, kCapacity> text{};
    u32 length = 0u;
    u32 remaining_ticks = 0u;

    void Show(StrView message, u32 duration_ticks = kDefaultToastTicks) noexcept {
        const usize n = std::min<usize>(message.size(), kCapacity - 1u);
        if (n > 0u) std::memcpy(text.data(), message.data(), n);
        text[n] = '\0';
        length = static_cast<u32>(n);
        remaining_ticks = n > 0u ? duration_ticks : 0u;
    }

    constexpr void Tick() noexcept {
        if (remaining_ticks > 0u) --remaining_ticks;
    }

    [[nodiscard]] constexpr bool Active() const noexcept { return remaining_ticks > 0u && length > 0u; }

    [[nodiscard]] StrView View() const noexcept { return StrView{text.data(), length}; }
};

} // namespace bof3::extras
