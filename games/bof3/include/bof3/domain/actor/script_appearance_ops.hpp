#pragma once

#include <bof3/domain/actor/actor_layout.hpp>

namespace bof3::domain::actor {

inline constexpr u8 kAppearanceOpAllocFade = 0xC0u;
inline constexpr u8 kAppearanceOpAddFade = 0xC1u;
inline constexpr u8 kAppearanceOpSubFade = 0xC2u;
inline constexpr u8 kAppearanceOpAddScale = 0xC3u;
inline constexpr u8 kAppearanceOpSubScale = 0xC4u;
inline constexpr u8 kAppearanceOpSetTintFlags = 0xC5u;
inline constexpr u8 kAppearanceOpAddTint = 0xC6u;
inline constexpr u8 kAppearanceOpOffsetTransform = 0xC7u;
inline constexpr u8 kAppearanceOpTurnToDir = 0xC8u;
inline constexpr u8 kAppearanceOpSetRotation = 0xC9u;
inline constexpr u8 kAppearanceOpSetActionIndex = 0xCAu;
inline constexpr u8 kAppearanceOpSelectSceneScript = 0xCBu;
inline constexpr u8 kAppearanceOpWaitRequest = 0xCCu;
inline constexpr u8 kAppearanceOpFreeFade = 0xCDu;
inline constexpr u8 kAppearanceOpTurnToLeader = 0xCEu;

struct AppearanceOpsContext {
    u8* self = nullptr;
    u8* current_actor = nullptr;
    u8* current_member = nullptr;
    u8* palette_fades = nullptr;
    u8 leader_facing = 0u;
    i32 owner = 0;
    void (*select_dispatch)(u8 dir) = nullptr;
    void (*select_script)(i32 dir) = nullptr;
    i32 (*alloc_fade)(u8* actor, i32 r, i32 g, i32 b, i32 mode) = nullptr;
    void (*free_fade_target)(u8* actor) = nullptr;
    i32 (*select_scene_record)(i32 id) = nullptr;
};

inline void run_appearance_fade_op(const AppearanceOpsContext& ctx, u8* st, const u8* cmd, u8 op) {
    const auto cur = read_at<u16>(st, kScriptCursorOffset);
    const bool is_party = (ctx.owner == static_cast<i32>(ActorOwner::PartyMember));
    if (op == kAppearanceOpAllocFade) {
        const auto slot = static_cast<u8>(ctx.alloc_fade(ctx.self, cmd[1], cmd[2], cmd[3], cmd[4]));
        if (is_party) {
            ctx.current_member[kPartyPaletteFadeOffset] = slot;
        } else {
            ctx.current_actor[kActorFadeSlotOffset] = slot;
        }
        write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(cur + 4u));
        return;
    }
    if (op == kAppearanceOpFreeFade) {
        ctx.free_fade_target(ctx.self);
        return;
    }
    const u8 slot = is_party ? ctx.current_member[kPartyPaletteFadeOffset] : ctx.current_actor[kActorFadeSlotOffset];
    u8* const fade = ctx.palette_fades + static_cast<usize>(slot) * kPaletteFadeStride;
    const i32 sign = (op == kAppearanceOpAddFade) ? 1 : -1;
    fade[kPaletteFadeROffset] = static_cast<u8>(fade[kPaletteFadeROffset] + sign * cmd[1]);
    fade[kPaletteFadeGOffset] = static_cast<u8>(fade[kPaletteFadeGOffset] + sign * cmd[2]);
    fade[kPaletteFadeBOffset] = static_cast<u8>(fade[kPaletteFadeBOffset] + sign * cmd[3]);
    write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(cur + 3u));
}

inline void dispatch_turn_direction(const AppearanceOpsContext& ctx, u8 step) {
    if (ctx.owner != static_cast<i32>(ActorOwner::PartyMember)) {
        ctx.select_dispatch(step);
    } else {
        ctx.select_script(step);
    }
}

inline u8 run_appearance_turn_op(const AppearanceOpsContext& ctx, u8* st, const u8* cmd, u8 op) {
    u8* const self = ctx.self;
    const auto cur = read_at<u16>(st, kScriptCursorOffset);
    const u8 dir = self[kActorDirectionOffset];
    if (op == kAppearanceOpTurnToDir) {
        if (dir == cmd[1]) {
            write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(cur + 2u));
        } else {
            const auto step =
                ((cmd[2] & 0x80u) != 0u) ? static_cast<u8>((dir + 1u) & 7u) : static_cast<u8>((dir - 1u) & 7u);
            self[kActorDirectionOffset] = step;
            dispatch_turn_direction(ctx, step);
            st[kScriptWaitTimerOffset] = static_cast<u8>(cmd[2] & 0x0Fu);
            write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(cur - 1u));
        }
        return self[kActorDirectionOffset];
    }
    const auto goal = static_cast<u8>(ctx.leader_facing ^ 4u);
    const auto cur_dir = static_cast<u8>(dir & 7u);
    if (cur_dir != goal) {
        const auto delta = static_cast<i8>(goal - cur_dir);
        const auto step = (delta > 0) ? static_cast<u8>((cur_dir + 1u) & 7u) : static_cast<u8>((cur_dir - 1u) & 7u);
        self[kActorDirectionOffset] = step;
        dispatch_turn_direction(ctx, step);
        st[kScriptWaitTimerOffset] = 2u;
        write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(cur - 1u));
    }
    return self[kActorDirectionOffset];
}

