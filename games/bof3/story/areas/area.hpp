#pragma once

// [bof3:story.areas] Unified area descriptors, camera rails, and minigames (AREA000..AREA200).
// Source: bof3-decomp src/overlays/area/area000/13/ .. area199/13/, src/overlays/area/shared/

#include <bof3/assets/schema/types.hpp>
#include <bof3/story/ids.hpp>
#include <bof3/story/registry.hpp>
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

// Desert of Death (AREA189) clock, water, grid bounds, and 12-bit star compass config.
struct DesertConfig {
    u16 dawn_tick = 0x1B0u;
    u16 day_tick = 0x1E0u;
    u16 dusk_tick = 0x390u;
    u16 day_length = 0x3C0u;
    u16 initial_water = 0xF0u;
    u16 transition_water_bonus = 8u;
    u16 day_water_drain = 3u;
    u16 night_water_drain = 1u;
    u8 hp_drains_per_fatigue = 4u;
    u8 facing_count = 16u;
    u8 facing_mask = 0x0Fu;

    i32 min_x = 10;
    i32 max_x = 30;
    i32 min_y = 14;
    i32 max_y = 24;
    Cell start{24u, 23u};
    i32 manmo_min_x = 22;
    i32 manmo_max_x = 23;
    i32 manmo_max_y = 16;

    static constexpr usize kTreasureCount = 6u;

    i32 compass_circle = 4096;
    i32 compass_mask = 0xFFFu;
    i32 north_star_angle = 0x200;
    i32 evening_star_angle = 0x400;
    i32 fake_star_angle = -0x200;
};

inline constexpr DesertConfig kDesert{};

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

struct AreaCameraPreset {
    i16 pitch = -682;
    i16 yaw = 512;
};

inline constexpr AreaCameraPreset kCamOutdoor{-682, 512};
inline constexpr AreaCameraPreset kCamInterior{-560, 512};
inline constexpr AreaCameraPreset kCamDungeon{-620, 512};
inline constexpr AreaCameraPreset kCamWorldMap{-740, 512};

struct AreaDesc {
    u32 id = 0u;
    StrView name{};
    StrView display_name{};
    u32 features = 0u;
    AreaCameraRail rail{};
};

[[nodiscard]] constexpr AreaDesc MakeArea(u32 id, StrView name, StrView display_name, AreaFeatureFlags features,
                                          i32 max_x, i32 max_y, AreaCameraPreset cam = kCamOutdoor) noexcept {
    return AreaDesc{
        .id = id,
        .name = name,
        .display_name = display_name,
        .features = std::to_underlying(features),
        .rail = {0, max_x, 0, max_y, cam.pitch, cam.yaw},
    };
}

[[nodiscard]] constexpr AreaDesc MakeArea(u32 id, StrView name, StrView display_name, AreaFeatureFlags features,
                                          AreaCameraRail rail) noexcept {
    return AreaDesc{
        .id = id,
        .name = name,
        .display_name = display_name,
        .features = std::to_underlying(features),
        .rail = rail,
    };
}

struct AreaProgram;

// Instance-scoped puzzle, switch, stealth, tide, elevator, and Deis staged-corner state.
struct AreaPuzzleState {
    u8 mode = 0u;
    u8 step = 0u;
    u8 sub_step = 0u;
    u8 facing = 0u;
    u8 cell_type = 0u;
    u8 leader_character_id = 0u;
    u8 message_choice = 0u;
    u8 scene_mode = 0u;
    u16 timer = 0u;
    u16 screen_x = 0u;
    u16 screen_y = 0u;
    i16 camera_offset_y = 0;
    u32 battle_count = 0u;
    u32 script_var_0 = 0u;
    u32 script_var_1 = 0u;
    u32 script_var_2 = 0u;
    u32 scene_flags_mask = 0u;
    u64 event_flags_mask = 0u;
    u32 masters_met_mask = 0u;
    u32 scenario_flags_mask = 0u;
    u8 deis_corner_codes = 0u;
    u8 deis_wall_fade = 0u;
    u8 deis_mote_active_count = 0u;
    bool deis_mote_hold_latched = false;
    bool deis_mote_fall_latched = false;
    bool battle_active = false;
    bool input_held = false;
    bool tide_high = false;
    bool gate_open = false;
    bool crane_active = false;
    bool alarm_triggered = false;
    bool portal_triggered = false;
    u32 pending_warp_area = 0xFFFFFFFFu;
    Cell pending_warp_cell{};
};

