#pragma once

// Modern C++23 scene environment POD descriptors shared between the PSX GPU
// runtime and the BOF3 video/scene bridge (zero C89 translation units include
// this header; FieldEnvironment stays trivially copyable for snapshot I/O).

#include <array>
#include <cstddef>
#include <cstdint>
#include <type_traits>

enum SceneEnvironment : std::uint32_t {
    SceneDefault,
    SceneMine,
    SceneWoods,
    SceneRoad,
    SceneCamp,
    SceneWater,
    SceneDesert,
    SceneBattle,
    SceneMap,
    SceneOutdoor,
    SceneOutdoorBattle
};

namespace psx {
// Sheltered camps and interiors retain their authored light cycle.
[[nodiscard]] constexpr bool ReceivesSunlight(SceneEnvironment region) noexcept {
    return region == SceneWoods || region == SceneRoad || region == SceneWater || region == SceneDesert ||
           region == SceneMap || region == SceneOutdoor || region == SceneOutdoorBattle;
}
} // namespace psx

enum {
    SceneEnvFlagPaused = 1 << 0,
    SceneEnvFlagHasClock = 1 << 1,
    SceneEnvFlagChrysm = 1 << 2,
    SceneEnvFlagNoEffectLight = 1 << 3,
    SceneEnvFlagWidescreenScene = 1 << 4,
    SceneEnvFlagStandard4x3Scene = 1 << 5,
    SceneEnvFlagBoundedStage = 1 << 6,
    SceneEnvFlagLeftStage = 1 << 7
};

// Field atlases share texture pages, palettes and cell coordinates. The
// active family selects native sources without granting light to other maps.
enum {
    SceneAtlasCommon = 0,
    SceneAtlasCamp = 1,
    SceneAtlasManor = 2,
    SceneAtlasHearth = 3,
    SceneAtlasMagma = 4,
    SceneAtlasStation = 5,
    SceneAtlasDream = 6,
    SceneAtlasWhelp = 7,
    SceneAtlasVolcano = 8,
    SceneAtlasMarket = 9,
    SceneAtlasLock = 10,
    SceneAtlasBridge = 11,
    SceneAtlasTidal = 12,
    SceneAtlasSanctuary = 13,
    SceneAtlasPlant = 14,
    SceneAtlasWyndia = 15,
    SceneAtlasTableLights = 16,
    SceneAtlasRelay = 17,
    SceneAtlasOilLamp = 18,
    SceneAtlasForge = 19,
    SceneAtlasAngelTower = 20,
    SceneAtlasCount
};

inline constexpr std::size_t kSceneMaxBattleCombatants = 11u;

// Scenery beyond the base viewport, in logical columns. The low nibble
// describes the left wing, the high nibble the right. Zero leaves a wing open.
enum { SceneWingUnit = 24, SceneWingBits = 4, SceneWingMask = (1 << SceneWingBits) - 1 };

enum {
    SceneBattleVisActiveActor = 1 << 0,
    SceneBattleVisTargetActor = 1 << 1,
    SceneBattleVisBoss = 1 << 2,
    SceneBattleVisSpellActive = 1 << 3
};

enum {
    SceneAuraActive = 1 << 0,
    SceneAuraDragonForm = 1 << 1,
    SceneAuraWeretiger = 1 << 2,
    SceneAuraStanceFocus = 1 << 3,
    SceneAuraWardBarrier = 1 << 4,
    SceneAuraStatBuff = 1 << 5,
    SceneAuraStatDebuff = 1 << 6,
    SceneAuraVulnCurse = 1 << 7,
    SceneAuraVulnFire = 1 << 8
};

enum { SceneCombatantHintMask = 0x7F, SceneCombatantEnemyFlag = 0x80 };

// Projected footprint of a walkable sprite. Zero axes indicate an ordinary actor.
struct SceneSpriteSurface {
    std::uint8_t half_width = 0u;
    std::uint8_t half_height = 0u;
    std::uint8_t depth_delta = 0u;
};

struct BattleCombatantVisual {
    std::int16_t screen_x = 0;
    std::int16_t screen_y = 0;
    std::uint16_t status_flags = 0u;
    std::uint16_t aura_flags = 0u;
    std::uint8_t form_or_stat_hint = 0u;
    SceneSpriteSurface surface{};
    float view_z = 0.0f;
};

// A flush edge spends both widescreen margins on the opposite side of the arena.
enum { SceneAnchorCenter = 0, SceneAnchorLeft = -1, SceneAnchorRight = 1, SceneFullMargin = INT8_MAX };

struct FieldEnvironment {
    SceneEnvironment region = SceneDefault;
    std::uint32_t frame = 0u;
    std::int16_t foot_x = 0;
    std::int16_t foot_y = 0;
    float foot_view_z = 0.0f;
    int walking = 0;
    float cam_x = 0.0f;
    float cam_y = 0.0f;
    float cam_yaw = 0.0f;
    std::uint32_t clock_tick = 0u;
    std::uint8_t flags = 0u;
    std::uint8_t scenery_limits = 0u;
    std::uint16_t area_id = 0u;
    std::uint16_t active_bmagic_id = 0u;
    std::int16_t active_actor_x = 0;
    std::int16_t active_actor_y = 0;
    std::uint16_t light_atlas = 0u;
    float active_actor_view_z = 0.0f;
    std::int16_t target_actor_x = 0;
    std::int16_t target_actor_y = 0;
    float target_actor_view_z = 0.0f;
    std::uint16_t active_ability_id = 0u;
    std::uint16_t active_element_mask = 0u;
    std::uint8_t battle_visual_flags = 0u;
    // Live actors lead the array. Walkable scenery, if any, follows them
    // and ends at the first entry without a surface.
    std::uint8_t combatant_count = 0u;
    // Signed pan in pixels. The two limits reserve an entire visible margin.
    std::int8_t stage_anchor = 0;
    std::uint8_t stage_top = 0u;
    std::array<BattleCombatantVisual, kSceneMaxBattleCombatants> combatants{};
};

static_assert(std::is_trivially_copyable_v<FieldEnvironment>);
