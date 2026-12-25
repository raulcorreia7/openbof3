# Pure rules can run in a conversion's own world without the campaign or host.
include("${CMAKE_CURRENT_LIST_DIR}/../../engine/core/scalars.cmake")
add_library(bof3_gameplay STATIC
	src/battle/bmagic_rules.cpp
	src/battle/boss_rules.cpp
	src/dialogue.cpp
	src/dialogue_eval.cpp
	src/dialogue_validate.cpp
	src/field/personal_actions.cpp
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
		types.hpp
		dialogue.hpp
		party_state.hpp
		field_requests.hpp
		placement.hpp
		play_clock.hpp
		scenario_conditions.hpp
		scenario_variables.hpp
		scenario_state.hpp
		movement_step.hpp
		route_wait.hpp
		rock_collision.hpp
		round_end.hpp
		turn_queue.hpp
		battle_rewards.hpp
		actor_motion.hpp
		actor_turn.hpp
		block_motion.hpp
		battle_damage.hpp
		turn_order.hpp
		status_fade.hpp
		character_stats.hpp
		progression.hpp
		ability_rules.hpp
		actor_schedule.hpp
		battle_party.hpp
		battle_flow.hpp
		battle_members.hpp
		battle_selection.hpp
		battle_turn_vitals.hpp
		bmagic_rules.hpp
		boss_rules.hpp
		encounter_layout.hpp
		encounter_pacing.hpp
		field_contact.hpp
		field_forage.hpp
		field_actor.hpp
		field_controls.hpp
		roster.hpp
		walk_step.hpp
		walk_steering.hpp
		walk_dispatch.hpp
		walk_arrival.hpp
		cell_walk.hpp
		party_gather.hpp
		party_jump.hpp
		party_walk.hpp
		script_walk.hpp
		walk_cells.hpp
		walk_velocity.hpp
		field_path.hpp
		personal_actions.hpp
		trigger_axis.hpp
		terrain.hpp
		combat_formulas.hpp
		vitals.hpp
		inventory_rules.hpp
		shop_prices.hpp
		title_choice.hpp
		continue_menu.hpp
		save_record.hpp
		world_map_controls.hpp
		frame_dispatch.hpp
		domain/battle/damage_number_motion.hpp
		domain/battle/damage_number_view.hpp
		domain/battle/damage_numbers_policy.hpp
		domain/field/actor_anim_once.hpp
		domain/field/actor_effects_policy.hpp
		domain/field/actor_toss.hpp
		domain/party/field_modes.hpp
		domain/party/ladder_climb.hpp
		domain/party/ladder_policy.hpp
		domain/party/ladder_transit.hpp
		domain/party/leader_switch.hpp
		domain/party/party_modes_policy.hpp
		domain/scenario/flag_bits.hpp
		domain/scenario/setup_script.hpp
		domain/ui/dialogue_choices.hpp
		domain/ui/dialogue_menu.hpp
		domain/ui/dialogue_pagination.hpp
		domain/scenario/runtime.hpp
		domain/scenario/manor_fights.hpp
		domain/scenario/manor_infiltration.hpp
		domain/scenario/manor_roof.hpp
		domain/scenario/manor_courtyard.hpp
		domain/scenario/cedar_woods_house.hpp
		domain/scenario/rooftop_confrontation.hpp
		domain/scenario/bunyan_raid.hpp
		domain/scenario/mcneil_approach.hpp
		domain/scenario/wyndia_lower.hpp
		domain/scenario/wyndia_castle.hpp
		domain/scenario/arena_entry.hpp
		domain/scenario/garr_match.hpp
		domain/scenario/emitai_match.hpp
		domain/scenario/fairy_dolphin.hpp
		domain/scenario/gisshan_camp.hpp
		domain/scenario/shisu_voyage.hpp
		domain/scenario/parch_shisu.hpp
		domain/scenario/ogre_road.hpp
		domain/scenario/mine_dragon.hpp
		domain/scenario/momo_tower.hpp
		domain/scenario/dragnier_surface.hpp
		domain/scenario/desert_lift.hpp
		domain/scenario/desert_oasis.hpp
		domain/battle/levelup_formats.hpp
		domain/battle/command_grid_icon.hpp
		domain/battle/enemy_initializer.hpp
		domain/battle/examine_command.hpp
		domain/battle/attack_command.hpp
		domain/battle/effect_slots.hpp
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
