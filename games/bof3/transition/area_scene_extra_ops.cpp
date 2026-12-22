#include <bof3/domain/area/actor_draw_queue.hpp>
#include <bof3/domain/area/actor_visibility.hpp>
#include <bof3/domain/area/cell_corners.hpp>
#include <bof3/domain/area/encounter_camera.hpp>
#include <bof3/domain/area/scene_extra_layout.hpp>
#include <bof3/domain/area/scene_party_setup.hpp>

#include <cstring>

namespace {

constexpr bof3::u32 kScratchpadBaseAddr = 0x1F800000u;
constexpr bof3::usize kScratchpadSelfOffset = 0x48u;
constexpr bof3::usize kGameRequestOffset = 0x80u;
constexpr bof3::u32 kPaletteStageAddr = 0x80035600u;

extern "C" {
void* psx_host_ptr(bof3::u32 address);
bof3::u32 psx_guest_addr(const void* ptr);
void* Port_HookTableBase(const char* name, void* base);
bof3::i32 Area_HeightSample(bof3::i32 x, bof3::i32 y);
bof3::u8 Party_CountOrder(bof3::i32 mode);
void RotMatrix(const void* angle, void* out);
void ApplyMatrix(const void* m, const void* v, void* out);
void SetRotMatrix(const void* m);
void SetTransMatrix(const void* m);
bof3::i32 PsxBackend_Rand(void);
void Script_Request(bof3::i32 direction);
void Area_SetDrawMode(void);
void Area_AddGridActor(void);
void Actor_ProjectForDraw(void);
bof3::u8 Area_CellGetCode(bof3::i32 x, bof3::i32 y);
void Party_MemberSwap(bof3::i32 a, bof3::i32 b, bof3::i32 flag);
void Party_BattlersClearState(bof3::i32 slot);
void GFX_PaletteLoad(bof3::u8* clut, bof3::i32 flag);
void Area_ScrollStartRoute(bof3::i32 route);
void Actor_ReadValue(void);
void Psyz_GteDataWrite(bof3::i32 reg, bof3::u32 value);
void Psyz_GteCommand(bof3::u32 cmd);
void CaptureProjection(bof3::i32 count);
bof3::u32 Psyz_GteDataRead(bof3::i32 reg);

extern bof3::u8 g_EncounterEnemies[];
extern bof3::u8 g_AreaEncounterPlacement[];
extern bof3::u8 g_AreaCamera[];
extern bof3::u8 g_CameraEncounterOffsets[];
extern bof3::u8 g_AreaCameraMotion[];
extern bof3::i32 g_EncounterAverageHeight;
extern bof3::u8 g_Game[];
extern bof3::u8 g_SaveData[];
extern bof3::u8 g_SysThreads[];
extern bof3::u8 g_Actors[];
extern bof3::u8 g_AreaDrawMode;
extern bof3::u8 g_AreaLoads[];
extern bof3::u16 g_GameArea;
extern bof3::u8 g_AreaMap[];
extern bof3::u8 g_ActorCullMargins[];
extern bof3::u8 g_AreaBattleSortX;
extern bof3::u8 g_AreaGridActorCount;
extern bof3::u8* g_AreaGridActors[];
} // extern "C"

bof3::u8* get_self() noexcept {
    bof3::u8* self = nullptr;
    const auto* sp = static_cast<const bof3::u8*>(psx_host_ptr(kScratchpadBaseAddr));
    std::memcpy(static_cast<void*>(&self), static_cast<const void*>(sp + kScratchpadSelfOffset), sizeof(self));
    return self;
}

void set_self(bof3::u8* actor) noexcept {
    auto* sp = static_cast<bof3::u8*>(psx_host_ptr(kScratchpadBaseAddr));
    std::memcpy(static_cast<void*>(sp + kScratchpadSelfOffset), static_cast<const void*>(&actor), sizeof(actor));
}

void rot_matrix_adapter(const bof3::area_scene_extra_ops::SVector* angle, bof3::area_scene_extra_ops::Matrix3x3* out) {
    RotMatrix(angle, out);
}

void apply_matrix_adapter(const bof3::area_scene_extra_ops::Matrix3x3* m, const bof3::area_scene_extra_ops::SVector* v,
                          bof3::area_scene_extra_ops::Vector3i32* out) {
    ApplyMatrix(m, v, out);
}

void set_rot_matrix_adapter(const bof3::area_scene_extra_ops::Matrix3x3* m) {
    SetRotMatrix(m);
}

void set_trans_matrix_adapter(const bof3::area_scene_extra_ops::Matrix3x3* m) {
    SetTransMatrix(m);
}

bof3::u8** get_area_loads_adapter() {
    return static_cast<bof3::u8**>(Port_HookTableBase("area_loads", g_AreaLoads));
}

bof3::u32 pack_addr_adapter(const void* ptr) {
    return psx_guest_addr(ptr);
}

} // namespace

