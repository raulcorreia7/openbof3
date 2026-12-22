#include <bof3/area_map_ops.hpp>

extern "C" {

void* psx_host_ptr(bof3::u32 address);
void Area_CellReleasePrims(void* cell);
void Area_CellGet(bof3::i32 row, bof3::i32 col, void* cell);
void SYS_ThreadWait(bof3::i32 frames);
void Area_RunFrame(void);
bof3::u8* Area_RunSetupIf(bof3::u8* script);
bof3::u8* Area_RunSetupIfNot(bof3::u8* script);
bof3::u8* Area_RunSetupIfChain(bof3::u8* script);
const bof3::i8* session_scene_frame(void);
bof3::i16 Area_HeightSample(bof3::i32 x, bof3::i32 y);
void Scene_ClearMemberState(void* flags);
bof3::i32 RotTransPers(bof3::area_map::SVector* input, bof3::i32* sxy, bof3::i32* p, bof3::i32* flag);

extern bof3::u8 g_AreaMap[];
extern bof3::u8 g_AreaCells[];
extern bof3::u8 g_AreaCamera[];
extern bof3::i16 g_AreaTileRemainderY;
extern bof3::u8 g_AreaCameraMotion[];
extern bof3::u8 g_AreaCellPacketLists[];
extern bof3::u8 g_GfxBufferIndex;
extern bof3::u32 g_AreaCellPackets[];
extern bof3::u8 g_AreaCellPacketCount;
extern bof3::u8 g_SysThreads[];
extern bof3::u16 g_ScriptScenarioId;
extern bof3::u8 g_Game[];
extern bof3::u8 g_ScrollActor[];
extern bof3::u8* g_CurrentActor;
extern bof3::u8 g_RouteSpeedScale[];
extern bof3::area_map::FacingOffset g_FacingOffsets[];
extern bof3::u8 g_AreaCameraBias[];
extern bof3::u8 g_CameraOrbitAngle[];
extern bof3::i32 g_CameraAngleStepFrames;
extern bof3::u8 g_CameraOrbitOrigin[];
extern bof3::u8 g_CameraOrbitStep[];

} // extern "C"

namespace {

bof3::u8* get_scratchpad() {
    return static_cast<bof3::u8*>(psx_host_ptr(bof3::area_map::kScratchpadBaseAddr));
}

const bof3::u8* get_map_bundle() {
    return static_cast<const bof3::u8*>(psx_host_ptr(bof3::area_map::kAreaMapBundleAddr));
}

} // namespace

