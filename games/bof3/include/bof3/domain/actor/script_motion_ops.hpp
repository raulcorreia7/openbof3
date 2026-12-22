#pragma once

#include <bof3/domain/actor/actor_layout.hpp>

namespace bof3::domain::actor {

inline constexpr u8 kMotionOpClearScriptActive = 0xF0u;
inline constexpr u8 kMotionOpSetScriptActive = 0xF1u;
inline constexpr u8 kMotionOpMove = 0xF2u;
inline constexpr u8 kMotionOpMoveZScroll = 0xF3u;
inline constexpr u8 kMotionOpSetTargetZ = 0xF4u;
inline constexpr u8 kMotionOpClearCursorMoving = 0xF5u;
inline constexpr u8 kMotionOpSetScenarioStep = 0xF6u;
inline constexpr u8 kMotionOpWalkTo = 0xF7u;
inline constexpr u8 kMotionOpSetActorMode = 0xF8u;
inline constexpr u8 kMotionOpStepWalk = 0xF9u;
inline constexpr u8 kMotionOpMoveSetZ = 0xFAu;
inline constexpr u8 kMotionOpSetCellPalette = 0xFBu;
inline constexpr u8 kMotionOpClearCellPalette = 0xFCu;
inline constexpr u8 kMotionOpAnimWait = 0xFDu;
inline constexpr u8 kMotionOpSyncStateSE = 0xFEu;
inline constexpr u8 kMotionOpHold = 0xFFu;

struct MotionOpsContext {
    u8* self = nullptr;
    u8* scratchpad = nullptr;
    u8* scroll_actor = nullptr;
    u8* game_request = nullptr;
    u8* scenario_step = nullptr;
    i16* cam_speed = nullptr;
    i16* cam_height_delta = nullptr;
    i32 owner = 0;
    VoidFn clear_script_active = nullptr;
    VoidFn set_script_active = nullptr;
    void (*move_route)(u8* state, u8 dir) = nullptr;
    void (*set_facing_offset_x)(u8 dir) = nullptr;
    i32 (*step_walk)(u8 a, u8 b) = nullptr;
    i32 (*anim_step_once)() = nullptr;
    u16 (*read_state)() = nullptr;
    I32Fn play_se = nullptr;
    void (*walk_to)(i32 x, i32 y, u8 spd, u8* state) = nullptr;
    void (*set_actor_mode)(u8* state, u8 a, u8 b, u8 c, u8 d) = nullptr;
    u8 (*set_cell_palette)(i32 x, i32 y) = nullptr;
    u8 (*clear_cell_palette)(i32 x, i32 y) = nullptr;
    void (*set_game_counter)(u16 value) = nullptr;
};

inline void run_motion_z_scroll_op(const MotionOpsContext& ctx, u8* st, const u8* cmd) {
    u8* const self = ctx.self;
    const auto target_z = static_cast<i16>(read_be16(cmd, 3u));
    const auto cur_z = read_at<i16>(self, kActorPosZIntOffset);
    if (ctx.owner != static_cast<i32>(ActorOwner::Scroll)) {
        const i32 den = static_cast<i32>(self[kActorTimerOffset]) * st[kScriptStepsOffset];
        write_at<i32>(self, kActorVelZOffset, den != 0 ? (target_z - cur_z) / den : 0);
        st[kScriptFlagsOffset] = static_cast<u8>(st[kScriptFlagsOffset] | kActorInteractionCursorMoving);
        return;
    }
    write_at<i16>(ctx.scratchpad, 0u, cur_z);
    write_at<i16>(ctx.scratchpad, 2u, target_z);
    const i32 cam_spd = *ctx.cam_speed;
    const i32 step = cam_spd != 0 ? (0x80 / cam_spd) * ctx.scroll_actor[kScrollActorScriptStepsOffset] : 0;
    write_at<i32>(ctx.scroll_actor, kActorVelZOffset, step != 0 ? ((target_z - cur_z) << 16) / step : 0);
    st[kScriptFlagsOffset] = static_cast<u8>(st[kScriptFlagsOffset] | kActorInteractionScriptRunning);
}

inline u8 run_motion_move_op(const MotionOpsContext& ctx, u8* st, const u8* cmd, u8 op, u8 value) {
    u8* const self = ctx.self;
    const auto cur = read_at<u16>(st, kScriptCursorOffset);
    if (op == kMotionOpSetTargetZ) {
        st[kScriptFlagsOffset] = static_cast<u8>(st[kScriptFlagsOffset] | kActorInteractionCursorMoving);
        self[kActorTimerOffset] = (cmd[3] == 0u) ? 1u : cmd[3];
        const auto target_z = static_cast<i16>(read_be16(cmd, 1u));
        const i32 den = self[kActorTimerOffset];
        write_at<i32>(self, kActorVelZOffset, (target_z - read_at<i16>(self, kActorPosZIntOffset)) / den);
        write_at<i32>(self, kActorVelXOffset, 0);
        write_at<i32>(self, kActorVelYOffset, 0);
        write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(cur + 3u));
        return value;
    }
    value = cmd[1];
    st[kScriptStepsOffset] = cmd[2];
    if (cmd[2] != 0u) {
        if (ctx.owner != static_cast<i32>(ActorOwner::Scroll)) {
            ctx.move_route(st, value);
        } else {
            ctx.set_facing_offset_x(value);
        }
    }
    if (op == kMotionOpMoveZScroll && cmd[2] != 0u) {
        run_motion_z_scroll_op(ctx, st, cmd);
    } else if (op == kMotionOpMoveSetZ) {
        if (cmd[2] != 0u) {
            if (ctx.owner != static_cast<i32>(ActorOwner::Scroll)) {
                st[kScriptFlagsOffset] = static_cast<u8>(st[kScriptFlagsOffset] | kActorInteractionCursorMoving);
            } else {
                *ctx.cam_height_delta = 0;
                st[kScriptFlagsOffset] = static_cast<u8>(st[kScriptFlagsOffset] | kActorInteractionScriptRunning);
            }
        }
        write_at<i32>(self, kActorVelZOffset, 0);
        write_at<u16>(self, kActorPosZIntOffset, read_be16(cmd, 3u));
    }
    write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(cur + ((op == kMotionOpMove) ? 2u : 4u)));
    return value;
}

