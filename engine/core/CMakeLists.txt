cmake_minimum_required(VERSION 3.25)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
	project(OpenBOFCore LANGUAGES CXX)
endif()

option(BASE_BUILD_PLATFORM "Build the host/platform filesystem adapters" OFF)
option(BASE_ZIP "Build the archive reader over portable byte sources" OFF)
option(BASE_BUILD_RUNTIME "Build the engine_core shared runtime library" OFF)

set(_engine_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")
include("${CMAKE_CURRENT_LIST_DIR}/scalars.cmake")

add_library(engine_paths INTERFACE)
add_library(engine::paths ALIAS engine_paths)
target_compile_features(engine_paths INTERFACE cxx_std_23)
target_sources(engine_paths INTERFACE
	FILE_SET HEADERS
	BASE_DIRS "${_engine_root}"
	FILES utf8.hpp
)

if(GLM_INCLUDE_DIR)
	add_library(engine_math INTERFACE)
	add_library(engine::math ALIAS engine_math)
	target_compile_features(engine_math INTERFACE cxx_std_23)
	target_compile_definitions(engine_math INTERFACE GLM_FORCE_RADIANS GLM_FORCE_DEPTH_ZERO_TO_ONE)
	target_include_directories(engine_math SYSTEM INTERFACE "${GLM_INCLUDE_DIR}")
	target_link_libraries(engine_math INTERFACE engine::scalars)
	target_sources(engine_math INTERFACE
		FILE_SET HEADERS
		BASE_DIRS "${_engine_root}"
		FILES
			math.hpp
			math/scalar.hpp
			math/vector.hpp
			math/quaternion.hpp
			math/matrix.hpp
			math/primitives.hpp
			math/primitives_2d.hpp
			math/primitives_3d.hpp
			math/color.hpp
	)
endif()

add_library(engine_primitives INTERFACE)
add_library(engine::primitives ALIAS engine_primitives)
target_compile_features(engine_primitives INTERFACE cxx_std_23)
target_link_libraries(engine_primitives INTERFACE engine::scalars)
target_sources(engine_primitives INTERFACE
	FILE_SET HEADERS
	BASE_DIRS "${_engine_root}"
	FILES
		bytes.hpp
		checked.hpp
		constants.hpp
		hash.hpp
		quad_geometry.hpp
		record.hpp
		strings.hpp
		types.hpp
)

set(engine_io_sources
	io/path.cpp
	io/source.cpp
	io/name_table.cpp
	io/memory_mount.cpp
	io/vfs_aliases.cpp
	io/vfs_mount.cpp
	io/vfs_overlay.cpp
	io/vfs_text.cpp
	io/packages.cpp
	io/read_queue.cpp
	io/save_archive.cpp
	io/save_archive_codec.cpp
	io/dev_overlay.cpp
)
add_library(engine_io STATIC ${engine_io_sources})
add_library(engine::io ALIAS engine_io)
target_sources(engine_io PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_engine_root}"
	FILES
		io/dev_overlay.hpp
		io/name_table.hpp
		io/packages.hpp
		io/path.hpp
		io/read_queue.hpp
		io/save_archive.hpp
		io/source.hpp
		io/vfs.hpp
		io/vfs_alias.hpp
		io/vfs_entry.hpp
		io/vfs_error.hpp
		io/vfs_mount.hpp
		io/vfs_overlay.hpp
		io/vfs_text.hpp
)
target_link_libraries(engine_io PUBLIC engine::primitives)

if(BASE_ZIP)
	if(NOT TARGET ZLIB::ZLIB)
		find_package(ZLIB 1.2.9 REQUIRED)
	endif()
	add_library(engine_archive STATIC
		io/zip_directory.cpp
		io/zip_mount.cpp
	)
	add_library(engine::archive ALIAS engine_archive)
	target_sources(engine_archive PUBLIC
		FILE_SET HEADERS
		BASE_DIRS "${_engine_root}"
		FILES io/zip_mount.hpp
	)
	target_link_libraries(engine_archive PUBLIC engine::io PRIVATE ZLIB::ZLIB)
