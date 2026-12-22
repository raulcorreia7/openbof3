#pragma once

#include <bof3/domain/actor/actor_layout.hpp>

namespace bof3::domain::actor {

inline constexpr u8 kControlOpStartFacing = 0xE0u;
inline constexpr u8 kControlOpStartDispatch = 0xE1u;
inline constexpr u8 kControlOpSetMessageID = 0xE2u;
inline constexpr u8 kControlOpStartCurrent = 0xE3u;
inline constexpr u8 kControlOpStopScript = 0xE4u;
inline constexpr u8 kControlOpEndScript = 0xE5u;
inline constexpr u8 kControlOpClearActor = 0xE6u;
inline constexpr u8 kControlOpDispatchMode = 0xE7u;
inline constexpr u8 kControlOpSetMoveMode = 0xE8u;
inline constexpr u8 kControlOpMoveStep = 0xE9u;
inline constexpr u8 kControlOpSetFadeOrTint = 0xEAu;
inline constexpr u8 kControlOpToggleHidden = 0xEBu;
inline constexpr u8 kControlOpToggleNoScript = 0xECu;
inline constexpr u8 kControlOpToggleRouteLock = 0xEDu;
inline constexpr u8 kControlOpToggleWaitStream = 0xEEu;
inline constexpr u8 kControlOpSetMovingFlag = 0xEFu;

struct ControlOpsContext {
    u8* self = nullptr;
    u8* scratchpad = nullptr;
    u16* game_flags = nullptr;
    u8 leader_facing = 0u;
    i32 owner = 0;
    void (*select_dispatch)(u8 dir) = nullptr;
    void (*start_message)(u8* state) = nullptr;
    void (*dispatch_mode)(u8 mode) = nullptr;
    i32 (*dispatch_movement)(u8* state, i8 dx, i8 dy, i16 vz0, i16 dvz, u8 lscr, u8 lflags) = nullptr;
    i32 (*alloc_fade)(u8* actor, i32 r, i32 g, i32 b, i32 mode) = nullptr;
};

inline u8 run_control_start_op(const ControlOpsContext& ctx, u8* st, const u8* code, u8 op, u8 value) {
    u8* const self = ctx.self;
    u16 cur = read_at<u16>(st, kScriptCursorOffset);
    if (op == kControlOpStartDispatch) {
        st[kScriptDirectionOffset] = self[kActorDirectionOffset];
        ctx.select_dispatch(code[cur + 1u]);
        write_at<u16>(st, kScriptMessageIdOffset, code[cur + 2u]);
        ctx.start_message(st);
        st[kScriptFlagsOffset] = static_cast<u8>((st[kScriptFlagsOffset] & ~kActorInteractionScriptRequest) |
                                                 kActorInteractionScriptPending);
        write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(cur + 2u));
        return kGameNone;
    }
    if (op == kControlOpStartFacing) {
        st[kScriptDirectionOffset] = self[kActorDirectionOffset];
        st[kScriptFlagsOffset] = static_cast<u8>(st[kScriptFlagsOffset] | kActorInteractionMoving);
        ctx.select_dispatch(static_cast<u8>(ctx.leader_facing ^ 4u));
    } else {
        st[kScriptDirectionOffset] = static_cast<u8>(self[kActorDirectionOffset] & 7u);
    }
    ++cur;
    write_at<u16>(st, kScriptCursorOffset, cur);
    write_at<u16>(st, kScriptMessageIdOffset, code[cur]);
    ctx.start_message(st);
    const auto cleared = static_cast<u8>(st[kScriptFlagsOffset] & ~kActorInteractionScriptRequest);
    st[kScriptFlagsOffset] = ((self[kActorOptionFlagsOffset] & kActorOptNoScriptStart) != 0u)
                                 ? static_cast<u8>(cleared & ~kActorInteractionScriptPending)
                                 : static_cast<u8>(cleared | kActorInteractionScriptPending);
    return value;
}

