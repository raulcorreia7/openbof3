#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>

namespace bof3 {

// Turn order rules for one battle round. Every input is explicit so a world
// can replace any decision without sharing mutable state.
struct TurnOrder {
    enum class Side : std::uint8_t { Party, Enemy };

    struct PartyInput {
        std::uint16_t agility;
        std::uint16_t multiplier;
        std::uint8_t command_type;
        std::uint8_t ability_type;
    };
    struct EnemyInput {
        std::uint16_t agility;
        std::int8_t roll;
    };
    struct Rank {
        std::int64_t value{};
        std::size_t index{};
    };
    struct Thresholds {
        std::uint16_t average;
        std::uint16_t maximum;
    };

    static constexpr unsigned kThresholdCount = 6;
    static constexpr std::int32_t kPercentFull = 100;
    static constexpr std::uint8_t kCommandAbility = 4;
    static constexpr std::uint8_t kCommandItem = 5;
    static constexpr std::uint16_t kParalyzed = 1u << 2;
    static constexpr std::uint16_t kSleeping = 1u << 6;
    static constexpr std::uint16_t kPetrified = 1u << 8;
    static constexpr std::uint16_t kEgg = 1u << 11;
    static constexpr std::uint16_t kKo = 1u << 14;
    // Party and enemy able checks block different status sets. The party set
    // also includes the egg bit.
    static constexpr std::uint16_t kPartyAbleBlocked = kParalyzed | kSleeping | kPetrified | kEgg | kKo;
    static constexpr std::uint16_t kEnemyAbleBlocked = kParalyzed | kSleeping | kPetrified | kKo;
    static constexpr std::uint32_t kPreemptiveAction = 1u << 15;

    bool (*able)(Side, bool, std::uint16_t) noexcept = [](Side side, bool present, std::uint16_t status) noexcept {
        const auto blocked = side == Side::Party ? kPartyAbleBlocked : kEnemyAbleBlocked;
        return present && (status & blocked) == 0;
    };

    // The native PORT(-1u) fallback keeps the last tier when no threshold matches.
    std::uint8_t (*threshold)(std::uint8_t, unsigned, std::span<const std::uint8_t>) noexcept =
        [](std::uint8_t level, unsigned table, std::span<const std::uint8_t> values) noexcept {
            const std::size_t base = static_cast<std::size_t>(table & 0xFFu) * kThresholdCount;
            if (base + kThresholdCount <= values.size()) {
                for (unsigned i = 0; i < kThresholdCount; ++i) {
                    if (level < values[base + i]) return static_cast<std::uint8_t>(i);
                }
            }
            return static_cast<std::uint8_t>(kThresholdCount - 1u);
        };

    std::int16_t (*party_speed)(PartyInput) noexcept = [](PartyInput input) noexcept {
        std::int16_t priority = 0;
        if (input.command_type == kCommandAbility) {
            if (input.ability_type == 0)
                priority = 4;
            else if (input.ability_type == 1 || input.ability_type == 3)
                priority = 2;
        } else if (input.command_type == kCommandItem) {
            priority = 1;
        }
        const auto scaled = static_cast<std::int16_t>(static_cast<std::int32_t>(priority) *
                                                      static_cast<std::int32_t>(input.multiplier));
        return static_cast<std::int16_t>(static_cast<std::int32_t>(scaled) / kPercentFull +
                                         static_cast<std::int32_t>(input.agility));
    };

    std::int16_t (*enemy_speed)(EnemyInput) noexcept = [](EnemyInput input) noexcept {
        return static_cast<std::int16_t>(static_cast<std::int32_t>(input.agility) + input.roll);
    };

    // Sum wraps to sixteen bits before the nonzero average, matching the original accumulator.
    Thresholds (*preemptive_thresholds)(std::span<const std::uint16_t>) noexcept =
        [](std::span<const std::uint16_t> agilities) noexcept {
            std::uint16_t total = 0;
            std::uint16_t maximum = 0;
            for (const std::uint16_t value : agilities) {
                total = static_cast<std::uint16_t>(total + value);
                if (maximum < value) maximum = value;
            }
            if (total != 0) total = static_cast<std::uint16_t>(total / agilities.size());
            return Thresholds{total, maximum};
        };

    // Large encounters can opt into O(n log n) initiative with an explicit
    // slot tie-break. The campaign uses the original swap sequence below.
    static void initiative_order(std::span<Rank> ranks) noexcept {
        std::sort(ranks.begin(), ranks.end(), [](const Rank& a, const Rank& b) {
            return a.value == b.value ? a.index < b.index : a.value > b.value;
        });
    }

    // Selection sort preserves the original swap order for equal speeds.
    void (*sort_ranks)(std::span<Rank>) noexcept = [](std::span<Rank> ranks) noexcept {
        for (std::size_t i = 0; i + 1 < ranks.size(); ++i) {
            for (std::size_t j = i + 1; j < ranks.size(); ++j) {
                if (ranks[i].value < ranks[j].value) {
                    const Rank held = ranks[i];
                    ranks[i] = ranks[j];
                    ranks[j] = held;
                }
            }
        }
    };

    [[nodiscard]] bool valid() const noexcept {
        return able && threshold && party_speed && enemy_speed && preemptive_thresholds && sort_ranks;
    }
};

} // namespace bof3
