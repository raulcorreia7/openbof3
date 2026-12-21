find_package(PkgConfig REQUIRED)
pkg_check_modules(ENGINE_HARFBUZZ REQUIRED IMPORTED_TARGET harfbuzz)
pkg_check_modules(ENGINE_FREETYPE REQUIRED IMPORTED_TARGET freetype2)
pkg_check_modules(ENGINE_MINIAUDIO REQUIRED IMPORTED_TARGET miniaudio)
pkg_check_modules(ENGINE_VORBISFILE QUIET IMPORTED_TARGET vorbisfile)
pkg_check_modules(ENGINE_OPUSFILE QUIET IMPORTED_TARGET opusfile)
pkg_check_modules(ENGINE_SDL3 QUIET IMPORTED_TARGET sdl3)
find_path(ENGINE_MINIAUDIO_INCLUDE_DIR miniaudio.h PATH_SUFFIXES miniaudio)

add_library(engine_client STATIC
	src/frame_graph.cpp
	src/interpolation.cpp
	src/platform.cpp
	src/audio.cpp
	src/audio_simd.cpp
	src/ui.cpp
	src/crash_share.cpp
	src/advanced_render.cpp
)
add_library(engine::client ALIAS engine_client)
target_compile_features(engine_client PUBLIC cxx_std_23)
target_sources(engine_client PUBLIC
	FILE_SET HEADERS
	BASE_DIRS include
	FILES
		include/engine/client/frame_graph.hpp
		include/engine/client/interpolation.hpp
		include/engine/client/platform.hpp
		include/engine/client/audio.hpp
		include/engine/client/ui.hpp
		include/engine/client/crash_share.hpp
		include/engine/client/advanced_render.hpp
)
target_link_libraries(engine_client
	PUBLIC
		engine::rhi
		engine::sim
		engine::core
	PRIVATE
		engine::warnings
		tomlplusplus::tomlplusplus
		PkgConfig::ENGINE_HARFBUZZ
		PkgConfig::ENGINE_FREETYPE
		PkgConfig::ENGINE_MINIAUDIO
)
if(ENGINE_MINIAUDIO_INCLUDE_DIR)
	target_include_directories(engine_client SYSTEM PRIVATE ${ENGINE_MINIAUDIO_INCLUDE_DIR})
endif()
if(ENGINE_VORBISFILE_FOUND)
	target_link_libraries(engine_client PRIVATE PkgConfig::ENGINE_VORBISFILE)
	target_compile_definitions(engine_client PRIVATE ENGINE_HAS_LIBVORBIS=1)
endif()
if(ENGINE_OPUSFILE_FOUND)
	target_link_libraries(engine_client PRIVATE PkgConfig::ENGINE_OPUSFILE)
	target_compile_definitions(engine_client PRIVATE ENGINE_HAS_LIBOPUS=1)
endif()
if(TARGET engine::slang)
	target_link_libraries(engine_client PUBLIC engine::slang)
endif()
if(ENGINE_SDL3_FOUND)
	target_link_libraries(engine_client PRIVATE PkgConfig::ENGINE_SDL3)
	target_compile_definitions(engine_client PRIVATE ENGINE_HAS_SDL3=1)
endif()

if(BUILD_TESTING)
	add_executable(engine_client_tests)
	target_link_libraries(engine_client_tests PRIVATE engine::client engine::test_main engine::warnings)
	add_doctest_source(engine_client_tests engine_rhi_frame_graph ${PROJECT_SOURCE_DIR}/engine/rhi/tests/frame_graph_test.cpp)
	foreach(name IN ITEMS interpolation ui crash_share advanced_render platform)
		add_doctest_source(engine_client_tests engine_client_${name} tests/${name}_test.cpp)
	endforeach()
	if(ENGINE_SDL3_FOUND)
		target_link_libraries(engine_client_tests PRIVATE PkgConfig::ENGINE_SDL3)
		target_compile_definitions(engine_client_tests PRIVATE ENGINE_HAS_SDL3=1)
	endif()

	# Each allocation probe replaces global operator new.
	add_executable(engine_client_zero_frame_alloc_tests tests/zero_frame_alloc_test.cpp)
	target_link_libraries(engine_client_zero_frame_alloc_tests PRIVATE engine::client engine::sim engine::core engine::test_main engine::warnings)
	add_test(NAME engine_client_zero_frame_alloc COMMAND engine_client_zero_frame_alloc_tests)

	add_executable(engine_client_audio_tests tests/audio_test.cpp)
	target_link_libraries(engine_client_audio_tests PRIVATE engine::client engine::test_main engine::warnings)
	add_test(NAME engine_client_audio COMMAND engine_client_audio_tests)
endif()
