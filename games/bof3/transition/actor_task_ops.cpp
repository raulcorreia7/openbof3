#include <bof3/actor_task_ops.hpp>

#include "session_scene_frame.h"

namespace {

constexpr bof3::u32 kScratchpadBaseAddr = 0x1F800000u;
constexpr bof3::usize kScratchSelfOffset = 0x48u;
constexpr bof3::u32 kPaletteWorkAddr = 0x80037800u;
constexpr bof3::usize kAreaCameraMotionOffsetZ = 0x04u;
constexpr bof3::usize kAreaCameraMotionRefreshCount = 0x0Bu;

extern "C" {
void* psx_host_ptr(bof3::u32 address);
bof3::i32 Area_HeightSample(bof3::i32 x, bof3::i32 y);
void Actor_StartRouteWait(void* flags);
void Actor_TurnRampStep(void* unused);

extern bof3::u8 g_SpawnedActors[];
extern bof3::u8 g_PaletteFades[];
extern bof3::u8 g_GfxPalettePending;
extern bof3::u8 g_Game[];
extern bof3::u8 g_SysThreads[];
extern bof3::u8 g_AreaCamera[];
extern bof3::u8 g_AreaCameraMotion[];
extern bof3::i32 g_CameraOrbitOrigin[];
extern bof3::i32 g_CameraOrbitStep[];
extern bof3::actor_task_ops::VoidFn g_CameraZoomPanModeHandlers[];
extern bof3::actor_task_ops::VoidFn g_CameraAnglePanModeHandlers[];
} // extern "C"

bof3::u8* get_self() noexcept {
    const auto* slot = static_cast<const bof3::u8*>(psx_host_ptr(kScratchpadBaseAddr)) + kScratchSelfOffset;
    bof3::u8* ptr = nullptr;
    std::memcpy(&ptr, slot, sizeof(ptr));
    return ptr;
}

bof3::actor_task_ops::CameraOrbitState orbit_state() noexcept {
    return bof3::actor_task_ops::CameraOrbitState{
        .area_camera = g_AreaCamera,
        .orbit_origin = g_CameraOrbitOrigin,
        .orbit_step = g_CameraOrbitStep,
        .camera_offset_z = reinterpret_cast<bof3::i16*>(g_AreaCameraMotion + kAreaCameraMotionOffsetZ),
        .refresh_count = g_AreaCameraMotion + kAreaCameraMotionRefreshCount,
        .scenario_flags = &session_scene_frame()->cursor.flags_01,
    };
}

} // namespace

extern "C" {

bof3::u8 Actor_FindFreeSpawned(void) {
    return bof3::actor_task_ops::find_free_spawned(g_SpawnedActors);
}

void Actor_Clear(void) {
    bof3::actor_task_ops::clear_self_actor(get_self());
}

void Actor_Free(bof3::u8 record_index) {
    bof3::actor_task_ops::free_spawned_actor(g_SpawnedActors, record_index);
}

void Actor_ClearAll(void) {
    bof3::actor_task_ops::clear_all_spawned(g_SpawnedActors);
}

void Actor_Create(bof3::u8* request) {
    bof3::actor_task_ops::create_spawned_actor(g_SpawnedActors, request, &Area_HeightSample);
}

void Actor_PaletteFadesApply(void) {
    auto* palette = static_cast<bof3::u16*>(psx_host_ptr(kPaletteWorkAddr));
    bof3::actor_task_ops::apply_all_palette_fades(g_PaletteFades, palette, g_GfxPalettePending);
}

void Actor_SpawnSceneActor(bof3::i8 actor_slot) {
    bof3::actor_task_ops::spawn_scene_actor(get_self(), g_SpawnedActors, g_Game, actor_slot);
}

void Actor_SpawnToss(bof3::u8 source_slot) {
    bof3::actor_task_ops::spawn_toss_actor(get_self(), g_SpawnedActors, source_slot);
}

void Area_SetXFixed(bof3::u8* entity) {
    bof3::actor_task_ops::area_set_x_fixed(get_self(), entity, g_SysThreads, &Area_HeightSample, &Actor_StartRouteWait,
                                           &Actor_TurnRampStep);
}

void Camera_PanAngleUpdate(void) {
    const bof3::u8 mode = bof3::actor_task_ops::read_at<bof3::u8>(get_self(), bof3::actor_task_ops::kActorModeOffset);
    g_CameraAnglePanModeHandlers[mode]();
    g_AreaCameraMotion[kAreaCameraMotionRefreshCount] = 2u;
}

void Camera_PanAngleStart(void) {
    bof3::actor_task_ops::camera_pan_angle_start(get_self(), orbit_state());
}

void Camera_PanAngleStep(void) {
    bof3::actor_task_ops::camera_pan_angle_step(get_self(), orbit_state());
}

void Camera_PanAngleEnd(void) {
    bof3::actor_task_ops::camera_pan_angle_end(get_self(), orbit_state());
}

void Camera_PanZoomUpdate(void) {
    const bof3::u8 mode = bof3::actor_task_ops::read_at<bof3::u8>(get_self(), bof3::actor_task_ops::kActorModeOffset);
    g_CameraZoomPanModeHandlers[mode]();
    g_AreaCameraMotion[kAreaCameraMotionRefreshCount] = 2u;
}

void Camera_PanZoomStart(void) {
    bof3::actor_task_ops::camera_pan_zoom_start(get_self(), orbit_state());
}

void Camera_PanZoomStep(void) {
    bof3::actor_task_ops::camera_pan_zoom_step(get_self(), orbit_state());
}

void Camera_PanZoomEnd(void) {
    bof3::actor_task_ops::camera_pan_zoom_end(get_self(), orbit_state());
}

} // extern "C"
