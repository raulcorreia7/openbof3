#pragma once

// Opt-in toggleable retail BOF3 bug fixes (namespace bof3::extras).
// Every flag defaults to false to strictly preserve unmodified 1:1 original behavior.
// Toggle IDs ("fixes.fix_*") and CLI keys align across tools, settings, and mods.

#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include <algorithm>
#include <array>
#include <optional>

namespace bof3::extras {

using ::core::i32;
using ::core::i64;
using ::core::Opt;
using ::core::StrView;
using ::core::u32;
using ::core::usize;

// Opt-in retail PS1 cap profile (disabled by default to keep unlocked engine ceilings).
struct VanillaCaps {
    static constexpr i32 kMaxLevel = 99;
    // ast-grep-ignore: no-retail-caps-in-game-cpp
    static constexpr i64 kMaxHp = 999;
    // ast-grep-ignore: no-retail-caps-in-game-cpp
    static constexpr i64 kMaxAp = 999;
    // ast-grep-ignore: no-retail-caps-in-game-cpp
    static constexpr i64 kMaxStat = 999;
    static constexpr i64 kMaxDamage = 9999;
    // ast-grep-ignore: no-retail-caps-in-game-cpp
    static constexpr i64 kMaxZenny = 9999999;
    static constexpr u32 kMaxActiveParty = 3u;
    static constexpr u32 kMaxBattleEnemies = 8u;
    static constexpr u32 kMaxFieldActors = 30u;
    static constexpr u32 kMaxItemStack = 99u;
    static constexpr u32 kMaxGearSlots = 6u;
    static constexpr u32 kMaxVillageFood = 99u;
    static constexpr u32 kMaxVillageFairies = 60u;

    bool enabled = false;

    constexpr bool operator==(const VanillaCaps&) const noexcept = default;

    [[nodiscard]] constexpr i32 ClampLevel(i32 level) const noexcept {
        return enabled ? std::clamp<i32>(level, 1, kMaxLevel) : std::max<i32>(1, level);
    }

    [[nodiscard]] constexpr i64 ClampHp(i64 hp) const noexcept {
        return enabled ? std::clamp<i64>(hp, 0, kMaxHp) : std::max<i64>(0, hp);
    }

    [[nodiscard]] constexpr i64 ClampAp(i64 ap) const noexcept {
        return enabled ? std::clamp<i64>(ap, 0, kMaxAp) : std::max<i64>(0, ap);
    }

    [[nodiscard]] constexpr i64 ClampStat(i64 stat) const noexcept {
        return enabled ? std::clamp<i64>(stat, 0, kMaxStat) : std::max<i64>(0, stat);
    }

    [[nodiscard]] constexpr i64 ClampDamage(i64 dmg) const noexcept {
        return enabled ? std::clamp<i64>(dmg, -kMaxDamage, kMaxDamage) : dmg;
    }

    [[nodiscard]] constexpr i64 ClampZenny(i64 zenny) const noexcept {
        return enabled ? std::clamp<i64>(zenny, 0, kMaxZenny) : std::max<i64>(0, zenny);
    }

    [[nodiscard]] constexpr u32 ClampItemStack(u32 count) const noexcept {
        return enabled ? std::min<u32>(count, kMaxItemStack) : count;
    }
};

struct GameplayFixes {
    // Corrects the two inverted turns in the US Desert of Death written directions.
    bool fix_desert_notes = false;
    // Preserves equipped gear when cancelling a queued battle item after swapping equipment mid-turn.
    bool fix_item_rollback = false;
    // Ensures monotonic target INT magic-defense mitigation without zero-clamp or absorption sign anomalies.
    bool fix_magic_defense_overflow = false;
    // Retains the +8 escape bonus on 3rd+ non-guaranteed attempts instead of dropping it past attempt 2.
    bool fix_escape_attempt_overflow = false;
    // Guarantees critical strikes deal at least +1 damage over the non-crit hit on non-immune targets.
    bool fix_crit_defense_bypass = false;
    // Uses exact non-truncating multiplication (2 * opp_sum <= agi * opp_count) for EX-turn qualification.
    bool fix_agility_ex_turn_tie = false;
    // Adds enemy Focus stacks (+50%/stack) instead of replacing enemy power with (power * stacks) / 2.
    bool fix_enemy_focus_stack = false;
    // Selects the enemy chip-damage divisor band before clamping negative (power - party_def) to 0.
    bool fix_enemy_chip_band = false;
    // Grants qualifying enemies EX-turns instead of dropping the enemy EX-turn flag in Battle_FlagPreemptiveTurns.
    bool fix_enemy_ex_turns = false;
    // Runs dragon AP upkeep before turn HP/AP regen so AP regeneration cannot mask a dragon revert.
    bool fix_dragon_upkeep_order = false;

    constexpr bool operator==(const GameplayFixes&) const noexcept = default;

    [[nodiscard]] static constexpr GameplayFixes Classic() noexcept { return GameplayFixes{}; }

    [[nodiscard]] static constexpr GameplayFixes AllEnabled() noexcept {
        return GameplayFixes{
            .fix_desert_notes = true,
            .fix_item_rollback = true,
            .fix_magic_defense_overflow = true,
            .fix_escape_attempt_overflow = true,
            .fix_crit_defense_bypass = true,
            .fix_agility_ex_turn_tie = true,
            .fix_enemy_focus_stack = true,
            .fix_enemy_chip_band = true,
            .fix_enemy_ex_turns = true,
            .fix_dragon_upkeep_order = true,
        };
    }

