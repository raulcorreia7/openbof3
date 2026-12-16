option(BOF3_BUILD_CAMPAIGN "Build the private disc runtime from pinned local sources" OFF)
set(BOF3_SESSION_LIBRARY "" CACHE FILEPATH "Use a separately built campaign runtime")

add_subdirectory(compat)

add_library(bof3_slice STATIC
	src/battle/bmagic_rules.cpp
	src/battle/boss_rules.cpp
	src/field/triggers.cpp
	src/field/personal_actions.cpp
	src/field/chapter_triggers.cpp
	src/sys/input.cpp
	src/sys/flags.cpp
	src/sys/fade.cpp
	src/ui/canvas.cpp
	src/title/title_screen.cpp
	src/menu/start_screen.cpp
	src/menu/name_entry.cpp
	src/menu/config_window.cpp
	src/camera/camera.cpp
	src/area/area_renderer.cpp
	src/runtime.cpp
)
add_library(bof3::slice ALIAS bof3_slice)
target_compile_features(bof3_slice PUBLIC cxx_std_23)
target_include_directories(bof3_slice PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_sources(bof3_slice PUBLIC
	FILE_SET HEADERS
	BASE_DIRS include
	FILES
		include/bof3/ability_rules.hpp
		include/bof3/actor_schedule.hpp
		include/bof3/battle_animation.hpp
		include/bof3/battle_party.hpp
		include/bof3/bmagic_rules.hpp
		include/bof3/boss_rules.hpp
		include/bof3/content.hpp
		include/bof3/encounter_layout.hpp
		include/bof3/encounter_pacing.hpp
		include/bof3/field_contact.hpp
		include/bof3/field_forage.hpp
		include/bof3/field_actor.hpp
		include/bof3/field_controls.hpp
		include/bof3/field_motion.hpp
		include/bof3/roster.hpp
		include/bof3/walk_step.hpp
		include/bof3/walk_steering.hpp
		include/bof3/walk_dispatch.hpp
		include/bof3/walk_arrival.hpp
		include/bof3/cell_walk.hpp
		include/bof3/party_gather.hpp
		include/bof3/party_jump.hpp
		include/bof3/party_ladder.hpp
		include/bof3/party_modes.hpp
		include/bof3/party_walk.hpp
		include/bof3/script_walk.hpp
		include/bof3/walk_cells.hpp
		include/bof3/walk_velocity.hpp
		include/bof3/field_path.hpp
		include/bof3/field_story.hpp
		include/bof3/field_triggers.hpp
		include/bof3/personal_actions.hpp
		include/bof3/trigger_axis.hpp
		include/bof3/woods_triggers.hpp
		include/bof3/cedar_scene.hpp
		include/bof3/map_geometry.hpp
		include/bof3/combat_formulas.hpp
		include/bof3/vitals.hpp
		include/bof3/rpg_formulas.hpp
		include/bof3/inventory_rules.hpp
		include/bof3/shop_prices.hpp
		include/bof3/scripted_battle.hpp
		include/bof3/combat_bindings.hpp
		include/bof3/field_bindings.hpp
		include/bof3/menu_bindings.hpp
		include/bof3/repeat_binding.hpp
		include/bof3/story_bindings.hpp
		include/bof3/session_controls.hpp
		include/bof3/session.hpp
		include/bof3/title_sequence.hpp
		include/bof3/title_choice.hpp
		include/bof3/continue_menu.hpp
		include/bof3/save_record.hpp
		include/bof3/diary_menu.hpp
		include/bof3/menu_exit.hpp
		include/bof3/menu_labels.hpp
		include/bof3/mine_triggers.hpp
		include/bof3/campaign_entry.hpp
		include/bof3/chapter_flow.hpp
		include/bof3/cage_escape.hpp
		include/bof3/camera_orbit.hpp
		include/bof3/config_menu.hpp
		include/bof3/whelp_scene.hpp
		include/bof3/name_editor.hpp
		include/bof3/ui_art.hpp
		include/bof3/world_map_controls.hpp
		include/bof3/world_map_content.hpp
)
target_link_libraries(bof3_slice
	PUBLIC
		openbof3::sdk_api
		openbof3::sdk_pack
		openbof3::sdk_modding
	PRIVATE
		foundation::host
		openbof3::warnings
)

# The campaign receives a session table through the host. Only its adapter links the machine.
add_library(bof3_game SHARED)
set_target_properties(bof3_game PROPERTIES PREFIX "" OUTPUT_NAME game)
target_include_directories(bof3_game PRIVATE include src)
target_link_libraries(bof3_game PRIVATE openbof3::sdk_api foundation::host openbof3::warnings)
# The game can launch from any working directory. Embed the base dependency
# manifest in the module so a mod resolves against the version being played.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/pack.toml")
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/pack.toml" campaign_manifest)
configure_file(src/sys/campaign_pack.hpp.in campaign_pack.hpp @ONLY)
function(add_campaign_entry target)
    target_sources(${target} PRIVATE src/game.cpp src/sys/campaign_data.cpp)
    target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
    target_link_libraries(${target} PRIVATE openbof3::sdk_modding)
endfunction()

if(BOF3_BUILD_CAMPAIGN OR BOF3_SESSION_LIBRARY)
	include(campaign.cmake)
	add_campaign_entry(bof3_game)
	target_sources(bof3_game PRIVATE src/sys/input.cpp)
	set(native_module bof3_legacy)
else()
	target_sources(bof3_game PRIVATE src/native_game.cpp)
	target_link_libraries(bof3_game PRIVATE bof3::slice)
	set(native_module bof3_game)
endif()

add_subdirectory(legacy)
if(TARGET bof3_session)
	# The comparison module supplies both the importer and its native game entry point.
	target_sources(bof3_legacy PRIVATE src/native_game.cpp)
	target_include_directories(bof3_legacy PRIVATE src)
	if(NOT BUILD_TESTING)
		set_target_properties(bof3_legacy bof3_slice PROPERTIES EXCLUDE_FROM_ALL TRUE)
	endif()
endif()
if(UNIX AND NOT APPLE)
	target_compile_options(bof3_slice PRIVATE -fno-gnu-unique)
	target_compile_options(bof3_game PRIVATE -fno-gnu-unique)
	# Existing isolation checks and local scripts still use the original module filename.
	add_custom_command(TARGET bof3_game POST_BUILD
		COMMAND "${CMAKE_COMMAND}" -E create_symlink "$<TARGET_FILE_NAME:bof3_game>"
			"$<TARGET_FILE_DIR:bof3_game>/libbof3_game.so" VERBATIM)
endif()

if(BUILD_TESTING)
	find_package(Python3 3.11 REQUIRED COMPONENTS Interpreter)
	add_test(NAME bof3_replay COMMAND ${Python3_EXECUTABLE} -B "${PROJECT_SOURCE_DIR}/tools/test_verify_parity.py")
	add_executable(bof3_runtime_tests)
	target_include_directories(bof3_runtime_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
	target_link_libraries(bof3_runtime_tests
		PRIVATE
			bof3::slice
			bof3::compat
			openbof3::sdk_client
			foundation::host
			openbof3::test_main
			openbof3::warnings
	)
	target_compile_definitions(bof3_runtime_tests PRIVATE
		GAME_LIB_PATH="$<TARGET_FILE:${native_module}>"
		PACKS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/packs"
	)
	if(TARGET bof3_session)
		target_compile_definitions(bof3_runtime_tests PRIVATE CAMPAIGN_LIB_PATH="$<TARGET_FILE:bof3_game>")
		if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
			target_compile_definitions(bof3_runtime_tests PRIVATE CAMPAIGN_ADAPTER_PATH="$<TARGET_FILE:bof3_session>")
		endif()
		add_dependencies(bof3_runtime_tests bof3_game bof3_session)
	else()
		# Exercise the campaign entry under sanitizers without linking the disc provider.
		add_campaign_entry(bof3_runtime_tests)
	endif()
	add_dependencies(bof3_runtime_tests ${native_module})
	add_doctest_source(bof3_runtime_tests bof3_runtime tests/runtime_test.cpp)
	add_doctest_source(bof3_runtime_tests bof3_area_collision tests/area_collision_test.cpp)
	add_doctest_source(bof3_runtime_tests bof3_bmagic_rules tests/bmagic_rules_test.cpp)
	add_doctest_source(bof3_runtime_tests bof3_boss_rules tests/boss_rules_test.cpp)
	add_doctest_source(bof3_runtime_tests bof3_personal_actions tests/personal_actions_test.cpp)
	add_doctest_source(bof3_runtime_tests bof3_native_oracle_parity tests/native_oracle_parity_test.cpp)
endif()
