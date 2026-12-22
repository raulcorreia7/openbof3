#include <bof3/domain/area/overlay_fans.hpp>
#include <bof3/domain/area/overlay_floor_quads.hpp>
#include <bof3/domain/area/overlay_layout.hpp>
#include <bof3/domain/area/overlay_triggers.hpp>

#include <cstring>

namespace {

constexpr bof3::u32 kScratchpadBaseAddr = 0x1F800000u;
constexpr bof3::usize kScratchpadVectorsOffset = 0x18u;
constexpr bof3::usize kScratchpadSelfOffset = 0x48u;
constexpr bof3::u32 kAreaMessageTableAddr = 0x80010000u;
constexpr bof3::usize kGameRequestOffset = 0x80u;
constexpr bof3::usize kGameCurrentOffset = 0x3F0u;
constexpr bof3::usize kPartyMemberPosXOffset = 0x34u;
constexpr bof3::usize kPartyMemberPosYOffset = 0x38u;

extern "C" {
void* psx_host_ptr(bof3::u32 address);
void* Port_HookTableBase(const char* name, void* base);
void Area_SceneSelectRecord(bof3::i32 record);
void Area_DrawHUDSprite__emi_world02_area104_14(bof3::i16 x, bof3::i16 y, bof3::i32 index);
void UI_TextDraw(bof3::i32 x, bof3::i32 y, bof3::i32 color, bof3::i32 max_len, bof3::u8* text);
void GFX_AddPrim(bof3::u32 layer, bof3::i32 size);
void Area_CellAddPrim(bof3::i32 x, bof3::i32 y, bof3::i32 offset, bof3::i32 size);
void Area_ApplyTileToQuad(bof3::u32 tile, void* prim, bof3::i32 lit);
bof3::i32 Area_HeightSample(bof3::i32 x, bof3::i32 y);
void RotTransPers4(void* v0, void* v1, void* v2, void* v3, bof3::i32* p0, bof3::i32* p1, bof3::i32* p2, bof3::i32* p3,
                   bof3::i32* depth, bof3::i32* flag);
void SetDrawMode(void* prim, bof3::i32 dfe, bof3::i32 dtd, bof3::i32 tpage, void* tw);
void SetPolyG3(void* prim);
void SetPolyFT4(void* prim);
void SetSemiTrans(void* prim, bof3::i32 abe);
void SetShadeTex(void* prim, bof3::i32 tge);
bof3::i32 rcos(bof3::i32 angle);
bof3::i32 rsin(bof3::i32 angle);
bof3::u16 GetTPage(bof3::i32 tp, bof3::i32 abr, bof3::i32 x, bof3::i32 y);
void Game_ProjectWorldPoint(void* pos, bof3::u16* size, bof3::u16* scale);
void Camera_ProjectPoint(bof3::i32* pos, void* screen);
void Camera_SetMatrix(void* matrix);
void SND_SEPlay(bof3::u32 se_id);

extern bof3::u8* g_GfxPrimCursor;
extern bof3::u32 g_FrameCount;
extern bof3::u8 g_AreaDrawFlags;
extern bof3::u8 g_Game[];
extern bof3::u8 g_SysThreads[];
extern const bof3::u8 g_RouteSpeedScale[];
extern const bof3::u8 g_AreaMyriaWorkersTerrainScales[];
extern const bof3::u8 g_MyriaMainHallTerrainScales[];
extern const bof3::u8 g_AreaHoneyRoomFloorPartTiles[];
} // extern "C"

bof3::u8* get_self() noexcept {
    bof3::u8* self = nullptr;
    const auto* sp = static_cast<const bof3::u8*>(psx_host_ptr(kScratchpadBaseAddr));
    std::memcpy(static_cast<void*>(&self), static_cast<const void*>(sp + kScratchpadSelfOffset), sizeof(self));
    return self;
}

bof3::area_overlay_ops::SVector* get_scratch_vectors() noexcept {
    auto* sp = static_cast<bof3::u8*>(psx_host_ptr(kScratchpadBaseAddr));
    return reinterpret_cast<bof3::area_overlay_ops::SVector*>(sp + kScratchpadVectorsOffset);
}

bof3::u8* get_game_current() noexcept {
    bof3::u8* current = nullptr;
    std::memcpy(static_cast<void*>(&current), static_cast<const void*>(g_Game + kGameCurrentOffset), sizeof(current));
    return current;
}

void rot_trans_pers4_adapter(bof3::area_overlay_ops::SVector* v0, bof3::area_overlay_ops::SVector* v1,
                             bof3::area_overlay_ops::SVector* v2, bof3::area_overlay_ops::SVector* v3, bof3::i32* p0,
                             bof3::i32* p1, bof3::i32* p2, bof3::i32* p3, bof3::i32* depth, bof3::i32* flag) {
    RotTransPers4(v0, v1, v2, v3, p0, p1, p2, p3, depth, flag);
}

void camera_project_point_adapter(bof3::i32* pos, bof3::area_overlay_ops::Vec2i16* screen) {
    Camera_ProjectPoint(pos, screen);
}

const bof3::u8* get_area_messages_table() {
    return static_cast<const bof3::u8*>(Port_HookTableBase("area_messages", psx_host_ptr(kAreaMessageTableAddr)));
}

void draw_banner_text_adapter(bof3::i32 x, bof3::i32 y, bof3::i32 color, bof3::i32 max_len, const bof3::u8* text) {
    UI_TextDraw(x, y, color, max_len, const_cast<bof3::u8*>(text));
}

void project_world_point_adapter(void* pos, const bof3::u16* size, bof3::u16* scale) {
    Game_ProjectWorldPoint(pos, const_cast<bof3::u16*>(size), scale);
}

bof3::area_overlay_ops::PrimOps make_prim_ops() noexcept {
    return bof3::area_overlay_ops::PrimOps{
        .cursor = &g_GfxPrimCursor,
        .set_draw_mode = &SetDrawMode,
        .set_poly_g3 = &SetPolyG3,
        .set_poly_ft4 = &SetPolyFT4,
        .set_semi_trans = &SetSemiTrans,
        .set_shade_tex = &SetShadeTex,
        .gfx_add_prim = &GFX_AddPrim,
        .cell_add_prim = &Area_CellAddPrim,
        .apply_tile_to_quad = &Area_ApplyTileToQuad,
        .height_sample = &Area_HeightSample,
        .rot_trans_pers4 = &rot_trans_pers4_adapter,
        .rcos_fn = &rcos,
        .rsin_fn = &rsin,
        .get_tpage = &GetTPage,
        .project_world_point = &project_world_point_adapter,
        .camera_project_point = &camera_project_point_adapter,
        .camera_set_matrix = &Camera_SetMatrix,
    };
}

void update_floor_quad_common() {
    bof3::u8* const actor = get_self();
    const bof3::u32 dir = actor[bof3::area_overlay_ops::kActorDirectionOffset];
    const bof3::u32 sprite = (dir << 21) | bof3::area_overlay_ops::kArea160FloorSpriteWord;
    bof3::area_overlay_ops::draw_floor_quad(make_prim_ops(), actor, get_scratch_vectors(), sprite);
}

} // namespace

