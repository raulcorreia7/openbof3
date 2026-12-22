cmake_minimum_required(VERSION 3.25)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
	project(OpenBOFFoundation LANGUAGES CXX)
endif()

option(FOUNDATION_BUILD_HOST "Build the host filesystem adapters" OFF)
option(FOUNDATION_ZIP "Build the archive reader over portable byte sources" OFF)

include("${CMAKE_CURRENT_LIST_DIR}/scalars.cmake")

add_library(foundation_paths INTERFACE)
add_library(foundation::paths ALIAS foundation_paths)
target_compile_features(foundation_paths INTERFACE cxx_std_23)
target_sources(foundation_paths INTERFACE
	FILE_SET HEADERS
	BASE_DIRS include
	FILES include/foundation/paths/utf8.hpp
)

add_library(foundation_base INTERFACE)
add_library(foundation::base ALIAS foundation_base)
target_compile_features(foundation_base INTERFACE cxx_std_23)
target_link_libraries(foundation_base INTERFACE foundation::scalars)
target_sources(foundation_base INTERFACE
	FILE_SET HEADERS
	BASE_DIRS include
	FILES
		include/foundation/base/bytes.hpp
		include/foundation/base/checked.hpp
		include/foundation/base/hash.hpp
		include/foundation/base/record.hpp
		include/foundation/base/strings.hpp
		include/foundation/base/types.hpp
)

set(foundation_io_sources
	src/io/path.cpp
	src/io/source.cpp
	src/io/name_table.cpp
	src/io/memory_mount.cpp
	src/io/vfs/aliases.cpp
	src/io/vfs/mount.cpp
	src/io/vfs/overlay.cpp
	src/io/vfs/text.cpp
	src/io/packages.cpp
	src/io/read_queue.cpp
	src/io/save_archive.cpp
)
add_library(foundation_io STATIC ${foundation_io_sources})
add_library(foundation::io ALIAS foundation_io)
target_sources(foundation_io PUBLIC
	FILE_SET HEADERS
	BASE_DIRS include
	FILES
		include/foundation/io/name_table.hpp
		include/foundation/io/packages.hpp
		include/foundation/io/path.hpp
		include/foundation/io/read_queue.hpp
		include/foundation/io/save_archive.hpp
		include/foundation/io/source.hpp
		include/foundation/io/vfs.hpp
		include/foundation/io/vfs/alias.hpp
		include/foundation/io/vfs/entry.hpp
		include/foundation/io/vfs/error.hpp
		include/foundation/io/vfs/mount.hpp
		include/foundation/io/vfs/overlay.hpp
		include/foundation/io/vfs/text.hpp
)
target_link_libraries(foundation_io PUBLIC foundation::base)

if(FOUNDATION_ZIP)
	find_package(ZLIB 1.2.9 REQUIRED)
	add_library(foundation_archive STATIC
		src/archive/zip_directory.cpp
		src/archive/zip_mount.cpp
	)
	add_library(foundation::archive ALIAS foundation_archive)
	target_sources(foundation_archive PUBLIC
		FILE_SET HEADERS
		BASE_DIRS include
		FILES include/foundation/archive/zip_mount.hpp
	)
	target_link_libraries(foundation_archive PUBLIC foundation::io PRIVATE ZLIB::ZLIB)
endif()

