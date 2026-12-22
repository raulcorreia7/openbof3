#pragma once

#include <bof3/types.hpp>

#include <cstring>
#include <utility>

namespace bof3::actor_world_ops {

// Verified LP64 offsets for Actor (0xA8), SpawnedActor (0x88), PartyMember (0x150), ScriptState (0x0C).
inline constexpr usize kActorStride = 0xA8u;
inline constexpr usize kActorFlagsOffset = 0x00u;
inline constexpr usize kActorModeOffset = 0x01u;
inline constexpr usize kActorStepOffset = 0x02u;
inline constexpr usize kActorVarsOffset = 0x03u;
inline constexpr usize kActorOptionFlagsOffset = 0x07u;
inline constexpr usize kActorDirectionOffset = 0x08u;
inline constexpr usize kActorTimerOffset = 0x09u;
inline constexpr usize kActorVelXOffset = 0x0Cu;
inline constexpr usize kActorVelYOffset = 0x10u;
inline constexpr usize kActorVelZOffset = 0x14u;
inline constexpr usize kActorActiveFlagsOffset = 0x24u;
inline constexpr usize kActorDrawLayerOffset = 0x29u;
inline constexpr usize kActorMirrorOffset = 0x2Au;
inline constexpr usize kActorRotationOffset = 0x2Bu;
inline constexpr usize kActorScreenXOffset = 0x2Eu;
inline constexpr usize kActorScreenYOffset = 0x30u;
inline constexpr usize kActorPosXOffset = 0x34u;
inline constexpr usize kActorPosYOffset = 0x38u;
inline constexpr usize kActorPosZOffset = 0x3Cu;
inline constexpr usize kActorPosZIntOffset = 0x3Eu;
inline constexpr usize kActorScaleXOffset = 0x40u;
inline constexpr usize kActorScaleYOffset = 0x44u;
inline constexpr usize kActorScaleFlagOffset = 0x48u;
inline constexpr usize kActorScriptStepCountOffset = 0x49u;
inline constexpr usize kActorAnimDelayOffset = 0x4Au;
inline constexpr usize kActorScriptOffset = 0x58u;
inline constexpr usize kActorRange54TableOffset = 0x60u;
inline constexpr usize kActorScriptPcOffset = 0x68u;
inline constexpr usize kActorTintFlagsOffset = 0x6Cu;
inline constexpr usize kActorTintROffset = 0x6Du;
inline constexpr usize kActorTintGOffset = 0x6Eu;
inline constexpr usize kActorTintBOffset = 0x6Fu;
inline constexpr usize kActorCallbackIndexOffset = 0x8Au;
inline constexpr usize kActorMessageIdOffset = 0x8Cu;
inline constexpr usize kActorFadeSlotOffset = 0xA3u;
inline constexpr usize kActorActionIndexOffset = 0xA4u;
inline constexpr usize kScrollActorScriptStepsOffset = 0x8Fu;

inline constexpr usize kSpawnedStride = 0x88u;
inline constexpr usize kSpawnedFlagsOffset = 0x00u;
inline constexpr usize kSpawnedTypeOffset = 0x05u;
inline constexpr usize kSpawnedAreaSlotOffset = 0x06u;
inline constexpr usize kSpawnedVxOffset = 0x0Cu;
inline constexpr usize kSpawnedSelectionOffset = 0x10u;
inline constexpr usize kSpawnedScreenXOffset = 0x2Eu;
inline constexpr usize kSpawnedScreenYOffset = 0x30u;
inline constexpr usize kSpawnedPosXOffset = 0x34u;
inline constexpr usize kSpawnedPosYOffset = 0x38u;
inline constexpr usize kSpawnedPosZOffset = 0x3Cu;

inline constexpr usize kPartyMemberStride = 0x150u;
inline constexpr usize kPartyModeOffset = 0x01u;
inline constexpr usize kPartyStepOffset = 0x02u;
inline constexpr usize kPartySubStepOffset = 0x03u;
inline constexpr usize kPartyFacingOffset = 0x08u;
inline constexpr usize kPartyParamVarsOffset = 0x0Bu;
inline constexpr usize kPartyFieldTypeOffset = 0x12Eu;
inline constexpr usize kPartyFieldValueOffset = 0x130u;
inline constexpr usize kPartyPaletteFadeOffset = 0x14Du;

inline constexpr usize kScriptFlagsOffset = 0x00u;
inline constexpr usize kScriptWaitTimerOffset = 0x01u;
inline constexpr usize kScriptMoveModeOffset = 0x04u;
inline constexpr usize kScriptDirectionOffset = 0x05u;
inline constexpr usize kScriptStepsOffset = 0x07u;
inline constexpr usize kScriptMessageIdOffset = 0x08u;
inline constexpr usize kScriptCursorOffset = 0x0Au;

inline constexpr usize kPaletteFadeStride = 0x10u;
inline constexpr usize kPaletteFadeROffset = 0x02u;
inline constexpr usize kPaletteFadeGOffset = 0x03u;
inline constexpr usize kPaletteFadeBOffset = 0x04u;

inline constexpr usize kActorFieldCount = 30u;
inline constexpr u8 kActorFlagInUse = 0x01u;
inline constexpr u8 kActorFlagSemiTrans = 0x20u;
inline constexpr u8 kActorFlagHidden = 0x40u;
inline constexpr u8 kActorOptNoScriptStart = 0x04u;
inline constexpr u8 kActorOptRouteLocked = 0x08u;
inline constexpr u8 kActorOptWaitStream = 0x20u;
inline constexpr u8 kScriptFlagMoving = 0x08u;
inline constexpr u8 kScriptFlagRequest = 0x10u;
inline constexpr u8 kScriptFlagPending = 0x20u;
inline constexpr u8 kScriptFlagRunning = 0x40u;
inline constexpr u8 kScriptFlagCursorMoving = 0x80u;
inline constexpr u8 kScriptNoFacing = 0xFFu;
inline constexpr u8 kGameNone = 0xFFu;
inline constexpr u16 kGameFlagScriptActive = 0x0100u;
inline constexpr u8 kGameRequestIdle = 0u;
inline constexpr u8 kGameRequestMessage = 2u;
inline constexpr u8 kGameRequestBattle = 3u;
inline constexpr u16 kAreaFlagWorldMap = 0x01u;
inline constexpr u16 kAreaFlagFishing = 0x08u;

inline constexpr usize kScratchSelfOffset = 0x48u;
inline constexpr usize kAreaCellCapacity = 0x400u;
inline constexpr usize kAreaCellGridRows = 0x38u;
inline constexpr usize kAreaCellGridCols = 0x1Cu;
inline constexpr i16 kAngle45 = 0x200;

template <typename T> inline T read_at(const u8* base, usize offset) noexcept {
    T value{};
    std::memcpy(static_cast<void*>(&value), static_cast<const void*>(base + offset), sizeof(T));
    return value;
}

template <typename T> inline void write_at(u8* base, usize offset, T value) noexcept {
    std::memcpy(static_cast<void*>(base + offset), static_cast<const void*>(&value), sizeof(T));
}

inline i32 get_owner(const u8* self, const u8* scroll_actor, const u8* members, const u8* party_actors) noexcept {
    if (self == scroll_actor) return 2;
    if (self == members || self == members + kPartyMemberStride || self == members + 2u * kPartyMemberStride) {
        return 1;
    }
    return (self < party_actors) ? 0 : 3;
}

inline void start_member_floor_damage(u8* members, i32 slot, u8 value) noexcept {
    u8* const member = members + static_cast<usize>(slot & 0xFF) * kPartyMemberStride;
    member[kPartyModeOffset] = 2u;
    member[kPartyStepOffset] = 8u;
    member[kPartySubStepOffset] = 0u;
    member[kPartyParamVarsOffset] = value;
}

inline i32 find_free_field(const u8* actors) noexcept {
    for (u8 i = 0; i < kActorFieldCount; ++i) {
        if (actors[static_cast<usize>(i) * kActorStride + kActorFlagsOffset] == 0u) {
            return i;
        }
    }
    return 0xFF;
}

inline u16 read_actor_state(const u8* self) noexcept {
    if (self[kActorAnimDelayOffset] != 1u) {
        return read_at<u16>(self, kActorScriptPcOffset);
    }
    const u16 pc = read_at<u16>(self, kActorScriptPcOffset);
    if ((pc >> 1) == self[kActorScriptStepCountOffset]) {
        return 2u;
    }
    const auto* script = read_at<const u8*>(self, kActorScriptOffset);
    const u8* entry = script + pc;
    return (*entry >= 0x80u) ? static_cast<u16>((entry[1] << 1) + 2u) : static_cast<u16>(pc + 2u);
}

inline i32 claim_slot(u8* spawned, i32 slot, i32 raw_id, i32 raw_vx, i32 raw_sel, i32 raw_x, i32 raw_y) noexcept {
    const i32 idx = slot & 0xFF;
    if (std::cmp_not_equal(idx, kGameNone)) {
        u8* const rec = spawned + static_cast<usize>(idx) * kSpawnedStride;
        rec[kSpawnedFlagsOffset] = kActorFlagInUse;
        rec[kSpawnedTypeOffset] = 6u;
        write_at<i32>(rec, kSpawnedVxOffset, static_cast<i8>(raw_vx));
        rec[kSpawnedAreaSlotOffset] = static_cast<u8>(raw_id);
        write_at<i32>(rec, kSpawnedSelectionOffset, static_cast<i8>(raw_sel));
        write_at<i16>(rec, kSpawnedScreenXOffset, static_cast<i16>(raw_x));
        write_at<u16>(rec, kSpawnedScreenYOffset, static_cast<u16>(raw_y));
    }
    return idx;
}

inline i32 spawn_at(u8* spawned, i32 slot, i32 raw_id, i32 vx, i32 sel, i32 x, i32 y, i32 z) noexcept {
    const i32 idx = slot & 0xFF;
    if (std::cmp_not_equal(idx, kGameNone)) {
        u8* const rec = spawned + static_cast<usize>(idx) * kSpawnedStride;
        rec[kSpawnedFlagsOffset] = kActorFlagInUse;
        rec[kSpawnedTypeOffset] = 0x19u;
        rec[kSpawnedAreaSlotOffset] = static_cast<u8>(raw_id);
        write_at<i32>(rec, kSpawnedVxOffset, static_cast<i8>(vx));
        write_at<i32>(rec, kSpawnedSelectionOffset, static_cast<i8>(sel));
        write_at<i32>(rec, kSpawnedPosXOffset, x);
        write_at<i32>(rec, kSpawnedPosYOffset, y);
        write_at<i32>(rec, kSpawnedPosZOffset, z);
    }
    return idx;
}

inline i32 get_turn_step(u8 direction, i32 target_facing) noexcept {
    const i32 target = target_facing & 0xFF;
    i32 field = direction;
    if (static_cast<u32>(field) < static_cast<u32>(target)) {
        field += 8;
    }
    const i32 facing = field & 0xFF;
    return (facing >= target + 1 && target + 4 >= facing) ? -1 : 1;
}

constexpr i32 pack24(const u8* cmd, usize off) noexcept {
    return (static_cast<i32>(static_cast<i8>(cmd[off])) << 16) | (static_cast<i32>(cmd[off + 1u]) << 8);
}

struct ScriptOpsContext {
    u8* self = nullptr;
    u8* current_actor = nullptr;
    u8* current_member = nullptr;
    u8* scratchpad = nullptr;
    u8* scroll_actor = nullptr;
    u8* palette_fades = nullptr;
    u16* game_flags = nullptr;
    u8* game_request = nullptr;
    u8* scenario_step = nullptr;
    i16* cam_speed = nullptr;
    i16* cam_height_delta = nullptr;
    u8 leader_facing = 0u;
    i32 owner = 0;
    void (*select_dispatch)(u8 dir) = nullptr;
    void (*select_script)(i32 dir) = nullptr;
    void (*start_message)(u8* state) = nullptr;
    void (*dispatch_mode)(u8 mode) = nullptr;
    i32 (*dispatch_movement)(u8* state, i8 dx, i8 dy, i16 vz0, i16 dvz, u8 lscr, u8 lflags) = nullptr;
    i32 (*alloc_fade)(u8* actor, i32 r, i32 g, i32 b, i32 mode) = nullptr;
    void (*free_fade_target)(u8* actor) = nullptr;
    i32 (*select_scene_record)(i32 id) = nullptr;
    void (*clear_script_active)() = nullptr;
    void (*set_script_active)() = nullptr;
    void (*move_route)(u8* state, u8 dir) = nullptr;
    void (*set_facing_offset_x)(u8 dir) = nullptr;
    i32 (*step_walk)(u8 a, u8 b) = nullptr;
    i32 (*anim_step_once)() = nullptr;
    u16 (*read_state)() = nullptr;
    void (*play_se)(i32 id) = nullptr;
    void (*walk_to)(i32 x, i32 y, u8 spd, u8* state) = nullptr;
    void (*set_actor_mode)(u8* state, u8 a, u8 b, u8 c, u8 d) = nullptr;
    u8 (*set_cell_palette)(i32 x, i32 y) = nullptr;
    u8 (*clear_cell_palette)(i32 x, i32 y) = nullptr;
    void (*set_game_counter)(u16 value) = nullptr;
};

inline u8 control_op_start(const ScriptOpsContext& ctx, u8* st, const u8* code, u8 op, u8 value) {
    u8* const self = ctx.self;
    u16 cur = read_at<u16>(st, kScriptCursorOffset);
    if (op == 0xE1u) {
        st[kScriptDirectionOffset] = self[kActorDirectionOffset];
        ctx.select_dispatch(code[cur + 1u]);
        write_at<u16>(st, kScriptMessageIdOffset, code[cur + 2u]);
        ctx.start_message(st);
        st[kScriptFlagsOffset] = static_cast<u8>((st[kScriptFlagsOffset] & ~kScriptFlagRequest) | kScriptFlagPending);
        write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(cur + 2u));
        return kScriptNoFacing;
    }
    if (op == 0xE0u) {
        st[kScriptDirectionOffset] = self[kActorDirectionOffset];
        st[kScriptFlagsOffset] = static_cast<u8>(st[kScriptFlagsOffset] | kScriptFlagMoving);
        ctx.select_dispatch(static_cast<u8>(ctx.leader_facing ^ 4u));
    } else {
        st[kScriptDirectionOffset] = static_cast<u8>(self[kActorDirectionOffset] & 7u);
    }
    ++cur;
    write_at<u16>(st, kScriptCursorOffset, cur);
    write_at<u16>(st, kScriptMessageIdOffset, code[cur]);
    ctx.start_message(st);
    const u8 cleared = static_cast<u8>(st[kScriptFlagsOffset] & ~kScriptFlagRequest);
    st[kScriptFlagsOffset] = ((self[kActorOptionFlagsOffset] & kActorOptNoScriptStart) != 0u)
                                 ? static_cast<u8>(cleared & ~kScriptFlagPending)
                                 : static_cast<u8>(cleared | kScriptFlagPending);
    return value;
}

