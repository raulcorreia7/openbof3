#include <bof3/domain/field/area_triggers.hpp>
#include <bof3/domain/state/boot_loader.hpp>
#include <bof3/domain/state/record_io.hpp>
#include <bof3/domain/state/scenario_dispatch.hpp>
#include <bof3/domain/state/scene_entries.hpp>
#include <bof3/domain/state/scene_events.hpp>

#include <array>
#include <cstring>
#include <doctest/doctest.h>
#include <string>
#include <vector>

namespace {

using bof3::i16;
using bof3::i32;
using bof3::i8;
using bof3::u16;
using bof3::u32;
using bof3::u8;
using namespace bof3::domain::field;
using namespace bof3::domain::state;

struct CallLog {
    std::vector<std::string> events;
    i32 last_area_x = 0;
    i32 last_area_y = 0;
    u16 last_change_area = 0;
    i32 last_change_x = 0;
    i32 last_change_y = 0;
    i32 last_change_facing = 0;
    u8 xa_idle = 1;
    i32 flag_set_result = 1;
    std::string formatted;
    std::string last_glyph_text;
};

CallLog* g_log = nullptr;

void record_glyph(i32 x, i32 y, i32 mode, const u8* text) {
    g_log->events.push_back("glyph:" + std::to_string(x) + "," + std::to_string(y) + "," + std::to_string(mode));
    g_log->last_glyph_text = reinterpret_cast<const char*>(text);
}

void record_format(char* out, const char* fmt, u8 b0, u8 b1, u8 b2) {
    g_log->events.push_back(std::string("fmt:") + fmt);
    const std::string text = std::to_string(b0) + "-" + std::to_string(b1) + "-" + std::to_string(b2);
    std::memcpy(out, text.c_str(), text.size() + 1u);
    g_log->formatted = text;
}

void record_wait(u32 ticks) {
    g_log->events.push_back("wait:" + std::to_string(ticks));
}

void* passthrough_table(const char* name, const volatile void* default_base) {
    g_log->events.push_back(std::string("table:") + name);
    return const_cast<void*>(default_base);
}

void handler_update() {
    g_log->events.emplace_back("update");
}
void handler_scene_update() {
    g_log->events.emplace_back("scene_update");
}
void handler_record(void*) {
    g_log->events.emplace_back("record");
}
void handler_dispatch_obj(void*) {
    g_log->events.emplace_back("obj");
}
i8 handler_call_ok(i32, i32) {
    g_log->events.emplace_back("call_ok");
    return 0;
}
i8 handler_call_neg(i32, i32) {
    g_log->events.emplace_back("call_neg");
    return -1;
}
i8 handler_call_area_fallback(i32 x, i32 y) {
    g_log->last_area_x = x;
    g_log->last_area_y = y;
    g_log->events.emplace_back("call_area");
    return 7;
}
i8 sample_area_hook(i32 x, i32 y, i32 off, i32 area) {
    g_log->last_area_x = x;
    g_log->last_area_y = y;
    g_log->events.push_back("hook:" + std::to_string(off) + ":" + std::to_string(area));
    return 42;
}
void sample_scene_object(void*, u8*) {
    g_log->events.emplace_back("scene_obj");
}
void sample_clear_flag(u8*, u32 bit) {
    g_log->events.push_back("clear:" + std::to_string(bit));
}
void sample_set_flag(u8*, u32 bit) {
    g_log->events.push_back("set:" + std::to_string(bit));
}
void sample_actor_clear() {
    g_log->events.emplace_back("actor_clear");
}
u8 sample_find_free() {
    return 2u;
}
u8 sample_find_none() {
    return kGameNone;
}
u8 sample_cell_code(i32, i32) {
    return kReturnPointCellCode;
}
i32 sample_test_flag(const u8*, u32) {
    return g_log->flag_set_result;
}
void sample_area_change(u16 id, i32 x, i32 y, i32 facing) {
    g_log->last_change_area = id;
    g_log->last_change_x = x;
    g_log->last_change_y = y;
    g_log->last_change_facing = facing;
    g_log->events.emplace_back("area_change");
}
const char* sample_msg_text(i32 id) {
    g_log->events.push_back("msg:" + std::to_string(id));
    return "FIREGENE!";
}
void sample_req_msg(i32 id) {
    g_log->events.push_back("req:" + std::to_string(id));
}
void sample_bgm_pause(i32 id) {
    g_log->events.push_back("pause:" + std::to_string(id));
}
void sample_bgm_resume(i32 id) {
    g_log->events.push_back("resume:" + std::to_string(id));
}
void sample_xa_start(i32 s, i32 c) {
    g_log->events.push_back("xa:" + std::to_string(s) + "," + std::to_string(c));
}
u8 sample_xa_idle() {
    return g_log->xa_idle;
}
void sample_clear_active() {
    g_log->events.emplace_back("clear_active");
}

i8 hook_momo_first(i32, i32) {
    return 1;
}
i8 hook_momo_top(i32, i32) {
    return 2;
}
i8 hook_relay(i32, i32) {
    return 3;
}
i8 hook_lift(i32, i32) {
    return 4;
}
i8 hook_workers(i32, i32) {
    return 5;
}
i8 hook_heal() {
    return 6;
}
i8 hook_plant() {
    return 7;
}
i8 hook_after(i32, i32) {
    return 8;
}

} // namespace

