set(_engine_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")

set(_client_core_headers
	audio/audio.hpp
	editor/platform.hpp
	render/display_layout.hpp
	render/frame_graph.hpp
	render/frame_pacer.hpp
	render/hd2d_post.hpp
	render/interpolation.hpp
	render/presentation.hpp
	render/shader_contracts.hpp
	render/shader_library.hpp
	render/vfx_validator.hpp
	render/visual_fx.hpp
	render/weather_particles.hpp
	render/world_lighting.hpp
	settings/preview_session.hpp
	settings/registry.hpp
	settings/settings.hpp
	ui/layout_craft.hpp
	ui/menu_registry.hpp
	ui/mod_gui_renderer.hpp
	ui/overlay_stack.hpp
	ui/overlay_host.hpp
	ui/ui_component_registry.hpp
	ui/ui_router.hpp
	ui/ui_screen_registry.hpp
	ui/ui_settings_controller.hpp
	ui/ui_viewmodel.hpp
	ui/ui.hpp
	ui/ui_assets.hpp
	updater/mod_store.hpp
	updater/mod_store_service.hpp
	updater/updater.hpp
)

engine_library(engine_client
	ALIAS engine::client
	HEADER_BASE "${_engine_root}"
	SOURCES
		render/frame_graph.cpp
		render/frame_pacer.cpp
		render/tonemap.cpp
		render/interpolation.cpp
		render/hd2d_post.cpp
		render/shader_library.cpp
		render/display_layout.cpp
		render/vfx_validator.cpp
		render/visual_fx_palettes.cpp
		render/visual_fx_motifs.cpp
		render/visual_fx_runtime.cpp
		render/weather_presets.cpp
		render/weather_spawners.cpp
		render/weather_particles.cpp
		render/world_lighting.cpp
		settings/preview_session.cpp
		settings/schema_catalog.cpp
		settings/value_codec.cpp
		settings/registry.cpp
		settings/toml_io.cpp
		editor/platform.cpp
		editor/input_map.cpp
		audio/audio.cpp
		audio/mix_voices.cpp
		audio/mix_bus.cpp
		audio/reverb.cpp
		audio/decode.cpp
		audio/sdl_stream.cpp
		audio/simd.cpp
		ui/layout_craft.cpp
		ui/menu_builder.cpp
		ui/menu_registry.cpp
		ui/menu_search.cpp
		ui/mod_gui_renderer.cpp
		ui/overlay_stack.cpp
		ui/overlay_quad_emit.cpp
		ui/overlay_rml_font.cpp
		ui/overlay_rml_render.cpp
		ui/overlay_rml_vfs.cpp
		ui/overlay_rml_widgets.cpp
		ui/overlay_host_rml.cpp
		ui/ui_component_registry.cpp
		ui/ui_router.cpp
		ui/ui_screen_registry.cpp
		ui/ui_settings_controller.cpp
		ui/ui_viewmodel.cpp
		ui/ui.cpp
		ui/ui_assets.cpp
		ui/text_shaper.cpp
		ui/text_bidi.cpp
		updater/mod_store.cpp
		updater/mod_store_service.cpp
		updater/release_parsers.cpp
		updater/update_verify.cpp
		updater/component_plan.cpp
		updater/updater.cpp
		updater/pending_update.cpp
	HEADERS
		${_client_core_headers}
	PUBLIC_LIBS
		engine::rhi
		engine::sim
		engine::core
		engine::platform_host
	PRIVATE_LIBS
		engine::paths
		engine::platform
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
	"${CMAKE_CURRENT_SOURCE_DIR}/shaders/*.comp"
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

# Optional Slang 2026 shader compilation and SPIR-V 1.3 / Vulkan 1.1 validation target.
# Auto-detected: never fails configure or breaks engine_client when slangc is absent.
set(_slangc_hints)
if(DEFINED ENV{HOME} AND NOT "$ENV{HOME}" STREQUAL "")
	list(APPEND _slangc_hints "$ENV{HOME}/.local/bin" "$ENV{HOME}/.local/share/mise/shims")
endif()
if(DEFINED ENV{USERPROFILE} AND NOT "$ENV{USERPROFILE}" STREQUAL "")
	list(APPEND _slangc_hints "$ENV{USERPROFILE}/.local/bin")
endif()
find_program(SLANGC_EXECUTABLE NAMES slangc HINTS ${_slangc_hints})
if(SLANGC_EXECUTABLE)
	find_program(SPIRV_OPT_EXECUTABLE NAMES spirv-opt)
	find_program(SPIRV_VAL_EXECUTABLE NAMES spirv-val)
	set(_slang_shader_dir "${CMAKE_CURRENT_SOURCE_DIR}/shaders/slang")
	file(GLOB ENGINE_CLIENT_SLANG_FILES CONFIGURE_DEPENDS
		"${_slang_shader_dir}/*.slang"
	)
	set(ENGINE_SLANG_SPV_DIR "${CMAKE_CURRENT_BINARY_DIR}/slang-spv")
	set(ENGINE_SLANG_WGSL_DIR "${CMAKE_CURRENT_BINARY_DIR}/slang-wgsl")
	set(_slang_spv_outputs)
	set(_slang_wgsl_outputs)
	foreach(_slang_src IN LISTS ENGINE_CLIENT_SLANG_FILES)
		get_filename_component(_slang_name "${_slang_src}" NAME)
		set(_slang_stage "")
		set(_slang_entry "main")
		if(_slang_name MATCHES "\\.vert\\.slang$")
			set(_slang_stage vertex)
		elseif(_slang_name MATCHES "\\.frag\\.slang$")
			set(_slang_stage fragment)
		elseif(_slang_name MATCHES "\\.comp\\.slang$")
			set(_slang_stage compute)
		elseif(_slang_name STREQUAL "shadow_map_pbr.slang")
			set(_slang_stage fragment)
			set(_slang_entry shadowMapPbrMain)
		else()
			continue()
		endif()
		string(REGEX REPLACE "\\.slang$" ".spv" _spv_name "${_slang_name}")
		set(_spv_out "${ENGINE_SLANG_SPV_DIR}/${_spv_name}")
		set(_slang_cmds
			COMMAND "${CMAKE_COMMAND}" -E make_directory "${ENGINE_SLANG_SPV_DIR}"
			COMMAND "${SLANGC_EXECUTABLE}"
				-std 2026 -profile spirv_1_3 -target spirv
				-emit-spirv-directly -fvk-use-entrypoint-name
				-entry "${_slang_entry}" -stage "${_slang_stage}"
				-I "${_slang_shader_dir}" "${_slang_src}" -o "${_spv_out}" -depfile "${_spv_out}.d"
		)
		if(SPIRV_OPT_EXECUTABLE)
			# Slang -O1 preserves valid Vulkan 1.1 SPIR-V vector OpSelect; apply full spirv-opt -O
			# with debug/nonsemantic stripping targeted explicitly at Vulkan 1.1.
			list(APPEND _slang_cmds
				COMMAND "${SPIRV_OPT_EXECUTABLE}"
					-O --strip-debug --strip-nonsemantic --target-env=vulkan1.1
					"${_spv_out}" -o "${_spv_out}"
			)
		endif()
		if(SPIRV_VAL_EXECUTABLE)
			list(APPEND _slang_cmds
				COMMAND "${SPIRV_VAL_EXECUTABLE}" --target-env vulkan1.1 "${_spv_out}"
			)
		endif()
		add_custom_command(
			OUTPUT "${_spv_out}"
			${_slang_cmds}
			DEPENDS "${_slang_src}"
			DEPFILE "${_spv_out}.d"
			COMMENT "Compiling Slang 2026 shader ${_slang_name} (Vulkan 1.1)"
			VERBATIM
		)
		list(APPEND _slang_spv_outputs "${_spv_out}")

		string(REGEX REPLACE "\\.slang$" ".wgsl" _wgsl_name "${_slang_name}")
		set(_wgsl_out "${ENGINE_SLANG_WGSL_DIR}/${_wgsl_name}")
		add_custom_command(
			OUTPUT "${_wgsl_out}"
			COMMAND "${CMAKE_COMMAND}" -E make_directory "${ENGINE_SLANG_WGSL_DIR}"
			COMMAND "${SLANGC_EXECUTABLE}"
				-std 2026 -target wgsl
				-entry "${_slang_entry}" -stage "${_slang_stage}"
				-I "${_slang_shader_dir}" "${_slang_src}" -o "${_wgsl_out}" -depfile "${_wgsl_out}.d"
			DEPENDS "${_slang_src}"
			DEPFILE "${_wgsl_out}.d"
			COMMENT "Compiling Slang 2026 shader ${_slang_name} (WGSL)"
			VERBATIM
		)
		list(APPEND _slang_wgsl_outputs "${_wgsl_out}")
	endforeach()
	add_custom_target(slang_wgsl_shaders DEPENDS ${_slang_wgsl_outputs})
	add_custom_target(slang_shaders DEPENDS ${_slang_spv_outputs} ${_slang_wgsl_outputs})
endif()

target_sources(engine_client PRIVATE audio/miniaudio.c)
target_link_libraries(engine_client PRIVATE miniaudio::miniaudio)
set_source_files_properties(audio/miniaudio.c PROPERTIES
	LANGUAGE C
	COMPILE_OPTIONS "$<IF:$<C_COMPILER_ID:MSVC>,/W0,-w>"
)
if(TARGET engine::slang)
	target_sources(engine_client PRIVATE
		render/renderer.cpp
		render/renderer_draw_targets.cpp
		render/renderer_draw_scene.cpp
		render/renderer_draw_post.cpp
		render/renderer_glyph_atlas.cpp
		render/renderer_scene_2d.cpp
		render/renderer_scene_hud.cpp
		render/renderer_shadow_quads.cpp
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
	target_link_libraries(engine_client PRIVATE engine::slang)
	target_compile_definitions(engine_client PUBLIC ENGINE_HAS_SLANG=1)
endif()

if(TARGET RmlUi::Core)
	target_link_libraries(engine_client PRIVATE RmlUi::Core)
	target_compile_definitions(engine_client PRIVATE ENGINE_HAS_RMLUI=1)
endif()

engine_enable_pch(engine_client)

if(BUILD_TESTING)
	set(_client_test_sources tests/audio_test.cpp)
	set(client_test_names presentation ui platform settings_menu updater)
	if(TARGET engine::slang)
		list(APPEND _client_test_sources
			tests/frame_graph_test.cpp
			tests/scene_quads_test.cpp
		)
	endif()
	foreach(name IN LISTS client_test_names)
		list(APPEND _client_test_sources tests/${name}_test.cpp)
	endforeach()

	engine_test(engine_client_tests
		SOURCES ${_client_test_sources}
		LIBS engine::client
	)
	engine_enable_pch(engine_client_tests)
	if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
		set_tests_properties(engine_client_tests PROPERTIES
			ENVIRONMENT "XDG_DATA_HOME=${CMAKE_CURRENT_BINARY_DIR}/preferences")
	endif()

	set(_alloc_test_sources
		tests/zero_frame_alloc_test.cpp
		${PROJECT_SOURCE_DIR}/tests/fixtures/allocation_counter.cpp
	)
	engine_test(engine_client_alloc_tests
		SOURCES ${_alloc_test_sources}
		LIBS engine::client engine::sim engine::core
	)
endif()
