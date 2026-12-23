cmake_minimum_required(VERSION 3.25)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
	project(OpenBOFBase LANGUAGES CXX)
endif()

option(BASE_BUILD_PLATFORM "Build the host/platform filesystem adapters" OFF)
option(BASE_ZIP "Build the archive reader over portable byte sources" OFF)
option(BASE_BUILD_RUNTIME "Build the engine_base shared runtime library" OFF)

include("${CMAKE_CURRENT_LIST_DIR}/scalars.cmake")

add_library(engine_paths INTERFACE)
add_library(engine::paths ALIAS engine_paths)
target_compile_features(engine_paths INTERFACE cxx_std_23)
target_sources(engine_paths INTERFACE
	FILE_SET HEADERS
	BASE_DIRS include
	FILES include/engine/base/paths/utf8.hpp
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
		BASE_DIRS include
		FILES
			include/engine/base/math.hpp
			include/engine/base/math/scalar.hpp
			include/engine/base/math/vector.hpp
			include/engine/base/math/quaternion.hpp
			include/engine/base/math/matrix.hpp
			include/engine/base/math/primitives.hpp
			include/engine/base/math/primitives_2d.hpp
			include/engine/base/math/primitives_3d.hpp
			include/engine/base/math/color.hpp
	)
endif()

add_library(engine_primitives INTERFACE)
add_library(engine::primitives ALIAS engine_primitives)
target_compile_features(engine_primitives INTERFACE cxx_std_23)
target_link_libraries(engine_primitives INTERFACE engine::scalars)
target_sources(engine_primitives INTERFACE
	FILE_SET HEADERS
	BASE_DIRS include
	FILES
		include/engine/base/bytes.hpp
		include/engine/base/checked.hpp
		include/engine/base/constants.hpp
		include/engine/base/hash.hpp
		include/engine/base/quad_geometry.hpp
		include/engine/base/record.hpp
		include/engine/base/strings.hpp
		include/engine/base/types.hpp
)

set(engine_io_sources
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
	src/io/save_archive_codec.cpp
	src/io/dev_overlay.cpp
)
add_library(engine_io STATIC ${engine_io_sources})
add_library(engine::io ALIAS engine_io)
target_sources(engine_io PUBLIC
	FILE_SET HEADERS
	BASE_DIRS include
	FILES
		include/engine/base/io/dev_overlay.hpp
		include/engine/base/io/name_table.hpp
		include/engine/base/io/packages.hpp
		include/engine/base/io/path.hpp
		include/engine/base/io/read_queue.hpp
		include/engine/base/io/save_archive.hpp
		include/engine/base/io/source.hpp
		include/engine/base/io/vfs.hpp
		include/engine/base/io/vfs/alias.hpp
		include/engine/base/io/vfs/entry.hpp
		include/engine/base/io/vfs/error.hpp
		include/engine/base/io/vfs/mount.hpp
		include/engine/base/io/vfs/overlay.hpp
		include/engine/base/io/vfs/text.hpp
)
target_link_libraries(engine_io PUBLIC engine::primitives)

if(BASE_ZIP)
	if(NOT TARGET ZLIB::ZLIB)
		find_package(ZLIB 1.2.9 REQUIRED)
	endif()
	add_library(engine_archive STATIC
		src/archive/zip_directory.cpp
		src/archive/zip_mount.cpp
	)
	add_library(engine::archive ALIAS engine_archive)
	target_sources(engine_archive PUBLIC
		FILE_SET HEADERS
		BASE_DIRS include
		FILES include/engine/base/archive/zip_mount.hpp
	)
	target_link_libraries(engine_archive PUBLIC engine::io PRIVATE ZLIB::ZLIB)
endif()

