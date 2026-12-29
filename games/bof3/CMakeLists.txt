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
	engine_test(bof3_runtime_tests
		SOURCES
			tests/core_rules_test.cpp
			tests/field_rules_test.cpp
			tests/battle_rules_test.cpp
		LIBS
			bof3::systems
			bof3::gameplay
			bof3::schema
			sdk::api
	)
endif()
