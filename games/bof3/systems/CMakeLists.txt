# Layer 2: games/bof3/systems/{core,party,field,battle,world,script,save}/
# Story-agnostic, GPU-free, platform-free, PS1-struct-free C++23 mechanics, scripts, and abstracted saves.
set(_games_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")

# --- core (includes ordering table CPU collector & modding pipelines) ---
add_library(bof3_core STATIC
	core/area_cache.cpp
	core/catalog_view.cpp
	core/flag_bank.cpp
	core/game_rand.cpp
	core/psx_prim_emitter.cpp
	core/rule_pipelines.cpp
)
add_library(bof3::core ALIAS bof3_core)
add_library(bof3::modding ALIAS bof3_core)
add_library(bof3::overlays_shared ALIAS bof3_core)
target_compile_features(bof3_core PUBLIC cxx_std_23)
target_sources(bof3_core PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_games_root}"
	FILES
		core/area_cache.hpp
		core/catalog_view.hpp
		core/flag_bank.hpp
		core/game_rand.hpp
		core/play_clock.hpp
		core/precision.hpp
		core/psx_prim_emitter.hpp
		core/rule_pipelines.hpp
		core/tick_cadence.hpp
		core/events.hpp
		core/components.hpp
		core/rpg_formulas.hpp
)
target_link_libraries(bof3_core
	PUBLIC
		bof3::schema
		bof3::gameplay
		openbof::sdk_api
		engine::core
	PRIVATE
		engine::warnings
)
if(UNIX AND NOT APPLE AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
	target_compile_options(bof3_core PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
endif()

# --- party ---
add_library(bof3_party STATIC
	party/dragon.cpp
	party/equipment.cpp
	party/growth_table.cpp
	party/masters.cpp
	party/progression.cpp
	party/systems_inventory.cpp
	party/systems_party.cpp
	party/systems_stats.cpp
)
add_library(bof3::party ALIAS bof3_party)
target_compile_features(bof3_party PUBLIC cxx_std_23)
target_sources(bof3_party PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_games_root}"
	FILES
		party/dragon.hpp
		party/equipment.hpp
		party/masters.hpp
		party/progression.hpp
		party/inventory.hpp
		party/party.hpp
		party/post_battle_recovery.hpp
		party/stats.hpp
)
target_link_libraries(bof3_party
	PUBLIC
		bof3::core
		bof3::gameplay
		openbof::sdk_api
	PRIVATE
		engine::warnings
)

# --- save ---
add_library(bof3_save STATIC
	save/memory_card.cpp
	save/ps1_save_data.cpp
	save/world_snapshot.cpp
)
add_library(bof3::save ALIAS bof3_save)
target_compile_features(bof3_save PUBLIC cxx_std_23)
target_sources(bof3_save PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_games_root}"
	FILES
		save/memory_card.hpp
		save/ps1_save_data.hpp
		save/world_snapshot.hpp
)
target_link_libraries(bof3_save
	PUBLIC
		engine::core
	PRIVATE
		engine::warnings
)

# --- script ---
add_library(bof3_script STATIC
	script/actor_script_ops.cpp
	script/actor_script_vm.cpp
	script/setup_stream_vm.cpp
)
add_library(bof3::script ALIAS bof3_script)
target_compile_features(bof3_script PUBLIC cxx_std_23)
target_sources(bof3_script PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_games_root}"
	FILES
		script/actor_script_vm.hpp
		script/setup_stream_vm.hpp
)
target_link_libraries(bof3_script
	PUBLIC
		bof3::core
		bof3::gameplay
	PRIVATE
		engine::warnings
)

# --- battle ---
add_library(bof3_battle STATIC
	battle/combat_actions.cpp
	battle/combat_resolver.cpp
	battle/command_ring.cpp
	battle/turn_scheduler.cpp
)
add_library(bof3::battle ALIAS bof3_battle)
target_compile_features(bof3_battle PUBLIC cxx_std_23)
target_sources(bof3_battle PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_games_root}"
	FILES
		battle/combat_resolver.hpp
		battle/command_ring.hpp
		battle/turn_scheduler.hpp
)
target_link_libraries(bof3_battle
	PUBLIC
		bof3::core
		bof3::party
		bof3::gameplay
		bof3::schema
		openbof::sdk_api
	PRIVATE
		engine::warnings
)

