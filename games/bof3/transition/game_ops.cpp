#include <bof3/domain/field/area_triggers.hpp>
#include <bof3/domain/state/boot_loader.hpp>
#include <bof3/domain/state/record_io.hpp>
#include <bof3/domain/state/scenario_dispatch.hpp>
#include <bof3/domain/state/scene_events.hpp>

#include "session_scenario_conditions.h"
#include "session_scenario_variables.h"
#include "session_scene_frame.h"

#include <cstdio>
#include <cstring>

namespace field = bof3::domain::field;
namespace state = bof3::domain::state;

extern "C" {

void* Port_HookTableBase(const char* name, const volatile void* default_base);
void* psx_host_ptr(bof3::u32 addr);

void UI_TextDrawGlyphString(bof3::i32 x, bof3::i32 y, bof3::i32 mode, const bof3::u8* text);
void SYS_ThreadWait(bof3::u32 ticks);
void Actor_Clear();
bof3::u8 Actor_FindFreeSpawned();
void SYS_ClearFlag(bof3::u8* flags, bof3::u32 bit);
void SYS_SetFlag(bof3::u8* flags, bof3::u32 bit);
bof3::i32 SYS_TestFlag(const bof3::u8* flags, bof3::u32 bit);
bof3::u8 Area_CellGetCode(bof3::i32 x, bof3::i32 y);
void Game_RequestAreaChange(bof3::u16 area_id, bof3::i32 x, bof3::i32 y, bof3::i32 facing);
const char* UI_MessageGetText(bof3::i32 id);
void UI_MessageRequest(bof3::i32 id);
void SND_BGMPause(bof3::i32 bgm_id);
void SND_BGMResume(bof3::i32 bgm_id);
void SND_XAStartStream(bof3::i32 stream, bof3::i32 channel);
bof3::u8 SND_XAIsIdle();

bof3::i8 func_801F3400__emi_etc_game_00(bof3::i32 x, bof3::i32 y);
bof3::i8 func_801F4C28__emi_etc_game_00(bof3::i32 x, bof3::i32 y);
bof3::i8 func_801F4140__emi_etc_game_00(bof3::i32 x, bof3::i32 y);
bof3::i8 func_801F4108__emi_etc_game_00(bof3::i32 x, bof3::i32 y);
bof3::i8 func_801F48B4__emi_etc_game_00(bof3::i32 x, bof3::i32 y);
bof3::i8 func_801F3A28__emi_etc_game_00();
bof3::i8 func_801F3EBC__emi_etc_game_00();
bof3::i8 func_801F4DF8__emi_etc_game_00(bof3::i32 x, bof3::i32 y);

extern const bof3::u8 g_SysMissingFileText[];
extern const char g_SysFileIdFormat[];
extern char g_UITextFormatBuffer[];
extern bof3::u8 g_Game[];
extern bof3::u8 g_GameArea[];
extern bof3::u8 g_SaveData[];
extern bof3::u8 g_SysThreads[];
extern bof3::u8* g_ScriptActor;
extern char g_TextVariables[];
extern bof3::u8 g_SpawnedActors[];
extern bof3::u8 g_AreaHooks[];
extern const bof3::u8 s_EventFlagsReset[];
extern const void* g_ScenarioHandlers[];
extern const state::VoidFn g_SceneStepHandlers[];
extern const state::VoidFn g_SceneEvents[];
extern const state::SceneObjectFn g_SceneObjects[];
extern bof3::u8 g_ScriptScenarioId;

} // extern "C"

namespace {

constexpr bof3::u32 kScratchPadBase = 0x1F800000u;
constexpr bof3::usize kSelfActorOffset = 0x48u;

bof3::u8* scratchpad() noexcept {
    return static_cast<bof3::u8*>(psx_host_ptr(kScratchPadBase));
}

void** self_actor_slot() noexcept {
    return reinterpret_cast<void**>(scratchpad() + kSelfActorOffset);
}

void format_missing_id(char* out, const char* fmt, bof3::u8 b0, bof3::u8 b1, bof3::u8 b2) {
    std::sprintf(out, fmt, static_cast<int>(b0), static_cast<int>(b1), static_cast<int>(b2));
}

bof3::u8 script_slot(const bof3::u8* operand) noexcept {
    return static_cast<bof3::u8>((operand[0] >> 2) & 0x03u);
}

bof3::u8* scene_frame_bytes() noexcept {
    return reinterpret_cast<bof3::u8*>(session_scene_frame());
}

void dispatch_scene_object_adapter(void* actor) {
    state::dispatch_scene_object(static_cast<bof3::u8*>(actor), g_SceneObjects, g_SaveData);
}

bof3::i8 call_area_adapter(bof3::i32 x, bof3::i32 y) {
    return field::call_area(x, y, g_GameArea, g_AreaHooks);
}

void update_scene_adapter() {
    state::update_scene(g_SceneStepHandlers, g_SaveData);
}

void clear_script_active_adapter() {
    state::clear_script_active(scene_frame_bytes(), g_Game);
}

} // namespace

