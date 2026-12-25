cmake_minimum_required(VERSION 3.25)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
	project(OpenBOFGameplay LANGUAGES CXX)
	include(CTest)
endif()
option(OPENBOF_GAMEPLAY_BENCHMARK "Build the standalone rules benchmark" OFF)
include(gameplay.cmake)
if(NOT OPENBOF_BUILD_BOF3)
	return()
endif()

# Strict 4-layer acyclic BOF3 architecture: assets <- systems <- story <- render.
add_subdirectory(assets)
add_subdirectory(systems)
add_subdirectory(story)
add_subdirectory(render)

if(BUILD_TESTING)
	find_package(Python3 3.11 REQUIRED COMPONENTS Interpreter)
	add_test(NAME bof3_field_pack COMMAND ${Python3_EXECUTABLE} -B "${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_field_pack.py")
	add_test(NAME bof3_edition COMMAND ${Python3_EXECUTABLE} -B "${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_edition.py")
	add_test(NAME bof3_replay COMMAND ${Python3_EXECUTABLE} -B "${PROJECT_SOURCE_DIR}/tools/tests/test_verify_parity.py")

	add_executable(bof3_runtime_tests)
	target_include_directories(bof3_runtime_tests PRIVATE "${PROJECT_SOURCE_DIR}/sdk/tests")
	target_link_libraries(bof3_runtime_tests
		PRIVATE
			bof3::systems
			bof3::gameplay
			bof3::schema
			openbof::sdk_api
			engine::test_main
			engine::warnings
	)
	target_compile_definitions(bof3_runtime_tests PRIVATE
		GAME_LIB_PATH="$<TARGET_FILE:bof3_game>"
		PACKS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/packs"
		TESTS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests"
	)
	add_dependencies(bof3_runtime_tests bof3_game)

	target_sources(bof3_runtime_tests PRIVATE
		tests/area_collision_test.cpp
		tests/bmagic_rules_test.cpp
		tests/boss_rules_test.cpp
		tests/personal_actions_test.cpp
		tests/field_triggers_test.cpp
		tests/combat_modifiers_test.cpp
		tests/dialogue_test.cpp
		tests/dialogue_menu_test.cpp
		tests/cooked_content_test.cpp
	)
	foreach(rule IN ITEMS
		field_requests placement play_clock scenario_conditions scenario_variables scenario_primitives
		frame_dispatch
		rpg_formulas
		actor_motion actor_turn block_motion actor_effects movement_step route_wait rock_collision
		battle_damage battle_flow battle_members battle_selection battle_turn_vitals
		turn_order status_fade character_stats progression round_end turn_queue battle_rewards damage_numbers)
		target_sources(bof3_runtime_tests PRIVATE tests/${rule}_test.cpp)
	endforeach()
	foreach(suite IN ITEMS scenario_act1 scenario_act2 scenario_act3 battle)
		target_sources(bof3_runtime_tests PRIVATE tests/domain/domain_${suite}_test.cpp)
	endforeach()
	add_test(NAME bof3_runtime_tests COMMAND bof3_runtime_tests)
	set_tests_properties(bof3_runtime_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")
endif()