TEST_CASE("game_ops::show_file_not_found_step renders message and formatted scratch bytes") {
    CallLog log;
    g_log = &log;
    char buf[32]{};
    const u8 pad[3] = {1u, 2u, 3u};
    show_file_not_found_step(reinterpret_cast<const u8*>("MISSING"), "%d-%d-%d", buf, pad, &record_glyph,
                             &record_format, &record_wait);
    REQUIRE(log.events.size() == 4u);
    CHECK(log.events[0] == "glyph:160,100,0");
    CHECK(log.events[1] == "fmt:%d-%d-%d");
    CHECK(log.events[2] == "glyph:160,116,0");
    CHECK(log.events[3] == "wait:1");
    CHECK(log.last_glyph_text == "1-2-3");
}

TEST_CASE("game_ops script active flag toggling") {
    std::array<u8, 32> frame{};
    std::array<u8, 0x410> game{};
    u8* ptr = set_script_active(frame.data(), game.data());
    CHECK(ptr == frame.data() + 1);
    CHECK((frame[1] & kScenarioStateScriptActive) != 0u);
    CHECK((read_at<u16>(game.data(), kGameFlagsOffset) & kGameFlagScriptActive) != 0u);

    clear_script_active(frame.data(), game.data());
    CHECK((frame[1] & kScenarioStateScriptActive) == 0u);
    CHECK((read_at<u16>(game.data(), kGameFlagsOffset) & kGameFlagScriptActive) == 0u);
}

TEST_CASE("game_ops scenario update, record dispatch, and call fallback") {
    CallLog log;
    g_log = &log;
    std::array<u8, 0x30> handler_row{};
    const VoidFn upd = &handler_update;
    const RecordFn rec = &handler_record;
    const CallFn cal_ok = &handler_call_ok;
    const CallFn cal_neg = &handler_call_neg;
    std::memcpy(handler_row.data() + kScenarioHandlerUpdateOffset, static_cast<const void*>(&upd), sizeof(upd));
    std::memcpy(handler_row.data() + kScenarioHandlerRecordOffset, static_cast<const void*>(&rec), sizeof(rec));
    std::memcpy(handler_row.data() + kScenarioHandlerCallOffset, static_cast<const void*>(&cal_ok), sizeof(cal_ok));
    const u8* table[1] = {handler_row.data()};
    std::array<u8, 32> frame{};

    scenario_update(static_cast<const void*>(table), frame.data(), &passthrough_table, &handler_scene_update);
    CHECK(log.events == std::vector<std::string>{"table:scenario_handlers", "update", "scene_update"});

    log.events.clear();
    std::array<u8, 0x90> actor{};
    actor[kActorCallbackIndexOffset] = 3u;
    scenario_dispatch_record(actor.data(), static_cast<const void*>(table), frame.data(), &passthrough_table,
                             &handler_dispatch_obj);
    CHECK(log.events == std::vector<std::string>{"table:scenario_handlers", "record"});
    CHECK(actor[kActorCallbackIndexOffset] == kActorCallbackNone);

    log.events.clear();
    write_at<u16>(actor.data(), kActorMessageIdOffset, kActorMessageObjectBit);
    scenario_dispatch_record(actor.data(), static_cast<const void*>(table), frame.data(), &passthrough_table,
                             &handler_dispatch_obj);
    CHECK(log.events == std::vector<std::string>{"obj"});
    CHECK(actor[kActorCallbackIndexOffset] == kActorCallbackNone);

    log.events.clear();
    int dummy_actor = 0;
    void* self_slot = &dummy_actor;
    CHECK(scenario_call(1u, 2u, &self_slot, static_cast<const void*>(table), frame.data(), &passthrough_table,
                        &handler_call_area_fallback) == 1);
    CHECK(self_slot == &dummy_actor);

    log.events.clear();
    std::memcpy(handler_row.data() + kScenarioHandlerCallOffset, static_cast<const void*>(&cal_neg), sizeof(cal_neg));
    CHECK(scenario_call(3u, 4u, &self_slot, static_cast<const void*>(table), frame.data(), &passthrough_table,
                        &handler_call_area_fallback) == 7);
    CHECK(log.last_area_x == 3);
    CHECK(log.last_area_y == 4);
}

