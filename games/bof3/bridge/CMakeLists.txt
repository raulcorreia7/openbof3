# BOF3 native decomp integration bridge: compiles read-only bof3-decomp (native_game_widescreen)
# and links it cleanly with games/bof3/runtime and OpenBOF services inside game.so.

set(BOF3_DECOMP_DIR "" CACHE PATH "Path to a read-only bof3-decomp checkout (enhanced branch)")
set(_bof3_decomp_explicit OFF)
if(BOF3_DECOMP_DIR)
	set(_bof3_decomp_resolved "${BOF3_DECOMP_DIR}")
	set(_bof3_decomp_explicit ON)
elseif(EXISTS "${PROJECT_SOURCE_DIR}/third_party/bof3-decomp/CMakeLists.txt")
	set(_bof3_decomp_resolved "${PROJECT_SOURCE_DIR}/third_party/bof3-decomp")
elseif(EXISTS "${PROJECT_SOURCE_DIR}/../bof3/decomp/CMakeLists.txt")
	set(_bof3_decomp_resolved "${PROJECT_SOURCE_DIR}/../bof3/decomp")
else()
	set(_bof3_decomp_resolved "${PROJECT_SOURCE_DIR}/third_party/bof3-decomp")
endif()
get_filename_component(_bof3_decomp_resolved "${_bof3_decomp_resolved}" ABSOLUTE)

if(NOT EXISTS "${_bof3_decomp_resolved}/CMakeLists.txt")
	if(_bof3_decomp_explicit)
		message(FATAL_ERROR "BOF3_DECOMP_DIR='${_bof3_decomp_resolved}' does not contain CMakeLists.txt")
	endif()
	message(STATUS "bof3_decomp_bridge: bof3-decomp not found at '${_bof3_decomp_resolved}'; skipping native bridge")
	return()
endif()

set(_prelude "${CMAKE_CURRENT_SOURCE_DIR}/host/port.h")
if(NOT EXISTS "${_prelude}")
	message(STATUS "bof3_decomp_bridge: waiting for games/bof3/bridge/host/port.h")
	return()
endif()

if(NOT TARGET psyq_compat)
	message(FATAL_ERROR "bof3_decomp_bridge requires psyq_compat from games/bof3/runtime")
endif()

find_package(Python3 REQUIRED COMPONENTS Interpreter)

set(_gen_root "${CMAKE_CURRENT_BINARY_DIR}/generated")
set(_gen_bof3 "${_gen_root}/games/bof3")
set(_hook_hdr "${_gen_bof3}/mod_hook_table.h")
set(_hook_table "${_bof3_decomp_resolved}/config/hooks.toml")
set(_hook_script "${PROJECT_SOURCE_DIR}/games/bof3/tools/gen_hook_table.py")
set(_generated_headers)

if(EXISTS "${_hook_script}")
	if(EXISTS "${_hook_table}")
		add_custom_command(OUTPUT "${_hook_hdr}"
			COMMAND "${Python3_EXECUTABLE}" "${_hook_script}" "${_hook_table}" "${_hook_hdr}"
			DEPENDS "${_hook_script}" "${_hook_table}"
			COMMENT "Generating BOF3 mod hook descriptor table" VERBATIM)
	else()
		add_custom_command(OUTPUT "${_hook_hdr}"
			COMMAND "${Python3_EXECUTABLE}" "${_hook_script}" --empty "${_hook_hdr}"
			DEPENDS "${_hook_script}"
			COMMENT "Generating empty BOF3 mod hook descriptor table" VERBATIM)
	endif()
	list(APPEND _generated_headers "${_hook_hdr}")
endif()

set(_disc_catalog "${_gen_bof3}/disc_catalog.h")
set(_disc_manifest "${_bof3_decomp_resolved}/config/disc.toml")
set(_disc_script "${PROJECT_SOURCE_DIR}/games/bof3/tools/disc_catalog.py")
if(EXISTS "${_disc_script}" AND EXISTS "${_disc_manifest}")
	add_custom_command(OUTPUT "${_disc_catalog}"
		COMMAND "${Python3_EXECUTABLE}" "${_disc_script}"
			--manifest "${_disc_manifest}" --output "${_disc_catalog}"
		DEPENDS "${_disc_script}" "${_disc_manifest}"
		COMMENT "Generating NTSC-U disc catalog" VERBATIM)
	list(APPEND _generated_headers "${_disc_catalog}")
