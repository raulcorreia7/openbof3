cmake_minimum_required(VERSION 3.24)
project(OpenBOF VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_BUILD_RPATH_USE_ORIGIN ON)
set(CMAKE_VERIFY_INTERFACE_HEADER_SETS ON)
# Domain targets produce test runners. Only the two hosts go in bin/.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

option(OPENBOF_BUILD_BOF3 "Build the campaign and comparison modules" ${PROJECT_IS_TOP_LEVEL})
option(OPENBOF_BUILD_GAMEPLAY "Expose standalone gameplay rules to other games" OFF)
option(OPENBOF_BUILD_CONTENT "Build the optional content importers" OFF)
option(OPENBOF_BUILD_SANDBOX "Build the example conversion" ${PROJECT_IS_TOP_LEVEL})
option(OPENBOF_BUILD_CLIENT "Build presentation libraries" ${PROJECT_IS_TOP_LEVEL})
option(ENGINE_STATIC_GAME "Statically link game module instead of dynamic game.so" OFF)
option(ENABLE_STRICT_WARNINGS "Treat compiler warnings as errors" ON)
set(ENGINE_RHI_BACKEND "null" CACHE STRING "RHI link-seam backend: null | sdl_gpu | bgfx")
option(ENABLE_SLANG "Enable engine::slang shader compilation and PSO cache seam" ON)
option(ENABLE_TRACY "Enable Tracy profiler instrumentation macros" OFF)
option(ENABLE_BENCHMARKS "Build microbenchmark suite (nanobench + mimalloc)" OFF)

add_library(openbof3_warnings INTERFACE)
add_library(openbof3::warnings ALIAS openbof3_warnings)
target_compile_options(openbof3_warnings INTERFACE
	$<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wall -Wextra -Wconversion -Wsign-conversion>
	$<$<AND:$<BOOL:${ENABLE_STRICT_WARNINGS}>,$<CXX_COMPILER_ID:GNU,Clang,AppleClang>>:-Werror>
	$<$<CXX_COMPILER_ID:MSVC>:/W4>
	$<$<AND:$<BOOL:${ENABLE_STRICT_WARNINGS}>,$<CXX_COMPILER_ID:MSVC>>:/WX>
)

if(NOT OPENBOF_BUILD_CLIENT AND (OPENBOF_BUILD_BOF3 OR ENABLE_BENCHMARKS OR NOT ENGINE_RHI_BACKEND STREQUAL "null"))
	message(FATAL_ERROR "The campaign, benchmarks and GPU backends require OPENBOF_BUILD_CLIENT.")
endif()
if(NOT PROJECT_IS_TOP_LEVEL AND NOT DEFINED BUILD_TESTING)
	set(BUILD_TESTING OFF)
endif()
include(CTest)
find_package(PhysFS REQUIRED)
if(NOT TARGET PhysFS::PhysFS)
	add_library(PhysFS::PhysFS UNKNOWN IMPORTED)
	set_target_properties(PhysFS::PhysFS PROPERTIES
		IMPORTED_LOCATION "${PHYSFS_LIBRARY}"
		INTERFACE_INCLUDE_DIRECTORIES "${PHYSFS_INCLUDE_DIR}"
	)
endif()
find_package(spdlog REQUIRED)
include(cmake/entt.cmake)
include(cmake/tomlplusplus.cmake)
include(cmake/luau.cmake)
include(cmake/unordered_dense.cmake)
if(ENABLE_BENCHMARKS)
	include(cmake/nanobench.cmake)
endif()
include(cmake/wuffs.cmake)
include(cmake/stb.cmake)
include(cmake/cgltf.cmake)
include(cmake/box3d.cmake)
include(cmake/recast.cmake)
include(cmake/allocators.cmake)
if(BUILD_TESTING)
	include(cmake/doctest.cmake)
endif()

add_subdirectory(engine/foundation)
add_subdirectory(engine/core)
add_subdirectory(engine/sim)
target_compile_definitions(engine_sim PRIVATE ENGINE_GAME_PRODUCT_LEGACY_SYMBOL="openbof3_game_get_api")
add_subdirectory(engine/rhi)
if(OPENBOF_BUILD_CLIENT)
	if(ENABLE_SLANG)
		add_subdirectory(engine/slang)
	endif()
	add_subdirectory(engine/client)
endif()
add_subdirectory(engine/hosts/headless)
add_subdirectory(sdk)
if(OPENBOF_BUILD_SANDBOX)
	add_subdirectory(games/sandbox)
endif()
if(OPENBOF_BUILD_BOF3 OR OPENBOF_BUILD_GAMEPLAY)
	add_subdirectory(games/bof3)
