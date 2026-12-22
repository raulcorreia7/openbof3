cmake_minimum_required(VERSION 3.25)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
project(OpenBOF VERSION 0.1.0 LANGUAGES C CXX)
include(cmake/Toolchain.cmake)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_BUILD_RPATH_USE_ORIGIN ON)
if(NOT DEFINED CMAKE_VERIFY_INTERFACE_HEADER_SETS)
	set(CMAKE_VERIFY_INTERFACE_HEADER_SETS ON)
endif()
set(CMAKE_OPTIMIZE_DEPENDENCIES ON)
# Domain targets produce test runners. Only the two hosts go in bin/.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

option(OPENBOF_BUILD_BOF3 "Build the campaign and comparison modules" ${PROJECT_IS_TOP_LEVEL})
option(OPENBOF_BUILD_GAMEPLAY "Expose standalone gameplay rules to other games" OFF)
option(OPENBOF_BUILD_CONTENT "Build the optional content importers" OFF)
option(OPENBOF_BUILD_SANDBOX "Build the example conversion" ${PROJECT_IS_TOP_LEVEL})
option(OPENBOF_BUILD_CLIENT "Build presentation libraries" ${PROJECT_IS_TOP_LEVEL})
option(OPENBOF_BUILD_WEB "Build the Emscripten WebGL2 web host" ${EMSCRIPTEN})
option(ENABLE_STRICT_WARNINGS "Treat compiler warnings as errors" ON)
set(ENGINE_RHI_BACKEND "null" CACHE STRING "RHI link-seam backend: null | sdl_gpu | webgl2")
option(ENABLE_SLANG "Enable engine::slang shader compilation and PSO cache seam" ON)
option(ENABLE_TRACY "Enable Tracy profiler instrumentation macros" OFF)
option(ENABLE_BENCHMARKS "Build microbenchmark suite (nanobench + mimalloc)" OFF)
if(EMSCRIPTEN)
	set(OPENBOF_RUNTIME_LIB_TYPE STATIC)
else()
	set(OPENBOF_RUNTIME_LIB_TYPE SHARED)
endif()

add_library(engine_warnings INTERFACE)
add_library(engine::warnings ALIAS engine_warnings)
target_compile_options(engine_warnings INTERFACE
	$<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wall -Wextra -Wconversion -Wsign-conversion>
	$<$<AND:$<BOOL:${ENABLE_STRICT_WARNINGS}>,$<CXX_COMPILER_ID:GNU,Clang,AppleClang>>:-Werror>
	$<$<CXX_COMPILER_ID:MSVC>:/W4>
	$<$<AND:$<BOOL:${ENABLE_STRICT_WARNINGS}>,$<CXX_COMPILER_ID:MSVC>>:/WX>
)

if(NOT OPENBOF_BUILD_CLIENT AND (OPENBOF_BUILD_BOF3 OR ENABLE_BENCHMARKS OR (NOT ENGINE_RHI_BACKEND STREQUAL "null" AND NOT ENGINE_RHI_BACKEND STREQUAL "webgl2")))
	message(FATAL_ERROR "The campaign, benchmarks and desktop GPU backends require OPENBOF_BUILD_CLIENT.")
endif()
if(OPENBOF_BUILD_CLIENT AND NOT ENABLE_SLANG AND NOT ENGINE_RHI_BACKEND STREQUAL "null" AND NOT ENGINE_RHI_BACKEND STREQUAL "webgl2")
	message(FATAL_ERROR "OPENBOF_BUILD_CLIENT with ENGINE_RHI_BACKEND='${ENGINE_RHI_BACKEND}' requires ENABLE_SLANG=ON for shader compilation. Set ENABLE_SLANG=ON or use ENGINE_RHI_BACKEND=null.")
endif()
if(NOT PROJECT_IS_TOP_LEVEL AND NOT DEFINED BUILD_TESTING)
	set(BUILD_TESTING OFF)
