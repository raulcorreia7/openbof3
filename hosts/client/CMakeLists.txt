if(NOT TARGET engine::slang)
	message(FATAL_ERROR "The client requires engine::slang; set ENABLE_SLANG=ON.")
endif()
add_executable(${ENGINE_CLIENT_TARGET}
	main.cpp
	app/client.cpp
	app/client_mounts.cpp
	app/client_frame.cpp
	app/client_audio_sync.cpp
	app/client_loop.cpp
	app/client_shortcuts.cpp
	app/client_reload.cpp
	app/client_replay.cpp
	app/client_save_share.cpp
	app/client_oracle.cpp
	app/client_crash.cpp
	app/dev_script_runner.cpp
	app/command.cpp
	app/options.cpp
	media_archive.cpp
	media_playback.cpp
	media/movie.cpp
	media/playlist.cpp
)
target_link_libraries(${ENGINE_CLIENT_TARGET} PRIVATE engine::platform engine::paths engine::client engine::modding engine::warnings)
set_target_properties(${ENGINE_CLIENT_TARGET} PROPERTIES
	RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/bin"
)
if(BUILD_TESTING)
	engine_test(engine_hosts_client_tests
		SOURCES
			media_archive.cpp
			media_playback.cpp
			media/movie.cpp
			media/playlist.cpp
			app/client_mounts.cpp
			app/options.cpp
			app/command.cpp
			app/client_save_share.cpp
			app/dev_script_runner.cpp
			tests/input_latch_test.cpp
		LIBS
			engine::client
			engine::sim
			engine::core
			engine::platform
			engine::modding
			engine::paths
		DEFS
			DEFAULT_GAME_PATH=""
			DEFAULT_ADAPTER_PATH=""
			DEFAULT_PROFILE_NAME="engine"
	)
endif()
