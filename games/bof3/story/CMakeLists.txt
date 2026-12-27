# Layer 3: games/bof3/story/{scenarios,areas,encounters}/
# Data-driven story chapters, unified area catalog/minigames, and encounter choreography.
set(_games_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")

add_library(bof3_story STATIC
	scenarios/scenario_runner.cpp
	scenarios/scenarios_act1.cpp
	scenarios/scenarios_childhood.cpp
	scenarios/scenarios_adult.cpp
	areas/area_catalog.cpp
	areas/area_catalog_adult.cpp
	areas/area_minigames.cpp
	encounters/battle_flow.cpp
	encounters/bosses_data.cpp
	encounters/bosses_handlers.cpp
	encounters/spells_data.cpp
	encounters/spells_effects.cpp
	encounters/characters.cpp
)
add_library(bof3::story ALIAS bof3_story)
target_compile_features(bof3_story PUBLIC cxx_std_23)
target_sources(bof3_story PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_games_root}"
	FILES
		story_registry.hpp
		source_catalog.hpp
		scenarios/scenario.hpp
		areas/area.hpp
		encounters/battle_flow.hpp
		encounters/bosses.hpp
		encounters/spells.hpp
		encounters/characters.hpp
)
target_link_libraries(bof3_story
	PUBLIC
		bof3::systems
		bof3::gameplay
		bof3::schema
		sdk::api
	PRIVATE
		engine::warnings
)
if(UNIX AND NOT APPLE AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
	target_compile_options(bof3_story PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
endif()

if(BUILD_TESTING AND TARGET engine::test_main)
	add_executable(bof3_story_tests
		tests/childhood_test.cpp
		tests/adult_test.cpp
		tests/combat_overlays_test.cpp
		tests/battle_domain_test.cpp
	)
	target_link_libraries(bof3_story_tests PRIVATE bof3::story engine::test_main engine::warnings)
	add_test(NAME bof3_story_tests COMMAND bof3_story_tests)
	set_tests_properties(bof3_story_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")
endif()
