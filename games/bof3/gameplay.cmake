# Pure rules can run in a conversion's own world without the campaign or host.
include("${CMAKE_CURRENT_LIST_DIR}/../../engine/base/scalars.cmake")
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
	BASE_DIRS include
	FILES
		include/bof3/types.hpp
		include/bof3/dialogue.hpp
		include/bof3/party_state.hpp
		include/bof3/field_requests.hpp
		include/bof3/placement.hpp
		include/bof3/play_clock.hpp
		include/bof3/scenario_conditions.hpp
		include/bof3/scenario_variables.hpp
		include/bof3/scenario_state.hpp
		include/bof3/movement_step.hpp
		include/bof3/route_wait.hpp
		include/bof3/rock_collision.hpp
		include/bof3/round_end.hpp
		include/bof3/turn_queue.hpp
		include/bof3/battle_rewards.hpp
		include/bof3/actor_motion.hpp
		include/bof3/actor_turn.hpp
		include/bof3/block_motion.hpp
		include/bof3/battle_damage.hpp
		include/bof3/turn_order.hpp
		include/bof3/status_fade.hpp
		include/bof3/character_stats.hpp
		include/bof3/progression.hpp
		include/bof3/ability_rules.hpp
		include/bof3/actor_schedule.hpp
		include/bof3/battle_party.hpp
		include/bof3/battle_flow.hpp
		include/bof3/battle_members.hpp
		include/bof3/battle_selection.hpp
		include/bof3/battle_turn_vitals.hpp
		include/bof3/bmagic_rules.hpp
		include/bof3/boss_rules.hpp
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
		include/bof3/party_walk.hpp
		include/bof3/script_walk.hpp
		include/bof3/walk_cells.hpp
		include/bof3/walk_velocity.hpp
		include/bof3/field_path.hpp
		include/bof3/personal_actions.hpp
		include/bof3/trigger_axis.hpp
		include/bof3/terrain.hpp
		include/bof3/combat_formulas.hpp
		include/bof3/vitals.hpp
		include/bof3/inventory_rules.hpp
		include/bof3/shop_prices.hpp
		include/bof3/scripted_battle.hpp
		include/bof3/title_sequence.hpp
		include/bof3/title_choice.hpp
		include/bof3/continue_menu.hpp
		include/bof3/save_record.hpp
		include/bof3/diary_menu.hpp
		include/bof3/menu_exit.hpp
		include/bof3/menu_labels.hpp
		include/bof3/camera_orbit.hpp
		include/bof3/config_menu.hpp
		include/bof3/name_editor.hpp
		include/bof3/world_map_controls.hpp
		include/bof3/ui_utilities.hpp
		include/bof3/item_queries.hpp
		include/bof3/frame_dispatch.hpp
		include/bof3/area_queries.hpp
		include/bof3/message_dispatch.hpp
		include/bof3/party_equip.hpp
		include/bof3/item_catalog.hpp
		include/bof3/ui_message_flow.hpp
		include/bof3/domain/battle/damage_number_motion.hpp
		include/bof3/domain/battle/damage_number_view.hpp
		include/bof3/domain/battle/damage_numbers_policy.hpp
		include/bof3/domain/field/actor_anim_once.hpp
		include/bof3/domain/field/actor_effects_policy.hpp
		include/bof3/domain/field/actor_toss.hpp
		include/bof3/domain/party/field_modes.hpp
		include/bof3/domain/party/ladder_climb.hpp
		include/bof3/domain/party/ladder_policy.hpp
		include/bof3/domain/party/ladder_transit.hpp
		include/bof3/domain/party/leader_switch.hpp
		include/bof3/domain/party/party_modes_policy.hpp
		include/bof3/domain/state/boot_loader.hpp
		include/bof3/domain/state/record_io.hpp
		include/bof3/domain/sys/flag_bits.hpp
		include/bof3/domain/sys/gte_math.hpp
		include/bof3/domain/sys/setup_script.hpp
		include/bof3/domain/ui/dialogue_choices.hpp
		include/bof3/domain/ui/dialogue_menu_controller.hpp
		include/bof3/domain/ui/dialogue_pagination.hpp
		include/bof3/domain/emi/party_archive.hpp
		include/bof3/domain/world/world_projection.hpp
		include/bof3/domain/scenario/runtime.hpp
		include/bof3/domain/scenario/chapter_stub.hpp
		include/bof3/domain/scenario/manor_fights.hpp
		include/bof3/domain/scenario/manor_infiltration.hpp
		include/bof3/domain/scenario/manor_roof.hpp
		include/bof3/domain/scenario/manor_courtyard.hpp
		include/bof3/domain/scenario/cedar_woods_house.hpp
		include/bof3/domain/scenario/rooftop_confrontation.hpp
		include/bof3/domain/scenario/bunyan_raid.hpp
		include/bof3/domain/scenario/mcneil_approach.hpp
		include/bof3/domain/scenario/wyndia_lower.hpp
		include/bof3/domain/scenario/wyndia_castle.hpp
		include/bof3/domain/scenario/arena_entry.hpp
		include/bof3/domain/scenario/garr_match.hpp
		include/bof3/domain/scenario/emitai_match.hpp
		include/bof3/domain/scenario/fairy_dolphin.hpp
		include/bof3/domain/scenario/gisshan_camp.hpp
		include/bof3/domain/scenario/shisu_voyage.hpp
		include/bof3/domain/scenario/parch_shisu.hpp
		include/bof3/domain/scenario/ogre_road.hpp
		include/bof3/domain/scenario/mine_dragon.hpp
		include/bof3/domain/scenario/momo_tower.hpp
		include/bof3/domain/scenario/dragnier_surface.hpp
		include/bof3/domain/scenario/desert_lift.hpp
		include/bof3/domain/scenario/desert_oasis.hpp
		include/bof3/domain/battle/levelup_formats.hpp
		include/bof3/domain/battle/command_grid_icon.hpp
		include/bof3/domain/battle/enemy_initializer.hpp
		include/bof3/domain/battle/examine_command.hpp
		include/bof3/domain/battle/attack_command.hpp
		include/bof3/domain/battle/effect_slots.hpp
)

install(TARGETS bof3_gameplay EXPORT OpenBOFGameplayTargets
	ARCHIVE DESTINATION lib COMPONENT Gameplay
	FILE_SET HEADERS DESTINATION include COMPONENT Gameplay
)
install(FILES ../../engine/base/include/engine/base/scalars.hpp
	DESTINATION include/engine/base COMPONENT Gameplay)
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
		"-I${CMAKE_CURRENT_SOURCE_DIR}/include"
		"-I${CMAKE_CURRENT_SOURCE_DIR}/../../engine/base/include"
	WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
	VERBATIM)