extern "C" {

void Area_InitSceneSpriteActor__emi_world00_area016_13(void) {
    Area_SceneSelectRecord(bof3::area_overlay_ops::kSceneRecordArea016);
}

void Area_SceneInitActor__emi_world00_area033_13(void) {
    Area_SceneSelectRecord(bof3::area_overlay_ops::kSceneRecordArea033);
}

void Area_SceneInitActor__emi_world02_area104_14(void) {
    Area_SceneSelectRecord(bof3::area_overlay_ops::kSceneRecordArea104);
}

void Area_SceneInitActor__emi_world03_area121_14(void) {
    Area_SceneSelectRecord(bof3::area_overlay_ops::kSceneRecordArea121);
}

void Area_DrawSpawnSlot__emi_world02_area098_13(bof3::u8* slot) {
    bof3::area_overlay_ops::draw_spawn_slot(make_prim_ops(), slot, g_FrameCount);
}

void Area_DrawSpawnSlot__emi_world04_area188_13(bof3::u8* slot) {
    bof3::area_overlay_ops::draw_spawn_slot(make_prim_ops(), slot, g_FrameCount);
}

void GFX_DrawColorFan__emi_world02_area098_13(bof3::i32* pos, bof3::i16 origin, bof3::i32 flags) {
    bof3::area_overlay_ops::draw_color_fan(make_prim_ops(), pos, origin, flags, g_FrameCount);
}

void Area_HopStart(void) {
    bof3::area_overlay_ops::hop_start(get_self(), get_game_current(), g_RouteSpeedScale);
}

void Area_DrawHUDBanner__emi_world02_area104_14(bof3::i16 x, bof3::i16 y) {
    bof3::area_overlay_ops::draw_hud_banner(x, y, g_AreaDrawFlags, &Area_DrawHUDSprite__emi_world02_area104_14,
                                            &get_area_messages_table, &draw_banner_text_adapter);
}

void Area_ActorAdvanceOutsidePartyCell__emi_world03_area148_13(void) {
    const auto px = bof3::area_overlay_ops::read_at<bof3::i32>(g_Game, kPartyMemberPosXOffset);
    const auto py = bof3::area_overlay_ops::read_at<bof3::i32>(g_Game, kPartyMemberPosYOffset);
    bof3::area_overlay_ops::advance_outside_party_cell(get_self(), px, py);
}

void Area_Update__emi_world04_area160_13(void) {
    update_floor_quad_common();
}

void Area_Update__emi_world04_area162_13(void) {
    update_floor_quad_common();
}

void Area_Update__emi_world04_area163_13(void) {
    update_floor_quad_common();
}

void Area_Update__emi_world04_area164_13(void) {
    update_floor_quad_common();
}

void Area_Update__emi_world04_area167_13(void) {
    const bof3::area_overlay_ops::TerrainPairParams params{
        .scale_src = g_AreaMyriaWorkersTerrainScales,
        .init_z_from_actor = false,
    };
    bof3::area_overlay_ops::update_terrain_pair(make_prim_ops(), get_self(), get_scratch_vectors(), params);
}

void Area_SlideScreenDown16__emi_world04_area167_13(void) {
    bof3::area_overlay_ops::slide_screen_down_16(get_self(), g_SysThreads[kGameRequestOffset], &SND_SEPlay,
                                                 &Area_Update__emi_world04_area167_13);
}

void Area_Update__emi_world04_area168_13(void) {
    const bof3::area_overlay_ops::TerrainPairParams params{
        .scale_src = g_MyriaMainHallTerrainScales,
        .init_z_from_actor = true,
    };
    bof3::area_overlay_ops::update_terrain_pair(make_prim_ops(), get_self(), get_scratch_vectors(), params);
}

void Area_SlideScreenDown16__emi_world04_area168_13(void) {
    bof3::area_overlay_ops::slide_screen_down_16(get_self(), g_SysThreads[kGameRequestOffset], &SND_SEPlay,
                                                 &Area_Update__emi_world04_area168_13);
}

void Area_ActorAdvanceWhenPartyNear__emi_world04_area168_13(void) {
    const auto px = bof3::area_overlay_ops::read_at<bof3::i32>(g_Game, kPartyMemberPosXOffset);
    const auto py = bof3::area_overlay_ops::read_at<bof3::i32>(g_Game, kPartyMemberPosYOffset);
    bof3::area_overlay_ops::advance_when_party_near(get_self(), px, py, g_SysThreads[kGameRequestOffset], &SND_SEPlay,
                                                    &Area_Update__emi_world04_area168_13);
}

void Area_SlideScreenX__emi_world04_area168_13(void) {
    bof3::area_overlay_ops::slide_screen_y(get_self(), bof3::area_overlay_ops::kArea168ScreenStep,
                                           bof3::area_overlay_ops::kArea168ScreenThreshold,
                                           &Area_Update__emi_world04_area168_13);
}

void Area_ActorAdvanceWhenPartyAway__emi_world04_area168_13(void) {
    const auto px = bof3::area_overlay_ops::read_at<bof3::i32>(g_Game, kPartyMemberPosXOffset);
    const auto py = bof3::area_overlay_ops::read_at<bof3::i32>(g_Game, kPartyMemberPosYOffset);
    bof3::area_overlay_ops::advance_outside_party_cell(get_self(), px, py);
    Area_Update__emi_world04_area168_13();
}

void Area_Update__emi_world03_area147_13(bof3::i32 arg) {
    const bof3::area_overlay_ops::FloorPairParams params{
        .top_z = bof3::area_overlay_ops::kArea147TopZOffset,
        .extra_z = bof3::area_overlay_ops::kArea147ExtraZOffset,
        .layer_arg = arg,
        .scale_src = g_AreaHoneyRoomFloorPartTiles,
        .extra_quads_bytes = g_AreaHoneyRoomFloorPartTiles,
        .base_tile_word = bof3::area_overlay_ops::kArea147FloorPartWord,
        .use_extra_z = true,
    };
    bof3::area_overlay_ops::update_floor_pair(make_prim_ops(), get_self(), get_scratch_vectors(), params);
}

void Area_AdvanceCountdown__emi_world03_area147_13(void) {
    bof3::area_overlay_ops::advance_countdown(get_self(), g_SysThreads[kGameRequestOffset], &SND_SEPlay,
                                              &Area_Update__emi_world03_area147_13);
}

} // extern "C"
