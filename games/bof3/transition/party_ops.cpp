#include <bof3/party_ops.hpp>

#include "roster.h"
#include "session_progression.h"

#include <cstdint>

extern "C" {

void* Port_HookTableBase(const char* name, const volatile void* default_base);
bof3::i64 Port_HookCap(const char* name, bof3::i64 default_cap);
bof3::i64 Port_HookValue(int id, bof3::i64 value, ...);
int Port_HookFuncCall(int id, void* result, ...);

bof3::u32 Item_GetFlags(bof3::u32 category, bof3::u32 item_id);
bof3::u8 Item_GetEquipability(bof3::u8 category, bof3::u8 item_id);
bof3::u8 Area_CellGetCode(bof3::i32 x, bof3::i32 y);
bof3::u8 Char_AbilityGetCost(bof3::u8 char_index, bof3::u8 ability_id, bof3::u8 mode);
void Char_AddStat(bof3::u16* value, bof3::i32 delta);
void Char_AddResistance(bof3::u8* value, bof3::i32 delta);
void Char_AddWillpower(bof3::u8* value, bof3::i32 delta);
void Char_AddPercent(bof3::u8* value, bof3::i32 delta);
void Char_AbilityAdd(bof3::u8 ability_id, bof3::u8 char_id, bof3::u8 flag0, bof3::u8 flag1);
void Char_RebuildStats(bof3::u8* character);

extern const bof3::u8 g_Items[];
extern const bof3::u8 g_Armors[];
extern const bof3::u8 g_Accessories[];
extern const bof3::u8 g_Abilities[];
extern const bof3::u8 g_LevelGrowth[];
extern const bof3::u8 g_CharSlot[];
extern bof3::u8 g_SaveData[];
extern bof3::u8 g_Game[];
extern bof3::u8 g_Battle[];

} // extern "C"

namespace {

bof3::i32 hook_func_level_up(bof3::i32 id, bof3::i32 char_id) {
    return Port_HookFuncCall(id, nullptr, char_id);
}

bof3::i32 hook_func_can_use(bof3::i32 id, bof3::i32* out_result, bof3::i32 category, bof3::i32 char_index,
                            bof3::i32 ability_id) {
    return Port_HookFuncCall(id, out_result, category, char_index, ability_id);
}

bof3::i64 hook_cap(const char* name, bof3::i64 default_cap) {
    return static_cast<bof3::i64>(Port_HookCap(name, static_cast<bof3::i64>(default_cap)));
}

bof3::i64 hook_cap_value(bof3::i32 id, bof3::i64 value) {
    return static_cast<bof3::i64>(Port_HookValue(id, static_cast<bof3::i64>(value)));
}

bof3::i64 hook_gain_value(bof3::i32 id, bof3::i64 value, bof3::i32 char_id, bof3::i32 level, bof3::i32 stat_idx) {
    return static_cast<bof3::i64>(Port_HookValue(id, static_cast<bof3::i64>(value), char_id, level, stat_idx));
}

bof3::party_ops::StatModOps stat_mod_ops() noexcept {
    return bof3::party_ops::StatModOps{
        .add_stat = &Char_AddStat,
        .add_resistance = &Char_AddResistance,
        .add_willpower = &Char_AddWillpower,
        .add_percent = &Char_AddPercent,
    };
}

} // namespace

