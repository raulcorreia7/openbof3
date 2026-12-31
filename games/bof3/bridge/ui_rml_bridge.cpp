#include "games/bof3/bridge/ui_rml_bridge.hpp"

#include "games/bof3/bridge/hook_bridge.hpp"
#include "games/bof3/bridge/port.h"

#include <algorithm>
#include <array>
#include <format>

extern "C" {
#include "area/map.h"
#include "engine/state/mode/mode.h"
#include "game/character.h"
#include "game/game.h"
#include "game/state.h"
#include "match/bss_aliases.h"
#include "menu/save_data.h"
#include "slus/system.h"
#include "sys/sched.h"
}

namespace bof3::bridge {
namespace {

using ::core::f64;

constexpr u32 kBitFieldHud = 1u << static_cast<u32>(UiScreenId::FieldHud);
constexpr u32 kBitBattleHud = 1u << static_cast<u32>(UiScreenId::BattleHud);
constexpr u32 kBitCampMenu = 1u << static_cast<u32>(UiScreenId::CampMenu);
constexpr u32 kBitTitle = 1u << static_cast<u32>(UiScreenId::Title);
constexpr u32 kBitSettings = 1u << static_cast<u32>(UiScreenId::Settings);

constexpr std::array<StrView, 6> kPartyNames{{
    "Ryu",
    "Nina",
    "Garr",
    "Teepo",
    "Rei",
    "Momo",
}};

constexpr std::array<StrView, 6> kPartyTags{{
    "RY",
    "NI",
    "GA",
    "TE",
    "RE",
    "MO",
}};

struct ScreenEntry {
    StrView id{};
    UiScreenId screen = UiScreenId::FieldHud;
};

constexpr std::array<ScreenEntry, 11> kOverlayScreens{{
    {"field_hud", UiScreenId::FieldHud},
    {"battle_hud", UiScreenId::BattleHud},
    {"camp_menu", UiScreenId::CampMenu},
    {"dialogue_overlay", UiScreenId::Dialogue},
    {"shop_menu", UiScreenId::Shop},
    {"title_screen", UiScreenId::Title},
    {"settings_and_mods", UiScreenId::Settings},
    {"world_map", UiScreenId::WorldMap},
    {"fishing_hud", UiScreenId::Fishing},
    {"fairy_village", UiScreenId::FairyVillage},
    {"save_browser", UiScreenId::SaveBrowser},
}};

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

[[nodiscard]] bool IsBossEncounter(u32 encounter_id) noexcept {
    // Retail storyline boss encounters (Nue, Balio/Sunder, Stallion, Gaist, Angler, Myria, etc.)
    constexpr std::array<u32, 16> kKnownBossEncounters{{
        1u,
        2u,
        3u,
        5u,
        7u,
        11u,
        12u,
        13u,
        14u,
        22u,
        23u,
        26u,
        31u,
        35u,
        36u,
        38u,
    }};
    return std::ranges::find(kKnownBossEncounters, encounter_id) != kKnownBossEncounters.end();
}

} // namespace

void UiRmlBridge::Attach(::core::i18n::LocalizationCatalog* i18n, bool vanilla) noexcept {
    m_i18n = i18n;
    m_vanilla = vanilla;
    m_seeded = false;
    m_visibility_synced = false;
    m_last_active_screen = {};
    m_last_mask = 0u;
}

u32 UiRmlBridge::SyncReplacedScreensMask(const sdk::HostServiceTable* services) noexcept {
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
        return "Dauna Mine";
    case 1u:
        return "Dauna Mine";
    case 2u:
        return "Dauna Mine";
    case 9u:
        return "Cedar Woods";
    case 12u:
        return "McNeil Manor";
    case 16u:
        return "Wyndia";
    case 23u:
        return "Camp";
    case 24u:
        return "Dauna Mine";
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
    if (character_id < kPartyNames.size()) return Str{kPartyNames[character_id]};
    if (character_id == 6u) return "Peco";
    return "Hero";
}

Str UiRmlBridge::ResolveEnemyName(u32 enemy_type) const {
    if (m_i18n != nullptr && !m_vanilla) {
        const Str key = std::format("game.enemy.{}", enemy_type);
        const Str hit = m_i18n->Resolve(key);
        if (!hit.empty()) return hit;
    }
    return std::format("Foe {}", enemy_type);
}

void UiRmlBridge::PushFrameBindings(const sdk::HostServiceTable* services, const WorldState& world, f64 play_seconds,
                                    const Str& status_banner) {
    const u32 prev_mask = m_last_mask;
    const u32 mask = SyncReplacedScreensMask(services);
    if (m_vanilla || mask == 0u || !sdk::SupportsUI(services)) return;

    const sdk::HostServices host_svc{services};
    const auto ui = host_svc.UI();

    const StrView active_screen = SelectActiveOverlayScreen(world);
    if (!m_visibility_synced || active_screen != m_last_active_screen || mask != prev_mask) {
        for (const ScreenEntry& entry : kOverlayScreens) {
            const u32 bit = 1u << static_cast<u32>(entry.screen);
            const bool show = !active_screen.empty() && entry.id == active_screen && (mask & bit) != 0u;
            if (show) {
                (void)ui.ShowScreen(entry.id.data());
            } else {
                (void)ui.HideScreen(entry.id.data());
            }
        }
        m_last_active_screen = active_screen;
        m_visibility_synced = true;
    }

    if (!m_seeded) {
        BindText(ui, "theme.id", "bof3.classic");
        BindText(ui, "title.heading", "Breath of Fire III");
        BindText(ui, "camp.active_tab", "Item");
        BindText(ui, "shop.title", "Shop");
        BindBool(ui, "shop.confirm_open", false);
        BindInt(ui, "shop.items.size", 0);
        BindInt(ui, "camp.items.size", 0);
        BindInt(ui, "dialogue.choices.size", 0);
        BindInt(ui, "battle.dragon_genes.size", 0);
        BindInt(ui, "save_slots.size", 0);
        m_seeded = true;
    }

    if ((mask & kBitTitle) != 0u) {
        BindText(ui, "title.heading", "Breath of Fire III");
        BindText(ui, "title.stage", world.scenario_id == 16 ? "Title" : "Continue");
    }

    if ((mask & (kBitFieldHud | kBitCampMenu)) != 0u) {
        BindText(ui, "field.area_name", ResolveAreaDisplayName(world.area_id));
        BindText(ui, "field.play_clock", FormatPlayClock(play_seconds));
        BindInt(ui, "field.currency", static_cast<i64>(world.zenny));
        if (!status_banner.empty()) BindText(ui, "camp.status", status_banner);
    }

    if ((mask & (kBitFieldHud | kBitBattleHud | kBitCampMenu)) != 0u) {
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

    if ((mask & kBitBattleHud) != 0u) {
        const bool is_boss = world.has_battle && IsBossEncounter(world.encounter);
        const WorldEnemy* boss = nullptr;
        for (u32 i = 0u; i < world.enemy_count; ++i) {
            const auto& e = world.enemies[i];
            if (boss == nullptr && is_boss) boss = &e;
            const Str prefix = std::format("battle.enemies[{}].", i);
            BindInt(ui, prefix + "index", static_cast<i64>(i));
            BindText(ui, prefix + "name", ResolveEnemyName(e.type));
            BindInt(ui, prefix + "hp", static_cast<i64>(e.hp));
            BindInt(ui, prefix + "max_hp", std::max<i64>(1, static_cast<i64>(e.max_hp)));
            BindInt(ui, prefix + "hp_percent", SafePercent(e.hp, e.max_hp));
        }
        BindInt(ui, "battle.enemies.size", static_cast<i64>(world.enemy_count));

        BindBool(ui, "battle.boss.active", boss != nullptr);
        if (boss != nullptr) {
            BindText(ui, "battle.boss.name", ResolveEnemyName(boss->type));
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

    if ((mask & kBitSettings) != 0u) {
        BindText(ui, "settings.resolution", std::format("{}x{}", m_viewport_w, m_viewport_h));
        BindText(ui, "settings.backend_name", "Classic");
    }
}

} // namespace bof3::bridge
