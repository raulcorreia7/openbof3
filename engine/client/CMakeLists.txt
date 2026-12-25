add_library(engine_client STATIC
	src/render/frame_graph.cpp
	src/render/tonemap.cpp
	src/render/brightmap.cpp
	src/render/interpolation.cpp
	src/render/particles.cpp
	src/render/postfx_presets.cpp
	src/render/weather_presets.cpp
	src/render/visual_registry.cpp
	src/error_assets.cpp
	src/render/pixel_aa.cpp
	src/render/hd2d_post.cpp
	src/render/sprite_shadow.cpp
	src/render/shader_library.cpp
	src/platform/platform.cpp
	src/platform/sdl_events.cpp
	src/platform/file_watcher.cpp
	src/platform/input_map.cpp
	src/audio/audio.cpp
	src/audio/audio_mix.cpp
	src/audio/audio_reverb.cpp
	src/audio/decode.cpp
	src/audio/sdl_stream.cpp
	src/audio/audio_simd.cpp
	src/ui/ui.cpp
	src/ui/ui_markdown.cpp
	src/ui/ui_markdown_entities.cpp
	src/ui/ui_markdown_layout.cpp
	src/ui/ui_markdown_parse.cpp
	src/ui/ui_texture_bank.cpp
	src/ui/ui_document.cpp
	src/ui/ui_data_store.cpp
	src/ui/ui_document_toml.cpp
	src/ui/ui_document_rml.cpp
	src/ui/notification_center.cpp
	src/ui/ui_backend.cpp
	src/ui/rmlui_backend.cpp
	src/feedback/feedback_world.cpp
	src/ui/text_shaper.cpp
	src/ui/text_bidi.cpp
	src/ui/font_hq.cpp
	src/diagnostics/crash_share.cpp
	src/dev/dev_inspector.cpp
	src/dev/dev_inspector_view.cpp
	src/dev/dev_console.cpp
	src/dev/dev_console_view.cpp
	src/editor/editor_workspace.cpp
	src/editor/editor_panels.cpp
	src/editor/editor_gizmos.cpp
	src/mod/mod_menu.cpp
	src/mod/mod_menu/model.cpp
	src/mod/mod_menu/edit.cpp
	src/mod/mod_menu_input.cpp
	src/mod/mod_menu_view.cpp
	src/mod/mod_menu_view/draw.cpp
	src/mod/mod_menu_view/rows.cpp
	src/mod/mod_menu_view/metrics.cpp
	src/mod/mod_menu_view/text.cpp
	src/mod/mod_storage.cpp
	src/mod/mod_preferences.cpp
	src/mods/mod_store_state.cpp
)
add_library(engine::client ALIAS engine_client)
target_compile_features(engine_client PUBLIC cxx_std_23)