struct DesertNavState {
    i32 cell_x = static_cast<i32>(kDesert.start.x);
    i32 cell_y = static_cast<i32>(kDesert.start.y);
    i32 pos_x_fixed = static_cast<i32>(kDesert.start.x) << 8;
    i32 pos_y_fixed = static_cast<i32>(kDesert.start.y) << 8;
    i32 camera_yaw = 0;
    u16 clock = 0u;
    u16 water = kDesert.initial_water;
    u16 days_elapsed = 0u;
    u32 fatigue_hits = 0u;
    u32 hp_drain_ticks = 0u;
    u8 facing = 2u;
    u8 return_facing = 2u;
    u8 drain_counter = 0u;
    u8 treasure_flags_mask = 0u;
    bool manmo_triggered = false;
    bool oasis_returned = false;
    bool initialized = false;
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
    DesertNavState desert_nav{};
    PsxPrimEmitter* prim_emitter = nullptr;
    const AreaProgram* program = nullptr;
    std::vector<u32> triggered_events{};
    AreaPuzzleState puzzle{};
};

// Default area lifecycle hooks (inherited automatically by AreaProgram).
void OnDefaultAreaEnter(AreaScriptContext& ctx);
void OnDefaultAreaTick(AreaScriptContext& ctx);
[[nodiscard]] u8 RunDefaultAreaScript(AreaScriptContext& ctx, u8 script_index);

struct AreaProgram {
    u32 area_id = 0u;
    Str name{};
    Str display_name{};
    u32 features = 0u;
    AreaCameraRail default_rail{};
    ::core::StrID script_hook_id{};
    void* userdata = nullptr;
    void (*on_enter)(AreaScriptContext& ctx) = OnDefaultAreaEnter;
    void (*on_tick)(AreaScriptContext& ctx) = OnDefaultAreaTick;
    u8 (*on_area_script)(AreaScriptContext& ctx, u8 script_index) = RunDefaultAreaScript;

    void Enter(AreaScriptContext& ctx) const {
        ctx.program = this;
        if (on_enter != nullptr) {
            on_enter(ctx);
        }
    }

    void Tick(AreaScriptContext& ctx) const {
        ctx.program = this;
        if (on_tick != nullptr) {
            on_tick(ctx);
        }
    }

    [[nodiscard]] u8 RunScript(AreaScriptContext& ctx, u8 script_index) const {
        ctx.program = this;
        return on_area_script != nullptr ? on_area_script(ctx, script_index) : 0u;
    }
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
    u8 horseradish_count = 0u;
    u8 spin_frame = 0u;
    i32 base_angle = 0;
    i32 topping_angle = 0;
    i32 topping_ratio_score = 0;
    i32 seasoning_ratio_score = 0;
    i32 balance_score = 0;
    i32 dish_score = 0;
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

// Shared area lifecycle helpers.
void ApplyCameraRail(AreaScriptContext& ctx, const AreaCameraRail& rail) noexcept;
void SetCellPalette(AreaScriptContext& ctx, u16 cell_x, u16 cell_y, u16 palette_id);
void EmitWallTrail(AreaScriptContext& ctx, i32 cell_x, i32 cell_y);

// Custom 1:1 area puzzle and script callbacks (area_callbacks.cpp).
[[nodiscard]] bool HasCustomAreaCallback(u32 area_id) noexcept;
void OnCustomAreaEnter(AreaScriptContext& ctx);
void OnCustomAreaTick(AreaScriptContext& ctx);
[[nodiscard]] u8 RunCustomAreaScript(AreaScriptContext& ctx, u8 script_index);

// Shisu cooking & Desert of Death helpers.
void ShisuAddIngredient(ShisuCookingState& state, ShisuIngredient ingredient) noexcept;
[[nodiscard]] ShisuDishGrade ShisuEvaluateDish(ShisuCookingState& state) noexcept;
void EmitShisuParchSpinFx(ShisuCookingState& state, PsxPrimEmitter* emitter);
[[nodiscard]] DesertSkyPhase ClassifyDesertSky(u16 clock) noexcept;
[[nodiscard]] DesertStarCompass ComputeDesertCompass(const DesertNavState& nav) noexcept;
[[nodiscard]] StrView DesertDirectionsNote(bool fix_desert_notes = false) noexcept;
[[nodiscard]] u16 DesertTreasureFlagAt(i32 cell_x, i32 cell_y, u8* out_bit_index = nullptr) noexcept;
[[nodiscard]] u8 ApplyDesertFacingJitter(u8 facing16, u32 roll_0_to_3) noexcept;
void EmitDesertCompassOverlay(const DesertNavState& nav, PsxPrimEmitter* emitter);
void StepDesertFacingMove(DesertNavState& nav, u8 facing16, u16 clock_advance, PsxPrimEmitter* emitter = nullptr);
void StepDesertNavigation(DesertNavState& nav, i32 dx, i32 dy, u16 clock_advance, PsxPrimEmitter* emitter = nullptr);

// Registration APIs (per-act and unified).
void RegisterAct1AreaPrograms(ProgramRegistry<AreaProgram>& registry);
void RegisterChildhoodAreas(ProgramRegistry<AreaProgram>& registry);
void RegisterAdultAreas(ProgramRegistry<AreaProgram>& registry);
void RegisterAllAreaPrograms(ProgramRegistry<AreaProgram>& registry);

} // namespace bof3::story
