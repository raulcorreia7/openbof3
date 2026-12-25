if(NOT TARGET engine::slang)
	message(FATAL_ERROR "The client requires engine::slang; set ENABLE_SLANG=ON.")
endif()
add_executable(${ENGINE_CLIENT_TARGET}
	main.cpp
	app/client.cpp
	app/client_frame.cpp
	app/client_audio_sync.cpp
	app/client_editor.cpp
	app/client_loop.cpp
	app/command.cpp
	app/options.cpp
	media.cpp
	media/movie.cpp
	media/playlist.cpp
	mod_overlay.cpp
	dev_overlay.cpp
	dev_overlay_commands.cpp
)
target_link_libraries(${ENGINE_CLIENT_TARGET} PRIVATE engine::platform engine::paths engine::client engine::modding engine::warnings)
set_target_properties(${ENGINE_CLIENT_TARGET} PROPERTIES
	RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/bin"
)
if(BUILD_TESTING)
	openbof_test(engine_hosts_client_tests
		SOURCES
			media.cpp
			media/movie.cpp
			media/playlist.cpp
			mod_overlay.cpp
			dev_overlay.cpp
			dev_overlay_commands.cpp
			app/options.cpp
			app/command.cpp
			media.cpp
			media/movie.cpp
			media/playlist.cpp
			tests/mod_overlay_test.cpp
			tests/dev_overlay_test.cpp
			tests/input_latch_test.cpp
		LIBS
			engine::client
			engine::sim
			engine::core
			engine::platform
			engine::paths
		DEFS
			DEFAULT_GAME_PATH=""
			DEFAULT_ADAPTER_PATH=""
			DEFAULT_PROFILE_NAME="openbof"
	)

	add_test(NAME openbof_dev_mode_help COMMAND $<TARGET_FILE:${ENGINE_CLIENT_TARGET}> --help-all)
	set_tests_properties(openbof_dev_mode_help PROPERTIES PASS_REGULAR_EXPRESSION "--dev-mode.*--shader-dir.*--asset-dir")
	add_test(NAME openbof_dev_mode_vanilla_conflict COMMAND $<TARGET_FILE:${ENGINE_CLIENT_TARGET}> --dev-mode --vanilla --standalone --game dummy)
	set_tests_properties(openbof_dev_mode_vanilla_conflict PROPERTIES WILL_FAIL TRUE)
endif()
