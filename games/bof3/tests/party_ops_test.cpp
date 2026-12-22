#include <bof3/domain/battle/battler_slots.hpp>
#include <bof3/domain/party/ability_gate.hpp>
#include <bof3/domain/party/equipment_bonuses.hpp>
#include <bof3/domain/party/item_filter.hpp>
#include <bof3/domain/party/layout.hpp>
#include <bof3/domain/party/level_growth.hpp>
#include <bof3/domain/state/record_io.hpp>

#include <array>
#include <cstring>
#include <doctest/doctest.h>
#include <vector>

namespace {

using bof3::i32;
using bof3::i64;
using bof3::u16;
using bof3::u32;
using bof3::u8;
using namespace bof3::domain::party;
using bof3::domain::battle::battlers_clear_active;
using bof3::domain::battle::battlers_reset;
using bof3::domain::state::read_at;
using bof3::domain::state::write_at;

struct HookTrace {
    std::vector<i32> ids;
    i32 func_override = 0;
    i32 func_result = 0;
    u8 cell_code_value = kFaerieTiaraCellCode;
    u8 ability_cost = 5u;
    u32 item_flags = kItemTargetSelectable;
    u8 equip_mask = 0x05u;
    i32 rebuild_calls = 0;
    std::vector<u8> learned_abilities;
};

HookTrace* g_trace = nullptr;

void* fake_table(const char*, const volatile void* def) {
    return const_cast<void*>(def);
}
u32 fake_flags(u32, u32) {
    return g_trace->item_flags;
}
u8 fake_equip(u8, u8) {
    return g_trace->equip_mask;
}
u8 fake_cell(i32, i32) {
    return g_trace->cell_code_value;
}
u8 fake_cost(u8, u8, u8) {
    return g_trace->ability_cost;
}
i32 fake_hook_can_use(i32 id, i32* out, i32, i32, i32) {
    g_trace->ids.push_back(id);
    if (g_trace->func_override != 0) {
        *out = g_trace->func_result;
        return 1;
    }
    return 0;
}
i32 fake_hook_level_up(i32 id, i32) {
    g_trace->ids.push_back(id);
    return g_trace->func_override;
}
i64 fake_hook_cap(const char*, i64 def) {
    return def;
}
i64 fake_hook_cap_value(i32 id, i64 val) {
    g_trace->ids.push_back(id);
    return val;
}
i64 fake_hook_gain(i32 id, i64 val, i32, i32, i32) {
    g_trace->ids.push_back(id);
    return val;
}
u16 fake_gain(u16 cur, i32 gain, u32 cap) {
    const u32 sum = static_cast<u32>(cur) + static_cast<u32>(gain);
    return static_cast<u16>(sum > cap ? cap : sum);
}
void fake_add_ability(u8 id, u8, u8, u8) {
    g_trace->learned_abilities.push_back(id);
}
void fake_rebuild(u8*) {
    ++g_trace->rebuild_calls;
}
void fake_add_stat(u16* v, i32 d) {
    *v = static_cast<u16>(static_cast<i32>(*v) + d);
}
void fake_add_byte(u8* v, i32 d) {
    *v = static_cast<u8>(static_cast<i32>(*v) + d);
}

} // namespace

TEST_CASE("party_ops::item_passes_test handles all predicates") {
    HookTrace trace;
    g_trace = &trace;
    std::array<u8, 128 * kItemStride> items{};
    std::array<u8, 0x80> game{};
    items[5 * kItemStride + kItemFlagsOffset] = kItemTargetBoth;
    items[kItemFaerieTiara * kItemStride + kItemFlagsOffset] = kItemTargetBoth;
    const ItemPassOps ops{items.data(), &fake_table, &fake_flags, &fake_equip, &fake_cell};

    CHECK_FALSE(item_passes_test(0u, 0u, 0u, kItemNothing, game.data(), ops));
    CHECK(item_passes_test(kItemTestTargetBoth, 0u, kItemCategoryItem, 5u, game.data(), ops));
    CHECK_FALSE(item_passes_test(kItemTestTargetBoth, 0u, 1u, 5u, game.data(), ops));
    CHECK(item_passes_test(kItemTestTargetBoth, 0u, kItemCategoryItem, kItemFaerieTiara, game.data(), ops));
    trace.cell_code_value = 0x01u;
    CHECK_FALSE(item_passes_test(kItemTestTargetBoth, 0u, kItemCategoryItem, kItemFaerieTiara, game.data(), ops));
    CHECK(item_passes_test(kItemTestSelectable, 0u, 0u, 5u, game.data(), ops));
    CHECK(item_passes_test(kItemTestSellable, 0u, 0u, 5u, game.data(), ops));
    trace.item_flags = kItemUnsellable;
    CHECK_FALSE(item_passes_test(kItemTestSellable, 0u, 0u, 5u, game.data(), ops));
    CHECK(item_passes_test(kItemTestEquippable, 2u, 1u, 5u, game.data(), ops));
    CHECK_FALSE(item_passes_test(kItemTestEquippable, 1u, 1u, 5u, game.data(), ops));
}

