#pragma once

#include <bof3/domain/actor/actor_layout.hpp>
#include <bof3/domain/actor/actor_pool.hpp>

namespace bof3::domain::actor {

using CellSetCodeFn = void (*)(i32, i32, i32);
using RampClearFn = void (*)(i32);
using SceneSelectFn = i32 (*)(i32);
using ScriptSelectI32Fn = void (*)(i32);

inline constexpr u8 kActionIndexUnset = 0x7Fu;
inline constexpr i32 kCellCodeOccupied = 0x10;
inline constexpr u8 kActorModeRequestScript = 0x06u;

struct SpawnContext {
    u8* scratchpad = nullptr;
    u8* actors = nullptr;
    u8* party_actors = nullptr;
    u8** current_actor = nullptr;
    const u8* area_load = nullptr;
    const u8* search_spot_flags = nullptr;
    MutBytesFn set_self = nullptr;
    VoidFn reset_motion = nullptr;
    MutBytesFn init_scratchpad = nullptr;
    RampClearFn ramp_clear = nullptr;
    HeightSampleFn height_sample = nullptr;
    ConstBytesFn set_option_flags = nullptr;
    CellSetCodeFn set_cell_code = nullptr;
    SceneSelectFn scene_select = nullptr;
    ScriptSelectI32Fn script_select = nullptr;
    VoidFn start_facing_script = nullptr;
};

inline void mark_footprint_cells(const u8* self, CellSetCodeFn set_cell) {
    const auto ix = read_at<i16>(self, kActorPosXOffset + 2u);
    const auto iy = read_at<i16>(self, kActorPosYOffset + 2u);
    const bool fx = read_at<u16>(self, kActorPosXOffset) != 0u;
    const bool fy = read_at<u16>(self, kActorPosYOffset) != 0u;
    set_cell(ix, iy, kCellCodeOccupied);
    if (fx) {
        set_cell(static_cast<i16>(static_cast<u16>(ix) + 1u), iy, kCellCodeOccupied);
    }
    if (fy) {
        set_cell(ix, static_cast<i16>(static_cast<u16>(iy) + 1u), kCellCodeOccupied);
    }
    if (fx && fy) {
        set_cell(static_cast<i16>(static_cast<u16>(ix) + 1u), static_cast<i16>(static_cast<u16>(iy) + 1u),
                 kCellCodeOccupied);
    }
}

inline void reset_spawn_tint_dark(u8* actor) noexcept {
    write_at<i8>(actor, kActorTintROffset, -0x80);
    write_at<i8>(actor, kActorTintGOffset, -0x80);
    write_at<i8>(actor, kActorTintBOffset, -0x80);
    write_at<u8>(actor, kActorTintFlagsOffset, 2u);
}

inline void init_def_row_actor(u8* actor, const u8* script, const SpawnContext& ctx, bool is_party) {
    const i32 x = pack_fixed_bytes(script[1], script[2]);
    const i32 y = pack_fixed_bytes(script[3], script[4]);
    write_at<i32>(actor, kActorPosXOffset, x);
    write_at<i32>(actor, kActorPosYOffset, y);
    write_at<i16>(actor, kActorPosZIntOffset, static_cast<i16>(ctx.height_sample(x, y)));
    write_at<u8>(actor, kActorModeOffset, script[5]);
    write_at<u8>(actor, kActorStepOffset, script[7]);
    const auto var3 = is_party ? static_cast<u8>((script[0] >> 4) - 1) : static_cast<u8>(script[0] >> 4);
    write_at<u8>(actor, kActorVarsOffset + 3u, var3);
    write_at<i32>(actor, kActorGravityOffset, 0);
    write_at<i32>(actor, kActorArgs0Offset, 0);
    write_at<i32>(actor, kActorArgs1Offset, 0);
    const auto* table = read_at<const u8*>(actor, kActorRange54TableOffset);
    write_at<u32>(actor, kActorVoiceFlagsRawOffset, table[2]);
    write_at<i32>(actor, kActorBestDistSqOffset, 0);
    write_at<i32>(actor, kActorWalkDestYOffset, 0);
    write_at<i32>(actor, kActorWalkDestXOffset, 0);
    write_at<u8>(actor, kActorScriptIndexOffset, script[0x0Au]);
    write_at<u8>(actor, kActorMoveModeOffset, script[6]);
    write_at<u16>(actor, kActorMessageIdOffset, read_be16(script, 0x0Cu));
    write_at<u8>(actor, kActorActionIndexOffset, kActionIndexUnset);
    ctx.set_option_flags(script + 8);
    reset_spawn_tint_dark(actor);
}

inline void spawn_from_def_row(u8* script, const SpawnContext& ctx) {
    const auto slot = read_at<i16>(ctx.scratchpad, kScratchHalf0Offset);
    if (slot < 0 || slot >= static_cast<i16>(kActorFieldCount)) {
        return;
    }
    u8* actor = ctx.actors + static_cast<usize>(slot) * kActorStride;
    ctx.set_self(actor);
    *ctx.current_actor = actor;
    u8* def_rows = read_at<u8*>(ctx.area_load, kAreaLoadDefRowsOffset);
    u8* tile = def_rows + static_cast<usize>(script[9]) * kAreaDefRowStride;
    write_at<u8>(actor, kActorDirectionOffset, static_cast<u8>(script[0] & 0x0Fu));
    ctx.reset_motion();
    ctx.init_scratchpad(tile);
    ctx.ramp_clear(4);
    init_def_row_actor(actor, script, ctx, false);
    if (script[6] == 0u) {
        mark_footprint_cells(actor, ctx.set_cell_code);
    }
    write_at<i16>(ctx.scratchpad, kScratchHalf0Offset, static_cast<i16>(slot + 1));
}

inline void spawn_party_from_def_row(u8* script, const SpawnContext& ctx) {
    const u8 index = script[0x0Bu];
    u8* actor = ctx.party_actors + static_cast<usize>(index) * kActorStride;
    ctx.set_self(actor);
    *ctx.current_actor = actor;
    u8* def_rows = read_at<u8*>(ctx.area_load, kAreaLoadDefRowsOffset);
    u8* src = def_rows + static_cast<usize>(script[9]) * kAreaDefRowStride;
    write_at<u8>(actor, kActorDirectionOffset, static_cast<u8>(script[0] & 0x0Fu));
    ctx.reset_motion();
    ctx.ramp_clear(index);
    ctx.init_scratchpad(src);
    init_def_row_actor(actor, script, ctx, true);
}

inline void spawn_search_spot(const u8* data, const SpawnContext& ctx) {
    const auto slot = read_at<i16>(ctx.scratchpad, kScratchHalf0Offset);
    if (slot < 0 || slot >= static_cast<i16>(kActorFieldCount)) {
        return;
    }
    u8* actor = ctx.actors + static_cast<usize>(slot) * kActorStride;
    ctx.set_self(actor);
    *ctx.current_actor = actor;
    const u16 scene_id = read_be16(data, 1u);
    write_at<u16>(ctx.scratchpad, kScratchRayYOffset, scene_id);
    ctx.reset_motion();
    (void)ctx.scene_select(scene_id);
    write_at<u8>(actor, kActorFlagsOffset, kActorFlagInUse);
    const i32 x = pack_fixed_bytes(data[4], data[5]);
    const i32 y = pack_fixed_bytes(data[6], data[7]);
    write_at<i32>(actor, kActorPosXOffset, x);
    write_at<i32>(actor, kActorWalkDestXOffset, x);
    write_at<i32>(actor, kActorPosYOffset, y);
    write_at<i32>(actor, kActorWalkDestYOffset, y);
    write_at<i32>(actor, kActorBestDistSqOffset, 0);
    write_at<i16>(actor, kActorPosZIntOffset, static_cast<i16>(ctx.height_sample(x, y)));
    write_at<u8>(actor, kActorModeOffset, kActorModeRequestScript);
    write_at<u8>(actor, kActorStepOffset, 0u);
    write_at<u8>(actor, kActorDirectionOffset, static_cast<u8>(data[0] & 0x0Fu));
    write_at<u8>(actor, kActorVarsOffset + 3u, static_cast<u8>(data[0] >> 4));
    write_at<u8>(actor, kActorMoveModeOffset, 0u);
    write_at<u8>(actor, kActorActionIndexOffset, kActionIndexUnset);
    ctx.set_option_flags(data + 0x0Bu);
    if ((data[3] & 0x80u) != 0u) {
        write_at<u8>(actor, kActorFlagsOffset,
                     static_cast<u8>(read_at<u8>(actor, kActorFlagsOffset) | kActorFlagSemiTransparent));
    }
    write_at<u8>(actor, kActorTintROffset, 0u);
    write_at<u8>(actor, kActorTintGOffset, 0u);
    write_at<u8>(actor, kActorTintBOffset, 0u);
    write_at<u8>(actor, kActorTintFlagsOffset, static_cast<u8>(data[3] & 0x0Fu));
    write_at<u8>(actor, kActorDrawLayerOffset, 6u);
    write_at<u16>(actor, kActorMessageIdOffset, 0u);
    write_at<u32>(actor, kActorArgs0Offset, read_be16(data, 9u));
    write_at<u8>(actor, kActorVarsOffset + 2u, data[8]);
    write_at<u8>(actor, kActorParamOffset, data[0x0Cu]);
    const auto mirror = static_cast<u8>((read_at<u8>(actor, kActorOptionFlagsOffset) >> 2) & 0x01u);
    write_at<u8>(actor, kActorMirrorOffset, mirror);
    const u8 flag_idx = data[8];
    if (((ctx.search_spot_flags[flag_idx >> 3] >> (flag_idx & 0x07u)) & 0x01u) != 0u) {
        if ((data[0x0Cu] & 0x01u) != 0u) {
            write_at<u8>(actor, kActorFlagsOffset, 0u);
            return;
        }
        if (read_at<u16>(actor, kActorPosXOffset) == 0u && read_at<u16>(actor, kActorPosYOffset) == 0u) {
            ctx.set_cell_code(read_at<i16>(actor, kActorPosXOffset + 2u), read_at<i16>(actor, kActorPosYOffset + 2u),
                              kCellCodeOccupied);
        }
        ctx.script_select(1);
    } else {
        ctx.script_select(0);
    }
    write_at<i16>(ctx.scratchpad, kScratchHalf0Offset, static_cast<i16>(slot + 1));
}

inline void spawn_attached_fixed_flags(u8* script, const SpawnContext& ctx) {
    const auto slot = read_at<i16>(ctx.scratchpad, kScratchHalf0Offset);
    if (slot < 0 || slot >= static_cast<i16>(kActorFieldCount)) {
        return;
    }
    u8* actor = ctx.actors + static_cast<usize>(slot) * kActorStride;
    ctx.set_self(actor);
    *ctx.current_actor = actor;
    const u16 scene_id = read_be16(script, 1u);
    write_at<u16>(ctx.scratchpad, kScratchRayYOffset, scene_id);
    ctx.reset_motion();
    (void)ctx.scene_select(scene_id);
    write_at<u8>(actor, kActorFlagsOffset, kActorFlagInUse);
    const i32 x = pack_fixed_bytes(script[5], script[6]);
    const i32 y = pack_fixed_bytes(script[7], script[8]);
    write_at<i32>(actor, kActorPosXOffset, x);
    write_at<i32>(actor, kActorWalkDestXOffset, x);
    write_at<i32>(actor, kActorPosYOffset, y);
    write_at<i32>(actor, kActorWalkDestYOffset, y);
    write_at<i32>(actor, kActorBestDistSqOffset, 0);
    write_at<i16>(actor, kActorPosZIntOffset, static_cast<i16>(ctx.height_sample(x, y)));
    write_at<u8>(actor, kActorModeOffset, script[9]);
    write_at<u8>(actor, kActorStepOffset, script[0x0Bu]);
    write_at<u8>(actor, kActorDirectionOffset, static_cast<u8>(script[0] & 0x0Fu));
    write_at<u8>(actor, kActorVarsOffset + 3u, static_cast<u8>(script[0] >> 4));
    write_at<u32>(actor, kActorArgs0Offset, script[0x10u]);
    write_at<u32>(actor, kActorArgs1Offset, script[0x11u]);
    write_at<u16>(actor, kActorHalfWidthOffset, script[3]);
    write_at<u16>(actor, kActorHalfHeightOffset, script[4]);
    write_at<u16>(actor, kActorMessageIdOffset, read_be16(script, 0x0Du));
    write_at<u8>(actor, kActorScriptIndexOffset, script[0x0Fu]);
    write_at<u8>(actor, kActorMoveModeOffset, script[0x0Au]);
    write_at<u8>(actor, kActorActionIndexOffset, kActionIndexUnset);
    ctx.set_option_flags(script + 0x0Cu);
    write_at<u8>(actor, kActorTintROffset, 0u);
    write_at<u8>(actor, kActorTintGOffset, 0u);
    write_at<u8>(actor, kActorTintBOffset, 0u);
    write_at<u8>(actor, kActorTintFlagsOffset, 2u);
    ctx.start_facing_script();
    write_at<i16>(ctx.scratchpad, kScratchHalf0Offset, static_cast<i16>(slot + 1));
}

inline void set_option_flags(SelfPtrFn get_self, u8* current_actor, const u8* route_speed_scale, const u8* script) {
    get_self()[kActorOptionFlagsOffset] = script[0];
    if ((script[0] & kActorOptHiddenOnSpawn) != 0u) {
        u8* self = get_self();
        self[kActorFlagsOffset] = static_cast<u8>(self[kActorFlagsOffset] | kActorFlagHidden);
    }
    if ((script[0] & kActorOptNoScriptStart) != 0u) {
        current_actor[kActorInteractionFlagsOffset] =
            static_cast<u8>(current_actor[kActorInteractionFlagsOffset] & ~kActorInteractionScriptPending);
    }
    get_self()[kActorScaleFlagOffset] = ((script[0] & kActorOptNoScale) != 0u) ? 0u : 1u;
    const u8 mode = current_actor[kActorMoveModeOffset];
    if (mode != 0u && route_speed_scale[mode] != 0u) {
        get_self()[kActorCounterOffset] = static_cast<u8>(0x10u / static_cast<u32>(route_speed_scale[mode]));
    }
}

} // namespace bof3::domain::actor
