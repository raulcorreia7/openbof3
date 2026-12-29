#pragma once

// [bof3:story.areas] Unified area descriptors, camera rails, and minigames (AREA000..AREA200).
// Source: bof3-decomp src/overlays/area/area000/13/ .. area199/13/, src/overlays/area/shared/

#include <bof3/assets/schema/types.hpp>
#include <bof3/story/ids.hpp>
#include <bof3/story/registry.hpp>
#include <bof3/systems/core/psx_prim_emitter.hpp>
#include <bof3/systems/core/scenario_state.hpp>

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

// DesertConfig (kDesert) and DesertNavState live in bof3/systems/core/scenario_state.hpp.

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

enum class AreaFxKind : u8 {
    None = 0u,
    DaunaDebris,
    DaunaSpark,
    ShisuSpin,
    DesertSky,
    MyriaPulse,
    DeisWallFade,
    AngelSky,
    ContestRound,
    MyriaBeam,
    LockDoor,
};

enum class AreaFlagBank : i32 {
    Scenario = 0,
    Scene = 1,
    Event = 2,
    Master = 3,
};

// Strongly-typed runtime command emitted by area enter/tick/script hooks across all 201 retail + custom areas.
struct AreaAction {
    enum class Kind : u8 {
        None = 0u,
        AreaEntered,
        WorldReload,
        CameraRailUpdate,
        SetCellPalette,
        EmitWallTrail,
        FishingTick,
        AreaScriptDispatched,
        WarpArea,
        TriggerAlarm,
        ToggleGate,
        ToggleCrane,
        TriggerQuake,
        SwitchToggle,
        EmitFx,
        SetFlag,
        DesertTick,
        OasisRefill,
        StartBattle,
        PlaySfx,
    };

    Kind kind = Kind::None;
    u32 area_id = 0u;
    Cell cell{};
    u32 param_a = 0u;
    u32 param_b = 0u;
    i32 signed_a = 0;
    i32 signed_b = 0;

    [[nodiscard]] static constexpr AreaAction Entered(u32 area, u32 features) noexcept {
        return {.kind = Kind::AreaEntered, .area_id = area, .param_a = features};
    }
    [[nodiscard]] static constexpr AreaAction WorldReload(u32 area) noexcept {
        return {.kind = Kind::WorldReload, .area_id = area};
    }
    [[nodiscard]] static constexpr AreaAction CameraRail(u32 area, i16 pitch, i16 yaw, i16 offset_y = 0) noexcept {
        return {.kind = Kind::CameraRailUpdate,
                .area_id = area,
                .param_a = static_cast<u32>(static_cast<u16>(offset_y)),
                .signed_a = pitch,
                .signed_b = yaw};
    }
    [[nodiscard]] static constexpr AreaAction CellPalette(u32 area, Cell pos, u16 palette_id) noexcept {
        return {.kind = Kind::SetCellPalette, .area_id = area, .cell = pos, .param_a = palette_id};
    }
    [[nodiscard]] static constexpr AreaAction WallTrail(u32 area, Cell pos, u16 palette_id) noexcept {
        return {.kind = Kind::EmitWallTrail, .area_id = area, .cell = pos, .param_a = palette_id};
    }
    [[nodiscard]] static constexpr AreaAction Fishing(u32 area, u32 frame_phase) noexcept {
        return {.kind = Kind::FishingTick, .area_id = area, .param_a = frame_phase};
    }
    [[nodiscard]] static constexpr AreaAction Script(u32 area, u8 script_index, u8 facing) noexcept {
        return {.kind = Kind::AreaScriptDispatched, .area_id = area, .param_a = script_index, .param_b = facing};
    }
    [[nodiscard]] static constexpr AreaAction Warp(u32 target_area, Cell dest) noexcept {
        return {.kind = Kind::WarpArea, .area_id = target_area, .cell = dest};
    }
    [[nodiscard]] static constexpr AreaAction Alarm(u32 area, u32 alarm_kind = 0u) noexcept {
        return {.kind = Kind::TriggerAlarm, .area_id = area, .param_a = alarm_kind};
    }
    [[nodiscard]] static constexpr AreaAction Gate(u32 area, bool open) noexcept {
        return {.kind = Kind::ToggleGate, .area_id = area, .param_a = open ? 1u : 0u};
    }
    [[nodiscard]] static constexpr AreaAction Crane(u32 area, bool active) noexcept {
        return {.kind = Kind::ToggleCrane, .area_id = area, .param_a = active ? 1u : 0u};
    }
    [[nodiscard]] static constexpr AreaAction Quake(u32 area, bool tide_high, i16 camera_offset_y) noexcept {
        return {
            .kind = Kind::TriggerQuake, .area_id = area, .param_a = tide_high ? 1u : 0u, .signed_a = camera_offset_y};
    }
    [[nodiscard]] static constexpr AreaAction Switch(u32 area, Cell pos, u32 mode_or_bit) noexcept {
        return {.kind = Kind::SwitchToggle, .area_id = area, .cell = pos, .param_a = mode_or_bit};
    }
    [[nodiscard]] static constexpr AreaAction Fx(u32 area, AreaFxKind fx, u32 phase_or_tier = 0u) noexcept {
        return {.kind = Kind::EmitFx, .area_id = area, .param_a = std::to_underlying(fx), .param_b = phase_or_tier};
    }
    [[nodiscard]] static constexpr AreaAction Flag(u32 area, AreaFlagBank bank, u32 bit, bool value = true) noexcept {
        return {.kind = Kind::SetFlag,
                .area_id = area,
                .param_a = bit,
                .param_b = value ? 1u : 0u,
                .signed_a = std::to_underlying(bank)};
    }
    [[nodiscard]] static constexpr AreaAction Desert(u32 area, Cell pos, u8 sky_phase, u16 water,
                                                     u32 fatigue_hits) noexcept {
        return {.kind = Kind::DesertTick,
                .area_id = area,
                .cell = pos,
                .param_a = sky_phase,
                .param_b = water,
                .signed_a = static_cast<i32>(fatigue_hits)};
    }
    [[nodiscard]] static constexpr AreaAction Oasis(u32 area, u16 water) noexcept {
        return {.kind = Kind::OasisRefill, .area_id = area, .param_a = water};
    }
    [[nodiscard]] static constexpr AreaAction Battle(u32 area, u32 encounter_id) noexcept {
        return {.kind = Kind::StartBattle, .area_id = area, .param_a = encounter_id};
    }
    [[nodiscard]] static constexpr AreaAction Sfx(u32 area, u32 sfx_id) noexcept {
        return {.kind = Kind::PlaySfx, .area_id = area, .param_a = sfx_id};
    }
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
    std::vector<AreaAction> actions{};

    void EmitAction(AreaAction action) { actions.push_back(action); }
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
void ApplyCameraRail(AreaScriptContext& ctx, const AreaCameraRail& rail);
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