inline u8 control_op_flags(const ScriptOpsContext& ctx, u8* st, u8 op, u8 value) {
    u8* const self = ctx.self;
    if (op == 0xE4u) {
        ctx.scratchpad[3] = 0xFFu;
        self[kActorOptionFlagsOffset] =
            static_cast<u8>(self[kActorOptionFlagsOffset] & ~(kActorOptRouteLocked | kActorOptWaitStream));
        st[kScriptFlagsOffset] = static_cast<u8>(st[kScriptFlagsOffset] & ~kScriptFlagRunning);
    } else if (op == 0xE5u) {
        *ctx.game_flags = static_cast<u16>(*ctx.game_flags & ~kGameFlagScriptActive);
        self[kActorModeOffset] = self[kActorVarsOffset];
    } else if (op == 0xE6u) {
        self[kActorFlagsOffset] = 0u;
    } else if (op == 0xEBu) {
        self[kActorFlagsOffset] = static_cast<u8>(self[kActorFlagsOffset] ^ kActorFlagHidden);
    } else if (op == 0xECu) {
        self[kActorOptionFlagsOffset] = static_cast<u8>(self[kActorOptionFlagsOffset] ^ kActorOptNoScriptStart);
    } else if (op == 0xEDu) {
        self[kActorOptionFlagsOffset] = static_cast<u8>(self[kActorOptionFlagsOffset] ^ kActorOptRouteLocked);
    } else if (op == 0xEEu) {
        self[kActorOptionFlagsOffset] = static_cast<u8>(self[kActorOptionFlagsOffset] ^ kActorOptWaitStream);
    } else if (op == 0xEFu) {
        st[kScriptFlagsOffset] = static_cast<u8>(st[kScriptFlagsOffset] | kScriptFlagMoving);
    }
    return value;
}

