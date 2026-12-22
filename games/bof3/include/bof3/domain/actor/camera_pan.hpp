#pragma once

#include <bof3/domain/actor/actor_layout.hpp>
#include <bof3/domain/actor/actor_pool.hpp>

#include <algorithm>

namespace bof3::domain::actor {

inline constexpr usize kAreaCameraAngleVxOffset = 0x00u;
inline constexpr usize kAreaCameraAngleVyOffset = 0x02u;
inline constexpr usize kAreaCameraAngleVzOffset = 0x04u;
inline constexpr u8 kCameraAnglePanModeStep = 1u;
inline constexpr u8 kCameraAnglePanModeEnd = 2u;
inline constexpr u8 kScenarioStateCameraMoving = 0x20u;

struct CameraOrbitState {
    u8* area_camera = nullptr;
    i32* orbit_origin = nullptr;
    i32* orbit_step = nullptr;
    i16* camera_offset_z = nullptr;
    u8* refresh_count = nullptr;
    u8* scenario_flags = nullptr;
};

inline void start_camera_pan_angle(u8* self, const CameraOrbitState& cam) noexcept {
    const i32 sx = read_at<i16>(cam.area_camera, kAreaCameraAngleVxOffset);
    const i32 sy = read_at<i16>(cam.area_camera, kAreaCameraAngleVyOffset);
    const i32 sz = read_at<i16>(cam.area_camera, kAreaCameraAngleVzOffset);
    const i32 timer = read_at<u8>(self, kActorTimerOffset);
    cam.orbit_origin[0] = sx << 16;
    cam.orbit_origin[1] = sy << 16;
    cam.orbit_origin[2] = sz << 16;
    if (timer > 0) {
        cam.orbit_step[0] = ((read_at<i32>(self, kActorAngleXOffset) - sx) << 16) / timer;
        cam.orbit_step[1] = ((read_at<i32>(self, kActorAngleYOffset) - sy) << 16) / timer;
        cam.orbit_step[2] = ((read_at<i32>(self, kActorAngleZOffset) - sz) << 16) / timer;
    } else {
        cam.orbit_step[0] = 0;
        cam.orbit_step[1] = 0;
        cam.orbit_step[2] = 0;
    }
    *cam.refresh_count = static_cast<u8>(timer);
    *cam.scenario_flags = static_cast<u8>(*cam.scenario_flags | kScenarioStateCameraMoving);
    write_at<u8>(self, kActorModeOffset, kCameraAnglePanModeStep);
}

inline void step_camera_pan_angle(u8* self, const CameraOrbitState& cam) noexcept {
    const u8 timer = read_at<u8>(self, kActorTimerOffset);
    if (timer == 0u) {
        write_at<u8>(self, kActorModeOffset, kCameraAnglePanModeEnd);
        return;
    }
    cam.orbit_origin[0] += cam.orbit_step[0];
    cam.orbit_origin[1] += cam.orbit_step[1];
    cam.orbit_origin[2] += cam.orbit_step[2];
    write_at<i16>(cam.area_camera, kAreaCameraAngleVxOffset, static_cast<i16>(cam.orbit_origin[0] >> 16));
    write_at<i16>(cam.area_camera, kAreaCameraAngleVyOffset, static_cast<i16>(cam.orbit_origin[1] >> 16));
    write_at<i16>(cam.area_camera, kAreaCameraAngleVzOffset, static_cast<i16>(cam.orbit_origin[2] >> 16));
    write_at<u8>(self, kActorTimerOffset, static_cast<u8>(timer - 1u));
}

inline void end_camera_pan_angle(u8* self, const CameraOrbitState& cam) noexcept {
    write_at<i16>(cam.area_camera, kAreaCameraAngleVxOffset, static_cast<i16>(read_at<i32>(self, kActorAngleXOffset)));
    write_at<i16>(cam.area_camera, kAreaCameraAngleVyOffset, static_cast<i16>(read_at<i32>(self, kActorAngleYOffset)));
    write_at<i16>(cam.area_camera, kAreaCameraAngleVzOffset, static_cast<i16>(read_at<i32>(self, kActorAngleZOffset)));
    *cam.scenario_flags = static_cast<u8>(*cam.scenario_flags & ~kScenarioStateCameraMoving);
    clear_self_actor(self);
}

inline void start_camera_pan_zoom(u8* self, const CameraOrbitState& cam) noexcept {
    start_camera_pan_angle(self, cam);
    const i32 target = read_at<i32>(self, kActorVelXOffset);
    const i32 timer = read_at<u8>(self, kActorTimerOffset);
    write_at<i32>(self, kActorVelYOffset, timer > 0 ? ((target - *cam.camera_offset_z) << 16) / timer : 0);
}

inline void step_camera_pan_zoom(u8* self, const CameraOrbitState& cam) noexcept {
    step_camera_pan_angle(self, cam);
    const i32 step = read_at<i32>(self, kActorVelYOffset);
    const i32 target = read_at<i32>(self, kActorVelXOffset);
    const i32 pos = (static_cast<i32>(*cam.camera_offset_z) << 16) + step;
    i32 next = pos >> 16;
    if (step < 0) {
        next = std::max(next, target);
    } else if (next > target) {
        next = target;
    }
    *cam.camera_offset_z = static_cast<i16>(next);
}

inline void end_camera_pan_zoom(u8* self, const CameraOrbitState& cam) noexcept {
    *cam.camera_offset_z = static_cast<i16>(read_at<i32>(self, kActorVelXOffset));
    end_camera_pan_angle(self, cam);
}

} // namespace bof3::domain::actor