TEST_CASE("game_ops area hooks and triggers") {
    CallLog log;
    g_log = &log;
    std::array<u8, 4> area{};
    std::array<u8, 0x10> game{};
    std::array<u8, kAreaHookCount * kAreaHookStride> hooks{};
    write_at<u16>(area.data(), 0u, 12u);
    hooks[5 * kAreaHookStride + kAreaHookMapOffset] = 12u;
    const AreaHookFn fn = &sample_area_hook;
    std::memcpy(hooks.data() + 5 * kAreaHookStride + kAreaHookHandlerOffset, static_cast<const void*>(&fn), sizeof(fn));
    CHECK(call_area(0x10002, 0x20003, area.data(), hooks.data()) == 42);
    CHECK(log.last_area_x == 2);
    CHECK(log.last_area_y == 3);

    game[kGameLeaderFacingOffset] = 2u;
    const std::array<u8, 10> triggers = {
        12u, 4u, 5u, static_cast<u8>(kTriggerVerticalBit | 2u), 3u, 12u, 8u, 9u, kTriggerAnyFacing, 2u,
    };
    CHECK(find_area_trigger(triggers.data(), 2u, 4u, 7u, area.data(), game.data()) == 0);
    CHECK(find_area_trigger(triggers.data(), 2u, 9u, 9u, area.data(), game.data()) == 1);
    CHECK(find_area_trigger(triggers.data(), 2u, 20u, 20u, area.data(), game.data()) == -1);
}

