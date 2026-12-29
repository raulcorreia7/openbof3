option(ENGINE_BUILD_PLATFORM "Build the host/platform filesystem adapters" ON)

set(_engine_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")

# 1. Low-level headless OS HAL (layer_base, below engine_core).
set(_platform_os_sources dynlib.cpp paths.cpp process.cpp)
if(EMSCRIPTEN)
	list(APPEND _platform_os_sources
		stub/clock.cpp
		emscripten/dynlib.cpp
		stub/hardware_caps.cpp
		stub/paths.cpp
		stub/process.cpp
		stub/system_fonts.cpp
		stub/udp_socket.cpp
		emscripten/vm.cpp
	)
elseif(WIN32)
	list(APPEND _platform_os_sources
		win32/clock.cpp
		win32/dynlib.cpp
		win32/hardware_caps.cpp
		win32/paths.cpp
		win32/process.cpp
		win32/system_fonts.cpp
		win32/udp_socket.cpp
		win32/vm.cpp
	)
elseif(APPLE)
	list(APPEND _platform_os_sources
		posix/clock.cpp
		posix/dynlib.cpp
		macos/dynlib.cpp
		macos/hardware_caps.cpp
		macos/paths.cpp
		posix/process.cpp
		macos/system_fonts.cpp
		posix/udp_socket.cpp
		posix/vm.cpp
	)
elseif(ANDROID)
	list(APPEND _platform_os_sources
		posix/clock.cpp
		posix/dynlib.cpp
		posix/dynlib_probe.cpp
		posix/hardware_caps.cpp
		android/paths.cpp
		posix/process.cpp
		posix/system_fonts.cpp
		posix/udp_socket.cpp
		posix/vm.cpp
	)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
	list(APPEND _platform_os_sources
		linux/clock.cpp
		posix/dynlib.cpp
		linux/dynlib.cpp
		posix/hardware_caps.cpp
		posix/paths.cpp
		linux/paths.cpp
		posix/process.cpp
		posix/system_fonts.cpp
		posix/udp_socket.cpp
		posix/vm.cpp
	)
elseif(UNIX)
	list(APPEND _platform_os_sources
		posix/clock.cpp
		posix/dynlib.cpp
		posix/dynlib_probe.cpp
		posix/hardware_caps.cpp
		posix/paths.cpp
		posix/exe_dir.cpp
		posix/process.cpp
		posix/system_fonts.cpp
		posix/udp_socket.cpp
		posix/vm.cpp
	)
else()
	list(APPEND _platform_os_sources
		stub/clock.cpp
		stub/dynlib.cpp
		stub/hardware_caps.cpp
		stub/paths.cpp
		stub/process.cpp
		stub/system_fonts.cpp
		stub/udp_socket.cpp
		stub/vm.cpp
	)
endif()

engine_library(engine_platform_os
	ALIAS engine::platform_os
	HEADER_BASE "${_engine_root}"
	SOURCES ${_platform_os_sources}
	HEADERS
		dynlib.hpp
		os.hpp
		paths.hpp
		process.hpp
		system_fonts.hpp
		udp_socket.hpp
		vm.hpp
	PUBLIC_LIBS
		engine::primitives
		engine::scalars
		engine::raii
	PRIVATE_LIBS
		engine::paths
		${CMAKE_DL_LIBS}
)
if(WIN32)
	target_link_libraries(engine_platform_os PRIVATE ws2_32)
endif()
if(TARGET engine_core)
	target_link_libraries(engine_core PRIVATE engine::platform_os)
endif()
if(TARGET engine_core_tests)
	target_link_libraries(engine_core_tests PRIVATE engine::platform_os)
endif()

# 2. Host filesystem, ISO, and ZIP file mount adapters (layer_base, restricted to hosts/client/sdk/adapters).
if(ENGINE_BUILD_PLATFORM)
	if(WIN32)
		set(_platform_fs_os_sources win32/fs.cpp win32/fs_files.cpp)
	elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT ANDROID)
		set(_platform_fs_os_sources posix/fs.cpp linux/fs_openat.cpp)
	else()
		set(_platform_fs_os_sources posix/fs.cpp posix/fs_openat.cpp)
	endif()
	engine_library(engine_platform
		ALIAS engine::platform
		HEADER_BASE "${_engine_root}"
		SOURCES
			fs/directory_mount.cpp
			fs/files.cpp
			fs/source_mount.cpp
			fs/writable_directory.cpp
			iso/mount.cpp
			${_platform_fs_os_sources}
		HEADERS
			fs/directory_mount.hpp
			fs/files.hpp
			fs/source_mount.hpp
			fs/writable_directory.hpp
			iso/mount.hpp
		PUBLIC_LIBS
			engine::io
			engine::platform_os
		PRIVATE_LIBS
			engine::paths
	)
	if(TARGET engine::archive)
		target_sources(engine_platform
			PRIVATE zip/file_mount.cpp
			PUBLIC
				FILE_SET HEADERS
				BASE_DIRS "${_engine_root}"
				FILES zip/file_mount.hpp
		)
		target_compile_definitions(engine_platform PRIVATE ENGINE_PLATFORM_HAS_ZIP=1)
		target_link_libraries(engine_platform PUBLIC engine::archive)
	endif()