endif()
include(CTest)
include(cmake/SystemPackages.cmake)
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
include(cmake/md4c.cmake)
include(cmake/box3d.cmake)
include(cmake/recast.cmake)
include(cmake/allocators.cmake)
set(ENGINE_ALLOCATOR "${OPENBOF3_ALLOCATOR}")
if(BUILD_TESTING)
	include(cmake/doctest.cmake)
endif()

# The full runtime loads directory and archive packs. Embedded users of
# engine::io can choose either adapter independently.
set(BASE_BUILD_PLATFORM ON)
set(BASE_ZIP ON)
set(BASE_BUILD_RUNTIME ON)
add_subdirectory(engine/base)
add_subdirectory(sdk/abi)
add_library(engine::game_abi ALIAS openbof_game_sdk)
add_subdirectory(engine/sim)
# Legacy shared-registry symbol retained for existing runtime_test and sandbox module checks.
target_compile_definitions(engine_sim PRIVATE ENGINE_GAME_PRODUCT_LEGACY_SYMBOL="openbof3_game_get_api")
if(OPENBOF_BUILD_CLIENT AND ENABLE_SLANG)
	add_subdirectory(engine/slang)
endif()
add_subdirectory(engine/rhi)
if(OPENBOF_BUILD_CLIENT)
	add_subdirectory(engine/client)
endif()
set(ENGINE_HEADLESS_TARGET openbof_headless)
add_subdirectory(engine/hosts/headless)
if(OPENBOF_BUILD_WEB AND EMSCRIPTEN)
	add_subdirectory(engine/hosts/web)
