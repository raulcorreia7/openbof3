#pragma once

#include <bof3/components.hpp>
#include <bof3/types.hpp>
#include <engine/base/math.hpp>
#include <engine/base/strings.hpp>

#include <entt/entity/entity.hpp>

namespace bof3 {

using namespace core;

enum class GameMode : u8 {
    Logo = 0,
    OpeningMovie,
    Title,
    StartMenu,
    NameEntry,
    Config,
    Field,
    Battle,
    Dialogue,
    Menu,
    Shop,
    Inn,
    Camp,
    WorldMap,
    Fishing,
    FairyVillage,
    Cutscene,
    Ending,
};

[[nodiscard]] constexpr cstr ModeName(GameMode mode) noexcept {
    switch (mode) {
    case GameMode::Logo:
        return "Logo";
    case GameMode::OpeningMovie:
        return "OpeningMovie";
    case GameMode::Title:
        return "Title";
    case GameMode::StartMenu:
        return "StartMenu";
    case GameMode::NameEntry:
        return "NameEntry";
    case GameMode::Config:
        return "Config";
    case GameMode::Field:
        return "Field";
    case GameMode::Battle:
        return "Battle";
    case GameMode::Dialogue:
        return "Dialogue";
    case GameMode::Menu:
        return "Menu";
    case GameMode::Shop:
        return "Shop";
    case GameMode::Inn:
        return "Inn";
    case GameMode::Camp:
        return "Camp";
    case GameMode::WorldMap:
        return "WorldMap";
    case GameMode::Fishing:
        return "Fishing";
    case GameMode::FairyVillage:
        return "FairyVillage";
    case GameMode::Cutscene:
        return "Cutscene";
    case GameMode::Ending:
        return "Ending";
    }
    return "Title";
}

struct ModeChanged {
    GameMode from = GameMode::Title;
    GameMode to = GameMode::Title;
};

struct AreaRequested {
    u32 area_index = 0u;
    Vec2 spawn{0.0f};
    bool push_return = false;
};

struct AreaLoaded {
    u32 area_index = 0u;
    Str area_id;
};

struct PortalEntered {
    u32 target_area = 0u;
    Vec2 destination{0.0f};
    bool return_to_previous = false;
};

struct InteractionTriggered {
    entt::entity actor = entt::null;
    entt::entity target = entt::null;
    u32 placement_id = 0u;
};

struct ChestOpened {
    u32 chest_id = 0u;
    u64 item_proto_id = 0u;
    u32 quantity = 1u;
    u32 money = 0u;
};

struct DialogueStarted {
    u32 area_index = 0u;
    usize message_index = 0u;
};

struct DialogueFinished {
    usize message_index = 0u;
    i32 choice = -1;
};

struct ChoicePicked {
    usize message_index = 0u;
    i32 choice = 0;
};

struct BattleStarted {
    u32 area_index = 0u;
    u32 encounter_slot = 0u;
    bool scripted = false;
    bool preemptive = false;
    bool ambush = false;
};

struct CommandCommitted {
    entt::entity actor = entt::null;
    CommandChoice choice{};
};

struct TurnStarted {
    entt::entity actor = entt::null;
    bool extra_turn = false;
};

struct ActionExecuted {
    entt::entity actor = entt::null;
    u32 action_id = 0u;
};

struct SpellCast {
    entt::entity caster = entt::null;
    u32 spell_id = 0u;
};

struct DamageDealt {
    entt::entity attacker = entt::null;
    entt::entity defender = entt::null;
    i64 amount = 0;
    bool critical = false;
    bool healed = false;
    bool missed = false;
};

struct CombatantFainted {
    entt::entity actor = entt::null;
    bool is_ally = false;
};

struct DragonTransformed {
    entt::entity actor = entt::null;
    u32 form_id = 0u;
    bool active = false;
};

struct BossPhaseChanged {
    entt::entity boss = entt::null;
    u32 previous = 0u;
    u32 current = 0u;
};

struct BattleEnded {
    bool victory = false;
    bool escaped = false;
    bool party_wiped = false;
    i64 xp = 0;
    i64 money = 0;
};

struct LevelGained {
    entt::entity member = entt::null;
    i64 new_level = 1;
};

struct ShopOpened {
    u32 store_index = 0u;
};

struct InnRested {
    u32 cost = 0u;
};

struct CampEntered {
    u32 area_index = 0u;
};

struct WorldMapEntered {
    u32 from_area = 0u;
};

struct FishHooked {
    u32 fish_id = 0u;
    u32 spot_index = 0u;
};

struct FishCaught {
    u32 fish_id = 0u;
    u32 size_cm = 0u;
};

struct FairyAssigned {
    u32 fairy_id = 0u;
    u32 job = 0u;
};

struct GameSaved {
    u32 slot = 0u;
};

struct GameLoaded {
    u32 slot = 0u;
};

} // namespace bof3