inline u8 ops_run_control(const ScriptOpsContext& ctx, u8* st, const u8* code, u8 value) {
    const u16 cur = read_at<u16>(st, kScriptCursorOffset);
    const u8* cmd = code + cur;
    const u8 op = cmd[0];
    if (op == 0xE0u || op == 0xE1u || op == 0xE3u) {
        return control_op_start(ctx, st, code, op, value);
    }
    if (op == 0xE2u) {
        write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(cur + 2u));
        write_at<u16>(st, kScriptMessageIdOffset, static_cast<u16>((cmd[1] << 8) | cmd[2]));
        return value;
    }
    if (op == 0xE7u) {
        write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(cur + 1u));
        ctx.dispatch_mode(cmd[1]);
        st[kScriptStepsOffset] = 0u;
        return kScriptNoFacing;
    }
    if (op == 0xE8u) {
        write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(cur + 1u));
        st[kScriptMoveModeOffset] = cmd[1];
        return (ctx.owner == 2) ? 0u : value;
    }
    if (op == 0xE9u) {
        const auto vz0 = static_cast<i16>((cmd[3] << 8) | cmd[4]);
        const auto dvz = static_cast<i16>((cmd[5] << 8) | cmd[6]);
        if (static_cast<i8>(ctx.dispatch_movement(st, static_cast<i8>(cmd[1]), static_cast<i8>(cmd[2]), vz0, dvz,
                                                  cmd[7], cmd[8])) != 0) {
            write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(cur - 1u));
            return (ctx.owner == 2) ? ctx.self[kActorDirectionOffset] : kScriptNoFacing;
        }
        write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(cur + 8u));
        return value;
    }
    if (op == 0xEAu) {
        if (ctx.self[kActorVarsOffset + 3u] != 0x0Au) {
            ctx.alloc_fade(ctx.self, cmd[1], cmd[2], cmd[3], cmd[4]);
        } else {
            ctx.self[kActorTintROffset] = cmd[1];
            ctx.self[kActorTintGOffset] = cmd[2];
            ctx.self[kActorTintBOffset] = cmd[3];
        }
        write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(cur + 4u));
        return value;
    }
    return control_op_flags(ctx, st, op, value);
}