endif()

set(_native_opts "")
if(NOT MSVC)
	set(_native_opts -fwrapv)
endif()
if(NOT DEFINED BOF3_DECOMP_NATIVE_CACHE AND DEFINED ENV{BOF3_DECOMP_NATIVE_CACHE} AND NOT "$ENV{BOF3_DECOMP_NATIVE_CACHE}" STREQUAL "")
	set(BOF3_DECOMP_NATIVE_CACHE "$ENV{BOF3_DECOMP_NATIVE_CACHE}" CACHE PATH "Cache dir for native.py emit output")
else()
	set(BOF3_DECOMP_NATIVE_CACHE "${PROJECT_BINARY_DIR}/.cache/native-emit" CACHE PATH "Cache dir for native.py emit output")
endif()

set(BOF3_DECOMP_BUILD_PSX OFF CACHE BOOL "" FORCE)
set(_decomp_python "")
set(_py_candidates
	"${BOF3_DECOMP_GENERATOR_PYTHON}"
	"${_bof3_decomp_resolved}/.venv/bin/python"
	"${PROJECT_SOURCE_DIR}/.venv/bin/python"
	"${PROJECT_SOURCE_DIR}/../bof3/decomp/.venv/bin/python"
	"${Python3_EXECUTABLE}"
	"/usr/bin/python3"
)
foreach(_cand IN LISTS _py_candidates)
	if(_cand AND EXISTS "${_cand}")
		execute_process(
			COMMAND "${_cand}" -c "import tomllib, yaml"
			RESULT_VARIABLE _py_rc
			OUTPUT_QUIET ERROR_QUIET
		)
		if(_py_rc EQUAL 0)
			set(_decomp_python "${_cand}")
			break()
		endif()
	endif()
endforeach()
if(NOT _decomp_python)
	message(FATAL_ERROR "bof3-decomp generators require a Python 3.11+ interpreter with PyYAML; set -DBOF3_DECOMP_GENERATOR_PYTHON=<path>")
endif()
set(BOF3_DECOMP_GENERATOR_PYTHON "${_decomp_python}" CACHE FILEPATH "Python interpreter with PyYAML for bof3-decomp generators" FORCE)
set(BOF3_DECOMP_NATIVE_BUNDLE "ARCHIVE" CACHE STRING "" FORCE)
set(BOF3_DECOMP_NATIVE_PSYQ_TARGET "psyq_compat" CACHE STRING "" FORCE)
set(BOF3_DECOMP_NATIVE_PRELUDE "${_prelude}" CACHE FILEPATH "" FORCE)
set(BOF3_DECOMP_NATIVE_COMPILE_DEFS "BOF3_PORT=1" CACHE STRING "" FORCE)
set(BOF3_DECOMP_NATIVE_COMPILE_OPTIONS "${_native_opts}" CACHE STRING "" FORCE)
set(BOF3_DECOMP_NATIVE_WIDESCREEN ON CACHE BOOL "" FORCE)
set(BOF3_DECOMP_NATIVE_WIDESCREEN_SPLIT ON CACHE BOOL "" FORCE)

add_subdirectory("${_bof3_decomp_resolved}" "${CMAKE_CURRENT_BINARY_DIR}/decomp" EXCLUDE_FROM_ALL)

set(_native_target native_game)
if(TARGET native_game_widescreen)
	set(_native_target native_game_widescreen)
elseif(NOT TARGET native_game)
	message(FATAL_ERROR "bof3-decomp at '${_bof3_decomp_resolved}' did not define native_game or native_game_widescreen")
endif()