endif()

if(BASE_BUILD_PLATFORM)
	if(WIN32)
		set(engine_platform_os_source platform/windows.cpp platform/windows_files.cpp)
	else()
		set(engine_platform_os_source platform/posix.cpp)
	endif()
	add_library(engine_platform STATIC
		platform/directory_mount.cpp
		platform/files.cpp
		platform/iso_mount.cpp
		platform/source_mount.cpp
		platform/writable_directory.cpp
		${engine_platform_os_source}
	)
	add_library(engine::platform ALIAS engine_platform)
	target_compile_features(engine_platform PUBLIC cxx_std_23)
	target_sources(engine_platform PUBLIC
		FILE_SET HEADERS
		BASE_DIRS "${_engine_root}"
		FILES
			platform/directory_mount.hpp
			platform/files.hpp
			platform/iso_mount.hpp
			platform/source_mount.hpp
			platform/writable_directory.hpp
	)
	target_link_libraries(engine_platform PUBLIC engine::io PRIVATE engine::paths)
	if(BASE_ZIP)
		target_sources(engine_platform
			PRIVATE
				platform/zip_mount.cpp
			PUBLIC
				FILE_SET HEADERS
				BASE_DIRS "${_engine_root}"
				FILES
					platform/zip_mount.hpp
		)
		target_compile_definitions(engine_platform PRIVATE ENGINE_PLATFORM_HAS_ZIP=1)
		target_link_libraries(engine_platform PUBLIC engine::archive)
	endif()
endif()

