set(_engine_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")
set(_platform_staged_inc "${CMAKE_CURRENT_BINARY_DIR}/staged_include")

openbof_library(engine_platform_host
	ALIAS engine::platform_host
	HEADER_BASE "${_engine_root}"
	SOURCES
		sdl/window.cpp
		sdl/input_controller.cpp
		sdl/audio_device.cpp
		watch/file_watcher.cpp
	HEADERS
		platform.hpp
		memory/memory.hpp
		sdl/window.hpp
		sdl/input_controller.hpp
		sdl/audio_device.hpp
		watch/file_watcher.hpp
	PUBLIC_LIBS
		engine::core
		ankerl::unordered_dense
	PRIVATE_LIBS
		tomlplusplus::tomlplusplus
)

set(_platform_staged_files)
foreach(_pair IN ITEMS
	"engine/platform/window.hpp;engine/platform/sdl/window.hpp"
	"engine/platform/input_controller.hpp;engine/platform/sdl/input_controller.hpp"
	"engine/platform/audio_device.hpp;engine/platform/sdl/audio_device.hpp"
	"engine/platform/file_watcher.hpp;engine/platform/watch/file_watcher.hpp"
	"platform/platform.hpp;engine/platform/platform.hpp"
	"platform/window.hpp;engine/platform/sdl/window.hpp"
	"platform/input_controller.hpp;engine/platform/sdl/input_controller.hpp"
	"platform/audio_device.hpp;engine/platform/sdl/audio_device.hpp"
	"platform/file_watcher.hpp;engine/platform/watch/file_watcher.hpp"
)
	string(REPLACE ";" ";" _parts "${_pair}")
	list(GET _parts 0 _legacy)
	list(GET _parts 1 _actual)
	set(_shim "${_platform_staged_inc}/${_legacy}")
	set(_content "#pragma once\n#include <${_actual}>\n")
	if(EXISTS "${_shim}")
		file(READ "${_shim}" _existing)
	else()
		set(_existing "")
	endif()
	if(NOT _existing STREQUAL _content)
		file(WRITE "${_shim}" "${_content}")
	endif()
	list(APPEND _platform_staged_files "${_shim}")
endforeach()
target_sources(engine_platform_host PUBLIC
	FILE_SET staged_headers
	TYPE HEADERS
	BASE_DIRS "${_platform_staged_inc}"
	FILES ${_platform_staged_files}
)

if(ENGINE_SDL3_FOUND)
	target_link_libraries(engine_platform_host PRIVATE PkgConfig::ENGINE_SDL3)
	target_compile_definitions(engine_platform_host PRIVATE ENGINE_HAS_SDL3=1)
endif()

if(BUILD_TESTING)
	openbof_test(engine_platform_host_tests
		SOURCES tests/platform_host_test.cpp
		LIBS engine::platform_host
	)
endif()