extern "C" {

bof3::i32 Item_PassesTest(bof3::u8 test, bof3::u8 character_id, bof3::u8 category, bof3::u8 item_id) {
    const bof3::party_ops::ItemPassOps ops{
        .default_items = g_Items,
        .hook_table = &Port_HookTableBase,
        .get_flags = &Item_GetFlags,
        .get_equipability = &Item_GetEquipability,
        .cell_code = &Area_CellGetCode,
    };
    return bof3::party_ops::item_passes_test(test, character_id, category, item_id, g_Game, ops) ? 1 : 0;
}

bof3::i32 Char_CountEquipped(bof3::i32 character_index, bof3::i32 equip_group, bof3::i32 item_id) {
    return bof3::party_ops::count_equipped(character_index, equip_group, item_id, g_CharSlot, g_SaveData);
}

void Party_BattlersClearState(bof3::i32 character_index) {
    bof3::party_ops::battlers_clear_state(character_index, g_Game);
}

void Party_BattlersReset() {
    bof3::party_ops::battlers_reset(g_Game);
}

void Party_BattlersClearActive() {
    bof3::party_ops::battlers_clear_active(g_Game);
}

bof3::i32 Party_MemberAdd(bof3::u8 character_id) {
    const bof3::u8 party_size = g_Game[bof3::party_ops::kGamePartySizeOffset];
    if (character_id >= bof3::party_ops::kCharSlotCount || party_size > bof3::party_ops::kPartyMemberSlotCount) {
        return 0;
    }
    const bof3::usize char_off =
        bof3::party_ops::kSaveCharactersOffset +
        (static_cast<bof3::usize>(g_CharSlot[character_id]) * bof3::party_ops::kCharacterStride);
    g_SaveData[char_off + bof3::party_ops::kCharPartyFlagsOffset] |= 0x03u;
    bof3::u8 locked[bof3::party_ops::kPartyMemberSlotCount] = {0u, 0u, 0u};
    for (bof3::usize i = 0; i < party_size; ++i) {
        const bof3::u8 id = g_SaveData[bof3::party_ops::kSaveFieldOrderOffset + i];
        if (id >= bof3::party_ops::kCharSlotCount) {
            locked[i] = 1u;
        } else {
            const bof3::usize slot_off = bof3::party_ops::kSaveCharactersOffset +
                                         (static_cast<bof3::usize>(g_CharSlot[id]) * bof3::party_ops::kCharacterStride);
            locked[i] = (g_SaveData[slot_off + bof3::party_ops::kCharPartyFlagsOffset] & 0x02u) != 0u ? 1u : 0u;
        }
    }
    const RosterOrders rows{
        .field = g_SaveData + bof3::party_ops::kSaveFieldOrderOffset,
        .battle = g_SaveData + bof3::party_ops::kSaveBattleOrderOffset,
        .capacity = static_cast<unsigned>(bof3::party_ops::kPartyMemberSlotCount),
        .active = static_cast<unsigned>(party_size),
        .empty = 0xFFu,
    };
    const unsigned placement = roster_add(rows, character_id, locked);
    if (placement == ROSTER_APPENDED) {
        g_Game[bof3::party_ops::kGamePartySizeOffset] = static_cast<bof3::u8>(party_size + 1u);
    }
    return placement != ROSTER_FULL ? 1 : 0;
}

bof3::u8 Char_CanUseAbility(bof3::i32 item_category, bof3::i32 character_index, bof3::i32 ability_type) {
    const bof3::party_ops::CanUseAbilityOps ops{
        .default_abilities = g_Abilities,
        .hook_func = &hook_func_can_use,
        .hook_table = &Port_HookTableBase,
        .get_cost = &Char_AbilityGetCost,
    };
    return bof3::party_ops::can_use_ability(item_category, character_index, ability_type, g_CharSlot, g_SaveData,
                                            g_Game, g_Battle, ops);
}

void Char_ApplyArmor(bof3::u8* character) {
    bof3::party_ops::apply_armor(character, g_Armors, &Port_HookTableBase, stat_mod_ops());
}

void Char_ApplyAccessories(bof3::u8* character) {
    bof3::party_ops::apply_accessories(character, g_Accessories, &Port_HookTableBase, stat_mod_ops());
}

void Char_ApplyLevelUps(bof3::i32 char_id) {
    const bof3::party_ops::LevelUpOps ops{
        .default_growth = g_LevelGrowth,
        .hook_func = &hook_func_level_up,
        .hook_table = &Port_HookTableBase,
        .hook_cap = &hook_cap,
        .hook_cap_value = &hook_cap_value,
        .hook_gain = &hook_gain_value,
        .gain_hp = &session_progression_gain_hp,
        .gain_ap = &session_progression_gain_ap,
        .gain_stat = &session_progression_gain_stat,
        .add_ability = &Char_AbilityAdd,
        .rebuild_stats = &Char_RebuildStats,
        .default_stat_cap = 999,
    };
    bof3::party_ops::apply_level_ups(char_id, g_SaveData, ops);
}

void Char_RebuildPartyStats() {
    bof3::party_ops::rebuild_party_stats(g_SaveData, g_Game, g_CharSlot, &Char_RebuildStats);
}

void Char_ClearBattleAbilityCursors() {
    bof3::party_ops::clear_battle_ability_cursors(g_SaveData);
}

} // extern "C"