inline void appearance_op_fade(const ScriptOpsContext& ctx, u8* st, const u8* cmd, u8 op) {
    u16 cur = read_at<u16>(st, kScriptCursorOffset);
    if (op == 0xC0u) {
        const auto slot = static_cast<u8>(ctx.alloc_fade(ctx.self, cmd[1], cmd[2], cmd[3], cmd[4]));
        if (ctx.owner != 1) {
            ctx.current_actor[kActorFadeSlotOffset] = slot;
        } else {
            ctx.current_member[kPartyPaletteFadeOffset] = slot;
        }
        write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(cur + 4u));
        return;
    }
    if (op == 0xCDu) {
        ctx.free_fade_target(ctx.self);
        return;
    }
    const u8 slot =
        (ctx.owner != 1) ? ctx.current_actor[kActorFadeSlotOffset] : ctx.current_member[kPartyPaletteFadeOffset];
    u8* const fade = ctx.palette_fades + static_cast<usize>(slot) * kPaletteFadeStride;
    const i32 sign = (op == 0xC1u) ? 1 : -1;
    fade[kPaletteFadeROffset] = static_cast<u8>(fade[kPaletteFadeROffset] + sign * cmd[1]);
    fade[kPaletteFadeGOffset] = static_cast<u8>(fade[kPaletteFadeGOffset] + sign * cmd[2]);
    fade[kPaletteFadeBOffset] = static_cast<u8>(fade[kPaletteFadeBOffset] + sign * cmd[3]);
    write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(cur + 3u));
}