TEST_CASE("party_ops::count_equipped and battlers_clear helpers") {
    std::array<u8, kCharSlotCount> slots{};
    for (u8 i = 0; i < kCharSlotCount; ++i) {
        slots[i] = i;
    }
    std::array<u8, 0xD00> save{};
    u8* chr = save.data() + kSaveCharactersOffset + kCharacterStride;
    chr[kCharWeaponOffset] = 7u;
    chr[kCharShieldOffset] = 9u;
    chr[kCharHelmetOffset] = 9u;
    chr[kCharArmorOffset] = 10u;
    chr[kCharAccessory0Offset] = 12u;
    chr[kCharAccessory1Offset] = 12u;
    CHECK(count_equipped(1, kEquipGroupWeapon, 7, slots.data(), save.data()) == 1);
    CHECK(count_equipped(1, kEquipGroupArmor, 9, slots.data(), save.data()) == 2);
    CHECK(count_equipped(1, kEquipGroupAccessory, 12, slots.data(), save.data()) == 2);

    std::array<u8, 0x410> game{};
    game[kMemberFlagsOffset] = 1u;
    std::memset(game.data() + kMemberModeOffset, 0xAA, 4u);
    std::memset(game.data() + kPartyMemberStride + kMemberModeOffset, 0xBB, 4u);
    battlers_clear_active(game.data());
    CHECK(game[kMemberModeOffset] == 0u);
    CHECK(game[kPartyMemberStride + kMemberModeOffset] == 0xBBu);
    battlers_reset(game.data());
    CHECK(game[kMemberFlagsOffset] == 0u);
    CHECK(game[kPartyMemberStride + kMemberModeOffset] == 0u);
}

TEST_CASE("party_ops::can_use_ability respects hooks, AP, silence, and special locks") {
    HookTrace trace;
    g_trace = &trace;
    std::array<u8, kCharSlotCount> slots{};
    std::array<u8, 0xD00> save{};
    std::array<u8, 0x410> game{};
    std::array<u8, 0x20> battle{};
    std::array<u8, 200 * kAbilityStride> abilities{};
    const CanUseAbilityOps ops{abilities.data(), &fake_hook_can_use, &fake_table, &fake_cost};

    abilities[kAbilityAccession * kAbilityStride + kAbilityTargetFlagsOffset] = kAbilityUsableInBattle;
    write_at<u16>(game.data(), kMemberCharOffset + kCharApOffset, 20u);
    battle[kBattleEncounterOffset] = kBattleEncounterElder;
    CHECK(can_use_ability(kAbilityContextBattle, 0, kAbilityAccession, slots.data(), save.data(), game.data(),
                          battle.data(), ops) == 0u);
    battle[kBattleEncounterOffset] = 0u;
    CHECK(can_use_ability(kAbilityContextBattle, 0, kAbilityAccession, slots.data(), save.data(), game.data(),
                          battle.data(), ops) == 1u);

    trace.func_override = 1;
    trace.func_result = 1;
    CHECK(kSaveCelerityTimerOffset == 0xC7Cu);
    CHECK(kSaveBonebreakTimerOffset == 0xC80u);
    CHECK(can_use_ability(kAbilityContextBattle, 0, 0, slots.data(), save.data(), game.data(), battle.data(), ops) ==
          1u);
}

