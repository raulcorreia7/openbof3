cmake_minimum_required(VERSION 3.25)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
project(OpenBOF VERSION 1.4.0 LANGUAGES C CXX)
set(OPENBOF_VERSION_PRERELEASE "")
if(OPENBOF_VERSION_PRERELEASE)
	set(OPENBOF_FULL_VERSION "${PROJECT_VERSION}-${OPENBOF_VERSION_PRERELEASE}")
else()
	set(OPENBOF_FULL_VERSION "${PROJECT_VERSION}")
endif()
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

option(ENGINE_BUILD_BOF3 "Build the BOF3 game module and retail importer" ${PROJECT_IS_TOP_LEVEL})
option(ENGINE_BUILD_BOF3_DECOMP "Build the native bof3-decomp runtime and bridge" ON)
option(ENGINE_BUILD_GAMEPLAY "Expose standalone gameplay rules to other games" OFF)
option(ENGINE_BUILD_CONTENT "Build the optional content importers" OFF)
option(ENGINE_BUILD_CLIENT "Build presentation libraries" ${PROJECT_IS_TOP_LEVEL})
option(ENGINE_BUILD_WEB "Build the Emscripten WebGL2 web host" ${EMSCRIPTEN})
option(ENABLE_STRICT_WARNINGS "Treat compiler warnings as errors" ON)
if(EMSCRIPTEN)
	set(_default_rhi_backend "webgl2")
elseif(ENGINE_BUILD_CLIENT)
	set(_default_rhi_backend "sdl_gpu")
else()
	set(_default_rhi_backend "null")
endif()
set(ENGINE_RHI_BACKEND "${_default_rhi_backend}" CACHE STRING "RHI link-seam backend: null | sdl_gpu | webgl2")
option(ENABLE_SLANG "Enable engine::slang shader compilation and PSO cache seam" ON)
if(ANDROID OR EMSCRIPTEN)
	set(_default_enable_av1 OFF)
else()
	set(_default_enable_av1 ON)
endif()
option(ENGINE_ENABLE_AV1 "Enable WebM AV1+Opus FMV decoder (dav1d + opus)" ${_default_enable_av1})
option(ENABLE_TRACY "Enable Tracy profiler instrumentation macros" OFF)
option(ENABLE_BENCHMARKS "Build microbenchmark suite (nanobench + mimalloc)" OFF)
if(EMSCRIPTEN)
	set(ENGINE_RUNTIME_LIB_TYPE STATIC)
else()
	set(ENGINE_RUNTIME_LIB_TYPE SHARED)
endif()

include(cmake/Targets.cmake)

if(NOT ENGINE_BUILD_CLIENT AND ((ENGINE_BUILD_BOF3 AND ENGINE_BUILD_BOF3_DECOMP AND NOT EMSCRIPTEN)
		OR ENABLE_BENCHMARKS OR (NOT ENGINE_RHI_BACKEND STREQUAL "null" AND NOT ENGINE_RHI_BACKEND STREQUAL "webgl2")))
	message(FATAL_ERROR "The native decomp bridge, benchmarks and desktop GPU backends require ENGINE_BUILD_CLIENT.")
endif()
if(ENGINE_BUILD_CLIENT AND NOT ENABLE_SLANG AND NOT ENGINE_RHI_BACKEND STREQUAL "null" AND NOT ENGINE_RHI_BACKEND STREQUAL "webgl2")
	message(FATAL_ERROR "ENGINE_BUILD_CLIENT with ENGINE_RHI_BACKEND='${ENGINE_RHI_BACKEND}' requires ENABLE_SLANG=ON for shader compilation. Set ENABLE_SLANG=ON or use ENGINE_RHI_BACKEND=null.")
endif()
if(NOT PROJECT_IS_TOP_LEVEL AND NOT DEFINED BUILD_TESTING)
	set(BUILD_TESTING OFF)
endif()
include(CTest)
include(cmake/SystemPackages.cmake)
include(cmake/Vendors.cmake)

