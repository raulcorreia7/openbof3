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
	ui/ui.hpp
)

openbof_library(engine_client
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
		editor/platform.cpp
		editor/input_map.cpp
		audio/audio.cpp
		audio/audio_mix.cpp
		audio/audio_reverb.cpp
		audio/decode.cpp
		audio/sdl_stream.cpp
		audio/audio_simd.cpp
		ui/ui.cpp
		ui/text_shaper.cpp
		ui/text_bidi.cpp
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

if(ENGINE_SDL3_FOUND)
	target_link_libraries(engine_client PRIVATE PkgConfig::ENGINE_SDL3)
	target_compile_definitions(engine_client PRIVATE ENGINE_HAS_SDL3=1)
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
	set(client_test_names interpolation shader_library ui platform display_layout)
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
		${PROJECT_SOURCE_DIR}/tests/fixtures/allocation_counter.cpp
	)
	openbof_test(engine_client_alloc_tests
		SOURCES ${_alloc_test_sources}
		LIBS engine::client engine::sim engine::core
	)
endif()