extern "C" {

void SYS_ShowFileNotFound() {
    for (;;) {
        const bof3::u8* pad = scratchpad();
        state::show_file_not_found_step(g_SysMissingFileText, g_SysFileIdFormat, g_UITextFormatBuffer, pad,
                                        &UI_TextDrawGlyphString, &format_missing_id, &SYS_ThreadWait);
    }
}

void Game_ClearScriptActive() {
    clear_script_active_adapter();
}

bof3::u8* Game_SetScriptActive() {
    return state::set_script_active(scene_frame_bytes(), g_Game);
}

void Game_ScenarioUpdate() {
    state::scenario_update(static_cast<const void*>(g_ScenarioHandlers), scene_frame_bytes(), &Port_HookTableBase,
                           &update_scene_adapter);
}

void Game_ScenarioDispatchRecord(void* record) {
    state::scenario_dispatch_record(static_cast<bof3::u8*>(record), static_cast<const void*>(g_ScenarioHandlers),
                                    scene_frame_bytes(), &Port_HookTableBase, &dispatch_scene_object_adapter);
}

bof3::i8 Game_CallArea(bof3::i32 handler_x, bof3::i32 handler_y) {
    return call_area_adapter(handler_x, handler_y);
}

bof3::i32 Game_ScenarioCall(bof3::u16 handler_arg0, bof3::u16 handler_arg1) {
    return state::scenario_call(handler_arg0, handler_arg1, self_actor_slot(),
                                static_cast<const void*>(g_ScenarioHandlers), scene_frame_bytes(), &Port_HookTableBase,
                                &call_area_adapter);
}

bof3::i8 Game_FindAreaTrigger(bof3::u8* entry, bof3::u8 count, bof3::u16 x, bof3::u16 y) {
    return field::find_area_trigger(entry, count, x, y, g_GameArea, g_Game);
}

void Game_UpdateScene() {
    update_scene_adapter();
}

void Scene_DispatchObject(void* record) {
    dispatch_scene_object_adapter(record);
}

bof3::i32 Scene_DefaultHandler() {
    return state::default_scene_handler(scene_frame_bytes());
}

void Scene_StepToggleLock() {
    auto* self = static_cast<bof3::u8*>(*self_actor_slot());
    state::step_toggle_lock(self, g_SaveData, &SYS_ClearFlag, &Actor_Clear);
}

void Scene_StartToggleLock(bof3::i32 frames) {
    state::start_toggle_lock(frames, g_SpawnedActors, g_SaveData, &Actor_FindFreeSpawned, &SYS_SetFlag);
}

void Scene_ResetEventState() {
    state::reset_event_state(g_SaveData, s_EventFlagsReset);
}

void Scene_UpdateEvent() {
    state::update_event(g_SceneEvents, g_SaveData);
}

void Scene_StepIdle() {}

bof3::i32 Scene_TestReturnPoint(bof3::i32 candidate_x, bof3::i32 candidate_y) {
    return field::test_return_point(candidate_x, candidate_y, g_GameArea, g_SaveData, &Area_CellGetCode, &SYS_TestFlag,
                                    &SYS_ClearFlag, &Game_RequestAreaChange)
               ? 1
               : 0;
}

bof3::i8 Scene_RunReturnPointHook(bof3::i32 handler_x, bof3::i32 handler_y) {
    const field::ReturnPointHooks hooks{
        .momo_first_floor = &func_801F3400__emi_etc_game_00,
        .momo_top = &func_801F4C28__emi_etc_game_00,
        .relay_platform = &func_801F4140__emi_etc_game_00,
        .caer_xhan_lift = &func_801F4108__emi_etc_game_00,
        .myria_workers = &func_801F48B4__emi_etc_game_00,
        .myria_heal = &func_801F3A28__emi_etc_game_00,
        .myria_plant_room = &func_801F3EBC__emi_etc_game_00,
        .myria_after_samples = &func_801F4DF8__emi_etc_game_00,
    };
    return field::run_return_point_hook(handler_x, handler_y, g_GameArea, hooks);
}

void Scene_RunGeneFound() {
    const state::GeneFoundOps ops{
        .set_flag = &SYS_SetFlag,
        .get_message_text = &UI_MessageGetText,
        .request_message = &UI_MessageRequest,
        .bgm_pause = &SND_BGMPause,
        .bgm_resume = &SND_BGMResume,
        .xa_start = &SND_XAStartStream,
        .xa_is_idle = &SND_XAIsIdle,
        .clear_script_active = &clear_script_active_adapter,
    };
    state::run_gene_found(g_SaveData, g_SysThreads, g_ScriptActor, g_TextVariables, ops);
}

bof3::u8 Game_IsScenarioEqual(bof3::u8** cursor) {
    return static_cast<bof3::u8>(session_scenario_equal(**cursor, scene_frame_bytes()[0]));
}

bof3::u8 Game_IsAreaEqual(bof3::u8** cursor) {
    return static_cast<bof3::u8>(
        session_scenario_area_equal(**cursor, state::read_at<bof3::u16>(g_GameArea, state::kGameAreaIdOffset)));
}

bof3::u8 Game_TestSceneFlag(bof3::u8** cursor) {
    const bof3::u8 bit = **cursor;
    const bof3::u8* row = state::scene_flag_row(g_SaveData, g_ScriptScenarioId, bit);
    if (row == nullptr) {
        return 0u;
    }
    return static_cast<bof3::u8>(session_scenario_scene_flag(row, bit));
}

bof3::u8 Game_IsScenarioStateEqual(bof3::u8** cursor) {
    return static_cast<bof3::u8>(session_scenario_state_equal(**cursor, scene_frame_bytes()[4]));
}

bof3::u8 Game_IsCellTypeEqual(bof3::u8** cursor) {
    return static_cast<bof3::u8>(
        session_scenario_cell_type_equal(**cursor, g_GameArea[state::kGameAreaCellTypeOffset]));
}

bof3::u8 Game_TestScenarioFlag(bof3::u8** cursor) {
    return static_cast<bof3::u8>(session_scenario_flag(**cursor, scene_frame_bytes()[1]));
}

bof3::u8 Game_IsLeaderEqual(bof3::u8** cursor) {
    return static_cast<bof3::u8>(session_scenario_leader_equal(**cursor, g_Game[state::kGameLeaderCharIdOffset]));
}

bof3::u8 Game_TestEventFlag(bof3::u8** cursor) {
    return static_cast<bof3::u8>(session_scenario_event_flag(g_SaveData + state::kSaveSceneEventFlagsOffset, **cursor));
}

bof3::u8 Game_IsScenarioAtMost(bof3::u8** cursor) {
    return static_cast<bof3::u8>(session_scenario_at_most(**cursor, scene_frame_bytes()[0]));
}

bof3::u8 Game_IsScriptVar0Equal(bof3::u8** cursor) {
    return static_cast<bof3::u8>(session_script_equal(0u, scene_frame_bytes()[0x10], **cursor));
}

bof3::u8 Game_IsScriptVar1Equal(bof3::u8** cursor) {
    return static_cast<bof3::u8>(session_script_equal(1u, scene_frame_bytes()[0x11], **cursor));
}

bof3::u8 Game_IsScriptVar2Equal(bof3::u8** cursor) {
    return static_cast<bof3::u8>(session_script_equal(2u, scene_frame_bytes()[0x12], **cursor));
}

bof3::u8 Game_IsScriptVar3Equal(bof3::u8** cursor) {
    return static_cast<bof3::u8>(session_script_equal(3u, scene_frame_bytes()[0x13], **cursor));
}

bof3::i32 Game_ScriptVarSet(bof3::u8* operand) {
    const bof3::u8 slot = script_slot(operand);
    bof3::u8* var = &scene_frame_bytes()[0x10 + slot];
    *var = session_script_assign(slot, *var, operand[1]);
    return 1;
}

bof3::i32 Game_ScriptVarIsEqual(bof3::u8* operand) {
    const bof3::u8 slot = script_slot(operand);
    return session_script_equal(slot, scene_frame_bytes()[0x10 + slot], operand[1]) != 0 ? 1 : -1;
}

bof3::i32 Game_ScriptVarInc(bof3::u8* operand) {
    const bof3::u8 slot = script_slot(operand);
    bof3::u8* var = &scene_frame_bytes()[0x10 + slot];
    *var = session_script_increment(slot, *var);
    return 0;
}

bof3::i32 Game_TestNever(bof3::u8* operand) {
    (void)operand;
    return 0;
}

} // extern "C"
