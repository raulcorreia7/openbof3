cmake_minimum_required(VERSION 3.28)
project(Bof3Transition LANGUAGES C CXX)

# Enhanced defines its own bof3_game. Keep its targets and cache outside the host build.
if(NOT PROJECT_IS_TOP_LEVEL)
	message(FATAL_ERROR "Configure the transitional runtime as a separate build.")
endif()
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(UNIX AND NOT APPLE)
	add_compile_options("$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
endif()
set(BASE_BUILD_PLATFORM ON)
add_subdirectory(../../../engine/base engine_base EXCLUDE_FROM_ALL)

find_package(Git REQUIRED)
find_package(Python3 3.11 REQUIRED COMPONENTS Interpreter)
set(COMPAT_DECOMP_DIR "" CACHE PATH "Local Git repository containing the pinned enhanced Decomp source")
set(BOF3_ENHANCED_DIR "" CACHE PATH "Local Enhanced repository with its PsyZ submodule")
option(BOF3_TRANSITION_LIVE_PORT "Use live working trees for decomp/enhanced transition sources instead of pinned git archive snapshots" OFF)
set(pin "${CMAKE_CURRENT_SOURCE_DIR}/../compat/revision.txt")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${pin}")
file(STRINGS "${pin}" revision LIMIT_COUNT 1)
set(host_revision 445d615539b114844cdbc71526a2d10182429591)

if(BOF3_TRANSITION_LIVE_PORT)
	if(NOT COMPAT_DECOMP_DIR OR NOT IS_DIRECTORY "${COMPAT_DECOMP_DIR}")
		message(FATAL_ERROR "BOF3_TRANSITION_LIVE_PORT=ON requires an existing COMPAT_DECOMP_DIR directory (got '${COMPAT_DECOMP_DIR}').")
	endif()
	if(NOT BOF3_ENHANCED_DIR OR NOT IS_DIRECTORY "${BOF3_ENHANCED_DIR}")
		message(FATAL_ERROR "BOF3_TRANSITION_LIVE_PORT=ON requires an existing BOF3_ENHANCED_DIR directory (got '${BOF3_ENHANCED_DIR}').")
	endif()
	if(NOT IS_DIRECTORY "${BOF3_ENHANCED_DIR}/third_party/psyz")
		message(FATAL_ERROR "BOF3_TRANSITION_LIVE_PORT=ON requires PsyZ at '${BOF3_ENHANCED_DIR}/third_party/psyz'.")
	endif()
	cmake_path(ABSOLUTE_PATH COMPAT_DECOMP_DIR NORMALIZE OUTPUT_VARIABLE _live_decomp_src)
	cmake_path(ABSOLUTE_PATH BOF3_ENHANCED_DIR NORMALIZE OUTPUT_VARIABLE _live_enhanced_src)
	set(_live_area_change "${_live_decomp_src}/src/engine/state/mode/game_area_change.c")
	set(_live_has_hook FALSE)
	if(EXISTS "${_live_area_change}")
		file(READ "${_live_area_change}" _live_area_change_src)
		if(_live_area_change_src MATCHES "HOOK_CHAPTER_CHANGE")
			set(_live_has_hook TRUE)
		endif()
	endif()
	if(NOT _live_has_hook)
		set(_live_fallback_decomp "${_live_enhanced_src}/third_party/bof3-decomp")
		set(_live_fallback_area_change "${_live_fallback_decomp}/src/engine/state/mode/game_area_change.c")
		if(EXISTS "${_live_fallback_area_change}")
			file(READ "${_live_fallback_area_change}" _live_fallback_area_change_src)
			if(_live_fallback_area_change_src MATCHES "HOOK_CHAPTER_CHANGE")
				message(STATUS "BOF3_TRANSITION_LIVE_PORT=ON: '${_live_decomp_src}' lacks HOOK_CHAPTER_CHANGE; using '${_live_fallback_decomp}'")
				set(_live_decomp_src "${_live_fallback_decomp}")
				set(_live_has_hook TRUE)
			endif()
		endif()
	endif()
	if(NOT _live_has_hook)
		message(FATAL_ERROR "BOF3_TRANSITION_LIVE_PORT=ON requires bof3-decomp's enhanced branch with HOOK_CHAPTER_CHANGE (set COMPAT_DECOMP_DIR=<path-to-enhanced-decomp>).")
	endif()
	execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${_live_decomp_src}" rev-parse HEAD
		OUTPUT_VARIABLE _live_decomp_rev OUTPUT_STRIP_TRAILING_WHITESPACE RESULT_VARIABLE _live_decomp_rc ERROR_QUIET)
	if(_live_decomp_rc EQUAL 0 AND _live_decomp_rev)
		set(revision "${_live_decomp_rev}")
	else()
		set(revision "live")
	endif()
	execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${_live_enhanced_src}" rev-parse HEAD
		OUTPUT_VARIABLE _live_host_rev OUTPUT_STRIP_TRAILING_WHITESPACE RESULT_VARIABLE _live_host_rc ERROR_QUIET)
	if(_live_host_rc EQUAL 0 AND _live_host_rev)
		set(host_revision "${_live_host_rev}")
	else()
		set(host_revision "live")
	endif()
	set(_bof3_decomp_resolved "${CMAKE_CURRENT_BINARY_DIR}/live-decomp")
	set(enhanced "${CMAKE_CURRENT_BINARY_DIR}/live-enhanced")
	# Stage the required subtrees into private build dirs so controls.py --live
	# projects on top of them and add_machine() compiles projected sources
	# without mutating the live working trees.
	function(stage_live src dst)
		execute_process(
			COMMAND "${Python3_EXECUTABLE}" -B -c
				"import pathlib, shutil, sys; src, dst = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2]); dst.mkdir(parents=True, exist_ok=True)\nfor rel in sys.argv[3:]:\n s, d = src/rel, dst/rel\n if not s.exists(): raise SystemExit(f'missing live source path: {s}')\n if s.is_dir(): shutil.copytree(s, d, dirs_exist_ok=True, symlinks=True, ignore=shutil.ignore_patterns('.git', '__pycache__'))\n else: d.parent.mkdir(parents=True, exist_ok=True); shutil.copy2(s, d)"
				"${src}" "${dst}" ${ARGN}
			COMMAND_ERROR_IS_FATAL ANY
		)
	endfunction()
	stage_live("${_live_decomp_src}" "${_bof3_decomp_resolved}"
		CMakeLists.txt asm cmake config include src tools LICENSE NOTICE)
	stage_live("${_live_enhanced_src}" "${enhanced}"
		src/api src/base src/console src/game src/runtime tools
		third_party/CMakeLists.txt third_party/minicoro third_party/sha1
		third_party/psyz/decomp third_party/psyz/psyz third_party/psyz/LICENSE
		LICENSE NOTICE)
	message(STATUS "Bof3Transition using live working trees: decomp=${_live_decomp_src} (${revision}), enhanced=${_live_enhanced_src} (${host_revision})")
