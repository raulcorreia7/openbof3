# Pure rules can run in a conversion's own world without the campaign or host.
include("${CMAKE_CURRENT_LIST_DIR}/../../engine/core/scalars.cmake")
add_library(bof3_gameplay STATIC
	systems/battle/bmagic_rules.cpp
	systems/battle/boss_rules.cpp
	systems/field/dialogue.cpp
	systems/field/dialogue_eval.cpp
	systems/field/dialogue_validate.cpp
	systems/party/personal_actions.cpp
)
add_library(bof3::gameplay ALIAS bof3_gameplay)
target_compile_features(bof3_gameplay PUBLIC cxx_std_23)
set_target_properties(bof3_gameplay PROPERTIES EXPORT_NAME Gameplay POSITION_INDEPENDENT_CODE ON)
add_library(OpenBOF::Gameplay ALIAS bof3_gameplay)
target_link_libraries(bof3_gameplay PUBLIC $<BUILD_INTERFACE:engine::scalars>)
# Staged build-dir compat headers for external tests/properties/gameplay.cpp (read-only during parallel work).
set(_gameplay_compat_dir "${CMAKE_CURRENT_BINARY_DIR}/gameplay_compat_include")
foreach(_hdr IN ITEMS character_stats.hpp inventory_rules.hpp roster.hpp)
	file(WRITE "${_gameplay_compat_dir}/bof3/rules/${_hdr}" "#pragma once\n#include <bof3/systems/party/${_hdr}>\n")
endforeach()
target_include_directories(bof3_gameplay INTERFACE $<BUILD_INTERFACE:${_gameplay_compat_dir}>)
if(TARGET engine::warnings)
	target_link_libraries(bof3_gameplay PRIVATE $<BUILD_INTERFACE:engine::warnings>)