inline u8 appearance_op_turn(const ScriptOpsContext& ctx, u8* st, const u8* cmd, u8 op) {
    u8* const self = ctx.self;
    const u16 cur = read_at<u16>(st, kScriptCursorOffset);
    const u8 dir = self[kActorDirectionOffset];
    if (op == 0xC8u) {
        if (dir == cmd[1]) {
            write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(cur + 2u));
        } else {
            const u8 step =
                ((cmd[2] & 0x80u) != 0u) ? static_cast<u8>((dir + 1u) & 7u) : static_cast<u8>((dir - 1u) & 7u);
            self[kActorDirectionOffset] = step;
            if (ctx.owner != 1)
                ctx.select_dispatch(step);
            else
                ctx.select_script(step);
            st[kScriptWaitTimerOffset] = static_cast<u8>(cmd[2] & 0x0Fu);
            write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(cur - 1u));
        }
        return self[kActorDirectionOffset];
    }
    const u8 goal = static_cast<u8>(ctx.leader_facing ^ 4u);
    const u8 cur_dir = static_cast<u8>(dir & 7u);
    if (cur_dir != goal) {
        const auto delta = static_cast<i8>(goal - cur_dir);
        const u8 step = (delta > 0) ? static_cast<u8>((cur_dir + 1u) & 7u) : static_cast<u8>((cur_dir - 1u) & 7u);
        self[kActorDirectionOffset] = step;
        if (ctx.owner != 1)
            ctx.select_dispatch(step);
        else
            ctx.select_script(step);
        st[kScriptWaitTimerOffset] = 2u;
        write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(cur - 1u));
    }
    return self[kActorDirectionOffset];
}