else()
	# Generators run in private snapshots. Neither checkout needs to be on the pinned branch.
	function(snapshot dir repo commit)
		if(NOT IS_DIRECTORY "${repo}")
			message(FATAL_ERROR "Missing local repository at '${repo}'. Set COMPAT_DECOMP_DIR and BOF3_ENHANCED_DIR.")
		endif()
		string(SHA256 key "${commit};${ARGN}")
		if(NOT EXISTS "${dir}/.ready-${key}")
			file(MAKE_DIRECTORY "${dir}")
			execute_process(
				COMMAND "${GIT_EXECUTABLE}" --no-replace-objects -C "${repo}" archive
					--output=${dir}/source.tar "${commit}" -- ${ARGN}
				COMMAND_ERROR_IS_FATAL ANY
			)
			file(ARCHIVE_EXTRACT INPUT "${dir}/source.tar" DESTINATION "${dir}")
			file(REMOVE "${dir}/source.tar")
			file(TOUCH "${dir}/.ready-${key}")
		endif()
	endfunction()

	set(_bof3_decomp_resolved "${CMAKE_CURRENT_BINARY_DIR}/decomp-${revision}")
	set(enhanced "${CMAKE_CURRENT_BINARY_DIR}/enhanced-${host_revision}")
	snapshot("${_bof3_decomp_resolved}" "${COMPAT_DECOMP_DIR}" "${revision}"
		CMakeLists.txt asm cmake config include src tools LICENSE NOTICE)
	snapshot("${enhanced}" "${BOF3_ENHANCED_DIR}" "${host_revision}"
		src/api src/base src/console src/game src/runtime tools
		third_party/CMakeLists.txt third_party/minicoro third_party/sha1 LICENSE NOTICE)
	execute_process(COMMAND "${GIT_EXECUTABLE}" --no-replace-objects -C "${BOF3_ENHANCED_DIR}"
		rev-parse "${host_revision}:third_party/psyz"
		OUTPUT_VARIABLE provider_revision OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
	snapshot("${enhanced}/third_party/psyz" "${BOF3_ENHANCED_DIR}/third_party/psyz" "${provider_revision}"
		decomp psyz LICENSE)
endif()

# Package notices are copied from the pinned snapshots above.
set(notice_dir "${CMAKE_CURRENT_BINARY_DIR}/notices")
file(MAKE_DIRECTORY "${notice_dir}")
configure_file("${_bof3_decomp_resolved}/LICENSE" "${notice_dir}/bof3-decomp-LICENSE.txt" COPYONLY)
configure_file("${_bof3_decomp_resolved}/NOTICE" "${notice_dir}/bof3-decomp-NOTICE.txt" COPYONLY)
configure_file("${enhanced}/LICENSE" "${notice_dir}/bof3-enhanced-LICENSE.txt" COPYONLY)
configure_file("${enhanced}/NOTICE" "${notice_dir}/bof3-enhanced-NOTICE.txt" COPYONLY)
configure_file("${enhanced}/third_party/psyz/LICENSE" "${notice_dir}/psyz-LICENSE.txt" COPYONLY)
configure_file("${enhanced}/third_party/psyz/decomp/LICENSE" "${notice_dir}/psyz-decomp-LICENSE.txt" COPYONLY)
configure_file("${enhanced}/third_party/psyz/psyz/src/psyz/LICENSE" "${notice_dir}/psyz-runtime-LICENSE.txt" COPYONLY)
configure_file("${enhanced}/third_party/psyz/psyz/src/platform/LICENSE" "${notice_dir}/psyz-platform-LICENSE.txt" COPYONLY)
configure_file("${enhanced}/third_party/minicoro/LICENSE" "${notice_dir}/minicoro-LICENSE.txt" COPYONLY)
file(READ "${enhanced}/third_party/sha1/sha1.hpp" sha1_source)
string(REGEX MATCH "/\\*[^*]*\\*/" sha1_notice "${sha1_source}")
string(REGEX REPLACE "^/\\*[ \t\r\n]*" "" sha1_notice "${sha1_notice}")
string(REGEX REPLACE "[ \t\r\n]*\\*/$" "" sha1_notice "${sha1_notice}")
string(REGEX REPLACE "(^|\n)    " "\\1" sha1_notice "${sha1_notice}")
if(NOT sha1_notice MATCHES "Public Domain")
	message(FATAL_ERROR "Missing sha1.hpp attribution in the pinned snapshot")
endif()
file(WRITE "${notice_dir}/sha1-NOTICE.txt" "${sha1_notice}\n")

# Watch only source inputs. Generated snapshots live in the binary tree.
file(GLOB projection_inputs LIST_DIRECTORIES false CONFIGURE_DEPENDS
	"${CMAKE_CURRENT_SOURCE_DIR}/projection/*.py"
	"${CMAKE_CURRENT_SOURCE_DIR}/families/*.inc"
	"${CMAKE_CURRENT_SOURCE_DIR}/families/*.h"
	"${CMAKE_CURRENT_SOURCE_DIR}/*.h"
	"${CMAKE_CURRENT_SOURCE_DIR}/*.inc"
	"${CMAKE_CURRENT_SOURCE_DIR}/*.inc.c")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
	"${CMAKE_CURRENT_SOURCE_DIR}/controls.py" ${projection_inputs})
