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
	function(foundation_test name source library)
		add_executable(foundation_${name}_test ${source})
		target_link_libraries(foundation_${name}_test PRIVATE ${library} openbof3::test_main openbof3::warnings)
		add_test(NAME foundation_${name} COMMAND foundation_${name}_test)
	endfunction()

	foundation_test(base tests/base/base.cpp foundation::base)
	foundation_test(io_source tests/io/source.cpp foundation::io)
	foundation_test(io_path tests/io/path.cpp foundation::io)
	foundation_test(io_vfs tests/io/vfs.cpp foundation::io)
	foundation_test(io_packages tests/io/packages.cpp foundation::io)
	foundation_test(io_read_queue tests/io/read_queue.cpp foundation::io)
	foundation_test(host_files tests/host/files.cpp foundation::host)
	foundation_test(host_directory_mount tests/host/directory_mount.cpp foundation::host)
	foundation_test(host_writable_directory tests/host/writable_directory.cpp foundation::host)
	if(FOUNDATION_ZIP)
		foundation_test(host_zip_mount tests/host/zip_mount.cpp foundation::host)
		target_link_libraries(foundation_host_zip_mount_test PRIVATE libzip::zip)
	endif()
	if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
		foundation_test(host_faults tests/host/faults.cpp foundation::host)
		target_link_options(foundation_host_faults_test PRIVATE "LINKER:--wrap=readdir,--wrap=fstatat,--wrap=fsync")
	endif()

	# Fails the build if a base or io header, or an io source file, reaches a host or OS header.
	add_library(base_purity OBJECT tests/base/purity.cpp ${foundation_io_sources})
	target_include_directories(base_purity BEFORE PRIVATE tests/base/poison)
	target_link_libraries(base_purity PRIVATE foundation::base)
endif()
