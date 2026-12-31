# Phase 2.3: Pure headless stateless combat, economy, and progression rules.
# Zero GPU, zero audio device, zero filesystem, zero decomp headers in public headers.
set(_games_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")

add_library(bof3_sim_rules STATIC
	rules/combat_rules.cpp
	rules/progression_rules.cpp
	rules/rule_engine.cpp
)
add_library(bof3::sim_rules ALIAS bof3_sim_rules)
target_compile_features(bof3_sim_rules PUBLIC cxx_std_23)
set_target_properties(bof3_sim_rules PROPERTIES POSITION_INDEPENDENT_CODE ON)

target_sources(bof3_sim_rules PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_games_root}"
	FILES
		rules/combat_rules.hpp
		rules/progression_rules.hpp
		rules/rule_engine.hpp
)

target_link_libraries(bof3_sim_rules
	PUBLIC
		engine::core
		engine::sim
		bof3::systems
	PRIVATE
		engine::warnings
)

if(UNIX AND NOT APPLE AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
	target_compile_options(bof3_sim_rules PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
endif()

# Phase 2.4a: Pure headless party, roster, inventory, equipment, masters, dragon genes, camp, shop, and save projection.
add_library(bof3_sim_party STATIC
	party/party_state.cpp
	party/party_actions.cpp
	party/save_projection.cpp
)
add_library(bof3::sim_party ALIAS bof3_sim_party)
target_compile_features(bof3_sim_party PUBLIC cxx_std_23)
set_target_properties(bof3_sim_party PROPERTIES POSITION_INDEPENDENT_CODE ON)

target_sources(bof3_sim_party PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_games_root}"
	FILES
		party/party_state.hpp
		party/party_actions.hpp
		party/save_projection.hpp
)

target_link_libraries(bof3_sim_party
	PUBLIC
		engine::core
		engine::sim
		bof3::data
		bof3::sim_rules
	PRIVATE
		engine::warnings
)

if(UNIX AND NOT APPLE AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
	target_compile_options(bof3_sim_party PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
endif()

# Phase 2.4b: Pure headless pushdown phase stack, i18n dialogue stepper, and world map + boat navigation.
add_library(bof3_sim_world STATIC
	world/phase_stack.cpp
	world/dialogue_stepper.cpp
	world/world_navigation.cpp
)
add_library(bof3::sim_world ALIAS bof3_sim_world)
target_compile_features(bof3_sim_world PUBLIC cxx_std_23)
set_target_properties(bof3_sim_world PROPERTIES POSITION_INDEPENDENT_CODE ON)

target_sources(bof3_sim_world PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_games_root}"
	FILES
		world/phase_stack.hpp
		world/dialogue_stepper.hpp
		world/world_navigation.hpp
)

target_link_libraries(bof3_sim_world
	PUBLIC
		engine::core
		engine::sim
		bof3::data
		bof3::sim_rules
	PRIVATE
		engine::warnings
)

if(UNIX AND NOT APPLE AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
	target_compile_options(bof3_sim_world PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
endif()

# Phase 2.5: Pure headless Battle Turn Machine + data-driven/Luau Boss AI & Spell Pipeline.
add_library(bof3_sim_battle STATIC
	battle/battle_machine.cpp
	battle/boss_ai_runner.cpp
	battle/spell_pipeline.cpp
)
add_library(bof3::sim_battle ALIAS bof3_sim_battle)
target_compile_features(bof3_sim_battle PUBLIC cxx_std_23)
set_target_properties(bof3_sim_battle PROPERTIES POSITION_INDEPENDENT_CODE ON)

target_sources(bof3_sim_battle PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_games_root}"
	FILES
		battle/battle_machine.hpp
		battle/battle_types.hpp
		battle/boss_ai_runner.hpp
		battle/spell_pipeline.hpp
)

target_link_libraries(bof3_sim_battle
	PUBLIC
		engine::core
		engine::sim
		bof3::systems
		bof3::data
		bof3::sim_rules
	PRIVATE
		engine::warnings
)

if(UNIX AND NOT APPLE AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
	target_compile_options(bof3_sim_battle PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
endif()

# Phase 2.5: Pure headless Fishing and Fairy Village simulations.
add_library(bof3_sim_minigames STATIC
	minigames/fairy_village_sim.cpp
	minigames/fishing_sim.cpp
)
add_library(bof3::sim_minigames ALIAS bof3_sim_minigames)
target_compile_features(bof3_sim_minigames PUBLIC cxx_std_23)
set_target_properties(bof3_sim_minigames PROPERTIES POSITION_INDEPENDENT_CODE ON)

target_sources(bof3_sim_minigames PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_games_root}"
	FILES
		minigames/fairy_village_sim.hpp
		minigames/fishing_sim.hpp
)

target_link_libraries(bof3_sim_minigames
	PUBLIC
		engine::core
		engine::sim
		bof3::systems
		bof3::data
		bof3::sim_rules
	PRIVATE
		engine::warnings
)

if(UNIX AND NOT APPLE AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
	target_compile_options(bof3_sim_minigames PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
endif()

# Phase 2.6: Pure headless Field Engine, Camera Controller, SlotMap Actor/Setup Script VM, and SCENA00..SCENA19 Sequencer.
add_library(bof3_sim_field STATIC
	field/field_map.cpp
	field/field_camera.cpp
	field/actor_vm.cpp
	field/scenario_sequencer.cpp
	field/field_engine.cpp
)
add_library(bof3::sim_field ALIAS bof3_sim_field)
target_compile_features(bof3_sim_field PUBLIC cxx_std_23)
set_target_properties(bof3_sim_field PROPERTIES POSITION_INDEPENDENT_CODE ON)

target_sources(bof3_sim_field PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_games_root}"
	FILES
		field/field_map.hpp
		field/field_camera.hpp
		field/actor_vm.hpp
		field/scenario_sequencer.hpp
		field/field_engine.hpp
)

target_link_libraries(bof3_sim_field
	PUBLIC
		engine::core
		engine::sim
		bof3::data
		bof3::gameplay
		bof3::sim_rules
		bof3::sim_party
		bof3::sim_world
	PRIVATE
		engine::warnings
)

if(UNIX AND NOT APPLE AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
	target_compile_options(bof3_sim_field PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
endif()