inline void run_appearance_transform_op(u8* self, u8* st, const u8* cmd, u8 op) {
    const auto cur = read_at<u16>(st, kScriptCursorOffset);
    if (op == kAppearanceOpAddScale || op == kAppearanceOpSubScale) {
        const i32 sign = (op == kAppearanceOpAddScale) ? 1 : -1;
        self[kActorScaleFlagOffset] = cmd[1];
        write_at<i32>(self, kActorScaleXOffset, read_at<i32>(self, kActorScaleXOffset) + sign * pack_u24(cmd, 2u));
        write_at<i32>(self, kActorScaleYOffset, read_at<i32>(self, kActorScaleYOffset) + sign * pack_u24(cmd, 4u));
        write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(cur + 5u));
    } else if (op == kAppearanceOpSetTintFlags) {
        self[kActorFlagsOffset] = ((cmd[1] & 0x80u) != 0u)
                                      ? static_cast<u8>(self[kActorFlagsOffset] | kActorFlagSemiTransparent)
                                      : static_cast<u8>(self[kActorFlagsOffset] & ~kActorFlagSemiTransparent);
        self[kActorTintFlagsOffset] = static_cast<u8>(cmd[1] & 3u);
        write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(cur + 1u));
    } else if (op == kAppearanceOpAddTint) {
        self[kActorTintROffset] = static_cast<u8>(self[kActorTintROffset] + cmd[1]);
        self[kActorTintGOffset] = static_cast<u8>(self[kActorTintGOffset] + cmd[2]);
        self[kActorTintBOffset] = static_cast<u8>(self[kActorTintBOffset] + cmd[3]);
        write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(cur + 3u));
    } else if (op == kAppearanceOpOffsetTransform) {
        self[kActorScaleFlagOffset] = 2u;
        write_at<i32>(self, kActorScaleXOffset, read_at<i32>(self, kActorScaleXOffset) + pack_u24(cmd, 1u));
        write_at<i32>(self, kActorScaleYOffset, read_at<i32>(self, kActorScaleYOffset) + pack_u24(cmd, 3u));
        write_at<i32>(self, kActorPosXOffset, read_at<i32>(self, kActorPosXOffset) + pack_u24(cmd, 5u));
        write_at<i32>(self, kActorPosYOffset, read_at<i32>(self, kActorPosYOffset) + pack_u24(cmd, 7u));
        write_at<i32>(self, kActorPosZOffset, read_at<i32>(self, kActorPosZOffset) + pack_u24(cmd, 9u));
        write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(cur + 10u));
    }
}

inline u8 run_appearance_opcode(const AppearanceOpsContext& ctx, u8* st, const u8* code, u8 value) {
    const auto cur = read_at<u16>(st, kScriptCursorOffset);
    const u8* cmd = code + cur;
    const u8 op = cmd[0];
    if (op == kAppearanceOpAllocFade || op == kAppearanceOpAddFade || op == kAppearanceOpSubFade ||
        op == kAppearanceOpFreeFade) {
        run_appearance_fade_op(ctx, st, cmd, op);
    } else if (op >= kAppearanceOpAddScale && op <= kAppearanceOpOffsetTransform) {
        run_appearance_transform_op(ctx.self, st, cmd, op);
    } else if (op == kAppearanceOpTurnToDir || op == kAppearanceOpTurnToLeader) {
        return run_appearance_turn_op(ctx, st, cmd, op);
    } else if (op == kAppearanceOpSetRotation) {
        ctx.self[kActorRotationOffset] = cmd[1];
        write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(cur + 1u));
    } else if (op == kAppearanceOpSetActionIndex) {
        ctx.current_actor[kActorActionIndexOffset] = cmd[1];
        write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(cur + 1u));
    } else if (op == kAppearanceOpSelectSceneScript) {
        (void)ctx.select_scene_record(read_be16(cmd, 1u));
        ctx.select_script(cmd[3]);
        ctx.self[kActorMirrorOffset] = static_cast<u8>(cmd[4] & 1u);
        write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(cur + 4u));
    } else if (op == kAppearanceOpWaitRequest) {
        const auto fw = read_at<u16>(st, kScriptFlagsOffset);
        if ((fw & (kActorInteractionScriptRequest | kActorInteractionScriptPending)) ==
            kActorInteractionScriptRequest) {
            write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(cur - 1u));
        }
    }
    return value;
}

} // namespace bof3::domain::actor
