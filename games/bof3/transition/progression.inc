#include "session_progression.h"

#ifdef PROGRESSION_CHAR_STATS

/* Provider caps stay in the native bridge. A campaign rule may widen them. */
MATCH s32 Char_AddCappedStat(u16* value, s32 delta) {
    return session_progression_add_capped_stat(value, delta,
                                               (unsigned)HOOK_VALUE(HOOK_LIMIT_STAT, HOOK_CAP(stat, 0x3E7U)));
}

MATCH s16 Char_AddStat(u16* value, s32 change) {
    return (s16)session_progression_add_stat(value, change,
                                             (unsigned)HOOK_VALUE(HOOK_LIMIT_STAT, HOOK_CAP(stat, 0x3E7U)));
}

#endif /* PROGRESSION_CHAR_STATS */

#ifdef PROGRESSION_CHAR_LEVEL_UPS

/* Level discovery stays bounded by the pinned growth table and hook. */
MATCH void Char_ApplyLevelUps(s32 char_id) {
    u8  new_level;
    u8  current_level;
    u8  level;
    s32 temp;
    s32 work;

    HOOK_FUNC_VOID(HOOK_FUNC_CHAR_APPLY_LEVEL_UPS, char_id);
    work      = 0;
    new_level = 1;
    while (new_level < HOOK_CAP(level, LEVEL_GROWTH_LEVEL_COUNT)) {
        work += g_LevelGrowth[(u8)char_id][new_level].exp;
        if ((s32)g_SaveData.characters[(u8)char_id].exp < work) {
            break;
        }
        new_level++;
    }

    current_level = g_SaveData.characters[(u8)char_id].level;
    if (current_level == HOOK_CAP(level, LEVEL_GROWTH_LEVEL_COUNT)) {
        return;
    }
    if (new_level - current_level <= 0) {
        return;
    }
    level = current_level;
    while (level < new_level) {
        work =
            HOOK_VALUE(HOOK_LEVEL_UP,
                       g_LevelGrowth[(u8)char_id][level].hp + g_SaveData.characters[(u8)char_id].level_up_modifiers[0],
                       char_id, level, STAT_HP);
        CLAMP_MIN(work, 0);
        g_SaveData.characters[(u8)char_id].base.max_hp = session_progression_gain_hp(
            g_SaveData.characters[(u8)char_id].base.max_hp, work,
            (unsigned)HOOK_VALUE(HOOK_LIMIT_HP, HOOK_CAP(hp, 999)));

        work =
            HOOK_VALUE(HOOK_LEVEL_UP,
                       g_LevelGrowth[(u8)char_id][level].ap + g_SaveData.characters[(u8)char_id].level_up_modifiers[1],
                       char_id, level, STAT_AP);
        CLAMP_MIN(work, 0);
        g_SaveData.characters[(u8)char_id].base.max_ap = session_progression_gain_ap(
            g_SaveData.characters[(u8)char_id].base.max_ap, work,
            (unsigned)HOOK_VALUE(HOOK_LIMIT_AP, HOOK_CAP(ap, 999)));

        work = HOOK_VALUE(HOOK_LEVEL_UP,
                          (g_LevelGrowth[(u8)char_id][level].power_defense >> 4) +
                              g_SaveData.characters[(u8)char_id].level_up_modifiers[2],
                          char_id, level, STAT_POWER);
        CLAMP_MIN(work, 0);
        g_SaveData.characters[(u8)char_id].base.power = session_progression_gain_stat(
            g_SaveData.characters[(u8)char_id].base.power, work,
            (unsigned)HOOK_VALUE(HOOK_LIMIT_STAT, HOOK_CAP(stat, 999)));

        work = HOOK_VALUE(HOOK_LEVEL_UP,
                          (g_LevelGrowth[(u8)char_id][level].power_defense & 0xF) +
                              g_SaveData.characters[(u8)char_id].level_up_modifiers[3],
                          char_id, level, STAT_DEFENSE);
        CLAMP_MIN(work, 0);
        g_SaveData.characters[(u8)char_id].base.defense = session_progression_gain_stat(
            g_SaveData.characters[(u8)char_id].base.defense, work,
            (unsigned)HOOK_VALUE(HOOK_LIMIT_STAT, HOOK_CAP(stat, 999)));

        work = HOOK_VALUE(HOOK_LEVEL_UP,
                          (g_LevelGrowth[(u8)char_id][level].agility_intelligence >> 4) +
                              g_SaveData.characters[(u8)char_id].level_up_modifiers[4],
                          char_id, level, STAT_AGILITY);
        CLAMP_MIN(work, 0);
        g_SaveData.characters[(u8)char_id].base.agility = session_progression_gain_stat(
            g_SaveData.characters[(u8)char_id].base.agility, work,
            (unsigned)HOOK_VALUE(HOOK_LIMIT_STAT, HOOK_CAP(stat, 999)));

        temp = g_LevelGrowth[(u8)char_id][level].agility_intelligence & 0xF;
        work = HOOK_VALUE(HOOK_LEVEL_UP, temp + g_SaveData.characters[(u8)char_id].level_up_modifiers[5], char_id,
                          level, STAT_INTELLIGENCE);
        CLAMP_MIN(work, 0);
        g_SaveData.characters[(u8)char_id].base.intelligence = session_progression_gain_stat(
            g_SaveData.characters[(u8)char_id].base.intelligence, work,
            (unsigned)HOOK_VALUE(HOOK_LIMIT_STAT, HOOK_CAP(stat, 999)));

        Char_AbilityAdd(g_LevelGrowth[(u8)char_id][level].ability, (u8)char_id, 0, 0);
        Char_AbilityAdd(g_LevelGrowth[(u8)char_id][level].extra_ability, (u8)char_id, 0, 0);
        level++;
    }

    g_SaveData.characters[(u8)char_id].level = new_level;
    Char_RebuildStats(&g_SaveData.characters[(u8)char_id]);
}

