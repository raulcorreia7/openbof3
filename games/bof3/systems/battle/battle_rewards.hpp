#pragma once

#include <bof3/systems/party/character_stats.hpp>
#include <bof3/assets/schema/types.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>

namespace bof3 {

// Battle reward recipients, experience ceilings, character slot lookup and
// enemy target selection. Every decision receives explicit 64-bit domain
// values so independent worlds can exceed the pinned game's field widths;
// the campaign adapter applies the pinned widths and aliases at its boundary.
struct BattleRewards {
    static constexpr u64 kActionSelectExcluded = u64{1} << 10;

    struct RecipientInput {
        bool blocked{};
        u64 action_flags{};
    };
    struct ExpValue {
        i64 current{};
        i64 gain{};
    };
    struct ExpInput {
        i64 current{};
        i64 gain{};
        std::optional<i64> limit{};
    };
    struct TargetWrap {
        i64 max_index{};
        i64 min_index{};
        i64 index{};
    };
    struct EnemyCandidate {
        i64 level{};
        i64 hp{};
        u64 slot{};
        bool blocked{};
    };

    bool (*exp_recipient)(RecipientInput) noexcept = [](RecipientInput input) noexcept {
        return !input.blocked && (input.action_flags & kActionSelectExcluded) == 0u;
    };

    // Optional ceiling semantics preserve the pinned `raised < limit` check
    // without subtracting from the limit. Additions saturate at 64 bits.
    bool (*exp_fits)(ExpInput) noexcept = [](ExpInput input) noexcept {
        const auto raised = SaturatingAdd(input.current, input.gain);
        return !input.limit || raised < *input.limit;
    };
    i64 (*exp_added)(ExpValue) noexcept = [](ExpValue input) noexcept {
        return SaturatingAdd(input.current, input.gain);
    };
    i64 (*exp_clamped)(ExpInput) noexcept = [](ExpInput input) noexcept {
        const auto raised = SaturatingAdd(input.current, input.gain);
        if (!input.limit) return raised;
        return raised < *input.limit ? raised : *input.limit;
    };

    u64 (*character_slot)(u64 selector, std::span<const u64> slots) noexcept =
        [](u64 selector, std::span<const u64> slots) noexcept -> u64 {
        return selector < slots.size() ? slots[static_cast<usize>(selector)] : u64{0};
    };

    i64 (*wrap_target)(TargetWrap) noexcept = [](TargetWrap input) noexcept {
        const bool below_current = input.max_index < input.index;
        if (input.min_index > input.index) return input.max_index;
        if (below_current) return input.min_index;
        return input.index;
    };

    // Wide scans: the first keeps the full maximum level; the second picks the
    // latest enemy of that level with the lowest HP.
    u64 (*pick_top_level_enemy)(std::span<const EnemyCandidate>) noexcept =
        [](std::span<const EnemyCandidate> enemies) noexcept -> u64 {
        i64 maximum = 0;
        for (const EnemyCandidate& enemy : enemies) {
            if (enemy.blocked) continue;
            maximum = std::max(maximum, enemy.level);
        }

        i64 minimum_hp = std::numeric_limits<i64>::max();
        u64 result = 0u;
        for (const EnemyCandidate& enemy : enemies) {
            if (enemy.blocked) continue;
            if (maximum != enemy.level) continue;
            if (enemy.hp <= minimum_hp) {
                minimum_hp = enemy.hp;
                result = enemy.slot;
            }
        }
        return result;
    };

    [[nodiscard]] bool Valid() const noexcept {
        return exp_recipient && exp_fits && exp_added && exp_clamped && character_slot && wrap_target &&
               pick_top_level_enemy;
    }
};

} // namespace bof3
