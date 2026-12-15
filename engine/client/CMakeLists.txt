find_package(PkgConfig REQUIRED)
pkg_check_modules(OPENBOF3_HARFBUZZ REQUIRED IMPORTED_TARGET harfbuzz)
pkg_check_modules(OPENBOF3_FREETYPE REQUIRED IMPORTED_TARGET freetype2)
pkg_check_modules(OPENBOF3_SDL3 QUIET IMPORTED_TARGET sdl3)
pkg_check_modules(OPENBOF3_HWY QUIET IMPORTED_TARGET libhwy)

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
add_library(openbof3::engine_client ALIAS engine_client)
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
)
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

if(BUILD_TESTING)
	add_executable(engine_rhi_frame_graph_test ${PROJECT_SOURCE_DIR}/engine/rhi/tests/frame_graph_test.cpp)
	target_link_libraries(engine_rhi_frame_graph_test PRIVATE engine::client engine::rhi openbof3::test_main openbof3::warnings)
	if(TARGET engine::slang)
		target_link_libraries(engine_rhi_frame_graph_test PRIVATE engine::slang)
	endif()
	add_test(NAME engine_rhi_frame_graph COMMAND engine_rhi_frame_graph_test)

	add_executable(engine_client_interpolation_test tests/interpolation_test.cpp)
	target_link_libraries(engine_client_interpolation_test PRIVATE engine::client openbof3::test_main openbof3::warnings)
	add_test(NAME engine_client_interpolation COMMAND engine_client_interpolation_test)

	add_executable(engine_core_zero_frame_alloc_test tests/zero_frame_alloc_test.cpp)
	target_link_libraries(engine_core_zero_frame_alloc_test PRIVATE engine::client engine::sim engine::core openbof3::test_main openbof3::warnings)
	add_test(NAME engine_core_zero_frame_alloc COMMAND engine_core_zero_frame_alloc_test)

	add_executable(engine_client_audio_test tests/audio_test.cpp)
	target_link_libraries(engine_client_audio_test PRIVATE engine::client openbof3::test_main openbof3::warnings)
	add_test(NAME engine_client_audio COMMAND engine_client_audio_test)

	add_executable(engine_client_ui_test tests/ui_test.cpp)
	target_link_libraries(engine_client_ui_test PRIVATE engine::client openbof3::test_main openbof3::warnings)
	add_test(NAME engine_client_ui COMMAND engine_client_ui_test)

	add_executable(engine_client_crash_share_test tests/crash_share_test.cpp)
	target_link_libraries(engine_client_crash_share_test PRIVATE engine::client openbof3::test_main openbof3::warnings)
	add_test(NAME engine_client_crash_share COMMAND engine_client_crash_share_test)

	add_executable(engine_client_menu_edit_test tests/menu_edit_test.cpp)
	target_link_libraries(engine_client_menu_edit_test PRIVATE engine::client openbof3::test_main openbof3::warnings)
	add_test(NAME engine_client_menu_edit COMMAND engine_client_menu_edit_test)

	add_executable(engine_client_advanced_render_test tests/advanced_render_test.cpp)
	target_link_libraries(engine_client_advanced_render_test PRIVATE engine::client openbof3::test_main openbof3::warnings)
	add_test(NAME engine_client_advanced_render COMMAND engine_client_advanced_render_test)

	add_executable(engine_client_platform_test tests/platform_test.cpp)
	target_link_libraries(engine_client_platform_test PRIVATE engine::client openbof3::test_main openbof3::warnings)
	if(OPENBOF3_SDL3_FOUND)
		target_link_libraries(engine_client_platform_test PRIVATE PkgConfig::OPENBOF3_SDL3)
		target_compile_definitions(engine_client_platform_test PRIVATE ENGINE_HAS_SDL3=1)
	endif()
	add_test(NAME engine_client_platform COMMAND engine_client_platform_test)
endif()
