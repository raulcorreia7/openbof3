#include <bof3/assets/formats/memcard.hpp>
#include <bof3/data/disc_content_compiler.hpp>
#include <bof3/data/prototype_schema.hpp>
#include <bof3/sim/party/party_actions.hpp>
#include <bof3/sim/party/party_state.hpp>
#include <bof3/sim/party/save_projection.hpp>
#include <bof3/sim/rules/progression_rules.hpp>
#include <bof3/sim/rules/rule_engine.hpp>
#include <bof3/sim/world/dialogue_stepper.hpp>
#include <bof3/sim/world/phase_stack.hpp>
#include <bof3/sim/world/world_navigation.hpp>
#include <engine/core/i18n/catalog.hpp>

#include "compat/cdrom/disc.h"
#include "games/bof3/bridge/host/port.h"
#include "games/bof3/disc_catalog.h"
#include "games/bof3/tests/oracle/oracle_harness.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <doctest/doctest.h>
#include <filesystem>
#include <format>
#include <vector>

extern "C" {
#include "area/map.h"
#include "game/ability.h"
#include "game/character.h"
#include "game/game.h"
#include "game/item.h"
#include "game/state.h"
#include "menu/save.h"
#include "menu/save_data.h"
#include "slus/data.h"

#undef g_Items
#undef g_VitalItems
#undef g_Weapons
#undef g_Armors
#undef g_Accessories
#undef g_Abilities
#undef g_LevelGrowth
#undef g_WorldMapRegions
#undef g_GameShopStock

// Real compiled bof3-decomp functions in bof3_code.
void Char_RebuildStats(Character* record);
void Char_PreviewEquip(u8 character_id, u8 slot, u8 item_id, u8* flags, u16* values);
s32 Char_AbilityAdd(s32 ability_id, s32 character_index, s32 to_stock, s32 mode);
bool Item_Add(s32 category, u8 item_id, s32 amount, s32 unused);
u8 Item_Remove(s32 category, u8 item_id, s32 count, s32 unused);
bool Item_CanEquip(s32 bit, s32 role, ItemCategory category, s32 item_id);
bool Item_VitalHas(s32 item_id);
s32 Item_VitalAdd(u8 item_id);
s32 Item_VitalRemove(s32 item_id);
s32 Party_MemberJoin(s32 char_id);
s32 Party_MemberAdd(u8 character_id);
void Party_MemberRemove(s32 character_id);
u8 Party_CountOrder(u8 order);
void Shop_RestoreParty(s32 reset_slots);
void SAVE_BuildSlotImage(void);
u8 WorldMap_FindRegion(void);
void Area_EncounterRollThreshold(u32 keep_armed);
void SYS_SetFlag(void* bits, u32 bit_index);
void SYS_ClearFlag(void* bits, u32 bit_index);
s32 SYS_TestFlag(void* bits, s32 bit_index);
void SYS_ToggleFlag(void* bits, u8 bit_index);

typedef struct {
    u16 world_area_id;
    u16 camp_area_id;
    struct {
        u16 x;
        u16 y;
    } spawn;
} OracleWorldMapDest;

typedef struct {
    struct {
        u16 world_area_id;
        u16 battlefield_area_id;
    } entries[10];
} OracleWorldMapBattlefields;

// Compiled bof3-decomp tables/globals in bof3_code.
extern u8 g_CharStatBonuses[CHAR_INDEX_COUNT * 5];
extern u8 s_EncounterStepThresholds[16];
extern OracleWorldMapDest g_WorldMapDestinations[10];
extern OracleWorldMapBattlefields g_WorldMapBattlefields;
extern EncounterZone* const g_EncounterZones[AREA_COUNT];
extern ShopStock g_GameShopStock[SHOP_COUNT];
}

namespace {

using namespace bof3::data;
using namespace bof3::oracle;
using namespace bof3::sim_party;
using namespace bof3::sim_rules;
using namespace bof3::sim_world;
using SimCategory = bof3::sim_party::ItemCategory;
using ::core::byte;
using ::core::i16;
using ::core::i32;
using ::core::i64;
using ::core::i8;
using ::core::Span;
using ::core::Str;
using ::core::StrView;
using ::core::u16;
using ::core::u32;
using ::core::u64;
using ::core::u8;
using ::core::usize;

struct TestPrng {
    u64 state = 0xB0F3'2026'0204'C0DEull;

    u64 NextU64() noexcept {
        u64 z = (state += 0x9E3779B97F4A7C15ull);
        z = (z ^ (z >> 30u)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27u)) * 0x94D049BB133111EBull;
        return z ^ (z >> 31u);
    }

    u32 Range(u32 lo, u32 hi) noexcept { return lo + static_cast<u32>(NextU64() % (hi - lo + 1u)); }
    bool Chance(u32 pct) noexcept { return (NextU64() % 100u) < pct; }
};

// Mirrors compiled bof3-decomp static tables into a Plane 1 PrototypeCatalog for zero-disc oracle testing.
PrototypeCatalog BuildCatalogFromCompiledDecompTables() {
    PrototypeCatalog catalog;
    for (u32 i = 1u; i < ITEM_COUNT; ++i) {
        ItemPrototype p{};
        p.id = std::format("item_{}", i);
        p.retail_index = i;
        p.category_code = 0u;
        p.price = g_Items[i].price;
        p.flags = g_Items[i].flags;
        REQUIRE(catalog.Extend(std::move(p)).has_value());
    }
    for (u32 i = 1u; i < WEAPON_COUNT; ++i) {
        WeaponPrototype p{};
        p.id = std::format("weapon_{}", i);
        p.retail_index = i;
        p.price = g_Weapons[i].price;
        p.power = g_Weapons[i].power;
        p.agility = -static_cast<i64>(g_Weapons[i].weight);
        p.elements = g_Weapons[i].element;
        p.eligible_mask = g_Weapons[i].header.equipability;
        p.flags = g_Weapons[i].header.flags;
        p.slot = g_Weapons[i].type;
        REQUIRE(catalog.Extend(std::move(p)).has_value());
    }
    for (u32 i = 1u; i < ARMOR_COUNT; ++i) {
        ArmorPrototype p{};
        p.id = std::format("armor_{}", i);
        p.retail_index = i;
        p.price = g_Armors[i].price;
        p.defense = g_Armors[i].power;
        p.agility = -static_cast<i64>(g_Armors[i].weight);
        p.eligible_mask = g_Armors[i].header.equipability;
        p.flags = g_Armors[i].header.flags;
        p.slot = g_Armors[i].type;
        REQUIRE(catalog.Extend(std::move(p)).has_value());
    }
    for (u32 i = 1u; i < ACCESSORY_COUNT; ++i) {
        AccessoryPrototype p{};
        p.id = std::format("accessory_{}", i);
        p.retail_index = i;
        p.price = g_Accessories[i].price;
        p.agility = -static_cast<i64>(g_Accessories[i].weight);
        p.eligible_mask = g_Accessories[i].header.equipability;
        p.flags = g_Accessories[i].header.flags;
        p.slot = g_Accessories[i].type;
        p.is_fishing_gear = i >= 28u;
        REQUIRE(catalog.Extend(std::move(p)).has_value());
    }
    for (u32 i = 0u; i < ABILITY_COUNT; ++i) {
        AbilityPrototype p{};
        p.id = std::format("ability_{}", i);
        p.retail_index = i;
        p.ap_cost = g_Abilities[i].cost;
        p.power = g_Abilities[i].power;
        p.type = g_Abilities[i].type;
        p.elements = g_Abilities[i].element;
        p.flags = g_Abilities[i].targeting_flags;
        p.ability_flags = g_Abilities[i].ability_flags;
        REQUIRE(catalog.Extend(std::move(p)).has_value());
    }
    for (u32 s = 0u; s < SHOP_COUNT; ++s) {
        ShopPrototype p{};
        p.id = std::format("shop_{}", s);
        p.retail_index = s;
        const u8 cnt = std::min<u8>(g_GameShopStock[s].item_count, SHOP_STOCK_MAX);
        for (u8 j = 0u; j < cnt; ++j) {
            p.stock.push_back(ShopStockEntry{
                .category = g_GameShopStock[s].slots[j].item_type,
                .item_index = g_GameShopStock[s].slots[j].item_index,
            });
        }
        REQUIRE(catalog.Extend(std::move(p)).has_value());
    }
    // Master growth modifiers & milestones matching SISYOU.EMI (master.c).
    constexpr std::array<std::array<i8, 6u>, 17u> kMasterMods{{
        {{2, -2, 2, 1, 0, -3}},   // 0 Bunyan
        {{0, 1, -1, -1, 0, 2}},   // 1 Mygas
        {{-1, 1, -2, 1, 0, 2}},   // 2 Yggdrasil
        {{-1, -2, 1, 0, 1, 0}},   // 3 D'lonzo
        {{4, 0, 1, 3, -3, -3}},   // 4 Fahl
        {{0, 0, 0, 0, 0, 0}},     // 5 Durandal
        {{4, 3, -1, -1, -1, -1}}, // 6 Giotto
        {{0, 1, -2, 0, 0, 1}},    // 7 Hondara
        {{0, 4, -2, -2, 0, 4}},   // 8 Emitai
        {{-3, 3, 1, -3, 1, 3}},   // 9 Deis
        {{2, -2, 2, 1, -1, -1}},  // 10 Hachio
        {{0, 0, 1, 0, 0, 0}},     // 11 Bais
        {{0, 0, 0, 1, 0, 0}},     // 12 Lang
        {{0, 0, 0, 0, 0, 1}},     // 13 Lee
        {{1, 0, 0, 0, 0, 0}},     // 14 Wynn
        {{-6, -6, 2, 2, 1, 2}},   // 15 Ladon
        {{-1, 0, -1, -1, 2, 0}},  // 16 Meryleep
    }};
    for (u32 m = 0u; m < 17u; ++m) {
        MasterPrototype mp{};
        mp.id = std::format("master_{}", m);
        mp.retail_index = m;
        mp.hp_mod = kMasterMods[m][0u];
        mp.ap_mod = kMasterMods[m][1u];
        mp.power_mod = kMasterMods[m][2u];
        mp.defense_mod = kMasterMods[m][3u];
        mp.agility_mod = kMasterMods[m][4u];
        mp.intelligence_mod = kMasterMods[m][5u];
        if (m == 0u) {
            mp.milestones = {{2u, ABILITY_RISKY_BLOW}, {5u, ABILITY_FOCUS}, {8u, ABILITY_SUPER_COMBO}};
        } else if (m == 1u) {
            mp.milestones = {{1u, ABILITY_FROST_SKILL}, {4u, ABILITY_MEDITATION}};
        } else if (m == 9u) {
            mp.milestones = {{2u, ABILITY_INFERNO_SKILL}, {5u, ABILITY_BLIZZARD_SKILL}};
        }
        REQUIRE(catalog.Extend(std::move(mp)).has_value());
    }
    return catalog;
}

