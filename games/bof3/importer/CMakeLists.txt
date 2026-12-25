set(_games_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")

# EMI composition has no host, client, or disc dependency.
add_library(bof3_emi STATIC
	virtual_emi.cpp
	virtual_emi_validate.cpp
	field_placement.cpp
	field_exits.cpp
	field_map_patch.cpp
	field_animation.cpp
)
add_library(bof3::emi ALIAS bof3_emi)
target_sources(bof3_emi PUBLIC FILE_SET HEADERS BASE_DIRS "${_games_root}" FILES virtual_emi.hpp)
target_link_libraries(bof3_emi PUBLIC engine::io bof3::retail PRIVATE bof3::gameplay engine::warnings)

add_library(bof3_importer SHARED
	importer_abi.cpp
	retail_adapter.cpp
	disc_source.cpp
	disc_source_index.cpp
	disc_location.cpp
	disc_index.cpp
	disc_mount.cpp
	catalog_source.cpp
	boot.cpp
	content.cpp
	cook_disc.cpp
	system_messages.cpp
	field_catalog.cpp
	field_tile_bake.cpp
	field_tile_animations.cpp
	field_cell_patches.cpp
	map_geometry.cpp
	field_music.cpp
	field_actors.cpp
	field_portals.cpp
	field_area_models.cpp
	enemy_sprites.cpp
	ui_assets.cpp
	ui_menu_chrome.cpp
	world_map.cpp
	party_catalog.cpp
	shop_catalog.cpp
	minigames_catalog.cpp
	streams.cpp
	field_sprites.cpp
	party_sprites.cpp
	sound.cpp
	sound_bank.cpp
	sound_mix.cpp
	sound_synth.cpp
	retail_tables.cpp
	retail_equipment_modifiers.cpp
	retail_enemies.cpp
	ps1_mc_block.cpp
)
add_library(bof3::importer ALIAS bof3_importer)
set_target_properties(bof3_importer PROPERTIES PREFIX "" OUTPUT_NAME bof3_importer)
if(UNIX AND NOT APPLE)
	target_compile_options(bof3_importer PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
	target_link_options(bof3_importer PRIVATE -Wl,--exclude-libs,ALL)
endif()
target_compile_features(bof3_importer PUBLIC cxx_std_23)
target_sources(bof3_importer PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_games_root}"
	FILES
		importer_abi.h
		retail_adapter.hpp
		retail_tables.hpp
		disc_mount.hpp
		disc_source.hpp
)
if(NOT TARGET ZLIB::ZLIB)
	find_package(ZLIB 1.2.9 REQUIRED)
endif()
target_link_libraries(bof3_importer
	PUBLIC
		engine::core
		bof3::schema
	PRIVATE
		bof3::codecs
		bof3::emi
		engine::platform
		engine::paths
		bof3::retail
		content::localization
		ZLIB::ZLIB
		engine::warnings
)

if(BUILD_TESTING)
	add_executable(bof3_importer_tests)
	target_link_libraries(bof3_importer_tests PRIVATE
		bof3::emi
		bof3::gameplay
		bof3::importer
		bof3::schema
		openbof::sdk_client
		bof3::retail
		engine::test_main
		engine::warnings
	)
	target_sources(bof3_importer_tests PRIVATE
		tests/disc_mount_test.cpp
		tests/virtual_emi_test.cpp
		tests/field_grid_test.cpp
		tests/field_placement_test.cpp
		tests/field_exits_test.cpp
		tests/field_map_patch_test.cpp
		tests/field_animation_test.cpp
		tests/retail_adapter_test.cpp
		tests/ui_assets_test.cpp
	)
	foreach(name IN ITEMS retail_tables areas_enumerating media_overlays world_map)
		target_sources(bof3_importer_tests PRIVATE tests/${name}_parity_test.cpp)
	endforeach()
	add_test(NAME bof3_importer_tests COMMAND bof3_importer_tests)
	set_tests_properties(bof3_importer_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")
endif()
