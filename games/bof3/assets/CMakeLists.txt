# Layer 1: games/bof3/assets/{schema,codecs,formats,import}/
set(_games_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")

# --- codecs ---
add_library(bof3_codecs STATIC
	codecs/adpcm.cpp
	codecs/mdec.cpp
	codecs/mdec_idct.cpp
	codecs/mdec_vlc.cpp
	codecs/mdec_ycbcr.cpp
	codecs/str.cpp
	codecs/xa.cpp
)
add_library(bof3::codecs ALIAS bof3_codecs)
# Avoid output filename collision with the shared libbof3_codecs C ABI library.
set_target_properties(bof3_codecs PROPERTIES OUTPUT_NAME bof3_stream_codecs)
target_compile_features(bof3_codecs PUBLIC cxx_std_23)
target_sources(bof3_codecs PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_games_root}"
	FILES
		codecs/adpcm.hpp
		codecs/mdec.hpp
		codecs/str.hpp
		codecs/xa.hpp
)
target_link_libraries(bof3_codecs
	PUBLIC
		engine::io
		engine::primitives
	PRIVATE
		engine::core
		engine::warnings
)
if(UNIX AND NOT APPLE AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
	target_compile_options(bof3_codecs PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
endif()

# --- schema ---
add_library(bof3_schema STATIC
	schema/cooked_areas.cpp
	schema/cooked_catalog.cpp
	schema/cooked_media.cpp
)
add_library(bof3::schema ALIAS bof3_schema)
target_compile_features(bof3_schema PUBLIC cxx_std_23)
target_sources(bof3_schema PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_games_root}"
	FILES
		schema/source_ref.hpp
		schema/battle_animation.hpp
		schema/content.hpp
		schema/cooked_content.hpp
		schema/field_story.hpp
		schema/map_geometry.hpp
		schema/serde.hpp
		schema/ui_art.hpp
		schema/world_map_content.hpp
)
target_link_libraries(bof3_schema
	PUBLIC
		bof3::gameplay
		sdk::api
	PRIVATE
		engine::warnings
)
if(UNIX AND NOT APPLE AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
	target_compile_options(bof3_schema PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
endif()

# --- formats (PS1 binary wire parsers; ONLY home of #pragma pack PS1 structs) ---
add_library(bof3_formats STATIC
	formats/emi.cpp
	formats/module.cpp
	formats/cues.cpp
	formats/sep.cpp
	formats/vab.cpp
	formats/xa.cpp
	formats/animation.cpp
	formats/packed_sprite.cpp
	formats/sprite.cpp
	formats/texture.cpp
	formats/area.cpp
	formats/cells.cpp
	formats/memcard.cpp
	formats/registry.cpp
	formats/script.cpp
	formats/abilities.cpp
	formats/actors.cpp
	formats/encounters.cpp
	formats/messages.cpp
	formats/records.cpp
	formats/reserve.cpp
	formats/resources.cpp
	formats/str.cpp
)
add_library(bof3::formats ALIAS bof3_formats)
target_compile_features(bof3_formats PUBLIC cxx_std_23)
target_link_libraries(bof3_formats PUBLIC engine::scalars engine::primitives PRIVATE content::localization)
target_compile_options(bof3_formats PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wall -Wextra>)
target_sources(bof3_formats PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_games_root}"
	FILES
		formats/abilities.hpp
		formats/actors.hpp
		formats/addresses.hpp
		formats/animation.hpp
		formats/area.hpp
		formats/cells.hpp
		formats/cues.hpp
		formats/emi.hpp
		formats/encounters.hpp
		formats/memcard.hpp
		formats/messages.hpp
		formats/module.hpp
		formats/packed_sprite.hpp
		formats/records.hpp
		formats/registry.hpp
		formats/reserve.hpp
		formats/resources.hpp
		formats/script.hpp
		formats/sep.hpp
		formats/sprite.hpp
		formats/str.hpp
		formats/texture.hpp
		formats/vab.hpp
		formats/xa.hpp
)

# Field visuals consume parsed archives and executable bytes in both the game and importer.
add_library(bof3_field_assets STATIC
	import/field_tile_bake.cpp
	import/field_tile_animations.cpp
	import/field_cell_patches.cpp
	import/map_geometry.cpp
	import/field_sprites.cpp
	import/field_area_models.cpp
	import/field_scripts_routes.cpp
)
add_library(bof3::field_assets ALIAS bof3_field_assets)
target_sources(bof3_field_assets PUBLIC FILE_SET HEADERS BASE_DIRS "${_games_root}" FILES
	import/field_tile_bake.hpp
	import/area_sprites.hpp
)
target_link_libraries(bof3_field_assets PUBLIC bof3::formats bof3::schema PRIVATE engine::warnings)
if(UNIX AND NOT APPLE AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
	target_compile_options(bof3_field_assets PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
endif()

# --- import (VFS disc/folder -> .zip & native C++ JSON/TOML/PNG/WAV importers) ---
add_library(bof3_emi STATIC
	import/virtual_emi.cpp
	import/virtual_emi_validate.cpp
	import/field_placement.cpp
	import/field_exits.cpp
	import/field_map_patch.cpp
	import/field_animation.cpp
)
add_library(bof3::emi ALIAS bof3_emi)
target_sources(bof3_emi PUBLIC FILE_SET HEADERS BASE_DIRS "${_games_root}" FILES import/virtual_emi.hpp)
target_link_libraries(bof3_emi PUBLIC engine::io bof3::formats PRIVATE bof3::gameplay engine::warnings)

add_library(bof3_importer SHARED
	import/importer_chunk_abi.cpp
	import/importer_media_abi.cpp
	import/mount_provider_abi.cpp
	import/disc_source.cpp
	import/disc_source_index.cpp
	import/disc_location.cpp
	import/disc_index.cpp
	import/disc_mount.cpp
	import/catalog_source.cpp
	import/bof3_asset_extractor.cpp
	import/boot.cpp
	import/content.cpp
	import/cook_disc.cpp
	import/system_messages.cpp
	import/field_catalog.cpp
	import/field_music.cpp
	import/field_actors.cpp
	import/field_portals.cpp
	import/enemy_sprites.cpp
	import/ui_assets.cpp
	import/ui_menu_chrome.cpp
	import/world_map.cpp
	import/party_catalog.cpp
	import/shop_catalog.cpp
	import/minigames_catalog.cpp
	import/streams.cpp
	import/party_sprites.cpp
	import/sound.cpp
	import/sound_bank.cpp
	import/sound_mix.cpp
	import/sound_synth.cpp
	import/retail_tables.cpp
	import/retail_equipment_modifiers.cpp
	import/retail_enemies.cpp
)
add_library(bof3::importer ALIAS bof3_importer)
set_target_properties(bof3_importer PROPERTIES
	PREFIX ""
	OUTPUT_NAME bof3_importer
	RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
	WINDOWS_EXPORT_ALL_SYMBOLS ON
)
if(MINGW)
	target_link_options(bof3_importer PRIVATE -Wl,--export-all-symbols)
endif()
if(UNIX AND NOT APPLE)
	target_compile_options(bof3_importer PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
	target_link_options(bof3_importer PRIVATE -Wl,--exclude-libs,ALL)
endif()
target_compile_features(bof3_importer PUBLIC cxx_std_23)
target_sources(bof3_importer PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_games_root}"
	FILES
		import/importer_abi.h
		import/retail_adapter.hpp
		import/retail_tables.hpp
		import/disc_mount.hpp
		import/disc_source.hpp
		import/bof3_asset_extractor.hpp
)
if(NOT TARGET ZLIB::ZLIB)
	find_package(ZLIB 1.2.9 REQUIRED)
endif()
target_link_libraries(bof3_importer
	PUBLIC
		engine::core
		bof3::schema
	PRIVATE
		engine::game_abi
		engine::pack
		bof3::codecs
		bof3::emi
		bof3::field_assets
		engine::platform
		engine::paths
		bof3::formats
		content::localization
		ZLIB::ZLIB
		engine::warnings
)

if(BUILD_TESTING AND TARGET engine::test_main)
	add_executable(bof3_codecs_tests tests/codecs_test.cpp)
	target_link_libraries(bof3_codecs_tests PRIVATE bof3::codecs engine::test_main engine::warnings)
	add_test(NAME bof3_codecs_tests COMMAND bof3_codecs_tests)
	set_tests_properties(bof3_codecs_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")

	add_executable(bof3_formats_tests tests/formats_test.cpp)
	target_include_directories(bof3_formats_tests PRIVATE tests)
	target_compile_definitions(bof3_formats_tests PRIVATE OPENBOF_GOLDEN_DIR_ENV="BOF3_GOLDEN_DIR")
	target_link_libraries(bof3_formats_tests PRIVATE bof3::formats content::localization engine::io engine::platform engine::test_main)
	add_test(NAME bof3_formats_tests COMMAND bof3_formats_tests)
	set_tests_properties(bof3_formats_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")

	add_executable(bof3_importer_tests
		tests/importer_mount_test.cpp
		tests/importer_field_test.cpp
		tests/importer_parity_test.cpp
	)
	target_link_libraries(bof3_importer_tests PRIVATE
		bof3::emi
		bof3::field_assets
		bof3::gameplay
		bof3::importer
		bof3::schema
		content::localization
		bof3::formats
		engine::platform
		engine::test_main
		engine::warnings
	)
	if(TARGET sdk::client)
		target_link_libraries(bof3_importer_tests PRIVATE sdk::client)
		target_compile_definitions(bof3_importer_tests PRIVATE BOF3_TEST_AUDIO_CLIENT)
	endif()
	add_test(NAME bof3_importer_tests COMMAND bof3_importer_tests)
	set_tests_properties(bof3_importer_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")

	add_executable(bof3_mount_provider_tests tests/provider_test.cpp)
	target_link_libraries(bof3_mount_provider_tests PRIVATE
		engine::modding
		engine::core
		bof3::formats
		engine::test_main
		engine::warnings
	)
	target_compile_definitions(bof3_mount_provider_tests PRIVATE
		BOF3_DISC_PROVIDER_PATH="$<TARGET_FILE:bof3_importer>"
		BOF3_GAME_MODULE_PATH="$<TARGET_FILE:bof3::game>"
	)
	add_dependencies(bof3_mount_provider_tests bof3_modules)
	add_test(NAME bof3_mount_provider_tests COMMAND bof3_mount_provider_tests)
	set_tests_properties(bof3_mount_provider_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")
endif()
