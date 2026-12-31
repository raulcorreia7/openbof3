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
#include "game/state.h"
#include "match/bss_aliases.h"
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

Str UiRmlBridge::ResolveEnemyName(u32 enemy_type) const {
    if (m_i18n != nullptr && !m_vanilla) {
        const Str key = std::format("game.enemy.{}", enemy_type);
        const Str hit = m_i18n->Resolve(key);
        if (!hit.empty()) return hit;
    }
    if (Str live = ReadLiveBattleEnemyName(0xFFFFFFFFu, enemy_type); !live.empty()) return live;
    return std::format("Foe {}", enemy_type);
}

void UiRmlBridge::PushFrameBindings(const sdk::HostServiceTable* services, const WorldState& world, f64 play_seconds,
                                    const Str& status_banner) {
    const u32 prev_mask = m_last_mask;
    const u32 mask = SyncReplacedScreensMask(services);
    if (m_vanilla || !sdk::SupportsUI(services)) return;

    const sdk::HostServices host_svc{services};
    const auto ui = host_svc.UI();

    const StrView active_screen = SelectActiveOverlayScreen(world);
    const bool screen_changed = !m_visibility_synced || active_screen != m_last_active_screen;
    const bool managed_mask_changed = (mask & kBridgeManagedMask) != (prev_mask & kBridgeManagedMask);
    if (screen_changed || managed_mask_changed) {
        for (const ScreenEntry& entry : kOverlayScreens) {
            if (!entry.bridge_managed) continue;
            const bool show = (entry.screen == UiScreenId::ModWidgets)
                                  ? m_mod_widgets_visible
                                  : (!active_screen.empty() && entry.id == active_screen);
            if (show) {
                (void)ui.ShowScreen(entry.id.data());
            } else {
                (void)ui.HideScreen(entry.id.data());
            }
        }
        m_last_active_screen = active_screen;
        m_visibility_synced = true;
    }

    const u32 effective_mask = mask | (screen_changed ? ScreenBitForId(active_screen) : 0u);
    if (effective_mask == 0u) return;

    if (!m_seeded) {
        BindText(ui, "title.heading", "Breath of Fire III");
        BindText(ui, "camp.active_tab", "Item");
        BindText(ui, "shop.title", "Shop");
        BindBool(ui, "shop.confirm_open", false);
        BindInt(ui, "shop.items.size", 0);
        BindInt(ui, "camp.items.size", 0);
        BindText(ui, "dialogue.speaker", "");
        BindText(ui, "dialogue.body", "");
        BindInt(ui, "dialogue.choices.size", 0);
        BindBool(ui, "battle.boss.active", false);
        BindInt(ui, "battle.boss.hp_percent", 0);
        BindInt(ui, "battle.dragon_genes.size", 0);
        BindInt(ui, "save_slots.size", 0);
        BindInt(ui, "world.nodes.size", 0);
        BindInt(ui, "mod_widgets.size", 0);
        BindText(ui, "settings.resolution", std::format("{}x{}", m_viewport_w, m_viewport_h));
        BindText(ui, "settings.master_volume", "100%");
        BindText(ui, "settings.haptics_enabled", "On");
        m_seeded = true;
    }

    if ((effective_mask & kBitTitle) != 0u) {
        BindText(ui, "title.heading", "Breath of Fire III");
        BindText(ui, "title.stage", world.scenario_id == 16 ? "Title" : "Continue");
    }

    if ((effective_mask & (kBitFieldHud | kBitCampMenu | kBitShop)) != 0u) {
        BindText(ui, "field.area_name", ResolveAreaDisplayName(world.area_id));
        BindText(ui, "field.play_clock", FormatPlayClock(play_seconds));
        BindInt(ui, "field.currency", static_cast<i64>(world.zenny));
        if (!status_banner.empty()) BindText(ui, "camp.status", status_banner);
    }

    if ((effective_mask & kBitWorldMap) != 0u) {
        BindText(ui, "world.region_name", ResolveAreaDisplayName(world.area_id));
        BindText(ui, "world.vehicle", "Foot");
        BindText(ui, "world.nearest_name", ResolveAreaDisplayName(world.area_id));
        BindText(ui, "world.coords",
                 std::format("{}, {}", static_cast<i64>(world.pos_x), static_cast<i64>(world.pos_z)));
        BindBool(ui, "world.desert_active", false);
    }

    if ((effective_mask & kBitFishing) != 0u) {
        BindText(ui, "fishing.spot_name", ResolveAreaDisplayName(world.area_id));
        BindText(ui, "fishing.state", "Ready");
    }

    if ((effective_mask & kBitFairyVillage) != 0u) {
        BindText(ui, "fairy.culture", "Balanced");
    }

    if ((effective_mask & kBitDialogue) != 0u && !status_banner.empty()) {
        BindText(ui, "dialogue.body", status_banner);
    }

    if ((effective_mask & kBitSaveBrowser) != 0u) {
        BindText(ui, "save.heading", "Memory Card");
        BindText(ui, "save.port_label", "Port 1");
    }

    if ((effective_mask & (kBitFieldHud | kBitBattleHud | kBitCampMenu)) != 0u) {
        for (u32 i = 0u; i < world.party_count; ++i) {
            const auto& m = world.party[i];
            const Str prefix = std::format("party[{}].", i);
            const Str name = ResolveCharacterName(m.id);
            const Str tag = m.id < kPartyTags.size() ? Str{kPartyTags[m.id]} : Str{"PC"};
            BindText(ui, prefix + "name", name);
            BindText(ui, prefix + "portrait_tag", tag);
            BindInt(ui, prefix + "level", std::max<i64>(1, static_cast<i64>(m.level)));
            BindInt(ui, prefix + "hp", static_cast<i64>(m.hp));
            BindInt(ui, prefix + "max_hp", std::max<i64>(1, static_cast<i64>(m.max_hp)));
            BindInt(ui, prefix + "hp_percent", SafePercent(m.hp, m.max_hp));
            BindInt(ui, prefix + "ap", static_cast<i64>(m.ap));
            BindInt(ui, prefix + "max_ap", std::max<i64>(1, static_cast<i64>(m.max_ap)));
            BindInt(ui, prefix + "ap_percent", SafePercent(m.ap, m.max_ap));
        }
        BindInt(ui, "party.size", static_cast<i64>(world.party_count));
    }

    if ((effective_mask & kBitBattleHud) != 0u) {
        const bool is_boss = world.has_battle && IsBossEncounterId(world.encounter);
        const WorldEnemy* boss = nullptr;
        const auto resolve_enemy_for = [&](const WorldEnemy& e) -> Str {
            if (m_i18n != nullptr && !m_vanilla) {
                const Str hit = m_i18n->Resolve(std::format("game.enemy.{}", e.type));
                if (!hit.empty()) return hit;
            }
            if (Str live = ReadLiveBattleEnemyName(e.slot, e.type); !live.empty()) return live;
            return ResolveEnemyName(e.type);
        };
        for (u32 i = 0u; i < world.enemy_count; ++i) {
            const auto& e = world.enemies[i];
            if (boss == nullptr && is_boss) boss = &e;
            const Str prefix = std::format("battle.enemies[{}].", i);
            BindInt(ui, prefix + "index", static_cast<i64>(i));
            BindText(ui, prefix + "name", resolve_enemy_for(e));
            BindInt(ui, prefix + "hp", static_cast<i64>(e.hp));
            BindInt(ui, prefix + "max_hp", std::max<i64>(1, static_cast<i64>(e.max_hp)));
            BindInt(ui, prefix + "hp_percent", SafePercent(e.hp, e.max_hp));
        }
        BindInt(ui, "battle.enemies.size", static_cast<i64>(world.enemy_count));

        BindBool(ui, "battle.boss.active", boss != nullptr);
        if (boss != nullptr) {
            BindText(ui, "battle.boss.name", resolve_enemy_for(*boss));
            BindInt(ui, "battle.boss.phase", 1);
            BindInt(ui, "battle.boss.phase_total", 1);
            BindInt(ui, "battle.boss.hp", static_cast<i64>(boss->hp));
            BindInt(ui, "battle.boss.max_hp", std::max<i64>(1, static_cast<i64>(boss->max_hp)));
            BindInt(ui, "battle.boss.hp_percent", SafePercent(boss->hp, boss->max_hp));
        } else {
            BindText(ui, "battle.boss.name", "");
            BindInt(ui, "battle.boss.hp", 0);
            BindInt(ui, "battle.boss.max_hp", 1);
            BindInt(ui, "battle.boss.hp_percent", 0);
        }
    }

    if ((effective_mask & kBitSettings) != 0u) {
        BindText(ui, "settings.resolution", std::format("{}x{}", m_viewport_w, m_viewport_h));
        BindText(ui, "settings.master_volume", "100%");
        BindText(ui, "settings.haptics_enabled", "On");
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