    [[nodiscard]] constexpr GameplayFixes Effective(bool vanilla_locked) const noexcept {
        return vanilla_locked ? Classic() : *this;
    }

    [[nodiscard]] constexpr bool AnyEnabled() const noexcept {
        return fix_desert_notes || fix_item_rollback || fix_magic_defense_overflow || fix_escape_attempt_overflow ||
               fix_crit_defense_bypass || fix_agility_ex_turn_tie || fix_enemy_focus_stack || fix_enemy_chip_band ||
               fix_enemy_ex_turns || fix_dragon_upkeep_order;
    }

    [[nodiscard]] constexpr bool SetById(StrView id_or_key, bool enabled) noexcept;
    [[nodiscard]] constexpr Opt<bool> GetById(StrView id_or_key) const noexcept;
};

struct GameplayFixMeta {
    StrView id{};
    StrView cli_key{};
    StrView label{};
    StrView summary{};
    bool GameplayFixes::* field = nullptr;
};

inline constexpr usize kGameplayFixCount = 10u;

inline constexpr std::array<GameplayFixMeta, kGameplayFixCount> kGameplayFixCatalog{{
    {
        .id = "fixes.fix_desert_notes",
        .cli_key = "desert",
        .label = "Fix Desert of Death notes",
        .summary = "Corrects the two inverted turns in the US Desert of Death route instructions.",
        .field = &GameplayFixes::fix_desert_notes,
    },
    {
        .id = "fixes.fix_item_rollback",
        .cli_key = "rollback",
        .label = "Fix battle item cancel rollback",
        .summary = "Preserves mid-turn equipment swaps when cancelling a queued battle item command.",
        .field = &GameplayFixes::fix_item_rollback,
    },
    {
        .id = "fixes.fix_magic_defense_overflow",
        .cli_key = "magic-defense",
        .label = "Fix magic defense clamp",
        .summary = "Keeps target INT magic mitigation monotonic and preserves elemental absorption sign.",
        .field = &GameplayFixes::fix_magic_defense_overflow,
    },
    {
        .id = "fixes.fix_escape_attempt_overflow",
        .cli_key = "escape-bonus",
        .label = "Fix escape attempt bonus",
        .summary = "Retains the +8 escape chance bonus on 3rd+ non-guaranteed escape attempts.",
        .field = &GameplayFixes::fix_escape_attempt_overflow,
    },
    {
        .id = "fixes.fix_crit_defense_bypass",
        .cli_key = "crit-floor",
        .label = "Fix critical strike minimum bonus",
        .summary = "Guarantees non-immune critical hits always exceed the equivalent non-crit damage by at least 1.",
        .field = &GameplayFixes::fix_crit_defense_bypass,
    },
    {
        .id = "fixes.fix_agility_ex_turn_tie",
        .cli_key = "ex-turn",
        .label = "Fix EX-turn agility truncation",
        .summary = "Uses exact non-truncating opponent agility sum comparison for EX-turn eligibility.",
        .field = &GameplayFixes::fix_agility_ex_turn_tie,
    },
    {
        .id = "fixes.fix_enemy_focus_stack",
        .cli_key = "enemy-focus",
        .label = "Fix enemy Focus stacking",
        .summary = "Adds +50% power per enemy Focus stack instead of overwriting power with 50% per stack.",
        .field = &GameplayFixes::fix_enemy_focus_stack,
    },
    {
        .id = "fixes.fix_enemy_chip_band",
        .cli_key = "enemy-chip-band",
        .label = "Fix enemy chip damage band",
        .summary = "Selects the enemy chip-damage divisor band before clamping negative damage to zero.",
        .field = &GameplayFixes::fix_enemy_chip_band,
    },
    {
        .id = "fixes.fix_enemy_ex_turns",
        .cli_key = "enemy-ex-turns",
        .label = "Fix enemy EX-turn scheduling",
        .summary = "Grants EX-turns to qualifying high-agility enemies instead of silently dropping them.",
        .field = &GameplayFixes::fix_enemy_ex_turns,
    },
    {
        .id = "fixes.fix_dragon_upkeep_order",
        .cli_key = "dragon-upkeep-order",
        .label = "Fix dragon AP upkeep order",
        .summary = "Runs dragon AP upkeep before turn regeneration so AP regen cannot mask a dragon revert.",
        .field = &GameplayFixes::fix_dragon_upkeep_order,
    },
}};

constexpr bool GameplayFixes::SetById(StrView id_or_key, bool enabled) noexcept {
    for (const GameplayFixMeta& meta : kGameplayFixCatalog) {
        if (meta.id == id_or_key || meta.cli_key == id_or_key) {
            this->*(meta.field) = enabled;
            return true;
        }
    }
    return false;
}

constexpr Opt<bool> GameplayFixes::GetById(StrView id_or_key) const noexcept {
    for (const GameplayFixMeta& meta : kGameplayFixCatalog) {
        if (meta.id == id_or_key || meta.cli_key == id_or_key) {
            return this->*(meta.field);
        }
    }
    return std::nullopt;
}

} // namespace bof3::extras