void SyncCharacterToDecomp(const CharacterRecord& rec, Character& dst) {
    std::memset(&dst, 0, sizeof(dst));
    const usize nlen = std::min<usize>(rec.name.size(), 5u);
    for (usize i = 0u; i < nlen; ++i) dst.name[i] = static_cast<u8>(rec.name[i]);
    dst.character_id = static_cast<u8>(rec.character_id);
    dst.level = static_cast<u8>(rec.level);
    dst.party_flags = rec.party_flags;
    dst.exp = static_cast<u32>(rec.exp);
    dst.status = rec.status;
    dst.equip.weapon = static_cast<u8>(rec.equip.weapon);
    dst.equip.shield = static_cast<u8>(rec.equip.shield);
    dst.equip.helmet = static_cast<u8>(rec.equip.helmet);
    dst.equip.armor = static_cast<u8>(rec.equip.armor);
    dst.equip.accessories[0] = rec.equip.accessories.size() > 0u ? static_cast<u8>(rec.equip.accessories[0u]) : 0u;
    dst.equip.accessories[1] = rec.equip.accessories.size() > 1u ? static_cast<u8>(rec.equip.accessories[1u]) : 0u;
    dst.hp = static_cast<u16>(rec.hp);
    dst.ap = static_cast<u16>(rec.ap);
    dst.willpower = rec.willpower;
    dst.inoculations = rec.inoculations;
    dst.fatigue = rec.fatigue;
    dst.master_id = static_cast<u8>(rec.master_id);
    dst.base.max_hp = static_cast<u16>(rec.base_stats.max_hp);
    dst.base.max_ap = static_cast<u16>(rec.base_stats.max_ap);
    dst.base.power = static_cast<u16>(rec.base_stats.power);
    dst.base.defense = static_cast<u16>(rec.base_stats.defense);
    dst.base.agility = static_cast<u16>(rec.base_stats.agility);
    dst.base.intelligence = static_cast<u16>(rec.base_stats.intelligence);
    dst.base.unk_0C = static_cast<u16>(rec.base_stats.extra_stat);
    dst.base.willpower = rec.base_stats.willpower;
    for (usize r = 0u; r < 9u; ++r) dst.base.resistances[r] = rec.base_stats.resistances[r];
    dst.base.surprise_chance = rec.base_stats.surprise_chance;
    dst.base.reprisal_chance = rec.base_stats.reprisal_chance;
    dst.base.critical_chance = rec.base_stats.critical_chance;
    dst.base.evasion = rec.base_stats.evasion;
    dst.base.accuracy = rec.base_stats.accuracy;
    dst.stats = dst.base;
    dst.master_level = static_cast<u8>(rec.master_enroll_level);
    dst.level_up_modifiers[0] = static_cast<s8>(rec.master_mods.hp);
    dst.level_up_modifiers[1] = static_cast<s8>(rec.master_mods.ap);
    dst.level_up_modifiers[2] = static_cast<s8>(rec.master_mods.power);
    dst.level_up_modifiers[3] = static_cast<s8>(rec.master_mods.defense);
    dst.level_up_modifiers[4] = static_cast<s8>(rec.master_mods.agility);
    dst.level_up_modifiers[5] = static_cast<s8>(rec.master_mods.intelligence);
}

void CompareCharacterStats(GameStateDiff& diff, StrView ctx, const Character& expected, const CharacterRecord& actual) {
    diff.ExpectEqualI64(ctx, "max_hp", expected.stats.max_hp, actual.derived_stats.max_hp);
    diff.ExpectEqualI64(ctx, "max_ap", expected.stats.max_ap, actual.derived_stats.max_ap);
    diff.ExpectEqualI64(ctx, "power", expected.stats.power, actual.derived_stats.power);
    diff.ExpectEqualI64(ctx, "defense", expected.stats.defense, actual.derived_stats.defense);
    diff.ExpectEqualI64(ctx, "agility", expected.stats.agility, actual.derived_stats.agility);
    diff.ExpectEqualI64(ctx, "intelligence", expected.stats.intelligence, actual.derived_stats.intelligence);
    diff.ExpectEqualI64(ctx, "extra_stat", expected.stats.unk_0C, actual.derived_stats.extra_stat);
    diff.ExpectEqualI64(ctx, "willpower", expected.stats.willpower, actual.derived_stats.willpower);
    diff.ExpectEqualI64(ctx, "surprise", expected.stats.surprise_chance, actual.derived_stats.surprise_chance);
    diff.ExpectEqualI64(ctx, "reprisal", expected.stats.reprisal_chance, actual.derived_stats.reprisal_chance);
    diff.ExpectEqualI64(ctx, "crit", expected.stats.critical_chance, actual.derived_stats.critical_chance);
    diff.ExpectEqualI64(ctx, "evasion", expected.stats.evasion, actual.derived_stats.evasion);
    diff.ExpectEqualI64(ctx, "accuracy", expected.stats.accuracy, actual.derived_stats.accuracy);
    diff.ExpectEqualI64(ctx, "hp_clamped", expected.hp, actual.hp);
    for (usize r = 0u; r < 9u; ++r) {
        diff.ExpectEqualI64(ctx, std::format("res[{}]", r), expected.stats.resistances[r],
                            actual.derived_stats.resistances[r]);
    }
}

TEST_CASE("Party & Roster Differential Oracle: Join/Add/Remove/Swap/Formation vs bof3-decomp (0 divergences)") {
    DecompOracle oracle;
    GameStateDiff diff;

    // 1. Verify g_CharSlot mapping 1:1.
    for (u32 cid = 0u; cid < CHAR_ID_SLOT_COUNT; ++cid) {
        diff.ExpectEqualI64("char_slot", std::format("id_{}", cid), g_CharSlot[cid], ResolveCharacterSlot(cid));
    }

    // 2. Drive Party_MemberAdd / Party_MemberRemove / Party_CountOrder in lockstep across 300 randomized rounds.
    TestPrng prng{};
    for (u32 trial = 0u; trial < 300u; ++trial) {
        oracle.ResetState();
        std::memset(&g_SaveData, 0, sizeof(g_SaveData));
        std::memset(&g_Game, 0, sizeof(g_Game));
        std::memset(g_SaveData.party.order, 0xFF, sizeof(g_SaveData.party.order));
        g_Game.party_size = 0u;
        g_SaveData.party.formation = static_cast<u8>(prng.Range(0u, 9u));

        PartySimulationState sim(PartyLimits::Classic1to1());
        sim.formation = g_SaveData.party.formation;
        PartyActionContext ctx{.state = &sim};

        for (u32 step = 0u; step < 8u; ++step) {
            const u8 cid = static_cast<u8>(prng.Range(0u, 8u));
            const u32 op = prng.Range(0u, 2u);
            if (op == 0u || g_Game.party_size == 0u) {
                // Avoid duplicate already-active character to test clean Add/Replace parity.
                bool active = false;
                for (u8 k = 0u; k < g_Game.party_size; ++k) {
                    if (g_SaveData.party.order[PARTY_ORDER_FIELD][k] == cid) active = true;
                }
                if (active) continue;

                // Randomize lock flag on existing members to test unlocked replacement vs all-locked rejection.
                for (u8 k = 0u; k < g_Game.party_size; ++k) {
                    const u8 slot = g_CharSlot[g_SaveData.party.order[PARTY_ORDER_FIELD][k]];
                    const bool lock = prng.Chance(45u);
                    if (lock) {
                        g_SaveData.characters[slot].party_flags |= 0x2u;
                        sim.roster[slot].party_flags |= kPartyFlagLocked;
                    } else {
                        g_SaveData.characters[slot].party_flags &= static_cast<u8>(~0x2u);
                        sim.roster[slot].party_flags &= static_cast<u8>(~kPartyFlagLocked);
                    }
                }

                const s32 exp_ok = Party_MemberAdd(cid);
                GameAction act(ctx, AddPartyMemberPayload{.character_id = cid, .lock_member = true});
                const ActionValidation val = act.Query();
                const ActionDelta delta = act.Execute();

                const Str tag = std::format("add#{}_{}", trial, step);
                diff.ExpectEqualBool(tag, "ok", exp_ok != 0, delta.executed);
                diff.ExpectEqualBool(tag, "query_matches_exec", val.allowed, delta.executed);
                diff.ExpectEqualI64(tag, "party_size", Party_CountOrder(PARTY_ORDER_FIELD),
                                    static_cast<i64>(sim.field_order.size()));
                for (usize s = 0u; s < sim.field_order.size(); ++s) {
                    diff.ExpectEqualI64(tag, std::format("field[{}]", s), g_SaveData.party.order[PARTY_ORDER_FIELD][s],
                                        sim.field_order[s]);
                    diff.ExpectEqualI64(tag, std::format("battle[{}]", s),
                                        g_SaveData.party.order[PARTY_ORDER_BATTLE][s], sim.battle_order[s]);
                }
            } else if (op == 1u) {
                const u8 pick = g_SaveData.party.order[PARTY_ORDER_FIELD][prng.Range(0u, g_Game.party_size - 1u)];
                Party_MemberRemove(pick);
                GameAction act(ctx, RemovePartyMemberPayload{.character_id = pick});
                const ActionValidation val = act.Query();
                const ActionDelta delta = act.Execute();

                const Str tag = std::format("rem#{}_{}", trial, step);
                diff.ExpectEqualBool(tag, "query_ok", true, val.allowed);
                diff.ExpectEqualBool(tag, "exec_ok", true, delta.executed);
                diff.ExpectEqualI64(tag, "party_size", Party_CountOrder(PARTY_ORDER_FIELD),
                                    static_cast<i64>(sim.field_order.size()));
                diff.ExpectEqualI64(tag, "formation", g_SaveData.party.formation, sim.formation);
                for (usize s = 0u; s < sim.field_order.size(); ++s) {
                    diff.ExpectEqualI64(tag, std::format("field[{}]", s), g_SaveData.party.order[PARTY_ORDER_FIELD][s],
                                        sim.field_order[s]);
                    diff.ExpectEqualI64(tag, std::format("battle[{}]", s),
                                        g_SaveData.party.order[PARTY_ORDER_BATTLE][s], sim.battle_order[s]);
                }
            } else {
                // Swap field/battle order or formation and verify GameAction Query/Execute invariants.
                if (sim.field_order.size() >= 2u) {
                    GameAction sw(
                        ctx, SwapPartyOrderPayload{.first_slot = 0u, .second_slot = 1u, .swap_battle_order = true});
                    REQUIRE(sw.Query().allowed);
                    REQUIRE(sw.Execute().executed);
                    std::swap(g_SaveData.party.order[PARTY_ORDER_BATTLE][0],
                              g_SaveData.party.order[PARTY_ORDER_BATTLE][1]);
                }
                const u8 target_form = static_cast<u8>(prng.Range(0u, 9u));
                GameAction fm(ctx, SetFormationPayload{.formation = target_form});
                const ActionValidation fval = fm.Query();
                const u8 before_form = sim.formation;
                const ActionDelta fdelta = fm.Execute();
                if (!fval.allowed) {
                    diff.ExpectEqualI64("form_reject", "unchanged", before_form, sim.formation);
                    diff.ExpectEqualBool("form_reject", "exec_false", false, fdelta.executed);
                } else {
                    g_SaveData.party.formation = target_form;
                    diff.ExpectEqualI64("form_ok", "formation", target_form, sim.formation);
                }
            }
        }
    }

    // 3. Test Party_MemberJoin full-party swap request & SwapWithStandby.
    {
        PartySimulationState sim(PartyLimits::Classic1to1());
        PartyActionContext ctx{.state = &sim};
        for (u32 cid : {0u, 1u, 2u}) {
            GameAction j(ctx, JoinPartyPayload{.character_id = cid});
            REQUIRE(j.Query().allowed);
            REQUIRE(j.Execute().executed);
        }
        GameAction j4(ctx, JoinPartyPayload{.character_id = 4u});
        const ActionValidation j4v = j4.Query();
        CHECK_FALSE(j4v.allowed);
        CHECK(j4v.reason == ActionRejectReason::PartyFull);
        const ActionDelta j4d = j4.Execute();
        CHECK_FALSE(j4d.executed);
        CHECK(j4d.requests_party_swap);
        CHECK((sim.FindCharacterById(4u)->party_flags & kPartyFlagJoined) != 0u);

        // Swap slot 1 (Nina) with standby Rei (4).
        GameAction sw(ctx, SwapWithStandbyPayload{.active_slot = 1u, .standby_character_id = 4u});
        REQUIRE(sw.Query().allowed);
        REQUIRE(sw.Execute().executed);
        CHECK(sim.field_order[1u] == 4u);
        CHECK(sim.battle_order[1u] == 4u);

        // Lock slot 0 and verify SwapWithStandby Query() rejects cleanly with zero mutation.
        sim.FindCharacterById(0u)->party_flags |= kPartyFlagLocked;
        GameAction bad_sw(ctx, SwapWithStandbyPayload{.active_slot = 0u, .standby_character_id = 1u});
        CHECK_FALSE(bad_sw.Query().allowed);
        CHECK(bad_sw.Query().reason == ActionRejectReason::MemberLocked);
        CHECK_FALSE(bad_sw.Execute().executed);
        CHECK(sim.field_order[0u] == 0u);
    }

    MESSAGE("Party/Roster oracle assertions: ", diff.AssertionCount(), ", divergences: ", diff.DivergenceCount());
    INFO(diff.FormatSummary());
    REQUIRE_FALSE(diff.HasDivergence());
    CHECK(diff.AssertionCount() >= 5000u);
}