endif()

# 3. Presentation/client host adapters: SDL3 window/audio, file watcher, PNG output (layer_devices).
if(ENGINE_BUILD_CLIENT)
	if(EMSCRIPTEN)
		set(_platform_watch_os_source emscripten/file_watcher.cpp)
	elseif(WIN32)
		set(_platform_watch_os_source win32/file_watcher.cpp)
	elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT ANDROID)
		set(_platform_watch_os_source linux/file_watcher.cpp)
	elseif(UNIX)
		set(_platform_watch_os_source posix/file_watcher.cpp)
	else()
		set(_platform_watch_os_source stub/file_watcher.cpp)
	endif()
	engine_library(engine_platform_host
		ALIAS engine::platform_host
		HEADER_BASE "${_engine_root}"
		SOURCES
			image_io.cpp
			sdl/window.cpp
			sdl/audio_device.cpp
			watch/file_watcher_common.cpp
			${_platform_watch_os_source}
		HEADERS
			image_io.hpp
			platform.hpp
			sdl/window.hpp
			sdl/audio_device.hpp
			watch/file_watcher.hpp
		PUBLIC_LIBS
			engine::core
			engine::platform_os
		PRIVATE_LIBS
			ankerl::unordered_dense
	)

	if(ENGINE_SDL3_FOUND)
		target_link_libraries(engine_platform_host PRIVATE PkgConfig::ENGINE_SDL3)
		target_compile_definitions(engine_platform_host PRIVATE ENGINE_HAS_SDL3=1)
	endif()
endif()

if(BUILD_TESTING AND TARGET engine::test_main AND TARGET engine::platform)
	find_package(Threads REQUIRED)
	if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
		engine_test(engine_platform_faults_tests
			TEST_NAME platform_faults
			SOURCES tests/faults.cpp
			LIBS engine::platform
		)
		target_link_options(engine_platform_faults_tests PRIVATE "LINKER:--wrap=readdir,--wrap=fstatat,--wrap=fsync")
	endif()

	if(TARGET engine::core)
		engine_test(engine_platform_tests
			SOURCES
				tests/fs_mounts_test.cpp
			LIBS engine::platform engine::core engine::paths Threads::Threads
		)
		if(TARGET engine::archive)
			target_sources(engine_platform_tests PRIVATE tests/zip_mount.cpp)
			target_link_libraries(engine_platform_tests PRIVATE ZLIB::ZLIB)
		endif()
	endif()
endif()

if(BUILD_TESTING AND TARGET engine::test_main AND TARGET engine::platform_host)
	engine_test(engine_platform_host_tests
		SOURCES tests/platform_host_test.cpp
		LIBS engine::platform_host
	)
	if(ENGINE_SDL3_FOUND)
		target_link_libraries(engine_platform_host_tests PRIVATE PkgConfig::ENGINE_SDL3)
		target_compile_definitions(engine_platform_host_tests PRIVATE ENGINE_HAS_SDL3=1)
	endif()
endif()
