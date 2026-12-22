cmake_minimum_required(VERSION 3.25)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
	project(OpenBOFGameplay LANGUAGES CXX)
	include(CTest)
endif()
option(OPENBOF_GAMEPLAY_BENCHMARK "Build the standalone rules and video benchmarks" OFF)
add_subdirectory(video)
include(gameplay.cmake)
if(NOT OPENBOF_BUILD_BOF3)
	return()
endif()

option(BOF3_BUILD_CAMPAIGN "Build the private disc runtime from pinned local sources" OFF)
set(BOF3_SESSION_LIBRARY "" CACHE FILEPATH "Use a separately built campaign runtime")

add_subdirectory(compat)

add_library(bof3_story STATIC
	src/sys/flags.cpp
	src/ui/canvas.cpp
	src/ui/canvas_windows.cpp
	src/sys/save/party_save.cpp
	src/sys/dialogue/story_save.cpp
	src/sys/dialogue/story_save_codec.cpp
	src/sys/dialogue/dialogue_state.cpp
	src/sys/dialogue/dialogue_rules_parse.cpp
	src/sys/dialogue/dialogue_data.cpp
	src/sys/dialogue/dialogue_bundle.cpp
	src/sys/dialogue/dialogue_bundle_ops.cpp
	src/sys/dialogue/dialogue_session.cpp
	src/sys/dialogue/dialogue_pack.cpp
	src/sys/dialogue/dialogue_preview.cpp
)
add_library(bof3::story ALIAS bof3_story)
target_compile_features(bof3_story PUBLIC cxx_std_23)
target_include_directories(bof3_story PUBLIC include PRIVATE src)
target_link_libraries(bof3_story
	PUBLIC
		bof3::gameplay
	PRIVATE
		engine::base
		engine::io
		openbof::sdk_api
		engine::warnings
		tomlplusplus::tomlplusplus
)
if(UNIX AND NOT APPLE)
	target_compile_options(bof3_story PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
endif()

add_library(bof3_slice STATIC
	src/field/triggers.cpp
	src/field/chapter_triggers.cpp
	src/sys/input.cpp
	src/sys/fade.cpp
	src/title/title_screen.cpp
	src/menu/start_screen.cpp
	src/menu/name_entry.cpp
	src/menu/config_window.cpp
	src/camera/camera.cpp
	src/area/area_renderer.cpp
	src/area/area_model_renderer.cpp
	src/runtime.cpp
	src/runtime_reload.cpp
)
add_library(bof3::slice ALIAS bof3_slice)
target_compile_features(bof3_slice PUBLIC cxx_std_23)
target_include_directories(bof3_slice PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_sources(bof3_slice PUBLIC
	FILE_SET HEADERS
	BASE_DIRS include
	FILES
		include/bof3/battle_animation.hpp
		include/bof3/content.hpp
		include/bof3/field_story.hpp
		include/bof3/field_triggers.hpp
		include/bof3/woods_triggers.hpp
		include/bof3/cedar_scene.hpp
		include/bof3/domain/scene/cedar_ambush.hpp
		include/bof3/domain/scene/cedar_arrival_wake.hpp
		include/bof3/domain/scene/cedar_scene.hpp
		include/bof3/domain/scene/cedar_types.hpp
		include/bof3/map_geometry.hpp
		include/bof3/rpg_formulas.hpp
		include/bof3/combat_bindings.hpp
		include/bof3/field_bindings.hpp
		include/bof3/menu_bindings.hpp
		include/bof3/repeat_binding.hpp
		include/bof3/story_bindings.hpp
		include/bof3/session_controls.hpp
		include/bof3/session.hpp
		include/bof3/mine_triggers.hpp
		include/bof3/campaign_entry.hpp
		include/bof3/chapter_flow.hpp
		include/bof3/cage_escape.hpp
		include/bof3/whelp_scene.hpp
		include/bof3/domain/scene/whelp_awakening.hpp
		include/bof3/domain/scene/whelp_escape_train.hpp
		include/bof3/domain/scene/whelp_scene.hpp
		include/bof3/domain/scene/whelp_types.hpp
		include/bof3/ui_art.hpp
		include/bof3/world_map_content.hpp
)
target_link_libraries(bof3_slice
	PUBLIC
		bof3::gameplay
		bof3::video
		openbof::sdk_api
	PRIVATE
		bof3::story
		engine::platform
		engine::warnings
)

# The campaign receives a session table through the host. Only its adapter links the machine.
add_library(bof3_game SHARED)
set_target_properties(bof3_game PROPERTIES PREFIX "" OUTPUT_NAME game)
target_include_directories(bof3_game PRIVATE include src)
target_link_libraries(bof3_game PRIVATE openbof::sdk_api engine::platform engine::warnings)
# The game can launch from any working directory. Embed the base dependency
# manifest in the module so a mod resolves against the version being played.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/pack.toml")
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/pack.toml" campaign_manifest)
configure_file(src/sys/campaign_pack.hpp.in campaign_pack.hpp @ONLY)
if(BOF3_BUILD_CAMPAIGN OR BOF3_SESSION_LIBRARY OR BUILD_TESTING)
	add_library(bof3_campaign_data STATIC
		src/sys/campaign_catalog.cpp
		src/sys/campaign_catalog_readers.cpp
		src/sys/campaign_data.cpp
		src/sys/campaign_mount.cpp
		src/sys/campaign_control.cpp
		src/sys/campaign_mods.cpp
		src/sys/texture_pack.cpp
		src/sys/texture_pack_codec.cpp
	)
	target_include_directories(bof3_campaign_data PUBLIC include PRIVATE src "${CMAKE_CURRENT_BINARY_DIR}")
	target_link_libraries(bof3_campaign_data
		PUBLIC
			openbof::sdk_modding
			bof3::story
		PRIVATE
			engine::warnings
			tomlplusplus::tomlplusplus
	)
	if(UNIX AND NOT APPLE)
		target_compile_options(bof3_campaign_data PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
	endif()
endif()

set(bof3_game_entry_sources
	src/game.cpp
	src/campaign_display.cpp
	src/campaign_packs.cpp
)
if(BOF3_BUILD_CAMPAIGN OR BOF3_SESSION_LIBRARY)
	include(campaign.cmake)
	target_link_libraries(bof3_game PRIVATE bof3_campaign_data)
	target_sources(bof3_game PRIVATE ${bof3_game_entry_sources} src/sys/input.cpp)
	set(native_module bof3_legacy)
else()
	target_sources(bof3_game PRIVATE src/native_game.cpp)
	target_link_libraries(bof3_game PRIVATE bof3::slice)
	set(native_module bof3_game)
endif()

add_subdirectory(content/retail)
add_subdirectory(legacy)
if(TARGET bof3_session)
	# The comparison module supplies both the importer and its native game entry point.
	target_sources(bof3_legacy PRIVATE src/native_game.cpp)
	target_include_directories(bof3_legacy PRIVATE src)
	if(NOT BUILD_TESTING)
		set_target_properties(bof3_legacy bof3_slice bof3_gameplay PROPERTIES EXCLUDE_FROM_ALL TRUE)
	endif()
endif()
if(UNIX AND NOT APPLE)
	target_compile_options(bof3_slice PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
	target_compile_options(bof3_game PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
	# Existing isolation checks and local scripts still use the original module filename.
	add_custom_command(TARGET bof3_game POST_BUILD
		COMMAND "${CMAKE_COMMAND}" -E create_symlink "$<TARGET_FILE_NAME:bof3_game>"
			"$<TARGET_FILE_DIR:bof3_game>/libbof3_game.so" VERBATIM)
endif()

if(BUILD_TESTING)
	find_package(Python3 3.11 REQUIRED COMPONENTS Interpreter)
	add_test(NAME bof3_studio_pack COMMAND ${Python3_EXECUTABLE} -B "${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_studio_pack.py")
	add_test(NAME bof3_edition COMMAND ${Python3_EXECUTABLE} -B "${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_edition.py")
	add_test(NAME bof3_replay COMMAND ${Python3_EXECUTABLE} -B "${PROJECT_SOURCE_DIR}/tools/tests/test_verify_parity.py")
	add_executable(bof3_runtime_tests)
	target_include_directories(bof3_runtime_tests PRIVATE "${PROJECT_SOURCE_DIR}/sdk/tests/include")
	target_include_directories(bof3_runtime_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
	target_link_libraries(bof3_runtime_tests
		PRIVATE
			bof3::slice
			bof3::compat
			openbof::sdk_client
			engine::platform
			engine::test_main
			engine::warnings
	)
	target_compile_definitions(bof3_runtime_tests PRIVATE
		GAME_LIB_PATH="$<TARGET_FILE:${native_module}>"
		PACKS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/packs"
		TESTS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests"
	)
	if(TARGET bof3_session)
		target_compile_definitions(bof3_runtime_tests PRIVATE CAMPAIGN_LIB_PATH="$<TARGET_FILE:bof3_game>")
		if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
			target_compile_definitions(bof3_runtime_tests PRIVATE CAMPAIGN_ADAPTER_PATH="$<TARGET_FILE:bof3_session>")
		endif()
		add_dependencies(bof3_runtime_tests bof3_game bof3_session)
		if(TARGET openbof_client)
			add_test(NAME bof3_campaign_mod_menu COMMAND ${Python3_EXECUTABLE} -B
				"${CMAKE_CURRENT_SOURCE_DIR}/tests/campaign_mod_menu.py"
				"$<TARGET_FILE:openbof_client>" "${PROJECT_BINARY_DIR}/captures/campaign_mod_menu")
			set_tests_properties(bof3_campaign_mod_menu PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 180)
		endif()
	else()
		# Exercise the campaign entry under sanitizers without linking the disc provider.
		target_sources(bof3_runtime_tests PRIVATE ${bof3_game_entry_sources})
	endif()
	add_dependencies(bof3_runtime_tests ${native_module})
	target_link_libraries(bof3_runtime_tests PRIVATE bof3_campaign_data)
	add_executable(bof3_mod_tests "${PROJECT_SOURCE_DIR}/tests/fixtures/allocation_counter.cpp")
	target_include_directories(bof3_mod_tests PRIVATE src)
	target_link_libraries(bof3_mod_tests PRIVATE bof3_campaign_data engine::test_main engine::warnings)
	target_compile_definitions(bof3_mod_tests PRIVATE PACKS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/packs")
	add_doctest_source(bof3_runtime_tests bof3_texture_pack tests/texture_pack_test.cpp)
	add_doctest_source(bof3_mod_tests bof3_campaign_catalog tests/campaign_catalog_test.cpp)
	add_doctest_source(bof3_mod_tests bof3_campaign_mods tests/campaign_mods_test.cpp)
	target_sources(bof3_runtime_tests PRIVATE transition/battle_damage.cpp)
	add_doctest_source(bof3_runtime_tests bof3_damage_modifier transition/tests/battle_damage_modifier_test.cpp)
	add_doctest_source(bof3_runtime_tests bof3_runtime tests/runtime_test.cpp)
	add_doctest_source(bof3_runtime_tests bof3_scene_frame transition/tests/scene_frame_test.cpp)
	foreach(rule IN ITEMS
		field_requests placement play_clock scenario_conditions scenario_variables sys_primitives
		ui_utilities item_queries frame_dispatch
		area_queries message_dispatch party_equip
		item_catalog ui_message_flow
		area_action_ops area_map_ops
		actor_ops ui_message_ops ui_text_ops
		game_ops party_ops sound_ops
		ui_panel_ops state_mode_ops actor_task_ops
		actor_script_ops area_scene_ops ui_palette_ops
		gfx_ui_ops ui_panel_msg_ops world_data_ops actor_world_ops
		area_overlay_ops menu_bmagic_overlay_ops area_scene_extra_ops
		area_floor_screen bmagic_overlay_wave10_ops menu_commu_wave10 engine_misc_wave10_ops
		actor_motion actor_turn block_motion actor_effects movement_step route_wait rock_collision
		battle_damage battle_flow battle_members battle_selection battle_turn_vitals
		turn_order status_fade character_stats progression round_end turn_queue battle_rewards damage_numbers)
		add_doctest_source(bof3_runtime_tests bof3_${rule} tests/${rule}_test.cpp)
	endforeach()
	add_doctest_source(bof3_runtime_tests bof3_area_collision tests/area_collision_test.cpp)
	add_doctest_source(bof3_runtime_tests bof3_bmagic_rules tests/bmagic_rules_test.cpp)
	add_doctest_source(bof3_runtime_tests bof3_boss_rules tests/boss_rules_test.cpp)
	add_doctest_source(bof3_runtime_tests bof3_personal_actions tests/personal_actions_test.cpp)
	add_doctest_source(bof3_runtime_tests bof3_field_triggers tests/field_triggers_test.cpp)
	add_doctest_source(bof3_mod_tests bof3_campaign_control tests/campaign_control_test.cpp)
	add_doctest_source(bof3_mod_tests bof3_campaign_data tests/campaign_data_test.cpp)
	add_doctest_source(bof3_runtime_tests bof3_combat_modifiers tests/combat_modifiers_test.cpp)
	add_doctest_source(bof3_runtime_tests bof3_native_oracle_parity tests/native_oracle_parity_test.cpp)
	add_doctest_source(bof3_runtime_tests bof3_party_save tests/party_save_test.cpp)
	add_doctest_source(bof3_runtime_tests bof3_story_save tests/story_save_test.cpp)
	add_doctest_source(bof3_runtime_tests bof3_dialogue tests/dialogue_test.cpp)
	add_doctest_source(bof3_runtime_tests bof3_dialogue_data tests/dialogue_data_test.cpp)
	add_doctest_source(bof3_runtime_tests bof3_dialogue_state tests/dialogue_state_test.cpp)
	add_doctest_source(bof3_runtime_tests bof3_dialogue_menu tests/dialogue_menu_test.cpp)
	add_doctest_source(bof3_runtime_tests bof3_dialogue_bundle tests/dialogue_bundle_test.cpp)
	add_doctest_source(bof3_runtime_tests bof3_dialogue_session tests/dialogue_session_test.cpp)
	add_doctest_source(bof3_runtime_tests bof3_dialogue_preview tests/dialogue_preview_test.cpp)
	include(wave10c_tests.cmake)
endif()
