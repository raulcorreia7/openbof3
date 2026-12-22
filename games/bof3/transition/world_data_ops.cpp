#include <bof3/world_data_ops.hpp>

#include "session_scene_frame.h"

#include <cstring>

namespace {

constexpr bof3::u32 kScratchpadBaseAddr = 0x1F800000u;
constexpr bof3::u32 kMapBundleBaseAddr = 0x80104000u;
constexpr bof3::usize kScratchSelfOffset = 0x48u;
constexpr bof3::usize kAreaRuntimeWorkOffset = 0x10u;
constexpr bof3::usize kXfHdrSize = 0x88u;
constexpr bof3::usize kXfHdrAddrOffset = 0x18u;
constexpr bof3::usize kXfHdrSizeOffset = 0x1Cu;
constexpr bof3::usize kSaveMastersMetOffset = 0xC74u;
constexpr bof3::usize kGameIndicatorPosXOffset = 0x444u;
constexpr bof3::usize kGameIndicatorPosYOffset = 0x448u;
constexpr bof3::usize kActorDirOffset = 0x08u;
constexpr bof3::usize kActorModeOffset = 0x01u;
constexpr bof3::usize kActorPosXOffset = 0x34u;
constexpr bof3::usize kActorPosYOffset = 0x38u;
constexpr bof3::usize kBundleScrollOffset = 0x1Eu;
constexpr bof3::usize kGameRequestOffset = 0x80u;
constexpr bof3::u8 kGameRequestSceneCamera = 9u;

struct FieldCameraPose {
    bof3::u32 frame;
    bof3::i32 area;
    bof3::i32 scene;
    bof3::i32 x;
    bof3::u32 y;
    bof3::i32 height;
    bof3::i16 pitch;
    bof3::i16 roll;
    bof3::i16 yaw;
    bof3::i16 offset_x;
    bof3::i16 offset_y;
    bof3::i16 offset_z;
};

static_assert(bof3::world_data_ops::kCharStride == 0xA4u);
static_assert(bof3::world_data_ops::kSaveFairyJobsOffset == 0xCF0u);

using ScenarioFn = void (*)();

extern "C" {
void* psx_host_ptr(bof3::u32 address);
void Char_ApplyWeapon(bof3::u8* character);
void Char_ApplyArmor(bof3::u8* character);
void Char_ApplyAccessories(bof3::u8* character);
void Char_AddResistance(bof3::u8* slot, bof3::i8 delta);
void Char_AddPercent(bof3::u8* slot, bof3::u8 delta);
bof3::i32 SYS_TestFlag(const bof3::u8* flags, bof3::i32 bit);
void SYS_SetFlag(bof3::u8* flags, bof3::i32 bit);
void Script_Request(bof3::u8 dir);
bof3::i32 CdSearchFile(void* file, char* path);
bof3::i32 CdControl(bof3::u8 com, bof3::u8* param, bof3::u8* result);
bof3::i32 CdControlB(bof3::u8 com, bof3::u8* param, bof3::u8* result);
bof3::i32 CdPosToInt(void* pos);
void CdIntToPos(bof3::i32 i, void* pos);
bof3::i32 CdRead(bof3::i32 sectors, void* buf, bof3::i32 mode);
bof3::i32 CdReadSync(bof3::i32 mode, bof3::u8* result);
bof3::i32 VSync(bof3::i32 mode);
void Port_ResetFieldCamera(void);
void Port_OnFieldCamera(FieldCameraPose pose);
void Area_DesertMapUpdateCamera(void);
void Area_CellLoadColumnNext(void);
void Area_CellLoadColumnPrev(void);
void Area_CellLoadRowsNext(void);
void Area_CellLoadRowsPrev(void);
void Area_CellIndex(void);
void Area_CellDrawRing(void);
void RotMatrix(void* r, void* m);
void ApplyMatrix(void* m, void* v0, void* v1);
void SetRotMatrix(void* m);
void SetTransMatrix(void* m);

extern bof3::u8 g_SaveData[];
extern bof3::u8* g_CharMasterModifiers[];
extern bof3::u8 g_CharStatBonuses[];
extern const ScenarioFn* const g_ScenarioDispatchHandlers[];
extern const bof3::u8 s_FairyConstructionThresholds[];
extern bof3::u8 g_SysThreads[];
extern bof3::u8 g_Game[];
extern bof3::u8 g_AreaRuntime[];
extern bof3::u8 g_LogoHeader[];
extern bof3::u8 g_GameArea[];
extern bof3::u8 g_AreaCamera[];
extern bof3::u8 g_AreaCameraMotion[];
extern bof3::u16 g_AreaTileRemainderX;
extern bof3::u16 g_AreaTileRemainderY;
extern bof3::u8 g_AreaSceneMode;
extern bof3::u32 g_FrameCount;
} // extern "C"

bof3::u8* get_self() noexcept {
    auto* sp = static_cast<const bof3::u8*>(psx_host_ptr(kScratchpadBaseAddr));
    return bof3::world_data_ops::read_at<bof3::u8*>(sp, kScratchSelfOffset);
}

bof3::world_data_ops::RebuildStatsContext make_stats_ctx() noexcept {
    return bof3::world_data_ops::RebuildStatsContext{
        .save_characters = g_SaveData + bof3::world_data_ops::kSaveCharactersOffset,
        .master_mods = g_CharMasterModifiers,
        .char_stat_bonuses = g_CharStatBonuses,
        .apply_weapon = &Char_ApplyWeapon,
        .apply_armor = &Char_ApplyArmor,
        .apply_accessories = &Char_ApplyAccessories,
        .add_res = &Char_AddResistance,
        .add_pct = &Char_AddPercent,
    };
}

bof3::i32 search_file_adapter(void* file, const char* path) {
    return CdSearchFile(file, const_cast<char*>(path));
}

void set_loc_adapter(const void* file) {
    (void)CdControl(0x02u, static_cast<bof3::u8*>(const_cast<void*>(file)), nullptr);
}

void set_loc_next_adapter(void* file) {
    CdIntToPos(CdPosToInt(file) + 1, file);
    (void)CdControlB(0x02u, static_cast<bof3::u8*>(file), nullptr);
}

void read_cd_adapter(bof3::i32 sectors, void* dst, bof3::i32 mode) {
    (void)CdRead(sectors, dst, mode);
}

bof3::i32 read_sync_adapter() {
    return CdReadSync(1, nullptr);
}

void vsync_adapter() {
    (void)VSync(0);
}

bof3::u32 exe_size_adapter(const bof3::u8* header) {
    return bof3::world_data_ops::read_at<bof3::u32>(header, kXfHdrSizeOffset);
}

void* exe_load_addr_adapter(const bof3::u8* header) {
    return psx_host_ptr(bof3::world_data_ops::read_at<bof3::u32>(header, kXfHdrAddrOffset));
}

void apply_camera_matrix_adapter() {
    auto* prev = g_AreaCamera + 0x08u;
    auto* angle = g_AreaCamera + 0x00u;
    auto* refresh = g_AreaCameraMotion + 0x0Bu;
    if (std::memcmp(angle, prev, 6u) != 0) {
        *refresh = 3u;
        std::memcpy(prev, angle, 8u);
    }
    const auto area_id = bof3::world_data_ops::read_at<bof3::u16>(g_GameArea, 0u);
    const auto ox = bof3::world_data_ops::read_at<bof3::i16>(g_AreaCameraMotion, 0u);
    const auto oy = bof3::world_data_ops::read_at<bof3::i16>(g_AreaCameraMotion, 2u);
    const auto oz = bof3::world_data_ops::read_at<bof3::i16>(g_AreaCameraMotion, 4u);
    Port_OnFieldCamera(FieldCameraPose{
        .frame = g_FrameCount,
        .area = static_cast<bof3::i32>(area_id),
        .scene = static_cast<bof3::i32>(g_AreaSceneMode),
        .x = bof3::world_data_ops::read_at<bof3::i32>(g_AreaCamera, 0x38u),
        .y = bof3::world_data_ops::read_at<bof3::u32>(g_AreaCamera, 0x3Cu),
        .height = bof3::world_data_ops::read_at<bof3::i32>(g_AreaCamera, 0x40u),
        .pitch = bof3::world_data_ops::read_at<bof3::i16>(angle, 0u),
        .roll = bof3::world_data_ops::read_at<bof3::i16>(angle, 2u),
        .yaw = bof3::world_data_ops::read_at<bof3::i16>(angle, 4u),
        .offset_x = ox,
        .offset_y = oy,
        .offset_z = oz,
    });
    auto* mtx = g_AreaCamera + 0x10u;
    RotMatrix(angle, mtx);
    bof3::i16 view[4]{
        static_cast<bof3::i16>(bof3::world_data_ops::read_at<bof3::u32>(g_AreaCamera, 0x38u) >> 1),
        static_cast<bof3::i16>(bof3::world_data_ops::read_at<bof3::i32>(g_AreaCamera, 0x3Cu) >> 1),
        static_cast<bof3::i16>(bof3::world_data_ops::read_at<bof3::u32>(g_AreaCamera, 0x40u) >> 1),
        0,
    };
    bof3::i32 trans[3]{};
    ApplyMatrix(mtx, view, trans);
    bof3::world_data_ops::write_at<bof3::i32>(mtx, 0x14u, trans[0] + ox);
    bof3::world_data_ops::write_at<bof3::i32>(mtx, 0x18u, trans[1] + oy);
    bof3::world_data_ops::write_at<bof3::i32>(mtx, 0x1Cu, trans[2] + oz + bof3::world_data_ops::kCameraBaseDepth);
    SetRotMatrix(mtx);
    SetTransMatrix(mtx);
}

} // namespace