get_target_property(_native_links "${_native_target}" LINK_LIBRARIES)
if(NOT BOF3_DECOMP_NATIVE_PSYQ_TARGET IN_LIST _native_links)
	message(FATAL_ERROR "bof3-decomp at '${_bof3_decomp_resolved}' did not select '${BOF3_DECOMP_NATIVE_PSYQ_TARGET}'")
endif()

foreach(_nt IN ITEMS native_game native_game_classic_delta native_game_widescreen native_slots)
	if(TARGET ${_nt})
		set_target_properties(${_nt} PROPERTIES
			INTERPROCEDURAL_OPTIMIZATION OFF
			INTERPROCEDURAL_OPTIMIZATION_RELEASE OFF
			UNITY_BUILD OFF
			POSITION_INDEPENDENT_CODE ON
		)
	endif()
endforeach()
foreach(_nt IN ITEMS native_game native_game_widescreen)
	if(TARGET ${_nt})
		if(NOT MSVC)
			target_compile_options(${_nt} PRIVATE $<$<AND:$<CONFIG:Release>,$<COMPILE_LANGUAGE:C>>:-O3>)
		endif()
		if(CMAKE_C_COMPILER_ID STREQUAL "GNU")
			target_compile_options(${_nt} PRIVATE -Wno-error=array-bounds)
		endif()
		if(UNIX AND NOT APPLE AND CMAKE_C_COMPILER_ID STREQUAL "GNU")
			target_compile_options(${_nt} PRIVATE -fno-gnu-unique)
		endif()
	endif()
endforeach()

set(_code_native_objs $<TARGET_OBJECTS:${_native_target}>)
if(TARGET native_game_classic_delta)
	set(_code_native_objs $<TARGET_OBJECTS:native_game> $<TARGET_OBJECTS:native_game_widescreen>)
endif()
add_library(bof3_code STATIC ${_code_native_objs} $<TARGET_OBJECTS:native_slots>)
set_target_properties(bof3_code PROPERTIES
	LINKER_LANGUAGE CXX
	INTERPROCEDURAL_OPTIMIZATION OFF
	INTERPROCEDURAL_OPTIMIZATION_RELEASE OFF
	UNITY_BUILD OFF
	POSITION_INDEPENDENT_CODE ON
)

set(_bridge_sources
	"${CMAKE_CURRENT_SOURCE_DIR}/state/native_runtime.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/state/extended_state.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/state/snapshot_codec.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/scene/biome_lighting.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/scene/scene_classifier.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/scene/scene_hooks.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/scene/scene_transition.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/ext/hook_bridge.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/ext/mod_hook_bridge.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/ext/sprite_composition.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/ext/emi_bridge.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/ext/text_i18n_bridge.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/ext/ui_action_router.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/ext/ui_rml_bridge.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/video/vram_texture_cache.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/video/gp0_decoder.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/video/scene_emitter.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/video/video_bridge.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/host/decomp_module_host.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/host/dev_bridge.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/host/dev_bridge_commands.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/host/dev_spell_catalog.cpp"
)

