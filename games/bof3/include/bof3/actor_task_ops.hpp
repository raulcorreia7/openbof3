#pragma once

#include <bof3/types.hpp>

#include <algorithm>
#include <array>
#include <cstring>

namespace bof3::actor_task_ops {

// Verified LP64 offsets for Actor, SpawnedActor, PaletteFade, PaletteOwner, AreaCamera, and AreaCameraMotion.
inline constexpr usize kActorFlagsOffset = 0x00u;
inline constexpr usize kActorModeOffset = 0x01u;
inline constexpr usize kActorStepOffset = 0x02u;
inline constexpr usize kActorVars0Offset = 0x03u;
inline constexpr usize kActorVars1Offset = 0x04u;
inline constexpr usize kActorOptionFlagsOffset = 0x07u;
inline constexpr usize kActorDirectionOffset = 0x08u;
inline constexpr usize kActorTimerOffset = 0x09u;
inline constexpr usize kActorCounterOffset = 0x0Au;
inline constexpr usize kActorParamOffset = 0x0Bu;
inline constexpr usize kActorVelXOffset = 0x0Cu;
inline constexpr usize kActorVelYOffset = 0x10u;
inline constexpr usize kActorVelZOffset = 0x14u;
inline constexpr usize kActorScreenYOffset = 0x30u;
inline constexpr usize kActorPosXOffset = 0x34u;
inline constexpr usize kActorPosYOffset = 0x38u;
inline constexpr usize kActorPosZOffset = 0x3Cu;
inline constexpr usize kActorScriptPcOffset = 0x68u;
inline constexpr usize kActorAngleXOffset = 0x74u;
inline constexpr usize kActorAngleYOffset = 0x78u;
inline constexpr usize kActorAngleZOffset = 0x7Cu;
inline constexpr usize kActorInteractionFlagsOffset = 0x84u;
inline constexpr usize kActorTimer75Offset = 0x85u;
inline constexpr usize kActorRoll90Offset = 0xA0u;
inline constexpr usize kActorSelectorContextOffset = 0xA5u;

inline constexpr usize kSpawnedActorStride = 0x88u;
inline constexpr usize kSpawnedSlotCount = 20u;
inline constexpr usize kSpawnedFlagsOffset = 0x00u;
inline constexpr usize kSpawnedModeOffset = 0x01u;
inline constexpr usize kSpawnedStepOffset = 0x02u;
inline constexpr usize kSpawnedSubStepOffset = 0x03u;
inline constexpr usize kSpawnedSlotIndexOffset = 0x04u;
inline constexpr usize kSpawnedTypeOffset = 0x05u;
inline constexpr usize kSpawnedAreaSlotOffset = 0x06u;
inline constexpr usize kSpawnedLinkOffset = 0x0Bu;
inline constexpr usize kSpawnedVxOffset = 0x0Cu;
inline constexpr usize kSpawnedSelectionOffset = 0x10u;
inline constexpr usize kSpawnedPosXOffset = 0x34u;
inline constexpr usize kSpawnedPosYOffset = 0x38u;
inline constexpr usize kSpawnedPosZOffset = 0x3Cu;

inline constexpr usize kPaletteFadeStride = 0x10u;
inline constexpr usize kPaletteFadeCount = 32u;
inline constexpr usize kPaletteFadeFlagsOffset = 0x00u;
inline constexpr usize kPaletteFadeSavedByteOffset = 0x01u;
inline constexpr usize kPaletteFadeOffsetROffset = 0x02u;
inline constexpr usize kPaletteFadeOffsetGOffset = 0x03u;
inline constexpr usize kPaletteFadeOffsetBOffset = 0x04u;
inline constexpr usize kPaletteFadeTableIndexOffset = 0x05u;
inline constexpr usize kPaletteFadeCellIndexOffset = 0x06u;
inline constexpr usize kPaletteFadeTargetOffset = 0x08u;
inline constexpr usize kPaletteOwnerFlagsOffset = 0x24u;
inline constexpr usize kPaletteOwnerSavedByteOffset = 0x27u;
inline constexpr u8 kPaletteFadeActive = 0x01u;

inline constexpr std::array<u8, 8> kPaletteFadeCounts = {0x01u, 0x10u, 0x02u, 0x04u, 0x08u, 0x00u, 0x00u, 0x00u};
inline constexpr std::array<u8, 8> kPaletteFadeDivisors = {0x10u, 0x01u, 0x08u, 0x04u, 0x02u, 0x00u, 0x00u, 0x00u};
inline constexpr std::array<u8, 8> kPaletteFadeScales = {0x10u, 0x00u, 0x20u, 0x40u, 0x80u, 0x00u, 0x00u, 0x00u};

inline constexpr usize kGameMember0ScreenYOffset = 0x30u;
inline constexpr usize kAreaCameraAngleVxOffset = 0x00u;
inline constexpr usize kAreaCameraAngleVyOffset = 0x02u;
inline constexpr usize kAreaCameraAngleVzOffset = 0x04u;
inline constexpr usize kSysThread0RequestOffset = 0x80u;

inline constexpr u8 kActorFlagInUse = 0x01u;
inline constexpr u8 kActorOptRouteLocked = 0x08u;
inline constexpr u8 kActorInteractionMoving = 0x08u;
inline constexpr u8 kActorInteractionScriptRequest = 0x10u;
inline constexpr u8 kActorInteractionScriptRunning = 0x40u;
inline constexpr u8 kGameRequestMessage = 2u;
inline constexpr u8 kCameraAnglePanModeStep = 1u;
inline constexpr u8 kCameraAnglePanModeEnd = 2u;
inline constexpr u8 kScenarioStateCameraMoving = 0x20u;

using VoidFn = void (*)();
using PtrFn = void (*)(void*);
using HeightSampleFn = i32 (*)(i32, i32);

template <class T> [[nodiscard]] inline T read_at(const u8* base, usize offset) noexcept {
    T value{};
    std::memcpy(static_cast<void*>(&value), base + offset, sizeof(value));
    return value;
}

template <class T> inline void write_at(u8* base, usize offset, T value) noexcept {
    std::memcpy(base + offset, static_cast<const void*>(&value), sizeof(value));
}

[[nodiscard]] inline u8* spawned_ptr(u8* base, usize index) noexcept {
    return base + index * kSpawnedActorStride;
}

[[nodiscard]] inline u8 find_free_spawned(const u8* spawned) noexcept {
    for (u8 i = 0u; i < kSpawnedSlotCount; ++i) {
        if (read_at<u8>(spawned + static_cast<usize>(i) * kSpawnedActorStride, kSpawnedFlagsOffset) == 0u) {
            return i;
        }
    }
    return 0xFFu;
}

inline void clear_self_actor(u8* self) noexcept {
    write_at<u8>(self, kActorFlagsOffset, 0u);
    write_at<u8>(self, kActorModeOffset, 0u);
    write_at<u8>(self, kActorStepOffset, 0u);
    write_at<u8>(self, kActorVars0Offset, 0u);
    write_at<u8>(self, kActorVars1Offset, 0u);
}

inline void free_spawned_actor(u8* spawned, u8 record_index) noexcept {
    u8* slot = spawned_ptr(spawned, record_index);
    write_at<u8>(slot, kSpawnedFlagsOffset, 0u);
    write_at<u8>(slot, kSpawnedModeOffset, 0u);
    write_at<u8>(slot, kSpawnedStepOffset, 0u);
    write_at<u8>(slot, kSpawnedSubStepOffset, 0u);
    write_at<u8>(slot, kSpawnedSlotIndexOffset, 0u);
}

inline void clear_all_spawned(u8* spawned) noexcept {
    for (u8 i = 0u; i < kSpawnedSlotCount; ++i) {
        free_spawned_actor(spawned, i);
    }
}

inline void create_spawned_actor(u8* spawned, const u8* request, HeightSampleFn height_sample) {
    const u8 slot_idx = find_free_spawned(spawned);
    if (slot_idx == 0xFFu) return;
    u8* slot = spawned_ptr(spawned, slot_idx);
    const i32 pos_x = (static_cast<i32>(request[3]) << 16) | (request[2] != 0u ? 0x8000 : 0);
    const i32 pos_y = (static_cast<i32>(request[5]) << 16) | (request[4] != 0u ? 0x8000 : 0);
    write_at<u8>(slot, kSpawnedFlagsOffset, kActorFlagInUse);
    write_at<u8>(slot, kSpawnedTypeOffset, request[1]);
    write_at<i32>(slot, kSpawnedPosXOffset, pos_x);
    write_at<i32>(slot, kSpawnedPosYOffset, pos_y);
    write_at<i16>(slot, kSpawnedPosZOffset + 2u, static_cast<i16>(height_sample(pos_x, pos_y)));
    write_at<u8>(slot, kSpawnedLinkOffset, request[6]);
}

[[nodiscard]] inline u8 clamp_channel(i32 value) noexcept {
    if (value < 0) return 0u;
    if (value >= 0x20) return 0x1Fu;
    return static_cast<u8>(value);
}

inline void apply_single_palette_fade(u8* fade, u16* palette_work) noexcept {
    const u8 flags = read_at<u8>(fade, kPaletteFadeFlagsOffset);
    if ((flags & kPaletteFadeActive) == 0u) return;
    const u8 table_index = read_at<u8>(fade, kPaletteFadeTableIndexOffset);
    const u8 divisor = kPaletteFadeDivisors[table_index];
    const u8 saved = read_at<u8>(fade, kPaletteFadeSavedByteOffset);
    const u8 cell = read_at<u8>(fade, kPaletteFadeCellIndexOffset);
    const u8 scale = kPaletteFadeScales[table_index];
    const usize src_bank = saved / divisor;
    const usize dst_bank = cell / divisor;
    const auto src_cell = static_cast<usize>(scale * static_cast<u8>(saved % divisor));
    const auto dst_cell = static_cast<usize>(scale * static_cast<u8>(cell % divisor));
    const u16 count = static_cast<u16>(kPaletteFadeCounts[table_index] << 4);
    const i8 off_r = read_at<i8>(fade, kPaletteFadeOffsetROffset);
    const i8 off_g = read_at<i8>(fade, kPaletteFadeOffsetGOffset);
    const i8 off_b = read_at<i8>(fade, kPaletteFadeOffsetBOffset);

    const u16* src = palette_work + src_bank * 256u;
    u16* dst = palette_work + dst_bank * 256u;
    for (u16 j = 0u; j < count; ++j) {
        if (j == 0u) {
            dst[dst_cell] = 0u;
            continue;
        }
        const u16 color = src[src_cell + j];
        const u16 high = (flags & 0x02u) != 0u ? 1u : static_cast<u16>(color >> 15);
        const u16 r = clamp_channel(static_cast<i32>(color & 0x1Fu) + off_r);
        const u16 g = clamp_channel(static_cast<i32>((color >> 5) & 0x1Fu) + off_g);
        const u16 b = clamp_channel(static_cast<i32>((color >> 10) & 0x1Fu) + off_b);
        dst[dst_cell + j] = static_cast<u16>(r | (high << 15) | (b << 10) | (g << 5));
    }

    if ((flags & 0x40u) != 0u) {
        write_at<u8>(fade, kPaletteFadeFlagsOffset, static_cast<u8>(flags & ~0x40u));
        u8* target = read_at<u8*>(fade, kPaletteFadeTargetOffset);
        write_at<u8>(target, kPaletteOwnerSavedByteOffset, cell);
        if ((flags & 0x80u) != 0u) {
            const u8 tflags = read_at<u8>(target, kPaletteOwnerFlagsOffset);
            write_at<u8>(target, kPaletteOwnerFlagsOffset, static_cast<u8>(tflags | 0x04u));
        }
    }
}

inline void apply_all_palette_fades(u8* fades, u16* palette_work, u8& palette_pending) noexcept {
    for (usize i = 0u; i < kPaletteFadeCount; ++i) {
        u8* fade = fades + i * kPaletteFadeStride;
        if ((read_at<u8>(fade, kPaletteFadeFlagsOffset) & kPaletteFadeActive) != 0u) {
            apply_single_palette_fade(fade, palette_work);
            palette_pending = 1u;
        }
    }
}

[[nodiscard]] inline i8 scale_screen_y_offset(const u8* self, const u8* game_state) noexcept {
    const u8 self_y = read_at<u8>(self, kActorScreenYOffset);
    const u8 lead_y = read_at<u8>(game_state, kGameMember0ScreenYOffset);
    const i8 unit = static_cast<i8>(static_cast<i8>(self_y - lead_y) / 28);
    return unit < 0 ? static_cast<i8>(unit << 2) : unit;
}

inline void spawn_scene_actor(u8* self, u8* spawned, const u8* game_state, i8 actor_slot) noexcept {
    const u8 free_slot = find_free_spawned(spawned);
    write_at<u8>(self, kActorParamOffset, free_slot);
    if (free_slot == 0xFFu) return;
    u8* slot = spawned_ptr(spawned, free_slot);
    write_at<u8>(slot, kSpawnedFlagsOffset, kActorFlagInUse);
    write_at<u8>(slot, kSpawnedTypeOffset, 0x19u);
    write_at<i8>(slot, kSpawnedAreaSlotOffset, actor_slot);
    write_at<i32>(slot, kSpawnedVxOffset, 0);
    write_at<i32>(slot, kSpawnedSelectionOffset, static_cast<i32>(scale_screen_y_offset(self, game_state)) + 0x28);
    write_at<i32>(slot, kSpawnedPosXOffset, read_at<i32>(self, kActorPosXOffset));
    write_at<i32>(slot, kSpawnedPosYOffset, read_at<i32>(self, kActorPosYOffset));
    write_at<i32>(slot, kSpawnedPosZOffset, read_at<i32>(self, kActorPosZOffset));
}

inline void spawn_toss_actor(u8* self, u8* spawned, u8 source_slot) noexcept {
    const u8 free_slot = find_free_spawned(spawned);
    write_at<u8>(self, kActorParamOffset, free_slot);
    if (free_slot == 0xFFu) return;
    u8* slot = spawned_ptr(spawned, free_slot);
    write_at<u8>(slot, kSpawnedFlagsOffset, kActorFlagInUse);
    write_at<u8>(slot, kSpawnedTypeOffset, 0x32u);
    write_at<u8>(slot, kSpawnedAreaSlotOffset, source_slot);
}

inline void area_set_x_fixed(u8* self, u8* entity, const u8* sys_thread0, HeightSampleFn height_sample,
                             PtrFn start_route_wait, PtrFn turn_ramp_step) {
    u8 timer = read_at<u8>(self, kActorTimerOffset);
    if (timer != 0u) {
        const i32 px = read_at<i32>(self, kActorPosXOffset) + read_at<i32>(self, kActorVelXOffset);
        const i32 py = read_at<i32>(self, kActorPosYOffset) + read_at<i32>(self, kActorVelYOffset);
        const i16 pz = static_cast<i16>(read_at<i16>(self, kActorPosZOffset + 2u) +
                                        static_cast<i16>(read_at<i32>(self, kActorVelZOffset)));
        write_at<i32>(self, kActorPosXOffset, px);
        write_at<i32>(self, kActorPosYOffset, py);
        write_at<i16>(self, kActorPosZOffset + 2u, pz);
        timer = static_cast<u8>(timer - 1u);
        write_at<u8>(self, kActorTimerOffset, timer);
        if (timer == 0u) {
            u8 iflags = read_at<u8>(entity, kActorInteractionFlagsOffset);
            if ((iflags & 0x80u) == 0u) {
                write_at<i16>(self, kActorPosZOffset + 2u, static_cast<i16>(height_sample(px, py)));
            }
            write_at<u16>(entity, kActorRoll90Offset, 0u);
            const u8 step = read_at<u8>(self, kActorStepOffset);
            if (static_cast<u8>(step - 1u) < 3u) {
                const u8 t75 = static_cast<u8>((step & 0x03u) * 30u);
                write_at<u8>(entity, kActorTimer75Offset, t75);
                if ((t75 & 0xFEu) != 0u) {
                    start_route_wait(entity + kActorInteractionFlagsOffset);
                    if ((read_at<u8>(self, kActorOptionFlagsOffset) & kActorOptRouteLocked) == 0u) {
                        write_at<u8>(self, kActorDirectionOffset,
                                     static_cast<u8>(read_at<u8>(self, kActorDirectionOffset) & 0x07u));
                        iflags = static_cast<u8>(read_at<u8>(entity, kActorInteractionFlagsOffset) |
                                                 kActorInteractionMoving);
                        write_at<u8>(entity, kActorInteractionFlagsOffset, iflags);
                    }
                    u8 ctx = 0xFFu;
                    if ((read_at<u8>(entity, kActorInteractionFlagsOffset) & kActorInteractionScriptRunning) == 0u) {
                        ctx = read_at<u16>(self, kActorScriptPcOffset) < 8u ? 6u : 0u;
                    }
                    write_at<u8>(entity, kActorSelectorContextOffset, ctx);
                }
            }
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

struct CameraOrbitState {
    u8* area_camera;
    i32* orbit_origin;
    i32* orbit_step;
    i16* camera_offset_z;
    u8* refresh_count;
    u8* scenario_flags;
};

inline void camera_pan_angle_start(u8* self, const CameraOrbitState& cam) noexcept {
    const i32 sx = read_at<i16>(cam.area_camera, kAreaCameraAngleVxOffset);
    const i32 sy = read_at<i16>(cam.area_camera, kAreaCameraAngleVyOffset);
    const i32 sz = read_at<i16>(cam.area_camera, kAreaCameraAngleVzOffset);
    const i32 timer = read_at<u8>(self, kActorTimerOffset);
    cam.orbit_origin[0] = sx << 16;
    cam.orbit_origin[1] = sy << 16;
    cam.orbit_origin[2] = sz << 16;
    cam.orbit_step[0] = ((read_at<i32>(self, kActorAngleXOffset) - sx) << 16) / timer;
    cam.orbit_step[1] = ((read_at<i32>(self, kActorAngleYOffset) - sy) << 16) / timer;
    cam.orbit_step[2] = ((read_at<i32>(self, kActorAngleZOffset) - sz) << 16) / timer;
    *cam.refresh_count = static_cast<u8>(timer);
    *cam.scenario_flags = static_cast<u8>(*cam.scenario_flags | kScenarioStateCameraMoving);
    write_at<u8>(self, kActorModeOffset, kCameraAnglePanModeStep);
}

inline void camera_pan_angle_step(u8* self, const CameraOrbitState& cam) noexcept {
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

inline void camera_pan_angle_end(u8* self, const CameraOrbitState& cam) noexcept {
    write_at<i16>(cam.area_camera, kAreaCameraAngleVxOffset, static_cast<i16>(read_at<i32>(self, kActorAngleXOffset)));
    write_at<i16>(cam.area_camera, kAreaCameraAngleVyOffset, static_cast<i16>(read_at<i32>(self, kActorAngleYOffset)));
    write_at<i16>(cam.area_camera, kAreaCameraAngleVzOffset, static_cast<i16>(read_at<i32>(self, kActorAngleZOffset)));
    *cam.scenario_flags = static_cast<u8>(*cam.scenario_flags & ~kScenarioStateCameraMoving);
    clear_self_actor(self);
}

inline void camera_pan_zoom_start(u8* self, const CameraOrbitState& cam) noexcept {
    camera_pan_angle_start(self, cam);
    const i32 target = read_at<i32>(self, kActorVelXOffset);
    const i32 timer = read_at<u8>(self, kActorTimerOffset);
    write_at<i32>(self, kActorVelYOffset, ((target - *cam.camera_offset_z) << 16) / timer);
}

inline void camera_pan_zoom_step(u8* self, const CameraOrbitState& cam) noexcept {
    camera_pan_angle_step(self, cam);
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

inline void camera_pan_zoom_end(u8* self, const CameraOrbitState& cam) noexcept {
    *cam.camera_offset_z = static_cast<i16>(read_at<i32>(self, kActorVelXOffset));
    camera_pan_angle_end(self, cam);
}

} // namespace bof3::actor_task_ops