inline void appearance_op_transform(u8* self, u8* st, const u8* cmd, u8 op) {
    const u16 cur = read_at<u16>(st, kScriptCursorOffset);
    if (op == 0xC3u || op == 0xC4u) {
        const i32 sign = (op == 0xC3u) ? 1 : -1;
        self[kActorScaleFlagOffset] = cmd[1];
        write_at<i32>(self, kActorScaleXOffset, read_at<i32>(self, kActorScaleXOffset) + sign * pack24(cmd, 2u));
        write_at<i32>(self, kActorScaleYOffset, read_at<i32>(self, kActorScaleYOffset) + sign * pack24(cmd, 4u));
        write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(cur + 5u));
    } else if (op == 0xC5u) {
        self[kActorFlagsOffset] = ((cmd[1] & 0x80u) != 0u)
                                      ? static_cast<u8>(self[kActorFlagsOffset] | kActorFlagSemiTrans)
                                      : static_cast<u8>(self[kActorFlagsOffset] & ~kActorFlagSemiTrans);
        self[kActorTintFlagsOffset] = static_cast<u8>(cmd[1] & 3u);
        write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(cur + 1u));
    } else if (op == 0xC6u) {
        self[kActorTintROffset] = static_cast<u8>(self[kActorTintROffset] + cmd[1]);
        self[kActorTintGOffset] = static_cast<u8>(self[kActorTintGOffset] + cmd[2]);
        self[kActorTintBOffset] = static_cast<u8>(self[kActorTintBOffset] + cmd[3]);
        write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(cur + 3u));
    } else if (op == 0xC7u) {
        self[kActorScaleFlagOffset] = 2u;
        write_at<i32>(self, kActorScaleXOffset, read_at<i32>(self, kActorScaleXOffset) + pack24(cmd, 1u));
        write_at<i32>(self, kActorScaleYOffset, read_at<i32>(self, kActorScaleYOffset) + pack24(cmd, 3u));
        write_at<i32>(self, kActorPosXOffset, read_at<i32>(self, kActorPosXOffset) + pack24(cmd, 5u));
        write_at<i32>(self, kActorPosYOffset, read_at<i32>(self, kActorPosYOffset) + pack24(cmd, 7u));
        write_at<i32>(self, kActorPosZOffset, read_at<i32>(self, kActorPosZOffset) + pack24(cmd, 9u));
        write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(cur + 10u));
    }
}

inline u8 ops_run_appearance(const ScriptOpsContext& ctx, u8* st, const u8* code, u8 value) {
    const u16 cur = read_at<u16>(st, kScriptCursorOffset);
    const u8* cmd = code + cur;
    const u8 op = cmd[0];
    if (op == 0xC0u || op == 0xC1u || op == 0xC2u || op == 0xCDu) {
        appearance_op_fade(ctx, st, cmd, op);
    } else if (op >= 0xC3u && op <= 0xC7u) {
        appearance_op_transform(ctx.self, st, cmd, op);
    } else if (op == 0xC8u || op == 0xCEu) {
        return appearance_op_turn(ctx, st, cmd, op);
    } else if (op == 0xC9u) {
        ctx.self[kActorRotationOffset] = cmd[1];
        write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(cur + 1u));
    } else if (op == 0xCAu) {
        ctx.current_actor[kActorActionIndexOffset] = cmd[1];
        write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(cur + 1u));
    } else if (op == 0xCBu) {
        ctx.select_scene_record((cmd[1] << 8) | cmd[2]);
        ctx.select_script(cmd[3]);
        ctx.self[kActorMirrorOffset] = static_cast<u8>(cmd[4] & 1u);
        write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(cur + 4u));
    } else if (op == 0xCCu) {
        const auto fw = read_at<u16>(st, kScriptFlagsOffset);
        if ((fw & (kScriptFlagRequest | kScriptFlagPending)) == kScriptFlagRequest) {
            write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(cur - 1u));
        }
    }
    return value;
}

