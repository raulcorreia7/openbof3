#pragma once

#include <bof3/battle_damage.hpp>
#include <bof3/battle_rewards.hpp>
#include <bof3/bmagic_rules.hpp>
#include <bof3/damage_numbers.hpp>
#include <bof3/progression.hpp>
#include <bof3/round_end.hpp>
#include <bof3/status_fade.hpp>
#include <bof3/turn_order.hpp>
#include <bof3/turn_queue.hpp>
#include <bof3/vitals.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <numeric>
#include <optional>
#include <span>

namespace bof3 {

[[nodiscard]] constexpr bool is_agility_high_for_ex_turn(std::int32_t agility, std::int32_t opponent_avg_agility,
                                                         std::int32_t opponent_max_agility) noexcept {
    return 2LL * opponent_avg_agility <= agility && agility >= opponent_max_agility;
}

[[nodiscard]] constexpr unsigned battle_escape_base(std::int32_t agility_diff,
                                                    std::span<const std::uint8_t> thresholds) noexcept {
    // Division truncates toward zero, so the first bucket starts at -47.
    const auto bucket = (static_cast<std::int64_t>(agility_diff) + 32) / 16;
    if (bucket < 0) return 28;
    const auto index = static_cast<std::size_t>(bucket);
    return index < thresholds.size() ? thresholds[index] : 56u;
}

[[nodiscard]] constexpr unsigned battle_escape_points(unsigned base, unsigned attempt, bool low_hp) noexcept {
    return base + (attempt == 2 ? 8u : 0u) + (low_hp ? 8u : 0u);
}

// Four additive escape bonuses indexed by second attempt and low HP.
// Bounded by the 64-point chance clamp so the original byte conversion cannot wrap.
struct EscapeBonuses {
    static constexpr unsigned limit = 64u;
    unsigned first_attempt{};
    unsigned second_attempt{8u};
    unsigned first_attempt_low_hp{8u};
    unsigned second_attempt_low_hp{16u};

    [[nodiscard]] constexpr unsigned bonus(unsigned attempt, bool low_hp) const noexcept {
        if (attempt == 2) return low_hp ? second_attempt_low_hp : second_attempt;
        return low_hp ? first_attempt_low_hp : first_attempt;
    }

    [[nodiscard]] constexpr bool valid() const noexcept {
        return first_attempt <= limit && second_attempt <= limit && first_attempt_low_hp <= limit &&
               second_attempt_low_hp <= limit;
    }
};

[[nodiscard]] constexpr std::uint8_t battle_escape_chance(std::int32_t agility_diff, std::uint8_t attempt,
                                                          bool low_hp) noexcept {
    constexpr auto thresholds = std::to_array<std::uint8_t>({32, 36, 40, 44, 48, 52});
    const auto base = battle_escape_base(agility_diff, thresholds);
    return static_cast<std::uint8_t>(std::min(battle_escape_points(base, attempt, low_hp), 64u));
}

[[nodiscard]] constexpr std::int64_t battle_party_defense(std::int64_t party_def_sum, std::size_t party_count,
                                                          std::int64_t target_defense) noexcept {
    if (party_count == 0) return target_defense;
    const auto mean = party_def_sum / static_cast<std::int64_t>(party_count);
    // midpoint rounds toward its first argument. Mixed signs can be added safely.
    const auto [low, high] = std::minmax(mean, target_defense);
    if (low >= 0) return std::midpoint(low, high);
    if (high <= 0) return std::midpoint(high, low);
    return (low + high) / 2;
}

[[nodiscard]] constexpr std::int64_t battle_poison_damage(std::int64_t hp) noexcept {
    if (hp <= 0) return 0;
    return hp / 10 + (hp % 10 >= 5 ? 1 : 0);
}

// Scripted and random encounters share the walk from the field into combat.
struct BattleEntry {
    enum class Sprites : std::uint8_t { Skip, Down, Up };
    enum class Archive : std::uint8_t { Child, Adult, Boss };
    struct View {
        std::int64_t rise;
        unsigned speed, refresh;
        Sprites sprites;
    };

    View (*prepare)(std::int64_t, unsigned, bool) noexcept = [](std::int64_t height, unsigned direction,
                                                                bool stream) noexcept -> View {
        const auto side = (direction & 2u) ? Sprites::Up : Sprites::Down;
        // The camera pitches over sixteen ticks, rounding negative deltas down.
        return {height >> 4, 64, 2, stream ? side : Sprites::Skip};
    };
    bool (*ready)(bool, bool, bool) noexcept = [](bool actors, bool archive, bool moving) noexcept {
        return actors && archive && !moving;
    };
    Archive (*archive)(bool, bool) noexcept = [](bool scripted, bool adult) noexcept {
        if (scripted) return Archive::Boss;
        return adult ? Archive::Adult : Archive::Child;
    };

    [[nodiscard]] bool valid() const noexcept { return prepare && ready && archive; }
};

// Magic effects sample the clock after the actor's update. The two breath
// streams share a continuous timeline across impact, hold and fade.
struct BattleEffects {
    WhelpBreath whelp{};
    enum class Action : std::uint8_t { Wait, Play, Strike, FinishTarget, Release, Impact, Advance, Idle };
    struct Cue {
        Action action{};
        int tick{};
        bool before{};

        [[nodiscard]] constexpr Action sample(int clock) const noexcept {
            const bool ready = before ? clock < tick : clock == tick;
            return ready ? action : Action::Wait;
        }
    };

    Cue start{Action::Play}, hit{Action::Strike}, idle_hit{Action::Strike}, finish{Action::FinishTarget};
    Cue release{Action::Release}, underflow{Action::Release, 0, true};
    Cue impact{Action::Impact, 24}, hold{Action::Advance, 120}, fade{Action::Idle, 136};
};

// Worlds can replace one rule without changing how combatants or RNG are stored.
struct CombatFormulas {
    decltype(&is_agility_high_for_ex_turn) extra_turn{is_agility_high_for_ex_turn};
    decltype(&battle_escape_base) escape_base{battle_escape_base};
    decltype(&battle_escape_points) escape_points{battle_escape_points};
    decltype(&battle_party_defense) party_defense{battle_party_defense};
    decltype(&battle_poison_damage) poison_damage{battle_poison_damage};

    Vitals vitals{};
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

    [[nodiscard]] bool valid() const noexcept {
        return extra_turn && escape_base && escape_points && party_defense && poison_damage && vitals.valid() &&
               entry.valid() && damage.valid() && turns.valid() && fade.valid() && progression.valid() &&
               round.valid() && queue.valid() && rewards.valid() && numbers.valid() &&
               (!escape_bonuses || escape_bonuses->valid());
    }
};

} // namespace bof3