TEST_CASE("party_ops armor, accessories, level-ups, rebuild, and cursor clear") {
    HookTrace trace;
    g_trace = &trace;
    std::array<u8, 80 * kArmorStride> armors{};
    std::array<u8, 30 * kAccessoryStride> accs{};
    std::array<u8, kCharacterStride> chr{};
    const StatModOps sops{&fake_add_stat, &fake_add_byte, &fake_add_byte, &fake_add_byte};

    chr[kCharShieldOffset] = kArmorFlameShield;
    chr[kCharHelmetOffset] = kArmorTigersCap;
    chr[kCharArmorOffset] = kArmorSagesFrock;
    armors[kArmorFlameShield * kArmorStride + kArmorPowerOffset] = 10u;
    armors[kArmorFlameShield * kArmorStride + kArmorWeightOffset] = 2u;
    apply_armor(chr.data(), armors.data(), &fake_table, sops);
    CHECK(read_at<u16>(chr.data(), kCharStatsDefenseOffset) == 10u);
    CHECK(read_at<u16>(chr.data(), kCharStatsPowerOffset) == 5u);
    CHECK(read_at<u16>(chr.data(), kCharStatsIntelligenceOffset) == 5u);
    CHECK(chr[kCharStatsResistancesOffset + kResFire] == 2u);

    chr[kCharAccessory0Offset] = kAccWisdomRing;
    chr[kCharAccessory1Offset] = kAccIvoryCharm;
    apply_accessories(chr.data(), accs.data(), &fake_table, sops);
    CHECK(read_at<u16>(chr.data(), kCharStatsIntelligenceOffset) == 35u);
    CHECK(chr[kCharStatsResistancesOffset + kResDeath] == 2u);

    std::array<u8, 0xD00> save{};
    std::array<u8, 2 * kLevelGrowthCharStride> growth{};
    u8* rec = save.data() + kSaveCharactersOffset;
    rec[kCharLevelOffset] = 1u;
    const u32 exp = 100u;
    std::memcpy(rec + kCharExpOffset, &exp, sizeof(exp));
    write_at<u16>(growth.data(), 1 * kLevelGrowthStride, 50u);
    growth[1 * kLevelGrowthStride + 2] = 10u;
    growth[1 * kLevelGrowthStride + 3] = 4u;
    growth[1 * kLevelGrowthStride + 4] = 0x23u;
    growth[1 * kLevelGrowthStride + 5] = 0x15u;
    growth[1 * kLevelGrowthStride + 6] = 11u;
    growth[1 * kLevelGrowthStride + 7] = 22u;
    write_at<u16>(growth.data(), 2 * kLevelGrowthStride, 100u);

    const LevelUpOps lops{growth.data(),        &fake_hook_level_up, &fake_table,   &fake_hook_cap,
                          &fake_hook_cap_value, &fake_hook_gain,     &fake_gain,    &fake_gain,
                          &fake_gain,           &fake_add_ability,   &fake_rebuild, 999};
    apply_level_ups(0, save.data(), lops);
    CHECK(rec[kCharLevelOffset] == 2u);
    CHECK(read_at<u16>(rec, kCharBaseOffset) == 10u);
    CHECK(read_at<u16>(rec, kCharBaseOffset + 2u) == 4u);
    CHECK(read_at<u16>(rec, kCharBaseOffset + 4u) == 2u);
    CHECK(read_at<u16>(rec, kCharBaseOffset + 6u) == 3u);
    CHECK(read_at<u16>(rec, kCharBaseOffset + 8u) == 1u);
    CHECK(read_at<u16>(rec, kCharBaseOffset + 10u) == 5u);
    CHECK(trace.learned_abilities == std::vector<u8>{11u, 22u});
    CHECK(trace.rebuild_calls == 1);

    std::array<u8, kCharSlotCount> slots{};
    std::array<u8, 0x410> game{};
    rec[kCharPartyFlagsOffset] = 1u;
    game[kGamePartySizeOffset] = 1u;
    write_at<u16>(rec, kCharStatsMaxHpOffset, 55u);
    write_at<u16>(rec, kCharStatsMaxApOffset, 22u);
    rec[kCharStatsWillpowerOffset] = 7u;
    rebuild_party_stats(save.data(), game.data(), slots.data(), &fake_rebuild);
    CHECK(read_at<u16>(rec, kCharCurrentHpOffset) == 55u);
    CHECK(read_at<u16>(game.data(), kMemberCharOffset + kCharCurrentHpOffset) == 55u);

    std::memset(save.data() + kSaveAbilityCursorsOffset, 0xFF, 9u);
    clear_battle_ability_cursors(save.data());
    CHECK(save[kSaveAbilityCursorsOffset] == 0u);
    CHECK(save[kSaveAbilityCursorsOffset + 8u] == 0u);
}
