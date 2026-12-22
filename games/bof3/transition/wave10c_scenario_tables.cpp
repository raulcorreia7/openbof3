#include <bof3/domain/scenario/chapter_stub.hpp>

#include "wave10c_scenario_abi.hpp"

namespace {

using Callback = void (*)();
using ActorCallback = void (*)(bof3::u8* actor, bof3::u8* flags);

extern "C" {
void EMI_PartyLoadArchives(bof3::i32 a, bof3::i32 b, bof3::i32 c, bof3::i32 mode);
void Party_MemberJoin(bof3::i32 char_id);
extern bof3::u8 g_PadStates[];

extern const Callback g_SceneStateHandlers__emi_scenario_scena18_00[];
extern const ActorCallback g_SceneActorDispatch__emi_scenario_scena18_00[];
extern const Callback g_SceneStateHandlers__emi_scenario_scena19_00[];
extern const ActorCallback g_SceneActorDispatch__emi_scenario_scena19_00[];

// Handler table targets for scena03, scena10, and scena17.
void Scene_InitWyndiaChapter(void);
void Scene_ModeEnterArea__emi_scenario_scena03_00(void);
void Scene_ModeRun__emi_scenario_scena03_00(void);
void Scene_PromptBoumoreBurst(void);
void Party_ResetToRyuYoung(void);
void Party_JoinNinaYoung__emi_scenario_scena03_00(void);
void Scene_RemoveNina__emi_scenario_scena03_00(void);

void Scene_PartsWindowsStart(void);
void Scene_PartsWindowsGrow(void);
void Scene_PartsWindowsShow(void);
void Scene_PartsWindowsShrink(void);
void Scene_ClearActor__emi_scenario_scena10_00(void);
void Scene_PartsBoardStart(void);
void Scene_PartsBoardSelect(void);
void Scene_PartsBoardShow(void);

void Scene_EnterSaveMenu(void);
void Scene_UpdateSaveMenu(void);
void Scene_ExitToTitle(void);
void Scene_SetPartyRyuYoungTeepoRei__emi_scenario_scena17_00(void);
void Scene_DispatchIdle__emi_scenario_scena17_00(void);
void Scene_EnterSaveArea(void);
void Scene_EndingSaveSnapshot(void);
void Scene_EndingRunStage(void);
void Scene_EndingStageIdle(void);
void Scene_EndingRunFlyover(void);
void Scene_EndingRunCredits(void);
void Scene_ModeRun__emi_scenario_scena17_00(void);
void Scene_EndingBeginFlyover(void);
void Scene_EndingWaitBGM(void);
void Scene_EndingWaitThenPlayBGM(void);
void Scene_EndingStartPan(void);
void Scene_EndingFadeSnapshot(void);
void Scene_EndingPanApproach(void);
void Scene_EndingTiltCamera(void);
void Scene_EndingPanDunes(void);
void Scene_EndingDropCamera(void);
void Scene_EndingRiseCamera(void);
void Scene_EndingZoomDesert(void);
void Scene_EndingClimbOverlook(void);
void Scene_EndingWaitWalk(void);
void Scene_EndingRiseSky(void);
void Scene_EndingFadeSky(void);
void Scene_EndingEndFlyover(void);
void Scene_StartEndingXA(void);
void Scene_WaitEndingXA(void);
void Scene_EndingRollRun(void);
void Scene_EpilogueBegin(void);
void Scene_EpilogueWaitFade(void);
void Scene_EpilogueOpenIris(void);
void Scene_EpilogueHoldSprout(void);
void Scene_EpilogueWaitSprout(void);
void Scene_EpilogueExpandIris(void);
void Scene_EpilogueFadeIris(void);
void Scene_EpilogueFadeEmblem(void);
void Scene_EpilogueHoldEmblem(void);
void Scene_EpilogueWaitExit(void);
void Scene_EndingStopBGM(void);
void Scene_EndingStartFrontend(void);
void Scene_EndingOpenSaveMenu(void);
} // extern "C"

void mark_debug_actor(void* /*u*/, bof3::u8 slot, bof3::u8 type) noexcept {
    bof3::u8* actor = g_SpawnedActors + (static_cast<bof3::usize>(slot) * bof3::wave10c_abi::kSpawnedStride);
    bof3::wave10c_abi::write_at<bof3::u8>(actor, bof3::wave10c_abi::kSpawnedFlagsOffset,
                                          bof3::domain::scenario::kActorInUse);
    bof3::wave10c_abi::write_at<bof3::u8>(actor, bof3::wave10c_abi::kSpawnedTypeOffset, type);
}

void set_party_young_trio_impl() noexcept {
    bof3::wave10c_abi::HostContext ctx{};
    bof3::wave10c_abi::load_ctx(ctx);
    bof3::domain::scenario::chapter_stub::StubHost h{
        .cursor = &ctx.cursor,
        .load_party_archives = [](void*, bof3::u8 a, bof3::u8 b, bof3::u8 c,
                                  bof3::i32 m) { EMI_PartyLoadArchives(a, b, c, m); },
        .set_party_size =
            [](void*, bof3::u8 s) {
                bof3::wave10c_abi::write_at<bof3::u8>(g_Game, bof3::wave10c_abi::kGamePartySizeOffset, s);
            },
        .member_join = [](void*, bof3::u8 c) { Party_MemberJoin(c); },
    };
    bof3::domain::scenario::chapter_stub::set_party_young_trio(h);
}

} // namespace

