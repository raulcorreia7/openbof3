add_library(bof3_slice STATIC
	src/game_state.cpp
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
		include/bof3/game_state.hpp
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
	PRIVATE
		openbof3::warnings
)

# Zero-legacy game module: MUST link ZERO sdk_content_retail and ZERO libbof3_legacy.so!
add_library(bof3_game SHARED
	src/bof3_game.cpp
)
target_compile_features(bof3_game PRIVATE cxx_std_23)
target_link_libraries(bof3_game PRIVATE bof3::slice openbof3::sdk_api openbof3::warnings)
if(UNIX AND NOT APPLE)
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
			zip
			openbof3::test_main
			openbof3::warnings
	)
	target_compile_definitions(bof3_playable_slice_test PRIVATE
		BOF3_GAME_LIB_PATH="$<TARGET_FILE:bof3_game>"
		BOF3_VANILLA_CAPS_LUAU="${CMAKE_CURRENT_SOURCE_DIR}/packs/vanilla_caps/scripts/control.luau"
	)
	add_test(NAME bof3_playable_slice COMMAND bof3_playable_slice_test)

	add_executable(bof3_rpg_systems_parity_test tests/rpg_systems_parity_test.cpp)
	target_link_libraries(bof3_rpg_systems_parity_test PRIVATE bof3::slice openbof3::test_main openbof3::warnings)
	target_compile_definitions(bof3_rpg_systems_parity_test PRIVATE
		BOF3_VANILLA_CAPS_LUAU="${CMAKE_CURRENT_SOURCE_DIR}/packs/vanilla_caps/scripts/control.luau"
	)
	add_test(NAME bof3_rpg_systems_parity COMMAND bof3_rpg_systems_parity_test)

	add_executable(bof3_field_worldmap_parity_test tests/field_worldmap_parity_test.cpp)
	target_link_libraries(bof3_field_worldmap_parity_test PRIVATE bof3::slice openbof3::test_main openbof3::warnings)
	target_compile_definitions(bof3_field_worldmap_parity_test PRIVATE
		BOF3_VANILLA_CAPS_LUAU="${CMAKE_CURRENT_SOURCE_DIR}/packs/vanilla_caps/scripts/control.luau"
	)
	add_test(NAME bof3_field_worldmap_parity COMMAND bof3_field_worldmap_parity_test)

	add_executable(bof3_scenario_dialogue_menus_parity_test tests/scenario_dialogue_menus_parity_test.cpp)
	target_link_libraries(bof3_scenario_dialogue_menus_parity_test
		PRIVATE
			bof3::slice
			openbof3::sdk_pack
			openbof3::sdk_client
			openbof3::test_main
			openbof3::warnings
	)
	add_test(NAME bof3_scenario_dialogue_menus_parity COMMAND bof3_scenario_dialogue_menus_parity_test)

	add_executable(bof3_battle_minigames_campaign_parity_test tests/battle_minigames_campaign_parity_test.cpp)
	target_link_libraries(bof3_battle_minigames_campaign_parity_test
		PRIVATE
			bof3::slice
			openbof3::sdk_client
			openbof3::test_main
			openbof3::warnings
	)
	add_test(NAME bof3_battle_minigames_campaign_parity COMMAND bof3_battle_minigames_campaign_parity_test)

	add_executable(bof3_enhanced_parity_test tests/enhanced_parity_test.cpp)
	target_link_libraries(bof3_enhanced_parity_test PRIVATE bof3::slice openbof3::test_main openbof3::warnings)
	add_test(NAME bof3_enhanced_parity COMMAND bof3_enhanced_parity_test)
endif()
