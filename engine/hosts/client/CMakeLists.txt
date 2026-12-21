if(NOT TARGET engine::slang)
	message(FATAL_ERROR "The client requires engine::slang; set ENABLE_SLANG=ON.")
endif()
add_executable(${ENGINE_CLIENT_TARGET}
	main.cpp
	app/client.cpp
	app/command.cpp
	app/options.cpp
	renderer.cpp
	renderer/glyph_atlas.cpp
	renderer/scene.cpp
	renderer/shaders.cpp
	renderer/texture.cpp
	media.cpp
	media/movie.cpp
	media/playlist.cpp
	retro.cpp
	mod_overlay.cpp
)
target_link_libraries(${ENGINE_CLIENT_TARGET} PRIVATE foundation::host foundation::paths engine::client engine::warnings)
set_target_properties(${ENGINE_CLIENT_TARGET} PROPERTIES
	RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/bin"
)
if(BUILD_TESTING)
	add_executable(engine_hosts_client_tests mod_overlay.cpp)
	target_link_libraries(engine_hosts_client_tests PRIVATE engine::client engine::sim engine::core foundation::host foundation::paths engine::test_main engine::warnings)
	add_doctest_source(engine_hosts_client_tests engine_hosts_client_mod_overlay tests/mod_overlay_test.cpp)
endif()
