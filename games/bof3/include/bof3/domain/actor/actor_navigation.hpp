#pragma once

#include <bof3/domain/actor/actor_layout.hpp>

namespace bof3::domain::actor {

using ActorFindInRangeFn = i32 (*)(i32, i32, i32);
using ActorBlockedFn = i32 (*)(u8*);
using MoveRouteFn = void (*)(u8*, u8);
using ScriptRequestByteFn = void (*)(u8);

inline constexpr usize kTileRunStride = 0x08u;
inline constexpr usize kTileRunXOffset = 0x00u;
inline constexpr usize kTileRunYOffset = 0x01u;
inline constexpr usize kTileRunFlagsOffset = 0x02u;
inline constexpr usize kTileRunLengthOffset = 0x03u;
inline constexpr u8 kTileRunFlagVertical = 0x80u;
inline constexpr u8 kFacingUp = 1u;
inline constexpr u8 kFacingDown = 5u;
inline constexpr usize kSysThread0RequestOffset = 0x80u;

struct ExamineProbe {
    i32 x{};
    i32 y{};
    i32 limit{};
};

[[nodiscard]] constexpr i32 compute_turn_step(u8 direction, i32 target_facing) noexcept {
    const i32 target = target_facing & 0xFF;
    i32 field = direction;
    if (static_cast<u32>(field) < static_cast<u32>(target)) {
        field += 8;
    }
    const i32 facing = field & 0xFF;
    return (facing >= target + 1 && target + 4 >= facing) ? -1 : 1;
}

[[nodiscard]] inline i32 is_ahead_occupied(const u8* self, const u8* record, const FacingOffset32* facing_offsets,
                                           ActorFindInRangeFn find_actor, ActorFindInRangeFn find_party) {
    const auto route = static_cast<u8>(read_at<u8>(record, kActorDirectionOffset) & 0x07u);
    const i32 x = read_at<i32>(record, kActorPosXOffset) + facing_offsets[route].x;
    const i32 y = read_at<i32>(record, kActorPosYOffset) + facing_offsets[route].y;
    const i32 scene_flag = read_at<u8>(self, kActorVoiceFlagsRawOffset);
    if (find_actor(x, y, scene_flag) == -1) {
        return find_party(x, y, scene_flag) != -1 ? 1 : 0;
    }
    return 1;
}

inline void step_actor_turn(u8* self, u8* entity, ActorBlockedFn is_ahead_blocked, MoveRouteFn move_route) {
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
                                ScriptRequestByteFn script_request) {
    if ((area_request_flags & 0x01u) == 0u) {
        script_request(route_index);
        return;
    }
    const usize idx = static_cast<usize>(route_index) * 2u;
    script_request(route_scratch[idx]);
    write_at<u8>(self, kActorMirrorOffset, route_scratch[idx + 1u]);
}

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

[[nodiscard]] inline bool matches_tile_run(const u8* work, const u8* run, const FacingCellStep* steps,
                                           bool step_x) noexcept {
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
                return true;
            }
            if (step_x) {
                ++probe.x;
            } else {
                ++probe.y;
            }
        }
    }
    return false;
}

[[nodiscard]] inline void* find_examine_record(const u8* work, const u8* area_load,
                                               const FacingCellStep* steps) noexcept {
    auto* runs = read_at<u8*>(area_load, kAreaLoadTileRunsOffset);
    if (runs == nullptr) {
        return nullptr;
    }
    const i8 last = read_at<i8>(area_load, kAreaLoadLastRunOffset);
    if (last < 0) {
        return nullptr;
    }
    const u8 dir = read_at<u8>(work, kActorDirectionOffset);
    const bool step_x = dir == kFacingUp || dir == kFacingDown;
    for (i8 index = last; index >= 0; --index) {
        u8* run = runs + static_cast<usize>(index) * kTileRunStride;
        if (matches_tile_run(work, run, steps, step_x)) {
            return run;
        }
    }
    return nullptr;
}

