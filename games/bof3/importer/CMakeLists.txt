# EMI composition has no host, client, or disc dependency.
add_library(bof3_emi STATIC
	src/virtual_emi.cpp
	src/virtual_emi_validate.cpp
	src/field_placement.cpp
	src/field_exits.cpp
	src/field_map_patch.cpp
	src/field_animation.cpp
)
add_library(bof3::emi ALIAS bof3_emi)
target_sources(bof3_emi PUBLIC FILE_SET HEADERS BASE_DIRS include FILES include/bof3/importer/virtual_emi.hpp)
target_include_directories(bof3_emi PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../include")
target_link_libraries(bof3_emi PUBLIC engine::io bof3::retail PRIVATE engine::warnings)

add_library(bof3_importer SHARED
	src/retail_adapter.cpp
	src/disc_source.cpp
	src/disc_source_index.cpp
	src/disc_location.cpp
	src/disc_index.cpp
	src/disc_mount.cpp
	src/catalog_source.cpp
	src/boot.cpp
	src/content.cpp
	src/system_messages.cpp
	src/field_catalog.cpp
	src/field_tile_bake.cpp
	src/field_tile_animations.cpp
	src/field_cell_patches.cpp
	src/map_geometry.cpp
	src/field_music.cpp
	src/field_actors.cpp
	src/field_portals.cpp
	src/field_area_models.cpp
	src/enemy_sprites.cpp
	src/ui_assets.cpp
	src/ui_menu_chrome.cpp
	src/world_map.cpp
	src/party_catalog.cpp
	src/shop_catalog.cpp
	src/minigames_catalog.cpp
	src/streams.cpp
	src/field_sprites.cpp
	src/party_sprites.cpp
	src/sound.cpp
	src/sound_bank.cpp
	src/sound_mix.cpp
	src/sound_synth.cpp
	src/retail_tables.cpp
	src/retail_equipment_modifiers.cpp
	src/retail_enemies.cpp
	src/ps1_mc_block.cpp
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
	BASE_DIRS include
	FILES
		include/bof3/importer/retail_adapter.hpp
		include/bof3/importer/retail_tables.hpp
		include/bof3/importer/disc_mount.hpp
		include/bof3/importer/disc_source.hpp
)
target_link_libraries(bof3_importer
	PUBLIC
		engine::base
		bof3::slice
	PRIVATE
		bof3::emi
		engine::platform
		engine::paths
		bof3::retail
		content::localization
		engine::warnings
)

if(BUILD_TESTING)
	add_executable(bof3_importer_tests)
	target_link_libraries(bof3_importer_tests PRIVATE
		bof3::emi
		bof3::importer
		bof3::slice
		openbof::sdk_client
		bof3::retail
		engine::test_main
		engine::warnings
	)
	add_doctest_source(bof3_importer_tests games_bof3_disc_mount tests/disc_mount_test.cpp)
	add_doctest_source(bof3_importer_tests games_bof3_virtual_emi tests/virtual_emi_test.cpp)
	add_doctest_source(bof3_importer_tests games_bof3_field_grid tests/field_grid_test.cpp)
	add_doctest_source(bof3_importer_tests games_bof3_field_placement tests/field_placement_test.cpp)
	add_doctest_source(bof3_importer_tests games_bof3_field_exits tests/field_exits_test.cpp)
	add_doctest_source(bof3_importer_tests games_bof3_field_map_patch tests/field_map_patch_test.cpp)
	add_doctest_source(bof3_importer_tests games_bof3_field_animation tests/field_animation_test.cpp)
	add_doctest_source(bof3_importer_tests games_bof3_importer tests/legacy_adapter_test.cpp)
	add_doctest_source(bof3_importer_tests games_bof3_ui_assets tests/ui_assets_test.cpp)
	foreach(name IN ITEMS retail_tables areas_enumerating media_overlays world_map)
		add_doctest_source(bof3_importer_tests games_bof3_${name}_parity tests/${name}_parity_test.cpp)
	endforeach()
endif()
