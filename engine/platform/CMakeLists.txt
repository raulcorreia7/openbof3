set(_engine_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")
set(_platform_staged_inc "${CMAKE_CURRENT_BINARY_DIR}/staged_include")

if(WIN32)
	set(_platform_watch_os_source watch/file_watcher_win32.cpp)
	set(_platform_fonts_os_source system_fonts_win32.cpp)
	set(_platform_paths_os_source paths_win32.cpp)
else()
	set(_platform_watch_os_source watch/file_watcher_posix.cpp)
	set(_platform_fonts_os_source system_fonts_posix.cpp)
	set(_platform_paths_os_source paths_posix.cpp)
endif()

engine_library(engine_platform_host
	ALIAS engine::platform_host
	HEADER_BASE "${_engine_root}"
	SOURCES
		sdl/window.cpp
		sdl/audio_device.cpp
		watch/file_watcher_common.cpp
		${_platform_watch_os_source}
		${_platform_fonts_os_source}
		${_platform_paths_os_source}
	HEADERS
		paths.hpp
		platform.hpp
		system_fonts.hpp
		sdl/window.hpp
		sdl/audio_device.hpp
		watch/file_watcher.hpp
	PUBLIC_LIBS
		engine::core
		ankerl::unordered_dense
)

set(_platform_staged_files)
foreach(_pair IN ITEMS
	"engine/platform/window.hpp;engine/platform/sdl/window.hpp"
	"engine/platform/audio_device.hpp;engine/platform/sdl/audio_device.hpp"
	"engine/platform/file_watcher.hpp;engine/platform/watch/file_watcher.hpp"
	"platform/platform.hpp;engine/platform/platform.hpp"
	"platform/window.hpp;engine/platform/sdl/window.hpp"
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
	engine_test(engine_platform_host_tests
		SOURCES tests/platform_host_test.cpp
		LIBS engine::platform_host
	)
endif()