extern "C" {

// scena18_00.c
void Scene_SelectFrameHandler1__emi_scenario_scena18_00(void) {
    session_scene_frame()->cursor.mode = 1u;
}
void Scene_ModeEnterArea__emi_scenario_scena18_00(void) {
    session_scene_frame()->cursor.mode = 2u;
}
void Scene_ModeRun__emi_scenario_scena18_00(void) {
    g_SceneStateHandlers__emi_scenario_scena18_00[static_cast<bof3::u8>(session_scene_frame()->cursor.step)]();
}
void Scene_ModeIdle__emi_scenario_scena18_00(void) {}
void Scene_DispatchActor__emi_scenario_scena18_00(bof3::u8* entity) {
    const bof3::u8 index = bof3::wave10c_abi::read_at<bof3::u8>(entity, bof3::wave10c_abi::kActorCallbackOffset);
    g_SceneActorDispatch__emi_scenario_scena18_00[index](entity, g_SceneFlags);
}
void Scene_ActorIdleSlot0__emi_scenario_scena18_00(void) {}
bof3::i8 Scene_Scenario18TestArriveTrigger(bof3::i32 x, bof3::i32 y) {
    return bof3::domain::scenario::chapter_stub::test_trigger_none(x, y);
}
bof3::i8 Scene_Scenario18TestStepTrigger(bof3::i32 x, bof3::i32 y) {
    return bof3::domain::scenario::chapter_stub::test_trigger_none(x, y);
}
void Scene_SetPartyRyuYoungTeepoRei__emi_scenario_scena18_00(void) {
    set_party_young_trio_impl();
}
void Scene_DispatchIdle__emi_scenario_scena18_00(void) {}
extern const Callback g_SceneFrameHandlers__emi_scenario_scena18_00[3] = {
    Scene_SelectFrameHandler1__emi_scenario_scena18_00,
    Scene_ModeEnterArea__emi_scenario_scena18_00,
    Scene_ModeRun__emi_scenario_scena18_00,
};
void Scene_RunFrame__emi_scenario_scena18_00(void) {
    g_SceneFrameHandlers__emi_scenario_scena18_00[session_scene_frame()->cursor.mode]();
}

// scena19_00.c
void Scene_SelectFrameHandler1__emi_scenario_scena19_00(void) {
    session_scene_frame()->cursor.mode = 1u;
}
void Scene_ModeEnterArea__emi_scenario_scena19_00(void) {
    session_scene_frame()->cursor.mode = 2u;
}
void Scene_ModeRun__emi_scenario_scena19_00(void) {
    g_SceneStateHandlers__emi_scenario_scena19_00[static_cast<bof3::u8>(session_scene_frame()->cursor.step)]();
}
void Scene_DebugSpawnActor(void) {
    const bof3::u16 pressed = bof3::wave10c_abi::read_at<bof3::u16>(g_PadStates, 4u);
    bof3::domain::scenario::chapter_stub::try_debug_spawn(
        pressed, [](void*) -> bof3::u8 { return Actor_FindFreeSpawned(); }, &mark_debug_actor, nullptr);
}
void Scene_DispatchActor__emi_scenario_scena19_00(bof3::u8* entity) {
    const bof3::u8 index = bof3::wave10c_abi::read_at<bof3::u8>(entity, bof3::wave10c_abi::kActorCallbackOffset);
    g_SceneActorDispatch__emi_scenario_scena19_00[index](entity, g_SceneFlags);
}
void Scene_ActorIdleSlot0__emi_scenario_scena19_00(void) {}
bof3::i8 Scene_Scenario19TestArriveTrigger(bof3::i32 x, bof3::i32 y) {
    return bof3::domain::scenario::chapter_stub::test_trigger_none(x, y);
}
bof3::i8 Scene_Scenario19TestStepTrigger(bof3::i32 x, bof3::i32 y) {
    return bof3::domain::scenario::chapter_stub::test_trigger_none(x, y);
}
void Scene_SetPartyRyuYoungTeepoRei__emi_scenario_scena19_00(void) {
    set_party_young_trio_impl();
}
void Scene_DispatchIdle__emi_scenario_scena19_00(void) {}
extern const Callback g_SceneFrameHandlers__emi_scenario_scena19_00[3] = {
    Scene_SelectFrameHandler1__emi_scenario_scena19_00,
    Scene_ModeEnterArea__emi_scenario_scena19_00,
    Scene_ModeRun__emi_scenario_scena19_00,
};
void Scene_RunFrame__emi_scenario_scena19_00(void) {
    g_SceneFrameHandlers__emi_scenario_scena19_00[session_scene_frame()->cursor.mode]();
}

// scena03/00/scene_frame_handlers.c
extern const Callback g_SceneFrameHandlers__emi_scenario_scena03_00[3] = {
    Scene_InitWyndiaChapter,
    Scene_ModeEnterArea__emi_scenario_scena03_00,
    Scene_ModeRun__emi_scenario_scena03_00,
};

// scena10/00/scene_actor_mode_handlers.c
extern const Callback g_SceneEntityDispatch__emi_scenario_scena10_00[5] = {
    Scene_PartsWindowsStart,
    Scene_PartsWindowsGrow,
    Scene_PartsWindowsShow,
    Scene_PartsWindowsShrink,
    Scene_ClearActor__emi_scenario_scena10_00,
};
extern const Callback g_SceneActorModeHandlers__emi_scenario_scena10_00[4] = {
    Scene_PartsBoardStart,
    Scene_PartsBoardSelect,
    Scene_PartsBoardShow,
    Scene_ClearActor__emi_scenario_scena10_00,
};

// scena03/00/scene_scenario3_test_cell_trigger_handlers.c
extern const Callback g_SceneWyndiaCellHandlers[1] = {Scene_PromptBoumoreBurst};
extern const Callback g_Scenario03RunHandlers[2] = {Party_ResetToRyuYoung,
                                                    Party_JoinNinaYoung__emi_scenario_scena03_00};
extern const Callback g_Scenario03DispatchHandlers[1] = {Scene_RemoveNina__emi_scenario_scena03_00};

// scena17/00/scene_save_menu_handlers.c
extern const Callback g_SceneSaveMenuStepHandlers[3] = {Scene_EnterSaveMenu, Scene_UpdateSaveMenu, Scene_ExitToTitle};
extern const Callback g_Scenario17RunHandlers[1] = {Scene_SetPartyRyuYoungTeepoRei__emi_scenario_scena17_00};
extern const Callback g_Scenario17DispatchHandlers[1] = {Scene_DispatchIdle__emi_scenario_scena17_00};

// scena17/00/scene_ending_start_handlers.c
extern const Callback g_SceneEndingStartHandlers[3] = {Scene_EnterSaveArea, Scene_EndingSaveSnapshot,
                                                       Scene_EndingRunStage};
extern const Callback g_SceneEndingStageHandlers[4] = {Scene_EndingStageIdle, Scene_EndingRunFlyover,
                                                       Scene_EndingRunCredits, Scene_ModeRun__emi_scenario_scena17_00};
extern const Callback g_EndingFlyoverSteps[16] = {
    Scene_EndingBeginFlyover, Scene_EndingWaitBGM,     Scene_EndingWaitThenPlayBGM, Scene_EndingStartPan,
    Scene_EndingFadeSnapshot, Scene_EndingPanApproach, Scene_EndingTiltCamera,      Scene_EndingPanDunes,
    Scene_EndingDropCamera,   Scene_EndingRiseCamera,  Scene_EndingZoomDesert,      Scene_EndingClimbOverlook,
    Scene_EndingWaitWalk,     Scene_EndingRiseSky,     Scene_EndingFadeSky,         Scene_EndingEndFlyover,
};
extern const Callback g_EndingCreditsSteps[3] = {Scene_StartEndingXA, Scene_WaitEndingXA, Scene_EndingRollRun};
extern const Callback g_SceneStateHandlers__emi_scenario_scena17_00[13] = {
    Scene_EpilogueBegin,      Scene_EpilogueWaitFade,   Scene_EpilogueOpenIris, Scene_EpilogueHoldSprout,
    Scene_EpilogueWaitSprout, Scene_EpilogueExpandIris, Scene_EpilogueFadeIris, Scene_EpilogueFadeEmblem,
    Scene_EpilogueHoldEmblem, Scene_EpilogueWaitExit,   Scene_EndingStopBGM,    Scene_EndingStartFrontend,
    Scene_EndingOpenSaveMenu,
};

} // extern "C"
