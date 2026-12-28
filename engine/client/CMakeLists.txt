set(_engine_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")

set(_client_core_headers
	audio/audio.hpp
	editor/platform.hpp
	render/display_layout.hpp
	render/facial_anim.hpp
	render/frame_graph.hpp
	render/hd2d_post.hpp
	render/interpolation.hpp
	render/presentation.hpp
	render/shader_library.hpp
	render/visual_fx.hpp
	render/weather_particles.hpp
	settings/registry.hpp
	settings/settings.hpp
	ui/menu_registry.hpp
	ui/mod_gui_renderer.hpp
	ui/overlay_stack.hpp
	ui/rml_backend.hpp
	ui/ui.hpp
	updater/updater.hpp
)

engine_library(engine_client
	ALIAS engine::client
	HEADER_BASE "${_engine_root}"
	SOURCES
		render/frame_graph.cpp
		render/tonemap.cpp
		render/interpolation.cpp
		render/hd2d_post.cpp
		render/shader_library.cpp
		render/display_layout.cpp
		render/facial_anim.cpp
		render/visual_fx.cpp
		render/weather_particles.cpp
		settings/registry.cpp
		settings/toml_io.cpp
		editor/platform.cpp
		editor/input_map.cpp
		audio/audio.cpp
		audio/mix.cpp
		audio/reverb.cpp
		audio/decode.cpp
		audio/sdl_stream.cpp
		audio/simd.cpp
		ui/menu_registry.cpp
		ui/mod_gui_renderer.cpp
		ui/overlay_stack.cpp
		ui/rml_backend.cpp
		ui/ui.cpp
		ui/text_shaper.cpp
		ui/text_bidi.cpp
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
		tomlplusplus::tomlplusplus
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
	file(GLOB ENGINE_CLIENT_SLANG_FILES CONFIGURE_DEPENDS
		"${CMAKE_CURRENT_SOURCE_DIR}/shaders/slang/*.slang"
	)
	set(ENGINE_SLANG_SPV_DIR "${CMAKE_CURRENT_BINARY_DIR}/slang-spv")
	set(ENGINE_SLANG_STAMP "${ENGINE_SLANG_SPV_DIR}/slang_shaders.stamp")
	add_custom_command(
		OUTPUT "${ENGINE_SLANG_STAMP}"
		COMMAND "${Python3_EXECUTABLE}" -B "${PROJECT_SOURCE_DIR}/tools/compile_slang.py"
			--shader-dir "${CMAKE_CURRENT_SOURCE_DIR}/shaders/slang"
			--out "${ENGINE_SLANG_SPV_DIR}"
			--slangc "${SLANGC_EXECUTABLE}"
			--stamp "${ENGINE_SLANG_STAMP}"
		DEPENDS ${ENGINE_CLIENT_SLANG_FILES} "${PROJECT_SOURCE_DIR}/tools/compile_slang.py"
		COMMENT "Compiling and validating Slang 2026 shaders"
		VERBATIM
	)
	add_custom_target(slang_shaders DEPENDS "${ENGINE_SLANG_STAMP}")
endif()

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

_stage_client_compat_headers(engine_client ${_client_core_headers})

target_sources(engine_client PRIVATE audio/miniaudio.c)
target_link_libraries(engine_client PRIVATE miniaudio::miniaudio)
set_source_files_properties(audio/miniaudio.c PROPERTIES
	LANGUAGE C
	COMPILE_OPTIONS "$<IF:$<C_COMPILER_ID:MSVC>,/W0,-w>"
)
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

if(ENGINE_SDL3_FOUND)
	target_link_libraries(engine_client PRIVATE PkgConfig::ENGINE_SDL3)
	target_compile_definitions(engine_client PRIVATE ENGINE_HAS_SDL3=1)
endif()

if(TARGET RmlUi::Core)
	target_link_libraries(engine_client PRIVATE RmlUi::Core)
	target_compile_definitions(engine_client PRIVATE ENGINE_HAS_RMLUI=1)
endif()

if(ENGINE_PCH AND NOT CMAKE_DISABLE_PRECOMPILE_HEADERS AND NOT CMAKE_CXX_CLANG_TIDY)
	target_precompile_headers(engine_client PRIVATE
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
	set(client_test_names interpolation shader_library ui platform display_layout settings menu_registry visual_fx updater)
	if(TARGET RmlUi::Core)
		list(APPEND client_test_names rml_backend)
	endif()
	if(TARGET engine::slang)
		list(APPEND _client_test_sources
			${PROJECT_SOURCE_DIR}/engine/rhi/tests/frame_graph_test.cpp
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
	if(ENGINE_PCH AND NOT CMAKE_DISABLE_PRECOMPILE_HEADERS AND NOT CMAKE_CXX_CLANG_TIDY)
		target_precompile_headers(engine_client_tests PRIVATE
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
		${PROJECT_SOURCE_DIR}/tests/fixtures/allocation_counter.cpp
	)
	engine_test(engine_client_alloc_tests
		SOURCES ${_alloc_test_sources}
		LIBS engine::client engine::sim engine::core
	)
endif()
