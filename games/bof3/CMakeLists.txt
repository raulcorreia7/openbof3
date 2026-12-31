cmake_minimum_required(VERSION 3.25)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
	project(OpenBOFGameplay LANGUAGES CXX)
	include(CTest)
endif()
option(ENGINE_GAMEPLAY_BENCHMARK "Build the standalone rules benchmark" OFF)
option(ENGINE_BUILD_BOF3_DECOMP "Build the native bof3-decomp runtime and bridge" ON)
include(gameplay.cmake)
if(NOT ENGINE_BUILD_BOF3)
	return()
endif()

add_subdirectory(assets)
add_subdirectory(systems)
add_subdirectory(data)
add_subdirectory(sim)
add_subdirectory(view)
if(ENGINE_BUILD_BOF3_DECOMP)
	add_subdirectory(runtime)
endif()
if(ENGINE_BUILD_BOF3_DECOMP)
	add_subdirectory(bridge)
	if(BUILD_TESTING AND TARGET engine::test_main)
		add_subdirectory(tests/oracle)
	endif()
endif()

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
