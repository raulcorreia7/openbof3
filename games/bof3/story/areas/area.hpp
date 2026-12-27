#pragma once

// [bof3:story.areas] Unified area descriptors, camera rails, and minigames (AREA000..AREA200).

#include <bof3/assets/schema/types.hpp>
#include <bof3/story/story_registry.hpp>
#include <bof3/systems/core/psx_prim_emitter.hpp>

#include <utility>
#include <vector>

namespace bof3::story {

using ::core::i16;
using ::core::i32;
using ::core::StrView;
using ::core::u16;
using ::core::u32;
using ::core::u8;
using ::core::usize;

inline constexpr u32 kAct1AreaMinId = 0u;
inline constexpr u32 kAct1AreaMaxId = 35u;
inline constexpr usize kAct1AreaCount = 36u;
inline constexpr u32 kChildhoodAreaMinId = 36u;
inline constexpr u32 kChildhoodAreaMaxId = 115u;
inline constexpr usize kChildhoodAreaCount = 80u;
inline constexpr u32 kAdultAreaMinId = 116u;
inline constexpr u32 kAdultAreaMaxId = 200u;
inline constexpr usize kAdultAreaCount = 85u;

// Key Adult landmark area IDs.
inline constexpr u32 kAreaIdEmitaiHouse = 116u;
inline constexpr u32 kAreaIdShisuParch = 130u;
inline constexpr u32 kAreaIdBlackShipBoost = 136u;
inline constexpr u32 kAreaIdDragnierSurface = 143u;
inline constexpr u32 kAreaIdContainerYard = 146u;
inline constexpr u32 kAreaIdCaerXhanLift = 148u;
inline constexpr u32 kAreaIdMyriaStationRoom = 174u;
inline constexpr u32 kAreaIdDesertOfDeath = 189u;
inline constexpr u32 kAreaIdEndGameSave = 199u;
inline constexpr u32 kAreaIdEndGameEpilogue = 200u;

// Desert of Death (AREA189) clock, water, and 12-bit star compass constants.
inline constexpr u16 kDesertOverlayDawnTick = 0x1B0u;
inline constexpr u16 kDesertOverlayDayTick = 0x1E0u;
inline constexpr u16 kDesertOverlayDuskTick = 0x390u;
inline constexpr u16 kDesertOverlayDayLength = 0x3C0u;
inline constexpr u16 kDesertOverlayInitialWater = 0xF0u;
inline constexpr u16 kDesertOverlayDayWaterDrain = 3u;
inline constexpr u16 kDesertOverlayNightWaterDrain = 1u;

inline constexpr i32 kDesertOverlayMinX = 10;
inline constexpr i32 kDesertOverlayMaxX = 30;
inline constexpr i32 kDesertOverlayMinY = 14;
inline constexpr i32 kDesertOverlayMaxY = 24;
inline constexpr i32 kDesertOverlayStartX = 24;
inline constexpr i32 kDesertOverlayStartY = 23;
inline constexpr i32 kDesertOverlayManmoMinX = 22;
inline constexpr i32 kDesertOverlayManmoMaxX = 23;
inline constexpr i32 kDesertOverlayManmoMaxY = 16;

inline constexpr i32 kDesertCompassCircle = 4096;
inline constexpr i32 kDesertCompassMask = 0xFFFu;
inline constexpr i32 kDesertNorthStarAngle = 0x200;
inline constexpr i32 kDesertEveningStarAngle = 0x400;
inline constexpr i32 kDesertFakeStarAngle = -0x200;

enum class AreaFeatureFlags : u32 {
    None = 0u,
    Interior = 1u << 0u,
    Dungeon = 1u << 1u,
    Village = 1u << 2u,
    HasCameraRails = 1u << 3u,
    HasFishing = 1u << 4u,
    HasWallTrail = 1u << 5u,
    HasCellPaletteFx = 1u << 6u,
    HasWorldReload = 1u << 7u,
};

[[nodiscard]] constexpr AreaFeatureFlags operator|(AreaFeatureFlags a, AreaFeatureFlags b) noexcept {
    return static_cast<AreaFeatureFlags>(std::to_underlying(a) | std::to_underlying(b));
}

[[nodiscard]] constexpr bool HasAreaFeature(u32 mask, AreaFeatureFlags flag) noexcept {
    return (mask & std::to_underlying(flag)) != 0u;
}

struct AreaCameraRail {
    i32 min_x = 0;
    i32 max_x = 0;
    i32 min_y = 0;
    i32 max_y = 0;
    i16 target_pitch = -682;
    i16 target_yaw = 512;
};

struct AreaDesc {
    u32 id = 0u;
    StrView name{};
    StrView display_name{};
    u32 features = 0u;
    AreaCameraRail rail{};
};

struct AreaScriptContext {
    u32 area_id = 0u;
    u32 frame_count = 0u;
    i32 player_cell_x = 0;
    i32 player_cell_y = 0;
    u8 script_index = 0u;
    u8 result_facing = 0xFFu;
    bool camera_locked = false;
    i16 camera_pitch = -682;
    i16 camera_yaw = 512;
    PsxPrimEmitter* prim_emitter = nullptr;
    std::vector<u32> triggered_events{};
};

struct AreaProgram {
    u32 area_id = 0u;
    StrView name{};
    StrView display_name{};
    u32 features = 0u;
    AreaCameraRail default_rail{};
    void (*on_enter)(AreaScriptContext& ctx) = nullptr;
    void (*on_tick)(AreaScriptContext& ctx) = nullptr;
    u8 (*on_area_script)(AreaScriptContext& ctx, u8 script_index) = nullptr;
};

// Shisu cooking minigame (AREA130).
enum class ShisuIngredient : u8 {
    None = 0u,
    Horseradish = 1u,
    Mackerel = 2u,
    Angler = 3u,
    Vinegar = 4u,
    ShalySeed = 5u,
    BadHerb = 6u,
};

enum class ShisuDishGrade : u8 {
    Uncooked = 0u,
    Failed = 1u,
    Good = 2u,
    Perfect = 3u,
};

struct ShisuCookingState {
    u8 ingredient_mask = 0u;
    u8 bad_herb_count = 0u;
    u8 shaly_seed_count = 0u;
    u8 spin_frame = 0u;
    ShisuDishGrade grade = ShisuDishGrade::Uncooked;
    bool parch_ring_active = false;
};

// Desert of Death sky phase & compass (AREA189).
enum class DesertSkyPhase : u8 {
    Night = 0u,
    Dawn = 1u,
    Day = 2u,
    Dusk = 3u,
};

struct DesertStarPoint {
    i32 screen_x = 0;
    i32 screen_y = 0;
    bool visible = false;
};

struct DesertStarCompass {
    DesertStarPoint north_star{};
    DesertStarPoint evening_star{};
    DesertStarPoint fake_star{};
    DesertStarPoint oasis_glow{};
};

struct DesertNavState {
    i32 cell_x = kDesertOverlayStartX;
    i32 cell_y = kDesertOverlayStartY;
    i32 camera_yaw = 0;
    u16 clock = 0u;
    u16 water = kDesertOverlayInitialWater;
    u16 days_elapsed = 0u;
    u32 fatigue_hits = 0u;
    u32 hp_drain_ticks = 0u;
    bool manmo_triggered = false;
    bool oasis_returned = false;
};

// Shared area lifecycle helpers.
void AreaSharedApplyCameraRail(AreaScriptContext& ctx, const AreaCameraRail& rail) noexcept;
void AreaSharedTriggerCellPalette(AreaScriptContext& ctx, u16 cell_x, u16 cell_y, u16 palette_id);
void AreaSharedEmitWallTrail(AreaScriptContext& ctx, i32 cell_x, i32 cell_y);
[[nodiscard]] u8 AreaSharedDefaultScript(AreaScriptContext& ctx, u8 script_index);

// Shisu cooking & Desert of Death helpers.
void ShisuAddIngredient(ShisuCookingState& state, ShisuIngredient ingredient) noexcept;
[[nodiscard]] ShisuDishGrade ShisuEvaluateDish(ShisuCookingState& state) noexcept;
void Area130EmitParchSpinFx(ShisuCookingState& state, PsxPrimEmitter* emitter);
[[nodiscard]] DesertSkyPhase ClassifyDesertSky(u16 clock) noexcept;
[[nodiscard]] DesertStarCompass ComputeDesertCompass(const DesertNavState& nav) noexcept;
[[nodiscard]] StrView DesertDirectionsNote(bool fix_desert_notes = false) noexcept;
void EmitDesertCompassOverlay(const DesertNavState& nav, PsxPrimEmitter* emitter);
void StepDesertNavigation(DesertNavState& nav, i32 dx, i32 dy, u16 clock_advance, PsxPrimEmitter* emitter = nullptr);

// Registration APIs (per-act and unified).
void RegisterAct1AreaPrograms(ProgramRegistry<AreaProgram>& registry);
void RegisterChildhoodAreas(ProgramRegistry<AreaProgram>& registry);
void RegisterAdultAreas(ProgramRegistry<AreaProgram>& registry);
void RegisterAllAreaPrograms(ProgramRegistry<AreaProgram>& registry);

} // namespace bof3::story