inline u8 run_motion_misc_op(const MotionOpsContext& ctx, u8* st, const u8* cmd, u8 op, u8 value) {
    u8* const self = ctx.self;
    const auto cur = read_at<u16>(st, kScriptCursorOffset);
    if (op == kMotionOpStepWalk) {
        if (static_cast<i8>(ctx.step_walk(cmd[1], cmd[2])) != 0) {
            write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(cur - 1u));
            return kGameNone;
        }
        write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(cur + 2u));
        return static_cast<u8>(self[kActorDirectionOffset] & 7u);
    }
    if (op == kMotionOpSetCellPalette || op == kMotionOpClearCellPalette) {
        const i32 px = read_at<i16>(self, kActorPosXOffset + 2u);
        const i32 py = read_at<i16>(self, kActorPosYOffset + 2u);
        const u8 hit = (op == kMotionOpSetCellPalette) ? ctx.set_cell_palette(px, py) : ctx.clear_cell_palette(px, py);
        if (hit != 0u) {
            ctx.play_se(0x103);
        }
    } else if (op == kMotionOpAnimWait) {
        if (ctx.anim_step_once() == 0) {
            self[kActorOptionFlagsOffset] = static_cast<u8>(self[kActorOptionFlagsOffset] | kActorOptWaitStream);
            write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(cur - 1u));
        }
    } else if (op == kMotionOpSyncStateSE) {
        if (*ctx.game_request != kGameRequestBattle) {
            const u16 mode = ctx.read_state();
            ctx.set_game_counter(mode);
            if (read_at<u16>(self, kActorScriptPcOffset) != mode && mode == cmd[2]) {
                ctx.play_se(static_cast<i32>(0x200u | cmd[1]));
            }
        }
        write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(cur + 2u));
    } else if (op == kMotionOpHold) {
        write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(cur - 1u));
    }
    return value;
}

inline u8 run_motion_opcode(const MotionOpsContext& ctx, u8* st, const u8* code, u8 value) {
    const auto cur = read_at<u16>(st, kScriptCursorOffset);
    const u8* cmd = code + cur;
    const u8 op = cmd[0];
    if (op == kMotionOpClearScriptActive) {
        ctx.clear_script_active();
    } else if (op == kMotionOpSetScriptActive) {
        ctx.set_script_active();
    } else if (op == kMotionOpMove || op == kMotionOpMoveZScroll || op == kMotionOpSetTargetZ ||
               op == kMotionOpMoveSetZ) {
        return run_motion_move_op(ctx, st, cmd, op, value);
    } else if (op == kMotionOpClearCursorMoving) {
        st[kScriptFlagsOffset] = static_cast<u8>(st[kScriptFlagsOffset] & ~kActorInteractionCursorMoving);
    } else if (op == kMotionOpSetScenarioStep) {
        *ctx.scenario_step = cmd[1];
        write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(cur + 1u));
    } else if (op == kMotionOpWalkTo) {
        ctx.walk_to((cmd[1] << 16) | (cmd[2] << 8), (cmd[3] << 16) | (cmd[4] << 8), cmd[5], st);
        value = cmd[6];
        if (ctx.owner == static_cast<i32>(ActorOwner::PartyMember)) {
            st[kScriptStepsOffset] = 1u;
        }
        write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(read_at<u16>(st, kScriptCursorOffset) + 6u));
    } else if (op == kMotionOpSetActorMode) {
        ctx.set_actor_mode(st, cmd[1], cmd[2], cmd[3], cmd[4]);
        write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(read_at<u16>(st, kScriptCursorOffset) + 1u));
    } else {
        return run_motion_misc_op(ctx, st, cmd, op, value);
    }
    return value;
}

} // namespace bof3::domain::actor
