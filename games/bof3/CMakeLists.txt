cmake_minimum_required(VERSION 3.25)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
	project(OpenBOFGameplay LANGUAGES CXX)
	include(CTest)
endif()
option(ENGINE_GAMEPLAY_BENCHMARK "Build the standalone rules benchmark" OFF)
include(gameplay.cmake)
if(NOT ENGINE_BUILD_BOF3)
	return()
endif()

# Strict acyclic BOF3 architecture: assets <- extras <- systems <- story <- render.
add_subdirectory(assets)
add_subdirectory(extras)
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
			sdk::api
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
		tests/core_rules_test.cpp
		tests/party_rules_test.cpp
		tests/field_rules_test.cpp
		tests/battle_rules_test.cpp
	)
	add_test(NAME bof3_runtime_tests COMMAND bof3_runtime_tests)
	set_tests_properties(bof3_runtime_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")
endif()
