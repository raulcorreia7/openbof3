#pragma once

#include <bof3/character_stats.hpp>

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
    static constexpr std::uint64_t kActionSelectExcluded = std::uint64_t{1} << 10;

    struct RecipientInput {
        bool blocked{};
        std::uint64_t action_flags{};
    };
    struct ExpValue {
        std::int64_t current{};
        std::int64_t gain{};
    };
    struct ExpInput {
        std::int64_t current{};
        std::int64_t gain{};
        std::optional<std::int64_t> limit{};
    };
    struct TargetWrap {
        std::int64_t max_index{};
        std::int64_t min_index{};
        std::int64_t index{};
    };
    struct EnemyCandidate {
        std::int64_t level{};
        std::int64_t hp{};
        std::uint64_t slot{};
        bool blocked{};
    };

    bool (*exp_recipient)(RecipientInput) noexcept = [](RecipientInput input) noexcept {
        return !input.blocked && (input.action_flags & kActionSelectExcluded) == 0u;
    };

    // Optional ceiling semantics preserve the pinned `raised < limit` check
    // without subtracting from the limit. Additions saturate at 64 bits.
    bool (*exp_fits)(ExpInput) noexcept = [](ExpInput input) noexcept {
        const auto raised = saturating_add(input.current, input.gain);
        return !input.limit || raised < *input.limit;
    };
    std::int64_t (*exp_added)(ExpValue) noexcept = [](ExpValue input) noexcept {
        return saturating_add(input.current, input.gain);
    };
    std::int64_t (*exp_clamped)(ExpInput) noexcept = [](ExpInput input) noexcept {
        const auto raised = saturating_add(input.current, input.gain);
        if (!input.limit) return raised;
        return raised < *input.limit ? raised : *input.limit;
    };

    std::uint64_t (*character_slot)(std::uint64_t selector, std::span<const std::uint64_t> slots) noexcept =
        [](std::uint64_t selector, std::span<const std::uint64_t> slots) noexcept -> std::uint64_t {
        return selector < slots.size() ? slots[static_cast<std::size_t>(selector)] : std::uint64_t{0};
    };

    std::int64_t (*wrap_target)(TargetWrap) noexcept = [](TargetWrap input) noexcept {
        const bool below_current = input.max_index < input.index;
        if (input.min_index > input.index) return input.max_index;
        if (below_current) return input.min_index;
        return input.index;
    };

    // Wide scans: the first keeps the full maximum level; the second picks the
    // latest enemy of that level with the lowest HP.
    std::uint64_t (*pick_top_level_enemy)(std::span<const EnemyCandidate>) noexcept =
        [](std::span<const EnemyCandidate> enemies) noexcept -> std::uint64_t {
        std::int64_t maximum = 0;
        for (const EnemyCandidate& enemy : enemies) {
            if (enemy.blocked) continue;
            maximum = std::max(maximum, enemy.level);
        }

        std::int64_t minimum_hp = std::numeric_limits<std::int64_t>::max();
        std::uint64_t result = 0u;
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

    [[nodiscard]] bool valid() const noexcept {
        return exp_recipient && exp_fits && exp_added && exp_clamped && character_slot && wrap_target &&
               pick_top_level_enemy;
    }
};

} // namespace bof3
