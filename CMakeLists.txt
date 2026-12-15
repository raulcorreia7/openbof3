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
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

option(ENGINE_STATIC_GAME "Statically link game module instead of dynamic game.so" OFF)
option(ENABLE_STRICT_WARNINGS "Treat compiler warnings as errors" ON)
set(ENGINE_RHI_BACKEND "null" CACHE STRING "RHI link-seam backend: null | sdl_gpu")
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
add_subdirectory(engine/rhi)
if(ENABLE_SLANG)
	add_subdirectory(engine/slang)
endif()
add_subdirectory(engine/client)
add_subdirectory(engine/hosts/headless)
add_subdirectory(sdk)
add_subdirectory(games/sandbox)
add_subdirectory(games/bof3)
add_subdirectory(games/bof3/legacy)
if(ENABLE_BENCHMARKS)
	add_subdirectory(benchmarks)
endif()

if(BUILD_TESTING)
	add_test(
		NAME openbof3_layer_hygiene
		COMMAND ${CMAKE_COMMAND} -DROOT=${CMAKE_CURRENT_SOURCE_DIR} -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/CheckLayerHygiene.cmake
	)
endif()

if(ENGINE_RHI_BACKEND STREQUAL "sdl_gpu")
	add_subdirectory(engine/hosts/client)
	add_dependencies(openbof3_client bof3_game bof3_legacy)
	target_compile_definitions(openbof3_client PRIVATE
		DEFAULT_GAME_PATH="$<TARGET_FILE:bof3_game>"
		DEFAULT_ADAPTER_PATH="$<TARGET_FILE:bof3_legacy>"
		DEFAULT_WINDOW_TITLE="OpenBOF"
		DEFAULT_APP_VERSION="${PROJECT_VERSION}"
		DEFAULT_CONTENT_ENV="BOF3_DISC"
		DEFAULT_AUX_NORTH="battle"
		DEFAULT_AUX_WEST="shop"
		DEFAULT_DEV_GYM_MOD="mods/dev-gym"
		DEFAULT_DEV_GYM_MOD_FALLBACK="${PROJECT_SOURCE_DIR}/mods/dev-gym"
		DEFAULT_DEV_GYM_AREA="dev-gym"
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
		add_test(NAME bof3_client_playthrough COMMAND ${Python3_EXECUTABLE}
			${PROJECT_SOURCE_DIR}/games/bof3/tests/client_playthrough.py
			$<TARGET_FILE:openbof3_client> ${PROJECT_BINARY_DIR}/captures $<$<BOOL:${OPENBOF3_MOVIE_FOUND}>:--disc-movie>
			COMMAND_EXPAND_LISTS)
		set_tests_properties(bof3_client_playthrough PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 180)
		add_test(NAME bof3_client_dauna COMMAND ${Python3_EXECUTABLE} -B
			${PROJECT_SOURCE_DIR}/games/bof3/tests/dauna.py
			$<TARGET_FILE:openbof3_client> ${PROJECT_BINARY_DIR}/captures/dauna)
		add_test(NAME bof3_client_cedar_woods COMMAND ${Python3_EXECUTABLE} -B
			${PROJECT_SOURCE_DIR}/games/bof3/tests/cedar_woods.py
			$<TARGET_FILE:openbof3_client> ${PROJECT_BINARY_DIR}/captures/cedar_woods)
		add_test(NAME bof3_client_bunyan_raid COMMAND ${Python3_EXECUTABLE} -B
			${PROJECT_SOURCE_DIR}/games/bof3/tests/bunyan_raid.py
			$<TARGET_FILE:openbof3_client> ${PROJECT_BINARY_DIR}/captures/bunyan_raid)
		add_test(NAME bof3_client_mt_glaus_to_scena02 COMMAND ${Python3_EXECUTABLE} -B
			${PROJECT_SOURCE_DIR}/games/bof3/tests/mt_glaus_to_scena02.py
			$<TARGET_FILE:openbof3_client> ${PROJECT_BINARY_DIR}/captures/mt_glaus_to_scena02)
		add_test(NAME bof3_client_campaign_chapters COMMAND ${Python3_EXECUTABLE} -B
			${PROJECT_SOURCE_DIR}/games/bof3/tests/campaign_chapters.py
			$<TARGET_FILE:openbof3_client> ${PROJECT_BINARY_DIR}/captures/campaign_chapters)
		add_test(NAME bof3_client_field_traversal COMMAND ${Python3_EXECUTABLE} -B
			${PROJECT_SOURCE_DIR}/games/bof3/tests/field_traversal.py
			$<TARGET_FILE:openbof3_client> ${PROJECT_BINARY_DIR}/captures/field_traversal)
		add_test(NAME bof3_client_unrestricted_battle COMMAND ${Python3_EXECUTABLE} -B
			${PROJECT_SOURCE_DIR}/games/bof3/tests/unrestricted_battle.py
			$<TARGET_FILE:openbof3_client> ${PROJECT_BINARY_DIR}/captures/unrestricted_battle)
		add_test(NAME bof3_client_boss_dragon_parity COMMAND ${Python3_EXECUTABLE} -B
			${PROJECT_SOURCE_DIR}/games/bof3/tests/boss_dragon_parity.py
			$<TARGET_FILE:openbof3_client> ${PROJECT_BINARY_DIR}/captures/boss_dragon_parity)
		add_test(NAME bof3_client_progression_shops_camp COMMAND ${Python3_EXECUTABLE} -B
			${PROJECT_SOURCE_DIR}/games/bof3/tests/progression_shops_camp.py
			$<TARGET_FILE:openbof3_client> ${PROJECT_BINARY_DIR}/captures/progression_shops_camp)
		add_test(NAME bof3_client_boot_title_controls COMMAND ${Python3_EXECUTABLE} -B
			${PROJECT_SOURCE_DIR}/games/bof3/tests/boot_title_controls.py
			$<TARGET_FILE:openbof3_client> ${PROJECT_BINARY_DIR}/captures/boot_title_controls)
		add_test(NAME bof3_client_core_milestone_a COMMAND ${Python3_EXECUTABLE} -B
			${PROJECT_SOURCE_DIR}/games/bof3/tests/core_milestone_a.py
			$<TARGET_FILE:openbof3_client> ${PROJECT_BINARY_DIR}/captures/core_milestone_a)
		add_test(NAME bof3_client_rendering_media_parity COMMAND ${Python3_EXECUTABLE} -B
			${PROJECT_SOURCE_DIR}/games/bof3/tests/rendering_media_parity.py
			$<TARGET_FILE:openbof3_client> ${PROJECT_BINARY_DIR}/captures/rendering_media_parity)
		add_test(NAME bof3_client_side_activities COMMAND ${Python3_EXECUTABLE} -B
			${PROJECT_SOURCE_DIR}/games/bof3/tests/side_activities.py
			$<TARGET_FILE:openbof3_client> ${PROJECT_BINARY_DIR}/captures/side_activities)
		add_test(NAME bof3_client_gene COMMAND ${Python3_EXECUTABLE} -B
			${PROJECT_SOURCE_DIR}/games/bof3/tests/gene.py
			$<TARGET_FILE:openbof3_client> ${PROJECT_BINARY_DIR}/captures/gene)
		add_test(NAME bof3_client_disc COMMAND ${Python3_EXECUTABLE} -B
			${PROJECT_SOURCE_DIR}/games/bof3/tests/disc.py
			$<TARGET_FILE:openbof3_client> ${PROJECT_BINARY_DIR}/captures/disc)
		add_test(NAME bof3_client_dev_gym_mod COMMAND ${Python3_EXECUTABLE} -B
			${PROJECT_SOURCE_DIR}/games/bof3/tests/dev_gym_mod.py
			$<TARGET_FILE:openbof3_client> ${PROJECT_BINARY_DIR}/captures/dev_gym_mod)
		set_tests_properties(bof3_client_dauna bof3_client_cedar_woods bof3_client_bunyan_raid bof3_client_mt_glaus_to_scena02 bof3_client_campaign_chapters bof3_client_field_traversal bof3_client_unrestricted_battle bof3_client_boss_dragon_parity bof3_client_progression_shops_camp bof3_client_boot_title_controls bof3_client_core_milestone_a bof3_client_rendering_media_parity bof3_client_side_activities bof3_client_gene bof3_client_disc bof3_client_dev_gym_mod PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300)
	endif()
endif()
