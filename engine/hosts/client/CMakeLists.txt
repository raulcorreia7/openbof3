if(NOT TARGET engine::slang)
	message(FATAL_ERROR "The client requires engine::slang; set ENABLE_SLANG=ON.")
endif()
add_executable(${ENGINE_CLIENT_TARGET}
	main.cpp
	app/client.cpp
	app/client_frame.cpp
	app/client_loop.cpp
	app/command.cpp
	app/options.cpp
	renderer.cpp
	renderer/draw.cpp
	renderer/glyph_atlas.cpp
	renderer/scene.cpp
	renderer/shaders.cpp
	renderer/shader_sources.cpp
	renderer/texture.cpp
	renderer/world_scene.cpp
	media.cpp
	media/movie.cpp
	media/playlist.cpp
	retro.cpp
	retro_callbacks.cpp
	mod_overlay.cpp
	dev_overlay.cpp
	dev_overlay_commands.cpp
)
target_link_libraries(${ENGINE_CLIENT_TARGET} PRIVATE engine::platform engine::paths engine::client engine::warnings)
set_target_properties(${ENGINE_CLIENT_TARGET} PROPERTIES
	RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/bin"
)
if(BUILD_TESTING)
	add_executable(engine_hosts_client_tests
		mod_overlay.cpp
		dev_overlay.cpp
		dev_overlay_commands.cpp
		app/options.cpp
		app/command.cpp
		renderer.cpp
		renderer/draw.cpp
		renderer/glyph_atlas.cpp
		renderer/scene.cpp
		renderer/shaders.cpp
		renderer/shader_sources.cpp
		renderer/texture.cpp
		renderer/world_scene.cpp
	)
	target_compile_definitions(engine_hosts_client_tests PRIVATE
		DEFAULT_GAME_PATH=""
		DEFAULT_ADAPTER_PATH=""
		DEFAULT_PROFILE_NAME="openbof"
	)
	target_link_libraries(engine_hosts_client_tests PRIVATE engine::client engine::sim engine::base engine::platform engine::paths engine::test_main engine::warnings)
	target_sources(engine_hosts_client_tests PRIVATE
		tests/mod_overlay_test.cpp
		tests/dev_overlay_test.cpp
		tests/scene_quads_test.cpp
	)
	add_test(NAME engine_hosts_client_tests COMMAND engine_hosts_client_tests)
	set_tests_properties(engine_hosts_client_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")

	add_test(NAME openbof_dev_mode_help COMMAND $<TARGET_FILE:${ENGINE_CLIENT_TARGET}> --help-all)
	set_tests_properties(openbof_dev_mode_help PROPERTIES PASS_REGULAR_EXPRESSION "--dev-mode.*--shader-dir.*--asset-dir")
	add_test(NAME openbof_dev_mode_vanilla_conflict COMMAND $<TARGET_FILE:${ENGINE_CLIENT_TARGET}> --dev-mode --vanilla --standalone --game dummy)
	set_tests_properties(openbof_dev_mode_vanilla_conflict PROPERTIES WILL_FAIL TRUE)
endif()