TEST_CASE("Inventory, Equipment, Stat Rebuild & Preview Oracle vs bof3-decomp (0 divergences)") {
    DecompOracle oracle;
    const PrototypeCatalog catalog = BuildCatalogFromCompiledDecompTables();
    GameStateDiff diff;
    TestPrng prng{};

    // 1. Inventory Add/Remove/Vital differential oracle (1,500 operations).
    std::memset(&g_SaveData, 0, sizeof(g_SaveData));
    PartySimulationState inv_sim(PartyLimits::Classic1to1());
    PartyActionContext inv_ctx{.state = &inv_sim, .catalog = &catalog};

    for (u32 i = 0u; i < 1500u; ++i) {
        const u32 cat_raw = prng.Range(0u, 4u);
        const auto cat = static_cast<SimCategory>(cat_raw);
        const u8 item_id = static_cast<u8>(prng.Range(1u, cat == SimCategory::Vital ? 15u : 45u));
        const u8 qty = static_cast<u8>(prng.Range(1u, 40u));
        const bool do_add = prng.Chance(62u);

        const Str ctx = std::format("inv#{}", i);
        if (do_add) {
            const bool exp_ok = (cat == SimCategory::Vital)
                                    ? (Item_VitalHas(item_id) ? true : (Item_VitalAdd(item_id) != 0))
                                    : Item_Add(static_cast<s32>(cat_raw), item_id, qty, 0);
            GameAction act(inv_ctx, AddItemPayload{.category = cat, .item_id = item_id, .count = qty});
            const ActionDelta delta = act.Execute();
            diff.ExpectEqualBool(ctx, "add_ok", exp_ok, delta.executed);
        } else {
            const bool exp_ok = (cat == SimCategory::Vital)
                                    ? (Item_VitalRemove(item_id) != 0)
                                    : (Item_Remove(static_cast<s32>(cat_raw), item_id, qty, 0) != 0u);
            GameAction act(inv_ctx, RemoveItemPayload{.category = cat, .item_id = item_id, .count = qty});
            const ActionDelta delta = act.Execute();
            diff.ExpectEqualBool(ctx, "rem_ok", exp_ok, delta.executed);
        }

        // Cross-check exact count in decomp vs sim_party.
        i64 exp_cnt = 0;
        if (cat == SimCategory::Vital) {
            exp_cnt = Item_VitalHas(item_id) ? 1 : 0;
        } else {
            for (usize s = 0u; s < INV_SLOTS_PER_CATEGORY; ++s) {
                if (g_SaveData.inventory_ids[cat_raw][s] == item_id) {
                    exp_cnt = g_SaveData.inventory_counts[cat_raw][s];
                    break;
                }
            }
        }
        diff.ExpectEqualI64(ctx, "count", exp_cnt, CountInventoryItem(inv_sim.inventory, cat, item_id));
    }

    // 2. Exhaustive Item_CanEquip check: all 8 chars x 6 slots x (weapons + armors + accessories).
    for (u32 ch = 0u; ch < CHAR_INDEX_COUNT; ++ch) {
        for (u32 slot = 0u; slot < EQUIP_SLOT_COUNT; ++slot) {
            for (u32 wid = 1u; wid < WEAPON_COUNT; ++wid) {
                const bool exp = Item_CanEquip(static_cast<s32>(ch), static_cast<s32>(slot), ITEM_CATEGORY_WEAPON,
                                               static_cast<s32>(wid));
                const bool act = CanEquipItem(ch, slot, SimCategory::Weapon, wid, &catalog, PartyLimits::Classic1to1());
                diff.ExpectEqualBool("equip_w", std::format("c{}s{}w{}", ch, slot, wid), exp, act);
            }
            for (u32 aid = 1u; aid < ARMOR_COUNT; ++aid) {
                const bool exp = Item_CanEquip(static_cast<s32>(ch), static_cast<s32>(slot), ITEM_CATEGORY_ARMOR,
                                               static_cast<s32>(aid));
                const bool act = CanEquipItem(ch, slot, SimCategory::Armor, aid, &catalog, PartyLimits::Classic1to1());
                diff.ExpectEqualBool("equip_a", std::format("c{}s{}a{}", ch, slot, aid), exp, act);
            }
            for (u32 acc = 1u; acc < ACCESSORY_COUNT; ++acc) {
                const bool exp = Item_CanEquip(static_cast<s32>(ch), static_cast<s32>(slot), ITEM_CATEGORY_ACCESSORY,
                                               static_cast<s32>(acc));
                const bool act =
                    CanEquipItem(ch, slot, SimCategory::Accessory, acc, &catalog, PartyLimits::Classic1to1());
                diff.ExpectEqualBool("equip_acc", std::format("c{}s{}k{}", ch, slot, acc), exp, act);
            }
        }
    }

    // 3. Randomized Char_RebuildStats + Char_PreviewEquip + EquipItem/UnequipItem (1,500 trials -> 45,000+ assertions).
    for (u32 i = 0u; i < 1500u; ++i) {
        const u32 slot = prng.Range(0u, CHAR_INDEX_COUNT - 1u);
        PartySimulationState sim(PartyLimits::Classic1to1());
        auto& rec = sim.roster[slot];
        rec.base_stats.max_hp = static_cast<i64>(prng.Range(20u, 999u));
        rec.base_stats.max_ap = static_cast<i64>(prng.Range(0u, 999u));
        rec.base_stats.power = static_cast<i64>(prng.Range(1u, 999u));
        rec.base_stats.defense = static_cast<i64>(prng.Range(1u, 999u));
        rec.base_stats.agility = static_cast<i64>(prng.Range(1u, 999u));
        rec.base_stats.intelligence = static_cast<i64>(prng.Range(1u, 999u));
        rec.base_stats.extra_stat = static_cast<i64>(prng.Range(0u, 20u));
        rec.base_stats.willpower = static_cast<u8>(prng.Range(0u, 99u));
        for (u8& r : rec.base_stats.resistances) r = static_cast<u8>(prng.Range(0u, 7u));
        rec.base_stats.surprise_chance = static_cast<u8>(prng.Range(0u, 100u));
        rec.base_stats.reprisal_chance = static_cast<u8>(prng.Range(0u, 100u));
        rec.base_stats.critical_chance = static_cast<u8>(prng.Range(0u, 100u));
        rec.base_stats.evasion = static_cast<u8>(prng.Range(0u, 100u));
        rec.base_stats.accuracy = static_cast<u8>(prng.Range(0u, 100u));
        rec.hp = static_cast<i64>(prng.Range(1u, 999u));
        rec.fatigue = static_cast<u8>(prng.Range(0u, 9u));
        rec.inoculations = static_cast<u8>(prng.Range(0u, 255u));
        rec.master_id = prng.Chance(75u) ? prng.Range(0u, 16u) : kNoMaster;
        rec.equip.weapon = prng.Range(0u, WEAPON_COUNT - 1u);
        rec.equip.shield = prng.Range(0u, ARMOR_COUNT - 1u);
        rec.equip.helmet = prng.Range(0u, ARMOR_COUNT - 1u);
        rec.equip.armor = prng.Range(0u, ARMOR_COUNT - 1u);
        rec.equip.accessories = {prng.Range(0u, ACCESSORY_COUNT - 1u), prng.Range(0u, ACCESSORY_COUNT - 1u)};

        for (usize b = 0u; b < sim.char_stat_bonuses.size(); ++b) {
            const u8 bonus = static_cast<u8>(prng.Range(0u, 12u));
            g_CharStatBonuses[b] = bonus;
            sim.char_stat_bonuses[b] = bonus;
        }

        SyncCharacterToDecomp(rec, g_SaveData.characters[slot]);
        Char_RebuildStats(&g_SaveData.characters[slot]);
        RebuildCharacterStats(rec, &catalog, sim.limits, sim.char_stat_bonuses);

        const Str ctx = std::format("rebuild#{}", i);
        CompareCharacterStats(diff, ctx, g_SaveData.characters[slot], rec);

        // Verify Char_PreviewEquip 1:1 on a candidate weapon or armor.
        const u8 prev_slot = static_cast<u8>(prng.Range(0u, 5u));
        const u8 cand_id = (prev_slot == 0u)   ? static_cast<u8>(prng.Range(1u, WEAPON_COUNT - 1u))
                           : (prev_slot <= 3u) ? static_cast<u8>(prng.Range(1u, ARMOR_COUNT - 1u))
                                               : static_cast<u8>(prng.Range(1u, ACCESSORY_COUNT - 1u));
        u8 exp_flags[4]{};
        u16 exp_vals[4]{};
        Char_PreviewEquip(static_cast<u8>(slot), prev_slot, cand_id, exp_flags, exp_vals);
        const EquipPreviewResult act_prev = PreviewEquipStats(sim, slot, prev_slot, cand_id, &catalog);
        for (usize k = 0u; k < 4u; ++k) {
            diff.ExpectEqualI64(ctx, std::format("prev_val[{}]", k), exp_vals[k], act_prev.values[k]);
            diff.ExpectEqualI64(ctx, std::format("prev_trend[{}]", k), exp_flags[k],
                                static_cast<i64>(act_prev.trends[k]));
        }
    }

    // 4. Test EquipItem & UnequipItem GameActions + CountEquippedItem.
    {
        PartySimulationState eq_sim(PartyLimits::Classic1to1());
        PartyActionContext eq_ctx{.state = &eq_sim, .catalog = &catalog};
        REQUIRE(GameAction(eq_ctx,
                           AddItemPayload{.category = SimCategory::Weapon, .item_id = WEAPON_BROAD_SWORD, .count = 1})
                    .Execute()
                    .executed);
        GameAction equip_act(eq_ctx, EquipItemPayload{
                                         .character_slot = 0u,
                                         .equip_slot = 0u,
                                         .category = SimCategory::Weapon,
                                         .item_id = WEAPON_BROAD_SWORD,
                                     });
        REQUIRE(equip_act.Query().allowed);
        REQUIRE(equip_act.Execute().executed);
        CHECK(CountEquippedItem(eq_sim.roster[0u], SimCategory::Weapon, WEAPON_BROAD_SWORD) == 1);
        CHECK(CountInventoryItem(eq_sim.inventory, SimCategory::Weapon, WEAPON_BROAD_SWORD) == 0);

        GameAction unequip_act(eq_ctx, UnequipItemPayload{.character_slot = 0u, .equip_slot = 0u});
        REQUIRE(unequip_act.Query().allowed);
        REQUIRE(unequip_act.Execute().executed);
        CHECK(CountEquippedItem(eq_sim.roster[0u], SimCategory::Weapon, WEAPON_BROAD_SWORD) == 0);
        CHECK(CountInventoryItem(eq_sim.inventory, SimCategory::Weapon, WEAPON_BROAD_SWORD) == 1);
    }

    MESSAGE("Equip/Stats/Inventory oracle assertions: ", diff.AssertionCount(),
            ", divergences: ", diff.DivergenceCount());
    INFO(diff.FormatSummary());
    REQUIRE_FALSE(diff.HasDivergence());
    CHECK(diff.AssertionCount() >= 45000u);
}

