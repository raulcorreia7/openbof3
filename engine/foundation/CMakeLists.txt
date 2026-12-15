add_library(foundation_base INTERFACE)
add_library(foundation::base ALIAS foundation_base)
target_compile_features(foundation_base INTERFACE cxx_std_23)
target_sources(foundation_base INTERFACE
	FILE_SET HEADERS
	BASE_DIRS include
	FILES
		include/foundation/base/bytes.hpp
		include/foundation/base/checked.hpp
		include/foundation/base/hash.hpp
		include/foundation/base/types.hpp
)

set(foundation_io_sources
	src/io/path.cpp
	src/io/source.cpp
	src/io/name_table.cpp
	src/io/memory_mount.cpp
	src/io/vfs.cpp
	src/io/packages.cpp
	src/io/read_queue.cpp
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
		include/foundation/io/source.hpp
		include/foundation/io/vfs.hpp
)
target_link_libraries(foundation_io PUBLIC foundation::base)

option(FOUNDATION_ZIP "Build the zip mount in foundation::host" ON)

add_library(foundation_host STATIC
	src/host/files.cpp
	src/host/posix.cpp
	src/host/directory_mount.cpp
	src/host/writable_directory.cpp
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
target_link_libraries(foundation_host PUBLIC foundation::io)
if(FOUNDATION_ZIP)
	include(${PROJECT_SOURCE_DIR}/cmake/libzip.cmake)
	target_sources(foundation_host
		PRIVATE
			src/host/zip_mount.cpp
		PUBLIC
			FILE_SET HEADERS
			BASE_DIRS include
			FILES
				include/foundation/host/zip_mount.hpp
	)
	target_link_libraries(foundation_host PRIVATE libzip::zip)
endif()

if(BUILD_TESTING)
	add_executable(foundation_io_tests)
	target_link_libraries(foundation_io_tests PRIVATE foundation::io openbof3::test_main openbof3::warnings)
	add_doctest_source(foundation_io_tests foundation_base tests/base/base.cpp)
	foreach(name IN ITEMS source path vfs packages read_queue)
		add_doctest_source(foundation_io_tests foundation_io_${name} tests/io/${name}.cpp)
	endforeach()

	add_executable(foundation_host_tests)
	target_link_libraries(foundation_host_tests PRIVATE foundation::host openbof3::test_main openbof3::warnings)
	foreach(name IN ITEMS files directory_mount writable_directory)
		add_doctest_source(foundation_host_tests foundation_host_${name} tests/host/${name}.cpp)
	endforeach()
	if(FOUNDATION_ZIP)
		add_doctest_source(foundation_host_tests foundation_host_zip_mount tests/host/zip_mount.cpp)
		target_link_libraries(foundation_host_tests PRIVATE libzip::zip)
	endif()

	# The fault injector wraps syscalls process-wide.
	if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
		add_executable(foundation_host_faults_test tests/host/faults.cpp)
		target_link_libraries(foundation_host_faults_test PRIVATE foundation::host openbof3::test_main openbof3::warnings)
		target_link_options(foundation_host_faults_test PRIVATE "LINKER:--wrap=readdir,--wrap=fstatat,--wrap=fsync")
		add_test(NAME foundation_host_faults COMMAND foundation_host_faults_test)
	endif()

	# Fails the build if a base or io header, or an io source file, reaches a host or OS header.
	add_library(base_purity OBJECT tests/base/purity.cpp ${foundation_io_sources})
	target_include_directories(base_purity BEFORE PRIVATE tests/base/poison)
	target_link_libraries(base_purity PRIVATE foundation::base)
endif()