inline u8 run_control_flags_op(const ControlOpsContext& ctx, u8* st, u8 op, u8 value) {
    u8* const self = ctx.self;
    switch (op) {
    case kControlOpStopScript:
        ctx.scratchpad[3] = kGameNone;
        self[kActorOptionFlagsOffset] =
            static_cast<u8>(self[kActorOptionFlagsOffset] & ~(kActorOptRouteLocked | kActorOptWaitStream));
        st[kScriptFlagsOffset] = static_cast<u8>(st[kScriptFlagsOffset] & ~kActorInteractionScriptRunning);
        break;
    case kControlOpEndScript:
        *ctx.game_flags = static_cast<u16>(*ctx.game_flags & ~kGameFlagScriptActive);
        self[kActorModeOffset] = self[kActorVarsOffset];
        break;
    case kControlOpClearActor:
        self[kActorFlagsOffset] = 0u;
        break;
    case kControlOpToggleHidden:
        self[kActorFlagsOffset] = static_cast<u8>(self[kActorFlagsOffset] ^ kActorFlagHidden);
        break;
    case kControlOpToggleNoScript:
        self[kActorOptionFlagsOffset] = static_cast<u8>(self[kActorOptionFlagsOffset] ^ kActorOptNoScriptStart);
        break;
    case kControlOpToggleRouteLock:
        self[kActorOptionFlagsOffset] = static_cast<u8>(self[kActorOptionFlagsOffset] ^ kActorOptRouteLocked);
        break;
    case kControlOpToggleWaitStream:
        self[kActorOptionFlagsOffset] = static_cast<u8>(self[kActorOptionFlagsOffset] ^ kActorOptWaitStream);
        break;
    case kControlOpSetMovingFlag:
        st[kScriptFlagsOffset] = static_cast<u8>(st[kScriptFlagsOffset] | kActorInteractionMoving);
        break;
    default:
        break;
    }
    return value;
}

inline u8 run_control_opcode(const ControlOpsContext& ctx, u8* st, const u8* code, u8 value) {
    const auto cur = read_at<u16>(st, kScriptCursorOffset);
    const u8* cmd = code + cur;
    const u8 op = cmd[0];
    if (op == kControlOpStartFacing || op == kControlOpStartDispatch || op == kControlOpStartCurrent) {
        return run_control_start_op(ctx, st, code, op, value);
    }
    if (op == kControlOpSetMessageID) {
        write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(cur + 2u));
        write_at<u16>(st, kScriptMessageIdOffset, read_be16(cmd, 1u));
        return value;
    }
    if (op == kControlOpDispatchMode) {
        write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(cur + 1u));
        ctx.dispatch_mode(cmd[1]);
        st[kScriptStepsOffset] = 0u;
        return kGameNone;
    }
    if (op == kControlOpSetMoveMode) {
        write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(cur + 1u));
        st[kScriptMoveModeOffset] = cmd[1];
        return (ctx.owner == static_cast<i32>(ActorOwner::Scroll)) ? 0u : value;
    }
    if (op == kControlOpMoveStep) {
        const auto vz0 = static_cast<i16>(read_be16(cmd, 3u));
        const auto dvz = static_cast<i16>(read_be16(cmd, 5u));
        if (static_cast<i8>(ctx.dispatch_movement(st, static_cast<i8>(cmd[1]), static_cast<i8>(cmd[2]), vz0, dvz,
                                                  cmd[7], cmd[8])) != 0) {
            write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(cur - 1u));
            return (ctx.owner == static_cast<i32>(ActorOwner::Scroll)) ? ctx.self[kActorDirectionOffset] : kGameNone;
        }
        write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(cur + 8u));
        return value;
    }
    if (op == kControlOpSetFadeOrTint) {
        if (ctx.self[kActorVarsOffset + 3u] != 0x0Au) {
            (void)ctx.alloc_fade(ctx.self, cmd[1], cmd[2], cmd[3], cmd[4]);
        } else {
            ctx.self[kActorTintROffset] = cmd[1];
            ctx.self[kActorTintGOffset] = cmd[2];
            ctx.self[kActorTintBOffset] = cmd[3];
        }
        write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(cur + 4u));
        return value;
    }
    return run_control_flags_op(ctx, st, op, value);
}

} // namespace bof3::domain::actor