if(_bridge_sources)
	add_library(bof3_decomp_bridge STATIC ${_bridge_sources} ${_generated_headers})
	set_target_properties(bof3_decomp_bridge PROPERTIES
		CXX_STANDARD 23
		CXX_STANDARD_REQUIRED ON
		CXX_EXTENSIONS OFF
		POSITION_INDEPENDENT_CODE ON
		UNITY_BUILD OFF
	)
	target_include_directories(bof3_decomp_bridge PUBLIC
		"${PROJECT_SOURCE_DIR}"
		"${PROJECT_SOURCE_DIR}/games/bof3/runtime"
		"${CMAKE_CURRENT_SOURCE_DIR}"
		"${_gen_root}"
	)
	target_include_directories(bof3_decomp_bridge SYSTEM PRIVATE
		"${_bof3_decomp_resolved}/src"
		"${_bof3_decomp_resolved}/include"
		"${CMAKE_CURRENT_BINARY_DIR}/decomp/native"
	)
	if(MSVC)
		target_compile_options(bof3_decomp_bridge PRIVATE /J ${_native_opts} -DTARGET_PSX=0 -DBOF3_PORT=1)
	else()
		target_compile_options(bof3_decomp_bridge PRIVATE -funsigned-char ${_native_opts} -DTARGET_PSX=0 -DBOF3_PORT=1)
	endif()
	if(UNIX AND NOT APPLE AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
		target_compile_options(bof3_decomp_bridge PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
	endif()

	target_link_libraries(bof3_decomp_bridge
		PUBLIC
			engine::core
			engine::sim
			sdk::api
			bof3::systems
			bof3::data
			bof3::sim_rules
		PRIVATE
			psyq_compat
			ankerl::unordered_dense
	)
	set(_rescan_libs bof3_code)
	foreach(_dep IN ITEMS bof3_psx_runtime bof3_psx_gpu psx_backend)
		if(TARGET ${_dep})
			list(APPEND _rescan_libs ${_dep})
		endif()
	endforeach()
	if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND NOT APPLE)
		target_link_libraries(bof3_decomp_bridge PRIVATE "$<LINK_GROUP:RESCAN,${_rescan_libs}>")
	else()
		target_link_libraries(bof3_decomp_bridge PRIVATE ${_rescan_libs})
	endif()

	if(EMSCRIPTEN)
		add_library(game_bof3 STATIC host/game_module.cpp)
		target_include_directories(game_bof3 PRIVATE "${PROJECT_SOURCE_DIR}")
		target_link_libraries(game_bof3 PRIVATE bof3_decomp_bridge ${_rescan_libs} sdk::api engine::warnings)
	else()
		add_library(bof3_game SHARED "${CMAKE_CURRENT_SOURCE_DIR}/host/game_module.cpp")
		set_target_properties(bof3_game PROPERTIES
			PREFIX ""
			OUTPUT_NAME game
			RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
			C_VISIBILITY_PRESET hidden
			CXX_VISIBILITY_PRESET hidden
			VISIBILITY_INLINES_HIDDEN ON
		)
		target_include_directories(bof3_game PRIVATE "${PROJECT_SOURCE_DIR}")
		if(UNIX AND NOT APPLE)
			target_link_libraries(bof3_game PRIVATE "$<LINK_GROUP:RESCAN,bof3_decomp_bridge,${_rescan_libs}>" sdk::api engine::warnings)
		else()
			target_link_libraries(bof3_game PRIVATE bof3_decomp_bridge ${_rescan_libs} sdk::api engine::warnings)
		endif()
		if(UNIX AND NOT APPLE)
			target_compile_options(bof3_game PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
			target_link_options(bof3_game PRIVATE
				-Wl,-z,defs
				-Wl,--exclude-libs,ALL
				"-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/host/game_module.ver"
			)
		endif()
	endif()

	if(BUILD_TESTING AND TARGET engine::test_main)
		add_executable(bof3_bridge_tests
			tests/bridge_runtime_test.cpp
			tests/compat_abi_test.cpp
			tests/dev_bridge_scriptable_test.cpp
		)
		target_link_libraries(bof3_bridge_tests PRIVATE
			bof3_decomp_bridge
			bof3_psx_runtime
			bof3_psx_gpu
			psyq_compat
			engine::core
			engine::sim
			sdk::api
			engine::test_main
			engine::warnings
		)
		target_include_directories(bof3_bridge_tests PRIVATE
			"${PROJECT_SOURCE_DIR}"
			"${PROJECT_SOURCE_DIR}/games/bof3/runtime"
			"${_gen_root}"
		)
		target_include_directories(bof3_bridge_tests SYSTEM PRIVATE
			"${_bof3_decomp_resolved}/src"
			"${_bof3_decomp_resolved}/include"
		)
		target_compile_definitions(bof3_bridge_tests PRIVATE TARGET_PSX=0 BOF3_PORT=1)
		add_test(NAME bof3_bridge_tests COMMAND bof3_bridge_tests)
		set_tests_properties(bof3_bridge_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")
	endif()
else()
	message(STATUS "bof3_decomp_bridge: waiting for games/bof3/bridge/*.cpp")
endif()