if(BOF3_TRANSITION_LIVE_PORT)
	set(_controls_args --live "${_live_decomp_src}" "${revision}" "${_live_enhanced_src}" "${host_revision}")
else()
	set(_controls_args "${COMPAT_DECOMP_DIR}" "${revision}" "${BOF3_ENHANCED_DIR}" "${host_revision}")
endif()
execute_process(
	COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/controls.py" ${_controls_args}
	WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
	COMMAND_ERROR_IS_FATAL ANY
)

function(add_machine)
	set(PROJECT_SOURCE_DIR "${enhanced}")
	set(BOF3_BUILD_GAME ON)
	set(BOF3_HAS_SDL OFF)
	set(ENHANCED_BUILD_GAME ON)
	set(ENHANCED_HAS_SDL OFF)
	set(BOF3_ENHANCED OFF)
	set(BOF3_PSYZ_DIR "${enhanced}/third_party/psyz")
	set(BOF3_DECOMP_DIR "${_bof3_decomp_resolved}")
	set(BOF3_NATIVE_EMIT_CACHE "" CACHE PATH "Optional private generator cache")
	add_library(bof3_warnings INTERFACE)
	add_library(bof3_minicoro INTERFACE)
	target_include_directories(bof3_minicoro SYSTEM INTERFACE "${enhanced}/third_party/minicoro")
	add_subdirectory("${enhanced}/third_party" provider EXCLUDE_FROM_ALL)
	foreach(part base console runtime game)
		add_subdirectory("${enhanced}/src/${part}" "${part}" EXCLUDE_FROM_ALL)
	endforeach()