# Hidden archive members retain their ELF binding in the headless executable.
foreach(library IN ITEMS engine_io engine_archive engine_platform)
	if(TARGET ${library})
		if(UNIX AND NOT APPLE AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
			target_compile_options(${library} PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
		endif()
		if(TARGET engine::warnings)
			target_link_libraries(${library} PRIVATE engine::warnings)
		endif()
	endif()
endforeach()

if(BASE_BUILD_RUNTIME)
	find_package(Threads REQUIRED)

	set(_engine_core_lib_type SHARED)
	if(DEFINED OPENBOF_RUNTIME_LIB_TYPE)
		set(_engine_core_lib_type "${OPENBOF_RUNTIME_LIB_TYPE}")
	endif()
	set(_engine_core_sources
		clock.cpp
		strings.cpp
		crash_report.cpp
		crash_sanitize.cpp
		achievements.cpp
		memory/arena.cpp
		memory/memory_context.cpp
		memory/tlsf_pool.cpp
		rng.cpp
		rng_block.cpp
		io/async_vfs.cpp
		io/json.cpp
		io/json_parse.cpp
		io/toml.cpp
		io/toml_serialize.cpp
		asset_store.cpp
		format_registry.cpp
		format/format_adapters.cpp
		format/image.cpp
		format/sha256.cpp
		format/ktx2.cpp
		format/gltf.cpp
		format/gltf_uri.cpp
		format/markdown.cpp
		format/markdown_emit.cpp
		format/markdown_text.cpp
		dynlib_common.cpp
	)
	if(EMSCRIPTEN)
		list(APPEND _engine_core_sources
			log_emscripten.cpp
			jobs_emscripten.cpp
			format/webm_emscripten.cpp
			io/zstd_codec_emscripten.cpp
			memory/arena_vm_emscripten.cpp
			dynlib_emscripten.cpp
		)
	else()
		list(APPEND _engine_core_sources
			log.cpp
			log_filter.cpp
			jobs.cpp
			jobs_dispatch.cpp
			format/webm.cpp
			format/webm_demux.cpp
			io/zstd_codec.cpp
		)
	endif()
	add_library(engine_core ${_engine_core_lib_type} ${_engine_core_sources})
	add_library(engine::core ALIAS engine_core)
	add_library(engine::base ALIAS engine_core)
	add_library(openbof::base ALIAS engine_core)
	target_compile_features(engine_core PUBLIC cxx_std_23)
	target_sources(engine_core PUBLIC
		FILE_SET HEADERS
		BASE_DIRS "${_engine_root}"
		FILES
			core.hpp
			base.hpp
			fn_view.hpp
			color.hpp
			bounds.hpp
			audio_clip.hpp
			audio_synth.h
			log.hpp
			memory/arena.hpp
			memory/arena_concepts.hpp
			memory/arena_storage.hpp
			memory/arena_basic.hpp
			memory/arena_pmr.hpp
			memory/dynamic_bitset.hpp
			memory/fixed_vector.hpp
			memory/lru_cache.hpp
			memory/lru_cache_detail.hpp
			memory/ring_buffer.hpp
			memory/slot_pool.hpp
			memory/small_vector.hpp
			memory/spsc_ring.hpp
			memory/state_machine.hpp
			memory/string_map.hpp
			memory/tlsf_pool.hpp
			memory/memory_context.hpp
			perf_config.hpp
			profile.hpp
			clock.hpp
			rng.hpp
			jobs.hpp
			io/async_vfs.hpp
			io/json.hpp
			io/toml.hpp
			asset_store.hpp
			format_adapters.hpp
			sha256.hpp
			crash_report.hpp
			achievements.hpp
			menu_edit.hpp
			dynlib.hpp
	)
	if(NOT EMSCRIPTEN)
		if(WIN32)
			target_sources(engine_core PRIVATE memory/arena_vm_win32.cpp dynlib_win32.cpp)
		elseif(UNIX)
			target_sources(engine_core PRIVATE memory/arena_vm_posix.cpp dynlib_posix.cpp)
		endif()
	endif()
	if(ENABLE_TRACY)
		find_package(Tracy REQUIRED)
		target_link_libraries(engine_core PUBLIC Tracy::TracyClient)
		target_compile_definitions(engine_core PUBLIC ENGINE_ENABLE_TRACY=1)
	endif()

	if(ENGINE_ALLOCATOR STREQUAL "mimalloc" AND TARGET mimalloc-static)
		target_compile_definitions(engine_core PRIVATE ENGINE_ALLOCATOR_MIMALLOC=1)
		target_link_libraries(engine_core PRIVATE mimalloc-static)
	endif()

	target_link_libraries(engine_core
		PUBLIC
			engine::math
			engine::primitives
			engine::io
			Threads::Threads
			ankerl::unordered_dense
		PRIVATE
			engine::warnings
			engine::paths
			cgltf::cgltf
			md4c::md4c
			wuffs::wuffs
			stb::stb
			PkgConfig::SIMDJSON
			tomlplusplus::tomlplusplus
			${CMAKE_DL_LIBS}
	)
	if(EMSCRIPTEN)
		target_link_libraries(engine_core PRIVATE ZLIB::ZLIB)
	else()
		target_link_libraries(engine_core PRIVATE
			PkgConfig::ENGINE_ZSTD
			PkgConfig::ENGINE_DAV1D
			PkgConfig::ENGINE_OPUS
			spdlog::spdlog
		)
	endif()
	target_compile_definitions(engine_core PRIVATE ENGINE_HAS_WUFFS=1)

	if(ENGINE_PCH AND NOT CMAKE_DISABLE_PRECOMPILE_HEADERS AND NOT CMAKE_CXX_CLANG_TIDY)
		target_precompile_headers(engine_core PRIVATE
			<algorithm>
			<array>
			<cstdint>
			<cstring>
			<expected>
			<memory>
			<optional>
			<span>
			<string>
			<string_view>
			<vector>
		)
	endif()
endif()

if(BUILD_TESTING AND TARGET engine::test_main AND TARGET engine::platform)
	find_package(Threads REQUIRED)
	if(NOT CMAKE_CROSSCOMPILING)
		add_test(NAME base_consumer COMMAND "${CMAKE_CTEST_COMMAND}"
			--build-and-test "${CMAKE_CURRENT_SOURCE_DIR}/tests/consumer" "${CMAKE_CURRENT_BINARY_DIR}/consumer"
			--build-generator "${CMAKE_GENERATOR}" --build-config "$<CONFIG>"
			--build-options "-DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER}"
			--test-command "${CMAKE_CTEST_COMMAND}" -C "$<CONFIG>" --output-on-failure)
	endif()

	# The fault injector wraps syscalls process-wide.
	if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
		add_executable(base_platform_faults_tests tests/faults.cpp)
		target_link_libraries(base_platform_faults_tests PRIVATE engine::platform engine::test_main engine::warnings)
		target_link_options(base_platform_faults_tests PRIVATE "LINKER:--wrap=readdir,--wrap=fstatat,--wrap=fsync")
		add_test(NAME base_platform_faults COMMAND base_platform_faults_tests)
	endif()

	# EXCLUDE_FROM_ALL avoids recompiling io sources in ordinary builds; the test builds it on demand.
	# A host or OS header reached from a primitive or io header resolves to poison and fails that build.
	add_library(base_purity OBJECT EXCLUDE_FROM_ALL tests/purity.cpp ${engine_io_sources})
	target_include_directories(base_purity BEFORE PRIVATE tests/fixtures/poison)
	target_link_libraries(base_purity PRIVATE engine::primitives)
	if(CMAKE_CONFIGURATION_TYPES)
		set(_base_purity_config_args --config "$<CONFIG>")
	endif()
	add_test(NAME base_purity COMMAND
		"${CMAKE_COMMAND}" --build "${CMAKE_BINARY_DIR}" --target base_purity ${_base_purity_config_args})
endif()

if(BUILD_TESTING AND TARGET engine::test_main AND TARGET engine::core)
	add_executable(engine_core_tests
		tests/base.cpp
		tests/fn_view_test.cpp
		tests/record.cpp
		tests/source.cpp
		tests/path.cpp
		tests/vfs.cpp
		tests/packages.cpp
		tests/read_queue.cpp
		tests/save_archive.cpp
		tests/dev_overlay_test.cpp
		tests/directory_mount.cpp
		tests/source_mount_test.cpp
		tests/writable_directory.cpp
		tests/clock.cpp
		tests/types_strings.cpp
		tests/arena.cpp
		tests/spsc_ring.cpp
		tests/rng.cpp
		tests/jobs.cpp
		tests/vfs_assets.cpp
		tests/format_adapters.cpp
		tests/sha256.cpp
		tests/markdown.cpp
		tests/logging_memory.cpp
		tests/crash_report_test.cpp
		tests/achievements_test.cpp
		tests/perf_primitives_test.cpp
		tests/quad_geometry_test.cpp
		tests/color_bounds_test.cpp
		tests/math_test.cpp
		tests/primitives_test.cpp
		tests/containers_test.cpp
		tests/json_toml_test.cpp
	)
	target_link_libraries(engine_core_tests PRIVATE engine::core engine::platform engine::paths engine::test_main engine::warnings Threads::Threads)
	if(BASE_ZIP)
		target_sources(engine_core_tests PRIVATE tests/zip_mount.cpp)
		target_link_libraries(engine_core_tests PRIVATE ZLIB::ZLIB)
	endif()
	if(ENGINE_PCH AND NOT CMAKE_DISABLE_PRECOMPILE_HEADERS AND NOT CMAKE_CXX_CLANG_TIDY)
		target_precompile_headers(engine_core_tests PRIVATE
			<algorithm>
			<array>
			<cstdint>
			<cstring>
			<expected>
			<memory>
			<optional>
			<span>
			<string>
			<string_view>
			<vector>
		)
	endif()
	add_test(NAME engine_core_tests COMMAND engine_core_tests)
	set_tests_properties(engine_core_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")
endif()
