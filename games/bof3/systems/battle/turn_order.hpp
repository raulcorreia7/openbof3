#pragma once

#include <bof3/assets/schema/types.hpp>

#include <algorithm>
#include <span>

namespace bof3 {

// Turn order rules for one battle round. Every input is explicit so a world
// can replace any decision without sharing mutable state.
struct TurnOrder {
    enum class Side : u8 { Party, Enemy };

    struct PartyInput {
        u16 agility;
        u16 multiplier;
        u8 command_type;
        u8 ability_type;
    };
    struct EnemyInput {
        u16 agility;
        i8 roll;
    };
    struct Rank {
        i64 value{};
        usize index{};
    };
    struct Thresholds {
        u16 average;
        u16 maximum;
    };

    static constexpr u32 kThresholdCount = 6;
    static constexpr i32 kPercentFull = 100;
    static constexpr u8 kCommandAbility = 4;
    static constexpr u8 kCommandItem = 5;
    static constexpr u16 kParalyzed = 1u << 2;
    static constexpr u16 kSleeping = 1u << 6;
    static constexpr u16 kPetrified = 1u << 8;
    static constexpr u16 kEgg = 1u << 11;
    static constexpr u16 kKo = 1u << 14;
    // Party and enemy able checks block different status sets. The party set
    // also includes the egg bit.
    static constexpr u16 kPartyAbleBlocked = kParalyzed | kSleeping | kPetrified | kEgg | kKo;
    static constexpr u16 kEnemyAbleBlocked = kParalyzed | kSleeping | kPetrified | kKo;
    static constexpr u32 kTableMask = 0xFFu;
    static constexpr i16 kAbilityPriorityHigh = 4;
    static constexpr u8 kAbilityTypeSecondary = 3u;
    static constexpr u32 kPreemptiveAction = 1u << 15;

    bool (*able)(Side, bool, u16) noexcept = [](Side side, bool present, u16 status) noexcept {
        const auto blocked = side == Side::Party ? kPartyAbleBlocked : kEnemyAbleBlocked;
        return present && (status & blocked) == 0;
    };

    // The native PORT(-1u) fallback keeps the last tier when no threshold matches.
    u8 (*threshold)(u8, u32, std::span<const u8>) noexcept = [](u8 level, u32 table,
                                                                std::span<const u8> values) noexcept {
        const usize base = static_cast<usize>(table & kTableMask) * kThresholdCount;
        if (base + kThresholdCount <= values.size()) {
            for (u32 i = 0; i < kThresholdCount; ++i) {
                if (level < values[base + i]) return static_cast<u8>(i);
            }
        }
        return static_cast<u8>(kThresholdCount - 1u);
    };

    i16 (*party_speed)(PartyInput) noexcept = [](PartyInput input) noexcept {
        i16 priority = 0;
        if (input.command_type == kCommandAbility) {
            if (input.ability_type == 0)
                priority = kAbilityPriorityHigh;
            else if (input.ability_type == 1 || input.ability_type == kAbilityTypeSecondary)
                priority = 2;
        } else if (input.command_type == kCommandItem) {
            priority = 1;
        }
        const auto scaled = static_cast<i16>(static_cast<i32>(priority) * static_cast<i32>(input.multiplier));
        return static_cast<i16>(static_cast<i32>(scaled) / kPercentFull + static_cast<i32>(input.agility));
    };

    i16 (*enemy_speed)(EnemyInput) noexcept = [](EnemyInput input) noexcept {
        return static_cast<i16>(static_cast<i32>(input.agility) + input.roll);
    };

    // Sum wraps to sixteen bits before the nonzero average, matching the original accumulator.
    Thresholds (*preemptive_thresholds)(std::span<const u16>) noexcept = [](std::span<const u16> agilities) noexcept {
        u16 total = 0;
        u16 maximum = 0;
        for (const u16 value : agilities) {
            total = static_cast<u16>(total + value);
            maximum = std::max(maximum, value);
        }
        if (total != 0) total = static_cast<u16>(total / agilities.size());
        return Thresholds{total, maximum};
    };

    // Large encounters can opt into O(n log n) initiative with an explicit
    // slot tie-break. The campaign uses the original swap sequence below.
    static void InitiativeOrder(std::span<Rank> ranks) noexcept {
        std::ranges::sort(ranks, [](const Rank& a, const Rank& b) {
            return a.value == b.value ? a.index < b.index : a.value > b.value;
        });
    }

    // Selection sort preserves the original swap order for equal speeds.
    void (*sort_ranks)(std::span<Rank>) noexcept = [](std::span<Rank> ranks) noexcept {
        for (usize i = 0; i + 1 < ranks.size(); ++i) {
            for (usize j = i + 1; j < ranks.size(); ++j) {
                if (ranks[i].value < ranks[j].value) {
                    const Rank held = ranks[i];
                    ranks[i] = ranks[j];
                    ranks[j] = held;
                }
            }
        }
    };

    [[nodiscard]] bool Valid() const noexcept {
        return able && threshold && party_speed && enemy_speed && preemptive_thresholds && sort_ranks;
    }
};

} // namespace bof3