endif()
if(UNIX AND NOT APPLE AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
	target_compile_options(bof3_gameplay PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
endif()
target_sources(bof3_gameplay PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/.."
	FILES
		assets/schema/types.hpp
		assets/schema/terrain.hpp
		assets/schema/walk_cells.hpp
		systems/core/play_clock_rules.hpp
		systems/core/scenario_conditions.hpp
		systems/core/scenario_variables.hpp
		systems/core/scenario_state.hpp
		systems/core/trigger_axis.hpp
		systems/core/frame_dispatch.hpp
		systems/core/flag_bits.hpp
		systems/core/setup_script.hpp
		systems/core/runtime.hpp
		systems/party/party_state.hpp
		systems/party/character_stats.hpp
		systems/party/progression_rules.hpp
		systems/party/roster.hpp
		systems/party/personal_actions.hpp
		systems/party/vitals.hpp
		systems/party/inventory_rules.hpp
		systems/party/shop_prices.hpp
		systems/party/field_modes.hpp
		systems/party/ladder_climb.hpp
		systems/party/ladder_policy.hpp
		systems/party/ladder_transit.hpp
		systems/party/leader_switch.hpp
		systems/party/party_modes_policy.hpp
		systems/field/dialogue.hpp
		systems/field/field_requests.hpp
		systems/field/placement.hpp
		systems/field/movement_step.hpp
		systems/field/route_wait.hpp
		systems/field/rock_collision.hpp
		systems/field/actor_motion.hpp
		systems/field/actor_turn.hpp
		systems/field/block_motion.hpp
		systems/field/actor_schedule.hpp
		systems/field/field_contact.hpp
		systems/field/field_forage.hpp
		systems/field/field_actor.hpp
		systems/field/field_actor_rules.hpp
		systems/field/field_controls.hpp
		systems/field/field_walk_rules.hpp
		systems/field/walk_step.hpp
		systems/field/walk_steering.hpp
		systems/field/walk_dispatch.hpp
		systems/field/walk_arrival.hpp
		systems/field/cell_walk.hpp
		systems/field/party_gather.hpp
		systems/field/party_jump.hpp
		systems/field/party_walk.hpp
		systems/field/script_walk.hpp
		systems/field/walk_velocity.hpp
		systems/field/field_path.hpp
		systems/field/title_choice.hpp
		systems/field/continue_menu.hpp
		systems/field/actor_anim_once.hpp
		systems/field/actor_effects_policy.hpp
		systems/field/actor_toss.hpp
		systems/field/dialogue_choices.hpp
		systems/field/dialogue_menu.hpp
		systems/field/dialogue_pagination.hpp
		systems/battle/round_end.hpp
		systems/battle/turn_queue.hpp
		systems/battle/battle_rewards.hpp
		systems/battle/battle_damage.hpp
		systems/battle/turn_order.hpp
		systems/battle/status_fade.hpp
		systems/battle/ability_rules.hpp
		systems/battle/battle_party.hpp
		systems/battle/battle_flow.hpp
		systems/battle/battle_members.hpp
		systems/battle/battle_selection.hpp
		systems/battle/battle_turn_vitals.hpp
		systems/battle/bmagic_rules.hpp
		systems/battle/boss_rules.hpp
		systems/battle/encounter_layout.hpp
		systems/battle/encounter_pacing.hpp
		systems/battle/combat_formulas.hpp
		systems/battle/damage_number_motion.hpp
		systems/battle/damage_number_view.hpp
		systems/battle/damage_numbers_policy.hpp
		systems/battle/levelup_formats.hpp
		systems/battle/command_grid_icon.hpp
		systems/battle/enemy_initializer.hpp
		systems/battle/examine_command.hpp
		systems/battle/attack_command.hpp
		systems/battle/effect_slots.hpp
		systems/save/save_record.hpp
		systems/world/world_map_controls.hpp
		story/prologue/mine_triggers.hpp
		story/prologue/cage_escape.hpp
		story/childhood/woods_triggers.hpp
		story/childhood/manor_fights.hpp
		story/childhood/manor_infiltration.hpp
		story/childhood/manor_roof.hpp
		story/childhood/manor_courtyard.hpp
		story/childhood/cedar_woods_house.hpp
		story/childhood/rooftop_confrontation.hpp
		story/childhood/bunyan_raid.hpp
		story/childhood/mcneil_approach.hpp
		story/childhood/wyndia_lower.hpp
		story/childhood/wyndia_castle.hpp
		story/childhood/arena_entry.hpp
		story/childhood/garr_match.hpp
		story/childhood/emitai_match.hpp
		story/adult/fairy_dolphin.hpp
		story/adult/gisshan_camp.hpp
		story/adult/shisu_voyage.hpp
		story/adult/parch_shisu.hpp
		story/adult/ogre_road.hpp
		story/adult/mine_dragon.hpp
		story/adult/momo_tower.hpp
		story/adult/dragnier_surface.hpp
		story/adult/desert_lift.hpp
		story/adult/desert_oasis.hpp
)

install(TARGETS bof3_gameplay EXPORT OpenBOFGameplayTargets
	ARCHIVE DESTINATION lib COMPONENT Gameplay
	FILE_SET HEADERS DESTINATION include COMPONENT Gameplay
)
install(FILES ../../engine/core/scalars.hpp
	DESTINATION include/engine/core COMPONENT Gameplay)
install(FILES ../../docs/notices/bof3-player.txt DESTINATION share/licenses/OpenBOFGameplay COMPONENT Gameplay)
install(EXPORT OpenBOFGameplayTargets FILE OpenBOFGameplayConfig.cmake
	NAMESPACE OpenBOF:: DESTINATION share/cmake/OpenBOFGameplay COMPONENT Gameplay
)

if(OPENBOF_GAMEPLAY_BENCHMARK AND CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
	include(../../cmake/nanobench.cmake)
	add_executable(gameplay_bench benchmarks/gameplay_bench.cpp)
	target_link_libraries(gameplay_bench PRIVATE bof3::gameplay nanobench)
	target_compile_features(gameplay_bench PRIVATE cxx_std_23)
	if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
		target_compile_options(gameplay_bench PRIVATE -Wall -Wextra -Wconversion)
	endif()
endif()
if(BUILD_TESTING AND CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
	add_executable(bof3_gameplay_consumer_test tests/gameplay_consumer/main.cpp)
	target_link_libraries(bof3_gameplay_consumer_test PRIVATE bof3::gameplay)
	target_compile_features(bof3_gameplay_consumer_test PRIVATE cxx_std_23)
	add_test(NAME bof3_gameplay_consumer_test COMMAND bof3_gameplay_consumer_test)
endif()
