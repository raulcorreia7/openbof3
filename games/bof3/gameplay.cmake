# Pure rules can run in a conversion's own world without the campaign or host.
add_library(bof3_gameplay STATIC
	src/battle/bmagic_rules.cpp
	src/battle/boss_rules.cpp
	src/field/personal_actions.cpp
)
add_library(bof3::gameplay ALIAS bof3_gameplay)
target_compile_features(bof3_gameplay PUBLIC cxx_std_23)
target_link_libraries(bof3_gameplay PRIVATE openbof3::warnings)
if(UNIX AND NOT APPLE)
	target_compile_options(bof3_gameplay PRIVATE -fno-gnu-unique)
endif()
target_sources(bof3_gameplay PUBLIC
	FILE_SET HEADERS
	BASE_DIRS include
	FILES
		include/bof3/ability_rules.hpp
		include/bof3/actor_schedule.hpp
		include/bof3/battle_party.hpp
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
		include/bof3/party_ladder.hpp
		include/bof3/party_modes.hpp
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
)
