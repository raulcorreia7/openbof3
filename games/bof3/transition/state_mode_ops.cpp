#include <bof3/state_mode_ops.hpp>

#include "session_scene_frame.h"

namespace {

constexpr bof3::u32 kScratchpadBaseAddr = 0x1F800000u;
constexpr bof3::usize kScratchSelfOffset = 0x48u;
constexpr bof3::usize kAreaCameraMotionMoving = 0x0Au;
constexpr bof3::usize kGameWalkFlagsOffset = 0x3FEu;

extern "C" {
void* psx_host_ptr(bof3::u32 address);
bof3::u8 GFX_PaletteAllocFade(bof3::u8* target, bof3::i32 r, bof3::i32 g, bof3::i32 b, bof3::i32 mode);
void GFX_PaletteFreeFade(bof3::u8 slot);
void AreaAction_Run(bof3::u8 character_id);
void Game_BattleScrollToLeader(void);
void Game_BattleRunPartyAnims(void);
void Actor_RunInteractions(void);
void Area_RunLoadingFrame(void);
bof3::i32 EMI_IsReady(void);
void Party_BattlersBuild(bof3::u8 order);
void Game_BattlePlaceFieldMembers(void);
bof3::i32 Area_HeightSample(bof3::i32 x, bof3::i32 y);
void Area_ScrollAdvance(bof3::i32 height);
void SsSepReplay(bof3::i16 voice, bof3::i16 sequence);
void SND_SeqSetVolume(bof3::u16 voice, bof3::i32 sequence, bof3::i32 vol, bof3::i32 ticks);
void SND_SeqFadeIn(bof3::u16 voice, bof3::i32 sequence, bof3::i32 vol, bof3::i32 ticks);
void Area_EncounterRollThreshold(bof3::i32 rate);
void Game_UpdatePostBattleProgress(void);
void Game_CameraOrbitByPad(void);
void Game_EaseCameraToRest(void);
void Game_SetScriptActive(void);
void Game_ClearScriptActive(void);
void Scene_SetupParty(bof3::u8 arg);
void Game_RequestAreaChange(bof3::i32 area_id, bof3::i32 x, bof3::i32 y, bof3::i32 entry_flags);
void SYS_ClearFlag(bof3::u8* table, bof3::i32 bit);
bof3::i32 SYS_TestFlag(const bof3::u8* table, bof3::i32 bit);
bof3::i32 Item_Count(bof3::i32 category, bof3::i32 item_id, bof3::i32 mode);
void UI_MessageStartArea(bof3::i32 message_id);
void session_steps_set(bof3::u16 steps);

extern bof3::u8* g_CurrentActor;
extern bof3::u8 g_PaletteFades[];
extern bof3::state_mode_ops::VoidFn g_GameFadeWhiteStepHandlers[];
extern bof3::state_mode_ops::VoidFn g_GameFadeBlackStepHandlers[];
extern bof3::u8 g_Game[];
extern bof3::u8 g_Battle[];
extern bof3::u8 g_SaveData[];
extern bof3::u8 g_GameArea[];
extern bof3::u8 g_AreaCamera[];
extern bof3::u8 g_AreaCameraMotion[];
extern bof3::u8 g_AreaDrawMode;
extern bof3::u8 D_80148A50[];
extern const bof3::u8 D_8018E268[];
extern const bof3::i8 g_SelectionEffectVoices[];
extern const bof3::u8 g_BGMTracks[];
extern bof3::u8 g_SysThreads[];
extern const bof3::u8 s_ScenarioStateStepArgs[];
} // extern "C"

bof3::u8* get_self() noexcept {
    const auto* slot = static_cast<const bof3::u8*>(psx_host_ptr(kScratchpadBaseAddr)) + kScratchSelfOffset;
    bof3::u8* ptr = nullptr;
    std::memcpy(&ptr, slot, sizeof(ptr));
    return ptr;
}

bof3::u16* game_mode_ptr() noexcept {
    return reinterpret_cast<bof3::u16*>(g_SysThreads + bof3::state_mode_ops::kSysThread0StateOffset);
}

bof3::u16* game_substate_ptr() noexcept {
    return reinterpret_cast<bof3::u16*>(g_SysThreads + bof3::state_mode_ops::kSysThread0SubstateOffset);
}

bof3::u8* game_request_ptr() noexcept {
    return g_SysThreads + bof3::state_mode_ops::kSysThread0RequestOffset;
}

bof3::u16* walk_flags_ptr() noexcept {
    return reinterpret_cast<bof3::u16*>(g_Game + kGameWalkFlagsOffset);
}

void start_message(bof3::i32 message_id) {
    UI_MessageStartArea(message_id);
}

} // namespace