#endif /* PROGRESSION_CHAR_LEVEL_UPS */

#ifdef PROGRESSION_BATTLE_SCALE

MATCH s16 Battle_ScaleStat(s32 stat, s32 percent) {
    return (s16)session_progression_scale_stat(
        stat, percent, (unsigned)HOOK_VALUE(HOOK_LIMIT_STAT, HOOK_CAP(stat, 999)));
}

#endif /* PROGRESSION_BATTLE_SCALE */

#ifdef PROGRESSION_ENEMY_SCALE

MATCH static void Battle_ScaleEnemyStat(EnemyBattler* battler, s32 rate_type, s32 rate_percent) {
    EnemyBattler* enemy;
    u32           cap;
    u32           value;
    u8            percent;
    u8            type;
    s32           scale;

    enemy   = battler;
    type    = rate_type & BYTE_MASK;
    percent = rate_percent & BYTE_MASK;
    switch (type) {
        case 0:
            scale = percent * 100;
            value = enemy->hp * scale / 1000;
            cap   = enemy->base.max_hp;
            if (cap >= value) {
                enemy->hp = value;
                return;
            }
            enemy->hp = cap;
            return;
        case 1:
            scale = percent * 100;
            value = enemy->ap * scale / 1000;
            cap   = enemy->base.max_ap;
            if (cap >= value) {
                enemy->ap = value;
                return;
            }
            enemy->ap = cap;
            return;
        case 2:
            value = enemy->base.power * (scale = percent * 100) / 1000;
            enemy->base.power =
                (u16)session_progression_clamp_stat(value, (unsigned)HOOK_CAP(stat, 0x3E7U));
            return;
        case 3:
            value = enemy->base.defense * (scale = percent * 100) / 1000;
            enemy->base.defense =
                (u16)session_progression_clamp_stat(value, (unsigned)HOOK_CAP(stat, 0x3E7U));
            return;
        case 4:
            value = enemy->base.agility * (scale = percent * 100) / 1000;
            enemy->base.agility =
                (u16)session_progression_clamp_stat(value, (unsigned)HOOK_CAP(stat, 0x3E7U));
            return;
        case 5:
            value = enemy->base.intelligence * (scale = percent * 100) / 1000;
            enemy->base.intelligence =
                (u16)session_progression_clamp_stat(value, (unsigned)HOOK_CAP(stat, 0x3E7U));
            return;
        case 6:
            value = enemy->level * percent * (scale = percent * 100) / 1000;
            if (value < HOOK_CAP(enemy_level, 0x3E7U) + 1) {
                enemy->level = value;
                return;
            }
            enemy->level = HOOK_CAP(enemy_level, 0x3E7U);
            return;
        default:
            return;
    }
}

#endif /* PROGRESSION_ENEMY_SCALE */