# The full runtime loads directory and archive packs. Embedded users of
# engine::io can choose either adapter independently.
set(ENGINE_BUILD_PLATFORM ON)
set(CORE_BUILD_ZIP ON)
set(CORE_BUILD_RUNTIME ON)
add_subdirectory(engine/core)
add_subdirectory(engine/platform)
add_subdirectory(sdk/abi)
add_library(engine::game_abi ALIAS engine_game_sdk)
add_subdirectory(engine/sim)
add_subdirectory(engine/net)
add_subdirectory(engine/rhi)
if(ENGINE_BUILD_CLIENT)
	add_subdirectory(engine/vfx)
	add_subdirectory(engine/client)
	target_sources(engine_client PRIVATE ${VFX_SOURCES})
	target_sources(engine_client PUBLIC FILE_SET HEADERS BASE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}" FILES ${VFX_HEADERS})
endif()
set(ENGINE_HEADLESS_TARGET host_headless)
add_subdirectory(hosts/headless)
add_subdirectory(hosts/android)
if(PROJECT_IS_TOP_LEVEL AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
	add_executable(Engine::Headless ALIAS host_headless)
	set_target_properties(host_headless PROPERTIES EXPORT_NAME Headless INSTALL_RPATH "$ORIGIN/../lib")
	set_target_properties(engine_sim engine_core PROPERTIES INSTALL_RPATH "$ORIGIN")
	install(TARGETS host_headless EXPORT EngineSDK RUNTIME DESTINATION bin COMPONENT GameSDK)
	install(TARGETS engine_sim engine_core LIBRARY DESTINATION lib COMPONENT GameSDK)
endif()
if(ENGINE_BUILD_BOF3)
	set(ENGINE_BUILD_CONTENT ON)
endif()
add_subdirectory(sdk)
if(PROJECT_IS_TOP_LEVEL AND MINGW AND CMAKE_CROSSCOMPILING)
	function(install_windows_runtime component)
		install(TARGETS engine_core engine_sim
			RUNTIME_DEPENDENCY_SET ${component}
			RUNTIME DESTINATION bin COMPONENT ${component} ${ARGN})
		# Inspect the target PE imports with the cross toolchain on the Linux host.
		install(CODE [[
			set(CMAKE_GET_RUNTIME_DEPENDENCIES_PLATFORM "windows+pe")
			set(CMAKE_GET_RUNTIME_DEPENDENCIES_TOOL "objdump")
		]] COMPONENT ${component} ${ARGN})
		set(_dll_dirs ${CMAKE_FIND_ROOT_PATH})
		list(TRANSFORM _dll_dirs APPEND "/bin")
		foreach(_dir IN LISTS CMAKE_CXX_IMPLICIT_LINK_DIRECTORIES ENGINE_SDL3_LIBRARY_DIRS)
			get_filename_component(_runtime_prefix "${_dir}" DIRECTORY)
			list(APPEND _dll_dirs "${_runtime_prefix}/bin")
		endforeach()
		list(REMOVE_DUPLICATES _dll_dirs)
		install(RUNTIME_DEPENDENCY_SET ${component}
			DIRECTORIES "$<TARGET_FILE_DIR:engine_core>" ${_dll_dirs}
			PRE_EXCLUDE_REGEXES "^api-ms-win-" "^ext-ms-win-"
				"^(advapi32|dwrite|gdi32|imm32|kernel32|msvcrt|ole32|oleaut32|rpcrt4|setupapi)[.]dll$"
				"^(shell32|ucrtbase|user32|usp10|version|winmm|ws2_32)[.]dll$"
			RUNTIME DESTINATION bin COMPONENT ${component} ${ARGN})
	endfunction()
	install_windows_runtime(EditorFFI)
endif()
add_subdirectory(engine/modding)
if(EMSCRIPTEN AND ENGINE_BUILD_WEB AND ENGINE_BUILD_BOF3)
	# The web host pulls in the static module and its dependencies. Desktop
	# importers and standalone simulation libraries are separate targets.
	add_subdirectory(games/bof3 EXCLUDE_FROM_ALL)
elseif(ENGINE_BUILD_BOF3 OR ENGINE_BUILD_GAMEPLAY)
	add_subdirectory(games/bof3)
endif()
if(ENGINE_BUILD_WEB AND EMSCRIPTEN)
	add_subdirectory(hosts/web)
endif()
if(ENGINE_BUILD_CONTENT AND NOT EMSCRIPTEN)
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
	if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/vfx/CMakeLists.txt")
		add_subdirectory(tests/vfx)
	endif()
	add_test(NAME engine_system_packages COMMAND ${CMAKE_COMMAND}
		-P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/tests/system_packages.cmake)
	add_test(
		NAME engine_layer_hygiene
		COMMAND ${CMAKE_COMMAND} -DROOT=${CMAKE_CURRENT_SOURCE_DIR} -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/CheckLayerHygiene.cmake
	)
	add_test(NAME engine_layer_hygiene_fixtures COMMAND ${CMAKE_COMMAND}
		-DWORKDIR=${CMAKE_CURRENT_BINARY_DIR}/layer_hygiene_test
		-P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/tests/layer_hygiene.cmake)
endif()

if(ENGINE_RHI_BACKEND STREQUAL "sdl_gpu")
	set(ENGINE_CLIENT_TARGET host_desktop)
	add_subdirectory(hosts/client)
	add_subdirectory(hosts/launcher)
	set_target_properties(host_launcher PROPERTIES OUTPUT_NAME openbof-launcher)
	target_compile_definitions(host_launcher PRIVATE
		DEFAULT_CLIENT_BINARY="$<TARGET_FILE_NAME:host_desktop>"
		DEFAULT_APP_NAME="OpenBOF"
		DEFAULT_APP_VERSION="${OPENBOF_FULL_VERSION}"
	)
	add_dependencies(host_launcher host_desktop)
	if(BUILD_TESTING)
		add_test(NAME engine_launcher_dry_run COMMAND $<TARGET_FILE:host_launcher>
			--print-command --difficulty challenge --dragon-tier 10 --widescreen)
		set_tests_properties(engine_launcher_dry_run PROPERTIES
			PASS_REGULAR_EXPRESSION "--difficulty challenge --dragon-tier 10 --widescreen")
	endif()
	set_target_properties(host_desktop PROPERTIES OUTPUT_NAME openbof)
	target_compile_definitions(host_desktop PRIVATE
		DEFAULT_WINDOW_TITLE="OpenBOF"
		DEFAULT_APP_VERSION="${OPENBOF_FULL_VERSION}"
	)
	if(ENGINE_BUILD_BOF3)
		# Keep the development layout identical to the packaged UI without loading gameplay scripts.
		set(base_ui "${CMAKE_CURRENT_SOURCE_DIR}/games/bof3/packs/base/ui")
		file(GLOB_RECURSE ui_files CONFIGURE_DEPENDS RELATIVE "${base_ui}" "${base_ui}/*")
		foreach(ui_file IN LISTS ui_files)
			configure_file("${base_ui}/${ui_file}" "${PROJECT_BINARY_DIR}/packs/base/ui/${ui_file}" COPYONLY)
		endforeach()
		set(content_adapter bof3_importer)
		add_dependencies(host_desktop bof3_modules)
		target_compile_definitions(host_desktop PRIVATE
			DEFAULT_GAME_PATH="$<TARGET_FILE_NAME:bof3::game>"
			DEFAULT_ADAPTER_PATH="$<TARGET_FILE_NAME:${content_adapter}>"
			DEFAULT_PROVIDER_PATH="$<TARGET_FILE_NAME:${content_adapter}>"
			DEFAULT_PROFILE_NAME="bof3"
		)
		if(PROJECT_IS_TOP_LEVEL)
			get_target_property(default_game bof3::game ALIASED_TARGET)
			install(DIRECTORY games/bof3/packs DESTINATION . COMPONENT GameRuntime EXCLUDE_FROM_ALL
				FILES_MATCHING PATTERN "*.toml" PATTERN "*.rml" PATTERN "*.rcss" PATTERN "*.luau")
		endif()
		if(PROJECT_IS_TOP_LEVEL AND MINGW AND CMAKE_CROSSCOMPILING)
			install(TARGETS host_desktop host_launcher
				RUNTIME_DEPENDENCY_SET GameRuntime
				RUNTIME DESTINATION bin COMPONENT GameRuntime EXCLUDE_FROM_ALL)
			install(TARGETS ${default_game} ${content_adapter}
				RUNTIME_DEPENDENCY_SET GameRuntime
				RUNTIME DESTINATION lib COMPONENT GameRuntime EXCLUDE_FROM_ALL)
			install_windows_runtime(GameRuntime EXCLUDE_FROM_ALL)
		endif()
		if(PROJECT_IS_TOP_LEVEL AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
			install(TARGETS host_desktop host_launcher ${default_game} ${content_adapter}
				RUNTIME DESTINATION bin COMPONENT GameRuntime EXCLUDE_FROM_ALL
				LIBRARY DESTINATION lib COMPONENT GameRuntime EXCLUDE_FROM_ALL)
		endif()
		if(BUILD_TESTING)
			find_package(Python3 REQUIRED COMPONENTS Interpreter)
			add_test(NAME engine_help COMMAND $<TARGET_FILE:host_desktop> --help)
			set_tests_properties(engine_help PROPERTIES PASS_REGULAR_EXPRESSION "Usage:.*\\[options\\] \\[DISC\\].*--disc PATH")
			add_test(NAME engine_help_all COMMAND $<TARGET_FILE:host_desktop> --help-all)
			set_tests_properties(engine_help_all PROPERTIES PASS_REGULAR_EXPRESSION "--offscreen")
			add_test(NAME engine_version COMMAND $<TARGET_FILE:host_desktop> --version)
			set_tests_properties(engine_version PROPERTIES PASS_REGULAR_EXPRESSION "OpenBOF")
			add_test(NAME engine_requires_disc COMMAND ${Python3_EXECUTABLE} -c
				"import os, subprocess, sys; env = {k: v for k, v in os.environ.items() if k != 'ENGINE_DISC'}; r = subprocess.run([sys.argv[1]], env=env, capture_output=True, text=True); assert r.returncode != 0 and 'game disc is required' in r.stderr, (r.returncode, r.stderr)"
				$<TARGET_FILE:host_desktop>)
		endif()
	else()
		target_compile_definitions(host_desktop PRIVATE
			DEFAULT_GAME_PATH="" DEFAULT_ADAPTER_PATH="" DEFAULT_PROVIDER_PATH="" DEFAULT_PROFILE_NAME="openbof"
		)
	endif()
endif()

include(cmake/CheckDependencyGraph.cmake)
if(BUILD_TESTING)
	if(TARGET Engine::Headless AND NOT CMAKE_CROSSCOMPILING)
		add_test(NAME test_package_linux COMMAND ${Python3_EXECUTABLE} -B
			${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_package_linux.py)
		set(package_game "")
		if(TARGET host_desktop AND TARGET bof3::game)
			set(package_game "$<TARGET_FILE:bof3::game>")
		endif()
		set_tests_properties(test_package_linux PROPERTIES ENVIRONMENT
			"OPENBOF_TEST_BUILD=${PROJECT_BINARY_DIR};OPENBOF_TEST_GAME=${package_game}")
	endif()
	add_test(NAME engine_dependency_graph COMMAND ${CMAKE_COMMAND}
		-DCHECK=${CMAKE_CURRENT_SOURCE_DIR}/cmake/CheckDependencyGraph.cmake
		-DWORKDIR=${CMAKE_CURRENT_BINARY_DIR}/dependency_graph_test
		-P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/tests/dependency_graph.cmake)
endif()
