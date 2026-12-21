read_match(scene_start engine/state/scene/scene_start.c "void Scene_Start")
read_match(load_chapter engine/state/scene/scene_start.c "void Scene_LoadOverlay")
read_match(enter_area engine/state/mode/game_area_change.c "void Game_EnterArea")
string(REGEX MATCH "if [(][(][(]s8[)]g_ScenarioState.flags_01[^}]*}" advance_chapter "${enter_area}")
if(NOT advance_chapter MATCHES "HOOK_CHAPTER_CHANGE")
    message(FATAL_ERROR "Missing deferred chapter change")
endif()
execute_process(COMMAND "${GIT_EXECUTABLE}" --no-replace-objects -C "${COMPAT_DECOMP_DIR}"
    cat-file blob "${revision}:include/scenario/state.h"
    OUTPUT_VARIABLE scene_header COMMAND_ERROR_IS_FATAL ANY)
read_count(scene_padding scenario/state.h SCENARIO_STATE_PAD_0A_BYTES)
string(REGEX MATCH "typedef struct ScenarioState [^}]*} ScenarioState;" scene_record "${scene_header}")
configure_file(chapter.c.in chapter.c @ONLY)
target_sources(bof3_compat_tests PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/chapter.c")
read_match(cell_blocked engine/area/collision/area_cell_blocked.c "u8 Area_CellIsBlocked")
execute_process(
    COMMAND "${GIT_EXECUTABLE}" --no-replace-objects -C "${COMPAT_DECOMP_DIR}"
        cat-file blob "${revision}:include/area/area.h"
    OUTPUT_VARIABLE area_header COMMAND_ERROR_IS_FATAL ANY
)
string(FIND "${area_header}" "#define AREA_CELL_TYPE_MASK" first)
string(FIND "${area_header}" "} AreaCellType;" last)
if(first EQUAL -1 OR last LESS first)
    message(FATAL_ERROR "Missing area cell classes")
endif()
string(LENGTH "} AreaCellType;" end_length)
math(EXPR length "${last} - ${first} + ${end_length}")
string(SUBSTRING "${area_header}" ${first} ${length} cell_classes)
configure_file(cell.c.in cell.c @ONLY)
target_sources(bof3_compat_tests PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/cell.c")
