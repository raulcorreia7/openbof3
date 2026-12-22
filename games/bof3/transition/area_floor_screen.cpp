#include <bof3/domain/area/floor_quad.hpp>
#include <bof3/domain/area/screen_slide.hpp>

#include <cstring>

namespace {

constexpr bof3::u32 kScratchpadBaseAddr = 0x1F800000u;
constexpr bof3::usize kScratchpadVectorsOffset = 0x18u;
constexpr bof3::usize kScratchpadSelfOffset = 0x48u;
constexpr bof3::usize kGameRequestOffset = 0x80u;

extern "C" {
void* psx_host_ptr(bof3::u32 address);
void GFX_AddPrim(bof3::u32 layer, bof3::i32 size);
void Area_CellAddPrim(bof3::i32 x, bof3::i32 y, bof3::i32 offset, bof3::i32 size);
void Area_ApplyTileToQuad(bof3::u32 tile, void* prim, bof3::i32 lit);
bof3::i32 Area_HeightSample(bof3::i32 x, bof3::i32 y);
void RotTransPers4(void* v0, void* v1, void* v2, void* v3, bof3::i32* p0, bof3::i32* p1, bof3::i32* p2, bof3::i32* p3,
                   bof3::i32* depth, bof3::i32* flag);
void SetDrawMode(void* prim, bof3::i32 dfe, bof3::i32 dtd, bof3::i32 tpage, void* tw);
void SetPolyFT4(void* prim);
void SetShadeTex(void* prim, bof3::i32 tge);
bof3::u16 GetTPage(bof3::i32 tp, bof3::i32 abr, bof3::i32 x, bof3::i32 y);
void SND_SEPlay(bof3::u16 se_id);

extern bof3::u8* g_GfxPrimCursor;
extern bof3::u8 g_SysThreads[];
extern const bof3::u8 g_AreaCaerXhanLockDoorSpawns[];
extern bof3::u8 g_AreaHealDoorQuadScales[];
extern bof3::u8 g_AreaHeShellsLiftRowScales[];
extern bof3::u8 g_AreaMyriaRoomScreenScales[];
} // extern "C"

bof3::u8* get_self() noexcept {
    bof3::u8* self = nullptr;
    const auto* sp = static_cast<const bof3::u8*>(psx_host_ptr(kScratchpadBaseAddr));
    std::memcpy(static_cast<void*>(&self), static_cast<const void*>(sp + kScratchpadSelfOffset), sizeof(self));
    return self;
}

bof3::area::SVector* get_scratch_vectors() noexcept {
    auto* sp = static_cast<bof3::u8*>(psx_host_ptr(kScratchpadBaseAddr));
    return reinterpret_cast<bof3::area::SVector*>(sp + kScratchpadVectorsOffset);
}

void rot_trans_pers4_adapter(bof3::area::SVector* v0, bof3::area::SVector* v1, bof3::area::SVector* v2,
                             bof3::area::SVector* v3, bof3::i32* p0, bof3::i32* p1, bof3::i32* p2, bof3::i32* p3,
                             bof3::i32* depth, bof3::i32* flag) {
    RotTransPers4(v0, v1, v2, v3, p0, p1, p2, p3, depth, flag);
}

bof3::area::PrimOps make_prim_ops() noexcept {
    return bof3::area::PrimOps{
        .cursor = &g_GfxPrimCursor,
        .set_draw_mode = &SetDrawMode,
        .set_poly_ft4 = &SetPolyFT4,
        .set_shade_tex = &SetShadeTex,
        .gfx_add_prim = &GFX_AddPrim,
        .cell_add_prim = &Area_CellAddPrim,
        .apply_tile_to_quad = &Area_ApplyTileToQuad,
        .height_sample = &Area_HeightSample,
        .rot_trans_pers4 = &rot_trans_pers4_adapter,
        .get_tpage = &GetTPage,
    };
}

} // namespace

extern "C" {

void Area_Update__emi_world03_area139_13(void) {
    bof3::area::update_area139_floor_quad(make_prim_ops(), get_self(), get_scratch_vectors());
}

void Area_SlideScreenUp__emi_world03_area139_13(void) {
    bof3::area::slide_screen_step(get_self(), g_SysThreads[kGameRequestOffset], bof3::area::kSlideStepFull,
                                  bof3::area::SlideDirection::Up, &SND_SEPlay, &Area_Update__emi_world03_area139_13);
}

void Area_Update__emi_world04_area157_13(void) {
    bof3::area::update_area157_floor_quad(make_prim_ops(), get_self(), get_scratch_vectors(),
                                          g_AreaCaerXhanLockDoorSpawns);
}

void Area_SlideScreenDown__emi_world04_area157_13(void) {
    bof3::area::slide_screen_step(get_self(), g_SysThreads[kGameRequestOffset],
                                  static_cast<bof3::i16>(-bof3::area::kSlideStepFull), bof3::area::SlideDirection::Down,
                                  &SND_SEPlay, &Area_Update__emi_world04_area157_13);
}

void Area_Update__emi_world04_area169_13(void) {
    bof3::area::update_area169_floor_pair(make_prim_ops(), get_self(), get_scratch_vectors(), g_AreaHealDoorQuadScales);
}

void Area_SlideScreenDown16__emi_world04_area169_13(void) {
    bof3::area::slide_screen_step(get_self(), g_SysThreads[kGameRequestOffset],
                                  static_cast<bof3::i16>(-bof3::area::kSlideStepHalf), bof3::area::SlideDirection::Down,
                                  &SND_SEPlay, &Area_Update__emi_world04_area169_13);
}

void Area_Update__emi_world04_area170_13(void) {
    bof3::area::update_area170_floor_pair(make_prim_ops(), get_self(), get_scratch_vectors(),
                                          g_AreaHeShellsLiftRowScales);
}

void Area_SlideScreenDown16__emi_world04_area170_13(void) {
    bof3::area::slide_screen_step(get_self(), g_SysThreads[kGameRequestOffset],
                                  static_cast<bof3::i16>(-bof3::area::kSlideStepHalf), bof3::area::SlideDirection::Down,
                                  &SND_SEPlay, &Area_Update__emi_world04_area170_13);
}

void Area_Update__emi_world04_area174_13(void) {
    bof3::area::update_area174_floor_pair(make_prim_ops(), get_self(), get_scratch_vectors(),
                                          g_AreaMyriaRoomScreenScales);
}

void Area_SlideScreenDown16__emi_world04_area174_13(void) {
    bof3::area::slide_screen_step(get_self(), g_SysThreads[kGameRequestOffset],
                                  static_cast<bof3::i16>(-bof3::area::kSlideStepHalf), bof3::area::SlideDirection::Down,
                                  &SND_SEPlay, &Area_Update__emi_world04_area174_13);
}

} // extern "C"
