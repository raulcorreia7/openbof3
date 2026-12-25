# Layer 4: games/bof3/render/{audio,ui,scene}/
set(_games_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")

# --- audio ---
add_library(bof3_media STATIC
	audio/reverb_presets.cpp
	audio/spu_dsp.cpp
	audio/spu_reverb.cpp
	audio/spu_sequencer.cpp
	audio/spu_synth.cpp
	audio/str_stream_player.cpp
)
add_library(bof3::media ALIAS bof3_media)
add_library(bof3::audio ALIAS bof3_media)
target_compile_features(bof3_media PUBLIC cxx_std_23)
target_sources(bof3_media PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_games_root}"
	FILES
		audio/media.hpp
		audio/reverb_presets.hpp
		audio/spu_synth.hpp
		audio/str_stream_player.hpp
)
target_link_libraries(bof3_media
	PUBLIC
		bof3::codecs
		engine::core
	PRIVATE
		engine::warnings
)

# --- ui ---
add_library(bof3_ui STATIC
	ui/bitmap_font.cpp
	ui/fmv_stage.cpp
	ui/portrait_atlas.cpp
	ui/retail_ui_presenter.cpp
	ui/title_overlay.cpp
	ui/title_overlay_render.cpp
	ui/title_overlay_ui_render.cpp
	ui/ui_widgets_render.cpp
	ui/view_model_snapshot.cpp
	ui/window_chrome.cpp
)
add_library(bof3::ui ALIAS bof3_ui)
add_library(bof3::overlays::title ALIAS bof3_ui)
target_compile_features(bof3_ui PUBLIC cxx_std_23)
target_sources(bof3_ui PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_games_root}"
	FILES
		ui/bitmap_font.hpp
		ui/fmv_stage.hpp
		ui/portrait_atlas.hpp
		ui/retail_ui_presenter.hpp
		ui/title_overlay.hpp
		ui/ui_widgets_render.hpp
		ui/view_model_snapshot.hpp
		ui/window_chrome.hpp
)
target_link_libraries(bof3_ui
	PUBLIC
		bof3::core
		bof3::party
		bof3::field
		bof3::battle
		bof3::media
		bof3::save
		bof3::schema
		openbof::sdk_api
		engine::core
	PRIVATE
		engine::warnings
)

# --- scene (Session + FieldScene + game.so) ---
add_library(bof3_shell STATIC
	scene/area_presenter.cpp
	scene/scene_host.cpp
	scene/session.cpp
	scene/shell_battle.cpp
	scene/shell_content.cpp
	scene/shell_dev.cpp
	scene/shell_render.cpp
	scene/shell_render_world.cpp
	scene/shell_snapshot.cpp
	scene/shell_transitions.cpp
	scene/world_map_render.cpp
)
add_library(bof3::shell ALIAS bof3_shell)
add_library(bof3::scene ALIAS bof3_shell)
target_compile_features(bof3_shell PUBLIC cxx_std_23)
target_sources(bof3_shell PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_games_root}"
	FILES
		scene/area_presenter.hpp
		scene/session.hpp
		scene/world_map_render.hpp
)
target_link_libraries(bof3_shell
	PUBLIC
		bof3::core
		bof3::party
		bof3::field
		bof3::battle
		bof3::worldmap
		bof3::script
		bof3::save
		bof3::story
		bof3::media
		bof3::ui
		openbof::sdk_api
	PRIVATE
		engine::platform
		engine::warnings
)
if(UNIX AND NOT APPLE AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
	target_compile_options(bof3_shell PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
endif()

add_library(bof3_game SHARED scene/game_module.cpp)
set_target_properties(bof3_game PROPERTIES PREFIX "" OUTPUT_NAME game)
target_include_directories(bof3_game PRIVATE "${_games_root}")
target_link_libraries(bof3_game PRIVATE bof3::shell openbof::sdk_api engine::platform engine::warnings)
if(UNIX AND NOT APPLE)
	target_compile_options(bof3_game PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
	add_custom_command(TARGET bof3_game POST_BUILD
		COMMAND "${CMAKE_COMMAND}" -E create_symlink "$<TARGET_FILE_NAME:bof3_game>"
			"$<TARGET_FILE_DIR:bof3_game>/libbof3_game.so" VERBATIM)
endif()

if(BUILD_TESTING AND TARGET engine::test_main)
	add_executable(bof3_media_tests tests/media_test.cpp)
	target_link_libraries(bof3_media_tests PRIVATE bof3::media engine::test_main engine::warnings)
	add_test(NAME bof3_media_tests COMMAND bof3_media_tests)
	set_tests_properties(bof3_media_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")

	add_executable(bof3_ui_tests tests/ui_test.cpp)
	target_link_libraries(bof3_ui_tests PRIVATE bof3::ui engine::platform engine::test_main engine::warnings)
	add_test(NAME bof3_ui_tests COMMAND bof3_ui_tests)
	set_tests_properties(bof3_ui_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")

	add_executable(bof3_title_tests tests/title_test.cpp)
	target_link_libraries(bof3_title_tests PRIVATE bof3::ui engine::platform engine::test_main engine::warnings)
	add_test(NAME bof3_title_tests COMMAND bof3_title_tests)
	set_tests_properties(bof3_title_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")

	add_executable(bof3_shell_tests
		tests/shell_test.cpp
		${PROJECT_SOURCE_DIR}/tests/fixtures/allocation_counter.cpp
	)
	target_include_directories(bof3_shell_tests PRIVATE "${PROJECT_SOURCE_DIR}/tests")
	target_link_libraries(bof3_shell_tests PRIVATE bof3::shell engine::test_main engine::warnings)
	add_test(NAME bof3_shell_tests COMMAND bof3_shell_tests)
	set_tests_properties(bof3_shell_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")

	add_executable(bof3_worldmap_tests tests/world_map_test.cpp)
	target_link_libraries(bof3_worldmap_tests PRIVATE bof3::shell bof3::importer engine::test_main engine::warnings)
	add_test(NAME bof3_worldmap_tests COMMAND bof3_worldmap_tests)
	set_tests_properties(bof3_worldmap_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")

	add_executable(bof3_field_tests tests/field_controller_test.cpp tests/precision_parity_test.cpp)
	target_link_libraries(bof3_field_tests PRIVATE bof3::shell bof3::importer engine::test_main engine::warnings)
	add_test(NAME bof3_field_tests COMMAND bof3_field_tests)
	set_tests_properties(bof3_field_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")
endif()
