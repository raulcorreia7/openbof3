#pragma once

#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/core/components.hpp>
#include <engine/core/math.hpp>
#include <engine/core/strings.hpp>
#include <engine/sim/entity_store.hpp>

#include <array>

namespace bof3 {

using ::core::i32;
using ::core::i64;
using ::core::Str;
using ::core::u32;
using ::core::u64;
using ::core::u8;
using ::core::usize;
using ::core::Vec2;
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
    constexpr std::array<cstr, static_cast<usize>(GameMode::Ending) + 1u> kNames = {
        "Logo", "OpeningMovie", "Title", "StartMenu", "NameEntry", "Config",  "Field",        "Battle",   "Dialogue",
        "Menu", "Shop",         "Inn",   "Camp",      "WorldMap",  "Fishing", "FairyVillage", "Cutscene", "Ending",
    };
    const auto index = static_cast<usize>(mode);
    return index < kNames.size() ? kNames[index] : "Title";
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
    sim::Entity actor = sim::kNullEntity;
    sim::Entity target = sim::kNullEntity;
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
    sim::Entity actor = sim::kNullEntity;
    CommandChoice choice{};
};

struct TurnStarted {
    sim::Entity actor = sim::kNullEntity;
    bool extra_turn = false;
};

struct ActionExecuted {
    sim::Entity actor = sim::kNullEntity;
    u32 action_id = 0u;
};

struct SpellCast {
    sim::Entity caster = sim::kNullEntity;
    u32 spell_id = 0u;
};

struct DamageDealt {
    sim::Entity attacker = sim::kNullEntity;
    sim::Entity defender = sim::kNullEntity;
    i64 amount = 0;
    bool critical = false;
    bool healed = false;
    bool missed = false;
};

struct CombatantFainted {
    sim::Entity actor = sim::kNullEntity;
    bool is_ally = false;
};

struct DragonTransformed {
    sim::Entity actor = sim::kNullEntity;
    u32 form_id = 0u;
    bool active = false;
};

struct BossPhaseChanged {
    sim::Entity boss = sim::kNullEntity;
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
    sim::Entity member = sim::kNullEntity;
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
