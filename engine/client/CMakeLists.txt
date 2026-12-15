find_package(PkgConfig REQUIRED)
pkg_check_modules(OPENBOF3_HARFBUZZ REQUIRED IMPORTED_TARGET harfbuzz)
pkg_check_modules(OPENBOF3_FREETYPE REQUIRED IMPORTED_TARGET freetype2)
pkg_check_modules(OPENBOF3_MINIAUDIO REQUIRED IMPORTED_TARGET miniaudio)
pkg_check_modules(OPENBOF3_VORBISFILE QUIET IMPORTED_TARGET vorbisfile)
pkg_check_modules(OPENBOF3_OPUSFILE QUIET IMPORTED_TARGET opusfile)
pkg_check_modules(OPENBOF3_SDL3 QUIET IMPORTED_TARGET sdl3)
pkg_check_modules(OPENBOF3_HWY QUIET IMPORTED_TARGET libhwy)
find_path(OPENBOF3_MINIAUDIO_INCLUDE_DIR miniaudio.h PATH_SUFFIXES miniaudio)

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
		openbof3::warnings
		PkgConfig::OPENBOF3_HARFBUZZ
		PkgConfig::OPENBOF3_FREETYPE
		PkgConfig::OPENBOF3_MINIAUDIO
)
if(OPENBOF3_MINIAUDIO_INCLUDE_DIR)
	target_include_directories(engine_client SYSTEM PRIVATE ${OPENBOF3_MINIAUDIO_INCLUDE_DIR})
endif()
if(OPENBOF3_VORBISFILE_FOUND)
	target_link_libraries(engine_client PRIVATE PkgConfig::OPENBOF3_VORBISFILE)
	target_compile_definitions(engine_client PRIVATE ENGINE_HAS_LIBVORBIS=1)
endif()
if(OPENBOF3_OPUSFILE_FOUND)
	target_link_libraries(engine_client PRIVATE PkgConfig::OPENBOF3_OPUSFILE)
	target_compile_definitions(engine_client PRIVATE ENGINE_HAS_LIBOPUS=1)
endif()
if(TARGET engine::slang)
	target_link_libraries(engine_client PUBLIC engine::slang)
endif()
if(OPENBOF3_SDL3_FOUND)
	target_link_libraries(engine_client PRIVATE PkgConfig::OPENBOF3_SDL3)
	target_compile_definitions(engine_client PRIVATE ENGINE_HAS_SDL3=1)
endif()
if(OPENBOF3_HWY_FOUND)
	target_link_libraries(engine_client PRIVATE PkgConfig::OPENBOF3_HWY)
	target_compile_definitions(engine_client PRIVATE ENGINE_HAS_HWY=1)
	target_include_directories(engine_client PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
endif()
if(ENABLE_RMLUI)
	find_package(RmlUi QUIET)
	if(TARGET RmlUi::RmlUi)
		target_link_libraries(engine_client PRIVATE RmlUi::RmlUi)
		target_compile_definitions(engine_client PUBLIC ENGINE_HAS_RMLUI=1)
	elseif(TARGET RmlUi::Core)
		target_link_libraries(engine_client PRIVATE RmlUi::Core)
		target_compile_definitions(engine_client PUBLIC ENGINE_HAS_RMLUI=1)
	else()
		message(STATUS "ENABLE_RMLUI=ON requested, but RmlUi package not found; continuing without RmlUi.")
	endif()
endif()
if(ENABLE_IMGUI)
	find_package(imgui QUIET)
	if(TARGET imgui::imgui)
		target_link_libraries(engine_client PRIVATE imgui::imgui)
		target_compile_definitions(engine_client PUBLIC ENGINE_HAS_IMGUI=1)
	else()
		message(STATUS "ENABLE_IMGUI=ON requested, but imgui package not found; continuing without Dear ImGui.")
	endif()
endif()

if(BUILD_TESTING)
	add_executable(engine_client_tests)
	target_link_libraries(engine_client_tests PRIVATE engine::client openbof3::test_main openbof3::warnings)
	add_doctest_source(engine_client_tests engine_rhi_frame_graph ${PROJECT_SOURCE_DIR}/engine/rhi/tests/frame_graph_test.cpp)
	foreach(name IN ITEMS interpolation ui crash_share menu_edit advanced_render platform)
		add_doctest_source(engine_client_tests engine_client_${name} tests/${name}_test.cpp)
	endforeach()
	if(OPENBOF3_SDL3_FOUND)
		target_link_libraries(engine_client_tests PRIVATE PkgConfig::OPENBOF3_SDL3)
		target_compile_definitions(engine_client_tests PRIVATE ENGINE_HAS_SDL3=1)
	endif()

	# Each allocation probe replaces global operator new.
	add_executable(engine_core_zero_frame_alloc_test tests/zero_frame_alloc_test.cpp)
	target_link_libraries(engine_core_zero_frame_alloc_test PRIVATE engine::client engine::sim engine::core openbof3::test_main openbof3::warnings)
	add_test(NAME engine_core_zero_frame_alloc COMMAND engine_core_zero_frame_alloc_test)

	add_executable(engine_client_audio_test tests/audio_test.cpp)
	target_link_libraries(engine_client_audio_test PRIVATE engine::client openbof3::test_main openbof3::warnings)
	add_test(NAME engine_client_audio COMMAND engine_client_audio_test)
endif()
