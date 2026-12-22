#include <bof3/domain/area/action_dispatch.hpp>
#include <bof3/domain/area/action_layout.hpp>
#include <bof3/domain/area/action_steps.hpp>

#include <array>
#include <cstring>
#include <doctest/doctest.h>
#include <string>
#include <utility>
#include <vector>

namespace {

using bof3::i32;
using bof3::u16;
using bof3::u8;
using namespace bof3::area_action;

struct MockState {
    std::array<u8, 0x100> self{};
    std::array<u8, kActorStride * 4> actors{};
    std::array<u8, kSpawnedActorStride * 4> spawned{};
    std::array<u8, 0x410> game{};
    std::array<u8, 0x140> sys_threads{};
    std::array<u8, 8> find_zenny{0, 0, 2, 5, 0, 0, 0, 0};
    i32 rand_val = 0;
    i32 hooked_zenny_id = -1;
    bof3::i64 hooked_zenny_in = -1;
    i32 hooked_zenny_src = -1;
    std::vector<i32> dispatches;
    std::vector<i32> spawned_slots;
    std::vector<std::pair<i32, i32>> zenny_adds;
    std::vector<i32> toss_indices;
    std::vector<u8> formats;
    std::vector<i32> msg_requests;
    std::vector<std::string> events;
};

MockState* g_mock = nullptr;

u8* mock_get_self() {
    return g_mock->self.data();
}
i32 mock_rand() {
    return g_mock->rand_val;
}
bof3::i64 mock_hook_value(i32 id, bof3::i64 value, i32 source) {
    g_mock->hooked_zenny_id = id;
    g_mock->hooked_zenny_in = value;
    g_mock->hooked_zenny_src = source;
    g_mock->events.emplace_back("hook");
    return value + 100;
}
void mock_dispatch(i32 sel) {
    g_mock->dispatches.push_back(sel);
    g_mock->events.emplace_back("dispatch");
}
void mock_spawn_scene(i32 slot) {
    g_mock->spawned_slots.push_back(slot);
    g_mock->events.emplace_back("spawn");
}
void mock_add_zenny(i32 amount, i32 mode) {
    g_mock->zenny_adds.emplace_back(amount, mode);
    g_mock->events.emplace_back("zenny");
}
void mock_spawn_toss(i32 idx) {
    g_mock->toss_indices.push_back(idx);
    g_mock->events.emplace_back("toss");
}
void mock_format(u8 msg) {
    g_mock->formats.push_back(msg);
}
void mock_msg_req(i32 id) {
    g_mock->msg_requests.push_back(id);
}

ActionEnv make_env(MockState& state, bof3::usize current_actor_index = 2u) {
    g_mock = &state;
    return ActionEnv{
        .get_self = &mock_get_self,
        .current_actor = state.actors.data() + current_actor_index * kActorStride,
        .actors_base = state.actors.data(),
        .spawned_actors = state.spawned.data(),
        .game = state.game.data(),
        .sys_threads = state.sys_threads.data(),
        .find_zenny = state.find_zenny.data(),
        .rand_fn = &mock_rand,
        .hook_value = &mock_hook_value,
        .script_dispatch = &mock_dispatch,
        .spawn_scene_actor = &mock_spawn_scene,
        .add_zenny = &mock_add_zenny,
        .spawn_toss = &mock_spawn_toss,
        .format_find = &mock_format,
        .message_request = &mock_msg_req,
    };
}

TEST_CASE("area_action_ops run_action hooks area_loads for custom index and uses builtins for 127") {
    static int hook_calls = 0;
    static std::pair<i32, i32> last_call{-1, -1};
    static std::array<u8, 0x80> area_record{};
    static std::array<AreaActionFn, 4> scripts{};
    static std::array<const void*, 2> loads{nullptr, area_record.data()};
    static std::array<AreaActionFn, 4> builtins{};

    hook_calls = 0;
    last_call = {-1, -1};
    scripts[3] = [](i32 s, i32 idx) { last_call = {s, idx}; };
    builtins[2] = [](i32 s, i32 idx) { last_call = {s + 100, idx}; };
    AreaActionFn* script_ptr = scripts.data();
    std::memcpy(area_record.data() + kAreaLoadScriptsOffset, static_cast<const void*>(&script_ptr), sizeof(script_ptr));

    std::array<u8, 0xB0> actor{};
    std::array<u8, 4> game_area{};
    write_u16(game_area.data(), 1u);

    auto hook_fn = [](const char*, const volatile void* base) -> void* {
        ++hook_calls;
        return const_cast<void*>(base);
    };

    actor[kActorActionIndexOffset] = 0x83u; // rolled bit masked off -> 3
    run_action(9, actor.data(), game_area.data(), loads.data(), builtins.data(), hook_fn);
    CHECK(hook_calls == 1);
    CHECK(last_call == std::pair<i32, i32>{9, 3});

    actor[kActorActionIndexOffset] = 0xFFu; // masked off -> 127 (builtin)
    run_action(2, actor.data(), game_area.data(), loads.data(), builtins.data(), hook_fn);
    CHECK(hook_calls == 1); // no table hook on builtin path
    CHECK(last_call == std::pair<i32, i32>{102, 127});

    // Null area load returns cleanly without crashing.
    write_u16(game_area.data(), 0u);
    actor[kActorActionIndexOffset] = 3u;
    last_call = {-1, -1};
    run_action(1, actor.data(), game_area.data(), loads.data(), builtins.data(), hook_fn);
    CHECK(hook_calls == 2);
    CHECK(last_call == std::pair<i32, i32>{-1, -1});
}

TEST_CASE("area_action_ops get_scene_actor_def_id reads u16 at stride 8") {
    std::array<u8, kSceneActorDefStride * 4> defs{};
    write_u16(defs.data() + 2 * kSceneActorDefStride, 0x1234u);
    std::array<u8, 0x10> runtime{};
    u8* ptr = defs.data();
    std::memcpy(runtime.data() + kAreaRuntimeDefsOffset, static_cast<const void*>(&ptr), sizeof(ptr));
    CHECK(get_scene_actor_def_id(2, runtime.data()) == 0x1234);
}

TEST_CASE("area_action_ops roll_action preserves Port_HookValue order and fade tint") {
    MockState state{};
    state.game[kGameLeaderFacingOffset] = 1u;
    state.rand_val = 5; // small zenny branch
    auto env = make_env(state, 2u);
    roll_action(env, kRollStepConfig);

    CHECK(state.events == std::vector<std::string>{"dispatch", "spawn", "hook", "zenny", "toss"});
    CHECK(state.dispatches == std::vector<i32>{5}); // (1 ^ 4) & 7
    CHECK(state.hooked_zenny_id == kHookZennyGain);
    CHECK(state.hooked_zenny_in == 2);
    CHECK(state.hooked_zenny_src == kHookZennyRollSource);
    CHECK(state.zenny_adds == std::vector<std::pair<i32, i32>>{{102, 0}});
    CHECK(state.toss_indices == std::vector<i32>{2});
    CHECK(state.self[kActorStepVarOffset] == kStepSmallFind);
    CHECK((env.current_actor[kActorActionIndexOffset] & kActionIndexRolledFlag) != 0u);
    CHECK((read_u16(state.game.data() + kGameFlagsOffset) & kGameFlagScriptActive) != 0u);

    // Repeat roll with rolled flag already set and fade config.
    MockState fade_state{};
    fade_state.self[kActorOptionFlagsOffset] = kActorOptRouteLocked;
    fade_state.actors[2 * kActorStride + kActorActionIndexOffset] = kActionIndexRolledFlag;
    fade_state.rand_val = 4; // < 8 -> miss_actor_slot (3)
    auto fade_env = make_env(fade_state, 2u);
    roll_action(fade_env, kRollFadeConfig);
    CHECK(fade_state.dispatches.empty());
    CHECK(fade_state.spawned_slots == std::vector<i32>{3});
    CHECK(fade_state.self[kActorStepVarOffset] == kFadeStepSmallFind);
    CHECK(fade_state.self[kActorTintROffset] == kFadeTintStart);
    CHECK(fade_state.self[kActorTintGOffset] == kFadeTintStart);
    CHECK(fade_state.self[kActorTintBOffset] == kFadeTintStart);
}

TEST_CASE("area_action_ops step_fade steps tint channels then finishes when r hits 0") {
    MockState state{};
    state.self[kActorTintROffset] = 0xF0u;
    state.self[kActorTintGOffset] = 0xB0u;
    state.self[kActorTintBOffset] = 0xC0u;
    state.self[kActorDirectionOffset] = 6u;
    state.self[kActorStepVarOffset] = kStepFade;
    CHECK(kActorStride == 0xA8u);
    state.actors[2 * kActorStride + kActorInteractionOffset] = kActorInteractionPending;
    write_u16(state.game.data() + kGameFlagsOffset, kGameFlagScriptActive | 0x0002u);

    auto env = make_env(state, 2u);
    step_fade(env);
    CHECK(state.self[kActorTintROffset] == 0x00u);
    CHECK(state.self[kActorTintGOffset] == 0xC0u);
    CHECK(state.self[kActorTintBOffset] == 0xD0u);
    CHECK(state.dispatches.empty());

    step_fade(env);
    CHECK(state.dispatches == std::vector<i32>{6});
    CHECK((env.current_actor[kActorInteractionOffset] & kActorInteractionPending) == 0u);
    CHECK(read_u16(state.game.data() + kGameFlagsOffset) == 0x0002u);
    CHECK(state.self[kActorStepVarOffset] == kStepRoll);
}

TEST_CASE("area_action_ops show_find, wait_message, and react_action follow state transitions") {
    MockState state{};
    state.self[kActorParamSlotOffset] = 1u;
    state.self[kActorStepVarOffset] = 2u; // find_zenny[2] == 2
    auto env = make_env(state, 1u);

    show_find(env);
    CHECK(state.formats == std::vector<u8>{2u});
    CHECK(state.msg_requests == std::vector<i32>{kMsgSystemFoundZenny});
    CHECK(state.sys_threads[kSysThreadRequestOffset] == kGameRequestMessage);
    CHECK(state.self[kActorStepVarOffset] == kStepMessage);

    wait_message_fade(env);
    CHECK(state.self[kActorStepVarOffset] == kStepMessage);
    state.sys_threads[kSysThreadRequestOffset] = 0u;
    wait_message_fade(env);
    CHECK(state.self[kActorStepVarOffset] == kStepFade);

    // Spawned actor in use blocks show_fixed_zenny and end_action.
    state.spawned[1u * kSpawnedActorStride] = kActorInUseFlag;
    state.formats.clear();
    show_fixed_zenny(env, 5u);
    CHECK(state.formats.empty());
    end_action(env);
    CHECK(state.self[kActorStepVarOffset] == kStepFade);

    // React chooses slot 2 when choice >= 7, slot 3 otherwise.
    state.rand_val = 7;
    react_action(env);
    CHECK(state.spawned_slots == std::vector<i32>{2});
    CHECK(state.self[kActorStepVarOffset] == 1u);
}

} // namespace
