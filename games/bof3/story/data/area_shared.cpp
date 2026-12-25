// [bof3:area.shared] Source: AREA000..AREA200 (emi/area/ :: AreaSharedTick)
#include <bof3/story/data/area_program.hpp>

namespace bof3::story {
namespace {

constexpr i16 kCameraStep = 22;
constexpr u32 kEventBaseWallTrail = 0x9000u;
constexpr u32 kEventBaseAreaScript = 0xA000u;
constexpr u16 kWallTrailPaletteId = 0x10u;
constexpr u32 kAreaIdByteMask = 0xFFu;
constexpr u32 kAreaIdEventShift = 8u;

[[nodiscard]] i16 StepToward(i16 current, i16 target, i16 step) noexcept {
    if (current < target) {
        const i32 next = static_cast<i32>(current) + step;
        return next > target ? target : static_cast<i16>(next);
    }
    if (current > target) {
        const i32 next = static_cast<i32>(current) - step;
        return next < target ? target : static_cast<i16>(next);
    }
    return current;
}

} // namespace

void AreaSharedApplyCameraRail(AreaScriptContext& ctx, const AreaCameraRail& rail) noexcept {
    if (ctx.camera_locked) {
        return;
    }
    const bool in_zone =
        (rail.max_x == 0 && rail.max_y == 0) || (ctx.player_cell_x >= rail.min_x && ctx.player_cell_x <= rail.max_x &&
                                                 ctx.player_cell_y >= rail.min_y && ctx.player_cell_y <= rail.max_y);
    if (!in_zone) {
        return;
    }
    ctx.camera_pitch = StepToward(ctx.camera_pitch, rail.target_pitch, kCameraStep);
    ctx.camera_yaw = StepToward(ctx.camera_yaw, rail.target_yaw, kCameraStep);
}

void AreaSharedTriggerCellPalette(AreaScriptContext& ctx, u16 cell_x, u16 cell_y, u16 palette_id) {
    if (ctx.prim_emitter != nullptr) {
        ctx.prim_emitter->CellSetPalette(cell_x, cell_y, palette_id);
    }
}

void AreaSharedEmitWallTrail(AreaScriptContext& ctx, i32 cell_x, i32 cell_y) {
    if (cell_x >= 0 && cell_y >= 0) {
        AreaSharedTriggerCellPalette(ctx, static_cast<u16>(cell_x), static_cast<u16>(cell_y), kWallTrailPaletteId);
    }
    ctx.triggered_events.push_back(kEventBaseWallTrail | (ctx.area_id & kAreaIdByteMask));
}

u8 AreaSharedDefaultScript(AreaScriptContext& ctx, u8 script_index) {
    ctx.script_index = script_index;
    ctx.triggered_events.push_back(kEventBaseAreaScript | ((ctx.area_id & kAreaIdByteMask) << kAreaIdEventShift) |
                                   script_index);
    return ctx.result_facing;
}

} // namespace bof3::story
