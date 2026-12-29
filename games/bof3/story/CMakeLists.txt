# Layer 3: games/bof3/story/{scenarios,areas,encounters}/
# Data-driven story chapters, unified area catalog/minigames, and encounter choreography.
engine_library(bof3_story
	ALIAS bof3::story
	SOURCES
		scenarios/runner.cpp
		scenarios/act1.cpp
		scenarios/childhood.cpp
		scenarios/adult.cpp
		scenarios/scene_effects.cpp
		areas/catalog.cpp
		areas/catalog_adult.cpp
		areas/area_callbacks.cpp
		areas/minigames.cpp
		encounters/battle_flow.cpp
		encounters/bosses_data.cpp
		encounters/boss_emitters.cpp
		encounters/boss_handlers.cpp
		encounters/boss_handlers_adult.cpp
		encounters/spells_data.cpp
		encounters/spell_emitters.cpp
		encounters/spell_runner.cpp
		encounters/spell_choreography.cpp
		encounters/characters.cpp
	HEADERS
		ids.hpp
		registry.hpp
		source_catalog.hpp
		scenarios/scenario.hpp
		areas/area.hpp
		encounters/battle_flow.hpp
		encounters/bosses.hpp
		encounters/bosses_internal.hpp
		encounters/spells.hpp
		encounters/spells_internal.hpp
		encounters/characters.hpp
	PUBLIC_LIBS
		bof3::systems
		bof3::gameplay
		bof3::schema
		sdk::api
)

if(BUILD_TESTING AND TARGET engine::test_main)
	engine_test(bof3_story_tests
		SOURCES tests/story_test.cpp
		LIBS bof3::story
	)
endif()