extern "C" {

void Game_FadeDispatchWhite(void) {
    bof3::state_mode_ops::guard_and_dispatch_fade(get_self(), g_CurrentActor, g_PaletteFades,
                                                  bof3::state_mode_ops::kActorInteractionFadeWhite,
                                                  g_GameFadeWhiteStepHandlers, &GFX_PaletteFreeFade);
}

void Game_FadeStartWhite(void) {
    bof3::state_mode_ops::fade_start_white(get_self(), g_CurrentActor, &GFX_PaletteAllocFade);
}

void Game_FadeWhiteUpdate(void) {
    bof3::state_mode_ops::fade_update_white(get_self(), g_CurrentActor, g_PaletteFades, &GFX_PaletteFreeFade);
}

void Game_FadeDispatchBlack(void) {
    bof3::state_mode_ops::guard_and_dispatch_fade(get_self(), g_CurrentActor, g_PaletteFades,
                                                  bof3::state_mode_ops::kActorInteractionFadeBlack,
                                                  g_GameFadeBlackStepHandlers, &GFX_PaletteFreeFade);
}

void Game_FadeStartBlack(void) {
    bof3::state_mode_ops::fade_start_black(get_self(), g_CurrentActor, &GFX_PaletteAllocFade);
}

void Game_FadeBlackUpdate(void) {
    bof3::state_mode_ops::fade_update_black(get_self(), g_CurrentActor, g_CurrentActor, g_PaletteFades,
                                            &GFX_PaletteFreeFade);
}

void Game_RunAreaAction(void) {
    bof3::state_mode_ops::run_area_action(get_self(), g_CurrentActor, g_CurrentActor, g_Game, &AreaAction_Run);
}

void Game_ScrollToParty(void) {
    Game_BattleScrollToLeader();
    Game_BattleRunPartyAnims();
    Actor_RunInteractions();
    Area_RunLoadingFrame();
    ++(*game_substate_ptr());
}

void Game_ReturnFromBattle(void) {
    const bof3::state_mode_ops::ReturnFromBattleContext ctx{
        .battle = g_Battle,
        .save_data = g_SaveData,
        .area_camera = g_AreaCamera,
        .area_camera_moving = g_AreaCameraMotion + kAreaCameraMotionMoving,
        .area_draw_mode = &g_AreaDrawMode,
        .set_encounter_steps = &session_steps_set,
        .game_mode = game_mode_ptr(),
        .game_entry_substate = game_substate_ptr(),
        .game_request = game_request_ptr(),
        .seq_state_dst = D_80148A50,
        .seq_state_src = D_8018E268,
        .sep_voices = g_SelectionEffectVoices,
        .bgm_tracks = g_BGMTracks,
        .emi_is_ready = &EMI_IsReady,
        .build_party = &Party_BattlersBuild,
        .place_field_members = &Game_BattlePlaceFieldMembers,
        .height_sample = &Area_HeightSample,
        .scroll_advance = &Area_ScrollAdvance,
        .sep_replay = &SsSepReplay,
        .seq_set_vol = &SND_SeqSetVolume,
        .seq_fade_in = &SND_SeqFadeIn,
        .encounter_roll = &Area_EncounterRollThreshold,
        .update_post_battle = &Game_UpdatePostBattleProgress,
        .run_party_anims = &Game_BattleRunPartyAnims,
        .run_interactions = &Actor_RunInteractions,
        .run_loading_frame = &Area_RunLoadingFrame,
    };
    bof3::state_mode_ops::return_from_battle(ctx);
}

void Game_CameraLookUpdate(void) {
    bof3::state_mode_ops::camera_look_update(*game_substate_ptr(), g_AreaCamera, g_SysThreads, &Game_CameraOrbitByPad,
                                             &Game_EaseCameraToRest, &Area_RunLoadingFrame);
}

void Scene_RunMineEntry(void) {
    const bof3::state_mode_ops::MineEntryContext ctx{
        .save_data = g_SaveData,
        .script_vars = session_scene_frame()->variables.bytes,
        .game_request = game_request_ptr(),
        .step_args = s_ScenarioStateStepArgs,
        .set_script_active = &Game_SetScriptActive,
        .clear_script_active = &Game_ClearScriptActive,
        .setup_party = &Scene_SetupParty,
        .request_area_change = &Game_RequestAreaChange,
        .clear_flag = &SYS_ClearFlag,
    };
    bof3::state_mode_ops::scene_run_mine_entry(ctx);
}

void WorldMap_RunFairyEntry(void) {
    const bof3::state_mode_ops::FairyEntryContext ctx{
        .save_data = g_SaveData,
        .game_state = g_Game,
        .game_area = g_GameArea,
        .game_request = game_request_ptr(),
        .area_walk_flags = walk_flags_ptr(),
        .set_script_active = &Game_SetScriptActive,
        .clear_script_active = &Game_ClearScriptActive,
        .item_count = &Item_Count,
        .start_message = &start_message,
        .test_flag = &SYS_TestFlag,
        .request_area_change = &Game_RequestAreaChange,
    };
    bof3::state_mode_ops::world_map_run_fairy_entry(ctx);
}

} // extern "C"
