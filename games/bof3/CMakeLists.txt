add_subdirectory(compat)

add_library(bof3_slice STATIC
	src/game_state.cpp
	src/activities.cpp
	src/activity_games.cpp
	src/party_catalog.cpp
	src/ui_assets.cpp
	src/world_map.cpp
	src/scenario.cpp
	src/battle.cpp
	src/save_diary.cpp
	src/name_entry.cpp
	src/field.cpp
	src/field_triggers.cpp
	src/custom_area_compiler.cpp
	src/mod_menu.cpp
	src/rpg_systems.cpp
	src/field_worldmap.cpp
	src/scenario_dialogue_menus.cpp
	src/battle_engine.cpp
	src/minigames_presentation.cpp
	src/enhanced_services.cpp
)
add_library(bof3::slice ALIAS bof3_slice)
target_compile_features(bof3_slice PUBLIC cxx_std_23)
target_sources(bof3_slice PUBLIC
	FILE_SET HEADERS
	BASE_DIRS include
	FILES
		include/bof3/battle_animation.hpp
		include/bof3/content.hpp
		include/bof3/events.hpp
		include/bof3/world_map_content.hpp
		include/bof3/field_story.hpp
		include/bof3/field_triggers.hpp
		include/bof3/map_geometry.hpp
		include/bof3/scenario_content.hpp
		include/bof3/game_state.hpp
		include/bof3/rpg_formulas.hpp
		include/bof3/rpg_systems.hpp
		include/bof3/field_worldmap.hpp
		include/bof3/scenario_dialogue_menus.hpp
		include/bof3/battle_engine.hpp
		include/bof3/minigames_presentation.hpp
		include/bof3/enhanced_services.hpp
)
target_link_libraries(bof3_slice
	PUBLIC
		openbof3::sdk_api
		openbof3::sdk_pack
		openbof3::sdk_modding
	PRIVATE
		foundation::host
		tomlplusplus::tomlplusplus
		openbof3::warnings
)

# Zero-legacy game module: MUST link ZERO sdk_content_retail and ZERO game_legacy.{dll,so,dylib}!
add_library(bof3_game SHARED
	src/game.cpp
	src/adventure.cpp
	src/audio.cpp
	src/menu.cpp
	src/presentation.cpp
)
target_compile_features(bof3_game PRIVATE cxx_std_23)
target_link_libraries(
	bof3_game
	PRIVATE
		bof3::slice
		openbof3::sdk_api
		foundation::host
		tomlplusplus::tomlplusplus
		openbof3::warnings
)
if(UNIX AND NOT APPLE)
	target_compile_options(bof3_slice PRIVATE -fno-gnu-unique)
	target_compile_options(bof3_game PRIVATE -fno-gnu-unique)
endif()

if(BUILD_TESTING)
	add_executable(bof3_playable_slice_test tests/playable_slice_test.cpp)
	target_link_libraries(bof3_playable_slice_test
		PRIVATE
			bof3::slice
			openbof3::sdk_pack
			openbof3::sdk_client
			foundation::host
			openbof3::test_main
			openbof3::warnings
	)
	target_compile_definitions(bof3_playable_slice_test PRIVATE
		GAME_LIB_PATH="$<TARGET_FILE:bof3_game>"
		VANILLA_CAPS_LUAU="${CMAKE_CURRENT_SOURCE_DIR}/packs/vanilla_caps/scripts/control.luau"
	)
	add_dependencies(bof3_playable_slice_test bof3_game)
	add_test(NAME bof3_playable_slice COMMAND bof3_playable_slice_test)

	add_executable(bof3_parity_tests)
	target_link_libraries(bof3_parity_tests PRIVATE bof3::slice bof3::compat openbof3::sdk_client openbof3::test_main
	                                                openbof3::warnings)
	target_compile_definitions(bof3_parity_tests PRIVATE
		VANILLA_CAPS_LUAU="${CMAKE_CURRENT_SOURCE_DIR}/packs/vanilla_caps/scripts/control.luau"
		DEV_GYM_MOD_DIR="${PROJECT_SOURCE_DIR}/mods/dev-gym"
	)
	add_doctest_source(bof3_parity_tests bof3_name_entry tests/name_entry_test.cpp)
	add_doctest_source(bof3_parity_tests bof3_diary tests/diary_test.cpp)
	add_doctest_source(bof3_parity_tests bof3_custom_area_compiler tests/custom_area_compiler_test.cpp)
	foreach(name IN ITEMS rpg_systems field_worldmap scenario_dialogue_menus battle_minigames_campaign enhanced native_oracle)
		add_doctest_source(bof3_parity_tests bof3_${name}_parity tests/${name}_parity_test.cpp)
	endforeach()
endif()