# --- field (field movement, dialogue, camp/inn/shop menus, fishing, faerie village) ---
add_library(bof3_field STATIC
	field/camp_menu.cpp
	field/camp_scene.cpp
	field/dialogue_box.cpp
	field/fairy_village_controller.cpp
	field/field_camera.cpp
	field/field_collision.cpp
	field/field_controller.cpp
	field/field_party_actions.cpp
	field/fishing_catalog.cpp
	field/fishing_controller.cpp
	field/inn_controller.cpp
	field/menu_overlay_helpers.cpp
	field/personal_action_entity.cpp
	field/shop_controller.cpp
)
add_library(bof3::field ALIAS bof3_field)
add_library(bof3::dialogue ALIAS bof3_field)
add_library(bof3::menu ALIAS bof3_field)
add_library(bof3::minigames ALIAS bof3_field)
target_compile_features(bof3_field PUBLIC cxx_std_23)
target_sources(bof3_field PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_games_root}"
	FILES
		field/camp_menu.hpp
		field/camp_scene.hpp
		field/dialogue_box.hpp
		field/fairy_village_controller.hpp
		field/field_camera.hpp
		field/field_controller.hpp
		field/fishing_controller.hpp
		field/inn_controller.hpp
		field/menu_overlay_helpers.hpp
		field/personal_action_entity.hpp
		field/shop_controller.hpp
)
target_link_libraries(bof3_field
	PUBLIC
		bof3::core
		bof3::party
		bof3::battle
		bof3::save
		bof3::gameplay
		bof3::schema
		openbof::sdk_api
	PRIVATE
		engine::warnings
)

# --- world ---
add_library(bof3_worldmap STATIC
	world/region_registry.cpp
	world/world_map_controller.cpp
)
add_library(bof3::worldmap ALIAS bof3_worldmap)
add_library(bof3::world ALIAS bof3_worldmap)
target_compile_features(bof3_worldmap PUBLIC cxx_std_23)
target_sources(bof3_worldmap PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_games_root}"
	FILES
		world/world_map_controller.hpp
)
target_link_libraries(bof3_worldmap
	PUBLIC
		bof3::core
		bof3::field
		bof3::gameplay
		bof3::schema
	PRIVATE
		engine::warnings
)

if(BUILD_TESTING AND TARGET engine::test_main)
	add_executable(bof3_core_tests tests/core_test.cpp)
	target_link_libraries(bof3_core_tests PRIVATE bof3::core engine::test_main engine::warnings)
	add_test(NAME bof3_core_tests COMMAND bof3_core_tests)
	set_tests_properties(bof3_core_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")

	add_executable(bof3_modding_tests tests/modding_test.cpp)
	target_link_libraries(bof3_modding_tests PRIVATE bof3::core engine::test_main engine::warnings)
	target_compile_definitions(bof3_modding_tests PRIVATE BOF3_PACKS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../packs")
	add_test(NAME bof3_modding_tests COMMAND bof3_modding_tests)
	set_tests_properties(bof3_modding_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")

	add_executable(bof3_party_tests tests/party_test.cpp)
	target_link_libraries(bof3_party_tests PRIVATE bof3::party engine::test_main engine::warnings)
	add_test(NAME bof3_party_tests COMMAND bof3_party_tests)
	set_tests_properties(bof3_party_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")

	add_executable(bof3_dialogue_tests tests/dialogue_box_test.cpp)
	target_link_libraries(bof3_dialogue_tests PRIVATE bof3::field engine::test_main engine::warnings)
	add_test(NAME bof3_dialogue_tests COMMAND bof3_dialogue_tests)
	set_tests_properties(bof3_dialogue_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")

	add_executable(bof3_menu_tests tests/menu_domain_test.cpp)
	target_link_libraries(bof3_menu_tests PRIVATE bof3::field engine::test_main engine::warnings)
	add_test(NAME bof3_menu_tests COMMAND bof3_menu_tests)
	set_tests_properties(bof3_menu_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")

	add_executable(bof3_minigames_tests tests/minigames_test.cpp)
	target_link_libraries(bof3_minigames_tests PRIVATE bof3::field bof3::importer engine::test_main engine::warnings)
	add_test(NAME bof3_minigames_tests COMMAND bof3_minigames_tests)
	set_tests_properties(bof3_minigames_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")

	add_executable(bof3_script_tests tests/script_vm_test.cpp)
	target_link_libraries(bof3_script_tests PRIVATE bof3::script engine::test_main engine::warnings)
	add_test(NAME bof3_script_tests COMMAND bof3_script_tests)
	set_tests_properties(bof3_script_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")

	add_executable(bof3_save_tests tests/save_test.cpp)
	target_link_libraries(bof3_save_tests PRIVATE bof3::save engine::test_main engine::warnings)
	add_test(NAME bof3_save_tests COMMAND bof3_save_tests)
	set_tests_properties(bof3_save_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")
endif()