extern "C" {

bof3::i32 Area_CellGetCode(bof3::i32 x, bof3::i32 y) {
    return bof3::area_map::cell_get_code(g_AreaMap, get_map_bundle(), x, y);
}

void Area_ScrollAdvance(bof3::i16 height) {
    bof3::area_map::scroll_advance(get_map_bundle(), g_AreaCamera, &g_AreaTileRemainderY, g_AreaCameraMotion, height);
}

void Area_CellResetPacketLists(void) {
    bof3::area_map::cell_reset_packet_lists(g_AreaCellPacketLists, g_GfxBufferIndex);
}

void Area_CellSortPackets(void) {
    bof3::area_map::cell_sort_packets(g_AreaCellPackets, g_AreaCellPacketCount, &get_scratchpad);
}

void Area_WaitWindowEffect(bof3::u32 wait_steps) {
    bof3::area_map::wait_window_effect(wait_steps, g_SysThreads, &SYS_ThreadWait, &Area_RunFrame);
}

bof3::u8* Area_RunSetupBranch(bof3::u8* script) {
    return bof3::area_map::run_setup_branch(script, &g_ScriptScenarioId, &Area_RunSetupIf, &Area_RunSetupIfNot,
                                            &Area_RunSetupIfChain, &session_scene_frame);
}

void Area_CellLoadColumnNext(void) {
    bof3::area_map::cell_load_column_next(g_AreaMap, g_AreaCells, &Area_CellReleasePrims, &Area_CellGet);
}

void Area_CellLoadColumnPrev(void) {
    bof3::area_map::cell_load_column_prev(g_AreaMap, g_AreaCells, &Area_CellReleasePrims, &Area_CellGet);
}

void Area_CellLoadRowsNext(void) {
    bof3::area_map::cell_load_rows_next(g_AreaMap, g_AreaCells, &Area_CellReleasePrims, &Area_CellGet);
}

void Area_CellLoadRowsPrev(void) {
    bof3::area_map::cell_load_rows_prev(g_AreaMap, g_AreaCells, &Area_CellReleasePrims, &Area_CellGet);
}

void Area_HeightSyncScroll(void) {
    bof3::area_map::height_sync_scroll(g_AreaCameraMotion, g_Game, g_SysThreads, &Area_ScrollAdvance);
}

bof3::u16* Area_ProjectPosition(bof3::u16* out, bof3::i32 pos_x, bof3::i32 pos_y, bof3::i32 view_height) {
    return bof3::area_map::project_position(out, pos_x, pos_y, view_height, &RotTransPers);
}

void Area_ScrollStartRoute(bof3::u8 route_index) {
    bof3::area_map::scroll_start_route(route_index, g_ScrollActor, g_AreaCamera, &Scene_ClearMemberState,
                                       &Area_HeightSample, &Area_ScrollAdvance);
}

void Area_ScrollInitRoute(void* packed_selector) {
    bof3::area_map::scroll_init_route(static_cast<const bof3::u8*>(packed_selector), g_ScrollActor,
                                      &Area_ScrollStartRoute);
}

void Area_SetEntityCallback(void* selector) {
    bof3::area_map::set_entity_callback(static_cast<const bof3::u8*>(selector), g_CurrentActor);
}

void Area_SetFacingOffsetX(bof3::u8 route_index) {
    bof3::area_map::set_facing_offset_x(route_index, g_ScrollActor, g_AreaCamera, g_AreaCameraMotion,
                                        g_RouteSpeedScale, g_FacingOffsets, &Area_HeightSample);
}

bof3::u8 Camera_StepX(bof3::i16 target, bof3::i8 step) {
    return bof3::area_map::camera_step_axis(g_AreaCamera, g_AreaCameraBias, g_CameraOrbitAngle,
                                            bof3::area_map::kCameraAngleXOffset,
                                            bof3::area_map::kCameraOrbitBiasXOffset, target, step);
}

bof3::i32 Camera_TurnX(bof3::i16 target_degrees, bof3::i8 step_degrees) {
    const auto target = static_cast<bof3::i16>(bof3::area_map::deg_to_angle(target_degrees) &
                                                bof3::area_map::kAngleMask);
    const auto step = static_cast<bof3::i8>(bof3::area_map::deg_to_angle(step_degrees));
    return static_cast<bof3::i32>(Camera_StepX(target, step));
}

bof3::u8 Camera_StepY(bof3::i16 target, bof3::i8 step) {
    return bof3::area_map::camera_step_axis(g_AreaCamera, g_AreaCameraBias, g_CameraOrbitAngle,
                                            bof3::area_map::kCameraAngleYOffset, 0, target, step);
}

bof3::i32 Camera_TurnY(bof3::i16 target_degrees, bof3::i8 step_degrees) {
    const auto target = static_cast<bof3::i16>(bof3::area_map::deg_to_angle(target_degrees) &
                                                bof3::area_map::kAngleMask);
    const auto step = static_cast<bof3::i8>(bof3::area_map::deg_to_angle(step_degrees));
    return static_cast<bof3::i32>(Camera_StepY(target, step));
}

bof3::u8 Camera_StepZ(bof3::i16 target, bof3::i8 step) {
    return bof3::area_map::camera_step_axis(g_AreaCamera, g_AreaCameraBias, g_CameraOrbitAngle,
                                            bof3::area_map::kCameraAngleZOffset, -bof3::area_map::kAngle45, target,
                                            step);
}

bof3::i32 Camera_TurnZ(bof3::i16 target_degrees, bof3::i8 step_degrees) {
    const auto target = static_cast<bof3::i16>(bof3::area_map::deg_to_angle(target_degrees) &
                                                bof3::area_map::kAngleMask);
    const auto step = static_cast<bof3::i8>(bof3::area_map::deg_to_angle(step_degrees));
    return static_cast<bof3::i32>(Camera_StepZ(target, step));
}

bof3::i32 Camera_StepAngle(bof3::i16 degrees, bof3::i8 duration) {
    return bof3::area_map::camera_step_angle(degrees, duration, &g_CameraAngleStepFrames, g_CameraOrbitOrigin,
                                             g_CameraOrbitStep, g_AreaCamera, g_ScrollActor, g_RouteSpeedScale)
               ? 1
               : 0;
}

} // extern "C"
