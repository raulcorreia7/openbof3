#pragma once

#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/battle/battle_damage.hpp>
#include <bof3/systems/battle/battle_flow.hpp>
#include <bof3/systems/battle/battle_rewards.hpp>
#include <bof3/systems/battle/battle_selection.hpp>
#include <bof3/systems/battle/battle_turn_vitals.hpp>
#include <bof3/systems/battle/bmagic_rules.hpp>
#include <bof3/systems/battle/damage_numbers_policy.hpp>
#include <bof3/systems/battle/round_end.hpp>
#include <bof3/systems/battle/status_fade.hpp>
#include <bof3/systems/battle/turn_order.hpp>
#include <bof3/systems/battle/turn_queue.hpp>
#include <bof3/systems/party/progression_rules.hpp>
#include <bof3/systems/party/vitals.hpp>

#include <algorithm>
#include <array>
#include <numeric>
#include <optional>
#include <span>

namespace bof3 {

namespace detail::combat {
inline constexpr i64 kEscapeDiffBias = 32;
inline constexpr i64 kEscapeBucketWidth = 16;
inline constexpr u32 kEscapeMinChance = 28u;
inline constexpr u32 kEscapeMaxBaseChance = 56u;
inline constexpr u32 kEscapeBonusStep = 8u;
inline constexpr u32 kEscapeBonusBoth = 16u;
inline constexpr u32 kEscapeChanceLimit = 64u;
inline constexpr i64 kPoisonDivisor = 10;
inline constexpr i64 kPoisonRoundThreshold = 5;
inline constexpr i32 kCameraPitchShift = 4;
inline constexpr u32 kEntrySpeed = 64u;
inline constexpr i32 kBreathImpactTick = 24;
inline constexpr i32 kBreathHoldTick = 120;
inline constexpr i32 kBreathFadeTick = 136;
} // namespace detail::combat

[[nodiscard]] constexpr bool IsAgilityHighForExTurn(i32 agility, i32 opponent_avg_agility,
                                                    i32 opponent_max_agility) noexcept {
    return 2LL * opponent_avg_agility <= agility && agility >= opponent_max_agility;
}

[[nodiscard]] constexpr u32 BattleEscapeBase(i32 agility_diff, std::span<const u8> thresholds) noexcept {
    // Division truncates toward zero, so the first bucket starts at -47.
    const auto bucket =
        (static_cast<i64>(agility_diff) + detail::combat::kEscapeDiffBias) / detail::combat::kEscapeBucketWidth;
    if (bucket < 0) return detail::combat::kEscapeMinChance;
    const auto index = static_cast<usize>(bucket);
    return index < thresholds.size() ? thresholds[index] : detail::combat::kEscapeMaxBaseChance;
}

[[nodiscard]] constexpr u32 BattleEscapePoints(u32 base, u32 attempt, bool low_hp) noexcept {
    return base + (attempt == 2 ? detail::combat::kEscapeBonusStep : 0u) +
           (low_hp ? detail::combat::kEscapeBonusStep : 0u);
}

// Four additive escape bonuses indexed by second attempt and low HP.
// Bounded by the 64-point chance clamp so the original byte conversion cannot wrap.
struct EscapeBonuses {
    static constexpr u32 kLimit = detail::combat::kEscapeChanceLimit;
    u32 first_attempt{};
    u32 second_attempt{detail::combat::kEscapeBonusStep};
    u32 first_attempt_low_hp{detail::combat::kEscapeBonusStep};
    u32 second_attempt_low_hp{detail::combat::kEscapeBonusBoth};

    [[nodiscard]] constexpr u32 Bonus(u32 attempt, bool low_hp) const noexcept {
        if (attempt == 2) return low_hp ? second_attempt_low_hp : second_attempt;
        return low_hp ? first_attempt_low_hp : first_attempt;
    }

    [[nodiscard]] constexpr bool Valid() const noexcept {
        return first_attempt <= kLimit && second_attempt <= kLimit && first_attempt_low_hp <= kLimit &&
               second_attempt_low_hp <= kLimit;
    }
};

[[nodiscard]] constexpr u8 BattleEscapeChance(i32 agility_diff, u8 attempt, bool low_hp) noexcept {
    constexpr auto kThresholds = std::to_array<u8>({32, 36, 40, 44, 48, 52});
    const auto base = BattleEscapeBase(agility_diff, kThresholds);
    return static_cast<u8>(std::min(BattleEscapePoints(base, attempt, low_hp), detail::combat::kEscapeChanceLimit));
}

[[nodiscard]] constexpr i64 BattlePartyDefense(i64 party_def_sum, usize party_count, i64 target_defense) noexcept {
    if (party_count == 0) return target_defense;
    const auto mean = party_def_sum / static_cast<i64>(party_count);
    // midpoint rounds toward its first argument. Mixed signs can be added safely.
    const auto [low, high] = std::minmax(mean, target_defense);
    if (low >= 0) return std::midpoint(low, high);
    if (high <= 0) return std::midpoint(high, low);
    return (low + high) / 2;
}

[[nodiscard]] constexpr i64 BattlePoisonDamage(i64 hp) noexcept {
    if (hp <= 0) return 0;
    return hp / detail::combat::kPoisonDivisor +
           (hp % detail::combat::kPoisonDivisor >= detail::combat::kPoisonRoundThreshold ? 1 : 0);
}

// Scripted and random encounters share the walk from the field into combat.
struct BattleEntry {
    enum class Sprites : u8 { Skip, Down, Up };
    enum class Archive : u8 { Child, Adult, Boss };
    struct View {
        i64 rise{};
        u32 speed{}, refresh{};
        Sprites sprites{};
    };