TEST_CASE("game_ops scene objects, toggle lock, event reset, return point, gene found, and flag rows") {
    CallLog log;
    g_log = &log;
    std::array<u8, 0xD00> save{};
    std::array<u8, 0x90> actor{};
    std::array<u8, 4 * kSpawnedActorStride> spawned{};
    std::array<u8, 4> area{};
    std::array<u8, 0x90> threads{};
    std::array<u8, 16> default_flags{};
    default_flags.fill(0x5Au);

    const SceneObjectFn objs[1] = {&sample_scene_object};
    dispatch_scene_object(actor.data(), objs, save.data());
    CHECK(log.events == std::vector<std::string>{"scene_obj"});

    std::array<u8, 32> frame{};
    CHECK(default_scene_handler(frame.data()) == 0);
    CHECK(frame[0x10] == kSceneDefaultScriptVar);

    actor[kActorTimerOffset] = 1u;
    step_toggle_lock(actor.data(), save.data(), &sample_clear_flag, &sample_actor_clear);
    CHECK(actor[kActorTimerOffset] == 0u);
    log.events.clear();
    step_toggle_lock(actor.data(), save.data(), &sample_clear_flag, &sample_actor_clear);
    CHECK(log.events == std::vector<std::string>{"clear:28", "actor_clear"});

    log.events.clear();
    start_toggle_lock(9, spawned.data(), save.data(), &sample_find_free, &sample_set_flag);
    CHECK(spawned[2 * kSpawnedActorStride + kActorFlagsOffset] == kActorFlagInUse);
    CHECK(spawned[2 * kSpawnedActorStride + kActorTypeOffset] == kActorTypeToggleLock);
    CHECK(spawned[2 * kSpawnedActorStride + kActorLayerOffset] == 9u);
    CHECK(log.events == std::vector<std::string>{"set:28"});
    log.events.clear();
    start_toggle_lock(5, spawned.data(), save.data(), &sample_find_none, &sample_set_flag);
    CHECK(log.events.empty());

    reset_event_state(save.data(), default_flags.data());
    CHECK(save[kSaveSceneStepOffset] == kSceneStepUpdateEvent);
    CHECK(save[kSaveSceneEventFlagsOffset] == 0x5Au);

    write_at<u16>(area.data(), kGameAreaIdOffset, 10u);
    area[kGameAreaRequestFlagsOffset] = kReturnPointRequestFlag;
    area[kGameAreaCellTypeOffset] = kReturnPointCellType;
    write_at<u16>(save.data(), kSaveReturnPointAreaIdOffset, 33u);
    save[kSaveReturnPointPendingOffset] = 1u;
    log.events.clear();
    CHECK(test_return_point(0x10000, 0x110000, area.data(), save.data(), &sample_cell_code, &sample_test_flag,
                            &sample_clear_flag, &sample_area_change));
    CHECK(save[kSaveReturnPointPendingOffset] == 0u);
    CHECK(log.last_change_area == 33u);
    CHECK(log.last_change_facing == kFacingDownRight);

    const ReturnPointHooks hooks{
        .momo_first_floor = &hook_momo_first,
        .momo_top = &hook_momo_top,
        .relay_platform = &hook_relay,
        .caer_xhan_lift = &hook_lift,
        .myria_workers = &hook_workers,
        .myria_heal = &hook_heal,
        .myria_plant_room = &hook_plant,
        .myria_after_samples = &hook_after,
    };
    write_at<u16>(area.data(), 0u, kAreaIdMyriaStationHeal);
    CHECK(run_return_point_hook(0, 0, area.data(), hooks) == 6);
    write_at<u16>(area.data(), 0u, 1u);
    CHECK(run_return_point_hook(0, 0, area.data(), hooks) == 0);

    const GeneFoundOps gops{
        .set_flag = &sample_set_flag,
        .get_message_text = &sample_msg_text,
        .request_message = &sample_req_msg,
        .bgm_pause = &sample_bgm_pause,
        .bgm_resume = &sample_bgm_resume,
        .xa_start = &sample_xa_start,
        .xa_is_idle = &sample_xa_idle,
        .clear_script_active = &sample_clear_active,
    };
    char text_var[16]{};
    u8 script_actor[4]{1u};
    save[kSaveSceneEventStepOffset] = kGeneFoundShow;
    save[kSaveSceneEventSelectionOffset] = 4u;
    save[kSaveBgmIdOffset] = 11u;
    threads[kSysThreadRequestOffset] = 0u;
    run_gene_found(save.data(), threads.data(), script_actor, text_var, gops);
    CHECK(std::string(text_var) == "FIREGENE");
    CHECK(threads[kSysThreadRequestOffset] == kGameRequestMessage);
    CHECK(save[kSaveSceneEventStepOffset] == kGeneFoundWaitEnd);

    threads[kSysThreadRequestOffset] = 0u;
    log.xa_idle = 1u;
    log.events.clear();
    run_gene_found(save.data(), threads.data(), script_actor, text_var, gops);
    CHECK(script_actor[0] == 0u);
    CHECK(save[kSaveSceneEventModeOffset] == kSceneEventNone);
    CHECK(save[kSaveSceneEventStepOffset] == kGeneFoundShow);
    CHECK(log.events == std::vector<std::string>{"resume:11", "clear_active"});

    CHECK(scene_flag_row(save.data(), 3u, 10u) == save.data() + kSaveSceneFlagRowsOffset + 24u);
    CHECK(scene_flag_row(save.data(), kSceneFlagRowCount, 0u) == nullptr);
    CHECK(scene_flag_row(save.data(), 0u, 64u) == nullptr);
}

TEST_CASE("state::record_io round-trips scalars, pointers, and sign extension") {
    std::array<u8, 16> buffer{};
    write_at<i16>(buffer.data(), 0u, -1234);
    write_at<u16>(buffer.data(), 2u, 0xBEEFu);
    write_at<i32>(buffer.data(), 4u, -987654);
    write_at<u32>(buffer.data(), 8u, 0xCAFEBABEu);
    CHECK(read_at<i16>(buffer.data(), 0u) == -1234);
    CHECK(read_at<u16>(buffer.data(), 2u) == 0xBEEFu);
    CHECK(read_at<i32>(buffer.data(), 4u) == -987654);
    CHECK(read_at<u32>(buffer.data(), 8u) == 0xCAFEBABEu);

    const VoidFn fn = &handler_update;
    write_at<VoidFn>(buffer.data(), 0u, fn);
    CHECK(read_fn<VoidFn>(buffer.data()) == fn);

    CHECK(sign_extend_u8(0x7Fu) == 127);
    CHECK(sign_extend_u8(0x80u) == -128);
    CHECK(sign_extend_u8(0xFFu) == -1);
    CHECK(sign_extend_index(0xFEu) == -2);
}
