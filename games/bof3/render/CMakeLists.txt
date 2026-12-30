# Layer 4: games/bof3/render/{audio,ui,scene}/
set(_games_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")

add_library(bof3_render STATIC
	audio/reverb_presets.cpp
	audio/spu_dsp.cpp
	audio/spu_dsp_simd.cpp
	audio/spu_reverb.cpp
	audio/spu_sample_bank.cpp
	audio/spu_sequencer.cpp
	audio/spu_synth.cpp
	audio/spu_voice_mixer.cpp
	audio/str_stream_player.cpp
	ui/battle_widgets_render.cpp
	ui/bitmap_font.cpp
	ui/camp_widgets_render.cpp
	ui/dialogue_widgets_render.cpp
	ui/fmv_stage.cpp
	ui/portrait_atlas.cpp
	ui/retail_text_render.cpp
	ui/retail_ui_presenter.cpp
	ui/shop_inn_widgets_render.cpp
	ui/title_overlay.cpp
	ui/title_overlay_ui_render.cpp
	ui/ui_draw_batch.cpp
	ui/window_chrome.cpp
	scene/area_presenter.cpp
	scene/battle_controller.cpp
	scene/battle_menu.cpp
	scene/battle_presentation.cpp
	scene/battle_round.cpp
	scene/battle_submenu_actions.cpp
	scene/builtin_scenes.cpp
	scene/content.cpp
	scene/dev_console.cpp
	scene/dev_room_actions.cpp
	scene/field_interact.cpp
	scene/field_sprite_batch.cpp
	scene/field_terrain_mesh.cpp
	scene/field_tick.cpp
	scene/host.cpp
	scene/hot_reload_handover.cpp
	scene/minigame_tick.cpp
	scene/mod_reload.cpp
	scene/qol_actions.cpp
	scene/render_battle.cpp
	scene/render_battle_overlays.cpp
	scene/render_frame.cpp
	scene/render_minigame_scenes.cpp
	scene/render_scratch.cpp
	scene/scenario.cpp
	scene/scene_audio_sync.cpp
	scene/scene_frame_codec.cpp
	scene/scene_spawner.cpp
	scene/scene_stack.cpp
	scene/session.cpp
	scene/snapshot.cpp
	scene/transitions.cpp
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
		ui/widgets_render.hpp
		ui/window_chrome.hpp
		scene/area_presenter.hpp
		scene/session.hpp
		scene/world_map_render.hpp
)
target_link_libraries(bof3_render
	PUBLIC
		bof3::codecs
		bof3::systems
		bof3::schema
		sdk::api
		engine::core
	PRIVATE
		bof3::extras
		bof3::story
		engine::warnings
)
if(UNIX AND NOT APPLE AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
	target_compile_options(bof3_render PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
endif()

add_library(bof3_game SHARED scene/game_module.cpp)
set_target_properties(bof3_game PROPERTIES
	PREFIX ""
	OUTPUT_NAME game
	RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
	C_VISIBILITY_PRESET hidden
	CXX_VISIBILITY_PRESET hidden
	VISIBILITY_INLINES_HIDDEN ON
)
target_include_directories(bof3_game PRIVATE "${_games_root}")
target_link_libraries(bof3_game PRIVATE bof3::render sdk::api engine::warnings)
if(UNIX AND NOT APPLE)
	target_compile_options(bof3_game PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
	target_link_options(bof3_game PRIVATE
		-Wl,--exclude-libs,ALL
		"-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/game_module.ver"
	)
endif()

if(BUILD_TESTING AND TARGET engine::test_main)
	add_executable(bof3_render_tests
		tests/media_test.cpp
		tests/ui_test.cpp
		tests/scenes_test.cpp
	)
	target_link_libraries(bof3_render_tests PRIVATE bof3::render bof3::importer engine::platform engine::platform_os engine::test_main engine::warnings)
	add_test(NAME bof3_render_tests COMMAND bof3_render_tests)
	set_tests_properties(bof3_render_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")

	add_executable(bof3_scene_tests
		tests/session_test.cpp
		${PROJECT_SOURCE_DIR}/tests/fixtures/allocation_counter.cpp
	)
	target_include_directories(bof3_scene_tests PRIVATE "${PROJECT_SOURCE_DIR}/tests")
	target_link_libraries(bof3_scene_tests PRIVATE bof3::render engine::test_main engine::warnings)
	add_test(NAME bof3_scene_tests COMMAND bof3_scene_tests)
	set_tests_properties(bof3_scene_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")
endif()