endif()
if(ENABLE_BENCHMARKS)
	add_subdirectory(benchmarks)
endif()

if(BUILD_TESTING)
	add_test(
		NAME openbof3_layer_hygiene
		COMMAND ${CMAKE_COMMAND} -DROOT=${CMAKE_CURRENT_SOURCE_DIR} -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/CheckLayerHygiene.cmake
	)
	add_test(NAME openbof3_layer_hygiene_fixtures COMMAND ${CMAKE_COMMAND}
		-DWORKDIR=${CMAKE_CURRENT_BINARY_DIR}/layer_hygiene_test
		-P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/tests/layer_hygiene.cmake)
endif()

if(ENGINE_RHI_BACKEND STREQUAL "sdl_gpu" OR ENGINE_RHI_BACKEND STREQUAL "bgfx")
	add_subdirectory(engine/hosts/client)
	target_compile_definitions(openbof3_client PRIVATE
		DEFAULT_WINDOW_TITLE="OpenBOF"
		DEFAULT_APP_VERSION="${PROJECT_VERSION}"
	)
	if(OPENBOF_BUILD_BOF3)
		if(TARGET bof3_session)
			set(content_adapter bof3_session)
			add_custom_target(openbof3_campaign DEPENDS openbof3_client bof3_game bof3_session)
			add_custom_target(openbof3_comparison DEPENDS openbof3_client bof3_legacy)
		else()
			set(content_adapter bof3_legacy)
			add_dependencies(openbof3_client bof3_game bof3_legacy)
		endif()
		target_compile_definitions(openbof3_client PRIVATE
			DEFAULT_GAME_PATH="$<TARGET_FILE_NAME:bof3_game>"
			DEFAULT_ADAPTER_PATH="$<TARGET_FILE_NAME:${content_adapter}>"
			DEFAULT_PROFILE_NAME="libbof3_game"
		)
		if(BUILD_TESTING)
			find_package(Python3 REQUIRED COMPONENTS Interpreter)
			find_program(AST_GREP_EXECUTABLE ast-grep)
			if(AST_GREP_EXECUTABLE AND Python3_VERSION VERSION_GREATER_EQUAL "3.11")
				add_test(NAME bof3_source_map COMMAND ${Python3_EXECUTABLE} -B
					${PROJECT_SOURCE_DIR}/games/bof3/tools/test_source_map.py)
			endif()
			add_test(NAME openbof_help COMMAND $<TARGET_FILE:openbof3_client> --help)
			set_tests_properties(openbof_help PROPERTIES PASS_REGULAR_EXPRESSION "Usage:.*\\[options\\] \\[DISC\\].*--disc PATH")
			add_test(NAME openbof_help_all COMMAND $<TARGET_FILE:openbof3_client> --help-all)
			set_tests_properties(openbof_help_all PROPERTIES PASS_REGULAR_EXPRESSION "--offscreen")
			add_test(NAME openbof_version COMMAND $<TARGET_FILE:openbof3_client> --version)
			set_tests_properties(openbof_version PROPERTIES PASS_REGULAR_EXPRESSION "OpenBOF")
			add_test(NAME openbof_requires_disc COMMAND ${Python3_EXECUTABLE} -c
				"import subprocess, sys; r = subprocess.run([sys.argv[1]], capture_output=True, text=True); assert r.returncode != 0 and 'game disc is required' in r.stderr, (r.returncode, r.stderr)"
				$<TARGET_FILE:openbof3_client>)
			if(TARGET bof3_session)
				set(session_args --legacy $<TARGET_FILE:bof3_legacy>)
			endif()
			add_test(NAME bof3_client_retail_boot COMMAND ${Python3_EXECUTABLE} -B
				${PROJECT_SOURCE_DIR}/games/bof3/tests/retail_boot_and_dauna.py
				$<TARGET_FILE:openbof3_client> ${PROJECT_BINARY_DIR}/captures/retail_boot ${session_args})
			set_tests_properties(bof3_client_retail_boot PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 180)
		endif()
	else()
		target_compile_definitions(openbof3_client PRIVATE
			DEFAULT_GAME_PATH="" DEFAULT_ADAPTER_PATH="" DEFAULT_PROFILE_NAME="openbof"
		)
	endif()
endif()

include(cmake/CheckDependencyGraph.cmake)
if(BUILD_TESTING)
	add_test(NAME openbof3_dependency_graph COMMAND ${CMAKE_COMMAND}
		-DCHECK=${CMAKE_CURRENT_SOURCE_DIR}/cmake/CheckDependencyGraph.cmake
		-DWORKDIR=${CMAKE_CURRENT_BINARY_DIR}/dependency_graph_test
		-P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/tests/dependency_graph.cmake)
endif()