endfunction()
add_machine()
include(plchar.cmake)
plchar_forms(bof3_machine)

# Select wrappers after native.py emits all state, pointer and export registrations.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
	"${CMAKE_CURRENT_SOURCE_DIR}/retirement.py" "${CMAKE_CURRENT_SOURCE_DIR}/replaced-sources.txt")
set(_retirement_select_args --select)
if(BOF3_TRANSITION_LIVE_PORT)
	list(APPEND _retirement_select_args --live)
endif()
execute_process(
	COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/retirement.py" ${_retirement_select_args}
	WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
	COMMAND_ERROR_IS_FATAL ANY
)
foreach(manifest IN ITEMS retired header-wrappers rodata-fills)
	file(STRINGS "${CMAKE_CURRENT_BINARY_DIR}/${manifest}.txt" omitted)
	list(TRANSFORM omitted PREPEND "${CMAKE_CURRENT_BINARY_DIR}/game/decomp/native/")
	set_source_files_properties(${omitted} TARGET_DIRECTORY native_game PROPERTIES HEADER_FILE_ONLY TRUE)
endforeach()

include(actor_commands.cmake)
set(session_adapters
	families/bmagic.cpp ../src/battle/bmagic_rules.cpp
	families/boss.cpp ../src/battle/boss_rules.cpp
	families/plchar.cpp ../src/field/personal_actions.cpp
	field_requests.cpp placement.cpp play_clock.cpp scenario_conditions.cpp scenario_variables.cpp
	actor_motion.cpp actor_turn.cpp block_motion.cpp actor_effects.cpp movement_step.cpp rock_collision.cpp
	battle_damage.cpp turn_order.cpp status_fade.cpp progression.cpp round_end.cpp turn_queue.cpp battle_rewards.cpp damage_numbers.cpp
	battle_flow.cpp battle_selection.cpp battle_turn_vitals.cpp sys_primitives.cpp
	ui_utilities.cpp item_queries.cpp frame_dispatch.cpp
	area_queries.cpp message_dispatch.cpp party_equip.cpp
	item_catalog.cpp ui_message_flow.cpp
	area_action_ops.cpp area_map_ops.cpp
	actor_ops.cpp ui_message_ops.cpp ui_text_ops.cpp
	game_ops.cpp game_script_ops.cpp party_ops.cpp sound_ops.cpp
	ui_panel_ops.cpp state_mode_ops.cpp actor_task_ops.cpp
	actor_script_ops.cpp area_scene_ops.cpp area_cell_exits.cpp ui_palette_ops.cpp
	gfx_ui_ops.cpp ui_panel_msg_ops.cpp ui_message_script_ops.cpp world_data_ops.cpp actor_world_ops.cpp actor_world_examine.cpp area_init_map_renderer.cpp
	area_overlay_ops.cpp menu_bmagic_overlay_ops.cpp area_scene_extra_ops.cpp
	area_floor_screen.cpp area_overlay_handler_tables.cpp bmagic_overlay_wave10_ops.cpp
	menu_commu_wave10.cpp menu_bate_wave10.cpp menu_shop_wave10.cpp menu_shisu_commu_wave10.cpp
	engine_misc_wave10_ops.cpp engine_world_camera_wave10.cpp engine_placement_actor_wave10.cpp
	ability.cpp collision.cpp combat.cpp controls.cpp diary.cpp encounter.cpp field.cpp field_walk_route.cpp field_party_modes.cpp formation.cpp inventory.cpp labels.cpp load_menu.cpp menu.cpp pace.cpp roster.cpp schedule.cpp shop.cpp walk.cpp walk_cells.cpp)
