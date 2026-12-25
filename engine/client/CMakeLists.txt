set(_engine_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")

set(_client_core_headers
	audio/audio.hpp
	editor/crash_share.hpp
	editor/dev_console.hpp
	editor/dev_inspector.hpp
	editor/editor_workspace.hpp
	editor/platform.hpp
	render/anim_graph.hpp
	render/brightmap.hpp
	render/display_layout.hpp
	render/draw_batcher.hpp
	render/error_assets.hpp
	render/facial_anim.hpp
	render/frame_graph.hpp
	render/gpu_particles.hpp
	render/hd2d_post.hpp
	render/interpolation.hpp
	render/material_maps.hpp
	render/nextgen_pipeline.hpp
	render/particles.hpp
	render/pixel_aa.hpp
	render/postfx_presets.hpp
	render/presentation.hpp
	render/shader_library.hpp
	render/skeletal_rig.hpp
	render/sprite_shadow.hpp
	render/visual_registry.hpp
	render/weather_presets.hpp
	ui/camera_shake.hpp
	ui/feedback_world.hpp
	ui/font_hq.hpp
	ui/mod_menu.hpp
	ui/mod_menu_input.hpp
	ui/mod_menu_view.hpp
	ui/mod_preferences.hpp
	ui/mod_storage.hpp
	ui/mod_store_state.hpp
	ui/notification_center.hpp
	ui/ui.hpp
	ui/ui_backend.hpp
	ui/ui_document.hpp
	ui/ui_markdown.hpp
	ui/ui_texture_bank.hpp
)

openbof_library(engine_client
	ALIAS engine::client
	HEADER_BASE "${_engine_root}"
	SOURCES
		render/frame_graph.cpp
		render/tonemap.cpp
		render/brightmap.cpp
		render/interpolation.cpp
		render/particles.cpp
		render/postfx_presets.cpp
		render/weather_presets.cpp
		render/visual_registry.cpp
		render/error_assets.cpp
		render/pixel_aa.cpp
		render/hd2d_post.cpp
		render/sprite_shadow.cpp
		render/shader_library.cpp
		render/material_maps.cpp
		render/draw_batcher.cpp
		render/display_layout.cpp
		render/gpu_particles.cpp
		render/nextgen_pipeline.cpp
		render/nextgen_pipeline_subsystems.cpp
		render/nextgen_pipeline_graph.cpp
		render/skeletal_rig.cpp
		render/skeletal_rig_gltf.cpp
		render/anim_graph.cpp
		render/facial_anim.cpp
		editor/platform.cpp
		editor/input_map.cpp
		editor/crash_share.cpp
		editor/dev_inspector.cpp
		editor/dev_inspector_view.cpp
		editor/dev_console.cpp
		editor/dev_console_view.cpp
		editor/editor_workspace.cpp
		editor/editor_panels.cpp
		editor/editor_gizmos.cpp
		audio/audio.cpp
		audio/audio_mix.cpp
		audio/audio_reverb.cpp
		audio/decode.cpp
		audio/sdl_stream.cpp
		audio/audio_simd.cpp
		ui/ui.cpp
		ui/ui_markdown.cpp
		ui/ui_markdown_entities.cpp
		ui/ui_markdown_layout.cpp
		ui/ui_markdown_parse.cpp
		ui/ui_texture_bank.cpp
		ui/ui_document.cpp
		ui/ui_data_store.cpp
		ui/ui_document_toml.cpp
		ui/ui_document_rml.cpp
		ui/notification_center.cpp
		ui/ui_backend.cpp
		ui/rmlui_backend.cpp
		ui/feedback_world.cpp
		ui/camera_shake.cpp
		ui/text_shaper.cpp
		ui/text_bidi.cpp
		ui/font_hq.cpp
		ui/mod_menu.cpp
		ui/mod_menu_model.cpp
		ui/mod_menu_edit.cpp
		ui/mod_menu_input.cpp
		ui/mod_menu_view.cpp
		ui/mod_menu_view_draw.cpp
		ui/mod_menu_view_rows.cpp
		ui/mod_menu_view_metrics.cpp
		ui/mod_menu_view_text.cpp
		ui/mod_storage.cpp
		ui/mod_preferences.cpp
		ui/mod_store_state.cpp
	HEADERS
		client.hpp
		${_client_core_headers}
	PUBLIC_LIBS
		engine::rhi
		engine::sim
		engine::core
		engine::platform_host
	PRIVATE_LIBS
		engine::paths
		engine::platform
		cgltf::cgltf
		tomlplusplus::tomlplusplus
		md4c::client
		ankerl::unordered_dense
		PkgConfig::ENGINE_HARFBUZZ
		PkgConfig::ENGINE_FREETYPE
)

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
set(_client_staged_inc "${CMAKE_CURRENT_BINARY_DIR}/staged_include")

function(_stage_client_compat_headers _target)
	set(_staged_files)
	foreach(_rel IN LISTS ARGN)
		get_filename_component(_name "${_rel}" NAME)
		set(_shim "${_client_staged_inc}/engine/client/${_name}")
		set(_content "#pragma once\n#include <engine/client/${_rel}>\n")
		if(EXISTS "${_shim}")
			file(READ "${_shim}" _existing)
		else()
			set(_existing "")
		endif()
		if(NOT _existing STREQUAL _content)
			file(WRITE "${_shim}" "${_content}")
		endif()
		list(APPEND _staged_files "${_shim}")
	endforeach()
	target_sources(${_target} PUBLIC
		FILE_SET staged_headers
		TYPE HEADERS
		BASE_DIRS "${_client_staged_inc}"
		FILES ${_staged_files}
	)
endfunction()

set(_client_umbrella_shim "${_client_staged_inc}/client/client.hpp")
set(_client_umbrella_content "#pragma once\n#include <engine/client/client.hpp>\n")
if(EXISTS "${_client_umbrella_shim}")
	file(READ "${_client_umbrella_shim}" _existing_umbrella)
else()
	set(_existing_umbrella "")
endif()
if(NOT _existing_umbrella STREQUAL _client_umbrella_content)
	file(WRITE "${_client_umbrella_shim}" "${_client_umbrella_content}")
endif()

target_sources(engine_client PUBLIC
	FILE_SET staged_headers
	TYPE HEADERS
	BASE_DIRS "${_client_staged_inc}"
	FILES "${_client_umbrella_shim}"
)
_stage_client_compat_headers(engine_client ${_client_core_headers})

target_include_directories(engine_client SYSTEM PRIVATE ${ENGINE_MINIAUDIO_INCLUDE_DIR})
if(TARGET PkgConfig::ENGINE_MINIAUDIO)
	target_link_libraries(engine_client PRIVATE PkgConfig::ENGINE_MINIAUDIO)
else()
	target_sources(engine_client PRIVATE audio/miniaudio.c)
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
	target_sources(engine_client PRIVATE
		render/renderer.cpp
		render/renderer_draw.cpp
		render/renderer_glyph_atlas.cpp
		render/renderer_scene.cpp
		render/renderer_shaders.cpp
		render/renderer_shader_sources.cpp
		render/renderer_texture.cpp
		render/renderer_world_scene.cpp
	)
	target_sources(engine_client PUBLIC
		FILE_SET HEADERS
		BASE_DIRS "${_engine_root}"
		FILES render/renderer.hpp
	)
	_stage_client_compat_headers(engine_client render/renderer.hpp)
	target_link_libraries(engine_client PUBLIC engine::slang)
	target_compile_definitions(engine_client PUBLIC ENGINE_HAS_SLANG=1)
endif()

option(OPENBOF_ENABLE_NEXTGEN_FX "Enable optional next-gen FX leaf library (advanced_render, vsm, fluid_sim, cloth_sim, gi_volumetrics, lightmaps, shadow_atlas, sky_light)" OFF)
if(OPENBOF_ENABLE_NEXTGEN_FX)
	set(_client_fx_headers
		fx/shadow_atlas.hpp
		fx/gi_volumetrics.hpp
		fx/nextgen_fx_graph.hpp
		fx/vsm.hpp
		fx/sky_light.hpp
		fx/lightmaps.hpp
		fx/fluid_sim.hpp
		fx/cloth_sim.hpp
	)
	openbof_library(engine_client_fx
		ALIAS engine::client_fx
		HEADER_BASE "${_engine_root}"
		SOURCES
			fx/shadow_atlas.cpp
			fx/gi_volumetrics.cpp
			fx/nextgen_fx_graph.cpp
			fx/vsm.cpp
			fx/sky_light.cpp
			fx/lightmaps.cpp
			fx/fluid_sim.cpp
			fx/cloth_sim.cpp
		HEADERS ${_client_fx_headers}
		PUBLIC_LIBS engine::client
		PUBLIC_DEFS ENGINE_HAS_NEXTGEN_FX=1
	)
	_stage_client_compat_headers(engine_client_fx ${_client_fx_headers})
	if(TARGET engine::slang)
		target_sources(engine_client_fx PRIVATE
			fx/advanced_render.cpp
			fx/advanced_render_gi.cpp
			fx/advanced_render_pipeline.cpp
		)
		target_sources(engine_client_fx PUBLIC
			FILE_SET HEADERS
			BASE_DIRS "${_engine_root}"
			FILES fx/advanced_render.hpp
		)
		_stage_client_compat_headers(engine_client_fx fx/advanced_render.hpp)
		target_link_libraries(engine_client_fx PUBLIC engine::slang)
	endif()
endif()
if(ENGINE_SDL3_FOUND)
	target_link_libraries(engine_client PRIVATE PkgConfig::ENGINE_SDL3)
	target_compile_definitions(engine_client PRIVATE ENGINE_HAS_SDL3=1)
endif()
if(OPENBOF_ENABLE_RMLUI AND TARGET RmlUi::Core)
	target_link_libraries(engine_client PRIVATE RmlUi::Core)
	target_compile_definitions(engine_client PUBLIC ENGINE_HAS_RMLUI=1)
endif()

if(ENGINE_PCH AND NOT CMAKE_DISABLE_PRECOMPILE_HEADERS AND NOT CMAKE_CXX_CLANG_TIDY)
	target_precompile_headers(engine_client PRIVATE
		"$<$<COMPILE_LANGUAGE:CXX>:<entt/entity/registry.hpp$<ANGLE-R>>"
		"$<$<COMPILE_LANGUAGE:CXX>:<algorithm$<ANGLE-R>>"
		"$<$<COMPILE_LANGUAGE:CXX>:<array$<ANGLE-R>>"
		"$<$<COMPILE_LANGUAGE:CXX>:<cstdint$<ANGLE-R>>"
		"$<$<COMPILE_LANGUAGE:CXX>:<memory$<ANGLE-R>>"
		"$<$<COMPILE_LANGUAGE:CXX>:<optional$<ANGLE-R>>"
		"$<$<COMPILE_LANGUAGE:CXX>:<span$<ANGLE-R>>"
		"$<$<COMPILE_LANGUAGE:CXX>:<string$<ANGLE-R>>"
		"$<$<COMPILE_LANGUAGE:CXX>:<string_view$<ANGLE-R>>"
		"$<$<COMPILE_LANGUAGE:CXX>:<vector$<ANGLE-R>>"
	)
endif()

if(BUILD_TESTING)
	set(_client_test_sources tests/audio_test.cpp)
	set(client_test_names interpolation presets font_hq mod_store_state visual_registry error_assets pixel_aa shader_library ui ui_markdown ui_texture_bank ui_document ui_backend platform mod_menu mod_menu_view mod_preferences material_maps display_layout)
	if(TARGET engine::slang)
		list(APPEND _client_test_sources
			${PROJECT_SOURCE_DIR}/engine/rhi/tests/frame_graph_test.cpp
			tests/scene_quads_test.cpp
		)
	endif()
	foreach(name IN LISTS client_test_names)
		list(APPEND _client_test_sources tests/${name}_test.cpp)
	endforeach()

	openbof_test(engine_client_tests
		SOURCES ${_client_test_sources}
		LIBS engine::client
	)
	if(ENGINE_PCH AND NOT CMAKE_DISABLE_PRECOMPILE_HEADERS AND NOT CMAKE_CXX_CLANG_TIDY)
		target_precompile_headers(engine_client_tests PRIVATE
			"$<$<COMPILE_LANGUAGE:CXX>:<entt/entity/registry.hpp$<ANGLE-R>>"
			"$<$<COMPILE_LANGUAGE:CXX>:<algorithm$<ANGLE-R>>"
			"$<$<COMPILE_LANGUAGE:CXX>:<array$<ANGLE-R>>"
			"$<$<COMPILE_LANGUAGE:CXX>:<cstdint$<ANGLE-R>>"
			"$<$<COMPILE_LANGUAGE:CXX>:<memory$<ANGLE-R>>"
			"$<$<COMPILE_LANGUAGE:CXX>:<optional$<ANGLE-R>>"
			"$<$<COMPILE_LANGUAGE:CXX>:<span$<ANGLE-R>>"
			"$<$<COMPILE_LANGUAGE:CXX>:<string$<ANGLE-R>>"
			"$<$<COMPILE_LANGUAGE:CXX>:<string_view$<ANGLE-R>>"
			"$<$<COMPILE_LANGUAGE:CXX>:<vector$<ANGLE-R>>"
		)
	endif()
	if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
		set_tests_properties(engine_client_tests PROPERTIES
			ENVIRONMENT "XDG_DATA_HOME=${CMAKE_CURRENT_BINARY_DIR}/preferences")
	endif()
	if(ENGINE_SDL3_FOUND)
		target_link_libraries(engine_client_tests PRIVATE PkgConfig::ENGINE_SDL3)
		target_compile_definitions(engine_client_tests PRIVATE ENGINE_HAS_SDL3=1)
	endif()

	set(_alloc_test_sources
		tests/zero_frame_alloc_test.cpp
		tests/particles_test.cpp
		tests/feedback_world_test.cpp
		tests/notification_center_test.cpp
		tests/draw_batcher_test.cpp
		tests/camera_shake_test.cpp
		tests/nextgen_pipeline_test.cpp
		${PROJECT_SOURCE_DIR}/tests/fixtures/allocation_counter.cpp
	)
	set(_alloc_test_libs engine::client engine::sim engine::core)
	if(OPENBOF_ENABLE_NEXTGEN_FX)
		list(APPEND _alloc_test_sources tests/nextgen_fx_graph_test.cpp)
		list(APPEND _alloc_test_libs engine::client_fx)
	endif()
	openbof_test(engine_client_alloc_tests
		SOURCES ${_alloc_test_sources}
		LIBS ${_alloc_test_libs}
	)

	if(OPENBOF_ENABLE_NEXTGEN_FX)
		set(_fx_test_sources
			tests/fluid_sim_test.cpp
			${PROJECT_SOURCE_DIR}/tests/fixtures/allocation_counter.cpp
		)
		if(TARGET engine::slang)
			list(APPEND _fx_test_sources tests/advanced_render_test.cpp)
		endif()
		openbof_test(engine_client_fx_tests
			SOURCES ${_fx_test_sources}
			LIBS engine::client_fx
		)
	endif()
endif()
