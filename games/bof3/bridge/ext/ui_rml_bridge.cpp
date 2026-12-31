#include "games/bof3/bridge/ext/ui_rml_bridge.hpp"

#include <engine/sim/mod_gui.hpp>

#include "games/bof3/bridge/ext/hook_bridge.hpp"
#include "games/bof3/bridge/ext/text_i18n_bridge.hpp"
#include "games/bof3/bridge/host/port.h"
#include "games/bof3/bridge/scene/scene_classifier.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <vector>

extern "C" {
#include "area/map.h"
#include "battle/records.h"
#include "engine/state/mode/mode.h"
#include "game/character.h"
#include "game/game.h"
#include "game/gene.h"
#include "game/state.h"
#include "match/bss_aliases.h"
#include "menu/gameui.h"
#include "menu/save_data.h"
#include "slus/data.h"
#include "sys/sched.h"
}

namespace bof3::bridge {
namespace {

constexpr u32 kBitFieldHud = 1u << static_cast<u32>(UiScreenId::FieldHud);
constexpr u32 kBitBattleHud = 1u << static_cast<u32>(UiScreenId::BattleHud);
constexpr u32 kBitCampMenu = 1u << static_cast<u32>(UiScreenId::CampMenu);
constexpr u32 kBitDialogue = 1u << static_cast<u32>(UiScreenId::Dialogue);
constexpr u32 kBitShop = 1u << static_cast<u32>(UiScreenId::Shop);
constexpr u32 kBitTitle = 1u << static_cast<u32>(UiScreenId::Title);
constexpr u32 kBitSettings = 1u << static_cast<u32>(UiScreenId::Settings);
constexpr u32 kBitWorldMap = 1u << static_cast<u32>(UiScreenId::WorldMap);
constexpr u32 kBitFishing = 1u << static_cast<u32>(UiScreenId::Fishing);
constexpr u32 kBitFairyVillage = 1u << static_cast<u32>(UiScreenId::FairyVillage);
constexpr u32 kBitSaveBrowser = 1u << static_cast<u32>(UiScreenId::SaveBrowser);
constexpr u32 kBitModWidgets = 1u << static_cast<u32>(UiScreenId::ModWidgets);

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
    "game://ui/portrait_ryu.png",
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

[[nodiscard]] Str DecodeBof3Name(const u8* bytes, usize max_len) {
    if (bytes == nullptr || max_len == 0u) return {};
    Str out;
    out.reserve(max_len);
    for (usize i = 0u; i < max_len; ++i) {
        const u8 c = bytes[i];
        if (c == 0x00u) break;
        if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')) {
            out.push_back(static_cast<char>(c));
            continue;
        }
        switch (c) {
        case 0x20u:
        case 0xFFu:
            out.push_back(' ');
            break;
        case 0x3Au:
            out.push_back('(');
            break;
        case 0x3Bu:
            out.push_back(')');
            break;
        case 0x3Cu:
        case 0x8Du:
            out.push_back(',');
            break;
        case 0x3Du:
            out.push_back('-');
            break;
        case 0x3Eu:
            out.push_back('.');
            break;
        case 0x5Cu:
            out.push_back('?');
            break;
        case 0x5Du:
            out.push_back('!');
            break;
        case 0x8Bu:
            out.push_back('+');
            break;
        case 0x8Eu:
            out.push_back('\'');
            break;
        case 0x8Fu:
            out.push_back(':');
            break;
        default:
            break;
        }
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    const usize first = out.find_first_not_of(' ');
    if (first == Str::npos) return {};
    if (first > 0u) out.erase(0u, first);
    return out;
}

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

struct ScreenEntry {
    StrView id{};
    UiScreenId screen = UiScreenId::FieldHud;
    bool bridge_managed = true;
};

constexpr std::array<ScreenEntry, 12> kOverlayScreens{{
    {"field_hud", UiScreenId::FieldHud, true},
    {"battle_hud", UiScreenId::BattleHud, true},
    {"camp_menu", UiScreenId::CampMenu, true},
    {"dialogue_overlay", UiScreenId::Dialogue, true},
    {"shop_menu", UiScreenId::Shop, true},
    {"title_screen", UiScreenId::Title, false},
    {"settings_and_mods", UiScreenId::Settings, false},
    {"world_map", UiScreenId::WorldMap, true},
    {"fishing_hud", UiScreenId::Fishing, true},
    {"fairy_village", UiScreenId::FairyVillage, false},
    {"save_browser", UiScreenId::SaveBrowser, false},
    {"mod_widgets", UiScreenId::ModWidgets, true},
}};

constexpr u32 kBridgeManagedMask =
    kBitFieldHud | kBitBattleHud | kBitCampMenu | kBitDialogue | kBitShop | kBitWorldMap | kBitFishing | kBitModWidgets;

[[nodiscard]] u32 ScreenBitForId(StrView screen_id) noexcept {
    for (const ScreenEntry& entry : kOverlayScreens) {
        if (entry.id == screen_id) return 1u << static_cast<u32>(entry.screen);
    }
    return 0u;
}

[[nodiscard]] StrView SelectActiveOverlayScreen(const WorldState& world) noexcept {
    if (g_SysThreads[0].entry != Game_UpdateMain) return {};
    switch (g_GameMode) {
    case GAME_MODE_NEW_GAME:
    case GAME_MODE_AREA_LOAD:
        return {};
    case GAME_MODE_BATTLE:
        return "battle_hud";
    case GAME_MODE_MENU:
    case GAME_MODE_ABILITY_MENU:
    case GAME_MODE_SHISU:
        return "camp_menu";
    case GAME_MODE_MESSAGE:
        return "dialogue_overlay";
    case GAME_MODE_SHOP:
        return "shop_menu";
    case GAME_MODE_FISHING:
        return "fishing_hud";
    case GAME_MODE_FIELD:
        return (g_GameArea.request_flags & AREA_LOAD_FLAG_WORLD_MAP) != 0u ? "world_map" : "field_hud";
    default:
        break;
    }
    if (world.has_battle) return "battle_hud";
    if (world.has_position) {
        return (g_GameArea.request_flags & AREA_LOAD_FLAG_WORLD_MAP) != 0u ? "world_map" : "field_hud";
    }
    return {};
}

[[nodiscard]] i64 SafePercent(u32 current, u32 maximum) noexcept {
    if (maximum == 0u) return 0;
    return std::clamp<i64>((static_cast<i64>(current) * 100) / static_cast<i64>(maximum), 0, 100);
}

[[nodiscard]] Str FormatPlayClock(f64 seconds) {
    const i64 total = std::max<i64>(0, static_cast<i64>(seconds));
    const i64 hours = total / 3600;
    const i64 mins = (total % 3600) / 60;
    const i64 secs = total % 60;
    return std::format("{:02}:{:02}:{:02}", hours, mins, secs);
}

template <class UiT> void BindText(const UiT& ui, const char* key, const Str& value) noexcept {
    sdk::UIValue v{};
    v.kind = sdk::kUIText;
    v.text = value.c_str();
    (void)ui.SetValue(key, v);
}

template <class UiT> void BindText(const UiT& ui, const Str& key, const Str& value) noexcept {
    BindText(ui, key.c_str(), value);
}

template <class UiT> void BindText(const UiT& ui, const char* key, const char* value) noexcept {
    sdk::UIValue v{};
    v.kind = sdk::kUIText;
    v.text = value != nullptr ? value : "";
    (void)ui.SetValue(key, v);
}

template <class UiT> void BindInt(const UiT& ui, const char* key, i64 value) noexcept {
    sdk::UIValue v{};
    v.kind = sdk::kUIInt;
    v.integer = value;
    (void)ui.SetValue(key, v);
}

template <class UiT> void BindInt(const UiT& ui, const Str& key, i64 value) noexcept {
    BindInt(ui, key.c_str(), value);
}

template <class UiT> void BindBool(const UiT& ui, const char* key, bool value) noexcept {
    sdk::UIValue v{};
    v.kind = sdk::kUIBool;
    v.flag = value;
    (void)ui.SetValue(key, v);
}

template <class UiT> void BindBool(const UiT& ui, const Str& key, bool value) noexcept {
    BindBool(ui, key.c_str(), value);
}

} // namespace

void UiRmlBridge::Attach(::core::i18n::LocalizationCatalog* i18n, bool vanilla) noexcept {
    m_i18n = i18n;
    m_vanilla = vanilla;
    m_seeded = false;
    m_mod_widgets_visible = false;
    m_visibility_synced = false;
    m_last_active_screen = {};
    m_last_mask = 0u;
}

void UiRmlBridge::SetViewportSize(u32 width, u32 height) noexcept {
    // Keep TextI18nBridge in PS1 virtual coordinates (320x240) instead of host framebuffer pixels.
    m_viewport_w = width;
    m_viewport_h = height;
}

u32 UiRmlBridge::SyncReplacedScreensMask(const sdk::HostServiceTable* services) noexcept {
    ActiveTextI18nBridge().BindServices(services);
    u32 mask = 0u;
    if (!m_vanilla && engine_supports_replaced_ui_screens(services)) {
        mask = services->ui->get_replaced_ui_screens_mask(services->host);
    }
    m_last_mask = mask;
    HookSystem::SetReplacedUiScreensMask(mask);
    return mask;
}

Str UiRmlBridge::ResolveAreaDisplayName(u32 area_id) const {
    if (m_i18n != nullptr && !m_vanilla) {
        const Str key = std::format("game.area.{}", area_id);
        const Str hit = m_i18n->Resolve(key);
        if (!hit.empty()) return hit;
    }
    switch (area_id) {
    case 0u:
    case 1u:
    case 2u:
    case 24u:
        return "Dauna Mine";
    case 9u:
        return "Cedar Woods";
    case 12u:
        return "McNeil Manor";
    case 16u:
        return "Wyndia";
    case 23u:
        return "Camp";
    case 190u:
        return "Sanctuary";
    default:
        return "Breath of Fire III";
    }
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
    if (Str live = ReadLiveBattleEnemyName(0xFFFFFFFFu, enemy_type); !live.empty()) return live;
    return std::format("Foe {}", enemy_type);
}

Str UiRmlBridge::ResolveUiText(StrView key, StrView en_fallback, StrView ja_fallback) const {
    if (m_i18n != nullptr && !m_vanilla) {
        const Str hit = m_i18n->Resolve(key);
        if (!hit.empty()) return hit;
        const Str tag = m_i18n->ActiveLocaleTag();
        if (tag == "ja" || tag.starts_with("ja-") || tag.starts_with("ja_")) {
            return Str{ja_fallback};
        }
    }
    return Str{en_fallback};
}

namespace {

void SyncOverlayScreenVisibility(const auto& ui, StrView active_screen, bool mod_widgets_visible) {
    for (const ScreenEntry& entry : kOverlayScreens) {
        if (!entry.bridge_managed) continue;
        const bool show = (entry.screen == UiScreenId::ModWidgets)
                              ? mod_widgets_visible
                              : (!active_screen.empty() && entry.id == active_screen);
        if (show) {
            (void)ui.ShowScreen(entry.id.data());
        } else {
            (void)ui.HideScreen(entry.id.data());
        }
    }
}

void SeedInitialUiBindings(const auto& ui, StrView camp_tab, u32 camp_item_cat, const auto& resolve_ui) {
    BindText(ui, "title.heading", "Breath of Fire III");
    BindText(ui, "title.version", "OpenBOF3 Enhanced");
    BindBool(ui, "title.has_save", false);
    BindText(ui, "camp.active_tab", Str{camp_tab});
    BindText(ui, "camp.item_category_label", Str{kCampCategoryLabels[camp_item_cat]});
    BindText(ui, "shop.title", "Shop");
    BindBool(ui, "shop.confirm_open", false);
    BindInt(ui, "shop.items.size", 0);
    BindInt(ui, "camp.items.size", 0);
    BindInt(ui, "camp.genes.size", 0);
    BindInt(ui, "camp.abilities.size", 0);
    BindText(ui, "dialogue.speaker", "");
    BindText(ui, "dialogue.body", "");
    BindBool(ui, "dialogue.choice_active", false);
    BindInt(ui, "dialogue.choice_index", 0);
    BindInt(ui, "dialogue.choices.size", 0);
    BindBool(ui, "battle.boss.active", false);
    BindInt(ui, "battle.boss.index", 0);
    BindInt(ui, "battle.boss.hp_percent", 0);
    BindText(ui, "battle.label.phase", resolve_ui("ui.battle.phase", "Phase", "フェーズ"));
    BindText(ui, "battle.label.attack", resolve_ui("ui.battle.cmd.attack", "Attack", "こうげき"));
    BindText(ui, "battle.label.ability", resolve_ui("ui.battle.cmd.ability", "Ability", "とくぎ"));
    BindText(ui, "battle.label.item", resolve_ui("ui.battle.cmd.item", "Item", "アイテム"));
    BindText(ui, "battle.label.gene", resolve_ui("ui.battle.cmd.gene", "Splice Gene", "ジーン"));
    BindText(ui, "battle.label.defend", resolve_ui("ui.battle.cmd.defend", "Defend", "ぼうぎょ"));
    BindText(ui, "battle.label.dragon_genes",
             resolve_ui("ui.battle.dragon_genes", "Dragon Gene Splicing", "ドラゴン変身"));
    BindText(ui, "field.label.play_time", resolve_ui("ui.field.play_time", "Play Time", "プレイ時間"));
    BindText(ui, "field.label.zenny", resolve_ui("ui.field.zenny", "Zenny", "ゼニー"));
    BindText(ui, "field.label.camp", resolve_ui("ui.field.camp", "Camp Menu", "キャンプ"));
    BindText(ui, "field.label.settings", resolve_ui("ui.field.settings", "Settings", "設定"));
    BindText(ui, "camp.label.title", resolve_ui("ui.camp.title", "Camp Menu", "キャンプ"));
    BindText(ui, "camp.label.party", resolve_ui("ui.camp.party", "Party", "パーティ"));
    BindText(ui, "camp.label.items", resolve_ui("ui.camp.items", "Items", "アイテム"));
    BindText(ui, "camp.label.genes", resolve_ui("ui.camp.genes", "Dragon Genes", "ドラゴンジーン"));
    BindText(ui, "camp.label.saves", resolve_ui("ui.camp.saves", "Save Slots", "セーブ"));
    BindText(ui, "camp.label.close", resolve_ui("ui.camp.close", "Close", "閉じる"));
    BindText(ui, "dialogue.label.continue", resolve_ui("ui.dialogue.continue", "Continue", "つづける"));
    BindText(ui, "dialogue.label.skip", resolve_ui("ui.dialogue.skip", "Skip / Back", "スキップ / 戻る"));
    BindText(ui, "battle.command_phase", "root");
    BindInt(ui, "battle.round", 1);
    BindInt(ui, "battle.selected_enemy", 0);
    BindInt(ui, "battle.dragon_genes.size", 0);
    BindInt(ui, "battle.quick_items.size", 0);
    BindInt(ui, "save_slots.size", 0);
    BindInt(ui, "world.nodes.size", 0);
    BindInt(ui, "mod_widgets.size", 0);
}

u32 BindFoundDragonGenes(const auto& ui, StrView prefix_base) {
    u32 count = 0u;
    const u32 found_genes = g_SaveData.found_genes;
    for (u32 g = 0u; g < GENE_ID_COUNT; ++g) {
        if ((found_genes & (u32{1u} << g)) == 0u) continue;
        const Str prefix = std::format("{}[{}].", prefix_base, count++);
        BindInt(ui, prefix + "id", static_cast<i64>(g));
        BindText(ui, prefix + "name", Str{kDragonGeneCatalog[g].name});
        BindInt(ui, prefix + "ap_cost", kDragonGeneCatalog[g].ap_cost);
    }
    return count;
}

u32 BindStandardInventorySlice(const auto& ui, u32 category, u32 max_items, StrView prefix_base) {
    u32 count = 0u;
    for (u32 slot = 0u; slot < INV_SLOTS_PER_CATEGORY && count < max_items; ++slot) {
        const u8 id = g_SaveData.inventory_ids[category][slot];
        const u8 qty = g_SaveData.inventory_counts[category][slot];
        if (id == 0u || qty == 0u) continue;
        const Str prefix = std::format("{}[{}].", prefix_base, count++);
        BindInt(ui, prefix + "id", static_cast<i64>(id));
        BindText(ui, prefix + "name", std::format("Item #{}", id));
        BindInt(ui, prefix + "qty", static_cast<i64>(qty));
    }
    return count;
}

u32 BindVitalInventoryItems(const auto& ui) {
    constexpr u32 kMaxVitalItems = 16u;
    u32 count = 0u;
    for (u32 slot = 0u; slot < INV_VITAL_ITEM_SLOTS && count < kMaxVitalItems; ++slot) {
        const u8 id = g_SaveData.vital_item_ids[slot];
        if (id == 0u) continue;
        const Str prefix = std::format("camp.items[{}].", count++);
        BindInt(ui, prefix + "id", static_cast<i64>(id));
        BindText(ui, prefix + "name", std::format("Key Item #{}", id));
        BindInt(ui, prefix + "qty", 1);
    }
    return count;
}

void BindCampMenuBindings(const auto& ui, const WorldState& world, const Str& area_name, const Str& clock,
                          const Str& status_banner, StrView camp_tab, u32 camp_item_cat, bool booted_in_game,
                          const auto& resolve_ui) {
    BindText(ui, "camp.active_tab", Str{camp_tab});
    BindInt(ui, "camp.item_category", static_cast<i64>(camp_item_cat));
    BindText(ui, "camp.item_category_label",
             resolve_ui(std::format("ui.camp.cat.{}", camp_item_cat), kCampCategoryLabels[camp_item_cat],
                        kCampCategoryLabelsJa[camp_item_cat]));
    BindText(ui, "camp.label.title", resolve_ui("ui.camp.title", "Camp Menu", "キャンプ"));
    BindText(ui, "camp.label.party", resolve_ui("ui.camp.party", "Party", "パーティ"));
    BindText(ui, "camp.label.items", resolve_ui("ui.camp.items", "Items", "アイテム"));
    BindText(ui, "camp.label.genes", resolve_ui("ui.camp.genes", "Dragon Genes", "ドラゴンジーン"));
    BindText(ui, "camp.label.saves", resolve_ui("ui.camp.saves", "Save Slots", "セーブ"));
    BindText(ui, "camp.label.close", resolve_ui("ui.camp.close", "Close", "閉じる"));
    for (u32 c = 0u; c < kCampCategoryLabels.size(); ++c) {
        BindText(ui, std::format("camp.label.cat_{}", c),
                 resolve_ui(std::format("ui.camp.cat.{}", c), kCampCategoryLabels[c], kCampCategoryLabelsJa[c]));
    }
    BindText(ui, "camp.area_name", area_name);
    BindText(ui, "camp.play_clock", clock);
    BindInt(ui, "camp.currency", static_cast<i64>(world.zenny));
    if (!status_banner.empty()) BindText(ui, "camp.status", status_banner);

    u32 item_count = 0u;
    u32 gene_count = 0u;
    u32 ability_count = 0u;
    if (booted_in_game) {
        constexpr u32 kMaxBoundItems = 24u;
        item_count = (camp_item_cat < ITEM_STANDARD_CATEGORY_COUNT)
                         ? BindStandardInventorySlice(ui, camp_item_cat, kMaxBoundItems, "camp.items")
                         : BindVitalInventoryItems(ui);
        gene_count = BindFoundDragonGenes(ui, "camp.genes");
        for (u32 s = 0u; s < ABILITY_STOCK_SLOT_COUNT; ++s) {
            if (g_SaveData.ability_stock[s] != 0u) ++ability_count;
        }
    }
    BindInt(ui, "camp.items.size", static_cast<i64>(item_count));
    BindInt(ui, "camp.genes.size", static_cast<i64>(gene_count));
    BindInt(ui, "camp.abilities.size", static_cast<i64>(ability_count));
    HookSystem::SetScreenReplacementReady(UiScreenId::CampMenu, world.party_count > 0u);
}

void BindDialogueBindings(const auto& ui, const Str& status_banner, const UiActionRouterState* router_state,
                          bool booted_in_game, const auto& resolve_ui) {
    Str speaker{ActiveTextI18nBridge().LiveDialogueSpeaker()};
    Str body{ActiveTextI18nBridge().LiveDialogueBody()};
    bool choice_active = false;
    i64 choice_index = router_state != nullptr ? static_cast<i64>(router_state->dialogue_choice_index) : 0;
    if (booted_in_game) {
        if (body.empty() && g_UIMessageState.entry != nullptr) {
            body = TextI18nBridge::DecodeBof3MessageBytes(g_UIMessageState.entry, TEXT_LENGTH_MAX);
        }
        choice_active = (g_UIMessageState.choice_mode != 0u);
        if (choice_active) choice_index = static_cast<i64>(g_UIMessageChoice);
    }
    if (body.empty() && !status_banner.empty()) body = status_banner;
    BindText(ui, "dialogue.speaker", speaker);
    BindText(ui, "dialogue.body", body);
    BindBool(ui, "dialogue.choice_active", choice_active);
    BindInt(ui, "dialogue.choice_index", choice_index);
    BindBool(ui, "dialogue.ready", !body.empty());
    BindText(ui, "dialogue.label.continue", resolve_ui("ui.dialogue.continue", "Continue", "つづける"));
    BindText(ui, "dialogue.label.skip", resolve_ui("ui.dialogue.skip", "Skip / Back", "スキップ / 戻る"));
    HookSystem::SetScreenReplacementReady(UiScreenId::Dialogue, !body.empty());
}

void BindPartyRosterBindings(const auto& ui, const WorldState& world, const auto& resolve_ui,
                             const auto& resolve_character) {
    for (u32 i = 0u; i < world.party_count; ++i) {
        const auto& m = world.party[i];
        const Str prefix = std::format("party[{}].", i);
        const Str tag = m.id < kPartyTags.size() ? Str{kPartyTags[m.id]} : Str{"PC"};
        const Str portrait_src = m.id < kPartyPortraitSrc.size() ? Str{kPartyPortraitSrc[m.id]} : Str{};
        const i64 hp_pct = SafePercent(m.hp, m.max_hp);
        const i64 ap_pct = SafePercent(m.ap, m.max_ap);
        BindText(ui, prefix + "name", resolve_character(m.id));
        BindText(ui, prefix + "portrait_tag", tag);
        BindText(ui, prefix + "portrait_src", portrait_src);
        BindInt(ui, prefix + "level", std::max<i64>(1, static_cast<i64>(m.level)));
        BindInt(ui, prefix + "hp", static_cast<i64>(m.hp));
        BindInt(ui, prefix + "max_hp", std::max<i64>(1, static_cast<i64>(m.max_hp)));
        BindInt(ui, prefix + "hp_percent", hp_pct);
        BindInt(ui, prefix + "ap", static_cast<i64>(m.ap));
        BindInt(ui, prefix + "max_ap", std::max<i64>(1, static_cast<i64>(m.max_ap)));
        BindInt(ui, prefix + "ap_percent", ap_pct);
        BindBool(ui, prefix + "is_low_hp", hp_pct <= 25 && m.hp > 0u);
        BindBool(ui, prefix + "is_critical_hp", hp_pct <= 10 || m.hp == 0u);
        const Str status_label = m.hp == 0u
                                     ? resolve_ui("ui.status.ko", "KO", "戦闘不能")
                                     : (hp_pct <= 25 ? resolve_ui("ui.status.low_hp", "Low HP", "ピンチ") : Str{});
        BindText(ui, prefix + "status_label", status_label);
    }
    BindInt(ui, "party.size", static_cast<i64>(world.party_count));
}

const WorldEnemy* FindPrimaryBoss(const WorldState& world, u32& out_boss_idx) noexcept {
    out_boss_idx = 0u;
    if (!world.has_battle || !IsBossEncounterId(world.encounter) || world.enemy_count == 0u) return nullptr;
    const WorldEnemy* boss = nullptr;
    u32 best_max_hp = 0u;
    for (u32 i = 0u; i < world.enemy_count; ++i) {
        if (boss == nullptr || world.enemies[i].max_hp > best_max_hp) {
            boss = &world.enemies[i];
            out_boss_idx = i;
            best_max_hp = world.enemies[i].max_hp;
        }
    }
    return boss;
}

void BindBattleBossBindings(const auto& ui, const WorldEnemy* boss, u32 boss_idx, const auto& resolve_enemy) {
    BindBool(ui, "battle.boss.active", boss != nullptr);
    if (boss == nullptr) {
        BindInt(ui, "battle.boss.index", 0);
        BindText(ui, "battle.boss.name", "");
        BindInt(ui, "battle.boss.hp", 0);
        BindInt(ui, "battle.boss.max_hp", 1);
        BindInt(ui, "battle.boss.hp_percent", 0);
        return;
    }
    BindInt(ui, "battle.boss.index", static_cast<i64>(boss_idx));
    BindText(ui, "battle.boss.name", resolve_enemy(*boss));
    BindInt(ui, "battle.boss.phase", 1);
    BindInt(ui, "battle.boss.phase_total", 1);
    BindInt(ui, "battle.boss.hp", static_cast<i64>(boss->hp));
    BindInt(ui, "battle.boss.max_hp", std::max<i64>(1, static_cast<i64>(boss->max_hp)));
    BindInt(ui, "battle.boss.hp_percent", SafePercent(boss->hp, boss->max_hp));
}

void BindBattleHudBindings(const auto& ui, const WorldState& world, StrView battle_phase,
                           const UiActionRouterState* router_state, bool booted_in_game, const auto& resolve_ui,
                           const auto& resolve_enemy) {
    BindText(ui, "battle.label.phase", resolve_ui("ui.battle.phase", "Phase", "フェーズ"));
    BindText(ui, "battle.label.attack", resolve_ui("ui.battle.cmd.attack", "Attack", "こうげき"));
    BindText(ui, "battle.label.ability", resolve_ui("ui.battle.cmd.ability", "Ability", "とくぎ"));
    BindText(ui, "battle.label.item", resolve_ui("ui.battle.cmd.item", "Item", "アイテム"));
    BindText(ui, "battle.label.gene", resolve_ui("ui.battle.cmd.gene", "Splice Gene", "ジーン"));
    BindText(ui, "battle.label.defend", resolve_ui("ui.battle.cmd.defend", "Defend", "ぼうぎょ"));
    BindText(ui, "battle.label.dragon_genes",
             resolve_ui("ui.battle.dragon_genes", "Dragon Gene Splicing", "ドラゴン変身"));

    u32 boss_idx = 0u;
    const WorldEnemy* boss = FindPrimaryBoss(world, boss_idx);
    // Consolidate boss HP into battle.boss.* only; emit solely non-boss enemies/adds into
    // battle.enemies[*] so solo boss fights never render a duplicate HP card over the boss sprite.
    u32 roster_out = 0u;
    for (u32 i = 0u; i < world.enemy_count; ++i) {
        if (boss != nullptr && i == boss_idx) continue;
        const auto& e = world.enemies[i];
        const Str prefix = std::format("battle.enemies[{}].", roster_out++);
        BindInt(ui, prefix + "index", static_cast<i64>(i));
        BindText(ui, prefix + "name", resolve_enemy(e));
        BindInt(ui, prefix + "hp", static_cast<i64>(e.hp));
        BindInt(ui, prefix + "max_hp", std::max<i64>(1, static_cast<i64>(e.max_hp)));
        BindInt(ui, prefix + "hp_percent", SafePercent(e.hp, e.max_hp));
    }
    BindInt(ui, "battle.enemies.size", static_cast<i64>(roster_out));
    BindInt(ui, "battle.round", std::max<i64>(1, static_cast<i64>(world.round)));
    BindText(ui, "battle.command_phase", Str{battle_phase});
    BindInt(ui, "battle.selected_enemy",
            router_state != nullptr ? static_cast<i64>(router_state->selected_enemy_index) : 0);

    constexpr u32 kMaxQuickItems = 8u;
    const u32 gene_count = booted_in_game ? BindFoundDragonGenes(ui, "battle.dragon_genes") : 0u;
    const u32 quick_item_count =
        booted_in_game ? BindStandardInventorySlice(ui, 0u, kMaxQuickItems, "battle.quick_items") : 0u;
    BindInt(ui, "battle.dragon_genes.size", static_cast<i64>(gene_count));
    BindInt(ui, "battle.quick_items.size", static_cast<i64>(quick_item_count));

    BindBattleBossBindings(ui, boss, boss_idx, resolve_enemy);
    HookSystem::SetScreenReplacementReady(UiScreenId::BattleHud, true);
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

void BindAuxiliaryScreens(const auto& ui, u32 effective_mask, const WorldState& world, u32 viewport_w, u32 viewport_h,
                          const auto& resolve_area) {
    if ((effective_mask & kBitTitle) != 0u) {
        BindText(ui, "title.heading", "Breath of Fire III");
        BindText(ui, "title.stage", world.scenario_id == 16 ? "Title" : "Continue");
        BindBool(ui, "title.has_save", world.party_count > 0u || world.zenny > 0u);
    }
    if ((effective_mask & kBitWorldMap) != 0u) {
        const Str area_name = resolve_area(world.area_id);
        BindText(ui, "world.region_name", area_name);
        BindText(ui, "world.vehicle", "Foot");
        BindText(ui, "world.nearest_name", area_name);
        BindText(ui, "world.coords",
                 std::format("{}, {}", static_cast<i64>(world.pos_x), static_cast<i64>(world.pos_z)));
        BindBool(ui, "world.desert_active", false);
    }
    if ((effective_mask & kBitFishing) != 0u) {
        BindText(ui, "fishing.spot_name", resolve_area(world.area_id));
        BindText(ui, "fishing.state", "Ready");
    }
    if ((effective_mask & kBitFairyVillage) != 0u) {
        BindText(ui, "fairy.culture", "Balanced");
    }
    if ((effective_mask & kBitSaveBrowser) != 0u) {
        BindText(ui, "save.heading", "Memory Card");
        BindText(ui, "save.port_label", "Port 1");
    }
    // settings_and_mods is owned by the host's UiSettingsController; only keep viewport resolution synced.
    if ((effective_mask & kBitSettings) != 0u) {
        BindText(ui, "settings.resolution", std::format("{}x{}", viewport_w, viewport_h));
    }
}

struct RouterBindingSelection {
    StrView camp_tab = "Item";
    u32 camp_item_cat = 0u;
    StrView battle_phase = "root";
};

RouterBindingSelection ResolveRouterSelection(const UiActionRouterState* router_state) noexcept {
    RouterBindingSelection sel{};
    if (router_state == nullptr) return sel;
    if (!router_state->camp_active_tab.empty()) sel.camp_tab = router_state->camp_active_tab;
    sel.camp_item_cat = std::min<u32>(router_state->camp_item_category, 4u);
    if (!router_state->battle_command_phase.empty()) sel.battle_phase = router_state->battle_command_phase;
    return sel;
}

} // namespace

u32 UiRmlBridge::SyncFrameVisibility(const sdk::HostServiceTable* services, const WorldState& world) {
    const u32 prev_mask = m_last_mask;
    const u32 mask = SyncReplacedScreensMask(services);
    if (m_vanilla || !sdk::SupportsUI(services)) return 0u;

    const sdk::HostServices host_svc{services};
    const auto ui = host_svc.UI();

    const StrView active_screen = SelectActiveOverlayScreen(world);
    const bool screen_changed = !m_visibility_synced || active_screen != m_last_active_screen;
    if (screen_changed || (mask & kBridgeManagedMask) != (prev_mask & kBridgeManagedMask)) {
        SyncOverlayScreenVisibility(ui, active_screen, m_mod_widgets_visible);
        m_last_active_screen = active_screen;
        m_visibility_synced = true;
    }

    return mask | (screen_changed ? ScreenBitForId(active_screen) : 0u);
}

void UiRmlBridge::PushFrameBindings(const sdk::HostServiceTable* services, const WorldState& world, f64 play_seconds,
                                    const Str& status_banner, const UiActionRouterState* router_state) {
    const u32 effective_mask = SyncFrameVisibility(services, world);
    if (effective_mask == 0u) return;

    const sdk::HostServices host_svc{services};
    const auto ui = host_svc.UI();
    const bool booted_in_game = (g_SysThreads[0].entry == Game_UpdateMain);
    const RouterBindingSelection sel = ResolveRouterSelection(router_state);
    const auto resolve_ui = [&](StrView key, StrView en, StrView ja) -> Str { return ResolveUiText(key, en, ja); };
    const auto resolve_area = [&](u16 area_id) -> Str { return ResolveAreaDisplayName(area_id); };
    const auto resolve_character = [&](u8 char_id) -> Str { return ResolveCharacterName(char_id); };

    if (!m_seeded) {
        SeedInitialUiBindings(ui, sel.camp_tab, sel.camp_item_cat, resolve_ui);
        m_seeded = true;
    }

    BindAuxiliaryScreens(ui, effective_mask, world, m_viewport_w, m_viewport_h, resolve_area);

    if ((effective_mask & (kBitFieldHud | kBitCampMenu | kBitShop)) != 0u) {
        const Str area_name = ResolveAreaDisplayName(world.area_id);
        const Str clock = FormatPlayClock(play_seconds);
        BindFieldHudShared(ui, world, area_name, clock, resolve_ui);
        if ((effective_mask & kBitCampMenu) != 0u) {
            BindCampMenuBindings(ui, world, area_name, clock, status_banner, sel.camp_tab, sel.camp_item_cat,
                                 booted_in_game, resolve_ui);
        }
    }
    if ((effective_mask & kBitDialogue) != 0u) {
        BindDialogueBindings(ui, status_banner, router_state, booted_in_game, resolve_ui);
    }
    if ((effective_mask & (kBitFieldHud | kBitBattleHud | kBitCampMenu)) != 0u) {
        BindPartyRosterBindings(ui, world, resolve_ui, resolve_character);
    }
    if ((effective_mask & kBitBattleHud) != 0u) {
        const auto resolve_enemy = [&](const WorldEnemy& e) -> Str {
            if (Str hit = ResolveLocalizedEnemyName(e.type); !hit.empty()) return hit;
            if (Str live = ReadLiveBattleEnemyName(e.slot, e.type); !live.empty()) return live;
            return ResolveEnemyName(e.type);
        };
        BindBattleHudBindings(ui, world, sel.battle_phase, router_state, booted_in_game, resolve_ui, resolve_enemy);
    }
}

void UiRmlBridge::PushModWidgets(const sdk::HostServiceTable* services, const ::sim::ModGuiTree& tree) {
    if (!sdk::SupportsUI(services)) return;
    const sdk::HostServices host_svc{services};
    const auto ui = host_svc.UI();

    if (m_vanilla) {
        if (m_mod_widgets_visible) {
            BindInt(ui, "mod_widgets.size", 0);
            (void)ui.HideScreen("mod_widgets");
            m_mod_widgets_visible = false;
        }
        return;
    }

    std::vector<::core::u64> pending;
    pending.reserve(tree.NodeCount());
    for (const auto anchor : {::sim::ModGuiAnchor::Top, ::sim::ModGuiAnchor::Left, ::sim::ModGuiAnchor::Center,
                              ::sim::ModGuiAnchor::Right, ::sim::ModGuiAnchor::Screen}) {
        if (const auto* root = tree.Find(::sim::ModGuiTree::RootId(anchor))) {
            pending.insert(pending.end(), root->children.begin(), root->children.end());
        }
    }

    ::core::usize count = 0u;
    for (::core::usize i = 0u; i < pending.size(); ++i) {
        const auto* node = tree.Find(pending[i]);
        if (node == nullptr || !node->visible) continue;
        pending.insert(pending.end(), node->children.begin(), node->children.end());
        const bool is_interactive_or_bar = node->type == ::sim::ModGuiNodeType::Button ||
                                           node->type == ::sim::ModGuiNodeType::ProgressBar ||
                                           node->type == ::sim::ModGuiNodeType::Slider;
        if (!is_interactive_or_bar && node->caption.empty()) continue;
        const Str prefix = std::format("mod_widgets[{}].", count++);
        BindText(ui, prefix + "id", std::format("{}", node->id));
        BindText(ui, prefix + "owner_mod", node->owner_mod);
        BindInt(ui, prefix + "generation", static_cast<i64>(node->reload_generation));
        BindText(ui, prefix + "caption", node->caption);
        BindText(ui, prefix + "tooltip", node->tooltip);
        BindBool(ui, prefix + "enabled", node->enabled);
        BindBool(ui, prefix + "is_button", node->type == ::sim::ModGuiNodeType::Button);
        BindBool(ui, prefix + "is_progress",
                 node->type == ::sim::ModGuiNodeType::ProgressBar || node->type == ::sim::ModGuiNodeType::Slider);
        BindBool(ui, prefix + "is_label", !is_interactive_or_bar);
        const f64 span = node->max_value - node->min_value;
        const i64 pct =
            span > 0.0 ? std::clamp<i64>(static_cast<i64>(((node->value - node->min_value) * 100.0) / span), 0, 100)
                       : 0;
        BindInt(ui, prefix + "percent", pct);
    }

    BindInt(ui, "mod_widgets.size", static_cast<i64>(count));
    if (count > 0u) {
        if (!m_mod_widgets_visible || (m_last_mask & kBitModWidgets) == 0u) {
            (void)ui.ShowScreen("mod_widgets");
            m_mod_widgets_visible = true;
        }
    } else if (m_mod_widgets_visible || (m_last_mask & kBitModWidgets) != 0u) {
        (void)ui.HideScreen("mod_widgets");
        m_mod_widgets_visible = false;
    }
}

} // namespace bof3::bridge