include(wave10c_adapters.cmake)
set(adapter_includes "${CMAKE_CURRENT_SOURCE_DIR}/../include;${CMAKE_CURRENT_SOURCE_DIR}/../../../engine/base/include")
target_sources(bof3_machine PRIVATE ${session_adapters})
set_source_files_properties(${session_adapters} TARGET_DIRECTORY bof3_machine
	PROPERTIES INCLUDE_DIRECTORIES "${adapter_includes}")

set_property(SOURCE schedule.cpp TARGET_DIRECTORY bof3_machine APPEND PROPERTY INCLUDE_DIRECTORIES "${CMAKE_CURRENT_BINARY_DIR}")

# Retail Logo_Main reads only PADstart. Keep the pinned source intact, narrow
# Enhanced's extra Confirm shortcut, and share OpenBOF3's integer MDEC decoder.
set(movie_dir "${enhanced}/src/console/cdrom")
set(retail_movie "${CMAKE_CURRENT_BINARY_DIR}/retail_movie.cpp")
add_custom_command(OUTPUT "${retail_movie}"
	COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/movie.py" "${movie_dir}/movie.cpp" "${retail_movie}"
	DEPENDS movie.py "${movie_dir}/movie.cpp"
	VERBATIM)
add_custom_target(bof3_retail_movie DEPENDS "${retail_movie}")
add_dependencies(bof3_psx bof3_retail_movie)
set_source_files_properties("${movie_dir}/movie.cpp" TARGET_DIRECTORY bof3_psx PROPERTIES HEADER_FILE_ONLY ON)
target_sources(bof3_psx PRIVATE "${retail_movie}")
set_source_files_properties("${retail_movie}" TARGET_DIRECTORY bof3_psx
	PROPERTIES
		GENERATED TRUE
		INCLUDE_DIRECTORIES "${movie_dir};${CMAKE_CURRENT_SOURCE_DIR}/../legacy/src;${adapter_includes}")

add_library(session_media_source STATIC disc_access.cpp ../legacy/src/disc_location.cpp)
target_include_directories(session_media_source PRIVATE ../legacy/src)
target_link_libraries(session_media_source PRIVATE engine::platform engine::paths bof3_psx)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
	add_subdirectory(../video video)
	add_library(bof3_transition SHARED session.cpp session_disc.cpp video_adapter.cpp)
	# The scalar rasterizer runs for every displayed pixel. Preserve explicit build modes.
	if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
		target_compile_options(bof3_video PRIVATE "$<$<CXX_COMPILER_ID:GNU,Clang>:-O2>")
	endif()
	target_include_directories(bof3_transition PRIVATE ../include "${CMAKE_CURRENT_BINARY_DIR}")
	set(_transition_code_target bof3_code)
	if(TARGET bof3_code_classic)
		set(_transition_code_target bof3_code_classic)
	endif()
	target_link_libraries(bof3_transition PRIVATE bof3::video session_media_source bof3_game ${_transition_code_target} bof3_machine engine::scalars
		"$<LINK_GROUP:RESCAN,bof3_psx,bof3_psx_backend>")
	# Enhanced's Linux diagnostic stack walk needs the module's actual text bounds.
	target_link_options(bof3_transition PRIVATE
		"LINKER:--defsym=__executable_start=ADDR(.text)"
		"LINKER:--version-script=${CMAKE_CURRENT_SOURCE_DIR}/exports.map" "LINKER:-z,defs")
	set_property(TARGET bof3_transition APPEND PROPERTY LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/exports.map")

	# Count compiled inputs, even when the linker discards some archive members.
	set(support "")
	foreach(target bof3_core bof3_platform bof3_psx bof3_machine bof3_game bof3_native_bindings
			bof3_native_runtime bof3_data_tables psyz bof3_transition bof3_video session_media_source engine_platform engine_io)
		string(APPEND support "$<JOIN:$<TARGET_OBJECTS:${target}>,\n>\n")
	endforeach()
	file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/support.txt" CONTENT "${support}")
	add_custom_command(OUTPUT retirement.tsv
		COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/retirement.py"
			"${CMAKE_OBJDUMP}" "${revision}" "${enhanced}"
		DEPENDS retirement.py support.txt retired.txt header-wrappers.txt rodata-fills.txt bof3_transition
		VERBATIM
	)
	add_custom_target(bof3_retirement ALL DEPENDS retirement.tsv)
endif()

option(BUILD_TESTING "Build the private campaign checks" ON)
if(BUILD_TESTING)
	enable_testing()
	add_subdirectory(tests)
endif()