    View (*prepare)(i64, u32, bool) noexcept = [](i64 height, u32 direction, bool stream) noexcept -> View {
        const auto side = (direction & 2u) ? Sprites::Up : Sprites::Down;
        // The camera pitches over sixteen ticks, rounding negative deltas down.
        return {height >> detail::combat::kCameraPitchShift, detail::combat::kEntrySpeed, 2,
                stream ? side : Sprites::Skip};
    };
    bool (*ready)(bool, bool, bool) noexcept = [](bool actors, bool archive, bool moving) noexcept {
        return actors && archive && !moving;
    };
    Archive (*archive)(bool, bool) noexcept = [](bool scripted, bool adult) noexcept {
        if (scripted) return Archive::Boss;
        return adult ? Archive::Adult : Archive::Child;
    };

    [[nodiscard]] bool Valid() const noexcept { return prepare && ready && archive; }
};

// Magic effects sample the clock after the actor's update. The two breath
// streams share a continuous timeline across impact, hold and fade.
struct BattleEffects {
    WhelpBreath whelp{};
    enum class Action : u8 { Wait, Play, Strike, FinishTarget, Release, Impact, Advance, Idle };
    struct Cue {
        Action action{};
        i32 tick{};
        bool before{};

        [[nodiscard]] constexpr Action Sample(i32 clock) const noexcept {
            const bool ready = before ? clock < tick : clock == tick;
            return ready ? action : Action::Wait;
        }
    };

    Cue start{Action::Play}, hit{Action::Strike}, idle_hit{Action::Strike}, finish{Action::FinishTarget};
    Cue release{Action::Release}, underflow{Action::Release, 0, true};
    Cue impact{Action::Impact, detail::combat::kBreathImpactTick},
        hold{Action::Advance, detail::combat::kBreathHoldTick}, fade{Action::Idle, detail::combat::kBreathFadeTick};
};

// Optional per-world modulation of final normal-attack damage. The callback
// receives the active damage rule's result; a null callback keeps it unchanged.
// Context is a borrowed, non-owning handle owned by the host binding.
struct CombatDamageModifier {
    struct Context {
        void* owner{};
    };
    struct Callbacks {
        i32 (*final_damage)(Context context, i32 damage) noexcept = nullptr;
    };
    Context context{};
    Callbacks callbacks{};

    [[nodiscard]] bool Active() const noexcept { return callbacks.final_damage != nullptr; }

    [[nodiscard]] i32 Modulate(i32 damage) const noexcept {
        return callbacks.final_damage ? callbacks.final_damage(context, damage) : damage;
    }
};

// Worlds can replace one rule without changing how combatants or RNG are stored.
struct CombatFormulas {
    decltype(&IsAgilityHighForExTurn) extra_turn{IsAgilityHighForExTurn};
    decltype(&BattleEscapeBase) escape_base{BattleEscapeBase};
    decltype(&BattleEscapePoints) escape_points{BattleEscapePoints};
    decltype(&BattlePartyDefense) party_defense{BattlePartyDefense};
    decltype(&BattlePoisonDamage) poison_damage{BattlePoisonDamage};

    Vitals vitals{};
    BattleTurnVitals turn_vitals{};
    BattleSelection selection{};
    BattleFlow flow{};
    BattleEntry entry{};
    BattleEffects effects{};
    BattleDamage damage{};
    TurnOrder turns{};
    StatusFade fade{};
    Progression progression{};
    RoundEnd round{};
    TurnQueue queue{};
    BattleRewards rewards{};
    DamageNumbers numbers{};
    // A campaign data pack may freeze its escape rule here; otherwise the callback above applies.
    std::optional<EscapeBonuses> escape_bonuses{};
    CombatDamageModifier normal_damage_modifier{};

    [[nodiscard]] bool CoreHooksValid() const noexcept {
        return extra_turn && escape_base && escape_points && party_defense && poison_damage;
    }

    [[nodiscard]] bool CombatRulesValid() const noexcept {
        return vitals.Valid() && turn_vitals.Valid() && selection.Valid() && flow.Valid() && entry.Valid() &&
               damage.Valid() && turns.Valid();
    }

    [[nodiscard]] bool ProgressionRulesValid() const noexcept {
        return fade.Valid() && progression.Valid() && round.Valid() && queue.Valid() && rewards.Valid() &&
               numbers.Valid() && (!escape_bonuses || escape_bonuses->Valid());
    }

    [[nodiscard]] bool Valid() const noexcept {
        return CoreHooksValid() && CombatRulesValid() && ProgressionRulesValid();
    }
};

} // namespace bof3
