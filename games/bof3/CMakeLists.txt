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
	src/story/flags.cpp
	src/ui/canvas.cpp
	src/ui/canvas_windows.cpp
	src/save/party_save.cpp
	src/dialogue/story_save.cpp
	src/dialogue/story_save_codec.cpp
	src/dialogue/dialogue_state.cpp
	src/dialogue/dialogue_rules_parse.cpp
	src/dialogue/dialogue_data.cpp
	src/dialogue/dialogue_bundle.cpp
	src/dialogue/dialogue_bundle_ops.cpp
	src/dialogue/dialogue_session.cpp
	src/dialogue/dialogue_pack.cpp
	src/dialogue/dialogue_preview.cpp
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
	src/field/triggers.cpp
	src/field/chapter_triggers.cpp
	src/field/field_simulation.cpp
	src/ui/fade.cpp
	src/title/title_screen.cpp
	src/title/opening_flow.cpp
	src/dialogue/dialogue_box.cpp
	src/menu/start_screen.cpp
	src/menu/name_entry.cpp
	src/menu/config_window.cpp
	src/menu/window_chrome.cpp
	src/menu/field_menu.cpp
	src/shop/shop_screen.cpp
	src/inn/inn_service.cpp
	src/camp/camp_scene.cpp
	src/world_map/world_map.cpp
	src/save/save_system.cpp
	src/camera/camera.cpp
	src/camera/orbit_camera.cpp
	src/party/party_field.cpp
	src/area/area_presenter.cpp
	src/story/scene_runner.cpp
	src/story/act1_scenes.cpp
	src/story/childhood/chapter_types.cpp
	src/story/childhood/scena02_manor.cpp
	src/story/childhood/scena03_wyndia.cpp
	src/story/childhood/scena04_momo_tower.cpp
	src/story/childhood/scena05_contest.cpp
	src/story/childhood/scena06_rhapala.cpp
	src/story/childhood/scena07_angel_tower.cpp
	src/story/childhood/childhood_chapters.cpp
	src/story/early_adult/scena08_adult_mine.cpp
	src/story/early_adult/scena09_ogre_road.cpp
	src/story/early_adult/scena10_thieves_tomb.cpp
	src/story/early_adult/scena11_shisu.cpp
	src/story/early_adult/scena12_sea_of_trees.cpp
	src/story/early_adult/scena13_outer_sea.cpp
	src/story/early_adult/early_adult_chapters.cpp
	src/story/late_adult/late_adult_types.cpp
	src/story/late_adult/scena14_factory.cpp
	src/story/late_adult/scena15_dragnier.cpp
	src/story/late_adult/scena16_desert.cpp
	src/story/late_adult/scena17_caer_xhan.cpp
	src/story/late_adult/scena18_myria_station.cpp
	src/story/late_adult/scena19_finale.cpp
	src/story/late_adult/late_adult_chapters.cpp
	src/character/character_growth.cpp
	src/character/masters.cpp
	src/dragon/dragon_system.cpp
	src/magic/spell_timeline.cpp
	src/boss/boss_ai.cpp
	src/battle/command_ring.cpp
	src/battle/turn_scheduler.cpp
	src/battle/combat_resolver.cpp
	src/battle/battle_scene.cpp
	src/fishing/fishing_game.cpp
	src/fairy_village/fairy_village.cpp
	src/audio/sound_engine.cpp
	src/ui/hud_bridge.cpp
	src/ui/enhanced_overlay.cpp
	src/scripting/formula_bridge.cpp
	src/scripting/luau_runtime.cpp
	src/scripting/luau_events.cpp
	src/scripting/luau_prototypes.cpp
	src/scripting/luau_custom_areas.cpp
	src/scripting/luau_game_api.cpp
	src/world/area_cache.cpp
	src/world/cooked_content.cpp
	src/world/world_lifecycle.cpp
	src/world/world_step.cpp
	src/world/world_render.cpp
	src/battle_damage_fx.cpp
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
	src/ui/texture_pack.cpp
	src/ui/texture_pack_codec.cpp
)
add_library(bof3::slice ALIAS bof3_slice)
target_compile_features(bof3_slice PUBLIC cxx_std_23)
target_include_directories(bof3_slice PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_sources(bof3_slice PUBLIC
	FILE_SET HEADERS
	BASE_DIRS include
	FILES
		include/bof3/audio_cues.hpp
		include/bof3/battle_animation.hpp
		include/bof3/battle/battle_contracts.hpp
		include/bof3/components.hpp
		include/bof3/content.hpp
		include/bof3/cooked_content.hpp
		include/bof3/events.hpp
		include/bof3/field_story.hpp
		include/bof3/field_triggers.hpp
		include/bof3/woods_triggers.hpp
		include/bof3/domain/scene/cedar_ambush.hpp
		include/bof3/domain/scene/cedar_arrival_wake.hpp
		include/bof3/domain/scene/cedar_scene.hpp
		include/bof3/domain/scene/cedar_types.hpp
		include/bof3/map_geometry.hpp
		include/bof3/rpg_formulas.hpp
		include/bof3/mine_triggers.hpp
		include/bof3/cage_escape.hpp
		include/bof3/domain/scene/whelp_awakening.hpp
		include/bof3/domain/scene/whelp_escape_train.hpp
		include/bof3/domain/scene/whelp_scene.hpp
		include/bof3/domain/scene/whelp_types.hpp
		include/bof3/ui_art.hpp
		include/bof3/world.hpp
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

add_library(bof3_game SHARED src/game_module.cpp)
set_target_properties(bof3_game PROPERTIES PREFIX "" OUTPUT_NAME game)
target_include_directories(bof3_game PRIVATE include src)
target_link_libraries(bof3_game PRIVATE bof3::slice openbof::sdk_api engine::platform engine::warnings)

add_subdirectory(content/retail)
add_subdirectory(importer)
if(UNIX AND NOT APPLE)
	target_compile_options(bof3_slice PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
	target_compile_options(bof3_game PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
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
			bof3::story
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
	add_dependencies(bof3_runtime_tests bof3_game)

	target_sources(bof3_runtime_tests PRIVATE
		tests/texture_pack_test.cpp
		tests/area_collision_test.cpp
		tests/camera_parity_test.cpp
		tests/enemy_scaling_test.cpp
		tests/localization_test.cpp
		tests/bmagic_rules_test.cpp
		tests/boss_rules_test.cpp
		tests/personal_actions_test.cpp
		tests/field_triggers_test.cpp
		tests/combat_modifiers_test.cpp
		tests/party_save_test.cpp
		tests/story_save_test.cpp
		tests/dialogue_test.cpp
		tests/dialogue_data_test.cpp
		tests/dialogue_state_test.cpp
		tests/dialogue_menu_test.cpp
		tests/dialogue_bundle_test.cpp
		tests/dialogue_session_test.cpp
		tests/dialogue_preview_test.cpp
		tests/systems_domain_test.cpp
		tests/field_and_act1_test.cpp
		tests/battle_and_dragon_test.cpp
		tests/menus_world_save_test.cpp
		tests/minigames_audio_ui_test.cpp
		tests/story_childhood_test.cpp
		tests/story_early_adult_test.cpp
		tests/story_late_adult_test.cpp
		tests/scripting_extensibility_test.cpp
		tests/cooked_content_test.cpp
	)
	foreach(rule IN ITEMS
		field_requests placement play_clock scenario_conditions scenario_variables scenario_primitives
		frame_dispatch
		rpg_formulas
		actor_motion actor_turn block_motion actor_effects movement_step route_wait rock_collision
		battle_damage battle_flow battle_members battle_selection battle_turn_vitals
		turn_order status_fade character_stats progression round_end turn_queue battle_rewards damage_numbers)
		target_sources(bof3_runtime_tests PRIVATE tests/${rule}_test.cpp)
	endforeach()
	foreach(suite IN ITEMS scenario_act1 scenario_act2 scenario_act3 battle)
		target_sources(bof3_runtime_tests PRIVATE tests/domain/domain_${suite}_test.cpp)
	endforeach()
	add_test(NAME bof3_runtime_tests COMMAND bof3_runtime_tests)
	set_tests_properties(bof3_runtime_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")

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
	foreach(suite IN ITEMS
		world_locations
		multi_region_battles
		live_swap_and_save_v2
		cleanroom_wiring)
		target_sources(bof3_scenario_tests PRIVATE tests/scenarios/${suite}_test.cpp)
	endforeach()
	add_test(NAME bof3_scenario_tests COMMAND bof3_scenario_tests)
	set_tests_properties(bof3_scenario_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")
endif()

if(BUILD_TESTING AND TARGET openbof::sdk_client)
	add_library(bof3_ui_screens_test STATIC
		src/ui/ui_view_model.cpp
		src/ui/ui_system.cpp
		src/ui/ui_screen_validator.cpp
	)
	target_compile_features(bof3_ui_screens_test PUBLIC cxx_std_23)
	target_sources(bof3_ui_screens_test PUBLIC
		FILE_SET HEADERS
		BASE_DIRS include
		FILES
			include/bof3/dialogue_facial_bridge.hpp
			include/bof3/ui/ui_view_model.hpp
			include/bof3/ui/ui_system.hpp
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
	target_sources(bof3_runtime_tests PRIVATE tests/ui_screens_test.cpp)
	target_link_libraries(bof3_scenario_tests PRIVATE bof3_ui_screens_test)
	target_compile_definitions(bof3_scenario_tests PRIVATE BOF3_UI_DIR="${CMAKE_CURRENT_SOURCE_DIR}/ui")
endif()
