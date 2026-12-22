#pragma once

#include <bof3/domain/actor/actor_layout.hpp>

#include <array>

namespace bof3::domain::actor {

using GetOwnerFn = i32 (*)();
using XAIsIdleFn = i32 (*)();
using XAStreamFn = void (*)(i32, i32);
using SelectorPosFn = void (*)(i32*, u8, u8);
using SpawnAtFn = i32 (*)(i32, i32, i32, i32, i32, i32);
using PackAddrFn = u32 (*)(usize);

inline constexpr u8 kStageOpSetScriptActive = 0x80u;
inline constexpr u8 kStageOpClearScriptActive = 0x81u;
inline constexpr u8 kStageOpFadeWhite = 0x82u;
inline constexpr u8 kStageOpFadeBlack = 0x83u;
inline constexpr u8 kStageOpSetTargetPos = 0x84u;
inline constexpr u8 kStageOpCameraScroll = 0x85u;
inline constexpr u8 kStageOpSetRecordIndex = 0x86u;
inline constexpr u8 kStageOpTintDark = 0x87u;
inline constexpr u8 kStageOpTintLight = 0x88u;
inline constexpr u8 kStageOpStartXA = 0x89u;
inline constexpr u8 kStageOpSoundStub = 0x8Au;
inline constexpr u8 kStageOpWaitXAIdle = 0x8Bu;
inline constexpr u8 kStageOpSpawnAt = 0x8Cu;

struct StageOpsContext {
    u8* self = nullptr;
    u8* game = nullptr;
    u8* game_state = nullptr;
    const u8* area_load = nullptr;
    i32* scroll_target_x = nullptr;
    i32* scroll_target_y = nullptr;
    i32* camera_height = nullptr;
    u16* camera_speed = nullptr;
    i16* camera_height_delta = nullptr;
    const u8* camera_moving = nullptr;
    const u8* char_slot = nullptr;
    const i8* char_indicator_heights = nullptr;
    SelectorPosFn get_selector_pos = nullptr;
    HeightSampleFn height_sample = nullptr;
    I32Fn scroll_advance = nullptr;
    GetOwnerFn get_owner = nullptr;
    PackAddrFn pack_addr = nullptr;
    VoidFn tint_dark = nullptr;
    VoidFn tint_light = nullptr;
    XAStreamFn xa_start = nullptr;
    XAStreamFn xa_noop = nullptr;
    XAIsIdleFn xa_is_idle = nullptr;
    SpawnAtFn spawn_at = nullptr;
};

inline void scroll_stage_camera(u16& cursor, const StageOpsContext& ctx) {
    const auto leader_x = read_at<i32>(ctx.game, kActorPosXOffset);
    const auto leader_y = read_at<i32>(ctx.game, kActorPosYOffset);
    if (*ctx.scroll_target_x != leader_x || *ctx.scroll_target_y != leader_y) {
        const u32 span_x = static_cast<u32>(abs_i32(*ctx.scroll_target_x - leader_x)) >> 15;
        const u32 span_y = static_cast<u32>(abs_i32(*ctx.scroll_target_y - leader_y)) >> 15;
        const auto step = static_cast<i32>(((span_x & 0xFFu) < (span_y & 0xFFu) ? span_y : span_x) & 0xFFu);
        (void)ctx.height_sample(*ctx.scroll_target_x, *ctx.scroll_target_y);
        *ctx.scroll_target_x = leader_x;
        *ctx.scroll_target_y = leader_y;
        const auto span = static_cast<i16>(ctx.height_sample(leader_x, leader_y));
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

inline void set_stage_record_index(u8* state, const u8* table, u16& cursor, const StageOpsContext& ctx) {
    const u8 idx = read_arg8(table, cursor, 1u);
    if (ctx.get_owner() == static_cast<i32>(ActorOwner::PartyMember)) {
        const auto* list = read_at<const usize*>(ctx.area_load, kAreaLoadActorIndicesOffset);
        write_at<u32>(ctx.game_state, kPartyMemberFieldIndexOffset, ctx.pack_addr(list[idx]));
    } else {
        write_at<u8>(state, kScriptIndexOffset, idx);
    }
    cursor = 0xFFFFu;
}

inline void spawn_stage_actor_at(const u8* table, u16& cursor, const StageOpsContext& ctx) {
    const u8 flag = read_arg8(table, cursor, 1u);
    const auto slot = read_at<u8>(ctx.game_state, kPartyMemberCharIdOffset);
    const i32 param = -static_cast<i32>((flag ^ 0x94u) == 0u) & 0x0A;
    const i32 spawned =
        ctx.spawn_at(static_cast<i32>(flag) - 0x90, param, ctx.char_indicator_heights[ctx.char_slot[slot]],
                     read_at<i32>(ctx.self, kActorPosXOffset), read_at<i32>(ctx.self, kActorPosYOffset),
                     read_at<i32>(ctx.self, kActorPosZOffset));
    write_at<u8>(ctx.self, kActorParamOffset, static_cast<u8>(spawned));
    cursor = static_cast<u16>(cursor + 1u);
}

inline void run_simple_stage_op(u8 op, u8* state, u8* game) noexcept {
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

inline void dispatch_stage_media_op(u8 op, u8* state, const u8* table, u16& cursor, const StageOpsContext& ctx) {
    if (op == kStageOpSetRecordIndex) {
        set_stage_record_index(state, table, cursor, ctx);
    } else if (op == kStageOpTintDark) {
        ctx.tint_dark();
    } else if (op == kStageOpTintLight) {
        ctx.tint_light();
    } else if (op == kStageOpStartXA || op == kStageOpSoundStub) {
        (op == kStageOpStartXA ? ctx.xa_start : ctx.xa_noop)(read_arg16(table, cursor, 1u), 1);
        cursor = static_cast<u16>(cursor + 2u);
    } else if (op == kStageOpWaitXAIdle) {
        if ((ctx.xa_is_idle() & 0xFF) == 0) {
            cursor = static_cast<u16>(cursor - 1u);
        }
    } else if (op == kStageOpSpawnAt) {
        spawn_stage_actor_at(table, cursor, ctx);
    }
}

inline u8 run_stage_opcode(u8* state, const u8* table, u8 value, const StageOpsContext& ctx) {
    u16 cursor = read_at<u16>(state, kScriptCursorOffset);
    const u8 op = table[cursor];
    if (op >= kStageOpSetScriptActive && op <= kStageOpFadeBlack) {
        run_simple_stage_op(op, state, ctx.game);
    } else if (op == kStageOpSetTargetPos) {
        std::array<i32, 4u> pos{};
        ctx.get_selector_pos(pos.data(), read_arg8(table, cursor, 1u), read_arg8(table, cursor, 2u));
        write_at<i32>(ctx.self, kActorPosXOffset, pos[0]);
        write_at<i32>(ctx.self, kActorPosYOffset, pos[1]);
        write_at<i32>(ctx.self, kActorPosZOffset, pos[2]);
        cursor = static_cast<u16>(cursor + 2u);
    } else if (op == kStageOpCameraScroll) {
        scroll_stage_camera(cursor, ctx);
    } else {
        dispatch_stage_media_op(op, state, table, cursor, ctx);
    }
    write_at<u16>(state, kScriptCursorOffset, cursor);
    return value;
}

} // namespace bof3::domain::actor
