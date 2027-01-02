#include <engine/core/types.hpp>

#include "compat/psyq/libetc.h"
#include "games/bof3/bridge/ext/ui_bindings.hpp"
#include "games/bof3/bridge/host/port.h"
#include "games/bof3/bridge/scene/scene_classifier.hpp"
#include "games/bof3/bridge/scene/scene_hooks.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <limits>
#include <span>
#include <utility>

extern "C" {
#include "area/map.h"
#include "audio/audio.h"
#include "battle/records.h"
#include "common/fixed.h"
#include "engine/input/pad/pad.h"
#include "engine/party/character/character.h"
#include "engine/party/item/item.h"
#include "engine/party/party/party.h"
#include "engine/slus/slus.h"
#include "engine/state/mode/mode.h"
#include "game.h"
#include "game/character.h"
#include "game/game.h"
#include "game/gene.h"
#include "game/item.h"
#include "game/state.h"
#include "match/bss_aliases.h"
#include "menu/gameui.h"
#include "menu/save_data.h"
#include "overlays/menu/shop/00/shop_00.h"
#include "overlays/menu/start/08/start_08.h"
#include "slus/data.h"
#include "slus/exports.h"
#include "sys/sched.h"

// Overlay-local tables retain their own storage even when they share the same
// retail address.
extern u8 g_MenuPortraitAtlasStart[MENU_PORTRAIT_ATLAS_BYTES] BOF3_UI_SYMBOL("g_MenuPortraitAtlas__emi_etc_start_08");
}

