cmake_minimum_required(VERSION 3.24)
if(CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
    project(Bof3Compat LANGUAGES C CXX)
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests")
    include(CTest)
endif()

include("${CMAKE_CURRENT_LIST_DIR}/../../../engine/foundation/scalars.cmake")
add_library(bof3_compat INTERFACE)
add_library(bof3::compat ALIAS bof3_compat)
target_compile_features(bof3_compat INTERFACE cxx_std_23)
target_include_directories(bof3_compat INTERFACE include ../include)
target_link_libraries(bof3_compat INTERFACE foundation::scalars)

set(COMPAT_DECOMP_DIR "" CACHE PATH "Local Git repository containing the pinned enhanced Decomp source")
if(COMPAT_DECOMP_DIR)
    find_package(Git REQUIRED)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/revision.txt")
    file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/revision.txt" revision LIMIT_COUNT 1)
    # Read exact objects without checking out files, changing branches or
    # pulling the SDK into the game. Function bodies remain verbatim.
    function(read_definition result path signature)
        execute_process(
            COMMAND "${GIT_EXECUTABLE}" --no-replace-objects -C "${COMPAT_DECOMP_DIR}"
                cat-file blob "${revision}:src/${path}"
            OUTPUT_VARIABLE source COMMAND_ERROR_IS_FATAL ANY
        )
        string(FIND "${source}" "${signature}(" start)
        if(start EQUAL -1)
            message(FATAL_ERROR "Missing ${signature} in ${path}")
        endif()
        string(SUBSTRING "${source}" ${start} -1 body)
        # A shared macro can fill the entire handler on its signature line.
        string(REGEX MATCH "^[^\n{]*[{][^\n}]*[}]" one_line "${body}")
        if(one_line)
            set(${result} "${one_line}" PARENT_SCOPE)
            return()
        endif()
        string(FIND "${body}" "\n}" end)
        if(end EQUAL -1)
            message(FATAL_ERROR "Incomplete ${signature} in ${path}")
        endif()
        math(EXPR length "${end} + 2")
        string(SUBSTRING "${body}" 0 ${length} definition)
        set(${result} "${definition}" PARENT_SCOPE)
    endfunction()

    function(read_match result path signature)
        read_definition(definition "${path}" "MATCH ${signature}")
        set(${result} "${definition}" PARENT_SCOPE)
    endfunction()

    # Keep oracle array extents in sync with the pinned declarations.
    function(read_numeric_define result path name)
        execute_process(
            COMMAND "${GIT_EXECUTABLE}" --no-replace-objects -C "${COMPAT_DECOMP_DIR}"
                cat-file blob "${revision}:${path}"
            OUTPUT_VARIABLE source COMMAND_ERROR_IS_FATAL ANY
        )
        string(REGEX MATCH "#define[ 	]+${name}[ 	]+[0-9]+" definition "${source}")
        if(NOT definition)
            message(FATAL_ERROR "Missing numeric constant ${name} in ${path}")
        endif()
        set(${result} "${definition}" PARENT_SCOPE)
    endfunction()

    function(read_count result header name)
        read_numeric_define(definition "include/${header}" "${name}")
        set(${result} "${definition}" PARENT_SCOPE)
    endfunction()

    read_match(test_flag engine/sys/flags/flags.c "s32 SYS_TestFlag")
    read_match(set_flag engine/sys/flags/flags.c "void SYS_SetFlag")
    read_match(set_active engine/state/mode/game_script_active.c "u8* Game_SetScriptActive")
    read_match(test_step overlays/scenario/scena00/00/scenario_triggers.c "s8 Scene_TestStepTrigger")
    read_match(woods_step overlays/scenario/scena01/00/scenario_triggers.c "s8 Scene_StartPositionEvent")
    read_match(probe_cell engine/state/mode/game_scenario_call.c "s8 Game_FindAreaTrigger")
    read_match(bunyan_plate_begin overlays/scenario/scena01/00/scenario_triggers.c "s32 Scene_BunyanPlateBegin")
    read_match(woods_cell overlays/scenario/scena01/00/scenario_triggers.c "s8 Scene_CheckWoodsCell")
    read_match(manor_step overlays/scenario/scena02/00/scenario_triggers.c "s8 Scene_CheckManorStep")
    read_match(scene_show_message overlays/scenario/shared/Scene_ShowMessage.inc.c "static s32 Scene_ShowMessage")
    read_match(wyndia_exit overlays/scenario/scena03/00/scenario_triggers.c "static s8 Scene_CheckWyndiaExit")
    read_match(wyndia_basement overlays/scenario/scena03/00/scenario_triggers.c "static s32 Scene_CheckBasementTrigger")
    read_match(wyndia_genmel overlays/scenario/scena03/00/scenario_triggers.c "static s8 Scene_CheckGenmelExit")
    read_match(wyndia_myrneg overlays/scenario/scena03/00/scenario_triggers.c "static s32 Scene_MountMyrnegBegin")
    read_match(wyndia_eygnock overlays/scenario/scena03/00/scenario_triggers.c "static s8 Scene_EygnockRoadBegin")
    read_match(wyndia_boumore_first overlays/scenario/scena03/00/scenario_triggers.c "static s8 Scene_MountBoumoreFirstBegin")
    read_match(wyndia_step overlays/scenario/scena03/00/scenario_triggers.c "s8 Scene_CheckWyndiaStep")
    read_match(wyndia_boumore_second overlays/scenario/scena03/00/scenario_triggers.c "static s8 Scene_MountBoumoreSecondBegin")
    read_match(wyndia_arrive overlays/scenario/scena03/00/scenario_triggers.c "s8 Scene_CheckWyndiaArrive")
    read_match(wyndia_prompt_burst overlays/scenario/scena03/00/scenario_triggers.c "void Scene_PromptBoumoreBurst")
    read_match(wyndia_cell overlays/scenario/scena03/00/scenario_triggers.c "s8 Scene_CheckWyndiaCell")
    read_match(tower_floor overlays/scenario/scena04/00/scenario_triggers.c "static s8 Scene_CheckTowerFloor")
    read_match(tower_step overlays/scenario/scena04/00/scenario_triggers.c "s8 Scene_CheckTowerStep")
    read_match(tower_rocket_begin overlays/scenario/scena04/00/scenario_triggers.c "void Scene_BeginRocketLaunch")
    read_match(tower_dispatch_pos overlays/scenario/shared/Scene_DispatchByPosition.inc.c "s8 Scene_DispatchByPosition")
    read_match(contest_step overlays/scenario/scena05/00/scenario_triggers.c "s8 Scene_CheckContestStep")
    read_match(dump_pull_lever overlays/scenario/scena05/00/scenario_triggers.c "s32 Scene_PullDumpLever")
    read_match(dump_open_gate overlays/scenario/scena05/00/scenario_triggers.c "s32 Scene_OpenDumpGate")
    read_match(contest_cell overlays/scenario/scena05/00/scenario_triggers.c "s8 Scene_CheckContestCell")
    read_match(rhapala_step overlays/scenario/scena06/00/scenario_triggers.c "s8 Scene_CheckRhapalaStep")
    read_match(rhapala_flame_chrysm overlays/scenario/scena06/00/scenario_triggers.c "s32 Scene_CheckFlameChrysm")
    read_match(rhapala_generator overlays/scenario/scena06/00/scenario_triggers.c "s32 Scene_TriggerGenerator")
    read_match(rhapala_beacon overlays/scenario/scena06/00/scenario_triggers.c "s32 Scene_TriggerBeacon")
    read_match(rhapala_cell overlays/scenario/scena06/00/scenario_triggers.c "s8 Scene_CheckRhapalaCell")
    read_match(party_has_garr overlays/scenario/scena07/00/scenario_triggers.c "static bool Scene_PartyHasGarr")
    read_match(angel_step overlays/scenario/scena07/00/scenario_triggers.c "s8 Scene_CheckAngelStep")
    read_match(gisshan_arrive overlays/scenario/scena07/00/scenario_triggers.c "s8 Scene_BeginGisshanFight")
    read_match(adult_step overlays/scenario/scena08/00/scenario_triggers.c "s8 Scene_CheckAdultStep")
    read_match(adult_arrive overlays/scenario/scena08/00/scenario_triggers.c "s8 Scene_CheckAdultArrive")
    read_match(factory_step overlays/scenario/scena09/00/scenario_triggers.c "s8 Scene_Scenario9TestStepTrigger")
    read_match(sea_step overlays/scenario/scena10/00/scena10_00.c "s8 Scene_Scenario10TestStepTrigger")
    read_match(sea_arrive overlays/scenario/scena10/00/scena10_00.c "s8 Scene_Scenario10TestArriveTrigger")
    read_match(voyage_arrive overlays/scenario/scena11/00/scenario_triggers.c "s8 Scene_Scenario11TestArriveTrigger")
    read_match(ship_step overlays/scenario/scena12/00/scenario_triggers.c "s8 Scene_Scenario12TestStepTrigger")
    read_match(ship_arrive overlays/scenario/scena12/00/scenario_triggers.c "s8 Scene_Scenario12TestArriveTrigger")
    read_match(ship_cell overlays/scenario/scena12/00/scenario_triggers.c "s8 Scene_Scenario12TestCellTrigger")
    read_match(ship_boost_console overlays/scenario/scena12/00/scenario_triggers.c "s32 Scene_CheckBoostConsole")
    read_match(ship_toggle_switch overlays/scenario/scena12/00/scenario_triggers.c "s32 Scene_ToggleShipSwitch")
    read_match(dragnier_step overlays/scenario/scena13/00/scenario_triggers.c "s8 Scene_Scenario13TestStepTrigger")
    read_match(dragnier_arrive overlays/scenario/scena13/00/scenario_triggers.c "s8 Scene_Scenario13TestArriveTrigger")
    read_match(desert_step overlays/scenario/scena14/00/scenario_triggers.c "s8 Scene_Scenario14TestStepTrigger")
    read_match(desert_arrive overlays/scenario/scena14/00/scenario_triggers.c "s8 Scene_Scenario14TestArriveTrigger")
    read_match(myria_step overlays/scenario/scena15/00/scenario_triggers.c "s8 Scene_Scenario15TestStepTrigger")
    read_match(myria_arrive overlays/scenario/scena15/00/scenario_triggers.c "s8 Scene_Scenario15TestArriveTrigger")
    read_match(game_is_scenario_at_most engine/state/progress/game_is_scenario_at_most.c "u8 Game_IsScenarioAtMost")
    read_match(game_is_script_var0 engine/state/progress/game_script_vars.c "u8 Game_IsScriptVar0Equal")
    read_match(game_is_script_var1 engine/state/progress/game_script_vars.c "u8 Game_IsScriptVar1Equal")
    read_match(game_is_script_var2 engine/state/progress/game_script_vars.c "u8 Game_IsScriptVar2Equal")
    read_match(game_is_script_var3 engine/state/progress/game_script_vars.c "u8 Game_IsScriptVar3Equal")
    read_match(game_script_var_set engine/state/progress/game_script_vars.c "s32 Game_ScriptVarSet")
    read_match(game_script_var_is_equal engine/state/progress/game_script_vars.c "s32 Game_ScriptVarIsEqual")
    read_match(game_script_var_inc engine/state/progress/game_script_vars.c "s32 Game_ScriptVarInc")
    read_match(game_test_never engine/state/progress/game_script_vars.c "s32 Game_TestNever")
    read_match(scene_request_chapter_advance engine/state/scene/scene_request_chapter_advance.c "void Scene_RequestChapterAdvance")
    read_match(scene_test_return_point engine/state/scene/scene_return_point.c "bool Scene_TestReturnPoint")
    read_match(scene_step_toggle_lock engine/state/scene/scene_toggle_lock.c "void Scene_StepToggleLock")
    read_match(scena16_step overlays/scenario/scena16/00/scene_setup.c "static s8 Scene_TestStepNone")
    read_match(scena16_arrive overlays/scenario/scena16/00/scene_setup.c "static s8 Scene_TestArriveNone")
    read_match(scena17_step overlays/scenario/scena17/00/scena17_00.c "s8 Scene_Scenario17TestStepTrigger")
    read_match(scena17_arrive overlays/scenario/scena17/00/scena17_00.c "s8 Scene_Scenario17TestArriveTrigger")
    read_match(scena18_step overlays/scenario/scena18/00/scena18_00.c "s8 Scene_Scenario18TestStepTrigger")
    read_match(scena18_arrive overlays/scenario/scena18/00/scena18_00.c "s8 Scene_Scenario18TestArriveTrigger")
    read_match(scena19_step overlays/scenario/scena19/00/scena19_00.c "s8 Scene_Scenario19TestStepTrigger")
    read_match(scena19_arrive overlays/scenario/scena19/00/scena19_00.c "s8 Scene_Scenario19TestArriveTrigger")
    configure_file(mine.c.in mine.c @ONLY)
    execute_process(
        COMMAND "${GIT_EXECUTABLE}" --no-replace-objects -C "${COMPAT_DECOMP_DIR}"
            cat-file blob "${revision}:src/overlays/scenario/scena01/00/overlay_data_2.c"
        OUTPUT_VARIABLE woods_table COMMAND_ERROR_IS_FATAL ANY
    )
    string(REGEX MATCH "u8 g_SceneWoodsCellTriggers[^;]+;" woods_doors "${woods_table}")
    execute_process(
        COMMAND "${GIT_EXECUTABLE}" --no-replace-objects -C "${COMPAT_DECOMP_DIR}"
            cat-file blob "${revision}:src/overlays/scenario/scena01/00/scena01_00.h"
        OUTPUT_VARIABLE woods_header COMMAND_ERROR_IS_FATAL ANY
    )
    string(REGEX MATCH "enum [{][^}]*SCENA01_WOODS_CELL_TRIGGERS_COUNT[^}]*[}];" woods_counts "${woods_header}")
    if(NOT woods_doors OR NOT woods_counts)
        message(FATAL_ERROR "Missing Woods door table or counts")
    endif()
    configure_file(woods.c.in woods.c @ONLY)
    configure_file(manor_wyndia.c.in manor_wyndia.c @ONLY)
    configure_file(tower_contest_rhapala.c.in tower_contest_rhapala.c @ONLY)
    configure_file(angel_adult_factory.c.in angel_adult_factory.c @ONLY)
    configure_file(sea_voyage_ship.c.in sea_voyage_ship.c @ONLY)
    configure_file(dragnier_desert_myria.c.in dragnier_desert_myria.c @ONLY)
    configure_file(epilogue_state.c.in epilogue_state.c @ONLY)
    add_library(
        compat_native_mine STATIC
        "${CMAKE_CURRENT_BINARY_DIR}/mine.c"
        "${CMAKE_CURRENT_BINARY_DIR}/woods.c"
        "${CMAKE_CURRENT_BINARY_DIR}/manor_wyndia.c"
        "${CMAKE_CURRENT_BINARY_DIR}/tower_contest_rhapala.c"
        "${CMAKE_CURRENT_BINARY_DIR}/angel_adult_factory.c"
        "${CMAKE_CURRENT_BINARY_DIR}/sea_voyage_ship.c"
        "${CMAKE_CURRENT_BINARY_DIR}/dragnier_desert_myria.c"
        "${CMAKE_CURRENT_BINARY_DIR}/epilogue_state.c"
    )
    target_include_directories(compat_native_mine PRIVATE ../transition)
    target_compile_features(compat_native_mine PRIVATE c_std_11)
    set_target_properties(compat_native_mine PROPERTIES POSITION_INDEPENDENT_CODE ON C_VISIBILITY_PRESET hidden)
    target_link_libraries(bof3_compat INTERFACE compat_native_mine)
    target_compile_definitions(
        bof3_compat INTERFACE
        COMPAT_NATIVE_MINE=1 COMPAT_NATIVE_WOODS=1 COMPAT_NATIVE_MANOR_WYNDIA=1
        COMPAT_NATIVE_TOWER_CONTEST_RHAPALA=1 COMPAT_NATIVE_ANGEL_ADULT_FACTORY=1
        COMPAT_NATIVE_SEA_VOYAGE_SHIP=1 COMPAT_NATIVE_DRAGNIER_DESERT_MYRIA=1
        COMPAT_NATIVE_EPILOGUE_STATE=1
    )
endif()

if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
