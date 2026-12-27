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
using ::core::usize;

inline constexpr u32 kQuickSaveSlot = 14u;
inline constexpr u32 kAutoSaveSlot = 15u;
inline constexpr i32 kMinEncounterRatePct = 0;
inline constexpr i32 kMaxEncounterRatePct = 400;
inline constexpr i32 kMinRewardMultPct = 25;
inline constexpr i32 kMaxRewardMultPct = 1000;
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
    GameplayFixes fixes{};

    [[nodiscard]] constexpr GameplayFixes EffectiveFixes() const noexcept { return fixes.Effective(vanilla_caps); }

    constexpr void Clamp() noexcept {
        encounter_rate_pct = std::clamp(encounter_rate_pct, kMinEncounterRatePct, kMaxEncounterRatePct);
        exp_mult_pct = std::clamp(exp_mult_pct, kMinRewardMultPct, kMaxRewardMultPct);
        currency_mult_pct = std::clamp(currency_mult_pct, kMinRewardMultPct, kMaxRewardMultPct);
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