# Embed built-in GLSL snippets at build time and validate stages when glslangValidator is present.
find_package(Python3 REQUIRED COMPONENTS Interpreter)
find_program(ENGINE_GLSLANG_VALIDATOR NAMES glslangValidator)
set(ENGINE_EMBEDDED_SHADERS_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
set(ENGINE_EMBEDDED_SHADERS_HPP "${ENGINE_EMBEDDED_SHADERS_DIR}/embedded_shaders.hpp")
file(GLOB_RECURSE ENGINE_CLIENT_SHADER_FILES CONFIGURE_DEPENDS
	"${CMAKE_CURRENT_SOURCE_DIR}/shaders/*.glsl"
	"${CMAKE_CURRENT_SOURCE_DIR}/shaders/*.vert"
	"${CMAKE_CURRENT_SOURCE_DIR}/shaders/*.frag"
)
set(_embed_glslang_args)
if(ENGINE_GLSLANG_VALIDATOR)
	set(_embed_glslang_args --glslang "${ENGINE_GLSLANG_VALIDATOR}")
endif()
add_custom_command(
	OUTPUT "${ENGINE_EMBEDDED_SHADERS_HPP}"
	COMMAND "${Python3_EXECUTABLE}" -B "${PROJECT_SOURCE_DIR}/tools/embed_shaders.py"
		--shader-dir "${CMAKE_CURRENT_SOURCE_DIR}/shaders"
		--output "${ENGINE_EMBEDDED_SHADERS_HPP}"
		${_embed_glslang_args}
	DEPENDS ${ENGINE_CLIENT_SHADER_FILES} "${PROJECT_SOURCE_DIR}/tools/embed_shaders.py"
	VERBATIM
)
target_sources(engine_client PRIVATE "${ENGINE_EMBEDDED_SHADERS_HPP}")
target_include_directories(engine_client PRIVATE "${ENGINE_EMBEDDED_SHADERS_DIR}")
target_sources(engine_client PUBLIC
	FILE_SET HEADERS
	BASE_DIRS include
	FILES
		include/client/client.hpp
		include/engine/client/frame_graph.hpp
		include/engine/client/brightmap.hpp
		include/engine/client/interpolation.hpp
		include/engine/client/particles.hpp
		include/engine/client/postfx_presets.hpp
		include/engine/client/weather_presets.hpp
		include/engine/client/font_hq.hpp
		include/engine/client/mod_store_state.hpp
		include/engine/client/visual_registry.hpp
		include/engine/client/error_assets.hpp
		include/engine/client/pixel_aa.hpp
		include/engine/client/hd2d_post.hpp
		include/engine/client/sprite_shadow.hpp
		include/engine/client/shader_library.hpp
		include/engine/client/platform.hpp
		include/engine/client/audio.hpp
		include/engine/client/ui.hpp
		include/engine/client/ui_markdown.hpp
		include/engine/client/ui_texture_bank.hpp
		include/engine/client/ui_document.hpp
		include/engine/client/notification_center.hpp
		include/engine/client/ui_backend.hpp
		include/engine/client/feedback_world.hpp
		include/engine/client/crash_share.hpp
		include/engine/client/dev_inspector.hpp
		include/engine/client/dev_console.hpp
		include/engine/client/editor_workspace.hpp
		include/engine/client/mod_menu.hpp
		include/engine/client/mod_menu_input.hpp
		include/engine/client/mod_menu_view.hpp
		include/engine/client/mod_storage.hpp
		include/engine/client/mod_preferences.hpp
)
target_link_libraries(engine_client
	PUBLIC
		engine::rhi
		engine::sim
		engine::base
	PRIVATE
		engine::platform_host
		engine::warnings
		engine::paths
		engine::platform
		tomlplusplus::tomlplusplus
		md4c::client
		ankerl::unordered_dense
		PkgConfig::ENGINE_HARFBUZZ
		PkgConfig::ENGINE_FREETYPE
)
target_include_directories(engine_client SYSTEM PRIVATE ${ENGINE_MINIAUDIO_INCLUDE_DIR})
if(TARGET PkgConfig::ENGINE_MINIAUDIO)
	target_link_libraries(engine_client PRIVATE PkgConfig::ENGINE_MINIAUDIO)
else()
	target_sources(engine_client PRIVATE src/audio/miniaudio.c)
	target_link_libraries(engine_client PRIVATE ${CMAKE_DL_LIBS})
endif()
find_path(ENGINE_VORBIS_ADAPTER miniaudio_libvorbis.h HINTS ${ENGINE_MINIAUDIO_INCLUDE_DIR} PATH_SUFFIXES extras)
find_path(ENGINE_OPUS_ADAPTER miniaudio_libopus.h HINTS ${ENGINE_MINIAUDIO_INCLUDE_DIR} PATH_SUFFIXES extras)
if(ENGINE_VORBISFILE_FOUND AND ENGINE_VORBIS_ADAPTER)
	target_include_directories(engine_client SYSTEM PRIVATE ${ENGINE_VORBIS_ADAPTER})
	target_link_libraries(engine_client PRIVATE PkgConfig::ENGINE_VORBISFILE)
	target_compile_definitions(engine_client PRIVATE ENGINE_HAS_LIBVORBIS=1)
endif()
if(ENGINE_OPUSFILE_FOUND AND ENGINE_OPUS_ADAPTER)
	target_include_directories(engine_client SYSTEM PRIVATE ${ENGINE_OPUS_ADAPTER})
	target_link_libraries(engine_client PRIVATE PkgConfig::ENGINE_OPUSFILE)
	target_compile_definitions(engine_client PRIVATE ENGINE_HAS_LIBOPUS=1)
endif()
if(TARGET engine::slang)
	target_link_libraries(engine_client PUBLIC engine::slang)
	target_compile_definitions(engine_client PUBLIC ENGINE_HAS_SLANG=1)
endif()

option(OPENBOF_ENABLE_NEXTGEN_FX "Enable optional next-gen FX leaf library (advanced_render, vsm, fluid_sim, cloth_sim, gi_volumetrics, lightmaps, shadow_atlas, sky_light)" OFF)
if(OPENBOF_ENABLE_NEXTGEN_FX)
	add_library(engine_client_fx STATIC
		src/render/shadow_atlas.cpp
		src/render/gi_volumetrics.cpp
		src/render/vsm.cpp
		src/render/sky_light.cpp
		src/render/lightmaps.cpp
		src/render/fluid_sim.cpp
		src/anim/cloth_sim.cpp
	)
	add_library(engine::client_fx ALIAS engine_client_fx)
	target_compile_features(engine_client_fx PUBLIC cxx_std_23)
	target_sources(engine_client_fx PUBLIC
		FILE_SET HEADERS
		BASE_DIRS include
		FILES
			include/engine/client/shadow_atlas.hpp
			include/engine/client/gi_volumetrics.hpp
			include/engine/client/vsm.hpp
			include/engine/client/sky_light.hpp
			include/engine/client/lightmaps.hpp
			include/engine/client/fluid_sim.hpp
			include/engine/client/cloth_sim.hpp
	)
	target_link_libraries(engine_client_fx
		PUBLIC
			engine::client
		PRIVATE
			engine::warnings
	)
	target_compile_definitions(engine_client_fx PUBLIC ENGINE_HAS_NEXTGEN_FX=1)
	if(TARGET engine::slang)
		target_sources(engine_client_fx PRIVATE
			src/render/advanced_render.cpp
			src/render/advanced_render_gi.cpp
			src/render/advanced_render_pipeline.cpp
		)
		target_sources(engine_client_fx PUBLIC
			FILE_SET HEADERS
			BASE_DIRS include
			FILES
				include/engine/client/advanced_render.hpp
		)
		target_link_libraries(engine_client_fx PUBLIC engine::slang)
	endif()
endif()
if(ENGINE_SDL3_FOUND)
	target_link_libraries(engine_client PRIVATE PkgConfig::ENGINE_SDL3)
	target_compile_definitions(engine_client PRIVATE ENGINE_HAS_SDL3=1)
endif()
option(OPENBOF_ENABLE_RMLUI "Enable optional RmlUi 6.x UI backend" OFF)
if(OPENBOF_ENABLE_RMLUI)
	include(${PROJECT_SOURCE_DIR}/cmake/rmlui.cmake)
	if(TARGET RmlUi::Core)
		target_link_libraries(engine_client PRIVATE RmlUi::Core)
		target_compile_definitions(engine_client PUBLIC ENGINE_HAS_RMLUI=1)
	endif()
endif()

if(ENGINE_PCH AND NOT CMAKE_DISABLE_PRECOMPILE_HEADERS AND NOT CMAKE_CXX_CLANG_TIDY)
	target_precompile_headers(engine_client PRIVATE
		<entt/entity/registry.hpp>
		<algorithm>
		<array>
		<cstdint>
		<memory>
		<optional>
		<span>
		<string>
		<string_view>
		<vector>
	)
endif()

if(BUILD_TESTING)
	add_executable(engine_client_tests
		tests/audio_test.cpp
	)
	target_link_libraries(engine_client_tests PRIVATE engine::client engine::test_main engine::warnings)
	if(ENGINE_PCH AND NOT CMAKE_DISABLE_PRECOMPILE_HEADERS AND NOT CMAKE_CXX_CLANG_TIDY)
		# Static library uses -fPIC while test executable uses -fPIE, so GCC cannot REUSE_FROM engine_client.
		target_precompile_headers(engine_client_tests PRIVATE
			<entt/entity/registry.hpp>
			<algorithm>
			<array>
			<cstdint>
			<memory>
			<optional>
			<span>
			<string>
			<string_view>
			<vector>
		)
	endif()
	set(client_test_names brightmap interpolation presets font_hq mod_store_state visual_registry error_assets pixel_aa hd2d_post sprite_shadow shader_library ui ui_markdown ui_texture_bank ui_document ui_backend crash_share dev_tools editor_workspace platform mod_menu mod_menu_input mod_menu_view mod_storage mod_preferences)
	if(TARGET engine::slang)
		target_sources(engine_client_tests PRIVATE ${PROJECT_SOURCE_DIR}/engine/rhi/tests/frame_graph_test.cpp)
	endif()
	foreach(name IN LISTS client_test_names)
		target_sources(engine_client_tests PRIVATE tests/${name}_test.cpp)
	endforeach()
	add_test(NAME engine_client_tests COMMAND engine_client_tests)
	set_tests_properties(engine_client_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")
	if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
		set_tests_properties(engine_client_tests PROPERTIES
			ENVIRONMENT "XDG_DATA_HOME=${CMAKE_CURRENT_BINARY_DIR}/preferences")
	endif()
	if(ENGINE_SDL3_FOUND)
		target_link_libraries(engine_client_tests PRIVATE PkgConfig::ENGINE_SDL3)
		target_compile_definitions(engine_client_tests PRIVATE ENGINE_HAS_SDL3=1)
	endif()

	# Single shared operator-new allocation counter binary for all client alloc tests.
	add_executable(engine_client_alloc_tests
		tests/zero_frame_alloc_test.cpp
		tests/mod_menu_cache_test.cpp
		tests/particles_test.cpp
		tests/feedback_world_test.cpp
		tests/notification_center_test.cpp
		${PROJECT_SOURCE_DIR}/tests/fixtures/allocation_counter.cpp
	)
	target_link_libraries(engine_client_alloc_tests PRIVATE engine::client engine::sim engine::base engine::test_main engine::warnings)
	add_test(NAME engine_client_alloc_tests COMMAND engine_client_alloc_tests)
	set_tests_properties(engine_client_alloc_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")

	if(OPENBOF_ENABLE_NEXTGEN_FX)
		add_executable(engine_client_fx_tests
			tests/shadow_atlas_test.cpp
			tests/gi_volumetrics_test.cpp
			tests/vsm_test.cpp
			tests/sky_light_test.cpp
			tests/lightmaps_test.cpp
			tests/fluid_sim_test.cpp
			tests/cloth_sim_test.cpp
			${PROJECT_SOURCE_DIR}/tests/fixtures/allocation_counter.cpp
		)
		if(TARGET engine::slang)
			target_sources(engine_client_fx_tests PRIVATE tests/advanced_render_test.cpp)
		endif()
		target_link_libraries(engine_client_fx_tests PRIVATE engine::client_fx engine::test_main engine::warnings)
		add_test(NAME engine_client_fx_tests COMMAND engine_client_fx_tests)
		set_tests_properties(engine_client_fx_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")
	endif()
endif()
include(cmake/lighting_gi.cmake)
include(cmake/batching.cmake)
include(cmake/vfx_fluids.cmake)
include(cmake/anim_cloth_face.cmake)
include(cmake/nextgen_pipeline.cmake)
include(cmake/display_layout.cmake)
