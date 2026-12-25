# Pure rules can run in a conversion's own world without the campaign or host.
include("${CMAKE_CURRENT_LIST_DIR}/../../engine/core/scalars.cmake")
add_library(bof3_gameplay STATIC
	rules/bmagic_rules.cpp
	rules/boss_rules.cpp
	rules/dialogue.cpp
	rules/dialogue_eval.cpp
	rules/dialogue_validate.cpp
	rules/personal_actions.cpp
)
add_library(bof3::gameplay ALIAS bof3_gameplay)
target_compile_features(bof3_gameplay PUBLIC cxx_std_23)
set_target_properties(bof3_gameplay PROPERTIES EXPORT_NAME Gameplay POSITION_INDEPENDENT_CODE ON)
add_library(OpenBOF::Gameplay ALIAS bof3_gameplay)
target_link_libraries(bof3_gameplay PUBLIC $<BUILD_INTERFACE:engine::scalars>)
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
		rules/types.hpp
		rules/dialogue.hpp
		rules/party_state.hpp
		rules/field_requests.hpp
		rules/placement.hpp
		rules/play_clock.hpp
		rules/scenario_conditions.hpp
		rules/scenario_variables.hpp
		rules/scenario_state.hpp
		rules/movement_step.hpp
		rules/route_wait.hpp
		rules/rock_collision.hpp
		rules/round_end.hpp
		rules/turn_queue.hpp
		rules/battle_rewards.hpp
		rules/actor_motion.hpp
		rules/actor_turn.hpp
		rules/block_motion.hpp
		rules/battle_damage.hpp
		rules/turn_order.hpp
		rules/status_fade.hpp
		rules/character_stats.hpp
		rules/progression.hpp
		rules/ability_rules.hpp
		rules/actor_schedule.hpp
		rules/battle_party.hpp
		rules/battle_flow.hpp
		rules/battle_members.hpp
		rules/battle_selection.hpp
		rules/battle_turn_vitals.hpp
		rules/bmagic_rules.hpp
		rules/boss_rules.hpp
		rules/encounter_layout.hpp
		rules/encounter_pacing.hpp
		rules/field_contact.hpp
		rules/field_forage.hpp
		rules/field_actor.hpp
		rules/field_controls.hpp
		rules/roster.hpp
		rules/walk_step.hpp
		rules/walk_steering.hpp
		rules/walk_dispatch.hpp
		rules/walk_arrival.hpp
		rules/cell_walk.hpp
		rules/party_gather.hpp
		rules/party_jump.hpp
		rules/party_walk.hpp
		rules/script_walk.hpp
		rules/walk_cells.hpp
		rules/walk_velocity.hpp
		rules/field_path.hpp
		rules/personal_actions.hpp
		rules/trigger_axis.hpp
		rules/terrain.hpp
		rules/combat_formulas.hpp
		rules/vitals.hpp
		rules/inventory_rules.hpp
		rules/shop_prices.hpp
		rules/title_choice.hpp
		rules/continue_menu.hpp
		rules/save_record.hpp
		rules/world_map_controls.hpp
		rules/frame_dispatch.hpp
		rules/woods_triggers.hpp
		rules/mine_triggers.hpp
		rules/cage_escape.hpp
		rules/battle/damage_number_motion.hpp
		rules/battle/damage_number_view.hpp
		rules/battle/damage_numbers_policy.hpp
		rules/field/actor_anim_once.hpp
		rules/field/actor_effects_policy.hpp
		rules/field/actor_toss.hpp
		rules/party/field_modes.hpp
		rules/party/ladder_climb.hpp
		rules/party/ladder_policy.hpp
		rules/party/ladder_transit.hpp
		rules/party/leader_switch.hpp
		rules/party/party_modes_policy.hpp
		rules/scenario/flag_bits.hpp
		rules/scenario/setup_script.hpp
		rules/ui/dialogue_choices.hpp
		rules/ui/dialogue_menu.hpp
		rules/ui/dialogue_pagination.hpp
		rules/scenario/runtime.hpp
		rules/scenario/manor_fights.hpp
		rules/scenario/manor_infiltration.hpp
		rules/scenario/manor_roof.hpp
		rules/scenario/manor_courtyard.hpp
		rules/scenario/cedar_woods_house.hpp
		rules/scenario/rooftop_confrontation.hpp
		rules/scenario/bunyan_raid.hpp
		rules/scenario/mcneil_approach.hpp
		rules/scenario/wyndia_lower.hpp
		rules/scenario/wyndia_castle.hpp
		rules/scenario/arena_entry.hpp
		rules/scenario/garr_match.hpp
		rules/scenario/emitai_match.hpp
		rules/scenario/fairy_dolphin.hpp
		rules/scenario/gisshan_camp.hpp
		rules/scenario/shisu_voyage.hpp
		rules/scenario/parch_shisu.hpp
		rules/scenario/ogre_road.hpp
		rules/scenario/mine_dragon.hpp
		rules/scenario/momo_tower.hpp
		rules/scenario/dragnier_surface.hpp
		rules/scenario/desert_lift.hpp
		rules/scenario/desert_oasis.hpp
		rules/battle/levelup_formats.hpp
		rules/battle/command_grid_icon.hpp
		rules/battle/enemy_initializer.hpp
		rules/battle/examine_command.hpp
		rules/battle/attack_command.hpp
		rules/battle/effect_slots.hpp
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

if(OPENBOF_GAMEPLAY_BENCHMARK)
	add_executable(gameplay_bench benchmarks/gameplay_bench.cpp)
	target_link_libraries(gameplay_bench PRIVATE OpenBOF::Gameplay)
endif()

# Use the actual target manifest so the analyzer, distribution and build agree.
set(gameplay_files)
foreach(library IN ITEMS bof3_gameplay)
	get_target_property(source_dir ${library} SOURCE_DIR)
	get_target_property(sources ${library} SOURCES)
	get_target_property(headers ${library} HEADER_SET)
	foreach(file IN LISTS sources headers)
		cmake_path(ABSOLUTE_PATH file BASE_DIRECTORY "${source_dir}" NORMALIZE)
		list(APPEND gameplay_files "${file}")
	endforeach()
endforeach()
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/gameplay-files.txt" CONTENT "$<JOIN:${gameplay_files},\n>\n")
add_custom_target(gameplay_check
	COMMAND cppcheck --std=c++23 --enable=warning,performance,portability --inconclusive
		--check-level=exhaustive --quiet --error-exitcode=1
		"--file-list=${CMAKE_CURRENT_BINARY_DIR}/gameplay-files.txt"
		"-I${CMAKE_CURRENT_SOURCE_DIR}/.."
		"-I${CMAKE_CURRENT_SOURCE_DIR}/../.."
	WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
	VERBATIM)
