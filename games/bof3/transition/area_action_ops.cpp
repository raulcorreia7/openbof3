#include <bof3/domain/area/action_dispatch.hpp>
#include <bof3/domain/area/action_layout.hpp>
#include <bof3/domain/area/action_steps.hpp>

#include <array>
#include <cstddef>
#include <cstdio>

extern "C" {

void* psx_host_ptr(bof3::u32 address);
void* Port_HookTableBase(const char* name, const volatile void* default_base);
bof3::i64 Port_HookValue(int id, bof3::i64 value, ...);
bof3::i32 PsxBackend_Rand(void);
void Script_DispatchSelector(bof3::i32 selector);
void Actor_SpawnSceneActor(bof3::i32 slot);
void Party_AddZenny(bof3::i32 amount, bof3::i32 mode);
void Actor_SpawnToss(bof3::i32 actor_index);
void UI_MessageRequest(bof3::i32 message_id);

extern bof3::u8* g_CurrentActor;
extern bof3::u8 g_Actors[];
extern bof3::u8 g_SpawnedActors[];
extern bof3::u8 g_Game[];
extern bof3::u8 g_GameArea[];
extern const void* g_AreaLoads[];
extern bof3::area_action::AreaActionFn g_AreaActions[];
extern bof3::u8 g_AreaRuntime[];
extern bof3::u8 g_SysThreads[];
extern bof3::u8 g_FindZenny[];
extern char g_TextVariables[];
extern const char g_AreaActionFindFormat[];
extern bof3::area_action::VoidFn g_AreaActionStepHandlers[bof3::area_action::kActionStepHandlerCount];
extern bof3::area_action::VoidFn g_AreaActionAltStepHandlers[bof3::area_action::kActionStepHandlerCount];
extern bof3::area_action::VoidFn g_AreaActionFadeStepHandlers[bof3::area_action::kActionFadeStepHandlerCount];

void AreaAction_End(void);

} // extern "C"

namespace {

bof3::u8* get_self() {
    auto* spad = static_cast<bof3::u8*>(psx_host_ptr(bof3::area_action::kScratchpadBaseAddr));
    return bof3::area_action::read_ptr<bof3::u8*>(spad + bof3::area_action::kScratchpadSelfOffset);
}

bof3::i64 hook_zenny(bof3::i32 id, bof3::i64 value, bof3::i32 source) {
    return static_cast<bof3::i64>(Port_HookValue(id, value, source));
}

void format_find(bof3::u8 message_id) {
    std::sprintf(g_TextVariables, g_AreaActionFindFormat, message_id);
}

template <bof3::usize N>
std::array<bof3::area_action::VoidFn, N> copy_handlers(const bof3::area_action::VoidFn (&src)[N]) noexcept {
    std::array<bof3::area_action::VoidFn, N> out{};
    for (bof3::usize i = 0u; i < N; ++i) {
        out[i] = src[i];
    }
    return out;
}

bof3::area_action::ActionEnv action_env() noexcept {
    return bof3::area_action::ActionEnv{
        .get_self = &get_self,
        .current_actor = g_CurrentActor,
        .actors_base = g_Actors,
        .spawned_actors = g_SpawnedActors,
        .game = g_Game,
        .sys_threads = g_SysThreads,
        .find_zenny = g_FindZenny,
        .rand_fn = &PsxBackend_Rand,
        .hook_value = &hook_zenny,
        .script_dispatch = &Script_DispatchSelector,
        .spawn_scene_actor = &Actor_SpawnSceneActor,
        .add_zenny = &Party_AddZenny,
        .spawn_toss = &Actor_SpawnToss,
        .format_find = &format_find,
        .message_request = &UI_MessageRequest,
    };
}

void react_step() {
    bof3::area_action::react_action(action_env());
}

} // namespace

extern "C" {

void AreaAction_Run(bof3::i32 step_index) {
    bof3::area_action::run_action(step_index, g_CurrentActor, g_GameArea, g_AreaLoads, g_AreaActions,
                                  &Port_HookTableBase);
}

bof3::i32 Area_GetSceneActorDefId(bof3::i32 index) {
    return bof3::area_action::get_scene_actor_def_id(index, g_AreaRuntime);
}

void AreaAction_UpdateSteps(void) {
    bof3::area_action::dispatch_step(copy_handlers(g_AreaActionStepHandlers), get_self());
}

void AreaAction_ClearPending(void) {
    bof3::area_action::clear_pending(g_CurrentActor);
}

void AreaAction_UpdateFadeSteps(void) {
    bof3::area_action::dispatch_step(copy_handlers(g_AreaActionFadeStepHandlers), get_self());
}

void AreaAction_RollStep(void) {
    bof3::area_action::roll_action(action_env(), bof3::area_action::kRollStepConfig);
}

void AreaAction_RollAltStep(void) {
    bof3::area_action::roll_action(action_env(), bof3::area_action::kRollAltStepConfig);
}

void AreaAction_RollFade(void) {
    bof3::area_action::roll_action(action_env(), bof3::area_action::kRollFadeConfig);
}

void AreaAction_ShowFind(void) {
    bof3::area_action::show_find(action_env());
}

void AreaAction_WaitMessageFade(void) {
    bof3::area_action::wait_message_fade(action_env());
}

void AreaAction_Fade(void) {
    bof3::area_action::step_fade(action_env());
}

void AreaAction_ShowSmallZenny(void) {
    bof3::area_action::show_fixed_zenny(action_env(), 2u);
}

void AreaAction_ShowLargeZenny(void) {
    bof3::area_action::show_fixed_zenny(action_env(), 5u);
}

void AreaAction_End(void) {
    bof3::area_action::end_action(action_env());
}

void AreaAction_WaitMessage(void) {
    bof3::area_action::wait_message_end(action_env());
}

void AreaAction_UpdateReact(void) {
    const std::array<bof3::area_action::VoidFn, bof3::area_action::kReactHandlerCount> handlers{
        &react_step,
        &AreaAction_End,
    };
    bof3::area_action::dispatch_step(handlers, get_self());
}

void AreaAction_None(void) {
    bof3::area_action::clear_pending(g_CurrentActor);
}

void AreaAction_UpdateAltSteps(void) {
    bof3::area_action::dispatch_step(copy_handlers(g_AreaActionAltStepHandlers), get_self());
}

} // extern "C"
