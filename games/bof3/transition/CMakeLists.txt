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

find_package(Git REQUIRED)
find_package(Python3 3.11 REQUIRED COMPONENTS Interpreter)
set(COMPAT_DECOMP_DIR "" CACHE PATH "Local Git repository containing the pinned enhanced Decomp source")
set(BOF3_ENHANCED_DIR "" CACHE PATH "Local Enhanced repository with its PsyZ submodule")
set(pin "${CMAKE_CURRENT_SOURCE_DIR}/../compat/revision.txt")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${pin}")
file(STRINGS "${pin}" revision LIMIT_COUNT 1)
set(host_revision 8b375e6479e6f29199384333e61ea2e84670fc2d)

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
	src/api src/base src/console src/formats src/game src/runtime src/platform/video/software_video.cpp tools
	third_party/CMakeLists.txt third_party/minicoro third_party/sha1 LICENSE NOTICE)
execute_process(COMMAND "${GIT_EXECUTABLE}" --no-replace-objects -C "${BOF3_ENHANCED_DIR}"
	rev-parse "${host_revision}:third_party/psyz"
	OUTPUT_VARIABLE provider_revision OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
snapshot("${enhanced}/third_party/psyz" "${BOF3_ENHANCED_DIR}/third_party/psyz" "${provider_revision}"
	decomp psyz LICENSE)

# Watch only source inputs. Generated snapshots live in the binary tree.
file(GLOB projection_inputs LIST_DIRECTORIES false CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/projection/*.py"
    "${CMAKE_CURRENT_SOURCE_DIR}/families/*.inc"
    "${CMAKE_CURRENT_SOURCE_DIR}/families/*.h"
    "${CMAKE_CURRENT_SOURCE_DIR}/*.h"
    "${CMAKE_CURRENT_SOURCE_DIR}/*.inc")
list(REMOVE_ITEM projection_inputs "${CMAKE_CURRENT_SOURCE_DIR}/quad.inc") # raster.py
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/controls.py" ${projection_inputs})
execute_process(
    COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/controls.py"
        "${COMPAT_DECOMP_DIR}" "${revision}" "${BOF3_ENHANCED_DIR}" "${host_revision}"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    COMMAND_ERROR_IS_FATAL ANY
)

function(add_machine)
	set(PROJECT_SOURCE_DIR "${enhanced}")
	set(BOF3_BUILD_GAME ON)
	set(BOF3_HAS_SDL OFF)
	set(BOF3_ENHANCED OFF)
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

# World-owned systems replace these decisions. Keep generated wrappers in the manifest
# so the retirement audit can detect both reintroduced and missing units.
set(retired_units
	emi+etc+game+00/engine+party+party+party_follower.c
	emi+etc+game+00/engine+area+encounter+area_encounter_build.c
	emi+etc+game+00/engine+actor+motion+actor_snap_facing.c
	emi+etc+game+00/engine+area+map+area_walk_turn.c
	emi+etc+game+00/engine+area+map+area_is_step_too_high.c
	emi+etc+game+00/engine+area+map+area_idle_actor.c
	exe+slus_004_22/engine+party+character+char_ability_add.c
	exe+slus_004_22/engine+party+character+char_ability_get_cost.c
	exe+slus_004_22/engine+party+character+char_ability_get_element.c
	exe+slus_004_22/engine+party+party+party_abilities.c
	exe+slus_004_22/engine+party+party+party_count_abilities.c
	exe+slus_004_22/engine+party+party+party_zenny.c
	exe+slus_004_22/engine+party+item+item_add.c
	exe+slus_004_22/engine+party+item+item_remove.c
	exe+slus_004_22/engine+party+item+item_count.c
	exe+slus_004_22/engine+party+item+item_vital.c
	emi+etc+game+00/engine+state+scene+scene_request_chapter_advance.c
	emi+etc+game+00/engine+state+scene+scene_start.c
	exe+slus_004_22/engine+party+party+party_member_add.c
	emi+etc+game+00/engine+party+party+party_can_switch_leader.c
	emi+etc+game+00/engine+party+party+party_walk_transit.c
	emi+etc+game+00/engine+party+party+party_script_walk.c
	emi+etc+game+00/engine+party+party+party_field_walk.c
	emi+etc+game+00/engine+party+party+party_cell_walk.c
	emi+etc+game+00/engine+party+party+party_jump.c
	emi+etc+game+00/engine+party+party+party_ladder.c
	emi+etc+game+00/engine+party+party+party_run_frame.c
	emi+etc+game+00/engine+party+party+party_join.c
	emi+etc+game+00/engine+party+party+party_swap.c
	emi+etc+game+00/engine+actor+motion+actor_walk_step.c
	emi+etc+game+00/engine+area+collision+area_step_blocked.c
	emi+etc+game+00/engine+actor+motion+actor_movement.c
	emi+etc+game+00/engine+actor+motion+actor_pace.c
	emi+etc+game+00/engine+area+collision+area_can_step_between.c
	emi+etc+game+00/engine+area+collision+area_can_walk_between.c
	emi+etc+game+00/engine+state+battle+game_battle_entry.c
	emi+etc+game+00/engine+state+battle+game_battle_start_scripted.c
	exe+slus_004_22/engine+party+character+char_hp_ap.c
	exe+slus_004_22/engine+party+character+char_clear_status.c
	exe+slus_004_22/engine+party+character+char_restore.c
	emi+etc+game+00/engine+state+mode+game_scene_camera.c
	emi+etc+game+00/engine+state+mode+game_leader_switch.c
	emi+etc+game+00/engine+state+mode+game_world_map_request.c
	emi+etc+game+00/engine+state+mode+game_personal_requests.c
	emi+etc+game+00/engine+worldmap+world_map_run_location_guide.c
	emi+etc+game+01/overlays+title+game+01+title_update_start_button.c
	emi+etc+game+01/overlays+title+game+01+title_wait_fade.c
	emi+etc+game+01/overlays+title+game+01+title_selection.c
	emi+etc+shop+00/overlays+menu+shop+00+shop_category_labels.c
	emi+etc+start+08/overlays+menu+start+08+menu_camp_exit.c
	emi+etc+start+08/overlays+menu+start+08+menu_new_game.c
	emi+scenario+scena00+00/overlays+scenario+scena00+00+dauna_mine_whelp.c
	emi+scenario+scena00+00/overlays+scenario+scena00+00+dauna_mine_adult.c
	emi+scenario+scena01+00/overlays+scenario+scena01+00+bunyan_plate.c)
# The generator also indexes the original image handlers replaced by personal actions.
set(native_dir "${CMAKE_CURRENT_BINARY_DIR}/game/decomp/native")
file(STRINGS "${native_dir}/sources.tsv" actions REGEX "^emi[+]plchar[+].*[+]plchar(_[^/]+)?[.]c\t")
foreach(row IN LISTS actions)
    string(REGEX MATCH "^[^\t]+" unit "${row}")
    list(APPEND retired_units "${unit}")
endforeach()

# Project only complete single-word declarations before slot generation.
# A generated state region, pointer table or export makes the unit mandatory.
file(STRINGS "${native_dir}/sources.tsv" headers REGEX "[+]overlay_header[.]c\t")
set(module_ids)
foreach(row IN LISTS headers)
    string(REGEX MATCH "^([^\t]+)\t([^\t]+)\t" match "${row}")
    set(unit "${CMAKE_MATCH_1}")
    file(STRINGS "${CMAKE_MATCH_2}/overlay_header.c" marker LIMIT_COUNT 1)
    if(marker STREQUAL "/* EMI identifier only */")
        file(STRINGS "${native_dir}/${unit}" registrations REGEX "native_(state|ptrs|export)_")
        if(registrations)
            message(FATAL_ERROR "Retired unit ${unit} still has native registrations")
        endif()
        list(APPEND module_ids "${unit}")
    endif()
endforeach()
list(LENGTH module_ids module_count)
if(NOT module_count EQUAL 293)
    message(FATAL_ERROR "Review the changed set of ${module_count} identifier-only overlays against the pinned disc.")
endif()
list(APPEND retired_units ${module_ids})

# native.py emits a data wrapper for every image. Some contain dispatch
# functions or storage. Skip only files made entirely of header includes.
# Keep this separate from code retired by transferring gameplay ownership.
file(STRINGS "${native_dir}/sources.tsv" data_rows REGEX "/data[.]c\t")
set(header_wrappers)
foreach(row IN LISTS data_rows)
    string(REGEX MATCH "^[^\t]+" unit "${row}")
    file(STRINGS "${native_dir}/${unit}" lines)
    list(FILTER lines EXCLUDE REGEX [[^(/[*] Generated by tools/build/native[.]py: .* [*]/|#include "[^"]+[.]h")?$]])
    if("${lines}" STREQUAL "")
        list(APPEND header_wrappers "${unit}")
    endif()
endforeach()
file(GENERATE OUTPUT header-wrappers.txt CONTENT "$<JOIN:${header_wrappers},\n>\n")
foreach(unit IN LISTS retired_units header_wrappers)
    set_source_files_properties("${native_dir}/${unit}" TARGET_DIRECTORY native_game PROPERTIES HEADER_FILE_ONLY TRUE)
endforeach()
file(GENERATE OUTPUT retired.txt CONTENT "$<JOIN:${retired_units},\n>\n")

set(session_adapters
	families/plchar.cpp ../src/field/personal_actions.cpp
	ability.cpp combat.cpp controls.cpp diary.cpp encounter.cpp field.cpp formation.cpp inventory.cpp labels.cpp load_menu.cpp menu.cpp pace.cpp roster.cpp shop.cpp walk.cpp)
target_sources(bof3_machine PRIVATE ${session_adapters})
set_source_files_properties(${session_adapters} TARGET_DIRECTORY bof3_machine
	PROPERTIES INCLUDE_DIRECTORIES "${CMAKE_CURRENT_SOURCE_DIR}/../include")

# Retail Logo_Main reads only PADstart. Keep the pinned source intact, narrow
# Enhanced's extra Confirm shortcut, and share OpenBOF3's integer MDEC decoder.
set(movie_dir "${enhanced}/src/console/cdrom")
set(retail_movie "${CMAKE_CURRENT_BINARY_DIR}/retail_movie.cpp")
add_custom_command(OUTPUT "${retail_movie}"
	COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/movie.py" "${movie_dir}/movie.cpp" "${retail_movie}"
	DEPENDS movie.py "${movie_dir}/movie.cpp"
	VERBATIM)
add_custom_target(bof3_retail_movie DEPENDS "${retail_movie}")
add_dependencies(bof3_psx bof3_retail_movie)
set_source_files_properties("${movie_dir}/movie.cpp" TARGET_DIRECTORY bof3_psx PROPERTIES HEADER_FILE_ONLY ON)
target_sources(bof3_psx PRIVATE "${retail_movie}")
set_source_files_properties("${retail_movie}" TARGET_DIRECTORY bof3_psx
	PROPERTIES
		GENERATED TRUE
		INCLUDE_DIRECTORIES "${movie_dir};${CMAKE_CURRENT_SOURCE_DIR}/../legacy/src")

add_library(campaign_observer OBJECT observe.c)
target_link_libraries(campaign_observer PRIVATE bof3_psyq_compat)
target_compile_options(campaign_observer PRIVATE "$<TARGET_PROPERTY:bof3_native_bindings,COMPILE_OPTIONS>")
set(mine_replay "${CMAKE_CURRENT_SOURCE_DIR}/../tests/replays/dauna-exit.replay")
add_custom_command(OUTPUT mine_replay.inc
	COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/boot_fixture.py" "${mine_replay}" mine_replay.inc
	DEPENDS boot_fixture.py ../tools/replay.py ../tools/disc_source.py "${mine_replay}"
	VERBATIM)
add_executable(bof3_transition_boot_tests boot.cpp ../src/sys/input.cpp mine_replay.inc)
target_include_directories(bof3_transition_boot_tests PRIVATE ../include ../src "${CMAKE_CURRENT_BINARY_DIR}")
set_target_properties(bof3_transition_boot_tests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests")
target_link_libraries(bof3_transition_boot_tests PRIVATE campaign_observer bof3_game bof3_code bof3_machine
	"$<LINK_GROUP:RESCAN,bof3_psx,bof3_psx_backend>")
enable_testing()
foreach(input images idle start mine look)
	add_test(NAME boot_${input} COMMAND bof3_transition_boot_tests "${input}")
	set_tests_properties(boot_${input} PROPERTIES TIMEOUT 30)
endforeach()

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
	set(raster "${enhanced}/src/platform/video/software_video.cpp")
	add_custom_command(OUTPUT software.inc
		COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/raster.py" "${raster}" software.inc
		DEPENDS raster.py quad.inc "${raster}"
		VERBATIM)
	target_sources(bof3_transition_boot_tests PRIVATE raster_test.cpp software.inc)
	target_compile_definitions(bof3_transition_boot_tests PRIVATE BOF3_TEST_RASTER)
	add_test(NAME boot_raster COMMAND bof3_transition_boot_tests raster)
	add_library(bof3_transition SHARED session.cpp software.inc)
	# The scalar rasterizer runs for every displayed pixel. Preserve explicit build modes.
	if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
		target_compile_options(bof3_transition PRIVATE "$<$<CXX_COMPILER_ID:GNU,Clang>:-O2>")
	endif()
	target_include_directories(bof3_transition PRIVATE ../include "${CMAKE_CURRENT_BINARY_DIR}")
	target_link_libraries(bof3_transition PRIVATE bof3_game bof3_code bof3_machine
		"$<LINK_GROUP:RESCAN,bof3_psx,bof3_psx_backend>")
	# Enhanced's Linux diagnostic stack walk needs the module's actual text bounds.
	target_link_options(bof3_transition PRIVATE
		"LINKER:--defsym=__executable_start=ADDR(.text)"
		"LINKER:--version-script=${CMAKE_CURRENT_SOURCE_DIR}/exports.map" "LINKER:-z,defs")
	set_property(TARGET bof3_transition APPEND PROPERTY LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/exports.map")

	# Count compiled inputs, even when the linker discards some archive members.
	set(support "")
	foreach(target bof3_core bof3_platform bof3_psx bof3_machine bof3_game bof3_native_bindings
			bof3_native_runtime bof3_data_tables psyz bof3_transition)
		string(APPEND support "$<JOIN:$<TARGET_OBJECTS:${target}>,\n>\n")
	endforeach()
	file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/support.txt" CONTENT "${support}")
	add_custom_command(OUTPUT retirement.tsv
		COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/retirement.py"
			"${CMAKE_OBJDUMP}" "${revision}" "${enhanced}"
		DEPENDS retirement.py support.txt retired.txt header-wrappers.txt bof3_transition
		VERBATIM
	)
	add_custom_target(bof3_retirement ALL DEPENDS retirement.tsv)
endif()
