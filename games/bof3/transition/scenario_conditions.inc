#include "session_scenario_conditions.h"

MATCH u8 Game_IsScenarioEqual(u8** cursor) {
    u8 result;
    u8 scenario;

    result = **cursor;
    scenario = g_SceneRecord.ubyte;
    return (u8)session_scenario_equal((unsigned)result, (unsigned)scenario);
}

MATCH u8 Game_IsAreaEqual(u8** cursor) {
    u8 result;
    u16 area;

    result = **cursor;
    area = g_GameAreaId;
    return (u8)session_scenario_area_equal((unsigned)result, (unsigned)area);
}

MATCH u8 Game_TestSceneFlag(u8** cursor) {
    const unsigned bit = **cursor;
    const unsigned scene = LOBU(g_ScriptScenarioId);
    if (scene >= SCENARIO_COUNT || bit >= SCENE_FLAG_ROW_BYTES * 8u) return 0;
    return (u8)session_scenario_scene_flag(g_SaveData.scene_flag_rows[scene], bit);
}

MATCH u8 Game_IsScenarioStateEqual(u8** cursor) {
    u8 result;
    u8 state;

    result = **cursor;
    state = (*(RecordKey*)&g_ScenarioState.step).ubyte;
    return (u8)session_scenario_state_equal((unsigned)result, (unsigned)state);
}

MATCH u8 Game_IsCellTypeEqual(u8** cursor) {
    u8 result;
    u8 cell_type;

    result = **cursor;
    cell_type = g_GameCellType;
    return (u8)session_scenario_cell_type_equal((unsigned)result, (unsigned)cell_type);
}

MATCH u8 Game_TestScenarioFlag(u8** cursor) {
    u8 record;
    u8 flags;

    record = **cursor;
    flags = g_ScenarioState.flags_01;
    return (u8)session_scenario_flag((unsigned)record, (unsigned)flags);
}

MATCH u8 Game_IsLeaderEqual(u8** cursor) {
    u8 result;
    u8 leader;

    result = **cursor;
    leader = g_Game.members[0].chr.character_id;
    return (u8)session_scenario_leader_equal((unsigned)result, (unsigned)leader);
}

MATCH u8 Game_TestEventFlag(u8** cursor) {
    u8 bit;

    bit = **cursor;
    return (u8)session_scenario_event_flag(g_SaveData.scene_event_flags, (unsigned)bit);
}

MATCH u8 Game_IsScenarioAtMost(u8** cursor) {
    u8 record;
    u8 scenario;

    record = **cursor;
    scenario = g_SceneRecord.ubyte;
    return (u8)session_scenario_at_most((unsigned)record, (unsigned)scenario);
}
