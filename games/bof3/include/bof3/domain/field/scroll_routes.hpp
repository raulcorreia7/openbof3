#pragma once

#include <bof3/domain/field/layout.hpp>
#include <bof3/domain/state/record_io.hpp>
#include <bof3/types.hpp>

namespace bof3::domain::field {

inline constexpr u8 kSetupControlIf = 0xF0u;
inline constexpr u8 kSetupControlIfNot = 0xF1u;
inline constexpr u8 kSetupControlIfChain = 0xF4u;
inline constexpr u8 kSetupControlSetScenarioIdByte = 0xF9u;
inline constexpr u8 kSetupControlSetScenarioId = 0xFAu;

using ThreadWaitFn = void (*)(i32 frames);
using RunFrameFn = void (*)(void);
using SetupBranchFn = u8* (*)(u8* script);
using ReadScenarioIdFn = const i8* (*)(void);
using HeightSampleFn = i16 (*)(i32 x, i32 y);
using ScrollAdvanceFn = void (*)(i16 height);
using ClearMemberStateFn = void (*)(void* flags);

inline void scroll_advance(const u8* map_bundle, u8* area_camera, i16* tile_remainder_y, u8* camera_motion,
                           i16 height) noexcept {
    const u16 scroll_mode = state::read_at<u16>(map_bundle, kMapBundleScrollOffset);
    const i32 prev_height = state::read_at<i32>(area_camera, kCameraHeightOffset);
    if (scroll_mode == 0u) {
        const i32 delta = (static_cast<i32>(height) - prev_height) * 2;
        *tile_remainder_y = static_cast<i16>(static_cast<i32>(*tile_remainder_y) - delta);
    }
    state::write_at<i32>(area_camera, kCameraHeightOffset, static_cast<i32>(height));
    camera_motion[kCameraMotionRefreshCountOffset] = 2u;
}

inline void wait_window_effect(u32 wait_steps, const u8* sys_threads, ThreadWaitFn thread_wait, RunFrameFn run_frame) {
    const u8 force_update = static_cast<u8>(wait_steps);
    for (;;) {
        thread_wait(1);
        if (state::read_at<u16>(sys_threads, kSysThreadWindowEffectOffset) == 0u && force_update == 0u) {
            thread_wait(1);
            break;
        }
        run_frame();
        if (state::read_at<u16>(sys_threads, kSysThreadWindowEffectOffset) == 0u) {
            break;
        }
    }
}

[[nodiscard]] inline u8* run_setup_branch(u8* script, u16* script_scenario_id, SetupBranchFn run_if,
                                          SetupBranchFn run_if_not, SetupBranchFn run_if_chain,
                                          ReadScenarioIdFn read_scenario_id) {
    switch (script[0]) {
    case kSetupControlIf:
        return run_if(script + 1);
    case kSetupControlIfNot:
        return run_if_not(script + 1);
    case kSetupControlIfChain:
        return run_if_chain(script + 1);
    case kSetupControlSetScenarioIdByte:
        *script_scenario_id = static_cast<u16>(script[1]);
        return script + 2;
    case kSetupControlSetScenarioId: {
        const i8 scenario_id = *read_scenario_id();
        *script_scenario_id = static_cast<u16>(static_cast<i16>(scenario_id));
        return script + 1;
    }
    default:
        return script;
    }
}

inline void height_sync_scroll(const u8* camera_motion, const u8* game, u8* sys_threads,
                               ScrollAdvanceFn advance_scroll) {
    if (camera_motion[kCameraMotionMovingOffset] != 0u) {
        return;
    }
    const u8* current = state::read_at<u8*>(game, kGameCurrentActorOffset);
    advance_scroll(state::read_at<i16>(current, kActorPosZIntOffset));
    sys_threads[kSysThreadRequestOffset] = 0u;
}

inline void scroll_init_route(const u8* selector, u8* scroll_actor, void (*start_route)(u8)) {
    scroll_actor[kScrollVar3Offset] = static_cast<u8>(selector[0] >> 4);
    start_route(selector[1]);
}

inline void set_entity_callback(const u8* selector, u8* current_actor) noexcept {
    if (selector[1] != 0u) {
        current_actor[kActorCallbackIndexOffset] = selector[3];
        return;
    }
    const u16 message_id = static_cast<u16>(selector[3] | (static_cast<u16>(selector[2]) << 8));
    state::write_at<u16>(current_actor, kActorMessageIdOffset, message_id);
}

inline void set_facing_offset_x(u8 route_index, u8* scroll_actor, u8* area_camera, u8* camera_motion,
                                const u8* route_speed_scale, const FacingOffset* facing_offsets,
                                HeightSampleFn height_sample) {
    const i16 base_speed = (route_index == 2u || route_index == 6u) ? 4 : 8;
    const u8 move_mode = scroll_actor[kScrollMoveModeOffset];
    const i32 speed_mul = static_cast<i32>(route_speed_scale[move_mode]);
    const i16 step = static_cast<i16>(base_speed * speed_mul);
    const i32 scale = 0x80 / static_cast<i32>(step);
    state::write_at<i16>(camera_motion, kCameraMotionSpeedOffset, step);

    const i32 steps = static_cast<i32>(scroll_actor[kScrollStepsOffset]);
    const i32 x = state::read_at<i32>(scroll_actor, kScrollPosXOffset) +
                  facing_offsets[route_index].x * speed_mul * scale * steps;
    state::write_at<i32>(scroll_actor, kScrollPosXOffset, x);

    const i32 y = state::read_at<i32>(scroll_actor, kScrollPosYOffset) +
                  facing_offsets[route_index].y * speed_mul * scale * steps;
    state::write_at<i32>(area_camera, kCameraScrollXOffset, x);
    state::write_at<i32>(scroll_actor, kScrollPosYOffset, y);
    state::write_at<i32>(area_camera, kCameraScrollYOffset, y);

    const i32 height_delta = static_cast<i32>(height_sample(x, y)) -
                             static_cast<i32>(state::read_at<i16>(scroll_actor, kScrollPosZIntOffset));
    const i32 divisor = (0x80 / static_cast<i32>(state::read_at<i16>(camera_motion, kCameraMotionSpeedOffset))) * steps;
    state::write_at<i32>(scroll_actor, kScrollVelZOffset, (height_delta << 16) / divisor);
    state::write_at<i16>(camera_motion, kCameraMotionHeightDeltaOffset, 0);
}

inline void scroll_start_route(u8 route_index, u8* scroll_actor, const u8* area_camera,
                               ClearMemberStateFn clear_member_state, HeightSampleFn height_sample,
                               ScrollAdvanceFn advance_scroll) {
    clear_member_state(scroll_actor + kScrollScriptFlagsOffset);
    const i32 first = state::read_at<i32>(area_camera, kCameraScrollXOffset);
    scroll_actor[kScrollMoveModeOffset] = 3u;
    scroll_actor[kScrollScriptIndexOffset] = route_index;
    scroll_actor[kScrollScriptDirOffset] = static_cast<u8>(scroll_actor[kScrollScriptDirOffset] | 0x80u);

    const i32 target_x = state::read_at<i32>(area_camera, kCameraScrollXOffset);
    const i32 target_y = state::read_at<i32>(area_camera, kCameraScrollYOffset);
    state::write_at<i32>(scroll_actor, kScrollPosXOffset, target_x);
    state::write_at<i32>(scroll_actor, kScrollPosYOffset, target_y);

    const i16 dist = height_sample(first, target_y);
    state::write_at<i16>(scroll_actor, kScrollPosZIntOffset, dist);
    advance_scroll(dist);
    scroll_actor[kScrollModeOffset] = 1u;
    scroll_actor[kScrollStepOffset] = 0u;
    scroll_actor[kScrollVar0Offset] = 0u;
}

} // namespace bof3::domain::field
