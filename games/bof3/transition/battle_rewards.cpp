#include <bof3/battle_rewards.hpp>
#include <bof3/combat_formulas.hpp>

#include "session_battle_rewards.h"
#include "session_combat.h"

#include <array>
#include <cstdint>
#include <optional>

namespace {

using Policy = bof3::BattleRewards;

const Policy& rules() {
    return session_combat().rewards;
}

} // namespace

extern "C" {

int session_battle_rewards_exp_recipient(int blocked, uint32_t action_flags) {
    return rules().exp_recipient({blocked != 0, action_flags}) ? 1 : 0;
}

int session_battle_rewards_exp_fits(uint32_t current, int32_t exp_gain, int64_t limit) {
    // The pinned condition wraps the party experience addition in u32 before
    // comparing it against the 64-bit hook limit.
    const uint32_t raised = current + static_cast<uint32_t>(exp_gain);
    return rules().exp_fits({static_cast<std::int64_t>(raised), 0, std::optional<std::int64_t>(limit)}) ? 1 : 0;
}

uint32_t session_battle_rewards_exp_add(uint32_t current, int32_t exp_gain) {
    const auto total = rules().exp_added({static_cast<std::int64_t>(current), static_cast<std::int64_t>(exp_gain)});
    return static_cast<uint32_t>(total);
}

uint32_t session_battle_rewards_exp_cap(int64_t limit) {
    const auto clamped = rules().exp_clamped({limit, 0, std::optional<std::int64_t>(limit)});
    return static_cast<uint32_t>(clamped);
}

uint64_t session_battle_rewards_character_slot(uint32_t selector, const uint8_t* table, unsigned count) {
    if (!table || count > BATTLE_REWARDS_TABLE_CAP) return rules().character_slot(selector, {});
    std::array<std::uint64_t, BATTLE_REWARDS_TABLE_CAP> slots{};
    for (unsigned i = 0; i < count; ++i) slots[i] = table[i];
    return rules().character_slot(selector, {slots.data(), count});
}

int32_t session_battle_rewards_wrap_target(int32_t max_index, int32_t min_index, int32_t index) {
    return static_cast<std::int32_t>(rules().wrap_target({max_index, min_index, index}));
}

uint8_t session_battle_rewards_pick_top_level_enemy(const struct BattleRewardsEnemy* enemies, unsigned count) {
    if (!enemies || count > BATTLE_REWARDS_ENEMY_CAP) return 0u;
    // The pinned bridge keeps the first scan's byte-truncated maximum and the
    // second scan's full-word level comparison.
    std::uint8_t maximum = 0u;
    for (unsigned i = 0; i < count; ++i) {
        if (enemies[i].blocked != 0u) continue;
        const std::uint16_t level = enemies[i].level;
        if (static_cast<unsigned>(maximum) < static_cast<unsigned>(level)) {
            maximum = static_cast<std::uint8_t>(level);
        }
    }

    std::array<Policy::EnemyCandidate, BATTLE_REWARDS_ENEMY_CAP> candidates{};
    unsigned matched = 0u;
    for (unsigned i = 0; i < count; ++i) {
        if (enemies[i].blocked != 0u) continue;
        const std::uint16_t level = enemies[i].level;
        if (static_cast<unsigned>(maximum) != static_cast<unsigned>(level)) continue;
        candidates[matched] = {static_cast<std::int64_t>(level), static_cast<std::int64_t>(enemies[i].hp),
                               static_cast<std::uint64_t>(enemies[i].slot), false};
        ++matched;
    }
    if (matched == 0u) return 0u;
    const auto selected = rules().pick_top_level_enemy({candidates.data(), matched});
    for (unsigned i = 0; i < matched; ++i) {
        if (candidates[i].slot == selected) return static_cast<std::uint8_t>(selected);
    }
    return 0u;
}

} // extern "C"
