cmake_minimum_required(VERSION 3.25)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
	project(OpenBOFGameplay LANGUAGES CXX)
	include(CTest)
endif()
option(OPENBOF_GAMEPLAY_BENCHMARK "Build the standalone rules benchmark" OFF)
include(gameplay.cmake)
if(NOT OPENBOF_BUILD_BOF3)
	return()
endif()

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
	src/systems/localization.cpp
	src/systems/localization_font.cpp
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
	src/battle/battle_ai_director.cpp
	src/battle/battle_ai_director_setup.cpp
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
	src/runtime_routes.cpp
	src/runtime_render.cpp
	src/runtime_reload.cpp
	src/area_transition.cpp
	src/field_controller.cpp
	src/field_party_chain.cpp
	src/movie_controller.cpp
	src/battle_controller.cpp
	src/battle_controller_setup.cpp
	src/battle_controller_render.cpp
	src/battle_damage_fx.cpp
	src/dialogue_controller.cpp
	src/ui_bridge_controller.cpp
	src/menus_and_world.cpp
	src/menus_and_world_save.cpp
	src/menus_and_world_render.cpp
	src/systems/stats.cpp
	src/systems/party.cpp
	src/systems/inventory.cpp
	src/systems/battle.cpp
	src/systems/battle_phases.cpp
	src/systems/battle_rules.cpp
	src/systems/enemy_scaling.cpp
	src/systems/enemy_scaling_reactive.cpp
	src/systems/ui_contracts.cpp
	src/systems/area_registry.cpp
)
add_library(bof3::slice ALIAS bof3_slice)
target_compile_features(bof3_slice PUBLIC cxx_std_23)
target_include_directories(bof3_slice PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_sources(bof3_slice PUBLIC
	FILE_SET HEADERS
	BASE_DIRS include
	FILES
		include/bof3/audio_cues.hpp
		include/bof3/battle_ai_director.hpp
		include/bof3/battle_animation.hpp
		include/bof3/content.hpp
		include/bof3/field_story.hpp
		include/bof3/field_triggers.hpp
		include/bof3/woods_triggers.hpp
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
		include/bof3/session_media.hpp
		include/bof3/mine_triggers.hpp
		include/bof3/campaign_entry.hpp
		include/bof3/chapter_flow.hpp
		include/bof3/cage_escape.hpp
		include/bof3/domain/scene/whelp_awakening.hpp
		include/bof3/domain/scene/whelp_escape_train.hpp
		include/bof3/domain/scene/whelp_scene.hpp
		include/bof3/domain/scene/whelp_types.hpp
		include/bof3/ui_art.hpp
		include/bof3/world_map_content.hpp
		include/bof3/systems/stats.hpp
		include/bof3/systems/party.hpp
		include/bof3/systems/inventory.hpp
		include/bof3/systems/battle.hpp
		include/bof3/systems/battle_turn_regen.hpp
		include/bof3/systems/enemy_encounter_tier.hpp
		include/bof3/systems/enemy_scaling.hpp
		include/bof3/systems/localization.hpp
		include/bof3/systems/post_battle_recovery.hpp
		include/bof3/systems/world_tier.hpp
		include/bof3/systems/ui_contracts.hpp
		include/bof3/systems/area_registry.hpp
)
target_link_libraries(bof3_slice
	PUBLIC
		bof3::gameplay
		openbof::sdk_api
	PRIVATE
		bof3::story
		engine::platform
		engine::warnings
)

add_library(bof3_game SHARED src/native_game.cpp)
set_target_properties(bof3_game PROPERTIES PREFIX "" OUTPUT_NAME game)
target_include_directories(bof3_game PRIVATE include src)
target_link_libraries(bof3_game PRIVATE bof3::slice openbof::sdk_api engine::platform engine::warnings)
# The game can launch from any working directory. Embed the base dependency
# manifest in the module so a mod resolves against the version being played.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/pack.toml")
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/pack.toml" campaign_manifest)
configure_file(src/sys/campaign_pack.hpp.in campaign_pack.hpp @ONLY)
if(BUILD_TESTING)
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

add_subdirectory(content/retail)
add_subdirectory(importer)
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
			openbof::sdk_client
			engine::platform
			engine::test_main
			engine::warnings
	)
	target_compile_definitions(bof3_runtime_tests PRIVATE
		GAME_LIB_PATH="$<TARGET_FILE:bof3_game>"
		PACKS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/packs"
		TESTS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests"
	)
	# Exercise the campaign entry under sanitizers with an in-process session fixture.
	target_sources(bof3_runtime_tests PRIVATE ${bof3_game_entry_sources})
	add_dependencies(bof3_runtime_tests bof3_game)
	target_link_libraries(bof3_runtime_tests PRIVATE bof3_campaign_data)
	add_executable(bof3_mod_tests "${PROJECT_SOURCE_DIR}/tests/fixtures/allocation_counter.cpp")
	target_include_directories(bof3_mod_tests PRIVATE src)
	target_link_libraries(bof3_mod_tests PRIVATE bof3_campaign_data engine::test_main engine::warnings)
	target_compile_definitions(bof3_mod_tests PRIVATE PACKS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/packs")
	add_doctest_source(bof3_runtime_tests bof3_texture_pack tests/texture_pack_test.cpp)
	add_doctest_source(bof3_mod_tests bof3_campaign_catalog tests/campaign_catalog_test.cpp)
	add_doctest_source(bof3_mod_tests bof3_campaign_mods tests/campaign_mods_test.cpp)
	add_doctest_source(bof3_runtime_tests bof3_runtime tests/runtime_test.cpp)
	add_doctest_source(bof3_runtime_tests bof3_runtime_full_loop tests/runtime_full_loop_test.cpp)
	add_doctest_source(bof3_runtime_tests bof3_battle_runtime_wiring tests/battle_runtime_wiring_test.cpp)
	add_doctest_source(bof3_runtime_tests bof3_field_movie_wiring tests/field_movie_wiring_test.cpp)
	add_doctest_source(bof3_runtime_tests bof3_ui_dialogue_audio_wiring tests/ui_dialogue_audio_wiring_test.cpp)
	foreach(rule IN ITEMS
		field_requests placement play_clock scenario_conditions scenario_variables sys_primitives
		frame_dispatch
		rpg_formulas
		actor_motion actor_turn block_motion actor_effects movement_step route_wait rock_collision
		battle_damage battle_flow battle_members battle_selection battle_turn_vitals
		turn_order status_fade character_stats progression round_end turn_queue battle_rewards damage_numbers)
		add_doctest_source(bof3_runtime_tests bof3_${rule} tests/${rule}_test.cpp)
	endforeach()
	add_doctest_source(bof3_runtime_tests bof3_area_collision tests/area_collision_test.cpp)
	add_doctest_source(bof3_runtime_tests bof3_area_clipping tests/area_clipping_test.cpp)
	add_doctest_source(bof3_runtime_tests bof3_enemy_scaling tests/enemy_scaling_test.cpp)
	add_doctest_source(bof3_runtime_tests bof3_localization tests/localization_test.cpp)
	add_doctest_source(bof3_runtime_tests bof3_bmagic_rules tests/bmagic_rules_test.cpp)
	add_doctest_source(bof3_runtime_tests bof3_boss_rules tests/boss_rules_test.cpp)
	add_doctest_source(bof3_runtime_tests bof3_personal_actions tests/personal_actions_test.cpp)
	add_doctest_source(bof3_runtime_tests bof3_field_triggers tests/field_triggers_test.cpp)
	add_doctest_source(bof3_mod_tests bof3_campaign_control tests/campaign_control_test.cpp)
	add_doctest_source(bof3_mod_tests bof3_campaign_data tests/campaign_data_test.cpp)
	add_doctest_source(bof3_runtime_tests bof3_combat_modifiers tests/combat_modifiers_test.cpp)
	add_doctest_source(bof3_runtime_tests bof3_party_save tests/party_save_test.cpp)
	add_doctest_source(bof3_runtime_tests bof3_story_save tests/story_save_test.cpp)
	add_doctest_source(bof3_runtime_tests bof3_dialogue tests/dialogue_test.cpp)
	add_doctest_source(bof3_runtime_tests bof3_dialogue_data tests/dialogue_data_test.cpp)
	add_doctest_source(bof3_runtime_tests bof3_dialogue_state tests/dialogue_state_test.cpp)
	add_doctest_source(bof3_runtime_tests bof3_dialogue_menu tests/dialogue_menu_test.cpp)
	add_doctest_source(bof3_runtime_tests bof3_dialogue_bundle tests/dialogue_bundle_test.cpp)
	add_doctest_source(bof3_runtime_tests bof3_dialogue_session tests/dialogue_session_test.cpp)
	add_doctest_source(bof3_runtime_tests bof3_dialogue_preview tests/dialogue_preview_test.cpp)
	add_doctest_source(bof3_runtime_tests bof3_systems_domain tests/systems_domain_test.cpp)
	foreach(suite IN ITEMS scenario_act1 scenario_act2 scenario_act3 battle)
		add_doctest_source(bof3_runtime_tests bof3_domain_${suite} tests/domain/domain_${suite}_test.cpp)
	endforeach()

	add_executable(bof3_scenario_tests)
	target_include_directories(bof3_scenario_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
	target_link_libraries(bof3_scenario_tests
		PRIVATE
			bof3::slice
			engine::client
			engine::sim
			openbof::modding
			engine::io
			engine::base
			engine::test_main
			engine::warnings
	)
	add_doctest_source(bof3_scenario_tests bof3_battle_ai_director tests/battle_ai_director_test.cpp)
	foreach(suite IN ITEMS
		world_locations
		multi_region_battles
		boss_affix_roguelike
		live_swap_and_save_v2
		cleanroom_wiring
		ship_of_theseus)
		add_doctest_source(bof3_scenario_tests bof3_scenario_${suite} tests/scenarios/${suite}_test.cpp)
	endforeach()
endif()

# RmlUi component library and 1:1 legacy/modern UI screen validation targets.
# Kept strictly under a _test target so bof3_game and bof3_slice remain free of engine::client.
if(BUILD_TESTING AND TARGET openbof::sdk_client)
	add_library(bof3_ui_screens_test STATIC
		src/ui/bof3_ui_viewmodel.cpp
		src/ui/bof3_ui_system.cpp
		src/ui/ui_screen_validator.cpp
	)
	target_compile_features(bof3_ui_screens_test PUBLIC cxx_std_23)
	target_sources(bof3_ui_screens_test PUBLIC
		FILE_SET HEADERS
		BASE_DIRS include
		FILES
			include/bof3/dialogue_facial_bridge.hpp
			include/bof3/ui/bof3_ui_viewmodel.hpp
			include/bof3/ui/bof3_ui_system.hpp
			include/bof3/ui/ui_screen_validator.hpp
	)
	target_link_libraries(bof3_ui_screens_test
		PUBLIC
			openbof::sdk_client
			bof3::gameplay
		PRIVATE
			engine::warnings
	)
	target_link_libraries(bof3_runtime_tests PRIVATE bof3_ui_screens_test)
	target_compile_definitions(bof3_runtime_tests PRIVATE BOF3_UI_DIR="${CMAKE_CURRENT_SOURCE_DIR}/ui")
	add_doctest_source(bof3_runtime_tests bof3_ui_screens tests/ui_screens_test.cpp)
	target_link_libraries(bof3_scenario_tests PRIVATE bof3_ui_screens_test)
	target_compile_definitions(bof3_scenario_tests PRIVATE BOF3_UI_DIR="${CMAKE_CURRENT_SOURCE_DIR}/ui")
endif()
