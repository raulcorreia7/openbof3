#include <bof3/battle_rewards.hpp>
#include <bof3/combat_formulas.hpp>
#include <bof3/types.hpp>

#include "session_battle_rewards.h"
#include "session_combat.h"

#include <array>
#include <optional>

using bof3::i32;
using bof3::i64;
using bof3::u16;
using bof3::u32;
using bof3::u64;
using bof3::u8;

namespace {

using Policy = bof3::BattleRewards;

const Policy& rules() {
    return session_combat().rewards;
}

} // namespace

extern "C" {

bof3::i32 session_battle_rewards_exp_recipient(bof3::i32 blocked, u32 action_flags) {
    return rules().exp_recipient({blocked != 0, action_flags}) ? 1 : 0;
}

bof3::i32 session_battle_rewards_exp_fits(u32 current, i32 exp_gain, i64 limit) {
    // The pinned condition wraps the party experience addition in u32 before
    // comparing it against the 64-bit hook limit.
    const u32 raised = current + static_cast<u32>(exp_gain);
    return rules().exp_fits({static_cast<i64>(raised), 0, std::optional<i64>(limit)}) ? 1 : 0;
}

u32 session_battle_rewards_exp_add(u32 current, i32 exp_gain) {
    const auto total = rules().exp_added({static_cast<i64>(current), static_cast<i64>(exp_gain)});
    return static_cast<u32>(total);
}

u32 session_battle_rewards_exp_cap(i64 limit) {
    const auto clamped = rules().exp_clamped({limit, 0, std::optional<i64>(limit)});
    return static_cast<u32>(clamped);
}

u64 session_battle_rewards_character_slot(u32 selector, const u8* table, bof3::u32 count) {
    if (!table || count > BATTLE_REWARDS_TABLE_CAP) return rules().character_slot(selector, {});
    std::array<u64, BATTLE_REWARDS_TABLE_CAP> slots{};
    for (bof3::u32 i = 0; i < count; ++i) slots[i] = table[i];
    return rules().character_slot(selector, {slots.data(), count});
}

i32 session_battle_rewards_wrap_target(i32 max_index, i32 min_index, i32 index) {
    return static_cast<i32>(rules().wrap_target({max_index, min_index, index}));
}

u8 session_battle_rewards_pick_top_level_enemy(const struct BattleRewardsEnemy* enemies, bof3::u32 count) {
    if (!enemies || count > BATTLE_REWARDS_ENEMY_CAP) return 0u;
    // The pinned bridge keeps the first scan's byte-truncated maximum and the
    // second scan's full-word level comparison.
    u8 maximum = 0u;
    for (bof3::u32 i = 0; i < count; ++i) {
        if (enemies[i].blocked != 0u) continue;
        const u16 level = enemies[i].level;
        if (static_cast<bof3::u32>(maximum) < static_cast<bof3::u32>(level)) {
            maximum = static_cast<u8>(level);
        }
    }

    std::array<Policy::EnemyCandidate, BATTLE_REWARDS_ENEMY_CAP> candidates{};
    bof3::u32 matched = 0u;
    for (bof3::u32 i = 0; i < count; ++i) {
        if (enemies[i].blocked != 0u) continue;
        const u16 level = enemies[i].level;
        if (static_cast<bof3::u32>(maximum) != static_cast<bof3::u32>(level)) continue;
        candidates[matched] = {static_cast<i64>(level), static_cast<i64>(enemies[i].hp),
                               static_cast<u64>(enemies[i].slot), false};
        ++matched;
    }
    if (matched == 0u) return 0u;
    const auto selected = rules().pick_top_level_enemy({candidates.data(), matched});
    for (bof3::u32 i = 0; i < matched; ++i) {
        if (candidates[i].slot == selected) return static_cast<u8>(selected);
    }
    return 0u;
}

} // extern "C"