extern "C" {

void Char_ApplyMaster(bof3::u8* character) {
    bof3::world_data_ops::char_apply_master(character, g_CharMasterModifiers, &Char_AddResistance, &Char_AddPercent);
}

void Char_RebuildStats(bof3::u8* character) {
    bof3::world_data_ops::char_rebuild_stats(make_stats_ctx(), character);
}

void Char_PreviewEquip(bof3::u8 char_id, bof3::u8 slot, bof3::u8 item_id, bof3::u8* flags, bof3::u16* values) {
    bof3::world_data_ops::char_preview_equip(make_stats_ctx(), char_id, slot, item_id, flags, values);
}

void Game_ScenarioDispatch(bof3::i32 handler_index) {
    const auto scenario_id = static_cast<bof3::u8>(session_scene_frame()->cursor.scenario_id);
    if (scenario_id == 0u) {
        return;
    }
    g_ScenarioDispatchHandlers[scenario_id][handler_index & 0xFF]();
}

void Game_UpdatePostBattleProgress(void) {
    const bof3::world_data_ops::FairyProgressContext ctx{
        .save_data = g_SaveData,
        .scenario_id = static_cast<bof3::u8>(session_scene_frame()->cursor.scenario_id),
        .masters_met = g_SaveData + kSaveMastersMetOffset,
        .construction_thresholds = s_FairyConstructionThresholds,
        .test_flag = &SYS_TestFlag,
        .set_flag = &SYS_SetFlag,
    };
    bof3::world_data_ops::update_post_battle_progress(ctx);
}

void Game_PartyFaceSceneCamera(void) {
    bof3::u8* const self = get_self();
    if (g_SysThreads[kGameRequestOffset] != kGameRequestSceneCamera) {
        self[kActorModeOffset] = 1u;
        return;
    }
    const auto dx = bof3::world_data_ops::read_at<bof3::i32>(g_Game, kGameIndicatorPosXOffset) -
                    bof3::world_data_ops::read_at<bof3::i32>(self, kActorPosXOffset);
    const auto dy = bof3::world_data_ops::read_at<bof3::i32>(g_Game, kGameIndicatorPosYOffset) -
                    bof3::world_data_ops::read_at<bof3::i32>(self, kActorPosYOffset);
    self[kActorDirOffset] = bof3::world_data_ops::direction_from_delta(dx, dy, self[kActorDirOffset]);
    Script_Request(self[kActorDirOffset]);
}

bof3::i32 SYS_LoadExe(const char* path) {
    auto* sector_buf = bof3::world_data_ops::read_at<bof3::u8*>(g_AreaRuntime, kAreaRuntimeWorkOffset);
    const bof3::world_data_ops::ExeLoadOps ops{
        .sector_buffer = sector_buf,
        .exe_header = g_LogoHeader,
        .exe_header_size = kXfHdrSize,
        .search_file = &search_file_adapter,
        .set_loc = &set_loc_adapter,
        .set_loc_next = &set_loc_next_adapter,
        .read_cd = &read_cd_adapter,
        .read_sync = &read_sync_adapter,
        .vsync = &vsync_adapter,
        .exe_size = &exe_size_adapter,
        .exe_load_addr = &exe_load_addr_adapter,
    };
    return bof3::world_data_ops::load_exe(ops, path);
}

void Camera_Update(void) {
    const auto* bundle = static_cast<const bof3::u8*>(psx_host_ptr(kMapBundleBaseAddr));
    const bof3::world_data_ops::CameraUpdateContext ctx{
        .area_id = bof3::world_data_ops::read_at<bof3::u16>(g_GameArea, 0u),
        .cam_x = reinterpret_cast<bof3::i32*>(g_AreaCamera + 0x38u),
        .cam_y = reinterpret_cast<bof3::i32*>(g_AreaCamera + 0x3Cu),
        .cam_height = reinterpret_cast<bof3::i32*>(g_AreaCamera + 0x40u),
        .cam_speed = reinterpret_cast<bof3::i16*>(g_AreaCameraMotion + 0x06u),
        .cam_height_delta = reinterpret_cast<bof3::i16*>(g_AreaCameraMotion + 0x08u),
        .cam_moving = g_AreaCameraMotion + 0x0Au,
        .rem_x = reinterpret_cast<bof3::i16*>(&g_AreaTileRemainderX),
        .rem_y = reinterpret_cast<bof3::i16*>(&g_AreaTileRemainderY),
        .refresh_count = g_AreaCameraMotion + 0x0Bu,
        .target_x = bof3::world_data_ops::read_at<bof3::i32>(g_AreaCamera, 0x30u),
        .target_y = bof3::world_data_ops::read_at<bof3::i32>(g_AreaCamera, 0x34u),
        .bundle_scroll = bof3::world_data_ops::read_at<bof3::i16>(bundle, kBundleScrollOffset),
        .reset_hook = &Port_ResetFieldCamera,
        .update_desert = &Area_DesertMapUpdateCamera,
        .load_col_next = &Area_CellLoadColumnNext,
        .load_col_prev = &Area_CellLoadColumnPrev,
        .load_rows_next = &Area_CellLoadRowsNext,
        .load_rows_prev = &Area_CellLoadRowsPrev,
        .cell_index = &Area_CellIndex,
        .apply_camera_matrix = &apply_camera_matrix_adapter,
        .draw_ring = &Area_CellDrawRing,
    };
    bof3::world_data_ops::update_camera(ctx);
}

} // extern "C"