if(FOUNDATION_BUILD_HOST)
	if(WIN32)
		set(foundation_host_platform_source src/host/windows.cpp)
	else()
		set(foundation_host_platform_source src/host/posix.cpp)
	endif()
	add_library(foundation_host STATIC
		src/host/directory_mount.cpp
		src/host/files.cpp
		src/host/writable_directory.cpp
		${foundation_host_platform_source}
	)
	add_library(foundation::host ALIAS foundation_host)
	target_compile_features(foundation_host PUBLIC cxx_std_23)
	target_sources(foundation_host PUBLIC
		FILE_SET HEADERS
		BASE_DIRS include
		FILES
			include/foundation/host/directory_mount.hpp
			include/foundation/host/files.hpp
			include/foundation/host/writable_directory.hpp
	)
	target_link_libraries(foundation_host PUBLIC foundation::io PRIVATE foundation::paths)
	if(FOUNDATION_ZIP)
		target_sources(foundation_host
			PRIVATE
				src/host/zip_mount.cpp
			PUBLIC
				FILE_SET HEADERS
				BASE_DIRS include
				FILES
					include/foundation/host/zip_mount.hpp
		)
		target_link_libraries(foundation_host PUBLIC foundation::archive)
	endif()
endif()

# Hidden archive members retain their ELF binding in the headless executable.
foreach(library IN ITEMS foundation_io foundation_archive foundation_host)
	if(TARGET ${library})
		if(UNIX AND NOT APPLE AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
			target_compile_options(${library} PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
		endif()
		if(TARGET engine::warnings)
			target_link_libraries(${library} PRIVATE engine::warnings)
		endif()
	endif()
endforeach()

if(BUILD_TESTING AND TARGET engine::test_main AND TARGET foundation::host)
	add_executable(foundation_tests
		tests/base/base.cpp
		tests/base/record.cpp
		tests/io/source.cpp
		tests/io/path.cpp
		tests/io/vfs.cpp
		tests/io/packages.cpp
		tests/io/read_queue.cpp
		tests/io/save_archive.cpp
		tests/host/directory_mount.cpp
		tests/host/writable_directory.cpp
	)
	find_package(Threads REQUIRED)
	target_link_libraries(foundation_tests PRIVATE foundation::host engine::test_main engine::warnings Threads::Threads)
	if(FOUNDATION_ZIP)
		target_sources(foundation_tests PRIVATE tests/host/zip_mount.cpp)
		target_link_libraries(foundation_tests PRIVATE ZLIB::ZLIB)
	endif()
	add_test(NAME foundation_tests COMMAND foundation_tests)
	set_tests_properties(foundation_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")
	if(NOT CMAKE_CROSSCOMPILING)
		add_test(NAME foundation_consumer COMMAND "${CMAKE_CTEST_COMMAND}"
			--build-and-test "${CMAKE_CURRENT_SOURCE_DIR}/tests/consumer" "${CMAKE_CURRENT_BINARY_DIR}/consumer"
			--build-generator "${CMAKE_GENERATOR}" --build-config "$<CONFIG>"
			--build-options "-DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER}"
			--test-command "${CMAKE_CTEST_COMMAND}" -C "$<CONFIG>" --output-on-failure)
	endif()

	# The fault injector wraps syscalls process-wide.
	if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
		add_executable(foundation_host_faults_tests tests/host/faults.cpp)
		target_link_libraries(foundation_host_faults_tests PRIVATE foundation::host engine::test_main engine::warnings)
		target_link_options(foundation_host_faults_tests PRIVATE "LINKER:--wrap=readdir,--wrap=fstatat,--wrap=fsync")
		add_test(NAME foundation_host_faults COMMAND foundation_host_faults_tests)
	endif()

	# EXCLUDE_FROM_ALL avoids recompiling io sources in ordinary builds; the test builds it on demand.
	# A host or OS header reached from a base or io header resolves to poison and fails that build.
	add_library(base_purity OBJECT EXCLUDE_FROM_ALL tests/base/purity.cpp ${foundation_io_sources})
	target_include_directories(base_purity BEFORE PRIVATE tests/base/poison)
	target_link_libraries(base_purity PRIVATE foundation::base)
	if(CMAKE_CONFIGURATION_TYPES)
		set(_base_purity_config_args --config "$<CONFIG>")
	endif()
	add_test(NAME foundation_base_purity COMMAND
		"${CMAKE_COMMAND}" --build "${CMAKE_BINARY_DIR}" --target base_purity ${_base_purity_config_args})
endif()