namespace bof3::bridge {
using namespace bindings;
namespace {
constexpr std::array<StrView, 11> kPartyNames{{
    "Ryu",
    "Nina",
    "Garr",
    "Teepo",
    "Rei",
    "Momo",
    "Peco",
    "Ryu",
    "Nina",
    "Ryu",
    "Whelp",
}};

constexpr std::array<StrView, 11> kPartyTags{{
    "RY",
    "NI",
    "GA",
    "TE",
    "RE",
    "MO",
    "PE",
    "RY",
    "NI",
    "RY",
    "WH",
}};

constexpr std::array<StrView, 11> kPartyPortraitSrc{{
    "game://ui/portrait_ryu.png",
    "game://ui/portrait_nina.png",
    "game://ui/portrait_garr.png",
    "game://ui/portrait_teepo.png",
    "game://ui/portrait_rei.png",
    "game://ui/portrait_momo.png",
    "game://ui/portrait_peco.png",
    "game://ui/portrait_ryu.png",
    "game://ui/portrait_nina.png",
    "game://ui/portrait_ryu.png",
    {}, // The mounted portrait set has no Whelp slot. Use the party tag.
}};

struct GeneCatalogRow {
    StrView name{};
    i64 ap_cost = 0;
};

constexpr std::array<GeneCatalogRow, GENE_ID_COUNT> kDragonGeneCatalog{{
    {"Flame", 3},
    {"Frost", 3},
    {"Thunder", 3},
    {"Shadow", 3},
    {"Radiance", 3},
    {"Force", 5},
    {"Defender", 5},
    {"Eldritch", 5},
    {"Miracle", 6},
    {"Gross", 4},
    {"Thorn", 4},
    {"Reverse", 4},
    {"Mutant", 4},
    {"???", 6},
    {"Trance", 6},
    {"Failure", 2},
    {"Fusion", 6},
    {"Infinity", 8},
}};

constexpr std::array<StrView, 5> kCampCategoryLabels{{
    "Consumables",
    "Weapons",
    "Armor",
    "Accessories",
    "Vital",
}};

constexpr std::array<StrView, 5> kCampCategoryLabelsJa{{
    "道具",
    "武器",
    "防具",
    "アクセサリ",
    "大事なもの",
}};

[[nodiscard]] Str ReadLiveCharacterName(u32 character_id) {
    if (g_SysThreads[0].entry != Game_UpdateMain || character_id > CHAR_ID_WHELP) return {};
    if (g_GameMode == GAME_MODE_BATTLE && g_Battle.party_count > 0u) {
        const u32 count = std::min<u32>(g_Battle.party_count, static_cast<u32>(kWorldPartyCapacity));
        for (u32 slot = 0u; slot < count; ++slot) {
            if (g_Game.members[slot].chr.character_id == character_id) {
                Str decoded = DecodeBof3Name(g_Game.members[slot].chr.name, CHARACTER_NAME_LENGTH);
                if (!decoded.empty()) return decoded;
            }
        }
    }
    const u8 roster_slot = g_CharSlot[character_id];
    if (roster_slot < CHAR_INDEX_COUNT) {
        Str decoded = DecodeBof3Name(g_SaveData.characters[roster_slot].name, CHARACTER_NAME_LENGTH);
        if (!decoded.empty()) return decoded;
    }
    return {};
}

[[nodiscard]] Str ReadLiveBattleEnemyName(u32 battle_slot, u32 enemy_type) {
    if (g_SysThreads[0].entry != Game_UpdateMain || g_GameMode != GAME_MODE_BATTLE) return {};
    const u32 count = std::min<u32>(g_Battle.enemy_count, static_cast<u32>(BATTLE_ENEMY_SLOT_COUNT));
    for (u32 i = 0u; i < count; ++i) {
        const EnemyBattler& battler = g_BattleEnemyBattlers[i];
        if (!battler.header.flags || battler.stats.max_hp == 0) continue;
        if (battler.slot == battle_slot) {
            Str decoded = DecodeBof3Name(battler.name, ENEMY_NAME_LENGTH);
            if (!decoded.empty()) return decoded;
        }
    }
    for (u32 i = 0u; i < count; ++i) {
        const EnemyBattler& battler = g_BattleEnemyBattlers[i];
        if (!battler.header.flags || battler.stats.max_hp == 0) continue;
        if (battler.enemy_id.byte.type == enemy_type) {
            Str decoded = DecodeBof3Name(battler.name, ENEMY_NAME_LENGTH);
            if (!decoded.empty()) return decoded;
        }
    }
    return {};
}

// The main menu, inventory and equipment reuse panel slots for different
// purposes.
constexpr usize kCampCommandCount = MENU_START_STEP_8 - MENU_START_STEP_ITEMS + 1;
constexpr usize kCampIcons = 9;
constexpr usize kCampSkills = 16;
constexpr usize kShopSellList = 7;
constexpr usize kShopBuyList = 8;
constexpr u8 kMenuRunning = 1;
constexpr u8 kShopTrade = 2;
constexpr u8 kShopCommand = 1;
constexpr u8 kShopBuy = 2;
constexpr u8 kShopSell = 3;
constexpr u8 kChooseItem = 1;
constexpr u8 kChooseQuantity = 2;
constexpr u8 kConfirmTrade = 3;

struct CampButton {
    u32 input;
    const char* glyph;
};

// Menu_ConfigChooseButtons can swap the field menu with any face button or
// shoulder.
[[nodiscard]] CampButton ReadCampButton() noexcept {
    if (g_SysThreads[0].entry != Game_UpdateMain || g_GameMode != GAME_MODE_FIELD ||
        (g_Game.flags & (GAME_FLAG_MENU_LOCK | GAME_FLAG_SCRIPT_ACTIVE)) != 0u ||
        (g_Game.walk_flags & (AREA_WALK_BUSY_ALL | AREA_WALK_MENU_ACTIVE)) != 0u)
        return {};
    switch (g_InputMasks[FIELD_INPUT_MENU]) {
    case PADRleft:
        return {sdk::kInputAuxWest, "aux_west"};
    case PADRup:
        return {sdk::kInputAuxNorth, "aux_north"};
    case PADRdown:
        return {sdk::kInputConfirm, "confirm"};
    case PADRright:
        return {sdk::kInputCancel, "cancel"};
    case PADL1:
        return {sdk::kInputPrevious, "previous"};
    case PADR1:
        return {sdk::kInputNext, "next"};
    default:
        return {};
    }
}

enum class CampView : u8 { None, Main, Inventory, Equipment, Abilities, Cursor, Auxiliary };

[[nodiscard]] bool HasCampParty(const WorldState& world) noexcept {
    if (!world.party_count || world.party_count > world.party.size() || world.party_count != g_Game.party_size)
        return false;
    for (u32 i = 0; i < world.party_count; ++i) {
        const auto& member = world.party[i];
        if (!member.max_hp || member.id > CHAR_ID_WHELP || g_CharSlot[member.id] >= CHAR_INDEX_COUNT ||
            member.id != g_SaveData.party.order[PARTY_ORDER_FIELD][i])
            return false;
    }
    return true;
}

[[nodiscard]] CampView ReadCampList(u32 party_count) noexcept {
    const auto& panel = g_UIPanelTasks[MENU_START_PANEL_ITEMS];
    constexpr u8 kBrowseItems = 3;
    constexpr u8 kBrowseVital = 9;
    constexpr u8 kChooseEquipmentSlot = 5;
    if (!panel.active) return CampView::None;
    if (g_MenuStep.step == MENU_START_STEP_EQUIP && panel.mode == MENU_START_MODE_EQUIP_COMPARE &&
        g_MenuStep.sub_step == kChooseEquipmentSlot && panel.v.items.cursor < party_count &&
        panel.v.items.group < EQUIP_SLOT_COUNT)
        return CampView::Equipment;
    if (g_MenuStep.step != MENU_START_STEP_ITEMS || panel.mode != MENU_START_MODE_INVENTORY) return CampView::None;
    const auto& list = panel.v.items;
    if (g_MenuStep.sub_step == kBrowseItems && list.group < ITEM_STANDARD_CATEGORY_COUNT &&
        list.cursor < INV_SLOTS_PER_CATEGORY)
        return CampView::Inventory;
    if (g_MenuStep.sub_step == kBrowseVital && list.group == ITEM_CATEGORY_VITAL && list.cursor < INV_VITAL_ITEM_SLOTS)
        return CampView::Inventory;
    return CampView::None;
}

bool SelectingAbility(u32 party_count) noexcept {
    constexpr u8 kChooseAbility = 4;
    const auto& skills = g_UIPanelTasks[kCampSkills];
    return g_MenuStep.step == MENU_START_STEP_SKILLS && skills.active && skills.mode == MENU_START_MODE_ABILITIES &&
           g_MenuStep.sub_step == kChooseAbility && skills.v.abilities.member < party_count &&
           skills.v.abilities.ability_type <= ABILITY_TYPE_SKILL && skills.v.abilities.cursor < CHARACTER_ABILITY_COUNT;
}

// Party selection uses a frame around the member instead of the hand cursor.
[[nodiscard]] bool ChoosingCampMember(u32 party_count) noexcept {
    constexpr u8 kChooseMember = 3;
    constexpr u8 kAbilityTarget = 5;
    constexpr u8 kItemTarget = 7;
    const auto& panel = g_UIPanelTasks[MENU_START_PANEL_ITEMS];
    const auto& skills = g_UIPanelTasks[kCampSkills];
    switch (g_MenuStep.step) {
    case MENU_START_STEP_EQUIP:
        return g_MenuStep.sub_step == kChooseMember && panel.active && panel.mode == MENU_START_MODE_EQUIP_COMPARE &&
               panel.v.items.cursor < party_count;
    case MENU_START_STEP_SKILLS:
        return (g_MenuStep.sub_step == kChooseMember || g_MenuStep.sub_step == kAbilityTarget) && skills.active &&
               skills.mode == MENU_START_MODE_ABILITIES && skills.v.abilities.member < party_count;
    case MENU_START_STEP_ITEMS:
        return g_MenuStep.sub_step == kItemTarget && panel.active && panel.mode == MENU_START_MODE_INVENTORY &&
               panel.v.items.group < ITEM_STANDARD_CATEGORY_COUNT && panel.v.items.cursor < INV_SLOTS_PER_CATEGORY;
    default:
        return false;
    }
}

[[nodiscard]] CampView ReadCampView(const WorldState& world) noexcept {
    if (g_GameEntrySubstate != kMenuRunning) return CampView::None;
    // These overlays use their own panel unions. Only the displayed list and hand
    // are shared with the camp document.
    if (g_GameMode == GAME_MODE_SHISU || g_GameMode == GAME_MODE_ABILITY_MENU) return CampView::Auxiliary;
    if (!HasCampParty(world)) return CampView::None;
    const auto& icons = g_UIPanelTasks[kCampIcons];
    if (g_MenuStep.step == MENU_START_STEP_MAIN && !g_MenuStep.sub_step && icons.active &&
        icons.mode == MENU_START_MODE_CAMP_ICONS && g_MenuSelectRow < kCampCommandCount)
        return CampView::Main;

    if (SelectingAbility(world.party_count)) return CampView::Abilities;
    const auto list = ReadCampList(world.party_count);
    if (list != CampView::None) return list;
    const auto& frame = g_UIPanelTasks[MENU_START_PANEL_CURSOR_FRAME];
    if (frame.active && frame.mode == MENU_START_MODE_CURSOR_FRAME && ChoosingCampMember(world.party_count))
        return CampView::Cursor;
    const auto& cursor = g_UIPanelTasks[MENU_START_PANEL_CURSOR];
    return cursor.active && cursor.mode == MENU_START_MODE_CURSOR ? CampView::Cursor : CampView::None;
}

[[nodiscard]] bool ChoosingShopCommand() noexcept {
    return g_GameEntrySubstate == kMenuRunning && g_MenuStep.step == kShopTrade &&
           g_MenuStep.sub_step == kShopCommand && g_MenuStep.state == 0 && g_ShopCommandCursor <= 1;
}

[[nodiscard]] bool HasShopList() noexcept {
    // The shop overlay also owns inns, save prompts, party changes and Skill Ink.
    if (g_GameEntrySubstate != kMenuRunning || g_MenuStep.step != kShopTrade || g_MenuStep.state < kChooseItem ||
        g_MenuStep.state > kConfirmTrade)
        return false;
    if (g_MenuStep.sub_step == kShopSell) {
        const auto& panel = g_UIPanelTasks[kShopSellList];
        return panel.active && panel.v.items.group < ITEM_STANDARD_CATEGORY_COUNT &&
               panel.v.items.cursor < INV_SLOTS_PER_CATEGORY;
    }
    if (g_MenuStep.sub_step != kShopBuy || g_ShopStockParam >= HOOK_TABLE_COUNT(shops, SHOP_COUNT)) return false;
    const auto& stock = g_GameShopStock[g_ShopStockParam];
    const auto& panel = g_UIPanelTasks[kShopBuyList];
    return panel.active && panel.item_table == static_cast<const void*>(&stock) && stock.item_count <= SHOP_STOCK_MAX &&
           panel.v.stock.cursor < stock.item_count;
}

[[nodiscard]] i64 SafePercent(u32 current, u32 maximum) noexcept {
    constexpr i64 kPercent = 100;
    if (maximum == 0u) return 0;
    return std::clamp<i64>((static_cast<i64>(current) * kPercent) / static_cast<i64>(maximum), 0, kPercent);
}

[[nodiscard]] Str FormatPlayClock(f64 seconds) {
    const i64 total = std::max<i64>(0, static_cast<i64>(seconds));
    const i64 hours = total / 3600;
    const i64 mins = (total % 3600) / 60;
    const i64 secs = total % 60;
    return std::format("{:02}:{:02}:{:02}", hours, mins, secs);
}

[[nodiscard]] Str StatusLabel(const UiRmlBridge& bridge, u32 status, u32 hp, bool low_hp) {
    if (hp == 0u || (status & STATUS_KO) != 0u) return bridge.ResolveUiText("ui.status.ko", "KO", "戦闘不能");
    static constexpr struct {
        u32 flag;
        StrView key;
        StrView en;
        StrView ja;
    } kAilments[] = {
        {STATUS_PETRIFIED, "ui.status.petrified", "Stone", "石化"},
        {STATUS_PARALYZED, "ui.status.paralyzed", "Paralysis", "マヒ"},
        {STATUS_SLEEPING, "ui.status.sleeping", "Sleep", "眠り"},
        {STATUS_CONFUSED, "ui.status.confused", "Confusion", "混乱"},
        {STATUS_POISONED, "ui.status.poisoned", "Poison", "毒"},
        {STATUS_SILENCED, "ui.status.silenced", "Silence", "沈黙"},
        {STATUS_BLIND, "ui.status.blind", "Blind", "暗闇"},
    };
    for (const auto& ailment : kAilments) {
        if ((status & ailment.flag) != 0u) return bridge.ResolveUiText(ailment.key, ailment.en, ailment.ja);
    }
    return low_hp ? bridge.ResolveUiText("ui.status.low_hp", "Low HP", "ピンチ") : Str{};
}

struct BattleHUDState {
    StrView phase{};
    StrView command{};
    i64 actor = -1;
    i64 enemy = -1;
    bool ready = false;
};

[[nodiscard]] BattleHUDState ReadBattleHUD(const WorldState& world) {
    // Battle_ReadCommandMenu uses panel_slot. Battle_RunCommand dispatches
    // sub_step in the same order, with an additional gene picker reached from the
    // ability menu.
    constexpr u8 kReadMenu = 2;
    constexpr u8 kRunCommand = 4;
    constexpr std::array<StrView, BATTLE_PANEL_WIDTH_COUNT + 1> kCommands{"attack", "ability", "item", "examine",
                                                                          "defend", "auto",    "run",  "gene"};
    const auto& phase = g_Battle.phase;
    if (phase.mode != BATTLE_MODE_COMMANDS || g_Battle.party_count != world.party_count ||
        g_Battle.member_index >= world.party_count)
        return {};

    const bool menu = phase.step == kReadMenu;
    if (!menu && phase.step != kRunCommand) return {};
    const u8 slot = menu ? g_Battle.panel_slot : phase.sub_step;
    const usize slot_count = menu ? BATTLE_PANEL_WIDTH_COUNT : kCommands.size();
    if (slot >= slot_count) return {};
    BattleHUDState state{.phase = menu ? "root" : kCommands[slot],
                         .command = kCommands[slot],
                         .actor = g_Battle.member_index,
                         .ready = menu};
    if (menu || g_Battle.selection_latch == 0u) return state;

    // Target slots include the party and holes left by departed enemies. The HUD
    // uses compact world indices, including the boss before its card is split out
    // of the roster.
    const u8 target = g_Game.members[g_Battle.member_index].u.turn.command.target;
    for (u32 i = 0; i < world.enemy_count; ++i) {
        if (world.enemies[i].slot != target) continue;
        state.enemy = i;
        state.ready = state.command == "attack" || state.command == "examine";
        break;
    }
    return state;
}

[[nodiscard]] i32 BattleBody(u32 character_id) {
    constexpr i32 kBaseBody = -1;
    if (g_GameMode != GAME_MODE_BATTLE) return kBaseBody;
    const auto count = std::min<usize>(g_Battle.party_count, kWorldPartyCapacity);
    for (usize slot = 0; slot < count; ++slot) {
        const auto& member = g_Game.members[slot];
        if (member.chr.character_id == character_id &&
            (member.u.turn.action_flags.value & BATTLER_ACTION_DRAGON_FORM) != 0u)
            return g_Battle.dragon_form;
    }
    return kBaseBody;
}

[[nodiscard]] bool BindPartyRoster(const ScreenBindings& hud, const UiRmlBridge& bridge, const WorldState& world) {
    constexpr i64 kLowHPPercent = 25;
    constexpr i64 kCriticalHPPercent = 10;
    const u32 count = world.party_count <= world.party.size() ? world.party_count : 0u;
    bool complete = count != 0u;
    for (u32 i = 0u; i < count; ++i) {
        const auto& m = world.party[i];
        if (m.id > CHAR_ID_WHELP || m.max_hp == 0u || m.level == 0u) complete = false;
        const Str prefix = std::format("party[{}].", i);
        const Str name = bridge.ResolveCharacterName(m.id);
        const Str tag = m.id < kPartyTags.size() ? Str{kPartyTags[m.id]} : Str{"PC"};
        const Str portrait_src = m.id < kPartyPortraitSrc.size() ? Str{kPartyPortraitSrc[m.id]} : Str{};
        const i64 hp_pct = SafePercent(m.hp, m.max_hp);
        const i64 ap_pct = SafePercent(m.ap, m.max_ap);
        BindText(hud, prefix + "name", name);
        BindText(hud, prefix + "portrait_tag", tag);
        BindText(hud, prefix + "portrait_src", portrait_src);
        BindInt(hud, prefix + "level", m.level);
        if (world.has_battle) BindText(hud, prefix + "meter_id", std::format("{}:{}", m.id, BattleBody(m.id)));
        BindInt(hud, prefix + "hp", m.hp);
        BindInt(hud, prefix + "max_hp", m.max_hp);
        BindInt(hud, prefix + "hp_percent", hp_pct);
        BindInt(hud, prefix + "ap", m.ap);
        BindInt(hud, prefix + "max_ap", m.max_ap);
        BindInt(hud, prefix + "ap_percent", ap_pct);
        const bool ko = m.hp == 0u || (m.status & STATUS_KO) != 0u;
        const bool low = !ko && (hp_pct <= kLowHPPercent || (m.status & STATUS_LOW_HP) != 0u);
        BindBool(hud, prefix + "is_low_hp", low);
        BindBool(hud, prefix + "is_critical_hp", ko || hp_pct <= kCriticalHPPercent);
        BindInt(hud, prefix + "status", m.status);
        BindText(hud, prefix + "status_label", StatusLabel(bridge, m.status, m.hp, low));
    }
    BindInt(hud, "party.size", count);
    return complete && hud.accepted;
}

u32 BindFoundDragonGenes(const auto& ui, StrView prefix_base) {
    u32 count = 0u;
    const u32 found_genes = g_SaveData.found_genes;
    for (u32 g = 0u; g < GENE_ID_COUNT; ++g) {
        if ((found_genes & (u32{1u} << g)) == 0u) continue;
        const Str prefix = std::format("{}[{}].", prefix_base, count++);
        BindInt(ui, prefix + "id", static_cast<i64>(g));
        BindText(ui, prefix + "name", Str{kDragonGeneCatalog[g].name});
        BindInt(ui, prefix + "ap_cost", g_GeneAPCosts[g]);
    }
    return count;
}

[[nodiscard]] Str ReadItemName(u8 category, u8 id) {
    constexpr std::array<u32, ITEM_CATEGORY_COUNT> kCounts{ITEM_COUNT, WEAPON_COUNT, ARMOR_COUNT, ACCESSORY_COUNT,
                                                           VITAL_ITEM_COUNT};
    constexpr std::array kTables{"items", "weapons", "armors", "accessories", "vital_items"};
    if (category >= kCounts.size() || id >= Port_HookTableCount(kTables[category], kCounts[category])) return {};
    return DecodeBof3Name(Item_GetRecord(category, id), ITEM_NAME_LENGTH);
}

u32 BindInventorySlice(const auto& ui, u8 category, u32 max_items, StrView prefix_base, i32 cursor = -1) {
    const bool vital = category == ITEM_CATEGORY_VITAL;
    const u32 slots = vital ? INV_VITAL_ITEM_SLOTS : INV_SLOTS_PER_CATEGORY;
    u32 count = 0;
    for (u32 slot = 0; slot < slots && count < max_items; ++slot) {
        const u8 id = vital ? g_SaveData.vital_item_ids[slot] : g_SaveData.inventory_ids[category][slot];
        const u8 qty = vital ? 1 : g_SaveData.inventory_counts[category][slot];
        if (!id || !qty) continue;
        const Str name = ReadItemName(category, id);
        if (name.empty()) continue;
        const Str prefix = std::format("{}[{}].", prefix_base, count++);
        BindInt(ui, prefix + "id", id);
        BindText(ui, prefix + "name", name);
        BindInt(ui, prefix + "qty", qty);
        if (cursor >= 0) {
            BindInt(ui, prefix + "slot", slot);
            BindBool(ui, prefix + "selected", std::cmp_equal(slot, cursor));
        }
    }
    return count;
}

void BindBattleLists(const ScreenBindings& hud, StrView phase) {
    constexpr u32 kMaxQuickItems = 8u;
    const u32 genes = phase == "gene" ? BindFoundDragonGenes(hud, "battle.dragon_genes") : 0u;
    const u32 items =
        phase == "item" ? BindInventorySlice(hud, ITEM_CATEGORY_ITEM, kMaxQuickItems, "battle.quick_items") : 0u;
    BindInt(hud, "battle.dragon_genes.size", genes);
    BindInt(hud, "battle.quick_items.size", items);
}

[[nodiscard]] bool BindBattleEnemies(const ScreenBindings& hud, const UiRmlBridge& bridge, const auto& resolve_enemy,
                                     const WorldState& world) {
    const u32 count = world.has_battle && world.enemy_count <= world.enemies.size() ? world.enemy_count : 0u;
    const auto enemies = std::span{world.enemies}.first(count);
    const auto boss =
        IsBossEncounterId(world.encounter) ? std::ranges::max_element(enemies, {}, &WorldEnemy::max_hp) : enemies.end();
    BindBool(hud, "battle.boss.active", boss != enemies.end());
    bool complete = !enemies.empty();
    u32 roster = 0u;
    for (auto it = enemies.begin(); it != enemies.end(); ++it) {
        const auto& enemy = *it;
        Str name = resolve_enemy(enemy.type);
        if (name.empty()) name = ReadLiveBattleEnemyName(enemy.slot, enemy.type);
        if (name.empty() || enemy.max_hp == 0u) complete = false;
        if (name.empty()) name = bridge.ResolveEnemyName(enemy.type);

        // The boss keeps its world index for targeting but occupies just one card.
        const Str prefix = it == boss ? "battle.boss." : std::format("battle.enemies[{}].", roster++);
        BindInt(hud, prefix + "index", it - enemies.begin());
        BindText(hud, prefix + "name", name);
        BindText(hud, prefix + "meter_id", std::format("{}:{}", enemy.slot, enemy.type));
        BindInt(hud, prefix + "hp", enemy.hp);
        BindInt(hud, prefix + "max_hp", enemy.max_hp);
        BindInt(hud, prefix + "hp_percent", SafePercent(enemy.hp, enemy.max_hp));
        BindInt(hud, prefix + "status", enemy.status);
        BindText(hud, prefix + "status_label", StatusLabel(bridge, enemy.status, enemy.hp, false));
    }
    BindInt(hud, "battle.enemies.size", roster);
    if (boss == enemies.end()) {
        BindInt(hud, "battle.boss.index", -1);
        BindText(hud, "battle.boss.name", "");
        BindText(hud, "battle.boss.meter_id", "");
        BindInt(hud, "battle.boss.hp", 0);
        BindInt(hud, "battle.boss.max_hp", 0);
        BindInt(hud, "battle.boss.status", 0);
        BindText(hud, "battle.boss.status_label", "");
        BindInt(hud, "battle.boss.hp_percent", 0);
    }
    return complete;
}

constexpr u16 kCommandClut = 0x7808;
constexpr u16 kSelectedCommandClut = 0x7809;
static_assert(kStatusPalettes == kCommandClut - kNormalClut);
constexpr int kCommandSize = 16;
constexpr int kMarkWidth = 6;
constexpr int kMarkHeight = 5;
constexpr int kGaugeV = 216;
constexpr int kGaugeSpan = kPixelCell - 1;
constexpr int kGaugeBottom = kGaugeV + kGaugeSpan;
constexpr int kGaugeRow = kStatusPalettes * kStatusBand;
constexpr u16 kHealthClut = 0x780b;
constexpr u16 kAbilityClut = 0x780e;
constexpr int kHealthU = 128;
constexpr int kAbilityU = 144;
constexpr int kDamageU = 152;

struct BattleTile {
    StrView atlas{};
    i32 u = 0;
    i32 v = 0;
};

// The enlarged selection and its shrinking predecessor can use different pages
// in the same frame.
[[nodiscard]] BattleTile CommandTile(u16 page, i32 row, i32 u, i32 v, i32 w, i32 h) {
    struct Strip {
        u16 page;
        i32 x, y, size, count, atlas_y;
    };
    constexpr Strip kStrips[] = {{20, 0, 224, 24, 7, 0}, {15, 56, 232, 16, 5, 48}};
    for (const auto& strip : kStrips) {
        if (page != strip.page || v != strip.y || w != strip.size || h != strip.size) continue;
        const i32 x = u - strip.x;
        if (x >= 0 && x < strip.count * strip.size && x % strip.size == 0)
            return {"game://ui/battle_commands.png", x, strip.atlas_y + row * strip.size};
    }
    return {};
}

[[nodiscard]] BattleTile BattleAtlasTile(u16 page, u16 clut, i32 u, i32 v, i32 w, i32 h) {
    if (clut < kNormalClut || clut > kSelectedCommandClut) return {};
    const i32 palette = clut - kNormalClut;
    if (palette >= kStatusPalettes) return CommandTile(page, palette - kStatusPalettes, u, v, w, h);
    if ((page != kFontPage && page != kTextPage) || u < 0 || u + w > kTextureExtent) return {};
    constexpr auto kStatus = "game://ui/battle_status.png";
    const auto size = std::pair{w, h};
    if (v >= kLetterTop && v + h <= (kLetterTop + kStatusRows) &&
        (size == std::pair{kPixelCell, kPixelCell} || size == std::pair{kPixelCell, kLetterHeight}))
        return {kStatus, u, palette * kStatusBand + v - kLetterTop};
    if (v == kGaugeV && (size == std::pair{kCommandSize, kPixelCell} || size == std::pair{kMarkWidth, kMarkHeight}))
        return {kStatus, u, palette * kStatusBand + kStatusRows};
    return {};
}

bool CanProjectBattle(bool live, u32 mask, const UiFiles& files, u32 width, u32 height) {
    return live && (mask & kBitBattleHud) != 0u && SupportsPixelGrid(width, height, HookSystem::Policy().widescreen) &&
           HasAtlas(files, "ui/chrome/battle_commands.png", "legacy-cooked/ui/chrome/battle_commands.png") &&
           HasAtlas(files, "ui/chrome/battle_status.png", "legacy-cooked/ui/chrome/battle_status.png");
}

struct BattleArt {
    bool gauges;
    bool hand;
    bool digits;
};

// Older stock and mod sheets end before the gauge strip. Inspect the PNG
// dimensions in override order without decoding a full status sheet on every
// frame.
bool HasGaugeStrip(const UiFiles& files) {
    for (const char* path : {"ui/chrome/battle_status.png", "legacy-cooked/ui/chrome/battle_status.png"}) {
        sdk::FileStat info{};
        if (!files.StatFile(path, &info) || !info.exists) continue;
        constexpr std::array<u8, 8> kDimensions{0, 0, 1, 0, 0, 0, 2, 200}; // IHDR: 256 x 712
        std::array<u8, kDimensions.size()> dimensions{};
        usize read = 0;
        constexpr usize kPngDimensionsOffset = 16;
        return files.ReadRange(path, kPngDimensionsOffset, dimensions.data(), dimensions.size(), &read) &&
               read == dimensions.size() && dimensions == kDimensions;
    }
    return false;
}

bool IsBattleCell(const RecordedPrim& prim, usize vertices) noexcept {
    return (prim.bucket == psx::DrawBucket::GameUI || prim.bucket == psx::DrawBucket::TopFade) &&
           prim.vertex_count == kQuadCorners && prim.first_vertex <= vertices &&
           vertices - prim.first_vertex >= kQuadCorners;
}

// Walk the display list backwards so a glyph kept behind a moving panel also
// keeps its shadow behind it. Projected cells retain their original ordering.
bool CoveredBattleTile(const DisplayPageBuffer& page, usize index, const RecordedVertex& left,
                       const RecordedVertex& right) {
    auto projected = page.projected_ui.rbegin();
    for (usize i = index + 1; i < page.prims.size(); ++i) {
        if (projected != page.projected_ui.rend() && *projected == i) {
            ++projected;
            continue;
        }
        const auto& prim = page.prims[i];
        if (!IsBattleCell(prim, page.vertices.size())) continue;
        const auto& a = page.vertices[prim.first_vertex];
        const auto& b = page.vertices[prim.first_vertex + kLastCorner];
        // The native rail straddles the transparent upper edge of the gauge.
        if (left.v == kGaugeV && right.v == kGaugeBottom && a.y == left.y + 0.5f && b.y == left.y - 0.5f) continue;
        if (left.x < std::max(a.x, b.x) && right.x > std::min(a.x, b.x) && left.y < std::max(a.y, b.y) &&
            right.y > std::min(a.y, b.y))
            return true;
    }
    return false;
}

[[nodiscard]] BattleTile BattleGauge(const RecordedPrim& prim, const RecordedVertex& a, const RecordedVertex& b) {
    if (prim.bucket != psx::DrawBucket::GameUI || prim.tpage != kFontPage || b.u - a.u != kGaugeSpan || b.x <= a.x ||
        b.y - a.y != kGaugeSpan)
        return {};
    constexpr auto kStatus = "game://ui/battle_status.png";
    if (prim.clut == kHealthClut && a.u == kHealthU) return {kStatus, 0, kGaugeRow};
    if (prim.clut == kAbilityClut && a.u == kAbilityU) return {kStatus, kPixelCell, kGaugeRow};
    if (prim.clut == kHealthClut && a.u == kDamageU) return {kStatus, (2 * kPixelCell), kGaugeRow};
    return {};
}

[[nodiscard]] BattleTile BattleMenuTile(const BattleArt& art, const RecordedPrim& prim, i32 u, i32 v, i32 w, i32 h);

[[nodiscard]] BattleTile ReadBattleTile(const BattleArt& art, const RecordedPrim& prim, const RecordedVertex& a,
                                        const RecordedVertex& b) {
    if (!prim.textured || (a.r != kDimTint && a.r != kNeutralTint) || a.r != a.g || a.r != a.b) return {};
    if (prim.twin != psx::GPURegisters::kDefaultWindow) return {};
    if (art.gauges && a.v == kGaugeV && b.v == kGaugeBottom) return BattleGauge(prim, a, b);
    // Resizing command icons sample half-texel boundaries differently from a
    // document image.
    if (b.x - a.x != b.u - a.u || b.y - a.y != b.v - a.v) return {};
    const auto u = static_cast<i32>(a.u);
    const auto v = static_cast<i32>(a.v);
    const auto w = static_cast<i32>(b.u - a.u);
    const auto h = static_cast<i32>(b.v - a.v);
    if (prim.bucket == psx::DrawBucket::TopFade || v == 0) return BattleMenuTile(art, prim, u, v, w, h);
    return BattleAtlasTile(prim.tpage, prim.clut, u, v, w, h);
}

bool BindBattleTiles(const ScreenBindings& hud, DisplayPageBuffer& page, const UiFiles& files) {
    const BattleArt art{HasGaugeStrip(files),
                        HasAtlas(files, "ui/chrome/cursor_hand.png", "legacy-cooked/ui/chrome/cursor_hand.png"),
                        HasAtlas(files, "ui/chrome/camp_cells.png", "legacy-cooked/ui/chrome/camp_cells.png")};
    for (usize index = page.prims.size(); index-- > 0;) {
        const auto& prim = page.prims[index];
        if (!IsBattleCell(prim, page.vertices.size())) continue;
        const auto& a = page.vertices[prim.first_vertex];
        const auto& b = page.vertices[prim.first_vertex + kLastCorner];
        if (InsideUiClip(prim, a, b) && !ReadBattleTile(art, prim, a, b).atlas.empty() &&
            !CoveredBattleTile(page, index, a, b))
            page.projected_ui.push_back(index);
    }
    std::ranges::reverse(page.projected_ui);
    usize row = 0;
    for (const usize index : page.projected_ui) {
        const auto& prim = page.prims[index];
        const auto& a = page.vertices[prim.first_vertex];
        const auto& b = page.vertices[prim.first_vertex + kLastCorner];
        const auto tile = ReadBattleTile(art, prim, a, b);
        const auto w = static_cast<i32>(b.u - a.u);
        const auto h = static_cast<i32>(b.v - a.v);
        const Str prefix = std::format("battle.tiles[{}].", row++);
        BindText(hud, prefix + "src", Str{tile.atlas});
        BindText(hud, prefix + "rect", std::format("{} {} {} {}", tile.u, tile.v, w, h));
        BindInt(hud, prefix + "x", static_cast<i32>(a.x));
        BindInt(hud, prefix + "y", static_cast<i32>(a.y));
        BindInt(hud, prefix + "w", static_cast<i32>(b.x - a.x));
        BindInt(hud, prefix + "h", h);
        BindBool(hud, prefix + "dim", a.r == kDimTint);
    }
    return !page.projected_ui.empty() && hud.accepted;
}

void ProjectBattleTiles(const ScreenBindings& hud, DisplayPageBuffer* page, const UiFiles& files) {
    // The ordering table still owns bevels and targeting. Only claim confirmed
    // document draws.
    const bool projected = page && BindBattleTiles(hud, *page, files);
    BindInt(hud, "battle.tiles.size", projected ? static_cast<i64>(page->projected_ui.size()) : 0);
    BindBool(hud, "battle.projected", projected && hud.accepted);
    if (projected && hud.accepted) {
        page->projected_ui_mask = kBitBattleHud;
    } else if (page) {
        page->ClearUIProjection();
    }
}

bool BindBattleHud(const ScreenBindings& hud, const UiRmlBridge& bridge, const auto& resolve_enemy,
                   const WorldState& world, bool active, bool party_ready) {
    BindText(hud, "battle.label.phase", bridge.ResolveUiText("ui.battle.phase", "Phase", "フェーズ"));
    BindText(hud, "battle.label.attack", bridge.ResolveUiText("ui.battle.cmd.attack", "Attack", "こうげき"));
    BindText(hud, "battle.label.ability", bridge.ResolveUiText("ui.battle.cmd.ability", "Ability", "とくぎ"));
    BindText(hud, "battle.label.item", bridge.ResolveUiText("ui.battle.cmd.item", "Item", "アイテム"));
    BindText(hud, "battle.label.gene", bridge.ResolveUiText("ui.battle.cmd.gene", "Splice Gene", "ジーン"));
    BindText(hud, "battle.label.defend", bridge.ResolveUiText("ui.battle.cmd.defend", "Defend", "ぼうぎょ"));
    BindText(hud, "battle.label.dragon_genes",
             bridge.ResolveUiText("ui.battle.dragon_genes", "Dragon Gene Splicing", "ドラゴン変身"));

    BindText(hud, "battle.label.round", bridge.ResolveUiText("ui.battle.round", "Round", "ターン"));
    BindText(hud, "battle.label.examine", bridge.ResolveUiText("ui.battle.cmd.examine", "Examine", "見る"));
    BindText(hud, "battle.label.auto", bridge.ResolveUiText("ui.battle.cmd.auto", "Auto", "オート"));
    BindText(hud, "battle.label.run", bridge.ResolveUiText("ui.battle.cmd.run", "Run", "逃げる"));

    const bool enemies_ready = BindBattleEnemies(hud, bridge, resolve_enemy, world);
    const bool whelp = world.party_count == 1u && world.party[0].id == CHAR_ID_WHELP && world.party[0].max_hp != 0u;
    const bool live =
        active && (party_ready || whelp) && enemies_ready && g_GameMode == GAME_MODE_BATTLE && world.round != 0u;
    const auto command = live ? ReadBattleHUD(world) : BattleHUDState{};
    BindInt(hud, "battle.round", world.round);
    BindText(hud, "battle.command_phase", Str{command.phase});
    BindText(hud, "battle.selected_command", Str{command.command});
    BindInt(hud, "battle.active_member", command.actor);
    BindInt(hud, "battle.selected_enemy", command.enemy);

    BindBattleLists(hud, command.phase);
    const bool ready =
        command.ready && hud.accepted &&
        (whelp || (g_Game.members[g_Battle.member_index].u.turn.action_flags.value & BATTLER_ACTION_DRAGON_FORM) == 0u);
    BindBool(hud, "battle.ready", ready);
    // The party and enemy panels persist through action resolution and command
    // submenus.
    return live && hud.accepted && g_Battle.phase.mode != BATTLE_MODE_RESULT;
}

void BindCampEquipment(const auto& ui, const MenuPanelItems& list) {
    const u8 id = g_SaveData.party.order[PARTY_ORDER_FIELD][list.cursor];
    const auto& gear = g_SaveData.characters[g_CharSlot[id]].equip;
    const std::array ids{gear.weapon, gear.shield, gear.helmet, gear.armor, gear.accessories[0], gear.accessories[1]};
    constexpr std::array<u8, EQUIP_SLOT_COUNT> kCategories{ITEM_CATEGORY_WEAPON,    ITEM_CATEGORY_ARMOR,
                                                           ITEM_CATEGORY_ARMOR,     ITEM_CATEGORY_ARMOR,
                                                           ITEM_CATEGORY_ACCESSORY, ITEM_CATEGORY_ACCESSORY};
    for (usize slot = 0; slot < ids.size(); ++slot) {
        const Str name = ReadItemName(kCategories[slot], ids[slot]);
        if (name.empty()) {
            BindInt(ui, "camp.equipment.size", 0);
            return;
        }
        const Str prefix = std::format("camp.equipment[{}].", slot);
        BindInt(ui, prefix + "id", ids[slot]);
        BindInt(ui, prefix + "category", kCategories[slot]);
        BindText(ui, prefix + "name", name);
        BindBool(ui, prefix + "selected", slot == list.group);
    }
    BindInt(ui, "camp.equipment.size", EQUIP_SLOT_COUNT);
}

void BindCampAbilities(const auto& ui, const MenuPanelAbilities* list) {
    const u8* ids = list ? Party_GetAbilities(list->member, list->ability_type, 0) : g_SaveData.ability_stock;
    const u32 slots = list ? CHARACTER_ABILITY_COUNT : ABILITY_STOCK_SLOT_COUNT;
    const u8 caster = list ? g_CharSlot[g_SaveData.party.order[PARTY_ORDER_FIELD][list->member]] : 0;
    const u32 limit = HOOK_TABLE_COUNT(spells, ABILITY_COUNT);
    u32 count = 0;
    for (u32 slot = 0; slot < slots; ++slot) {
        const u8 id = ids[slot];
        if (!id || id >= limit) continue;
        const volatile Ability& ability = g_Abilities[id];
        std::array<u8, ABILITY_NAME_LENGTH> bytes{};
        std::copy_n(ability.name, bytes.size(), bytes.begin());
        const Str name = DecodeBof3Name(bytes.data(), bytes.size());
        if (name.empty()) continue;
        const Str prefix = std::format("camp.abilities[{}].", count++);
        BindInt(ui, prefix + "id", id);
        BindInt(ui, prefix + "slot", slot);
        BindText(ui, prefix + "name", name);
        BindInt(ui, prefix + "ap_cost", list ? Char_AbilityGetCost(caster, id, 0) : ability.cost);
        BindBool(ui, prefix + "selected", list && slot == list->cursor);
    }
    BindInt(ui, "camp.abilities.size", count);
}

struct MenuTile {
    StrView source{};
    i32 u{}, v{}, width{}, height{};
    i32 inset_x{}, inset_y{};
};

constexpr int kEntryBytes = 4;
constexpr int kPortraitInset = 3;
constexpr int kOpeningWidth = 36;
constexpr int kOpeningHeight = 43;
constexpr int kPortraitWidth = 40;
constexpr int kPortraitHeight = 48;
constexpr StrView kCells = "game://ui/camp_cells.png";
constexpr int kDigitFirst = 120;
constexpr int kDigitLast = 208;
constexpr int kSlotDigitV = 240;
constexpr int kSlotFirst = 24;
constexpr int kSlotLast = 40;
constexpr u16 kSlotClut = 0x7801;

// The opaque frame covers the outer portrait pixels. Only the exposed opening
// belongs above it.
[[nodiscard]] MenuTile CampPortrait(u16 clut, i32 u, i32 v) {
    for (usize id = 0; id <= CHAR_ID_PECO; ++id) {
        const auto* entry = &g_MenuPortraitAtlasStart[id * kEntryBytes];
        if (std::cmp_equal(u, entry[0]) && std::cmp_equal(v, entry[1]) &&
            clut == getClut(entry[2], 480 + entry[kPortraitInset]))
            return {kPartyPortraitSrc[id], kPortraitInset, kPortraitInset, kOpeningWidth,
                    kOpeningHeight,        kPortraitInset, kPortraitInset};
    }
    return {};
}

[[nodiscard]] MenuTile CampLatinTile(i32 u, i32 v) {
    if (v >= kLetterTop && v <= kLetterBottom && u >= 0 && u <= kLatinWidth - kPixelCell)
        return {kLatinAtlas, u, v, kPixelCell, kLetterHeight};
    return {};
}

[[nodiscard]] MenuTile CampFontTile(u16 clut, i32 u, i32 v, i32 width, i32 height) {
    if (clut == kNormalClut && width == kPixelCell) {
        if (height == kLetterHeight) return CampLatinTile(u, v);
        if (height == kPixelCell && v == 0 && u >= kDigitFirst && u <= kDigitLast)
            return {kCells, u - (kDigitFirst - 2 * kPixelCell), kPixelCell, kPixelCell, kPixelCell};
    }
    if (clut == kSlotClut && v == kSlotDigitV && u >= kSlotFirst && u <= kSlotLast && width == kPixelCell &&
        height == kPixelCell)
        return {kCells, u - kPixelCell, 0, kPixelCell, kPixelCell};
    return {};
}

[[nodiscard]] MenuTile MenuItemIcon(u16 clut, i32 u) {
    constexpr u16 kItemClut = 0x780c;
    constexpr u16 kAlternateClut = 0x780e;
    constexpr int kSpecialFirst = 216;
    constexpr int kSpecialOffset = 176;
    constexpr int kIconsFirst = 56;
    constexpr int kIconsEnd = 184;
    constexpr std::array<int, 3> kAlternateIcons{1, 3, 15};
    if (clut == kItemClut && (u == kSpecialFirst || u == kSpecialFirst + kPixelCell))
        return {kCells, u - kSpecialOffset, 0, kPixelCell, kPixelCell};
    if (u < kIconsFirst || u >= kIconsEnd) return {};
    const auto icon = (u - kIconsFirst) / kPixelCell;
    const auto palette = std::ranges::contains(kAlternateIcons, icon) ? kAlternateClut : kItemClut;
    if (clut == palette) return {"game://ui/icons_8x8.png", u - kIconsFirst, 0, kPixelCell, kPixelCell};
    return {};
}

// The trade panel uses the same compact digits with a second palette for
// unavailable stock.
[[nodiscard]] MenuTile MenuListCell(u16 clut, i32 u, i32 v) {
    constexpr int kPriceFirst = 80;
    constexpr int kPriceEnd = 136;
    constexpr int kIconRow = 248;
    if (clut == kNormalClut || clut == kMutedClut) {
        const i32 row = clut == kNormalClut ? 16 : 24;
        if (v == 0 && (u == kPriceFirst || (u >= kDigitFirst && u <= kDigitLast)))
            return {kCells, u - kPriceFirst, row, kPixelCell, kPixelCell};
        if (v == kPixelCell && u == kDigitLast) return {kCells, kPriceEnd, row, kPixelCell, kPixelCell};
    }
    if (v == kIconRow) return MenuItemIcon(clut, u);
    return {};
}

enum class MenuLayer : u8 { Camp, List, Cursor, Shop, Card };

[[nodiscard]] bool IsMenuList(MenuLayer layer) {
    static constexpr std::array kListLayers{MenuLayer::List, MenuLayer::Shop};
    return std::ranges::contains(kListLayers, layer);
}

[[nodiscard]] MenuLayer CampLayer(CampView view) {
    if (view == CampView::Main) return MenuLayer::Camp;
    if (view == CampView::Auxiliary) return MenuLayer::List;
    switch (g_MenuStep.step) {
    case MENU_START_STEP_ITEMS:
    case MENU_START_STEP_SKILLS:
    case MENU_START_STEP_EQUIP:
        return MenuLayer::List;
    default:
        return MenuLayer::Cursor;
    }
}

[[nodiscard]] MenuTile CampCommand(u16 page, u16 clut, i32 u, i32 v) {
    constexpr int kCommandRow = 232;
    constexpr int kCampIconV = 208;
    constexpr int kCommandStart = 56;
    constexpr int kCommandEnd = 232;
    constexpr int kNormalBand = 48;
    constexpr int kActiveBand = kNormalBand + kCommandSize;
    if (page == kWindowPage && clut == kSelectedCommandClut && u == kCommandEnd && v == kCampIconV)
        return {"game://ui/camp_cells.png", 0, 0, kCommandSize, kCommandSize};
    if (page == kFontPage && (clut == kCommandClut || clut == kSelectedCommandClut) && v == kCommandRow &&
        u >= kCommandStart && u <= kCommandEnd)
        return {"game://ui/battle_commands.png", u - kCommandStart, clut == kCommandClut ? kNormalBand : kActiveBand,
                kCommandSize, kCommandSize};
    return {};
}

[[nodiscard]] MenuTile MenuHand(const RecordedPrim& prim, i32 u, i32 v, i32 w, i32 h) {
    if (prim.tpage == kFontPage && prim.clut == kAccentClut && u == kHandU && v == kHandV && w == kHandWidth &&
        h == kHandHeight)
        return {"game://ui/cursor_hand.png", 0, 0, w, h};
    return {};
}

[[nodiscard]] MenuTile ReadMenuFont(const RecordedPrim& prim, i32 u, i32 v, i32 w, i32 h, bool list, bool extended) {
    const auto font = CampFontTile(prim.clut, u, v, w, h);
    if (!font.source.empty() || !list) return font;
    if (extended && w == kPixelCell && h == kPixelCell) return MenuListCell(prim.clut, u, v);
    if (w == kPixelCell && h == kLetterHeight) {
        const auto status = BattleAtlasTile(prim.tpage, prim.clut, u, v, w, h);
        if (!status.atlas.empty()) return {status.atlas, status.u, status.v, w, h};
    }
    return {};
}

[[nodiscard]] MenuTile CardTile(const RecordedPrim& prim, const RecordedVertex& a, i32 w, i32 h) {
    const auto u = static_cast<i32>(a.u);
    const auto v = static_cast<i32>(a.v);
    if (a.r != kNeutralTint) return {};
    if (prim.tpage == kWindowPage && w == kPortraitWidth && h == kPortraitHeight) {
        // SAVE_DrawSlot advances portraits by 41 pixels behind 40-pixel frame
        // openings.
        constexpr i32 kFirstPortrait = 134;
        constexpr i32 kPortraitPitch = 41;
        const auto offset = static_cast<i32>(a.x) - kFirstPortrait;
        if (offset < 0 || offset > 2 * kPortraitPitch || offset % kPortraitPitch != 0) return {};
        auto tile = CampPortrait(prim.clut, u, v);
        tile.u = kPortraitInset - offset / kPortraitPitch;
        tile.inset_x = tile.u;
        return tile;
    }
    if (prim.tpage != kFontPage && prim.tpage != kTextPage) return {};
    auto tile = CampFontTile(prim.clut, u, v, w, h);
    // The slot frame overlaps the last column of the slot number.
    if (tile.width == kPixelCell && prim.clut == kSlotClut) --tile.width;
    return tile;
}

[[nodiscard]] BattleTile BattleMenuTile(const BattleArt& art, const RecordedPrim& prim, i32 u, i32 v, i32 w, i32 h) {
    MenuTile tile{};
    if (prim.bucket == psx::DrawBucket::TopFade && art.hand) tile = MenuHand(prim, u, v, w, h);
    if (prim.bucket == psx::DrawBucket::GameUI && art.digits && prim.tpage == kTextPage && v == 0 && h == kPixelCell)
        tile = CampFontTile(prim.clut, u, v, w, h);
    return tile.source.empty() ? BattleTile{} : BattleTile{tile.source, tile.u, tile.v};
}

[[nodiscard]] MenuTile ReadMenuTile(const RecordedPrim& prim, const RecordedVertex& a, const RecordedVertex& b,
                                    MenuLayer layer, bool extended) {
    const auto u = static_cast<i32>(a.u);
    const auto v = static_cast<i32>(a.v);
    const auto w = static_cast<i32>(b.u - a.u);
    const auto h = static_cast<i32>(b.v - a.v);
    if (prim.bucket == psx::DrawBucket::TopFade) return MenuHand(prim, u, v, w, h);
    if (prim.bucket != psx::DrawBucket::GameUI || layer == MenuLayer::Cursor) return {};
    if (layer == MenuLayer::Card) return CardTile(prim, a, w, h);
    if (layer != MenuLayer::Shop) {
        if (prim.tpage == kWindowPage && w == kPortraitWidth && h == kPortraitHeight)
            return CampPortrait(prim.clut, u, v);
        if (w == kCommandSize && h == kCommandSize) return CampCommand(prim.tpage, prim.clut, u, v);
    }
    if (prim.tpage != kFontPage && prim.tpage != kTextPage) return {};
    return ReadMenuFont(prim, u, v, w, h, IsMenuList(layer), extended);
}

[[nodiscard]] bool HasQuadVertices(const DisplayPageBuffer& page, const RecordedPrim& prim) {
    return prim.vertex_count == kQuadCorners && prim.first_vertex <= page.vertices.size() &&
           page.vertices.size() - prim.first_vertex >= kQuadCorners;
}

[[nodiscard]] bool IsMenuQuad(const DisplayPageBuffer& page, const RecordedPrim& prim) {
    return prim.textured && HasQuadVertices(page, prim) && prim.twin == psx::GPURegisters::kDefaultWindow;
}

// The translucent title passes over the command row during slides. The panel
// state can advance before the visible page, so check the displayed row as
// well.
[[nodiscard]] bool HasSettledCampRow(const DisplayPageBuffer& page) {
    const auto& icons = g_UIPanelTasks[kCampIcons];
    if (icons.state != 0) return false;
    return std::ranges::any_of(page.prims, [&page, row_y = icons.pos.vy](const RecordedPrim& prim) {
        if (prim.bucket != psx::DrawBucket::GameUI || !IsMenuQuad(page, prim)) return false;
        const auto& a = page.vertices[prim.first_vertex];
        const auto& b = page.vertices[prim.first_vertex + kLastCorner];
        return a.y == row_y && b.x - a.x == kCommandSize && b.y - a.y == kCommandSize &&
               !CampCommand(prim.tpage, prim.clut, static_cast<i32>(a.u), static_cast<i32>(a.v)).source.empty();
    });
}

// A quantity dialog covers the stock list before the trade state changes.
// The tiled top edge has a three-pixel border. Checking the full eight pixels
// would put the selected item's shadow in front of its raised text.
[[nodiscard]] bool MenuPanelCovers(const RecordedPrim& prim, const RecordedVertex& left, const RecordedVertex& a) {
    constexpr int kCornerWidth = 24;
    constexpr int kFrameTop = 192;
    constexpr int kFrameOverlap = 3;
    if (prim.twin != psx::GPURegisters::kDefaultWindow) return true;
    return prim.tpage == kWindowPage && prim.clut == kFrameClut && left.u < kCornerWidth && left.v == kFrameTop &&
           a.y < left.y + kFrameOverlap;
}

[[nodiscard]] bool CoveredMenuTile(const DisplayPageBuffer& page, usize index, bool command, const RecordedVertex& a,
                                   const RecordedVertex& b) {
    return std::ranges::any_of(std::span{page.prims}.subspan(index + 1), [&](const RecordedPrim& prim) {
        if (!HasQuadVertices(page, prim)) return false;
        const auto& left = page.vertices[prim.first_vertex];
        const auto& right = page.vertices[prim.first_vertex + kLastCorner];
        // The untextured cursor frame crosses the portrait as the party slides in.
        if (a.x >= std::max(left.x, right.x) || b.x <= std::min(left.x, right.x) || a.y >= std::max(left.y, right.y) ||
            b.y <= std::min(left.y, right.y))
            return false;
        if (!prim.textured) return true;
        // A selected row raises the foreground two pixels above its shadow.
        // Leave the shadow below native target colors for AP costs and quantities.
        if (prim.clut == kAccentClut && left.x == a.x && left.y + 2 == a.y && left.u == a.u && left.v == a.v)
            return true;
        return command || MenuPanelCovers(prim, left, a);
    });
}

[[nodiscard]] bool HasMenuAtlas(const auto& vfs, StrView source) {
    const auto name = source.substr(sizeof("game://ui/") - 1);
    return HasAtlas(vfs, std::format("ui/chrome/{}", name).c_str(),
                    std::format("legacy-cooked/ui/chrome/{}", name).c_str());
}

void BindMenuTile(const ScreenBindings& hud, StrView model, usize index, const MenuTile& tile,
                  const RecordedVertex& a) {
    const Str prefix = std::format("{}.tiles[{}].", model, index);
    BindText(hud, prefix + "src", Str{tile.source});
    BindText(hud, prefix + "rect", std::format("{} {} {} {}", tile.u, tile.v, tile.width, tile.height));
    BindInt(hud, prefix + "x", static_cast<i32>(a.x) + tile.inset_x);
    BindInt(hud, prefix + "y", static_cast<i32>(a.y) + tile.inset_y);
    BindInt(hud, prefix + "w", tile.width);
    BindInt(hud, prefix + "h", tile.height);
    BindBool(hud, prefix + "dim", a.r == kDimTint);
}

[[nodiscard]] bool IsUnscaledCell(const RecordedVertex& a, const RecordedVertex& b) {
    return a.r == a.g && a.r == a.b && (a.r == kDimTint || a.r == kNeutralTint) && b.x - a.x == b.u - a.u &&
           b.y - a.y == b.v - a.v && a.x >= 0 && a.y >= 0 && b.x <= kStageWidth && b.y <= kStageHeight;
}

bool MenuFading(const DisplayPageBuffer& page) {
    // A native fade must also darken menu glyphs and the hand.
    return std::ranges::any_of(
        page.prims, [](const RecordedPrim& prim) { return prim.bucket == psx::DrawBucket::TopFade && !prim.textured; });
}

// The name immediately follows the portrait in each party row. Its final
// scanline lies beneath the frame even when the roster moves to the other side
// of a list.
bool ClipNameShadow(const DisplayPageBuffer& page, usize index, const MenuTile& tile, const RecordedVertex& a) {
    if (tile.height != kLetterHeight || tile.width != kPixelCell) return false;
    while (index) {
        const auto& prim = page.prims[--index];
        if (!IsMenuQuad(page, prim)) return false;
        if (prim.tpage == kTextPage) continue;
        const auto& portrait = page.vertices[prim.first_vertex];
        return prim.tpage == kWindowPage && a.y == portrait.y + 2 && a.x < portrait.x &&
               page.vertices[prim.first_vertex + kLastCorner].x == portrait.x + kPortraitWidth;
    }
    return false;
}

// Menu state advances before the displayed port or slot panel finishes sliding.
[[nodiscard]] bool HasSettledCardPanel(const DisplayPageBuffer& page) {
    constexpr int kPortU = 168;
    constexpr int kPortV = 240;
    constexpr int kPortX = 105;
    constexpr int kPortY = 81;
    constexpr int kSlotU = 120;
    constexpr int kSlotV = 144;
    constexpr int kSlotX = 48;
    constexpr int kSlotY = 54;
    constexpr int kRowStride = 56;
    constexpr int kVisibleSlots = 3;
    u32 frames = 0;
    for (const auto& prim : page.prims) {
        if (prim.bucket != psx::DrawBucket::GameUI || prim.tpage != kWindowPage || !IsMenuQuad(page, prim)) continue;
        const auto& a = page.vertices[prim.first_vertex];
        if (prim.clut == kSelectedCommandClut && a.u == kPortU && a.v == kPortV && a.x == kPortX && a.y == kPortY)
            return true;
        if (prim.clut == kFrameClut && a.u == kSlotU && a.v == kSlotV && a.x == kSlotX &&
            a.y == kSlotY + frames * kRowStride)
            ++frames;
    }
    return frames == kVisibleSlots;
}

void BindMenuTiles(const ScreenBindings& hud, DisplayPageBuffer& page, const auto& vfs, MenuLayer layer,
                   StrView model) {
    if (layer == MenuLayer::Camp && !HasSettledCampRow(page)) return;
    if (MenuFading(page)) return;
    // Older packs lack the price rows and still use the original icon color
    // conversion.
    constexpr int kCellSheetWidth = 144;
    constexpr int kCellSheetHeight = 32;
    const bool extended =
        IsMenuList(layer) && HasUiImage(vfs, "ui/chrome/camp_cells.png", "legacy-cooked/ui/chrome/camp_cells.png",
                                        kCellSheetWidth, kCellSheetHeight);
    StrView previous{};
    for (usize i = 0; i < page.prims.size(); ++i) {
        const auto& prim = page.prims[i];
        if (!IsMenuQuad(page, prim)) continue;
        const auto& a = page.vertices[prim.first_vertex];
        const auto& b = page.vertices[prim.first_vertex + kLastCorner];
        if (!IsUnscaledCell(a, b) || !InsideUiClip(prim, a, b)) continue;
        auto tile = ReadMenuTile(prim, a, b, layer, extended);
        if (tile.source.empty() || CoveredMenuTile(page, i, tile.width == kCommandSize, a, b)) continue;
        if (tile.source == kLatinAtlas) {
            if (hud.latin == LatinSheet::Missing) continue;
            tile.v = LatinRow(hud.latin, tile.v);
        } else if (tile.source != previous && !HasMenuAtlas(vfs, tile.source)) {
            page.ClearUIProjection();
            return;
        }
        previous = tile.source;
        if (ClipNameShadow(page, i, tile, a)) --tile.height;
        BindMenuTile(hud, model, page.projected_ui.size(), tile, a);
        page.projected_ui.push_back(i);
    }
}

void BindMenuProjection(const ScreenBindings& hud, DisplayPageBuffer* page, const auto& vfs, MenuLayer layer) {
    struct Target {
        StrView model;
        const char* size_key;
        const char* ready_key;
        u32 mask;
    };
    Target target{"camp", "camp.tiles.size", "camp.ready", kBitCampMenu};
    if (layer == MenuLayer::Shop) target = {"shop", "shop.tiles.size", "shop.ready", kBitShop};
    if (layer == MenuLayer::Card) {
        // The card summary tracks menu state independently of the visible page.
        target = {"save", "save.tiles.size", nullptr, kBitSaveBrowser};
        if (page && !HasSettledCardPanel(*page)) page = nullptr;
    }
    // The game retains input repeat, sounds, panel blending and every unprojected
    // primitive.
    if (page && hud.accepted) BindMenuTiles(hud, *page, vfs, layer, target.model);
    const usize count = page && hud.accepted ? page->projected_ui.size() : 0;
    BindInt(hud, target.size_key, static_cast<i64>(count));
    if (target.ready_key) BindBool(hud, target.ready_key, hud.accepted && count != 0);
    if (page) {
        if (count && hud.accepted)
            page->projected_ui_mask = target.mask;
        else
            page->ClearUIProjection();
    }
}

void BindCampMain(const auto& ui, const UiRmlBridge& bridge) {
    // The last command is available only where the party can camp.
    const std::array labels{bridge.ResolveUiText("ui.camp.items", "Items", "アイテム"),
                            bridge.ResolveUiText("ui.camp.abilities", "Abilities", "とくぎ"),
                            bridge.ResolveUiText("ui.camp.equipment", "Equipment", "装備"),
                            bridge.ResolveUiText("ui.camp.formation", "Formation", "隊列"),
                            bridge.ResolveUiText("ui.camp.status", "Status", "ステータス"),
                            bridge.ResolveUiText("ui.camp.config", "Config", "設定"),
                            bridge.ResolveUiText("ui.camp.camp", "Camp", "キャンプ")};
    static_assert(labels.size() == kCampCommandCount);
    for (usize index = 0; index < labels.size(); ++index) {
        const Str prefix = std::format("camp.commands[{}].", index);
        BindText(ui, prefix + "name", labels[index]);
        BindBool(ui, prefix + "selected", index == g_MenuSelectRow);
        BindBool(ui, prefix + "disabled", index + 1 == labels.size() && g_UIPanelTasks[kCampIcons].v.pick.disabled);
    }
    BindInt(ui, "camp.commands.size", labels.size());
    BindText(ui, "camp.active_tab", labels[g_MenuSelectRow]);
    BindText(ui, "camp.label.genes", bridge.ResolveUiText("ui.camp.genes", "Dragon Genes", "ドラゴンジーン"));
    BindText(ui, "camp.label.stock", bridge.ResolveUiText("ui.camp.stock", "Ability stock", "ストック"));
    BindInt(ui, "camp.genes.size", BindFoundDragonGenes(ui, "camp.genes"));
}

void BindCampMenu(const auto& ui, const UiRmlBridge& bridge, CampView view) {
    const auto& panel = g_UIPanelTasks[MENU_START_PANEL_ITEMS].v.items;
    const auto& skills = g_UIPanelTasks[kCampSkills].v.abilities;
    const bool main = view == CampView::Main;
    if (main) {
        BindCampMain(ui, bridge);
    } else {
        BindInt(ui, "camp.genes.size", 0);
        BindInt(ui, "camp.commands.size", 0);
    }
    if (view == CampView::Inventory) {
        const u8 cat = panel.group;
        BindInt(ui, "camp.item_category", cat);
        BindText(ui, "camp.item_category_label",
                 bridge.ResolveUiText(std::format("ui.camp.cat.{}", cat), kCampCategoryLabels[cat],
                                      kCampCategoryLabelsJa[cat]));
        BindInt(ui, "camp.items.size",
                BindInventorySlice(ui, cat, std::max(INV_VITAL_ITEM_SLOTS, INV_SLOTS_PER_CATEGORY), "camp.items",
                                   panel.cursor));
    } else {
        BindInt(ui, "camp.items.size", 0);
    }
    if (view == CampView::Equipment) {
        BindCampEquipment(ui, panel);
    } else {
        BindInt(ui, "camp.equipment.size", 0);
    }
    if (main || view == CampView::Abilities) {
        BindCampAbilities(ui, main ? nullptr : &skills);
    } else {
        BindInt(ui, "camp.abilities.size", 0);
    }
    if (view == CampView::Equipment || view == CampView::Abilities) {
        const u8 member = view == CampView::Equipment ? panel.cursor : skills.member;
        BindText(ui, "camp.member", bridge.ResolveCharacterName(g_SaveData.party.order[PARTY_ORDER_FIELD][member]));
    }
}

[[nodiscard]] i64 ReadShopPrice(u8 category, u8 id, bool selected) {
    if (selected && g_MenuStep.state >= kChooseQuantity) return g_ShopItemPrice;
    if (g_MenuStep.sub_step == kShopSell)
        return Shop_GetSellPrice(static_cast<ItemCategory>(category), id, g_ShopSellOnlyMode);
    u16 price = 0;
    switch (category) {
    case ITEM_CATEGORY_ITEM:
        price = g_Items[id].price;
        break;
    case ITEM_CATEGORY_WEAPON:
        price = g_Weapons[id].price;
        break;
    case ITEM_CATEGORY_ARMOR:
        price = g_Armors[id].price;
        break;
    case ITEM_CATEGORY_ACCESSORY:
        price = g_Accessories[id].price;
        break;
    default:
        return 0;
    }
    const auto discounted = Shop_ApplyPercent(price, g_UIPanelTasks[kShopBuyList].v.stock.price_percent);
    return HOOK_SHOP_CLAMP_PRICE(HOOK_VALUE(HOOK_PRICE_BUY, discounted, category, id));
}

void BindShopRows(const auto& ui, const ShopStock* goods) {
    const auto& sell = g_UIPanelTasks[kShopSellList].v.items;
    const auto& stock = g_UIPanelTasks[kShopBuyList].v.stock;
    const u32 slots = goods ? goods->item_count : INV_SLOTS_PER_CATEGORY;
    const u8 cursor = goods ? stock.cursor : sell.cursor;
    u32 count = 0;
    for (u32 slot = 0; slot < slots; ++slot) {
        const u8 category = goods ? goods->slots[slot].item_type : sell.group;
        if (category >= ITEM_STANDARD_CATEGORY_COUNT) continue;
        const u8 id = goods ? goods->slots[slot].item_index : g_SaveData.inventory_ids[category][slot];
        if (!id) continue;
        const Str name = ReadItemName(category, id);
        if (name.empty()) continue;
        const auto held = goods ? Item_Count(category, id, 0) : g_SaveData.inventory_counts[category][slot];
        if (!goods && (!held || !Item_PassesTest(ITEM_TEST_SELLABLE, CHAR_ID_RYU_YOUNG, category, id))) continue;
        const Str prefix = std::format("shop.items[{}].", count++);
        BindInt(ui, prefix + "index", slot);
        BindInt(ui, prefix + "id", id);
        BindInt(ui, prefix + "category", category);
        BindText(ui, prefix + "name", name);
        BindInt(ui, prefix + "count", held);
        BindInt(ui, prefix + "price", ReadShopPrice(category, id, slot == cursor));
        BindBool(ui, prefix + "selected", slot == cursor);
    }
    BindInt(ui, "shop.items.size", count);
}

void BindShop(const auto& ui, const UiRmlBridge& bridge, bool active) {
    const bool command = active && ChoosingShopCommand();
    const bool buy = command ? g_ShopCommandCursor == 0 : g_MenuStep.sub_step == kShopBuy;
    const bool quantity = active && g_MenuStep.state >= kChooseQuantity;
    if (active && !command) {
        BindShopRows(ui, buy ? &g_GameShopStock[g_ShopStockParam] : nullptr);
    } else {
        BindInt(ui, "shop.items.size", 0);
    }
    BindText(ui, "shop.title",
             buy ? bridge.ResolveUiText("ui.shop.buy", "Buy", "買う")
                 : bridge.ResolveUiText("ui.shop.sell", "Sell", "売る"));
    BindText(ui, "shop.owned", bridge.ResolveUiText("ui.shop.owned", "Owned", "所持数"));
    BindInt(ui, "shop.quantity", quantity ? g_ShopItemCount : 0);
    BindInt(ui, "shop.total", quantity ? static_cast<i64>(g_ShopItemPrice) * g_ShopItemCount : 0);
    BindBool(ui, "shop.confirm_open", active && g_MenuStep.state == kConfirmTrade);
    // The native shop owns transactions and the confirmation cursor.
    HookSystem::SetScreenReplacementReady(UiScreenId::Shop, false);
}

void BindFieldHudShared(const auto& ui, const WorldState& world, const Str& area_name, const Str& clock,
                        const auto& resolve_ui) {
    BindText(ui, "field.area_name", area_name);
    BindText(ui, "field.play_clock", clock);
    BindInt(ui, "field.currency", static_cast<i64>(world.zenny));
    BindInt(ui, "field.party_count", static_cast<i64>(world.party_count));
    BindText(ui, "field.label.play_time", resolve_ui("ui.field.play_time", "Play Time", "プレイ時間"));
    BindText(ui, "field.label.zenny", resolve_ui("ui.field.zenny", "Zenny", "ゼニー"));
    BindText(ui, "field.label.camp", resolve_ui("ui.field.camp", "Camp Menu", "キャンプ"));
    BindText(ui, "field.label.settings", resolve_ui("ui.field.settings", "Settings", "設定"));
}

void BindFieldReadiness(const ScreenBindings& hud, const WorldState& world, bool active, bool party_ready) {
    const auto button = ReadCampButton();
    BindText(hud, "field.camp_glyph", button.glyph);
    BindBool(hud, "field.can_camp", button.input != 0u);
    // The opening Whelp is level zero and cannot open camp during scripted
    // movement.
    const bool whelp = world.party_count == 1u && world.party[0].id == CHAR_ID_WHELP && world.party[0].max_hp != 0u &&
                       button.input != 0u;
    BindBool(hud, "field.ready",
             active && hud.accepted && (party_ready || whelp) && world.has_position &&
                 world.party_count == g_Game.party_size);
}

void BindFieldAndMenus(const ScreenBindings& hud, const UiRmlBridge& bridge, const WorldState& world,
                       u32 effective_mask, StrView active_screen, CampView camp, f64 play_seconds,
                       const Str& status_banner, const auto& resolve_ui) {
    if ((effective_mask & (kBitFieldHud | kBitCampMenu | kBitShop)) == 0u) return;
    const bool booted_in_game = (g_SysThreads[0].entry == Game_UpdateMain);
    const Str area_name = bridge.ResolveAreaDisplayName(world.area_id);
    const Str clock = FormatPlayClock(booted_in_game || world.has_position
                                          ? static_cast<f64>(world.play_frames) / GAME_CLOCK_THIRTIETHS_PER_SECOND
                                          : play_seconds);
    BindFieldHudShared(hud, world, area_name, clock, resolve_ui);
    if ((effective_mask & kBitCampMenu) != 0u) {
        const bool auxiliary = camp == CampView::Auxiliary;
        BindText(hud, "camp.label.title",
                 auxiliary ? (g_GameMode == GAME_MODE_SHISU ? "Shisu" : "Abilities")
                           : bridge.ResolveUiText("ui.camp.title", "Camp Menu", "キャンプ"));
        BindText(hud, "camp.area_name", area_name);
        BindText(hud, "camp.play_clock", clock);
        BindInt(hud, "camp.currency", world.zenny);
        BindText(hud, "camp.status", status_banner);
        BindCampMenu(hud, bridge, camp);
    }
    if ((effective_mask & kBitShop) != 0u) BindShop(hud, bridge, active_screen == "shop_menu");
}

} // namespace

bool bindings::CampVisible(const WorldState& world) noexcept {
    return ReadCampView(world) != CampView::None;
}

bool bindings::ShopVisible() noexcept {
    return ChoosingShopCommand() || HasShopList();
}

u32 UiRmlBridge::FieldCampInput() noexcept {
    return (HookSystem::ReplacedUiScreensMask() & kBitFieldHud) != 0u ? ReadCampButton().input : 0u;
}

Str UiRmlBridge::ResolveCharacterName(u32 character_id) const {
    if (m_i18n != nullptr && !m_vanilla) {
        const Str key = std::format("game.character.{}", character_id);
        const Str hit = m_i18n->Resolve(key);
        if (!hit.empty()) return hit;
    }
    if (Str live = ReadLiveCharacterName(character_id); !live.empty()) return live;
    if (character_id < kPartyNames.size()) return Str{kPartyNames[character_id]};
    return "Hero";
}

Str UiRmlBridge::ResolveLocalizedEnemyName(u32 enemy_type) const {
    if (m_i18n == nullptr || m_vanilla) return {};
    return m_i18n->Resolve(std::format("game.enemy.{}", enemy_type));
}

Str UiRmlBridge::ResolveEnemyName(u32 enemy_type) const {
    if (Str hit = ResolveLocalizedEnemyName(enemy_type); !hit.empty()) return hit;
    if (Str live = ReadLiveBattleEnemyName(std::numeric_limits<u32>::max(), enemy_type); !live.empty()) return live;
    return std::format("Foe {}", enemy_type);
}

void UiRmlBridge::BindGameplay(const sdk::HostServices& host_svc, const WorldState& world, u32 effective_mask,
                               f64 play_seconds, const Str& status_banner, DisplayPageBuffer* page) const {
    const auto ui = host_svc.UI();
    const auto resolve_ui = [&](StrView key, StrView en, StrView ja) -> Str { return ResolveUiText(key, en, ja); };
    const StrView active_screen = m_last_active_screen;
    ScreenBindings hud{ui, m_latin};
    const auto camp = active_screen == "camp_menu" ? ReadCampView(world) : CampView::None;
    BindFieldAndMenus(hud, *this, world, effective_mask, active_screen, camp, play_seconds, status_banner, resolve_ui);

    const u32 menu_mask = SupportsPixelGrid(m_viewport_w, m_viewport_h, true) ? m_last_mask : 0u;
    if ((effective_mask & kBitSaveBrowser) != 0u) {
        const bool active = active_screen == "save_browser" && (menu_mask & kBitSaveBrowser) != 0u;
        BindMenuProjection(hud, active ? page : nullptr, host_svc.VFS(), MenuLayer::Card);
    }
    if ((effective_mask & kBitShop) != 0u) {
        const bool active = active_screen == "shop_menu" && (menu_mask & kBitShop) != 0u;
        BindMenuProjection(hud, active ? page : nullptr, host_svc.VFS(), MenuLayer::Shop);
    }
    if ((effective_mask & (kBitFieldHud | kBitBattleHud | kBitCampMenu)) != 0u) {
        const bool party_ready = BindPartyRoster(hud, *this, world);
        if ((effective_mask & kBitCampMenu) != 0u) {
            const bool active = (party_ready || camp == CampView::Auxiliary) && camp != CampView::None &&
                                (menu_mask & kBitCampMenu) != 0u;
            BindMenuProjection(hud, active ? page : nullptr, host_svc.VFS(), CampLayer(camp));
        }
        if ((effective_mask & kBitFieldHud) != 0u) {
            BindFieldReadiness(hud, world, active_screen == "field_hud", party_ready);
        }
        if ((effective_mask & kBitBattleHud) != 0u) {
            const auto resolve_enemy = [&](u32 type) { return ResolveLocalizedEnemyName(type); };
            const bool active = active_screen == "battle_hud";
            BindInt(hud, "battle.frame_width", m_viewport_w);
            BindInt(hud, "battle.scale", m_viewport_h / kUiStageHeight);
            const bool live = BindBattleHud(hud, *this, resolve_enemy, world, active, party_ready);
            const bool project = CanProjectBattle(live, m_last_mask, host_svc.VFS(), m_viewport_w, m_viewport_h);
            ProjectBattleTiles(hud, project ? page : nullptr, host_svc.VFS());
        }
    }
}

} // namespace bof3::bridge