extern "C" {

void Camera_SetEncounter(bof3::i32 mode) {
    const bof3::area_scene_extra_ops::EncounterCameraOps ops{
        .enemies = g_EncounterEnemies,
        .placement = g_AreaEncounterPlacement,
        .camera_angle = reinterpret_cast<const bof3::area_scene_extra_ops::SVector*>(g_AreaCamera),
        .encounter_offsets = reinterpret_cast<const bof3::area_scene_extra_ops::Vec2i16*>(g_CameraEncounterOffsets),
        .motion_offsets = reinterpret_cast<const bof3::i16*>(g_AreaCameraMotion),
        .average_height = &g_EncounterAverageHeight,
        .height_sample = &Area_HeightSample,
        .count_order = &Party_CountOrder,
        .rot_matrix = &rot_matrix_adapter,
        .apply_matrix = &apply_matrix_adapter,
        .set_rot_matrix = &set_rot_matrix_adapter,
        .set_trans_matrix = &set_trans_matrix_adapter,
    };
    bof3::area_scene_extra_ops::camera_set_encounter(ops, mode);
}

bof3::i32 Area_TryFollowerIdleAction(void) {
    return bof3::area_scene_extra_ops::try_follower_idle_action(g_Game, g_SaveData, g_SysThreads[kGameRequestOffset],
                                                                &get_self, &PsxBackend_Rand, &Script_Request)
               ? 1
               : 0;
}

void Area_QueuePartyDraw(void) {
    bof3::area_scene_extra_ops::queue_party_draw(g_Game, g_SysThreads[kGameRequestOffset], &set_self, &Area_SetDrawMode,
                                                 &Area_AddGridActor);
}

void Area_QueueActors(void) {
    bof3::area_scene_extra_ops::queue_actors(g_Actors, g_AreaDrawMode, &set_self, &get_self, &Actor_ProjectForDraw,
                                             &Area_AddGridActor);
}

void Area_QueueBattleActors(void) {
    bof3::area_scene_extra_ops::queue_battle_actors(g_Actors, &set_self, &Actor_ProjectForDraw, &Area_SetDrawMode);
}

bof3::u8 Area_CellTestCorners(bof3::i32 pos_x, bof3::i32 pos_y, bof3::i32 flag, bof3::i32 wanted_code,
                              bof3::u8 mask_cells) {
    return bof3::area_scene_extra_ops::area_cell_test_corners(pos_x, pos_y, flag, wanted_code, mask_cells,
                                                              &Area_CellGetCode);
}

void Scene_ClearMemberState(bof3::u8* record) {
    bof3::area_scene_extra_ops::scene_clear_member_state(record);
}

bof3::i32 Scene_SetupParty(bof3::u32 scene) {
    const bof3::area_scene_extra_ops::SceneSetupOps ops{
        .game = g_Game,
        .save_data = g_SaveData,
        .scratch = static_cast<bof3::u8*>(psx_host_ptr(kScratchpadBaseAddr)),
        .get_area_loads = &get_area_loads_adapter,
        .area_id = g_GameArea,
        .set_self = &set_self,
        .get_self = &get_self,
        .party_swap = &Party_MemberSwap,
        .battlers_clear_state = &Party_BattlersClearState,
        .palette_load = &GFX_PaletteLoad,
        .palette_stage = static_cast<bof3::u8*>(psx_host_ptr(kPaletteStageAddr)),
        .scroll_start_route = &Area_ScrollStartRoute,
        .pack_addr = &pack_addr_adapter,
    };
    return bof3::area_scene_extra_ops::scene_setup_party(ops, scene);
}

void Actor_ProjectVisible(void) {
    const bof3::area_scene_extra_ops::ProjectVisibleOps ops{
        .area_map = g_AreaMap,
        .cull_margins = g_ActorCullMargins,
        .area_draw_mode = g_AreaDrawMode,
        .area_battle_sort_x = g_AreaBattleSortX,
        .grid_actor_count = &g_AreaGridActorCount,
        .grid_actors = g_AreaGridActors,
        .get_self = &get_self,
        .read_value = &Actor_ReadValue,
        .gte_write = &Psyz_GteDataWrite,
        .gte_command = &Psyz_GteCommand,
        .capture_projection = &CaptureProjection,
        .gte_read = &Psyz_GteDataRead,
    };
    bof3::area_scene_extra_ops::actor_project_visible(ops);
}

} // extern "C"
