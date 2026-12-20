#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct BattleRewardsEnemy {
    uint16_t level;
    uint16_t hp;
    uint8_t slot;
    uint8_t blocked;
};

enum { BATTLE_REWARDS_ENEMY_CAP = 32, BATTLE_REWARDS_TABLE_CAP = 32 };

int session_battle_rewards_exp_recipient(int blocked, uint32_t action_flags);
int session_battle_rewards_exp_fits(uint32_t current, int32_t exp_gain, int64_t limit);
uint32_t session_battle_rewards_exp_add(uint32_t current, int32_t exp_gain);
uint32_t session_battle_rewards_exp_cap(int64_t limit);
uint64_t session_battle_rewards_character_slot(uint32_t selector, const uint8_t* table, unsigned count);
int32_t session_battle_rewards_wrap_target(int32_t max_index, int32_t min_index, int32_t index);
uint8_t session_battle_rewards_pick_top_level_enemy(const struct BattleRewardsEnemy* enemies, unsigned count);

#ifdef __cplusplus
}
#endif
