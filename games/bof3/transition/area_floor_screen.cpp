#include <bof3/domain/area/floor_quad.hpp>
#include <bof3/domain/area/screen_slide.hpp>

#include <cstring>

namespace {

constexpr bof3::u32 kScratchpadBaseAddr = 0x1F800000u;
constexpr bof3::usize kScratchpadVectorsOffset = 0x18u;
constexpr bof3::usize kScratchpadSelfOffset = 0x48u;
constexpr bof3::usize kGameRequestOffset = 0x80u;

using Callback = void (*)(void);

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

// Overlay handler callbacks referenced by the retired const dispatch tables.
void Area_SlideStart(void);
void Area_SlideWait(void);
void Area_SlideDown(void);
void Area_SlideDraw(void);
void Area_ToppleStart(void);
void Area_ToppleWait(void);
void Area_ToppleShake(void);
void Area_ToppleWaitPush(void);
void Area_ToppleFall(void);
void Area_ToppleCrash(void);
void Area_ToppleDrawFallen(void);
void Area_TintStart(void);
void Area_TintRise(void);
void Area_TintSlide(void);
void Area_TintDown(void);
void Area_BlackShipBeamStart(void);
void Area_BlackShipBeamDraw(void);
void Area_BlackShipMarkersPlaceFirst(void);
void Area_BlackShipMarkersWait(void);
void Area_BlackShipMarkersStart(void);
void Area_BlackShipMarkersDraw(void);
void Area_BlackShipGateStart(void);
void Area_BlackShipGateWaitOpen(void);
void Area_BlackShipGateLower(void);
void Area_BlackShipGateWaitClose(void);
void Area_BlackShipGateRaise(void);
void Area_BlackShipPanelStart(void);
void Area_BlackShipPanelOpen(void);
void Area_DrawBlackShipPanel(void);
void Area_BlackShipPanelDrawAlt(void);
void Area_BlackShipPanelDraw(void);
void Area_BlackShipPanelClose(void);
void Area_BlackShipQueueMoveY(void);
void Area_BlackShipQueueMoveX(void);
void Area_BlackShipWalkToCenterX(void);
void Area_BlackShipWalkToY20(void);
void Area_BlackShipLiftRise(void);
void Area_BlackShipCameraLowerStep(void);
void Area_BlackShipLiftCheckOrigin(void);
void Area_BlackShipSpawnSearchSpot(void);
void Area_BlackShipShatterStep(void);
void Area_RyuDreamShadeUpStart(void);
void Area_RyuDreamShadeUpStep(void);
void Area_RyuDreamShadeDownStart(void);
void Area_RyuDreamShadeDownStep(void);
void Area_RyuDreamTilesPlace(void);
void Area_RyuDreamTilesWaitFlag(void);
void Area_RyuDreamTilesFade(void);
void Area_DragnierRingExpand(void);
void Area_DragnierRingSweep(void);
void Area_DragnierRingWait(void);
void Area_SparksStart(void);
void Area_SparksPour(void);
void Area_SparksEnd(void);
void Area_BeamBarrierStart__emi_world03_area145_14(void);
void Area_ClearActor__emi_world03_area145_14(void);
void Area_FenceArcWaitIdle(void);
void Area_PlaySEOnAreaChange(void);
void Area_ColonyDropStart(void);
void Area_ColonyDropFall(void);
void Area_ActorNextStep__emi_world03_area151_13(void);
void Area_ActorZoomOut__emi_world03_area151_13(void);
void Area_CountHUDBannerHold__emi_world03_area151_13(void);
void Area_RaiseHUDBanner__emi_world03_area151_13(void);
void Area_RequestRestartOnEntryChange__emi_world03_area151_13(void);
void Area_SetScreenBottom__emi_world03_area151_13(void);
void Area_SlideHUDBannerLeft__emi_world03_area151_13(void);
void Area_SlideScreenLeft__emi_world03_area151_13(void);
void Area_SlideScreenX__emi_world03_area151_13(void);
void Area_StepHUDBannerDown__emi_world03_area151_13(void);
void Area_Update__emi_world03_area151_13(void);
void Area_UpdateHUD__emi_world03_area151_13(void);
void Area_WidenActor__emi_world03_area151_13(void);
void Area_WorldMapSelectKeyScript__emi_world03_area151_13(void);
void Area_WorldMapStartScene__emi_world03_area151_13(void);
void Area_ActorFly__emi_world03_area151_13(void);
void Area_ActorSpawnFlock__emi_world03_area151_13(void);
void Area_ActorStartFlying__emi_world03_area151_13(void);
void Area_DesertMapLeaderStart(void);
void Area_DesertMapLeaderProject(void);
void Area_DesertMapLeaderControl(void);
void Area_DesertMapLeaderMove(void);
void Area_DesertMapLeaderTurn(void);
void Area_DesertMapSkyStart(void);
void Area_DesertMapSkyStep(void);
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

// Retired const handler dispatch tables (.data.rel.ro).
extern const Callback g_AreaWyndiaBasementSlideStepHandlers[] = {
    Area_SlideStart,
    Area_SlideWait,
    Area_SlideDown,
    Area_SlideDraw,
};

extern const Callback g_AreaStepHandlers__emi_world01_area041_13[] = {
    Area_ToppleStart, Area_ToppleWait,  Area_ToppleShake,      Area_ToppleWaitPush,
    Area_ToppleFall,  Area_ToppleCrash, Area_ToppleDrawFallen,
};

extern const Callback g_AreaSubStepHandlers__emi_world01_area041_13[] = {
    Area_TintStart,
    Area_TintRise,
    Area_TintSlide,
    Area_TintDown,
};

extern const Callback g_AreaBlackShipBeamModeHandlers[] = {
    Area_BlackShipBeamStart,
    Area_BlackShipBeamDraw,
};

extern const Callback g_AreaBlackShipMarkersModeHandlers[] = {
    Area_BlackShipMarkersPlaceFirst,
    Area_BlackShipMarkersWait,
    Area_BlackShipMarkersStart,
    Area_BlackShipMarkersDraw,
};

extern const Callback g_AreaBlackShipGateStepHandlers[] = {
    Area_BlackShipGateStart,     Area_BlackShipGateWaitOpen, Area_BlackShipGateLower,
    Area_BlackShipGateWaitClose, Area_BlackShipGateRaise,
};

extern const Callback g_AreaBlackShipPanelModeHandlers[] = {
    Area_BlackShipPanelStart,   Area_BlackShipPanelOpen, Area_DrawBlackShipPanel,
    Area_BlackShipPanelDrawAlt, Area_BlackShipPanelDraw, Area_BlackShipPanelClose,
};

extern const Callback g_AreaBlackShipQueueHandlers[] = {
    Area_BlackShipQueueMoveY,
    Area_BlackShipQueueMoveX,
};

extern const Callback g_AreaBlackShipWalkHandlers[] = {
    Area_BlackShipWalkToCenterX,
    Area_BlackShipWalkToY20,
};

extern const Callback g_AreaBlackShipLiftHandlers[] = {
    Area_BlackShipLiftRise,        Area_BlackShipCameraLowerStep, Area_BlackShipCameraLowerStep,
    Area_BlackShipLiftRise,        Area_BlackShipLiftRise,        Area_BlackShipCameraLowerStep,
    Area_BlackShipCameraLowerStep, Area_BlackShipLiftRise,        Area_BlackShipLiftCheckOrigin,
};

extern const Callback g_AreaBlackShipSpawnHandlers[] = {
    Area_BlackShipSpawnSearchSpot,
    Area_BlackShipShatterStep,
};

extern const Callback g_AreaRyuDreamShadeUpHandlers[] = {
    Area_RyuDreamShadeUpStart,
    Area_RyuDreamShadeUpStep,
};

extern const Callback g_AreaRyuDreamShadeDownHandlers[] = {
    Area_RyuDreamShadeDownStart,
    Area_RyuDreamShadeDownStep,
};

extern const Callback g_AreaRyuDreamTilesStepHandlers[] = {
    Area_RyuDreamTilesPlace,
    Area_RyuDreamTilesWaitFlag,
    Area_RyuDreamTilesFade,
};

extern const Callback g_AreaStepHandlers__emi_world03_area143_13[] = {
    Area_DragnierRingExpand,
    Area_DragnierRingSweep,
    Area_DragnierRingWait,
};

extern const Callback g_AreaModeHandlers__emi_world03_area143_13[] = {
    Area_SparksStart,
    Area_SparksPour,
    Area_SparksEnd,
};

extern const Callback g_AreaColonyBeamBarrierModeHandlers[] = {
    Area_BeamBarrierStart__emi_world03_area145_14,
    Area_ClearActor__emi_world03_area145_14,
};

extern const Callback g_AreaColonyFenceArcStepHandlers[] = {
    Area_FenceArcWaitIdle,
    Area_PlaySEOnAreaChange,
};

extern const Callback g_AreaSubStepHandlers__emi_world03_area145_14[] = {
    Area_ColonyDropStart,
    Area_ColonyDropFall,
};

extern const Callback g_AreaSubStepHandlers__emi_world03_area151_13[] = {
    Area_RaiseHUDBanner__emi_world03_area151_13,
    Area_CountHUDBannerHold__emi_world03_area151_13,
    Area_StepHUDBannerDown__emi_world03_area151_13,
    Area_SlideHUDBannerLeft__emi_world03_area151_13,
};

extern const Callback g_AreaStepHandlers__emi_world03_area151_13[] = {
    Area_SetScreenBottom__emi_world03_area151_13,
    Area_SlideScreenLeft__emi_world03_area151_13,
    Area_SlideScreenX__emi_world03_area151_13,
    Area_UpdateHUD__emi_world03_area151_13,
};

extern const Callback g_AreaModeHandlers__emi_world03_area151_13[] = {
    Area_ActorNextStep__emi_world03_area151_13,
    Area_Update__emi_world03_area151_13,
};

extern const Callback g_AreaKombinatWorldMapCellTypeStepHandlers[] = {
    Area_WorldMapSelectKeyScript__emi_world03_area151_13,
    Area_WorldMapStartScene__emi_world03_area151_13,
    Area_WidenActor__emi_world03_area151_13,
    Area_RequestRestartOnEntryChange__emi_world03_area151_13,
    Area_ActorZoomOut__emi_world03_area151_13,
};

extern const Callback g_AreaKombinatWorldMapFlockModeHandlers[] = {
    Area_ActorSpawnFlock__emi_world03_area151_13,
    Area_ActorStartFlying__emi_world03_area151_13,
    Area_ActorFly__emi_world03_area151_13,
};

extern const Callback g_AreaDesertMapLeaderStepHandlers[] = {
    Area_DesertMapLeaderStart, Area_DesertMapLeaderProject, Area_DesertMapLeaderControl,
    Area_DesertMapLeaderMove,  Area_DesertMapLeaderTurn,
};

extern const Callback g_AreaDesertMapSkyStepHandlers[] = {
    Area_DesertMapSkyStart,
    Area_DesertMapSkyStep,
};

} // extern "C"
