# Layer 4: games/bof3/render/{audio,ui,scene}/
set(_games_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")

add_library(bof3_render STATIC
	audio/reverb_presets.cpp
	audio/spu_dsp.cpp
	audio/spu_reverb.cpp
	audio/spu_sequencer.cpp
	audio/spu_synth.cpp
	audio/str_stream_player.cpp
	ui/bitmap_font.cpp
	ui/fmv_stage.cpp
	ui/portrait_atlas.cpp
	ui/retail_ui_presenter.cpp
	ui/title_overlay.cpp
	ui/title_overlay_ui_render.cpp
	ui/ui_camp_widgets_render.cpp
	ui/ui_widgets_render.cpp
	ui/view_model_snapshot.cpp
	ui/window_chrome.cpp
	scene/area_presenter.cpp
	scene/dev_room.cpp
	scene/dev_room_roster.cpp
	scene/scene_host.cpp
	scene/session.cpp
	scene/shell_battle.cpp
	scene/shell_battle_menu.cpp
	scene/shell_content.cpp
	scene/shell_dev.cpp
	scene/shell_field_interact.cpp
	scene/shell_render.cpp
	scene/shell_render_overlays.cpp
	scene/shell_render_world.cpp
	scene/shell_scenario.cpp
	scene/shell_snapshot.cpp
	scene/shell_transitions.cpp
	scene/world_map_render.cpp
)
add_library(bof3::render ALIAS bof3_render)
target_compile_features(bof3_render PUBLIC cxx_std_23)
target_sources(bof3_render PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_games_root}"
	FILES
		audio/media.hpp
		audio/reverb_presets.hpp
		audio/spu_synth.hpp
		audio/str_stream_player.hpp
		ui/bitmap_font.hpp
		ui/fmv_stage.hpp
		ui/portrait_atlas.hpp
		ui/retail_ui_presenter.hpp
		ui/title_overlay.hpp
		ui/ui_widgets_render.hpp
		ui/view_model_snapshot.hpp
		ui/window_chrome.hpp
		scene/area_presenter.hpp
		scene/dev_room.hpp
		scene/scene_phase.hpp
		scene/session.hpp
		scene/world_map_render.hpp
)
target_link_libraries(bof3_render
	PUBLIC
		bof3::codecs
		bof3::systems
		bof3::story
		bof3::schema
		sdk::api
		engine::core
	PRIVATE
		engine::warnings
)
if(UNIX AND NOT APPLE AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
	target_compile_options(bof3_render PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
endif()

add_library(bof3_game SHARED scene/game_module.cpp)
set_target_properties(bof3_game PROPERTIES PREFIX "" OUTPUT_NAME game)
target_include_directories(bof3_game PRIVATE "${_games_root}")
target_link_libraries(bof3_game PRIVATE bof3::render sdk::api engine::warnings)
if(UNIX AND NOT APPLE)
	target_compile_options(bof3_game PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
	add_custom_command(TARGET bof3_game POST_BUILD
		COMMAND "${CMAKE_COMMAND}" -E create_symlink "$<TARGET_FILE_NAME:bof3_game>"
			"$<TARGET_FILE_DIR:bof3_game>/libbof3_game.so" VERBATIM)
endif()

if(BUILD_TESTING AND TARGET engine::test_main)
	add_executable(bof3_render_tests
		tests/media_test.cpp
		tests/ui_test.cpp
		tests/title_test.cpp
		tests/world_map_test.cpp
		tests/field_controller_test.cpp
		tests/precision_parity_test.cpp
	)
	target_link_libraries(bof3_render_tests PRIVATE bof3::render bof3::importer engine::platform engine::test_main engine::warnings)
	add_test(NAME bof3_render_tests COMMAND bof3_render_tests)
	set_tests_properties(bof3_render_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")

	add_executable(bof3_shell_tests
		tests/shell_test.cpp
		${PROJECT_SOURCE_DIR}/tests/fixtures/allocation_counter.cpp
	)
	target_include_directories(bof3_shell_tests PRIVATE "${PROJECT_SOURCE_DIR}/tests")
	target_link_libraries(bof3_shell_tests PRIVATE bof3::render engine::test_main engine::warnings)
	add_test(NAME bof3_shell_tests COMMAND bof3_shell_tests)
	set_tests_properties(bof3_shell_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")
endif()