inline u8 motion_op_move(const ScriptOpsContext& ctx, u8* st, const u8* cmd, u8 op, u8 value) {
    u8* const self = ctx.self;
    const u16 cur = read_at<u16>(st, kScriptCursorOffset);
    if (op == 0xF2u || op == 0xF3u || op == 0xFAu) {
        value = cmd[1];
        st[kScriptStepsOffset] = cmd[2];
        if (cmd[2] != 0u) {
            if (ctx.owner != 2)
                ctx.move_route(st, value);
            else
                ctx.set_facing_offset_x(value);
        }
        if (op == 0xF3u && cmd[2] != 0u) {
            const auto target_z = static_cast<i16>((cmd[3] << 8) | cmd[4]);
            if (ctx.owner != 2) {
                const i32 den = static_cast<i32>(self[kActorTimerOffset]) * st[kScriptStepsOffset];
                const auto cur_z = read_at<i16>(self, kActorPosZIntOffset);
                write_at<i32>(self, kActorVelZOffset, (target_z - cur_z) / den);
                st[kScriptFlagsOffset] = static_cast<u8>(st[kScriptFlagsOffset] | kScriptFlagCursorMoving);
            } else {
                const auto cur_z = read_at<i16>(self, kActorPosZIntOffset);
                write_at<i16>(ctx.scratchpad, 0u, cur_z);
                write_at<i16>(ctx.scratchpad, 2u, target_z);
                const i32 step = (0x80 / *ctx.cam_speed) * ctx.scroll_actor[kScrollActorScriptStepsOffset];
                write_at<i32>(ctx.scroll_actor, kActorVelZOffset, ((target_z - cur_z) << 16) / step);
                st[kScriptFlagsOffset] = static_cast<u8>(st[kScriptFlagsOffset] | kScriptFlagRunning);
            }
        } else if (op == 0xFAu) {
            if (cmd[2] != 0u) {
                if (ctx.owner != 2) {
                    st[kScriptFlagsOffset] = static_cast<u8>(st[kScriptFlagsOffset] | kScriptFlagCursorMoving);
                } else {
                    *ctx.cam_height_delta = 0;
                    st[kScriptFlagsOffset] = static_cast<u8>(st[kScriptFlagsOffset] | kScriptFlagRunning);
                }
            }
            write_at<i32>(self, kActorVelZOffset, 0);
            write_at<u16>(self, kActorPosZIntOffset, static_cast<u16>((cmd[3] << 8) | cmd[4]));
        }
        write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(cur + ((op == 0xF2u) ? 2u : 4u)));
        return value;
    }
    if (op == 0xF4u) {
        st[kScriptFlagsOffset] = static_cast<u8>(st[kScriptFlagsOffset] | kScriptFlagCursorMoving);
        self[kActorTimerOffset] = (cmd[3] == 0u) ? 1u : cmd[3];
        const auto target_z = static_cast<i16>((cmd[1] << 8) | cmd[2]);
        write_at<i32>(self, kActorVelZOffset,
                      (target_z - read_at<i16>(self, kActorPosZIntOffset)) / self[kActorTimerOffset]);
        write_at<i32>(self, kActorVelXOffset, 0);
        write_at<i32>(self, kActorVelYOffset, 0);
        write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(cur + 3u));
    }
    return value;
}

inline u8 motion_op_misc(const ScriptOpsContext& ctx, u8* st, const u8* cmd, u8 op, u8 value) {
    u8* const self = ctx.self;
    const u16 cur = read_at<u16>(st, kScriptCursorOffset);
    if (op == 0xF9u) {
        if (static_cast<i8>(ctx.step_walk(cmd[1], cmd[2])) != 0) {
            write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(cur - 1u));
            return kScriptNoFacing;
        }
        write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(cur + 2u));
        return static_cast<u8>(self[kActorDirectionOffset] & 7u);
    }
    if (op == 0xFBu || op == 0xFCu) {
        const i32 px = read_at<i16>(self, kActorPosXOffset + 2u);
        const i32 py = read_at<i16>(self, kActorPosYOffset + 2u);
        const u8 hit = (op == 0xFBu) ? ctx.set_cell_palette(px, py) : ctx.clear_cell_palette(px, py);
        if (hit != 0u) ctx.play_se(0x103);
    } else if (op == 0xFDu) {
        if (ctx.anim_step_once() == 0) {
            self[kActorOptionFlagsOffset] = static_cast<u8>(self[kActorOptionFlagsOffset] | kActorOptWaitStream);
            write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(cur - 1u));
        }
    } else if (op == 0xFEu) {
        if (*ctx.game_request != kGameRequestBattle) {
            const u16 mode = ctx.read_state();
            ctx.set_game_counter(mode);
            if (read_at<u16>(self, kActorScriptPcOffset) != mode && mode == cmd[2]) {
                ctx.play_se(static_cast<i32>(0x200u | cmd[1]));
            }
        }
        write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(cur + 2u));
    } else if (op == 0xFFu) {
        write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(cur - 1u));
    }
    return value;
}

