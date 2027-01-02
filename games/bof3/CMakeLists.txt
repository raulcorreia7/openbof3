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

function(bof3_game_module target output source)
	add_library(${target} SHARED "${source}")
	set_target_properties(${target} PROPERTIES
		PREFIX ""
		OUTPUT_NAME "${output}"
		RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
		C_VISIBILITY_PRESET hidden
		CXX_VISIBILITY_PRESET hidden
		VISIBILITY_INLINES_HIDDEN ON
	)
	target_link_libraries(${target} PRIVATE sdk::api engine::warnings)
	if(UNIX AND NOT APPLE)
		target_compile_options(${target} PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
		set(exports "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/game_module.ver")
		set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS "${exports}")
		target_link_options(${target} PRIVATE -Wl,-z,defs -Wl,--exclude-libs,ALL "-Wl,--version-script=${exports}")
	endif()
endfunction()

add_subdirectory(assets)
if(NOT EMSCRIPTEN)
	add_subdirectory(codecs)
endif()
add_subdirectory(systems)
add_subdirectory(data)
add_subdirectory(sim)
add_subdirectory(view)
if(EMSCRIPTEN)
	add_library(bof3_modern_game STATIC view/game_module.cpp)
	target_compile_definitions(bof3_modern_game PRIVATE BOF3_DEFER_CONTENT_MOUNT=1)
	target_link_libraries(bof3_modern_game PRIVATE sdk::api engine::warnings)
else()
	bof3_game_module(bof3_modern_game game_modern view/game_module.cpp)
endif()
target_link_libraries(bof3_modern_game PRIVATE bof3::view bof3::formats)
if(ENGINE_BUILD_BOF3_DECOMP)
	add_subdirectory(runtime)
	add_subdirectory(bridge)
	if(BUILD_TESTING AND TARGET engine::test_main AND TARGET bof3_decomp_bridge)
		# native_slots belongs to the checkout actually selected by the bridge.
		get_target_property(_decomp_root native_slots SOURCE_DIR)
		add_subdirectory(tests/oracle)
		target_compile_definitions(bof3_bridge_tests PRIVATE BOF3_TEST_PACKS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/packs")
		foreach(test IN ITEMS bof3_bridge_tests bof3_view_modern_tests)
			target_compile_definitions(${test} PRIVATE BOF3_TEST_ENCOUNTERS="${_decomp_root}/exports/encounter_table.json")
		endforeach()
	endif()
endif()
if(NOT EMSCRIPTEN)
	if(TARGET bof3_game)
		add_library(bof3::game ALIAS bof3_game)
	else()
		add_library(bof3::game ALIAS bof3_modern_game)
	endif()
	add_custom_target(bof3_modules DEPENDS bof3::game bof3_importer)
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
	if(TARGET bof3_modern_game)
		add_dependencies(bof3_runtime_tests bof3_modern_game)
		target_compile_definitions(bof3_runtime_tests PRIVATE TEST_MODERN_MODULE_PATH="$<TARGET_FILE:bof3_modern_game>")
		target_link_libraries(bof3_runtime_tests PRIVATE engine::platform engine::modding)
	endif()
	if(TARGET bof3_game)
		add_dependencies(bof3_runtime_tests bof3_game)
		target_compile_definitions(bof3_runtime_tests PRIVATE TEST_CAMPAIGN_MODULE_PATH="$<TARGET_FILE:bof3_game>")
	endif()
endif()