if(BASE_BUILD_PLATFORM)
	if(WIN32)
		set(engine_platform_os_source src/platform/windows.cpp src/platform/windows_files.cpp)
	else()
		set(engine_platform_os_source src/platform/posix.cpp)
	endif()
	add_library(engine_platform STATIC
		src/platform/directory_mount.cpp
		src/platform/files.cpp
		src/platform/writable_directory.cpp
		${engine_platform_os_source}
	)
	add_library(engine::platform ALIAS engine_platform)
	target_compile_features(engine_platform PUBLIC cxx_std_23)
	target_sources(engine_platform PUBLIC
		FILE_SET HEADERS
		BASE_DIRS include
		FILES
			include/engine/base/platform/directory_mount.hpp
			include/engine/base/platform/files.hpp
			include/engine/base/platform/writable_directory.hpp
	)
	target_link_libraries(engine_platform PUBLIC engine::io PRIVATE engine::paths)
	if(BASE_ZIP)
		target_sources(engine_platform
			PRIVATE
				src/platform/zip_mount.cpp
			PUBLIC
				FILE_SET HEADERS
				BASE_DIRS include
				FILES
					include/engine/base/platform/zip_mount.hpp
		)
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

	set(_engine_base_lib_type SHARED)
	if(DEFINED OPENBOF_RUNTIME_LIB_TYPE)
		set(_engine_base_lib_type "${OPENBOF_RUNTIME_LIB_TYPE}")
	endif()
	set(_engine_base_sources
		src/time/clock.cpp
		src/text/strings.cpp
		src/diagnostics/crash_report.cpp
		src/diagnostics/crash_sanitize.cpp
		src/achievements/achievements.cpp
		src/arena/arena.cpp
		src/memory/memory_context.cpp
		src/memory/tlsf_pool.cpp
		src/random/rng.cpp
		src/random/rng_block.cpp
		src/io/async_vfs.cpp
		src/io/json.cpp
		src/io/json_parse.cpp
		src/io/toml.cpp
		src/io/toml_serialize.cpp
		src/assets/asset_store.cpp
		src/assets/format_registry.cpp
		src/format/format_adapters.cpp
		src/format/image.cpp
		src/format/sha256.cpp
		src/format/ktx2.cpp
		src/format/gltf.cpp
		src/format/gltf_uri.cpp
		src/format/markdown.cpp
		src/format/markdown_emit.cpp
		src/format/markdown_text.cpp
		src/dynlib/dynlib_common.cpp
	)
	if(EMSCRIPTEN)
		list(APPEND _engine_base_sources
			src/diagnostics/log_emscripten.cpp
			src/jobs/jobs_emscripten.cpp
			src/format/webm_emscripten.cpp
			src/io/zstd_codec_emscripten.cpp
			src/arena/arena_vm_emscripten.cpp
			src/dynlib/dynlib_emscripten.cpp
		)
	else()
		list(APPEND _engine_base_sources
			src/diagnostics/log.cpp
			src/diagnostics/log_filter.cpp
			src/jobs/jobs.cpp
			src/jobs/jobs_dispatch.cpp
			src/format/webm.cpp
			src/format/webm_demux.cpp
			src/io/zstd_codec.cpp
		)
	endif()
	add_library(engine_base ${_engine_base_lib_type} ${_engine_base_sources})
	add_library(engine::base ALIAS engine_base)
	add_library(openbof::base ALIAS engine_base)
	target_compile_features(engine_base PUBLIC cxx_std_23)
	target_sources(engine_base PUBLIC
		FILE_SET HEADERS
		BASE_DIRS include
		FILES
			include/engine/base/base.hpp
			include/engine/base/color.hpp
			include/engine/base/bounds.hpp
			include/engine/base/audio_clip.hpp
			include/engine/base/audio_synth.h
			include/engine/base/log.hpp
			include/engine/base/arena.hpp
			include/engine/base/arena_concepts.hpp
			include/engine/base/arena_storage.hpp
			include/engine/base/arena_basic.hpp
			include/engine/base/arena_pmr.hpp
			include/engine/base/slot_pool.hpp
			include/engine/base/spsc_ring.hpp
			include/engine/base/lru_cache.hpp
			include/engine/base/lru_cache_detail.hpp
			include/engine/base/containers/arena.hpp
			include/engine/base/containers/dynamic_bitset.hpp
			include/engine/base/containers/fixed_vector.hpp
			include/engine/base/containers/lru_cache.hpp
			include/engine/base/containers/lru_cache_detail.hpp
			include/engine/base/containers/ring_buffer.hpp
			include/engine/base/containers/slot_pool.hpp
			include/engine/base/containers/small_vector.hpp
			include/engine/base/containers/spsc_ring.hpp
			include/engine/base/containers/state_machine.hpp
			include/engine/base/containers/string_map.hpp
			include/engine/base/containers/tlsf_pool.hpp
			include/engine/base/memory_context.hpp
			include/engine/base/perf_config.hpp
			include/engine/base/tlsf_pool.hpp
			include/engine/base/profile.hpp
			include/engine/base/clock.hpp
			include/engine/base/rng.hpp
			include/engine/base/jobs.hpp
			include/engine/base/io/async_vfs.hpp
			include/engine/base/io/json.hpp
			include/engine/base/io/toml.hpp
			include/engine/base/asset_store.hpp
			include/engine/base/format_adapters.hpp
			include/engine/base/sha256.hpp
			include/engine/base/crash_report.hpp
			include/engine/base/achievements.hpp
			include/engine/base/menu_edit.hpp
			include/engine/base/dynlib.hpp
	)
	if(NOT EMSCRIPTEN)
		if(WIN32)
			target_sources(engine_base PRIVATE src/arena/arena_vm_win32.cpp src/dynlib/dynlib_win32.cpp)
		elseif(UNIX)
			target_sources(engine_base PRIVATE src/arena/arena_vm_posix.cpp src/dynlib/dynlib_posix.cpp)
		endif()
	endif()
	if(ENABLE_TRACY)
		find_package(Tracy REQUIRED)
		target_link_libraries(engine_base PUBLIC Tracy::TracyClient)
		target_compile_definitions(engine_base PUBLIC ENGINE_ENABLE_TRACY=1)
	endif()

	if(ENGINE_ALLOCATOR STREQUAL "mimalloc" AND TARGET mimalloc-static)
		target_compile_definitions(engine_base PRIVATE ENGINE_ALLOCATOR_MIMALLOC=1)
		target_link_libraries(engine_base PRIVATE mimalloc-static)
	endif()

	target_link_libraries(engine_base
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
		target_link_libraries(engine_base PRIVATE ZLIB::ZLIB)
	else()
		target_link_libraries(engine_base PRIVATE
			PkgConfig::ENGINE_ZSTD
			PkgConfig::ENGINE_DAV1D
			PkgConfig::ENGINE_OPUS
			spdlog::spdlog
		)
	endif()
	target_compile_definitions(engine_base PRIVATE ENGINE_HAS_WUFFS=1)

	if(ENGINE_PCH AND NOT CMAKE_DISABLE_PRECOMPILE_HEADERS AND NOT CMAKE_CXX_CLANG_TIDY)
		target_precompile_headers(engine_base PRIVATE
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
	add_executable(base_io_tests
		tests/base/base.cpp
		tests/base/record.cpp
		tests/io/source.cpp
		tests/io/path.cpp
		tests/io/vfs.cpp
		tests/io/packages.cpp
		tests/io/read_queue.cpp
		tests/io/save_archive.cpp
		tests/io/dev_overlay_test.cpp
		tests/platform/directory_mount.cpp
		tests/platform/writable_directory.cpp
	)
	find_package(Threads REQUIRED)
	target_link_libraries(base_io_tests PRIVATE engine::platform engine::test_main engine::warnings Threads::Threads)
	if(BASE_ZIP)
		target_sources(base_io_tests PRIVATE tests/platform/zip_mount.cpp)
		target_link_libraries(base_io_tests PRIVATE ZLIB::ZLIB)
	endif()
	add_test(NAME base_io_tests COMMAND base_io_tests)
	set_tests_properties(base_io_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")
	if(NOT CMAKE_CROSSCOMPILING)
		add_test(NAME base_consumer COMMAND "${CMAKE_CTEST_COMMAND}"
			--build-and-test "${CMAKE_CURRENT_SOURCE_DIR}/tests/consumer" "${CMAKE_CURRENT_BINARY_DIR}/consumer"
			--build-generator "${CMAKE_GENERATOR}" --build-config "$<CONFIG>"
			--build-options "-DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER}"
			--test-command "${CMAKE_CTEST_COMMAND}" -C "$<CONFIG>" --output-on-failure)
	endif()

	# The fault injector wraps syscalls process-wide.
	if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
		add_executable(base_platform_faults_tests tests/platform/faults.cpp)
		target_link_libraries(base_platform_faults_tests PRIVATE engine::platform engine::test_main engine::warnings)
		target_link_options(base_platform_faults_tests PRIVATE "LINKER:--wrap=readdir,--wrap=fstatat,--wrap=fsync")
		add_test(NAME base_platform_faults COMMAND base_platform_faults_tests)
	endif()

	# EXCLUDE_FROM_ALL avoids recompiling io sources in ordinary builds; the test builds it on demand.
	# A host or OS header reached from a primitive or io header resolves to poison and fails that build.
	add_library(base_purity OBJECT EXCLUDE_FROM_ALL tests/base/purity.cpp ${engine_io_sources})
	target_include_directories(base_purity BEFORE PRIVATE tests/base/poison)
	target_link_libraries(base_purity PRIVATE engine::primitives)
	if(CMAKE_CONFIGURATION_TYPES)
		set(_base_purity_config_args --config "$<CONFIG>")
	endif()
	add_test(NAME base_purity COMMAND
		"${CMAKE_COMMAND}" --build "${CMAKE_BINARY_DIR}" --target base_purity ${_base_purity_config_args})
endif()

if(BUILD_TESTING AND TARGET engine::test_main AND TARGET engine::base)
	add_executable(engine_base_tests)
	target_link_libraries(engine_base_tests PRIVATE engine::base engine::platform engine::paths engine::test_main engine::warnings)
	if(ENGINE_PCH AND NOT CMAKE_DISABLE_PRECOMPILE_HEADERS AND NOT CMAKE_CXX_CLANG_TIDY)
		# Shared library uses -fPIC while test executable uses -fPIE, so GCC cannot REUSE_FROM engine_base.
		target_precompile_headers(engine_base_tests PRIVATE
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
	foreach(name IN ITEMS clock types_strings arena spsc_ring rng jobs vfs_assets format_adapters sha256 markdown logging_memory)
		add_doctest_source(engine_base_tests engine_base_${name} tests/${name}.cpp)
	endforeach()
	add_doctest_source(engine_base_tests engine_base_crash_report tests/crash_report_test.cpp)
	add_doctest_source(engine_base_tests engine_base_achievements tests/achievements_test.cpp)
	add_doctest_source(engine_base_tests engine_base_perf_primitives tests/perf_primitives_test.cpp)
	add_doctest_source(engine_base_tests engine_base_quad_geometry tests/quad_geometry_test.cpp)
	add_doctest_source(engine_base_tests engine_base_color_bounds tests/color_bounds_test.cpp)
	add_doctest_source(engine_base_tests engine_base_math tests/math_test.cpp)
	add_doctest_source(engine_base_tests engine_base_primitives tests/primitives_test.cpp)
	add_doctest_source(engine_base_tests engine_base_containers tests/containers_test.cpp)
	add_doctest_source(engine_base_tests engine_base_json_toml tests/io/json_toml_test.cpp)
endif()