inline u8 ops_run_motion(const ScriptOpsContext& ctx, u8* st, const u8* code, u8 value) {
    const u16 cur = read_at<u16>(st, kScriptCursorOffset);
    const u8* cmd = code + cur;
    const u8 op = cmd[0];
    if (op == 0xF0u) {
        ctx.clear_script_active();
    } else if (op == 0xF1u) {
        ctx.set_script_active();
    } else if (op == 0xF2u || op == 0xF3u || op == 0xF4u || op == 0xFAu) {
        return motion_op_move(ctx, st, cmd, op, value);
    } else if (op == 0xF5u) {
        st[kScriptFlagsOffset] = static_cast<u8>(st[kScriptFlagsOffset] & ~kScriptFlagCursorMoving);
    } else if (op == 0xF6u) {
        *ctx.scenario_step = cmd[1];
        write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(cur + 1u));
    } else if (op == 0xF7u) {
        ctx.walk_to((cmd[1] << 16) | (cmd[2] << 8), (cmd[3] << 16) | (cmd[4] << 8), cmd[5], st);
        value = cmd[6];
        if (ctx.owner == 1) st[kScriptStepsOffset] = 1u;
        write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(read_at<u16>(st, kScriptCursorOffset) + 6u));
    } else if (op == 0xF8u) {
        ctx.set_actor_mode(st, cmd[1], cmd[2], cmd[3], cmd[4]);
        write_at<u16>(st, kScriptCursorOffset, static_cast<u16>(read_at<u16>(st, kScriptCursorOffset) + 1u));
    } else {
        return motion_op_misc(ctx, st, cmd, op, value);
    }
    return value;
}

inline void screen_sprite_start(u8* self, const u8* scripts, i32 (*select_scene)(i32), void (*select_script)(i32)) {
    select_scene(0x18);
    self[kActorScaleFlagOffset] = 0u;
    self[kActorActiveFlagsOffset] = 0u;
    self[kActorMirrorOffset] = 0u;
    self[kActorDrawLayerOffset] = 2u;
    const auto sx = static_cast<i16>(read_at<i16>(self, kActorScreenXOffset) + read_at<i32>(self, kActorVelXOffset));
    const auto sy = static_cast<i16>(read_at<u16>(self, kActorScreenYOffset) - read_at<i32>(self, kActorVelYOffset));
    write_at<i16>(self, kActorScreenXOffset, sx);
    write_at<i16>(self, kActorScreenYOffset, sy);
    if (self[kActorVarsOffset + 3u] == 3u) {
        self[kActorFlagsOffset] = static_cast<u8>(self[kActorFlagsOffset] | kActorFlagSemiTrans);
        self[kActorTintFlagsOffset] = 1u;
        self[kActorTintROffset] = static_cast<u8>(-8);
        self[kActorTintGOffset] = static_cast<u8>(-8);
        self[kActorTintBOffset] = static_cast<u8>(-8);
        self[kActorTimerOffset] = 20u;
    } else {
        self[kActorTintFlagsOffset] = 0u;
        self[kActorTintROffset] = 0u;
        self[kActorTintGOffset] = 0u;
        self[kActorTintBOffset] = 0u;
        self[kActorTimerOffset] = 16u;
    }
    select_script(scripts[self[kActorVarsOffset + 3u]]);
    self[kActorModeOffset] = 1u;
}

inline void screen_sprite_fade(u8* self, void (*anim_step_loop)(), void (*add_actor)(), void (*add_grid_actor)()) {
    self[kActorTimerOffset] = static_cast<u8>(self[kActorTimerOffset] - 1u);
    if (self[kActorTimerOffset] == 0u) {
        self[kActorModeOffset] = static_cast<u8>(self[kActorModeOffset] + 1u);
        return;
    }
    self[kActorTintROffset] = static_cast<u8>(self[kActorTintROffset] - 6u);
    self[kActorTintGOffset] = static_cast<u8>(self[kActorTintGOffset] - 6u);
    self[kActorTintBOffset] = static_cast<u8>(self[kActorTintBOffset] - 6u);
    anim_step_loop();
    if (self[kActorVarsOffset + 2u] == 6u) {
        if ((self[kActorTimerOffset] & 1u) != 0u) {
            write_at<i16>(self, kActorScreenYOffset, static_cast<i16>(read_at<i16>(self, kActorScreenYOffset) + 1));
        }
        add_actor();
    } else {
        if ((self[kActorTimerOffset] & 1u) != 0u) {
            write_at<i32>(self, kActorVelYOffset, read_at<i32>(self, kActorVelYOffset) - 1);
        }
        add_grid_actor();
    }
}

} // namespace bof3::actor_world_ops
