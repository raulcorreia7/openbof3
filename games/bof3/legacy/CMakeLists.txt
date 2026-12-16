add_library(bof3_legacy SHARED
	src/retail_adapter.cpp
	src/boot.cpp
	src/content.cpp
	src/system_messages.cpp
	src/field_catalog.cpp
	src/map_geometry.cpp
	src/field_music.cpp
	src/field_actors.cpp
	src/enemy_sprites.cpp
	src/ui_assets.cpp
	src/world_map.cpp
	src/party_catalog.cpp
	src/shop_catalog.cpp
	src/minigames_catalog.cpp
	src/streams.cpp
	src/field_sprites.cpp
	src/sound.cpp
	src/retail_tables.cpp
)
add_library(bof3::legacy ALIAS bof3_legacy)
set_target_properties(bof3_legacy PROPERTIES PREFIX "" OUTPUT_NAME game_legacy)
if(UNIX AND NOT APPLE)
	target_compile_options(bof3_legacy PRIVATE -fno-gnu-unique)
	target_link_options(bof3_legacy PRIVATE -Wl,--exclude-libs,ALL)
endif()
target_compile_features(bof3_legacy PUBLIC cxx_std_23)
target_sources(bof3_legacy PUBLIC
	FILE_SET HEADERS
	BASE_DIRS include
	FILES
		include/bof3/legacy/retail_adapter.hpp
		include/bof3/legacy/retail_tables.hpp
)
# The adapter produces AudioClip data and synth callbacks. Only playback tests need the client runtime.
target_include_directories(bof3_legacy PUBLIC "$<TARGET_PROPERTY:engine::client,HEADER_DIRS>")
target_link_libraries(bof3_legacy
	PUBLIC
		engine::core
		bof3::slice
	PRIVATE
		bof3::compat
		openbof3::sdk_content_retail
		openbof3::sdk_content_localization
		openbof3::warnings
)

# Built-in 100% permissive PS1 STR/MDEC decoder is always available (zero external codec deps).
set(OPENBOF3_MOVIE_FOUND TRUE PARENT_SCOPE)

if(BUILD_TESTING)
	add_executable(games_bof3_legacy_tests)
	target_link_libraries(games_bof3_legacy_tests PRIVATE
		bof3::compat
		bof3::legacy
		openbof3::sdk_client
		openbof3::sdk_content_retail
		openbof3::test_main
		openbof3::warnings
	)
	add_doctest_source(games_bof3_legacy_tests games_bof3_legacy tests/legacy_adapter_test.cpp)
	add_doctest_source(games_bof3_legacy_tests games_bof3_ui_assets tests/ui_assets_test.cpp)
	foreach(name IN ITEMS retail_tables areas_enumerating media_overlays world_map)
		add_doctest_source(games_bof3_legacy_tests games_bof3_${name}_parity tests/${name}_parity_test.cpp)
	endforeach()
endif()

# Select this adapter explicitly with --adapter. Keep the default importer independent.
set(BOF3_SESSION_LIBRARY "" CACHE FILEPATH "Local library from the standalone transition build")
if(BOF3_SESSION_LIBRARY)
	if(NOT EXISTS "${BOF3_SESSION_LIBRARY}")
		message(FATAL_ERROR "Build the private session library before configuring its adapter.")
	endif()
	add_library(bof3_session SHARED src/session.cpp)
	set_target_properties(bof3_session PROPERTIES PREFIX "" OUTPUT_NAME game_session)
	target_include_directories(bof3_session PRIVATE ../include)
	target_link_libraries(bof3_session PRIVATE openbof3::sdk_api openbof3::warnings "${BOF3_SESSION_LIBRARY}")
	if(UNIX AND NOT APPLE)
		target_compile_options(bof3_session PRIVATE -fno-gnu-unique)
	endif()
endif()
