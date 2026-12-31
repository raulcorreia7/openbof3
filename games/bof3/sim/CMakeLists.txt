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
