#pragma once

#include <bof3/types.hpp>

#include <array>
#include <cstring>

namespace bof3::actor_script_ops {

// Verified LP64 offsets for Actor, ScriptState, AreaLoad, TileRun, and ScratchPad.
inline constexpr usize kActorStride = 0xA8u;
inline constexpr usize kActorFlagsOffset = 0x00u;
inline constexpr usize kActorModeOffset = 0x01u;
inline constexpr usize kActorStepOffset = 0x02u;
inline constexpr usize kActorVarsOffset = 0x03u;
inline constexpr usize kActorOptionFlagsOffset = 0x07u;
inline constexpr usize kActorDirectionOffset = 0x08u;
inline constexpr usize kActorTimerOffset = 0x09u;
inline constexpr usize kActorCounterOffset = 0x0Au;
inline constexpr usize kActorParamOffset = 0x0Bu;
inline constexpr usize kActorVelXOffset = 0x0Cu;
inline constexpr usize kActorVelYOffset = 0x10u;
inline constexpr usize kActorVelZOffset = 0x14u;
inline constexpr usize kActorArgs0Offset = 0x18u;
inline constexpr usize kActorArgs1Offset = 0x1Cu;
inline constexpr usize kActorGravityOffset = 0x20u;
inline constexpr usize kActorDrawLayerOffset = 0x29u;
inline constexpr usize kActorMirrorOffset = 0x2Au;
inline constexpr usize kActorPosXOffset = 0x34u;
inline constexpr usize kActorPosYOffset = 0x38u;
inline constexpr usize kActorPosZOffset = 0x3Cu;
inline constexpr usize kActorPosZIntOffset = 0x3Eu;
inline constexpr usize kActorRange54TableOffset = 0x60u;
inline constexpr usize kActorTintRawOffset = 0x6Cu;
inline constexpr usize kActorTintFlagsOffset = 0x6Cu;
inline constexpr usize kActorTintROffset = 0x6Du;
inline constexpr usize kActorTintGOffset = 0x6Eu;
inline constexpr usize kActorTintBOffset = 0x6Fu;
inline constexpr usize kActorVoiceFlagsRawOffset = 0x80u;
inline constexpr usize kActorInteractionFlagsOffset = 0x84u;
inline constexpr usize kActorScriptIndexOffset = 0x87u;
inline constexpr usize kActorMoveModeOffset = 0x88u;
inline constexpr usize kActorTargetDirOffset = 0x89u;
inline constexpr usize kActorMessageIdOffset = 0x8Cu;
inline constexpr usize kActorScriptCursorOffset = 0x8Eu;
inline constexpr usize kActorWalkDestXOffset = 0x90u;
inline constexpr usize kActorWalkDestYOffset = 0x94u;
inline constexpr usize kActorBestDistSqOffset = 0x98u;
inline constexpr usize kActorHalfWidthOffset = 0x9Cu;
inline constexpr usize kActorHalfHeightOffset = 0x9Eu;
inline constexpr usize kActorFadeSlotOffset = 0xA3u;
inline constexpr usize kActorActionIndexOffset = 0xA4u;

inline constexpr usize kScriptFlagsOffset = 0x00u;
inline constexpr usize kScriptIndexOffset = 0x03u;
inline constexpr usize kScriptCursorOffset = 0x0Au;

inline constexpr usize kGameFlagsOffset = 0x3FCu;
inline constexpr usize kPartyMemberCharIdOffset = 0x89u;
inline constexpr usize kPartyMemberFieldIndexOffset = 0x134u;
inline constexpr usize kAreaDefRowStride = 0x10u;

inline constexpr usize kAreaLoadDefRowsOffset = 0x10u;
inline constexpr usize kAreaLoadActorIndicesOffset = 0x30u;
inline constexpr usize kAreaLoadTileRunsOffset = 0x58u;
inline constexpr usize kAreaLoadLastRunOffset = 0x61u;

inline constexpr usize kTileRunStride = 0x08u;
inline constexpr usize kTileRunXOffset = 0x00u;
inline constexpr usize kTileRunYOffset = 0x01u;
inline constexpr usize kTileRunFlagsOffset = 0x02u;
inline constexpr usize kTileRunLengthOffset = 0x03u;

inline constexpr usize kScratchHalf0Offset = 0x00u;
inline constexpr usize kScratchRayYOffset = 0x02u;
inline constexpr usize kScratchSelfOffset = 0x48u;

inline constexpr u8 kActorFlagInUse = 0x01u;
inline constexpr u8 kActorFlagSemiTransparent = 0x20u;
inline constexpr u8 kActorFlagHidden = 0x40u;
inline constexpr u8 kActorModeRequestScript = 0x06u;
inline constexpr u8 kActorOptNoScriptStart = 0x04u;
inline constexpr u8 kActorOptRouteLocked = 0x08u;
inline constexpr u8 kActorOptNoTarget = 0x80u;
inline constexpr u8 kActorInteractionFadeWhite = 0x02u;
inline constexpr u8 kActorInteractionFadeBlack = 0x04u;
inline constexpr u8 kActorInteractionMoving = 0x08u;
inline constexpr u16 kGameFlagScriptActive = 0x0100u;
inline constexpr i32 kCoordHalf = 0x8000;
inline constexpr i16 kEntityMax = 30;
inline constexpr u8 kTileRunFlagVertical = 0x80u;
inline constexpr u8 kFacingUp = 1u;
inline constexpr u8 kFacingDown = 5u;

inline constexpr u8 kSoundOpPlaySe = 0xB0u;
inline constexpr u8 kSoundOpPlaySePage1 = 0xB1u;
inline constexpr u8 kSoundOpPlaySePage2 = 0xB2u;
inline constexpr u8 kSoundOpPlaySePage3 = 0xB3u;
inline constexpr u8 kSoundOpPlayBgm = 0xB4u;
inline constexpr u8 kSoundOpFadeOutBgm = 0xB5u;
inline constexpr u8 kSoundOpPlaySeq = 0xB8u;
inline constexpr u8 kSoundOpStopSeq = 0xB9u;
inline constexpr u8 kSoundOpFadeInSeq = 0xBAu;
inline constexpr u8 kSoundOpStartDecrescendo = 0xBBu;
inline constexpr u8 kSoundOpQueueSeVol = 0xBCu;
inline constexpr u8 kSoundOpPlayCue = 0xBDu;
inline constexpr u8 kSoundOpStartBgm = 0xBEu;
inline constexpr i32 kBgmCueLevelDefault = 100;
inline constexpr i32 kBgmCueShapeDefault = 8;

inline constexpr u8 kStageOpSetScriptActive = 0x80u;
inline constexpr u8 kStageOpClearScriptActive = 0x81u;
inline constexpr u8 kStageOpFadeWhite = 0x82u;
inline constexpr u8 kStageOpFadeBlack = 0x83u;
inline constexpr u8 kStageOpSetTargetPos = 0x84u;
inline constexpr u8 kStageOpCameraScroll = 0x85u;
inline constexpr u8 kStageOpSetRecordIndex = 0x86u;
inline constexpr u8 kStageOpTintDark = 0x87u;
inline constexpr u8 kStageOpTintLight = 0x88u;
inline constexpr u8 kStageOpStartXa = 0x89u;
inline constexpr u8 kStageOpSoundStub = 0x8Au;
inline constexpr u8 kStageOpWaitXaIdle = 0x8Bu;
inline constexpr u8 kStageOpSpawnAt = 0x8Cu;

using VoidFn = void (*)();
using I32Fn = void (*)(i32);
using I32PairFn = void (*)(i32, i32);
using I32TripleFn = void (*)(i32, i32, i32);
using I32QuadFn = void (*)(i32, i32, i32, i32);
using HeightSampleFn = i32 (*)(i32, i32);
using ActorFindInRangeFn = i32 (*)(i32, i32, i32);
using ActorBlockedFn = i32 (*)(u8*);
using MoveRouteFn = void (*)(u8*, u8);
using ScriptRequestFn = void (*)(u8);
using ScriptSelectFn = void (*)(i32);
using PtrFn = void (*)(u8*);
using CellSetCodeFn = void (*)(i32, i32, i32);
using SceneSelectFn = i32 (*)(i32);
using RampClearFn = void (*)(i32);
using GetOwnerFn = i32 (*)();
using XaIsIdleFn = i32 (*)();
using XaStreamFn = void (*)(i32, i32);
using AllocFadeFn = u8 (*)(u8*, i32, i32, i32, i32);
using FreeFadeFn = void (*)(u8);
using SelectorPosFn = void (*)(i32*, u8, u8);
using SpawnAtFn = i32 (*)(i32, i32, i32, i32, i32, i32);
using PackAddrFn = u32 (*)(usize);

struct FacingOffset32 {
    i32 x;
    i32 y;
};

struct FacingCellStep {
    i8 x;
    i8 y;
};

template <class T> [[nodiscard]] inline T read_at(const u8* base, usize offset) noexcept {
    T value{};
    std::memcpy(static_cast<void*>(&value), base + offset, sizeof(value));
    return value;
}

template <class T> inline void write_at(u8* base, usize offset, T value) noexcept {
    std::memcpy(base + offset, &value, sizeof(value));
}

[[nodiscard]] inline u8 arg8(const u8* base, u16 cursor, usize delta) noexcept {
    return base[(cursor + delta) & 0xFFFFu];
}

[[nodiscard]] inline u16 arg16(const u8* base, u16 cursor, usize delta) noexcept {
    const u8 hi = arg8(base, cursor, delta);
    const u8 lo = arg8(base, cursor, delta + 1u);
    return static_cast<u16>((static_cast<u16>(hi) << 8) | lo);
}

[[nodiscard]] inline i32 abs_i32(i32 value) noexcept {
    return value < 0 ? static_cast<i32>(-static_cast<u32>(value)) : value;
}

struct SoundOpsContext {
    I32Fn se_play;
    I32TripleFn bgm_play;
    I32TripleFn bgm_fade_out;
    I32TripleFn bgm_start;
    I32QuadFn seq_play;
    I32PairFn seq_stop;
    I32QuadFn seq_fade_in;
    I32QuadFn start_decrescendo;
    I32TripleFn se_queue_volume;
    I32PairFn play_cue_by_distance;
};

inline void run_sound_se_opcode(u8 op, const u8* base, u16& cursor, I32Fn se_play) {
    const i32 page = (op - kSoundOpPlaySe) << 8;
    se_play(arg8(base, cursor, 1u) | page);
    cursor = static_cast<u16>(cursor + 1u);
}

inline void run_sound_bgm_opcode(u8 op, const u8* base, u16& cursor, const SoundOpsContext& ctx) {
    const i32 id = arg8(base, cursor, 1u);
    if (op == kSoundOpPlayBgm) {
        ctx.bgm_play(id, kBgmCueLevelDefault, kBgmCueShapeDefault);
    } else if (op == kSoundOpFadeOutBgm) {
        ctx.bgm_fade_out(id, kBgmCueLevelDefault, kBgmCueShapeDefault);
    } else {
        ctx.bgm_start(id, kBgmCueLevelDefault, kBgmCueShapeDefault);
    }
    cursor = static_cast<u16>(cursor + 1u);
}

inline void run_sound_seq_opcode(u8 op, const u8* base, u16& cursor, const SoundOpsContext& ctx) {
    if (op == kSoundOpPlaySeq) {
        const i32 v = arg8(base, cursor, 3u);
        ctx.seq_play(arg8(base, cursor, 1u), arg8(base, cursor, 2u), v, v);
        cursor = static_cast<u16>(cursor + 3u);
    } else if (op == kSoundOpStopSeq) {
        ctx.seq_stop(arg8(base, cursor, 1u), arg8(base, cursor, 2u));
        cursor = static_cast<u16>(cursor + 2u);
    } else if (op == kSoundOpFadeInSeq) {
        ctx.seq_fade_in(arg8(base, cursor, 1u), arg8(base, cursor, 2u), arg8(base, cursor, 3u), arg8(base, cursor, 4u));
        cursor = static_cast<u16>(cursor + 4u);
    } else if (op == kSoundOpStartDecrescendo) {
        ctx.start_decrescendo(arg8(base, cursor, 1u), arg8(base, cursor, 2u), arg8(base, cursor, 3u),
                              arg8(base, cursor, 4u));
        cursor = static_cast<u16>(cursor + 4u);
    }
}

inline void run_sound_opcode(u8* state, const u8* base, const SoundOpsContext& ctx) {
    u16 cursor = read_at<u16>(state, kScriptCursorOffset);
    const u8 op = base[cursor];
    if (op >= kSoundOpPlaySe && op <= kSoundOpPlaySePage3) {
        run_sound_se_opcode(op, base, cursor, ctx.se_play);
    } else if (op == kSoundOpPlayBgm || op == kSoundOpFadeOutBgm || op == kSoundOpStartBgm) {
        run_sound_bgm_opcode(op, base, cursor, ctx);
    } else if (op >= kSoundOpPlaySeq && op <= kSoundOpStartDecrescendo) {
        run_sound_seq_opcode(op, base, cursor, ctx);
    } else if (op == kSoundOpQueueSeVol) {
        ctx.se_queue_volume(arg16(base, cursor, 1u), arg8(base, cursor, 3u), arg8(base, cursor, 4u));
        cursor = static_cast<u16>(cursor + 4u);
    } else if (op == kSoundOpPlayCue) {
        ctx.play_cue_by_distance(arg16(base, cursor, 1u), arg8(base, cursor, 3u));
        cursor = static_cast<u16>(cursor + 3u);
    }
    write_at<u16>(state, kScriptCursorOffset, cursor);
}

struct StageOpsContext {
    u8* self;
    u8* game;
    u8* game_state;
    const u8* area_load;
    i32* scroll_target_x;
    i32* scroll_target_y;
    i32* camera_height;
    u16* camera_speed;
    i16* camera_height_delta;
    const u8* camera_moving;
    const u8* char_slot;
    const i8* char_indicator_heights;
    SelectorPosFn get_selector_pos;
    HeightSampleFn height_sample;
    I32Fn scroll_advance;
    GetOwnerFn get_owner;
    PackAddrFn pack_addr;
    VoidFn tint_dark;
    VoidFn tint_light;
    XaStreamFn xa_start;
    XaStreamFn xa_noop;
    XaIsIdleFn xa_is_idle;
    SpawnAtFn spawn_at;
};

inline void stage_camera_scroll(u16& cursor, const StageOpsContext& ctx) {
    const i32 leader_x = read_at<i32>(ctx.game, kActorPosXOffset);
    const i32 leader_y = read_at<i32>(ctx.game, kActorPosYOffset);
    if (*ctx.scroll_target_x != leader_x || *ctx.scroll_target_y != leader_y) {
        const u32 span_x = static_cast<u32>(abs_i32(*ctx.scroll_target_x - leader_x)) >> 15;
        const u32 span_y = static_cast<u32>(abs_i32(*ctx.scroll_target_y - leader_y)) >> 15;
        const i32 step = static_cast<i32>(((span_x & 0xFFu) < (span_y & 0xFFu) ? span_y : span_x) & 0xFFu);
        (void)ctx.height_sample(*ctx.scroll_target_x, *ctx.scroll_target_y);
        *ctx.scroll_target_x = leader_x;
        *ctx.scroll_target_y = leader_y;
        const i16 span = static_cast<i16>(ctx.height_sample(leader_x, leader_y));
        *ctx.camera_speed = 0x20u;
        *ctx.camera_height_delta = step != 0 ? static_cast<i16>((span - *ctx.camera_height) / (step * 4)) : i16{0};
        cursor = static_cast<u16>(cursor - 1u);
        return;
    }
    if (*ctx.camera_moving != 0u) {
        cursor = static_cast<u16>(cursor - 1u);
        return;
    }
    ctx.scroll_advance(static_cast<i16>(ctx.height_sample(*ctx.scroll_target_x, *ctx.scroll_target_y)));
}

inline void stage_set_record_index(u8* state, const u8* table, u16& cursor, const StageOpsContext& ctx) {
    const u8 idx = arg8(table, cursor, 1u);
    if (ctx.get_owner() == 1) {
        const auto* list = read_at<const usize*>(ctx.area_load, kAreaLoadActorIndicesOffset);
        write_at<u32>(ctx.game_state, kPartyMemberFieldIndexOffset, ctx.pack_addr(list[idx]));
    } else {
        write_at<u8>(state, kScriptIndexOffset, idx);
    }
    cursor = 0xFFFFu;
}

inline void stage_spawn_at(const u8* table, u16& cursor, const StageOpsContext& ctx) {
    const u8 flag = arg8(table, cursor, 1u);
    const u8 slot = read_at<u8>(ctx.game_state, kPartyMemberCharIdOffset);
    const i32 param = -static_cast<i32>((flag ^ 0x94u) == 0u) & 0x0A;
    const i32 spawned =
        ctx.spawn_at(static_cast<i32>(flag) - 0x90, param, ctx.char_indicator_heights[ctx.char_slot[slot]],
                     read_at<i32>(ctx.self, kActorPosXOffset), read_at<i32>(ctx.self, kActorPosYOffset),
                     read_at<i32>(ctx.self, kActorPosZOffset));
    write_at<u8>(ctx.self, kActorParamOffset, static_cast<u8>(spawned));
    cursor = static_cast<u16>(cursor + 1u);
}

inline void stage_run_simple_op(u8 op, u8* state, u8* game) noexcept {
    if (op == kStageOpSetScriptActive) {
        write_at<u16>(game, kGameFlagsOffset,
                      static_cast<u16>(read_at<u16>(game, kGameFlagsOffset) | kGameFlagScriptActive));
    } else if (op == kStageOpClearScriptActive) {
        write_at<u16>(game, kGameFlagsOffset,
                      static_cast<u16>(read_at<u16>(game, kGameFlagsOffset) & ~kGameFlagScriptActive));
    } else if (op == kStageOpFadeWhite) {
        write_at<u8>(state, kScriptFlagsOffset,
                     static_cast<u8>(read_at<u8>(state, kScriptFlagsOffset) | kActorInteractionFadeWhite));
    } else if (op == kStageOpFadeBlack) {
        write_at<u8>(state, kScriptFlagsOffset,
                     static_cast<u8>(read_at<u8>(state, kScriptFlagsOffset) | kActorInteractionFadeBlack));
    }
}

inline u8 run_stage_opcode(u8* state, const u8* table, u8 value, const StageOpsContext& ctx) {
    u16 cursor = read_at<u16>(state, kScriptCursorOffset);
    const u8 op = table[cursor];
    if (op >= kStageOpSetScriptActive && op <= kStageOpFadeBlack) {
        stage_run_simple_op(op, state, ctx.game);
    } else if (op == kStageOpSetTargetPos) {
        i32 pos[4]{};
        ctx.get_selector_pos(pos, arg8(table, cursor, 1u), arg8(table, cursor, 2u));
        write_at<i32>(ctx.self, kActorPosXOffset, pos[0]);
        write_at<i32>(ctx.self, kActorPosYOffset, pos[1]);
        write_at<i32>(ctx.self, kActorPosZOffset, pos[2]);
        cursor = static_cast<u16>(cursor + 2u);
    } else if (op == kStageOpCameraScroll) {
        stage_camera_scroll(cursor, ctx);
    } else if (op == kStageOpSetRecordIndex) {
        stage_set_record_index(state, table, cursor, ctx);
    } else if (op == kStageOpTintDark) {
        ctx.tint_dark();
    } else if (op == kStageOpTintLight) {
        ctx.tint_light();
    } else if (op == kStageOpStartXa || op == kStageOpSoundStub) {
        (op == kStageOpStartXa ? ctx.xa_start : ctx.xa_noop)(arg16(table, cursor, 1u), 1);
        cursor = static_cast<u16>(cursor + 2u);
    } else if (op == kStageOpWaitXaIdle) {
        if ((ctx.xa_is_idle() & 0xFF) == 0) {
            cursor = static_cast<u16>(cursor - 1u);
        }
    } else if (op == kStageOpSpawnAt) {
        stage_spawn_at(table, cursor, ctx);
    }
    write_at<u16>(state, kScriptCursorOffset, cursor);
    return value;
}

[[nodiscard]] inline i32 is_ahead_occupied(const u8* self, const u8* record, const FacingOffset32* facing_offsets,
                                           ActorFindInRangeFn find_actor, ActorFindInRangeFn find_party) {
    const u8 route = static_cast<u8>(read_at<u8>(record, kActorDirectionOffset) & 0x07u);
    const i32 x = read_at<i32>(record, kActorPosXOffset) + facing_offsets[route].x;
    const i32 y = read_at<i32>(record, kActorPosYOffset) + facing_offsets[route].y;
    const i32 scene_flag = read_at<u8>(self, kActorVoiceFlagsRawOffset);
    if (find_actor(x, y, scene_flag) == -1) {
        return find_party(x, y, scene_flag) != -1 ? 1 : 0;
    }
    return 1;
}

inline void run_actor_turn(u8* self, u8* entity, ActorBlockedFn is_ahead_blocked, MoveRouteFn move_route) {
    if ((read_at<u8>(self, kActorOptionFlagsOffset) & kActorOptRouteLocked) != 0u) {
        write_at<u8>(self, kActorDirectionOffset, read_at<u8>(entity, kActorTargetDirOffset));
    }
    const u8 counter = read_at<u8>(self, kActorCounterOffset);
    if (counter != 0u) {
        write_at<u8>(self, kActorCounterOffset, static_cast<u8>(counter - 1u));
        return;
    }
    const u8 target = read_at<u8>(entity, kActorTargetDirOffset);
    const u8 current = read_at<u8>(self, kActorDirectionOffset);
    if (target == current) {
        write_at<u8>(self, kActorModeOffset, read_at<u8>(self, kActorVarsOffset));
        if ((read_at<u8>(self, kActorOptionFlagsOffset) & kActorOptNoTarget) == 0u &&
            (is_ahead_blocked(entity) & 0xFF) != 0) {
            write_at<u8>(self, kActorDirectionOffset, static_cast<u8>(current & 0x07u));
            write_at<u8>(self, kActorCounterOffset, 0u);
            return;
        }
        move_route(entity + kActorInteractionFlagsOffset, current);
        write_at<u8>(self, kActorDirectionOffset, static_cast<u8>(current | 0x08u));
        write_at<u8>(entity, kActorInteractionFlagsOffset,
                     static_cast<u8>(read_at<u8>(entity, kActorInteractionFlagsOffset) | kActorInteractionMoving));
        write_at<u8>(self, kActorCounterOffset, static_cast<u8>(read_at<u8>(self, kActorTimerOffset) >> 1));
        return;
    }
    const i32 delta = ((static_cast<i32>(target) - static_cast<i32>(current)) & 0x07) < 4 ? 1 : -1;
    write_at<u8>(self, kActorCounterOffset, 3u);
    write_at<i32>(self, kActorVelYOffset, 0);
    write_at<i32>(self, kActorVelXOffset, 0);
    write_at<u8>(self, kActorDirectionOffset, static_cast<u8>((current + delta) & 0x07));
    write_at<u8>(entity, kActorInteractionFlagsOffset,
                 static_cast<u8>(read_at<u8>(entity, kActorInteractionFlagsOffset) | kActorInteractionMoving));
}

inline void request_actor_route(u8* self, u8 route_index, u16 area_request_flags, const u8* route_scratch,
                                ScriptRequestFn script_request) {
    if ((area_request_flags & 0x01u) == 0u) {
        script_request(route_index);
        return;
    }
    const usize idx = static_cast<usize>(route_index) * 2u;
    script_request(route_scratch[idx]);
    write_at<u8>(self, kActorMirrorOffset, route_scratch[idx + 1u]);
}

struct ExamineProbe {
    i32 x;
    i32 y;
    i32 limit;
};

[[nodiscard]] inline ExamineProbe compute_examine_probe(const u8* work, const FacingCellStep* steps) noexcept {
    const u8 dir = read_at<u8>(work, kActorDirectionOffset);
    const i32 ox = static_cast<u16>(read_at<i16>(work, kActorPosXOffset + 2u));
    const i32 oy = static_cast<u16>(read_at<i16>(work, kActorPosYOffset + 2u));
    const u16 fx = read_at<u16>(work, kActorPosXOffset);
    const u16 fy = read_at<u16>(work, kActorPosYOffset);
    if (read_at<u8>(work, kActorVoiceFlagsRawOffset) == 0u) {
        return ExamineProbe{
            .x = ox + steps[dir].x,
            .y = oy + steps[dir].y,
            .limit = (fx == 0u && fy == 0u) ? 0 : 1,
        };
    }
    const i32 dx = steps[dir].x == 1 ? 2 : steps[dir].x;
    const i32 dy = steps[dir].y == 1 ? 2 : steps[dir].y;
    const bool horiz = dir == kFacingUp || dir == kFacingDown;
    return ExamineProbe{
        .x = ox + dx,
        .y = oy + dy,
        .limit = (horiz ? fx : fy) != 0u ? 1 : 0,
    };
}

[[nodiscard]] inline void* find_examine_record(const u8* work, const u8* area_load,
                                               const FacingCellStep* steps) noexcept {
    auto* runs = read_at<u8*>(area_load, kAreaLoadTileRunsOffset);
    if (runs == nullptr) {
        return nullptr;
    }
    const auto raw_last = read_at<u8>(area_load, kAreaLoadLastRunOffset);
    const i32 last = (raw_last >= 0x80u) ? (static_cast<i32>(raw_last) - 256) : static_cast<i32>(raw_last);
    if (last < 0) {
        return nullptr;
    }
    const u8 dir = read_at<u8>(work, kActorDirectionOffset);
    const bool step_x = dir == kFacingUp || dir == kFacingDown;
    for (i32 index = last; index >= 0; --index) {
        u8* run = runs + static_cast<usize>(index) * kTileRunStride;
        const i32 length = read_at<u8>(run, kTileRunLengthOffset);
        const u8 rx = read_at<u8>(run, kTileRunXOffset);
        const u8 ry = read_at<u8>(run, kTileRunYOffset);
        const bool vertical = (read_at<u8>(run, kTileRunFlagsOffset) & kTileRunFlagVertical) != 0u;
        for (i32 sub = length - 1; sub >= 0; --sub) {
            ExamineProbe probe = compute_examine_probe(work, steps);
            for (i32 i = 0; i <= probe.limit; ++i) {
                const bool hit = vertical ? ((probe.x & 0xFF) == rx && (probe.y & 0xFF) == ry + sub)
                                          : ((probe.x & 0xFF) == rx + sub && (probe.y & 0xFF) == ry);
                if (hit) {
                    return run;
                }
                if (step_x) {
                    ++probe.x;
                } else {
                    ++probe.y;
                }
            }
        }
    }
    return nullptr;
}

inline void tint_lighten_start(u8* self, u8* current_actor, AllocFadeFn alloc_fade) {
    write_at<u8>(current_actor, kActorFadeSlotOffset, alloc_fade(self, 0, 0, 0, 1));
    write_at<u8>(self, kActorFlagsOffset,
                 static_cast<u8>(read_at<u8>(self, kActorFlagsOffset) | kActorFlagSemiTransparent));
    write_at<i8>(self, kActorTintROffset, -0x40);
    write_at<i8>(self, kActorTintGOffset, -0x40);
    write_at<i8>(self, kActorTintBOffset, -0x40);
    write_at<u8>(self, kActorTintFlagsOffset, 1u);
    write_at<u16>(current_actor, kActorScriptCursorOffset,
                  static_cast<u16>(read_at<u16>(current_actor, kActorScriptCursorOffset) - 1u));
    write_at<u8>(self, kActorVarsOffset + 1u, 1u);
}

inline void tint_lighten_step(u8* self, u8* current_actor, FreeFadeFn free_fade) {
    for (usize offset : {kActorTintROffset, kActorTintGOffset, kActorTintBOffset}) {
        const i8 val = read_at<i8>(self, offset);
        if (val != -0x80) {
            write_at<i8>(self, offset, static_cast<i8>(val - 4));
        }
    }
    if ((read_at<u32>(self, kActorTintRawOffset) & ~0xFFu) == 0x80808000u) {
        free_fade(read_at<u8>(current_actor, kActorFadeSlotOffset));
        write_at<u8>(self, kActorFlagsOffset, static_cast<u8>(read_at<u8>(self, kActorFlagsOffset) | kActorFlagHidden));
        write_at<u8>(self, kActorVarsOffset + 1u, 0u);
        return;
    }
    write_at<u16>(current_actor, kActorScriptCursorOffset,
                  static_cast<u16>(read_at<u16>(current_actor, kActorScriptCursorOffset) - 1u));
}

inline void tint_darken_start(u8* self, u8* current_actor, AllocFadeFn alloc_fade) {
    write_at<u8>(current_actor, kActorFadeSlotOffset, alloc_fade(self, 0, 0, 0, 1));
    u8 flags = read_at<u8>(self, kActorFlagsOffset);
    flags = static_cast<u8>((flags | kActorFlagSemiTransparent) & ~kActorFlagHidden);
    write_at<u8>(self, kActorFlagsOffset, flags);
    write_at<u8>(self, kActorTintFlagsOffset, 1u);
    write_at<i8>(self, kActorTintROffset, -0x80);
    write_at<i8>(self, kActorTintGOffset, -0x80);
    write_at<i8>(self, kActorTintBOffset, -0x80);
    write_at<u8>(self, kActorVarsOffset + 1u, 1u);
    write_at<u16>(current_actor, kActorScriptCursorOffset,
                  static_cast<u16>(read_at<u16>(current_actor, kActorScriptCursorOffset) - 1u));
}

inline void tint_darken_step(u8* self, u8* current_actor, FreeFadeFn free_fade) {
    for (usize offset : {kActorTintROffset, kActorTintGOffset, kActorTintBOffset}) {
        const i8 val = read_at<i8>(self, offset);
        if (val < -0x40) {
            write_at<i8>(self, offset, static_cast<i8>(val + 4));
        }
    }
    if ((read_at<u32>(self, kActorTintRawOffset) & ~0xFFu) == 0xC0C0C000u) {
        free_fade(read_at<u8>(current_actor, kActorFadeSlotOffset));
        write_at<u8>(self, kActorFlagsOffset,
                     static_cast<u8>(read_at<u8>(self, kActorFlagsOffset) & ~kActorFlagSemiTransparent));
        write_at<u8>(self, kActorTintFlagsOffset, 0u);
        write_at<i8>(self, kActorTintROffset, 0);
        write_at<i8>(self, kActorTintGOffset, 0);
        write_at<i8>(self, kActorTintBOffset, 0);
        write_at<u8>(self, kActorVarsOffset + 1u, 0u);
        return;
    }
    write_at<u16>(current_actor, kActorScriptCursorOffset,
                  static_cast<u16>(read_at<u16>(current_actor, kActorScriptCursorOffset) - 1u));
}

[[nodiscard]] inline i8 actor_step_scroll(u8* self, const u8* entry, i16 vz_delta, u8 flags, i32 party_z_int,
                                          i32 scroll_target_x, i32 scroll_target_y, const u8* route_speed_scale,
                                          HeightSampleFn height_sample, I32Fn scroll_advance) {
    const i32 vel_z = read_at<i32>(self, kActorVelZOffset);
    write_at<i16>(self, kActorPosZIntOffset, static_cast<i16>(read_at<i16>(self, kActorPosZIntOffset) + (vel_z >> 8)));
    write_at<i32>(self, kActorVelZOffset, vel_z + vz_delta);
    scroll_advance(party_z_int);
    const u8 counter = static_cast<u8>(read_at<u8>(self, kActorCounterOffset) - 1u);
    write_at<u8>(self, kActorCounterOffset, counter);
    const i16 limit = static_cast<i16>(height_sample(scroll_target_x, scroll_target_y));
    if (read_at<i32>(self, kActorVelZOffset) < 0 && limit > read_at<i16>(self, kActorPosZIntOffset)) {
        write_at<u16>(self, kActorPosZIntOffset, static_cast<u16>(limit));
        scroll_advance(limit);
        if ((flags & 0x02u) != 0u) {
            write_at<u8>(self, kActorVarsOffset + 1u, 0u);
        }
    }
    if (counter == 0u) {
        const u8 param = read_at<u8>(self, kActorParamOffset);
        if (param != 0u) {
            write_at<u8>(self, kActorCounterOffset, static_cast<u8>(0x10 / route_speed_scale[entry[4]]));
            write_at<u8>(self, kActorParamOffset, static_cast<u8>(param - 1u));
            return 1;
        }
        if (limit >= read_at<i16>(self, kActorPosZIntOffset)) {
            write_at<i32>(self, kActorPosXOffset, scroll_target_x);
            write_at<i16>(self, kActorPosZIntOffset, limit);
            write_at<i32>(self, kActorPosYOffset, scroll_target_y);
            scroll_advance(limit);
            write_at<u8>(self, kActorVarsOffset + 1u, 0u);
            return 0;
        }
        write_at<u8>(self, kActorCounterOffset, 1u);
    }
    return 1;
}

[[nodiscard]] inline i8 actor_rise_to_ground(u8* self, i16 vz_delta, HeightSampleFn height_sample) {
    const i32 vel_z = read_at<i32>(self, kActorVelZOffset);
    write_at<i16>(self, kActorPosZIntOffset, static_cast<i16>(read_at<i16>(self, kActorPosZIntOffset) + (vel_z >> 8)));
    write_at<i32>(self, kActorVelZOffset, vel_z + vz_delta);
    const i16 distance =
        static_cast<i16>(height_sample(read_at<i32>(self, kActorPosXOffset), read_at<i32>(self, kActorPosYOffset)));
    if (read_at<i16>(self, kActorPosZIntOffset) < distance) {
        write_at<u16>(self, kActorPosZIntOffset, static_cast<u16>(distance));
        write_at<u8>(self, kActorVarsOffset + 1u, 0u);
        return 0;
    }
    return 1;
}

inline void mark_footprint_cells(const u8* self, CellSetCodeFn set_cell) {
    const i16 ix = read_at<i16>(self, kActorPosXOffset + 2u);
    const i16 iy = read_at<i16>(self, kActorPosYOffset + 2u);
    const bool fx = read_at<u16>(self, kActorPosXOffset) != 0u;
    const bool fy = read_at<u16>(self, kActorPosYOffset) != 0u;
    set_cell(ix, iy, 0x10);
    if (fx) {
        set_cell(static_cast<i16>(static_cast<u16>(ix) + 1u), iy, 0x10);
    }
    if (fy) {
        set_cell(ix, static_cast<i16>(static_cast<u16>(iy) + 1u), 0x10);
    }
    if (fx && fy) {
        set_cell(static_cast<i16>(static_cast<u16>(ix) + 1u), static_cast<i16>(static_cast<u16>(iy) + 1u), 0x10);
    }
}

struct SpawnContext {
    u8* scratchpad;
    u8* actors;
    u8* party_actors;
    u8** current_actor;
    const u8* area_load;
    const u8* search_spot_flags;
    PtrFn set_self;
    VoidFn reset_motion;
    PtrFn init_scratchpad;
    RampClearFn ramp_clear;
    HeightSampleFn height_sample;
    PtrFn set_option_flags;
    CellSetCodeFn set_cell_code;
    SceneSelectFn scene_select;
    ScriptSelectFn script_select;
    VoidFn start_facing_script;
};

[[nodiscard]] inline i32 fixed_from_bytes(u8 half_flag, u8 tile) noexcept {
    i32 val = static_cast<i32>(static_cast<u32>(tile) << 16);
    if (half_flag != 0u) {
        val |= kCoordHalf;
    }
    return val;
}

inline void reset_spawn_tint_dark(u8* actor) noexcept {
    write_at<i8>(actor, kActorTintROffset, -0x80);
    write_at<i8>(actor, kActorTintGOffset, -0x80);
    write_at<i8>(actor, kActorTintBOffset, -0x80);
    write_at<u8>(actor, kActorTintFlagsOffset, 2u);
}

inline void spawn_from_def_row(u8* script, const SpawnContext& ctx) {
    const i16 slot = read_at<i16>(ctx.scratchpad, kScratchHalf0Offset);
    if (slot >= kEntityMax) {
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
    const i32 x = fixed_from_bytes(script[1], script[2]);
    const i32 y = fixed_from_bytes(script[3], script[4]);
    write_at<i32>(actor, kActorPosXOffset, x);
    write_at<i32>(actor, kActorPosYOffset, y);
    write_at<i16>(actor, kActorPosZIntOffset, static_cast<i16>(ctx.height_sample(x, y)));
    write_at<u8>(actor, kActorModeOffset, script[5]);
    write_at<u8>(actor, kActorStepOffset, script[7]);
    write_at<u8>(actor, kActorVarsOffset + 3u, static_cast<u8>(script[0] >> 4));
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
    write_at<u16>(actor, kActorMessageIdOffset,
                  static_cast<u16>(script[0x0Du] | (static_cast<u16>(script[0x0Cu]) << 8)));
    write_at<u8>(actor, kActorActionIndexOffset, 0x7Fu);
    ctx.set_option_flags(script + 8);
    reset_spawn_tint_dark(actor);
    if (script[6] == 0u) {
        mark_footprint_cells(actor, ctx.set_cell_code);
    }
    write_at<i16>(ctx.scratchpad, kScratchHalf0Offset, static_cast<i16>(slot + 1));
}

inline void spawn_search_spot(const u8* data, const SpawnContext& ctx) {
    const i16 slot = read_at<i16>(ctx.scratchpad, kScratchHalf0Offset);
    if (slot >= kEntityMax) {
        return;
    }
    u8* actor = ctx.actors + static_cast<usize>(slot) * kActorStride;
    ctx.set_self(actor);
    *ctx.current_actor = actor;
    const u16 scene_id = static_cast<u16>((static_cast<u16>(data[1]) << 8) | data[2]);
    write_at<u16>(ctx.scratchpad, kScratchRayYOffset, scene_id);
    ctx.reset_motion();
    (void)ctx.scene_select(scene_id);
    write_at<u8>(actor, kActorFlagsOffset, kActorFlagInUse);
    const i32 x = fixed_from_bytes(data[4], data[5]);
    const i32 y = fixed_from_bytes(data[6], data[7]);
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
    write_at<u8>(actor, kActorActionIndexOffset, 0x7Fu);
    ctx.set_option_flags(const_cast<u8*>(data + 0x0Bu));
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
    write_at<u32>(actor, kActorArgs0Offset, static_cast<u32>((static_cast<u16>(data[9]) << 8) | data[0x0Au]));
    write_at<u8>(actor, kActorVarsOffset + 2u, data[8]);
    write_at<u8>(actor, kActorParamOffset, data[0x0Cu]);
    const u8 mirror = static_cast<u8>((read_at<u8>(actor, kActorOptionFlagsOffset) >> 2) & 0x01u);
    write_at<u8>(actor, kActorMirrorOffset, mirror);
    const u8 flag_idx = data[8];
    if (((ctx.search_spot_flags[flag_idx >> 3] >> (flag_idx & 0x07u)) & 0x01u) != 0u) {
        if ((data[0x0Cu] & 0x01u) != 0u) {
            write_at<u8>(actor, kActorFlagsOffset, 0u);
            return;
        }
        if (read_at<u16>(actor, kActorPosXOffset) == 0u && read_at<u16>(actor, kActorPosYOffset) == 0u) {
            ctx.set_cell_code(read_at<i16>(actor, kActorPosXOffset + 2u), read_at<i16>(actor, kActorPosYOffset + 2u),
                              0x10);
        }
        ctx.script_select(1);
    } else {
        ctx.script_select(0);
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
    const i32 x = fixed_from_bytes(script[1], script[2]);
    const i32 y = fixed_from_bytes(script[3], script[4]);
    write_at<i32>(actor, kActorPosXOffset, x);
    write_at<i32>(actor, kActorPosYOffset, y);
    write_at<i16>(actor, kActorPosZIntOffset, static_cast<i16>(ctx.height_sample(x, y)));
    write_at<u8>(actor, kActorModeOffset, script[5]);
    write_at<u8>(actor, kActorStepOffset, script[7]);
    write_at<u8>(actor, kActorVarsOffset + 3u, static_cast<u8>((script[0] >> 4) - 1));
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
    write_at<u16>(actor, kActorMessageIdOffset,
                  static_cast<u16>(script[0x0Du] | (static_cast<u16>(script[0x0Cu]) << 8)));
    write_at<u8>(actor, kActorActionIndexOffset, 0x7Fu);
    ctx.set_option_flags(script + 8);
    reset_spawn_tint_dark(actor);
}

inline void spawn_attached_fixed_flags(u8* script, const SpawnContext& ctx) {
    const i16 slot = read_at<i16>(ctx.scratchpad, kScratchHalf0Offset);
    if (slot >= kEntityMax) {
        return;
    }
    u8* actor = ctx.actors + static_cast<usize>(slot) * kActorStride;
    ctx.set_self(actor);
    *ctx.current_actor = actor;
    const u16 scene_id = static_cast<u16>((static_cast<u16>(script[1]) << 8) | script[2]);
    write_at<u16>(ctx.scratchpad, kScratchRayYOffset, scene_id);
    ctx.reset_motion();
    (void)ctx.scene_select(scene_id);
    write_at<u8>(actor, kActorFlagsOffset, kActorFlagInUse);
    const i32 x = fixed_from_bytes(script[5], script[6]);
    const i32 y = fixed_from_bytes(script[7], script[8]);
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
    write_at<u16>(actor, kActorMessageIdOffset,
                  static_cast<u16>(script[0x0Eu] | (static_cast<u16>(script[0x0Du]) << 8)));
    write_at<u8>(actor, kActorScriptIndexOffset, script[0x0Fu]);
    write_at<u8>(actor, kActorMoveModeOffset, script[0x0Au]);
    write_at<u8>(actor, kActorActionIndexOffset, 0x7Fu);
    ctx.set_option_flags(script + 0x0Cu);
    write_at<u8>(actor, kActorTintROffset, 0u);
    write_at<u8>(actor, kActorTintGOffset, 0u);
    write_at<u8>(actor, kActorTintBOffset, 0u);
    write_at<u8>(actor, kActorTintFlagsOffset, 2u);
    ctx.start_facing_script();
    write_at<i16>(ctx.scratchpad, kScratchHalf0Offset, static_cast<i16>(slot + 1));
}

} // namespace bof3::actor_script_ops