endif()
if(PROJECT_IS_TOP_LEVEL AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
	add_executable(OpenBOF::Headless ALIAS openbof_headless)
	set_target_properties(openbof_headless PROPERTIES EXPORT_NAME Headless INSTALL_RPATH "$ORIGIN/../lib")
	set_target_properties(engine_sim engine_base PROPERTIES INSTALL_RPATH "$ORIGIN")
	install(TARGETS openbof_headless EXPORT OpenBOF RUNTIME DESTINATION bin COMPONENT GameSDK)
	install(TARGETS engine_sim engine_base LIBRARY DESTINATION lib COMPONENT GameSDK)
endif()
if(OPENBOF_BUILD_BOF3)
	set(OPENBOF_BUILD_CONTENT ON)
endif()
add_subdirectory(sdk)
if(OPENBOF_BUILD_SANDBOX)
	add_subdirectory(games/sandbox)
endif()
if(OPENBOF_BUILD_BOF3 OR OPENBOF_BUILD_GAMEPLAY)
	add_subdirectory(games/bof3)
endif()
if(OPENBOF_BUILD_CONTENT)
	if(NOT TARGET bof3_retail)
		add_subdirectory(games/bof3/content/retail)
	endif()
	add_subdirectory(sdk/ffi)
	if(TARGET sdk_ffi_c_test)
		target_compile_definitions(sdk_ffi_c_test PRIVATE OPENBOF_GOLDEN_DIR_ENV="BOF3_GOLDEN_DIR")
	endif()
endif()
if(ENABLE_BENCHMARKS)
	add_subdirectory(benchmarks)
endif()

if(BUILD_TESTING)
	find_package(Python3 REQUIRED COMPONENTS Interpreter)
	add_subdirectory(tests/properties)
	add_test(NAME openbof_system_packages COMMAND ${CMAKE_COMMAND}
		-P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/tests/system_packages.cmake)
	add_test(
		NAME openbof_layer_hygiene
		COMMAND ${CMAKE_COMMAND} -DROOT=${CMAKE_CURRENT_SOURCE_DIR} -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/CheckLayerHygiene.cmake
	)
	add_test(NAME openbof_layer_hygiene_fixtures COMMAND ${CMAKE_COMMAND}
		-DWORKDIR=${CMAKE_CURRENT_BINARY_DIR}/layer_hygiene_test
		-P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/tests/layer_hygiene.cmake)
	add_test(NAME test_scaffold COMMAND ${Python3_EXECUTABLE} -B
		${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_scaffold.py)
	add_test(NAME test_package_linux COMMAND ${Python3_EXECUTABLE} -B
		${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_package_linux.py)
endif()

if(ENGINE_RHI_BACKEND STREQUAL "sdl_gpu")
	set(ENGINE_CLIENT_TARGET openbof_client)
	add_subdirectory(engine/hosts/client)
	set_target_properties(openbof_client PROPERTIES OUTPUT_NAME openbof)
	target_compile_definitions(openbof_client PRIVATE
		DEFAULT_WINDOW_TITLE="OpenBOF"
		DEFAULT_APP_VERSION="${PROJECT_VERSION}"
	)
	if(OPENBOF_BUILD_BOF3)
		if(TARGET bof3_session)
			set(content_adapter bof3_session)
			add_custom_target(bof3_campaign DEPENDS openbof_client bof3_game bof3_session)
			add_custom_target(bof3_comparison DEPENDS openbof_client bof3_legacy)
		else()
			set(content_adapter bof3_legacy)
			add_dependencies(openbof_client bof3_game bof3_legacy)
		endif()
		target_compile_definitions(openbof_client PRIVATE
			DEFAULT_GAME_PATH="$<TARGET_FILE_NAME:bof3_game>"
			DEFAULT_ADAPTER_PATH="$<TARGET_FILE_NAME:${content_adapter}>"
			DEFAULT_PROFILE_NAME="libbof3_game"
		)
		if(BUILD_TESTING)
			find_package(Python3 REQUIRED COMPONENTS Interpreter)
			find_program(AST_GREP_EXECUTABLE ast-grep)
			if(AST_GREP_EXECUTABLE AND Python3_VERSION VERSION_GREATER_EQUAL "3.11")
				add_test(NAME bof3_source_map COMMAND ${Python3_EXECUTABLE} -B
					${PROJECT_SOURCE_DIR}/games/bof3/tools/tests/test_source_map.py)
			endif()
			add_test(NAME openbof_help COMMAND $<TARGET_FILE:openbof_client> --help)
			set_tests_properties(openbof_help PROPERTIES PASS_REGULAR_EXPRESSION "Usage:.*\\[options\\] \\[DISC\\].*--disc PATH")
			add_test(NAME openbof_help_all COMMAND $<TARGET_FILE:openbof_client> --help-all)
			set_tests_properties(openbof_help_all PROPERTIES PASS_REGULAR_EXPRESSION "--offscreen")
			add_test(NAME openbof_version COMMAND $<TARGET_FILE:openbof_client> --version)
			set_tests_properties(openbof_version PROPERTIES PASS_REGULAR_EXPRESSION "OpenBOF")
			add_test(NAME openbof_requires_disc COMMAND ${Python3_EXECUTABLE} -c
				"import subprocess, sys; r = subprocess.run([sys.argv[1]], capture_output=True, text=True); assert r.returncode != 0 and 'game disc is required' in r.stderr, (r.returncode, r.stderr)"
				$<TARGET_FILE:openbof_client>)
			if(TARGET bof3_session)
				set(session_args --legacy $<TARGET_FILE:bof3_legacy>)
			endif()
			add_test(NAME bof3_client_retail_boot COMMAND ${Python3_EXECUTABLE} -B
				${PROJECT_SOURCE_DIR}/games/bof3/tests/retail_boot_and_dauna.py
				$<TARGET_FILE:openbof_client> ${PROJECT_BINARY_DIR}/captures/retail_boot ${session_args})
			set_tests_properties(bof3_client_retail_boot PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 180)
		endif()
	else()
		target_compile_definitions(openbof_client PRIVATE
			DEFAULT_GAME_PATH="" DEFAULT_ADAPTER_PATH="" DEFAULT_PROFILE_NAME="openbof"
		)
	endif()
endif()

include(cmake/CheckDependencyGraph.cmake)
if(BUILD_TESTING)
	add_test(NAME openbof_dependency_graph COMMAND ${CMAKE_COMMAND}
		-DCHECK=${CMAKE_CURRENT_SOURCE_DIR}/cmake/CheckDependencyGraph.cmake
		-DWORKDIR=${CMAKE_CURRENT_BINARY_DIR}/dependency_graph_test
		-P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/tests/dependency_graph.cmake)
endif()