TEST_CASE("Shop, Master, Level-Up, Dragon Gene & Camp Rest Oracle vs bof3-decomp (0 divergences)") {
    DecompOracle oracle;
    const PrototypeCatalog catalog = BuildCatalogFromCompiledDecompTables();
    const RuleEngine classic_rules(nullptr, RuleLimits::Classic1to1());
    GameStateDiff diff;
    TestPrng prng{};

    // 1. Shop buy/sell + zenny add/spend + discounts (1,000 randomized trials).
    for (u32 i = 0u; i < 1000u; ++i) {
        PartySimulationState sim(PartyLimits::Classic1to1());
        PartyActionContext ctx{.state = &sim, .catalog = &catalog, .rules = &classic_rules};
        sim.field_order = {0u};
        sim.battle_order = {0u};

        const u32 init_z = prng.Range(0u, 9'999'999u);
        const i32 add_z = static_cast<i32>(prng.Range(1u, 500'000u));
        sim.zenny = init_z;
        const auto exp_add = oracle.RunPartyAddZenny(init_z, add_z);
        const auto act_add = GameAction(ctx, AddZennyPayload{.amount = add_z, .skip_earned = false}).Execute();
        diff.ExpectEqualI64(std::format("zenny_add#{}", i), "zenny", exp_add.zenny, sim.zenny);
        diff.ExpectEqualBool(std::format("zenny_add#{}", i), "ok", exp_add.succeeded, act_add.executed);

        const u32 spend_z = prng.Range(1u, 200'000u);
        const u32 z_before = static_cast<u32>(sim.zenny);
        const auto exp_sp = oracle.RunPartySpendZenny(z_before, spend_z);
        const auto act_sp = GameAction(ctx, SpendZennyPayload{.amount = spend_z}).Execute();
        diff.ExpectEqualI64(std::format("zenny_spend#{}", i), "zenny", exp_sp.zenny, sim.zenny);
        diff.ExpectEqualBool(std::format("zenny_spend#{}", i), "ok", exp_sp.succeeded, act_sp.executed);

        // Pick a real stocked item from a real retail shop.
        const u32 shop_id = prng.Range(0u, SHOP_COUNT - 1u);
        const auto& stock_row = g_GameShopStock[shop_id];
        if (stock_row.item_count == 0u) continue;
        const u8 slot_idx = static_cast<u8>(prng.Range(0u, stock_row.item_count - 1u));
        const u8 cat_u8 = stock_row.slots[slot_idx].item_type;
        const u8 item_id = stock_row.slots[slot_idx].item_index;
        if (item_id == 0u || cat_u8 >= 4u) continue;
        const auto cat = static_cast<SimCategory>(cat_u8);

        // Toggle Coupons / Flier randomly.
        if (prng.Chance(35u)) sim.roster[0u].equip.accessories[0u] = ACCESSORY_COUPONS;
        if (prng.Chance(35u)) sim.inventory.vital_items.push_back(VITAL_ITEM_FLIER);

        const u32 disc_pct = sim.ComputeActiveShopDiscountPercent(shop_id);
        const i64 base_price = LookupItemBasePrice(cat, item_id, &catalog);
        const i32 exp_unit_buy = oracle.RunShopApplyPercent(static_cast<i32>(base_price), static_cast<i32>(disc_pct));
        const i64 count = static_cast<i64>(prng.Range(1u, 5u));
        sim.zenny = 500'000;

        GameAction buy_act(ctx,
                           ShopBuyPayload{.shop_id = shop_id, .category = cat, .item_id = item_id, .count = count});
        const ActionValidation bval = buy_act.Query();
        const ActionDelta bdelta = buy_act.Execute();
        diff.ExpectEqualBool(std::format("shop_buy#{}", i), "allowed", true, bval.allowed);
        diff.ExpectEqualBool(std::format("shop_buy#{}", i), "exec", true, bdelta.executed);
        diff.ExpectEqualI64(std::format("shop_buy#{}", i), "zenny_delta", -static_cast<i64>(exp_unit_buy) * count,
                            bdelta.zenny_delta);

        // Sell back if sellable and verify exact Shop_GetSellPrice (including antique shop 50x).
        const bool is_antique = prng.Chance(30u);
        GameAction sell_act(ctx, ShopSellPayload{
                                     .category = cat,
                                     .item_id = item_id,
                                     .count = 1,
                                     .is_antique_shop = is_antique,
                                 });
        const ActionValidation sval = sell_act.Query();
        if (IsItemSellable(cat, item_id, &catalog)) {
            const u32 exp_sell = oracle.RunShopGetSellPrice(cat_u8, item_id, static_cast<u16>(base_price), is_antique);
            const ActionDelta sdelta = sell_act.Execute();
            diff.ExpectEqualBool(std::format("shop_sell#{}", i), "allowed", true, sval.allowed);
            diff.ExpectEqualI64(std::format("shop_sell#{}", i), "zenny_delta", static_cast<i64>(exp_sell),
                                sdelta.zenny_delta);
        } else {
            diff.ExpectEqualBool(std::format("shop_sell#{}", i), "unsellable_rejected", false, sval.allowed);
        }
    }

    // 2. Master enroll + level-up + lesson claims + quit + special unlocks (Bais/Lang/Lee/Wynn).
    {
        PartySimulationState sim(PartyLimits::Classic1to1());
        PartyActionContext ctx{.state = &sim, .catalog = &catalog, .rules = &classic_rules};
        sim.roster[0u].level = 5;
        sim.roster[0u].exp = 1000;
        sim.roster[0u].base_stats.max_hp = 80;
        sim.roster[0u].base_stats.max_ap = 30;
        sim.roster[0u].base_stats.power = 25;
        sim.roster[0u].base_stats.defense = 20;
        sim.roster[0u].base_stats.agility = 18;
        sim.roster[0u].base_stats.intelligence = 15;

        REQUIRE(
            GameAction(ctx, EnrollMasterPayload{.character_slot = 0u, .master_id = MASTER_BUNYAN}).Execute().executed);
        CHECK(sim.roster[0u].master_id == MASTER_BUNYAN);
        CHECK(sim.roster[0u].master_enroll_level == 5);
        CHECK(sim.roster[0u].master_mods.hp == 2);
        CHECK(sim.roster[0u].master_mods.power == 2);

        // Build deterministic 99-row growth table and compare GrantExp level-ups vs compiled Char_ApplyLevelUps.
        std::vector<LevelGrowthEntry> growth(99u);
        for (usize lv = 1u; lv < 99u; ++lv) {
            growth[lv] = LevelGrowthEntry{
                .exp_to_next = static_cast<i64>(100u + lv * 50u),
                .hp = 6,
                .ap = 3,
                .power = 3,
                .defense = 2,
                .agility = 2,
                .intelligence = 4,
                .ability = (lv == 7u) ? static_cast<u32>(ABILITY_HEAL) : 0u,
                .extra_ability = 0u,
            };
        }
        CharacterProgressionState pre_state{
            .level = sim.roster[0u].level,
            .exp = sim.roster[0u].exp + 3000,
            .base_max_hp = sim.roster[0u].base_stats.max_hp,
            .base_max_ap = sim.roster[0u].base_stats.max_ap,
            .base_power = sim.roster[0u].base_stats.power,
            .base_defense = sim.roster[0u].base_stats.defense,
            .base_agility = sim.roster[0u].base_stats.agility,
            .base_intelligence = sim.roster[0u].base_stats.intelligence,
            .master_mods = sim.roster[0u].master_mods,
        };
        const auto exp_lv = oracle.RunCharApplyLevelUps(pre_state, growth);
        const auto lv_delta = GameAction(ctx,
                                         GrantExpPayload{
                                             .character_slot = 0u,
                                             .exp_gain = 3000,
                                             .override_growth = growth,
                                         })
                                  .Execute();
        REQUIRE(lv_delta.executed);
        diff.ExpectEqualI64("master_lv", "level", exp_lv.level, sim.roster[0u].level);
        diff.ExpectEqualI64("master_lv", "base_hp", exp_lv.base_max_hp, sim.roster[0u].base_stats.max_hp);
        diff.ExpectEqualI64("master_lv", "base_ap", exp_lv.base_max_ap, sim.roster[0u].base_stats.max_ap);
        diff.ExpectEqualI64("master_lv", "base_pwr", exp_lv.base_power, sim.roster[0u].base_stats.power);
        diff.ExpectEqualI64("master_lv", "base_def", exp_lv.base_defense, sim.roster[0u].base_stats.defense);
        diff.ExpectEqualI64("master_lv", "base_agl", exp_lv.base_agility, sim.roster[0u].base_stats.agility);
        diff.ExpectEqualI64("master_lv", "base_int", exp_lv.base_intelligence, sim.roster[0u].base_stats.intelligence);

        // Claim Bunyan lessons (Risky Blow at +2, Focus at +5).
        const auto lesson = GameAction(ctx,
                                       ClaimMasterLessonsPayload{
                                           .character_slot = 0u,
                                           .master_id = MASTER_BUNYAN,
                                           .teach_all_available = true,
                                       })
                                .Execute();
        REQUIRE(lesson.executed);
        CHECK(sim.HasLearnedAbility(ABILITY_RISKY_BLOW));

        // Quit Bunyan, enroll Lang, level +3, verify Cupid's Lyre reward & flag 0x6C.
        REQUIRE(GameAction(ctx, QuitMasterPayload{.character_slot = 0u}).Execute().executed);
        CHECK(sim.roster[0u].master_id == kNoMaster);
        REQUIRE(
            GameAction(ctx, EnrollMasterPayload{.character_slot = 0u, .master_id = MASTER_LANG}).Execute().executed);
        sim.roster[0u].level += 3;
        REQUIRE(GameAction(ctx, ClaimMasterLessonsPayload{.character_slot = 0u, .master_id = MASTER_LANG})
                    .Execute()
                    .executed);
        CHECK(sim.TestEventFlag(kLangLyreEventFlag));
        CHECK(CountInventoryItem(sim.inventory, SimCategory::Accessory, kAccessoryCupidsLyreId) == 1);
    }

    // 3. Dragon Gene unlocking & splice integration.
    {
        PartySimulationState sim(PartyLimits::Classic1to1());
        PartyActionContext ctx{.state = &sim, .catalog = &catalog};
        for (u32 g : {static_cast<u32>(kGeneFlame), static_cast<u32>(kGeneFrost), static_cast<u32>(kGeneThunder)}) {
            GameAction u(
                ctx, UnlockDragonGenePayload{.gene_id = g, .combo_slot = g, .combo_value = static_cast<u8>(g + 1u)});
            REQUIRE(u.Query().allowed);
            REQUIRE(u.Execute().executed);
            CHECK(sim.HasUnlockedGene(g));
            CHECK(sim.recorded_gene_combos[g] == static_cast<u8>(g + 1u));
        }
        // Duplicate unlock without combo_slot rejects cleanly.
        CHECK_FALSE(GameAction(ctx, UnlockDragonGenePayload{.gene_id = kGeneFlame}).Query().allowed);
    }

    // 4. CampRest vs compiled Shop_RestoreParty(0) and Shop_RestoreParty(1).
    for (const bool is_inn : {false, true}) {
        oracle.ResetState();
        std::memset(&g_SaveData, 0, sizeof(g_SaveData));
        PartySimulationState sim(PartyLimits::Classic1to1());
        PartyActionContext ctx{.state = &sim, .catalog = &catalog};

        for (u32 c = 0u; c < CHAR_INDEX_COUNT; ++c) {
            auto& r = sim.roster[c];
            r.base_stats.max_hp = 200 + static_cast<i64>(c * 25u);
            r.base_stats.max_ap = 80 + static_cast<i64>(c * 10u);
            r.base_stats.willpower = 55u;
            r.derived_stats = r.base_stats;
            r.hp = 12;
            r.ap = 3;
            r.willpower = 20u;
            r.fatigue = 4u;
            r.inoculations = 0x15u;
            r.status = static_cast<u16>(kStatusPoisoned | kStatusConfused | kStatusLowHp);
            SyncCharacterToDecomp(r, g_SaveData.characters[c]);
        }
        // Arm Fahl met + not apprenticed + streak 12 -> should reset to 0 on rest.
        g_SaveData.masters_met[0] = 1u << 4u;
        g_SaveData.masters_apprenticed[0] = 0u;
        g_SaveData.master_battle_streak = 12u;
        sim.masters_met[0u] = 1u << 4u;
        sim.masters_apprenticed[0u] = 0u;
        sim.master_battle_streak = 12u;

        Shop_RestoreParty(is_inn ? 1 : 0);
        REQUIRE(GameAction(ctx, CampRestPayload{.is_inn = is_inn, .desert_camp = false, .enforce_camp_once_flag = true})
                    .Execute()
                    .executed);

        const Str tag = is_inn ? "inn_rest" : "camp_rest";
        diff.ExpectEqualI64(tag, "fahl_streak", g_SaveData.master_battle_streak, sim.master_battle_streak);
        for (u32 c = 0u; c < CHAR_INDEX_COUNT; ++c) {
            const auto& exp_c = g_SaveData.characters[c];
            const auto& act_c = sim.roster[c];
            diff.ExpectEqualI64(tag, std::format("c{}_hp", c), exp_c.hp, act_c.hp);
            diff.ExpectEqualI64(tag, std::format("c{}_ap", c), exp_c.ap, act_c.ap);
            diff.ExpectEqualI64(tag, std::format("c{}_fatigue", c), exp_c.fatigue, act_c.fatigue);
            diff.ExpectEqualI64(tag, std::format("c{}_status", c), exp_c.status, act_c.status);
            diff.ExpectEqualI64(tag, std::format("c{}_willpower", c), exp_c.willpower, act_c.willpower);
            diff.ExpectEqualI64(tag, std::format("c{}_inoc", c), exp_c.inoculations, act_c.inoculations);
        }
        if (!is_inn) {
            // Second camp rest in same visit is rejected by enforce_camp_once_flag.
            CHECK_FALSE(
                GameAction(ctx, CampRestPayload{.is_inn = false, .enforce_camp_once_flag = true}).Query().allowed);
        }
    }

    MESSAGE("Shop/Master/Gene/Camp oracle assertions: ", diff.AssertionCount(),
            ", divergences: ", diff.DivergenceCount());
    INFO(diff.FormatSummary());
    REQUIRE_FALSE(diff.HasDivergence());
    CHECK(diff.AssertionCount() >= 6000u);
}

TEST_CASE("Save/Load .mcr Round-Trip Oracle vs SAVE_BuildSlotImage + bof3::formats::memcard (0 divergences)") {
    DecompOracle oracle;
    const PrototypeCatalog catalog = BuildCatalogFromCompiledDecompTables();
    GameStateDiff diff;

    // Construct a rich Classic1to1 PartySimulationState and mirror into g_SaveData.
    PartySimulationState orig(PartyLimits::Classic1to1());
    orig.area_id = AREA_ID_WYNDIA_LOWER;
    orig.entry_x_fixed = 24u << 16u;
    orig.entry_y_fixed = 19u << 16u;
    orig.entry_facing = 3u;
    orig.window_style = 2u;
    orig.window_clut = 1u;
    orig.play_hours = 14u;
    orig.play_minutes = 37u;
    orig.play_seconds = 52u;
    orig.play_frames = 12u;
    orig.zenny = 123'456;
    orig.total_zenny_earned = 987'654;
    orig.battle_count = 42u;
    orig.chests_opened = 19u;
    orig.search_spots_found = 7u;
    orig.fishing_sessions = 5u;
    orig.formation = 2u;
    orig.field_order = {0u, 1u, 2u};
    orig.battle_order = {2u, 0u, 1u};
    orig.unlocked_genes_mask = (u64{1u} << kGeneFlame) | (u64{1u} << kGeneInfinity);
    orig.recorded_gene_combos[0u] = 0x12u;
    orig.masters_met[0u] = 0x07u;
    orig.masters_apprenticed[0u] = 0x03u;
    orig.master_battle_streak = 9u;
    orig.SetEventFlag(kSummaryEventFlag);
    orig.script_vars = {1u, 2u, 3u, 4u};

    orig.roster[0u].name = "Ryu";
    orig.roster[0u].character_id = 0u;
    orig.roster[0u].level = 27;
    orig.roster[0u].exp = 54321;
    orig.roster[0u].party_flags = kPartyFlagJoined;
    orig.roster[0u].equip.weapon = WEAPON_BROAD_SWORD;
    orig.roster[0u].equip.armor = ARMOR_BREASTPLATE;
    orig.roster[0u].equip.accessories = {ACCESSORY_SPEED_BOOTS, ACCESSORY_COUPONS};
    orig.roster[0u].base_stats.max_hp = 240;
    orig.roster[0u].base_stats.max_ap = 95;
    orig.roster[0u].base_stats.power = 64;
    orig.roster[0u].base_stats.defense = 51;
    orig.roster[0u].base_stats.agility = 48;
    orig.roster[0u].base_stats.intelligence = 39;
    orig.roster[0u].master_id = MASTER_BUNYAN;
    orig.roster[0u].master_enroll_level = 20;
    orig.roster[0u].master_mods = {.hp = 2, .ap = -2, .power = 2, .defense = 1, .agility = 0, .intelligence = -3};
    RebuildCharacterStats(orig.roster[0u], &catalog, orig.limits, orig.char_stat_bonuses);
    orig.roster[0u].hp = 210;
    orig.roster[0u].ap = 88;
    orig.roster[0u].abilities.healing = {ABILITY_HEAL};
    orig.roster[0u].abilities.skill = {ABILITY_RISKY_BLOW, ABILITY_FOCUS};

    orig.inventory.categories[0u] = {{ITEM_HEALING_HERB, 15}, {ITEM_WISDOM_SEED, 4}};
    orig.inventory.categories[1u] = {{WEAPON_FLARE_SWORD, 1}};
    orig.inventory.vital_items = {VITAL_ITEM_FLIER, VITAL_ITEM_SEA_CHARTS};
    orig.inventory.ability_stock = {ABILITY_STEAL, ABILITY_MEDITATION};

    // Project to 0x10B0 retail SaveData image.
    SaveBlockImage img{};
    ProjectToSaveImage(orig, img);
    REQUIRE(VerifyRetailSaveChecksum(img.retail_block));
    CHECK(img.extended_sidecar.empty());

    // Copy retail_block into g_SaveData, run compiled bof3-decomp SAVE_BuildSlotImage(), and compare!
    oracle.ResetState();
    std::memcpy(&g_SaveData, img.retail_block.data(), sizeof(SaveData));
    g_GameArea.area_id = static_cast<u16>(orig.area_id);
    g_Game.members[0].pos.x.fixed = static_cast<s32>(orig.entry_x_fixed);
    g_Game.members[0].pos.y.fixed = static_cast<s32>(orig.entry_y_fixed);
    g_Game.members[0].facing = orig.entry_facing;
    for (usize i = 0u; i < 4u; ++i) g_ScriptVars[i] = orig.script_vars[i];
    g_Game.flags = orig.game_flags;

    SAVE_BuildSlotImage();
    const auto* decomp_img = reinterpret_cast<const u8*>(&SAVE_IMAGE);
    const u16 decomp_sum = SAVE_IMAGE.checksum;
    diff.ExpectEqualI64("save_oracle", "checksum", decomp_sum, img.checksum);
    for (usize b = 0u; b < kRetailSaveBlockSize; ++b) {
        diff.ExpectEqualI64("save_bytes", std::format("off_0x{:04X}", b), decomp_img[b], img.retail_block[b]);
    }
    diff.ExpectEqualI64("save_oracle", "zenny", SAVE_IMAGE.zenny, orig.zenny);
    diff.ExpectEqualI64("save_oracle", "summary_level", SAVE_IMAGE.summary.level, orig.roster[0u].level);
    diff.ExpectEqualI64("save_oracle", "summary_exp", SAVE_IMAGE.summary.exp, orig.roster[0u].exp);
    diff.ExpectEqualI64("save_oracle", "summary_event", SAVE_IMAGE.summary.event_flag, 1);
    for (usize i = 0u; i < 3u; ++i) {
        diff.ExpectEqualI64("save_oracle", std::format("summary_order[{}]", i), SAVE_IMAGE.summary.party_order[i],
                            orig.field_order[i]);
    }
    diff.ExpectEqualBool("save_oracle", "decomp_checksum_valid", true,
                         VerifyRetailSaveChecksum(Span<const u8>{decomp_img, kRetailSaveBlockSize}));

    // Full .mcr 128 KiB Memory Card round-trip via bof3::assets::formats::memcard.
    const std::vector<u8> packed = PackMemcardFileFrame(img, "BOF3-01");
    REQUIRE(packed.size() == bof3::assets::formats::kMemcardBlockSize);

    std::vector<byte> mcr = bof3::assets::formats::MakeBlankMemcard();
    REQUIRE(bof3::assets::formats::ValidateMemcard(mcr));

    std::vector<byte> payload_bytes(packed.size());
    std::memcpy(payload_bytes.data(), packed.data(), packed.size());
    constexpr u32 kSlot = 1u;
    bof3::assets::formats::WriteMemcardSlot(mcr, kSlot, "BASLUS-00422BOF30", payload_bytes);
    REQUIRE(bof3::assets::formats::ValidateMemcard(mcr));

    const auto loaded_entry = bof3::assets::formats::ReadMemcardSlot(mcr, kSlot);
    REQUIRE(loaded_entry.info.occupied);
    REQUIRE(loaded_entry.info.filename == "BASLUS-00422BOF30");
    REQUIRE(loaded_entry.data.size() == packed.size());
    std::vector<u8> unpacked_raw(loaded_entry.data.size());
    std::memcpy(unpacked_raw.data(), loaded_entry.data.data(), loaded_entry.data.size());

    auto unpacked = UnpackMemcardFileFrame(unpacked_raw);
    REQUIRE(unpacked.has_value());

    PartySimulationState restored(PartyLimits::Classic1to1());
    auto ok = RestoreFromSaveImage(*unpacked, restored, &catalog);
    REQUIRE(ok.has_value());

    diff.ExpectEqualI64("mcr_rt", "zenny", orig.zenny, restored.zenny);
    diff.ExpectEqualI64("mcr_rt", "area_id", orig.area_id, restored.area_id);
    diff.ExpectEqualI64("mcr_rt", "play_hours", orig.play_hours, restored.play_hours);
    diff.ExpectEqualI64("mcr_rt", "play_minutes", orig.play_minutes, restored.play_minutes);
    diff.ExpectEqualI64("mcr_rt", "formation", orig.formation, restored.formation);
    diff.ExpectEqualI64("mcr_rt", "field_size", static_cast<i64>(orig.field_order.size()),
                        static_cast<i64>(restored.field_order.size()));
    diff.ExpectEqualI64("mcr_rt", "ryu_level", orig.roster[0u].level, restored.roster[0u].level);
    diff.ExpectEqualI64("mcr_rt", "ryu_exp", orig.roster[0u].exp, restored.roster[0u].exp);
    diff.ExpectEqualI64("mcr_rt", "ryu_power", orig.roster[0u].derived_stats.power,
                        restored.roster[0u].derived_stats.power);
    diff.ExpectEqualI64("mcr_rt", "herb_count", 15,
                        CountInventoryItem(restored.inventory, SimCategory::Item, ITEM_HEALING_HERB));
    diff.ExpectEqualBool("mcr_rt", "has_flier", true, restored.HasVitalItem(VITAL_ITEM_FLIER));
    diff.ExpectEqualBool("mcr_rt", "has_infinity_gene", true, restored.HasUnlockedGene(kGeneInfinity));

    // Corrupt a byte in the frame and verify UnpackMemcardFileFrame rejects bad checksum.
    unpacked_raw[kRetailSaveHeaderSize + 0x678u] ^= 0xFFu;
    CHECK_FALSE(UnpackMemcardFileFrame(unpacked_raw).has_value());

    MESSAGE("Save/Load .mcr oracle assertions: ", diff.AssertionCount(), ", divergences: ", diff.DivergenceCount());
    INFO(diff.FormatSummary());
    REQUIRE_FALSE(diff.HasDivergence());
    CHECK(diff.AssertionCount() >= 4000u);
}

TEST_CASE("World Map, Boat, Encounter Counter, Flags, Phase Stack & i18n Dialogue Oracle (0 divergences)") {
    DecompOracle oracle;
    GameStateDiff diff;
    TestPrng prng{};

    // 1. WorldMap_FindRegion across all area IDs 0..200 vs compiled bof3-decomp.
    for (u32 area = 0u; area <= 200u; ++area) {
        g_GameArea.area_id = static_cast<u16>(area);
        diff.ExpectEqualI64("world_region", std::format("area_{}", area), WorldMap_FindRegion(),
                            FindWorldMapRegion(area));
    }

    // 2. Verify compiled camp destinations, battlefields, and encounter threshold table 1:1.
    for (usize i = 0u; i < kWorldMapDestinationCount; ++i) {
        const u16 area = g_WorldMapDestinations[i].world_area_id;
        const auto dest = FindWorldMapCampDestination(area);
        REQUIRE(dest.has_value());
        diff.ExpectEqualI64("camp_dest", std::format("area_{}_camp", area), g_WorldMapDestinations[i].camp_area_id,
                            dest->camp_area_id);
        diff.ExpectEqualI64("camp_dest", std::format("area_{}_x", area), g_WorldMapDestinations[i].spawn.x,
                            dest->spawn_x);
        diff.ExpectEqualI64("camp_dest", std::format("area_{}_y", area), g_WorldMapDestinations[i].spawn.y,
                            dest->spawn_y);

        const auto bf = FindWorldMapBattlefield(g_WorldMapBattlefields.entries[i].world_area_id);
        REQUIRE(bf.has_value());
        diff.ExpectEqualI64("bf_link", std::format("row_{}", i), g_WorldMapBattlefields.entries[i].battlefield_area_id,
                            *bf);
    }
    for (usize i = 0u; i < kEncounterThresholdTableSize; ++i) {
        diff.ExpectEqualI64("enc_table", std::format("slot_{}", i), s_EncounterStepThresholds[i],
                            kEncounterStepThresholds[i]);
    }

    // 3. Randomized Area_EncounterRollThreshold vs compiled bof3-decomp (3,000 trials).
    EncounterZone* const world_zone = &g_EncounterZones[AREA_ID_YRAAL_WORLD_MAP][0];
    const u8 saved_zone_rate = world_zone->rate;
    const s32 zone_x = static_cast<s32>(world_zone->min.x) << 16;
    const s32 zone_y = static_cast<s32>(world_zone->min.y) << 16;

    for (u32 i = 0u; i < 3000u; ++i) {
        const u32 seed = static_cast<u32>(prng.NextU64());
        const u8 rate = static_cast<u8>(prng.Range(0u, 7u));
        const bool keep_armed = prng.Chance(40u);
        const u16 init_thresh = static_cast<u16>(prng.Range(0u, 200u));
        const bool disabled = prng.Chance(10u);
        const bool holy_mantle = prng.Chance(30u);
        const bool bell_collar = prng.Chance(30u);

        std::memset(&g_SaveData, 0, sizeof(g_SaveData));
        std::memset(&g_Game, 0, sizeof(g_Game));
        std::memset(g_SaveData.party.order, 0xFF, sizeof(g_SaveData.party.order));
        g_SaveData.party.order[PARTY_ORDER_FIELD][0] = 0u;
        g_Game.party_size = 1u;
        g_Game.members[0].character_index = 0u;
        g_Game.members[0].pos.x.fixed = zone_x;
        g_Game.members[0].pos.y.fixed = zone_y;
        g_SaveData.characters[0].equip.accessories[0] =
            holy_mantle ? static_cast<u8>(ACCESSORY_HOLY_MANTLE) : static_cast<u8>(0u);
        g_SaveData.characters[0].equip.accessories[1] =
            bell_collar ? static_cast<u8>(ACCESSORY_BELL_COLLAR) : static_cast<u8>(0u);
        g_GameArea.area_id = AREA_ID_YRAAL_WORLD_MAP;
        g_Game.flags = disabled ? 0x20u : 0u;
        g_EncounterStepThreshold = init_thresh;
        world_zone->rate = rate;

        oracle.SeedRng(seed);
        Area_EncounterRollThreshold(keep_armed ? 1u : 0u);
        const u16 exp_thresh = g_EncounterStepThreshold;

        DeterministicRng rng{seed};
        const u16 act_thresh =
            RollEncounterThreshold(rate, keep_armed, init_thresh, disabled, holy_mantle, bell_collar, rng);
        diff.ExpectEqualI64(std::format("enc_roll#{}", i), "threshold", exp_thresh, act_thresh);
    }
    world_zone->rate = saved_zone_rate;

    // 4. Scenario & Event Flags bit-for-bit oracle vs SYS_SetFlag / ClearFlag / TestFlag / ToggleFlag (2,000 ops).
    WorldFlagStore flags{};
    std::array<u8, kEventFlagBytes> decomp_event_bits{};
    std::array<std::array<u8, kScenarioFlagRowBytes>, kScenarioCount> decomp_scene_bits{};
    for (u32 i = 0u; i < 2000u; ++i) {
        const u32 bit = prng.Range(0u, 255u);
        const u8 scen = static_cast<u8>(prng.Range(0u, 19u));
        const u32 scen_bit = prng.Range(0u, 63u);
        const u32 op = prng.Range(0u, 2u);
        if (op == 0u) {
            SYS_SetFlag(decomp_event_bits.data(), bit);
            flags.SetEventFlag(bit);
            SYS_SetFlag(decomp_scene_bits[scen].data(), scen_bit);
            flags.SetScenarioFlag(scen, scen_bit);
        } else if (op == 1u) {
            SYS_ClearFlag(decomp_event_bits.data(), bit);
            flags.ClearEventFlag(bit);
            SYS_ClearFlag(decomp_scene_bits[scen].data(), scen_bit);
            flags.ClearScenarioFlag(scen, scen_bit);
        } else {
            SYS_ToggleFlag(decomp_event_bits.data(), static_cast<u8>(bit));
            flags.ToggleEventFlag(static_cast<u8>(bit));
            SYS_ToggleFlag(decomp_scene_bits[scen].data(), static_cast<u8>(scen_bit));
            flags.ToggleScenarioFlag(scen, static_cast<u8>(scen_bit));
        }
        diff.ExpectEqualBool(std::format("ev_flag#{}", i), "test",
                             SYS_TestFlag(decomp_event_bits.data(), static_cast<s32>(bit)) != 0,
                             flags.TestEventFlag(bit));
        diff.ExpectEqualBool(std::format("sc_flag#{}", i), "test",
                             SYS_TestFlag(decomp_scene_bits[scen].data(), static_cast<s32>(scen_bit)) != 0,
                             flags.TestScenarioFlag(scen, scen_bit));
    }
    flags.SetChestFlag(17u);
    CHECK(flags.TestChestFlag(17u));
    flags.SetSearchSpotFlag(29u);
    CHECK(flags.TestSearchSpotFlag(29u));

    // 5. Pushdown PhaseStack validation across all 11 GamePhases.
    PhaseStack phases(GamePhase::Title, 0u);
    CHECK(GamePhaseName(GamePhase::Title) == "Title");
    CHECK(GamePhaseName(GamePhase::WorldMap) == "WorldMap");
    CHECK(GamePhaseName(GamePhase::FairyVillage) == "FairyVillage");
    CHECK(GamePhaseName(GamePhase::Ending) == "Ending");
    CHECK_FALSE(phases.Query({.op = PhaseTransitionOp::Pop}).allowed);
    CHECK(phases.Query({.op = PhaseTransitionOp::Pop}).reason == PhaseRejectReason::CannotPopRoot);
    CHECK_FALSE(phases.Query({.op = PhaseTransitionOp::Push, .target_phase = GamePhase::Battle}).allowed);

    REQUIRE(phases.Execute({.op = PhaseTransitionOp::Replace, .target_phase = GamePhase::WorldMap, .context_id = 16u})
                .executed);
    CHECK(phases.Current() == GamePhase::WorldMap);
    REQUIRE(
        phases.Execute({.op = PhaseTransitionOp::Push, .target_phase = GamePhase::Camp, .context_id = 90u}).executed);
    REQUIRE(
        phases.Execute({.op = PhaseTransitionOp::Push, .target_phase = GamePhase::Shop, .context_id = 1u}).executed);
    REQUIRE(phases.Execute({.op = PhaseTransitionOp::Push, .target_phase = GamePhase::Dialogue, .context_id = 5u})
                .executed);
    CHECK(phases.Depth() == 4u);
    CHECK(phases.Contains(GamePhase::Camp));
    // Duplicate overlay rejected without mutating stack.
    CHECK_FALSE(phases.Execute({.op = PhaseTransitionOp::Push, .target_phase = GamePhase::Dialogue}).executed);
    CHECK(phases.Depth() == 4u);
    REQUIRE(phases.Execute({.op = PhaseTransitionOp::Pop}).executed);
    REQUIRE(phases.Execute({.op = PhaseTransitionOp::Pop}).executed);
    REQUIRE(phases.Execute({.op = PhaseTransitionOp::Pop}).executed);
    CHECK(phases.Current() == GamePhase::WorldMap);

    // Exercise Fishing, FairyVillage, Cutscene, Ending, and return to Title.
    REQUIRE(phases.Execute({.op = PhaseTransitionOp::Push, .target_phase = GamePhase::Fishing, .context_id = 30u})
                .executed);
    REQUIRE(phases.Execute({.op = PhaseTransitionOp::Pop}).executed);
    REQUIRE(phases.Execute({.op = PhaseTransitionOp::Push, .target_phase = GamePhase::FairyVillage, .context_id = 175u})
                .executed);
    REQUIRE(phases.Execute({.op = PhaseTransitionOp::Pop}).executed);
    REQUIRE(phases.Execute({.op = PhaseTransitionOp::Replace, .target_phase = GamePhase::Field, .context_id = 174u})
                .executed);
    REQUIRE(phases.Execute({.op = PhaseTransitionOp::Push, .target_phase = GamePhase::Cutscene, .context_id = 15u})
                .executed);
    REQUIRE(phases.Execute({.op = PhaseTransitionOp::Replace, .target_phase = GamePhase::Ending, .context_id = 199u})
                .executed);
    REQUIRE(phases.Execute({.op = PhaseTransitionOp::Replace, .target_phase = GamePhase::Title, .context_id = 0u})
                .executed);
    phases.Reset(GamePhase::WorldMap, 16u);

    // 6. WorldNavigator: stepping, landmarks, area exit trigger, camp enter/leave, boat voyage, compass & desert.
    WorldNavState nav_init{};
    nav_init.current_area_id = AREA_ID_YRAAL_WORLD_MAP;
    nav_init.SetCell(20, 20);
    WorldNavigator nav(nav_init);
    nav.SetEncounterZones({EncounterZoneSpec{.min_x = 0u, .min_y = 0u, .max_x = 100u, .max_y = 100u, .rate = 6u}});
    nav.SetLandmarks(
        {WorldMapLandmark{.x = 21, .y = 20, .target_area_id = AREA_ID_FISHING_YRAAL, .is_fishing_spot = true}});
    nav.SetExitTriggers({AreaExitTrigger{
        .min_x = 25,
        .min_y = 20,
        .max_x = 25,
        .max_y = 20,
        .target_area_id = AREA_ID_MCNEIL,
        .dest_x = 4,
        .dest_y = 8,
        .dest_facing = 2u,
        .requires_confirm = true,
    }});
    nav.SetBoatRoutes({BoatRouteSpec{
        .route_id = 1u,
        .destination_area_id = AREA_ID_KOMBINAT_ARRIVAL,
        .dock_x = 12,
        .dock_y = 14,
        .arrival_facing = 5u,
        .voyage_steps = 4u,
        .ocean_encounter_rate = 0u,
        .requires_sea_charts = true,
    }});

    DeterministicRng nav_rng{0x12345678u};
    nav.RearmEncounterThreshold(false, false, false, nav_rng);
    CHECK(nav.State().encounter_threshold >= 8u);
    nav.CycleWorldBanner();
    CHECK(nav.State().world_banner_state == 1u);

    // Step onto landmark and keep walking until a random encounter triggers.
    const auto s1 = nav.StepWorld(1, 0, 4u, false, false, false, nav_rng, &phases);
    CHECK(s1.moved);
    CHECK(s1.standing_landmark.has_value());
    CHECK(s1.standing_landmark->target_area_id == AREA_ID_FISHING_YRAAL);

    bool triggered_battle = false;
    for (u32 step = 0u; step < 30u && !triggered_battle; ++step) {
        const auto sr = nav.StepWorld(0, 1, 4u, false, false, false, nav_rng, &phases);
        if (sr.encounter_triggered) {
            triggered_battle = true;
            CHECK(sr.battlefield_area_id == AREA_ID_YRAAL_BATTLEFIELD);
            CHECK(phases.Current() == GamePhase::Battle);
            REQUIRE(phases.Execute({.op = PhaseTransitionOp::Pop}).executed);
        }
    }
    CHECK(triggered_battle);

    // Enter & leave camp from WorldMap (verifying ReturnPoint and phase stack sync).
    const auto camp_in = nav.EnterCamp(false, nav_rng, &phases);
    REQUIRE(camp_in.allowed);
    CHECK(camp_in.destination_area_id == AREA_ID_CAMP_ANGEL_TOWER);
    CHECK(phases.Current() == GamePhase::Camp);
    CHECK(nav.State().return_point.pending);
    const auto camp_out = nav.LeaveCamp(&phases);
    REQUIRE(camp_out.allowed);
    CHECK(camp_out.destination_area_id == AREA_ID_YRAAL_WORLD_MAP);
    CHECK(phases.Current() == GamePhase::WorldMap);

    // Boat boarding requires boat_unlocked + sea_charts.
    CHECK_FALSE(nav.BoardBoat(1u, false));
    nav.State().boat_unlocked = true;
    CHECK_FALSE(nav.BoardBoat(1u, false));
    nav.State().has_sea_charts = true;
    REQUIRE(nav.BoardBoat(1u, true));
    CHECK(nav.State().compass_heading == 0);
    nav.TurnCompass(2);
    CHECK(nav.State().compass_heading == 512);
    bool arrived = false;
    for (u32 v = 0u; v < 4u; ++v) {
        const auto bstep = nav.StepBoatVoyage(false, false, nav_rng, &phases);
        if (bstep.boat_arrived) arrived = true;
    }
    CHECK(arrived);
    CHECK(nav.State().current_area_id == AREA_ID_KOMBINAT_ARRIVAL);
    CHECK(nav.State().travel_mode == TravelMode::OnFoot);

    // Desert crossing clock, dawn water bonus + daytime drain, wrap, compass, Manmo trigger.
    REQUIRE(nav.EnterArea(kDesertAreaId, 23, 17, 0u, nullptr, &phases));
    nav.State().encounter_threshold = 200u;
    const auto dstep = nav.StepDesert(0x1E0u, nav_rng, &phases);
    CHECK(dstep.moved);
    CHECK(nav.State().desert.manmo_triggered);
    // Crossing dawn gives +8 water bonus then -3 daytime drain (240 + 8 - 3 = 245).
    CHECK(nav.State().desert.water_reserve == 245u);
    (void)nav.StepDesert(0x10u, nav_rng, &phases);
    (void)nav.StepDesert(0x10u, nav_rng, &phases);
    CHECK(nav.State().desert.water_reserve == 239u);

    // 7. DialogueStepper + engine/core/i18n/LocalizationCatalog + strict --vanilla bypass.
    ::core::i18n::LocalizationCatalog i18n_cat;
    REQUIRE(i18n_cat.SetActiveLocaleTag("pt-BR"));
    const StrView toml = R"(
version = 1

[strings]
"game.text.dialogue.bin_world00_area003_emi.7" = "Ola ${hero}!{WAIT}{PAGE}Escolha o caminho."
"game.text.dialogue.bin_world00_area003_emi.7.choice_0" = "Seguir"
"game.text.dialogue.bin_world00_area003_emi.7.choice_1" = "Ficar"
)";
    REQUIRE(i18n_cat.RegisterLocaleToml(*::core::i18n::LocaleId::Parse("pt-BR"), toml).has_value());

    DialoguePrototype dproto{};
    dproto.id = "dlg_area003_7";
    dproto.area_path = "BIN/WORLD00/AREA003.EMI";
    dproto.message_slot = 7u;
    dproto.text = "Hello {char}!{WAIT}\fChoose your path.";
    dproto.choices = {"Go", "Stay"};

    const std::array<::core::i18n::FormatArg, 1u> args{{::core::i18n::FormatArg::String("hero", "Ryu")}};

    // Enhanced localized mode.
    DialogueStepper stepper(DialogueStepperConfig{.vanilla_bypass = false, .clusters_per_tick = 4u});
    stepper.AttachCatalog(&i18n_cat);
    stepper.SetViewportWidth(320);
    stepper.SetClustersPerTick(4u);
    REQUIRE(stepper.Start(dproto, args));
    CHECK(stepper.State().translated);
    CHECK(stepper.CurrentPageFullText() == "Ola Ryu!{WAIT}");
    CHECK(stepper.CurrentPageFitsBox());
    stepper.Tick(1u);
    CHECK(stepper.VisiblePageText() == "Ola ");
    stepper.Confirm(); // Finish page 0 immediately.
    CHECK(stepper.State().mode == DialogueStepMode::WaitingPage);
    stepper.Confirm(); // Advance to page 1.
    stepper.Confirm(); // Finish page 1 -> WaitingChoice.
    CHECK(stepper.State().mode == DialogueStepMode::WaitingChoice);
    CHECK(stepper.State().choices[0u] == "Seguir");
    REQUIRE(stepper.SelectChoice(1u));
    stepper.Confirm();
    CHECK(stepper.State().mode == DialogueStepMode::Finished);
    CHECK(stepper.State().selected_choice == 1);

    REQUIRE(i18n_cat
                .ApplyModToml(R"(version = 1
[game.dialogue.area003]
8 = "Nova{NEWLINE}linha{PAGE}Fim{END}"
)")
                .has_value());
    DialoguePrototype imported{
        .id = "dlg_area003_8", .area_path = dproto.area_path, .message_slot = 8u, .text = "First\fLast"};
    REQUIRE(stepper.Start(imported));
    CHECK(stepper.State().translated);
    CHECK(stepper.CurrentPageFullText() == "Nova\nlinha");
    stepper.Confirm();
    stepper.Confirm();
    CHECK(stepper.CurrentPageFullText() == "Fim");
    imported.text = "Short";
    REQUIRE(stepper.Start(imported));
    CHECK_FALSE(stepper.State().translated);
    CHECK(stepper.CurrentPageFullText() == imported.text);

    // Strict --vanilla bypass preserves retail text & choices byte-for-byte verbatim.
    stepper.SetVanillaBypass(true);
    CHECK(stepper.IsVanillaBypass());
    REQUIRE(stepper.Start(dproto, args));
    CHECK_FALSE(stepper.State().translated);
    CHECK(stepper.CurrentPageFullText() == "Hello {char}!{WAIT}");
    CHECK(stepper.State().choices[0u] == "Go");
    CHECK(stepper.State().choices[1u] == "Stay");

    MESSAGE("World/Boat/Encounter/Flags/Phase/i18n oracle assertions: ", diff.AssertionCount(),
            ", divergences: ", diff.DivergenceCount());
    INFO(diff.FormatSummary());
    REQUIRE_FALSE(diff.HasDivergence());
    CHECK(diff.AssertionCount() >= 7000u);
}

TEST_CASE("UnlockedModern 64-bit Uncapped Party/Stack/Zenny/Level/Accessory & .mcr Sidecar Round-Trip") {
    const PrototypeCatalog catalog = BuildCatalogFromCompiledDecompTables();
    const RuleEngine modern_rules(nullptr, RuleLimits::UnlockedModern());
    PartySimulationState sim(PartyLimits::UnlockedModern());
    PartyActionContext ctx{.state = &sim, .catalog = &catalog, .rules = &modern_rules};

    // 1. Party > 3 (6 active members simultaneously).
    for (u32 cid = 0u; cid < 6u; ++cid) {
        GameAction join(ctx, JoinPartyPayload{.character_id = cid});
        REQUIRE(join.Query().allowed);
        REQUIRE(join.Execute().executed);
    }
    CHECK(sim.field_order.size() == 6u);
    CHECK(sim.battle_order.size() == 6u);

    // 2. Stack > 99 (500,250 Healing Herbs in a single stack).
    REQUIRE(GameAction(ctx, AddItemPayload{.category = SimCategory::Item, .item_id = ITEM_HEALING_HERB, .count = 250})
                .Execute()
                .executed);
    REQUIRE(
        GameAction(ctx, AddItemPayload{.category = SimCategory::Item, .item_id = ITEM_HEALING_HERB, .count = 500'000})
            .Execute()
            .executed);
    CHECK(CountInventoryItem(sim.inventory, SimCategory::Item, ITEM_HEALING_HERB) == 500'250);

    // 3. Zenny > 9,999,999 (50,000,000,000 zenny).
    constexpr i64 kFiftyBillion = 50'000'000'000LL;
    REQUIRE(GameAction(ctx, AddZennyPayload{.amount = kFiftyBillion}).Execute().executed);
    CHECK(sim.zenny == kFiftyBillion);

    // 4. Level > 99 (Level 150 with uncapped stats > 999).
    std::vector<LevelGrowthEntry> growth150(150u);
    for (usize lv = 1u; lv < 150u; ++lv) {
        growth150[lv] = LevelGrowthEntry{
            .exp_to_next = 1000,
            .hp = 20,
            .ap = 12,
            .power = 10,
            .defense = 9,
            .agility = 8,
            .intelligence = 11,
        };
    }
    const auto lv_delta = GameAction(ctx,
                                     GrantExpPayload{
                                         .character_slot = 0u,
                                         .exp_gain = 200'000,
                                         .override_growth = growth150,
                                     })
                              .Execute();
    REQUIRE(lv_delta.executed);
    CHECK(sim.roster[0u].level == 150);
    CHECK(sim.roster[0u].base_stats.max_hp > 2000);
    CHECK(sim.roster[0u].base_stats.power > 1400);

    // 5. >2 Accessories equipped simultaneously (slots 4, 5, 6, 7).
    REQUIRE(
        GameAction(ctx, AddItemPayload{.category = SimCategory::Accessory, .item_id = ACCESSORY_TITAN_BELT, .count = 4})
            .Execute()
            .executed);
    for (u32 slot = 4u; slot < 8u; ++slot) {
        REQUIRE(GameAction(ctx,
                           EquipItemPayload{
                               .character_slot = 0u,
                               .equip_slot = slot,
                               .category = SimCategory::Accessory,
                               .item_id = ACCESSORY_TITAN_BELT,
                           })
                    .Execute()
                    .executed);
    }
    CHECK(sim.roster[0u].equip.accessories.size() == 4u);
    CHECK(sim.roster[0u].derived_stats.power == sim.roster[0u].base_stats.power + 40);

    // 6. Lossless .mcr sidecar round-trip with valid PS1 retail checksum.
    SaveBlockImage img{};
    ProjectToSaveImage(sim, img);
    CHECK(VerifyRetailSaveChecksum(img.retail_block));
    CHECK_FALSE(img.extended_sidecar.empty());

    const std::vector<u8> frame = PackMemcardFileFrame(img, "BOF3-MOD");
    std::vector<byte> mcr = bof3::assets::formats::MakeBlankMemcard();
    std::vector<byte> frame_bytes(frame.size());
    std::memcpy(frame_bytes.data(), frame.data(), frame.size());
    constexpr u32 kModSlot = 1u;
    bof3::assets::formats::WriteMemcardSlot(mcr, kModSlot, "BASLUS-00422MOD0", frame_bytes);
    REQUIRE(bof3::assets::formats::ValidateMemcard(mcr));

    const auto read_back = bof3::assets::formats::ReadMemcardSlot(mcr, kModSlot);
    REQUIRE(read_back.info.occupied);
    std::vector<u8> raw_back(read_back.data.size());
    std::memcpy(raw_back.data(), read_back.data.data(), read_back.data.size());
    auto unpacked = UnpackMemcardFileFrame(raw_back);
    REQUIRE(unpacked.has_value());

    PartySimulationState restored(PartyLimits::UnlockedModern());
    REQUIRE(RestoreFromSaveImage(*unpacked, restored, &catalog).has_value());
    CHECK(restored.field_order.size() == 6u);
    CHECK(restored.zenny == kFiftyBillion);
    CHECK(CountInventoryItem(restored.inventory, SimCategory::Item, ITEM_HEALING_HERB) == 500'250);
    CHECK(restored.roster[0u].level == 150);
    CHECK(restored.roster[0u].equip.accessories.size() == 4u);
    CHECK(restored.roster[0u].derived_stats.power == sim.roster[0u].derived_stats.power);
}

TEST_CASE("Real-Disc Differential Oracle (BOF3_DISC): compiled catalog vs bof3-decomp (0 divergences)") {
    const char* disc_env = std::getenv("BOF3_DISC");
    if (disc_env == nullptr || disc_env[0] == '\0' || !std::filesystem::exists(disc_env)) {
        MESSAGE("BOF3_DISC not set; skipping real-disc party/world differential oracle checks.");
        return;
    }

    auto disc = psx::OpenExtractedTree(disc_env, "SLUS_004.22", psx::DiscCatalog{"SLUS-00422", bof3::kDiscCatalog});
    if (!disc) disc = psx::OpenDiscImage(disc_env, psx::DiscCatalog{"SLUS-00422", bof3::kDiscCatalog});
    REQUIRE(disc != nullptr);
    auto compiled = DiscContentCompiler::CompileFromDisc(*disc);
    REQUIRE(compiled.has_value());
    const PrototypeCatalog& catalog = *compiled;
    REQUIRE(catalog.Counts().Total() >= 20000u);

    DecompOracle oracle;
    GameStateDiff diff;

    // 1. Seed roster directly from real compiled CharacterPrototypes and verify stats & level-ups vs decomp.
    PartySimulationState sim(PartyLimits::Classic1to1());
    SeedRosterFromCatalog(sim, catalog);
    CHECK(sim.roster[0u].name == "Ryu");
    CHECK(sim.roster[0u].base_stats.max_hp > 0);

    // Compare the seeded rates with STATUS.EMI through the decompiled record layout.
    constexpr usize kCharacterTable = 0x1B114u;
    const auto status = disc->ReadFile("BIN/ETC/STATUS.EMI");
    REQUIRE(status.has_value());
    for (const auto& proto : catalog.Characters().All()) {
        if (!proto.active) continue;
        const auto* member = sim.FindCharacterById(proto.retail_index);
        REQUIRE(member != nullptr);
        const usize offset = kCharacterTable + member->record_slot * sizeof(Character);
        REQUIRE(offset + sizeof(Character) <= status->size());
        Character source{};
        std::memcpy(&source, status->data() + offset, sizeof(source));
        REQUIRE(source.character_id == proto.retail_index);
        CHECK(member->willpower == source.willpower);
        CHECK(member->base_stats.willpower == source.stats.willpower);
        CHECK(member->base_stats.surprise_chance == source.stats.surprise_chance);
        CHECK(member->base_stats.reprisal_chance == source.stats.reprisal_chance);
        CHECK(member->base_stats.critical_chance == source.stats.critical_chance);
        CHECK(member->base_stats.evasion == source.stats.evasion);
        CHECK(member->base_stats.accuracy == source.stats.accuracy);
    }

    // Cross-check every compiled retail weapon, armor, and accessory through Char_RebuildStats.
    for (const auto& w : catalog.Weapons().All()) {
        if (!w.active || w.retail_index == 0u || w.retail_index >= WEAPON_COUNT) continue;
        CharacterRecord rec = sim.roster[0u];
        rec.equip = {};
        rec.equip.weapon = w.retail_index;
        rec.master_id = kNoMaster;
        rec.fatigue = 0u;
        rec.inoculations = 0u;
        SyncCharacterToDecomp(rec, g_SaveData.characters[0]);
        std::memset(g_CharStatBonuses, 0, sizeof(g_CharStatBonuses));
        Char_RebuildStats(&g_SaveData.characters[0]);
        RebuildCharacterStats(rec, &catalog, sim.limits, {});
        CompareCharacterStats(diff, std::format("disc_w_{}", w.retail_index), g_SaveData.characters[0], rec);
    }

    for (const auto& a : catalog.Armors().All()) {
        if (!a.active || a.retail_index == 0u || a.retail_index >= ARMOR_COUNT) continue;
        CharacterRecord rec = sim.roster[0u];
        rec.equip = {};
        if (a.slot == 2u) {
            rec.equip.shield = a.retail_index;
        } else if (a.slot == 3u) {
            rec.equip.helmet = a.retail_index;
        } else {
            rec.equip.armor = a.retail_index;
        }
        rec.master_id = kNoMaster;
        rec.fatigue = 0u;
        rec.inoculations = 0u;
        SyncCharacterToDecomp(rec, g_SaveData.characters[0]);
        std::memset(g_CharStatBonuses, 0, sizeof(g_CharStatBonuses));
        Char_RebuildStats(&g_SaveData.characters[0]);
        RebuildCharacterStats(rec, &catalog, sim.limits, {});
        CompareCharacterStats(diff, std::format("disc_a_{}", a.retail_index), g_SaveData.characters[0], rec);
    }

    for (const auto& acc : catalog.Accessories().All()) {
        if (!acc.active || acc.retail_index == 0u || acc.retail_index >= ACCESSORY_COUNT) continue;
        CharacterRecord rec = sim.roster[0u];
        rec.equip = {};
        rec.equip.accessories = {acc.retail_index, 0u};
        rec.master_id = kNoMaster;
        rec.fatigue = 0u;
        rec.inoculations = 0u;
        SyncCharacterToDecomp(rec, g_SaveData.characters[0]);
        std::memset(g_CharStatBonuses, 0, sizeof(g_CharStatBonuses));
        Char_RebuildStats(&g_SaveData.characters[0]);
        RebuildCharacterStats(rec, &catalog, sim.limits, {});
        CompareCharacterStats(diff, std::format("disc_acc_{}", acc.retail_index), g_SaveData.characters[0], rec);
    }

    // 2. Verify real compiled shops buy/sell prices against decomp across all 40 shops.
    const RuleEngine classic_rules(nullptr, RuleLimits::Classic1to1());
    for (const auto& shop : catalog.Shops().All()) {
        if (!shop.active) continue;
        for (const auto& entry : shop.stock) {
            if (entry.item_index == 0u || entry.category >= 4u) continue;
            const auto cat = static_cast<SimCategory>(entry.category);
            const i64 base_price = LookupItemBasePrice(cat, entry.item_index, &catalog);
            const i32 exp_buy = oracle.RunShopApplyPercent(static_cast<i32>(base_price), 80);
            const i64 act_buy = classic_rules.EvaluateShopBuyPrice(base_price, 80u, entry.category, entry.item_index);
            diff.ExpectEqualI64(std::format("disc_shop_{}", shop.retail_index),
                                std::format("buy_{}_{}", entry.category, entry.item_index), exp_buy, act_buy);
        }
    }

    // 3. Verify real compiled characters' growth tables with GrantExp vs Char_ApplyLevelUps.
    for (const auto& ch : catalog.Characters().All()) {
        if (!ch.active || ch.growth.size() < 20u) continue;
        std::vector<LevelGrowthEntry> gtable;
        gtable.reserve(ch.growth.size());
        for (const auto& row : ch.growth) {
            gtable.push_back(LevelGrowthEntry{
                .exp_to_next = row.exp_step,
                .hp = row.hp,
                .ap = row.ap,
                .power = row.power,
                .defense = row.defense,
                .agility = row.agility,
                .intelligence = row.intelligence,
                .ability = row.learned_abilities.empty() ? 0u : row.learned_abilities[0u],
                .extra_ability = row.learned_abilities.size() > 1u ? row.learned_abilities[1u] : 0u,
            });
        }
        PartySimulationState lv_sim(PartyLimits::Classic1to1());
        SeedRosterFromCatalog(lv_sim, catalog);
        const u32 slot = ResolveCharacterSlot(ch.retail_index);
        PartyActionContext lv_ctx{.state = &lv_sim, .catalog = &catalog, .rules = &classic_rules};
        CharacterProgressionState pre{
            .level = lv_sim.roster[slot].level,
            .exp = lv_sim.roster[slot].exp + 15000,
            .base_max_hp = lv_sim.roster[slot].base_stats.max_hp,
            .base_max_ap = lv_sim.roster[slot].base_stats.max_ap,
            .base_power = lv_sim.roster[slot].base_stats.power,
            .base_defense = lv_sim.roster[slot].base_stats.defense,
            .base_agility = lv_sim.roster[slot].base_stats.agility,
            .base_intelligence = lv_sim.roster[slot].base_stats.intelligence,
        };
        const auto exp_lv = oracle.RunCharApplyLevelUps(pre, gtable);
        REQUIRE(GameAction(lv_ctx, GrantExpPayload{.character_slot = slot, .exp_gain = 15000}).Execute().executed);
        diff.ExpectEqualI64(std::format("disc_char_{}", ch.id), "level", exp_lv.level, lv_sim.roster[slot].level);
        diff.ExpectEqualI64(std::format("disc_char_{}", ch.id), "hp", exp_lv.base_max_hp,
                            lv_sim.roster[slot].base_stats.max_hp);
        diff.ExpectEqualI64(std::format("disc_char_{}", ch.id), "pwr", exp_lv.base_power,
                            lv_sim.roster[slot].base_stats.power);
    }

    // 4. Exercise real compiled DialoguePrototypes & AreaPrototypes through DialogueStepper & WorldNavigator.
    const auto& dialogues = catalog.Dialogues().All();
    REQUIRE(!dialogues.empty());
    ::core::i18n::LocalizationCatalog disc_i18n;
    REQUIRE(disc_i18n.SetActiveLocaleTag("en-US"));
    const Str key0 = DialogueStepper::MakeCanonicalKey(dialogues[0u].area_path, dialogues[0u].message_slot);
    REQUIRE(disc_i18n
                .RegisterLocaleToml(*::core::i18n::LocaleId::Parse("en-US"),
                                    std::format("version = 1\n[strings]\n\"{}\" = \"[Translated Disc Line]\"\n", key0))
                .has_value());

    DialogueStepper disc_stepper{};
    disc_stepper.AttachCatalog(&disc_i18n);
    REQUIRE(disc_stepper.Start(dialogues[0u]));
    CHECK(disc_stepper.State().translated);
    CHECK(disc_stepper.CurrentPageFullText() == "[Translated Disc Line]");
    disc_stepper.SetVanillaBypass(true);
    REQUIRE(disc_stepper.Start(dialogues[0u]));
    CHECK_FALSE(disc_stepper.State().translated);
    CHECK(disc_stepper.State().resolved_text == dialogues[0u].text);

    WorldNavigator disc_nav{};
    PhaseStack disc_phases(GamePhase::Field, 0u);
    REQUIRE(!catalog.Areas().All().empty());
    CHECK(disc_nav.EnterArea(catalog.Areas().All()[0u].area_index, 5, 5, 0u, &catalog, &disc_phases));
    CHECK_FALSE(disc_nav.EnterArea(99999u, 0, 0, 0u, &catalog, &disc_phases));

    MESSAGE("Real-Disc BOF3_DISC oracle assertions: ", diff.AssertionCount(),
            ", divergences: ", diff.DivergenceCount());
    INFO(diff.FormatSummary());
    REQUIRE_FALSE(diff.HasDivergence());
    CHECK(diff.AssertionCount() >= 4500u);
}

} // namespace
