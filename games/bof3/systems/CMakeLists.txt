# Layer 2: games/bof3/systems/{core,party,field,battle,world,script,save}/
# Story-agnostic, GPU-free, platform-free, PS1-struct-free C++23 mechanics, scripts, and abstracted saves.
set(_games_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")

add_library(bof3_systems STATIC
	core/area_cache.cpp
	core/catalog_seed.cpp
	core/catalog_view.cpp
	core/flag_bank.cpp
	core/game_rand.cpp
	core/psx_prim_emitter.cpp
	core/rule_pipelines.cpp
	core/stable_id_registry.cpp
	party/dragon.cpp
	party/dragon_data.cpp
	party/equipment.cpp
	party/growth_table.cpp
	party/masters.cpp
	party/progression.cpp
	party/inventory.cpp
	party/party.cpp
	party/stats.cpp
	save/memory_card_browser.cpp
	save/ps1_save_data.cpp
	save/retail_save_mapper.cpp
	save/world_snapshot_bridge.cpp
	save/world_snapshot_codec.cpp
	script/actor_script_flow.cpp
	script/actor_script_ops.cpp
	script/actor_script_vm.cpp
	script/setup_stream_vm.cpp
	battle/battle_roster.cpp
	battle/combat_damage_rolls.cpp
	battle/combat_dragon_dispatch.cpp
	battle/combat_magic_actions.cpp
	battle/combat_physical_item.cpp
	battle/combat_status_round.cpp
	battle/combat_targeting_learn.cpp
	battle/command_ring.cpp
	battle/enemy_action_director.cpp
	battle/turn_scheduler.cpp
	field/camp_equip_service.cpp
	field/camp_field_magic.cpp
	field/camp_menu.cpp
	field/camp_scene.cpp
	field/dialogue_box.cpp
	field/dialogue_parser.cpp
	field/fairy_village_facilities.cpp
	field/fairy_village_sim.cpp
	field/camera.cpp
	field/collision.cpp
	field/controller.cpp
	field/party_actions.cpp
	field/fishing_catalog.cpp
	field/fishing_controller.cpp
	field/inn_controller.cpp
	field/personal_action_entity.cpp
	field/shop_controller.cpp
	world/region_registry.cpp
	world/map_controller.cpp
)
add_library(bof3::systems ALIAS bof3_systems)
target_compile_features(bof3_systems PUBLIC cxx_std_23)
target_sources(bof3_systems PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_games_root}"
	FILES
		core/area_cache.hpp
		core/catalog_view.hpp
		core/dispatch_table.hpp
		core/flag_bank.hpp
		core/game_rand.hpp
		core/play_clock.hpp
		core/precision.hpp
		core/psx_prim_emitter.hpp
		core/rule_pipelines.hpp
		core/tick_cadence.hpp
		core/events.hpp
		core/types.hpp
		core/rpg_formulas.hpp
		party/dragon.hpp
		party/equipment.hpp
		party/growth_table.hpp
		party/masters.hpp
		party/progression.hpp
		party/inventory.hpp
		party/party.hpp
		party/post_battle_recovery.hpp
		party/stats.hpp
		save/memory_card.hpp
		save/ps1_save_data.hpp
		save/world_snapshot.hpp
		script/actor_script_vm.hpp
		script/setup_stream_vm.hpp
		battle/battle_roster.hpp
		battle/combat_resolver.hpp
		battle/command_ring.hpp
		battle/contracts.hpp
		battle/enemy_action_director.hpp
		battle/turn_scheduler.hpp
		field/camp_menu.hpp
		field/camp_scene.hpp
		field/dialogue_box.hpp
		field/fairy_village_controller.hpp
		field/camera.hpp
		field/controller.hpp
		field/fishing_controller.hpp
		field/inn_controller.hpp
		field/personal_action_entity.hpp
		field/shop_controller.hpp
		world/map_controller.hpp
		world/region_registry.hpp
)
target_link_libraries(bof3_systems
	PUBLIC
		bof3::schema
		bof3::gameplay
		sdk::api
		engine::core
	PRIVATE
		bof3::extras
		engine::warnings
)
if(UNIX AND NOT APPLE AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
	target_compile_options(bof3_systems PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
endif()

if(BUILD_TESTING AND TARGET engine::test_main)
	add_executable(bof3_systems_tests
		tests/core_party_test.cpp
		tests/field_script_test.cpp
		tests/save_modding_test.cpp
	)
	target_link_libraries(bof3_systems_tests PRIVATE bof3::systems bof3::extras bof3::importer engine::archive engine::platform engine::test_main engine::warnings)
	target_compile_definitions(bof3_systems_tests PRIVATE BOF3_PACKS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../packs")
	add_test(NAME bof3_systems_tests COMMAND bof3_systems_tests)
	set_tests_properties(bof3_systems_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")
endif()