[[nodiscard]] inline i8 step_actor_scroll(u8* self, const u8* entry, i16 vz_delta, u8 flags, i32 party_z_int,
                                          i32 scroll_target_x, i32 scroll_target_y, const u8* route_speed_scale,
                                          HeightSampleFn height_sample, I32Fn scroll_advance) {
    const i32 vel_z = read_at<i32>(self, kActorVelZOffset);
    write_at<i16>(self, kActorPosZIntOffset, static_cast<i16>(read_at<i16>(self, kActorPosZIntOffset) + (vel_z >> 8)));
    write_at<i32>(self, kActorVelZOffset, vel_z + vz_delta);
    scroll_advance(party_z_int);
    const auto counter = static_cast<u8>(read_at<u8>(self, kActorCounterOffset) - 1u);
    write_at<u8>(self, kActorCounterOffset, counter);
    const auto limit = static_cast<i16>(height_sample(scroll_target_x, scroll_target_y));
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
            const u8 scale = route_speed_scale[entry[4]];
            write_at<u8>(self, kActorCounterOffset, scale != 0u ? static_cast<u8>(0x10 / scale) : u8{1u});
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

[[nodiscard]] inline i8 rise_actor_to_ground(u8* self, i16 vz_delta, HeightSampleFn height_sample) {
    const i32 vel_z = read_at<i32>(self, kActorVelZOffset);
    write_at<i16>(self, kActorPosZIntOffset, static_cast<i16>(read_at<i16>(self, kActorPosZIntOffset) + (vel_z >> 8)));
    write_at<i32>(self, kActorVelZOffset, vel_z + vz_delta);
    const auto distance =
        static_cast<i16>(height_sample(read_at<i32>(self, kActorPosXOffset), read_at<i32>(self, kActorPosYOffset)));
    if (read_at<i16>(self, kActorPosZIntOffset) < distance) {
        write_at<u16>(self, kActorPosZIntOffset, static_cast<u16>(distance));
        write_at<u8>(self, kActorVarsOffset + 1u, 0u);
        return 0;
    }
    return 1;
}

inline void finish_route_timer(u8* self, u8* entity, i32 px, i32 py, HeightSampleFn height_sample,
                               PtrFn start_route_wait) {
    u8 iflags = read_at<u8>(entity, kActorInteractionFlagsOffset);
    if ((iflags & 0x80u) == 0u) {
        write_at<i16>(self, kActorPosZOffset + 2u, static_cast<i16>(height_sample(px, py)));
    }
    write_at<u16>(entity, kActorRoll90Offset, 0u);
    const u8 step = read_at<u8>(self, kActorStepOffset);
    if (static_cast<u8>(step - 1u) >= 3u) {
        return;
    }
    const auto t75 = static_cast<u8>((step & 0x03u) * 30u);
    write_at<u8>(entity, kActorTimer75Offset, t75);
    if ((t75 & 0xFEu) == 0u) {
        return;
    }
    start_route_wait(entity + kActorInteractionFlagsOffset);
    if ((read_at<u8>(self, kActorOptionFlagsOffset) & kActorOptRouteLocked) == 0u) {
        write_at<u8>(self, kActorDirectionOffset, static_cast<u8>(read_at<u8>(self, kActorDirectionOffset) & 0x07u));
        iflags = static_cast<u8>(read_at<u8>(entity, kActorInteractionFlagsOffset) | kActorInteractionMoving);
        write_at<u8>(entity, kActorInteractionFlagsOffset, iflags);
    }
    u8 ctx = kGameNone;
    if ((read_at<u8>(entity, kActorInteractionFlagsOffset) & kActorInteractionScriptRunning) == 0u) {
        ctx = read_at<u16>(self, kActorScriptPcOffset) < 8u ? 6u : 0u;
    }
    write_at<u8>(entity, kActorSelectorContextOffset, ctx);
}

inline void update_route_step(u8* self, u8* entity, const u8* sys_thread0, HeightSampleFn height_sample,
                              PtrFn start_route_wait, PtrFn turn_ramp_step) {
    u8 timer = read_at<u8>(self, kActorTimerOffset);
    if (timer != 0u) {
        const i32 px = read_at<i32>(self, kActorPosXOffset) + read_at<i32>(self, kActorVelXOffset);
        const i32 py = read_at<i32>(self, kActorPosYOffset) + read_at<i32>(self, kActorVelYOffset);
        const auto pz = static_cast<i16>(read_at<i16>(self, kActorPosZOffset + 2u) +
                                         static_cast<i16>(read_at<i32>(self, kActorVelZOffset)));
        write_at<i32>(self, kActorPosXOffset, px);
        write_at<i32>(self, kActorPosYOffset, py);
        write_at<i16>(self, kActorPosZOffset + 2u, pz);
        timer = static_cast<u8>(timer - 1u);
        write_at<u8>(self, kActorTimerOffset, timer);
        if (timer == 0u) {
            finish_route_timer(self, entity, px, py, height_sample, start_route_wait);
        }
    }
    turn_ramp_step(entity + kActorInteractionFlagsOffset);
    if (read_at<u8>(sys_thread0, kSysThread0RequestOffset) != kGameRequestMessage) {
        u8 iflags = read_at<u8>(entity, kActorInteractionFlagsOffset);
        if (read_at<u8>(self, kActorTimerOffset) <= read_at<u8>(self, kActorCounterOffset)) {
            iflags = static_cast<u8>(iflags | kActorInteractionScriptRequest);
        } else {
            iflags = static_cast<u8>(iflags & ~kActorInteractionScriptRequest);
        }
        write_at<u8>(entity, kActorInteractionFlagsOffset, iflags);
    }
}

} // namespace bof3::domain::actor
