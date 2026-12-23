#pragma once

#include <bof3/content.hpp>
#include <bof3/personal_actions.hpp>
#include <bof3/systems/area_registry.hpp>
#include <bof3/systems/enemy_scaling.hpp>
#include <bof3/systems/inventory.hpp>
#include <bof3/systems/party.hpp>
#include <bof3/systems/post_battle_recovery.hpp>
#include <engine/base/math.hpp>
#include <engine/base/strings.hpp>

#include <array>
#include <entt/entity/registry.hpp>
#include <vector>

namespace bof3 {

using namespace core;
using core::Str;
using core::StrView;

inline constexpr u32 kNewGameSceneId = 5u;
inline constexpr u32 kNewGameFadeInFrames = 16u;
inline constexpr Vec2 kNewGameStartPos{99.5f, 13.0f};
inline constexpr StrView kDefaultStartAreaId = "area024";
inline constexpr StrView kIntroMovieId = "intro_fmv";
inline constexpr StrView kNewGameMovieId = "opening_fmv";
inline constexpr usize kDefaultSaveSlotCount = 3u;
inline constexpr i64 kInitialHeroHp = 48;
inline constexpr i64 kInitialHeroAp = 16;
inline constexpr i64 kInitialHeroPower = 14;
inline constexpr i64 kInitialHeroDefense = 10;
inline constexpr i64 kInitialHeroAgility = 12;
inline constexpr i64 kInitialHeroIntelligence = 9;
inline constexpr i64 kInitialCurrency = 100;
inline constexpr i64 kInitialHerbQuantity = 3;
inline constexpr u32 kDefaultBattleTransitionTicks = 6u;
inline constexpr u32 kDefaultInnCostZenny = 20u;
inline constexpr i64 kDefaultHerbPriceZenny = 10;
inline constexpr i64 kDefaultAntidotePriceZenny = 15;
inline constexpr u32 kSaveTagParty = 0x42335053u; // "B3PS"
inline constexpr u32 kSaveTagStory = 0x42335354u; // "B3ST"
inline constexpr u32 kSaveTagMeta = 0x42334D54u;  // "B3MT"

enum class GameMode : u8 {
    Title = 0,
    StartMenu,
    ContinueLoad,
    NameEntry,
    Config,
    AreaLoading,
    Field,
    Dialogue,
    FieldMenu,
    BattleTransition,
    Battle,
    BattleVictory,
    WorldMap,
    Camp,
    Shop,
    Inn,
    GameOver,
};

[[nodiscard]] constexpr const char* GameModeName(GameMode mode) noexcept {
    constexpr std::array<const char*, static_cast<usize>(GameMode::GameOver) + 1u> kNames{
        "Title",    "StartMenu", "ContinueLoad",     "NameEntry", "Config",        "AreaLoading", "Field",
        "Dialogue", "FieldMenu", "BattleTransition", "Battle",    "BattleVictory", "WorldMap",    "Camp",
        "Shop",     "Inn",       "GameOver",
    };
    const auto idx = static_cast<usize>(mode);
    return idx < kNames.size() ? kNames[idx] : "Title";
}

[[nodiscard]] constexpr bool IsValidGameMode(u8 raw) noexcept {
    return raw <= static_cast<u8>(GameMode::GameOver);
}

// Per-subsystem toggles ensuring pay-only-for-what-you-use orchestration.
struct RuntimeFeatureFlags {
    bool enable_ai_director = true;
    bool enable_enemy_scaling = false;
    bool enable_triggers = true;
    bool enable_personal_actions = true;
    bool enable_dialogue = true;
    bool enable_post_battle_recovery = true;
    bool use_modern_battle_rules = true;
    bool enable_ui_bridge = true;
    bool enable_movies = true;
    bool enable_audio_cues = true;
    systems::RecoveryMode recovery_mode = systems::RecoveryMode::Cleanse;
};

struct SaveSlotRecord {
    Str label;
    Str area_id;
    u32 scene_id = 0u;
    u32 scene_step = 0u;
    Vec2 position{};
    u64 play_seconds = 0u;
    i64 currency = 0;
    std::vector<byte> envelope_bytes;
    bool occupied = false;
};

struct AreaLoadRequest {
    Str area_id;
    Vec2 spawn_pos{};
    u32 scene_id = 0u;
    u32 scene_step = 0u;
    u32 facing = 0u;
    u32 loading_ticks = 0u;
    u32 fade_in_frames = kNewGameFadeInFrames;
};

struct BattleRequest {
    u32 encounter_id = 0u;
    u32 boss_ai_id = 0u;
    u32 enemy_count = 1u;
    i64 enemy_level = 1;
    u32 transition_ticks = kDefaultBattleTransitionTicks;
    bool is_boss = false;
};

struct DialogueRequest {
    Str speaker;
    Str text;
    std::vector<Str> choices;
};

struct ShopItemOffer {
    core::StrID item_id{};
    Str display_name;
    i64 base_price = 0;
};

struct ShopRequest {
    Str title;
    std::vector<ShopItemOffer> offers;
};

struct InnRequest {
    Str title;
    i64 base_cost = static_cast<i64>(kDefaultInnCostZenny);
};

enum class FieldActionKind : u8 {
    None = 0,
    OpenDialogue,
    OpenFieldMenu,
    StartWarp,
    StartBattle,
    OpenShop,
    OpenInn,
    OpenWorldMap,
    OpenCamp,
};

struct FieldAction {
    FieldActionKind kind = FieldActionKind::None;
    AreaLoadRequest area{};
    BattleRequest battle{};
    DialogueRequest dialogue{};
    ShopRequest shop{};
    InnRequest inn{};
};

struct RuntimeSessionState {
    systems::PartyRoster roster;
    systems::Inventory inventory{};
    systems::DomainRegistry domain_registry;
    systems::EnemyScalingConfig scaling_config{};
    std::vector<SaveSlotRecord> save_slots;
    u32 active_save_slot = 0u;
    u32 encounters_won = 0u;
    i64 total_exp_earned = 0;
    i64 total_zenny_earned = 0;
    u32 last_battle_encounter_id = 0u;
    u32 last_boss_ai_id = 0u;
    systems::BattleOutcome last_battle_outcome = systems::BattleOutcome::Victory;
    CharacterForm leader_form = CharacterForm::RyuChild;
    bool pending_config_return_camp = false;
    bool area_is_safe_zone = false;
};

void InitializeDefaultSession(entt::registry& reg, RuntimeSessionState& session, StrView hero_name,
                              const GameContent& content);

} // namespace bof3
