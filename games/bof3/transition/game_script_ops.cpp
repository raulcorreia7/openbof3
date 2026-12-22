#include <bof3/domain/state/record_io.hpp>
#include <bof3/domain/state/scenario_dispatch.hpp>
#include <bof3/domain/state/scene_events.hpp>

#include "session_scenario_conditions.h"
#include "session_scenario_variables.h"
#include "session_scene_frame.h"

namespace state = bof3::domain::state;

extern "C" {
extern bof3::u8 g_Game[];
extern bof3::u8 g_GameArea[];
extern bof3::u8 g_SaveData[];
extern bof3::u8 g_ScriptScenarioId;
} // extern "C"

namespace {

bof3::u8 script_slot(const bof3::u8* operand) noexcept {
    return static_cast<bof3::u8>((operand[0] >> 2) & 0x03u);
}

bof3::u8* scene_frame_bytes() noexcept {
    return reinterpret_cast<bof3::u8*>(session_scene_frame());
}

} // namespace

extern "C" {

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
