namespace {

using Callback = void (*)(void);

extern "C" {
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

} // namespace

extern "C" {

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
