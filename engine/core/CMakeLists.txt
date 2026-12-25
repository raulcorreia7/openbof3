cmake_minimum_required(VERSION 3.25)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
	project(OpenBOFCore LANGUAGES CXX)
endif()

option(BASE_BUILD_PLATFORM "Build the host/platform filesystem adapters" OFF)
option(BASE_ZIP "Build the archive reader over portable byte sources" OFF)
option(BASE_BUILD_RUNTIME "Build the engine_core shared runtime library" OFF)

set(_engine_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")
if(NOT COMMAND openbof_library)
	include("${_engine_root}/cmake/Targets.cmake")
endif()
include("${CMAKE_CURRENT_LIST_DIR}/scalars.cmake")

set(_core_staged_inc "${CMAKE_CURRENT_BINARY_DIR}/staged_include")
function(_stage_core_compat_headers _target)
	set(_staged_files)
	set(_pairs ${ARGN})
	list(LENGTH _pairs _len)
	set(_i 0)
	while(_i LESS _len)
		list(GET _pairs ${_i} _legacy_rel)
		math(EXPR _j "${_i} + 1")
		list(GET _pairs ${_j} _actual_rel)
		math(EXPR _i "${_i} + 2")
		set(_shim "${_core_staged_inc}/${_legacy_rel}")
		set(_content "#pragma once\n#include <${_actual_rel}>\n")
		if(EXISTS "${_shim}")
			file(READ "${_shim}" _existing)
		else()
			set(_existing "")
		endif()
		if(NOT _existing STREQUAL _content)
			file(WRITE "${_shim}" "${_content}")
		endif()
		list(APPEND _staged_files "${_shim}")
	endwhile()
	target_sources(${_target} PUBLIC
		FILE_SET staged_headers
		TYPE HEADERS
		BASE_DIRS "${_core_staged_inc}"
		FILES ${_staged_files}
	)
endfunction()

# Pure C++23 RAII leaf package (zero OS/game/engine dependencies).
openbof_library(engine_raii
	TYPE INTERFACE
	ALIAS engine::raii
	HEADER_BASE "${_engine_root}"
	HEADERS
		raii/raii.hpp
		raii/scope_exit.hpp
		raii/unique_resource.hpp
		raii/value_guard.hpp
)

openbof_library(engine_paths
	TYPE INTERFACE
	ALIAS engine::paths
	HEADER_BASE "${_engine_root}"
	HEADERS utf8.hpp
)

if(GLM_INCLUDE_DIR)
	openbof_library(engine_math
		TYPE INTERFACE
		ALIAS engine::math
		HEADER_BASE "${_engine_root}"
		HEADERS
			math.hpp
			math/scalar.hpp
			math/vector.hpp
			math/quaternion.hpp
			math/matrix.hpp
			math/primitives.hpp
			math/primitives_2d.hpp
			math/primitives_3d.hpp
			math/color.hpp
		PUBLIC_LIBS engine::scalars
		PUBLIC_DEFS GLM_FORCE_RADIANS GLM_FORCE_DEPTH_ZERO_TO_ONE
	)
	target_include_directories(engine_math SYSTEM INTERFACE "${GLM_INCLUDE_DIR}")
endif()

openbof_library(engine_primitives
	TYPE INTERFACE
	ALIAS engine::primitives
	HEADER_BASE "${_engine_root}"
	HEADERS
		bytes.hpp
		checked.hpp
		constants.hpp
		hash.hpp
		quad_geometry.hpp
		record.hpp
		strings.hpp
		types.hpp
	PUBLIC_LIBS engine::scalars engine::raii
)

set(engine_io_sources
	vfs/path.cpp
	vfs/source.cpp
	vfs/name_table.cpp
	vfs/memory_mount.cpp
	vfs/vfs_aliases.cpp
	vfs/vfs_mount.cpp
	vfs/vfs_overlay.cpp
	vfs/vfs_text.cpp
	vfs/packages.cpp
	vfs/read_queue.cpp
	vfs/dev_overlay.cpp
	save/save_archive.cpp
	save/save_archive_codec.cpp
)
openbof_library(engine_io
	ALIAS engine::io
	HEADER_BASE "${_engine_root}"
	SOURCES ${engine_io_sources}
	HEADERS
		vfs/dev_overlay.hpp
		vfs/name_table.hpp
		vfs/packages.hpp
		vfs/path.hpp
		vfs/read_queue.hpp
		vfs/source.hpp
		vfs/vfs.hpp
		vfs/vfs_alias.hpp
		vfs/vfs_entry.hpp
		vfs/vfs_error.hpp
		vfs/vfs_mount.hpp
		vfs/vfs_overlay.hpp
		vfs/vfs_text.hpp
		save/save_archive.hpp
	PUBLIC_LIBS engine::primitives
)
_stage_core_compat_headers(engine_io
	engine/core/io/dev_overlay.hpp engine/core/vfs/dev_overlay.hpp
	engine/core/io/name_table.hpp engine/core/vfs/name_table.hpp
	engine/core/io/packages.hpp engine/core/vfs/packages.hpp
	engine/core/io/path.hpp engine/core/vfs/path.hpp
	engine/core/io/read_queue.hpp engine/core/vfs/read_queue.hpp
	engine/core/io/source.hpp engine/core/vfs/source.hpp
	engine/core/io/vfs.hpp engine/core/vfs/vfs.hpp
	engine/core/io/vfs_alias.hpp engine/core/vfs/vfs_alias.hpp
	engine/core/io/vfs_entry.hpp engine/core/vfs/vfs_entry.hpp
	engine/core/io/vfs_error.hpp engine/core/vfs/vfs_error.hpp
	engine/core/io/vfs_mount.hpp engine/core/vfs/vfs_mount.hpp
	engine/core/io/vfs_overlay.hpp engine/core/vfs/vfs_overlay.hpp
	engine/core/io/vfs_text.hpp engine/core/vfs/vfs_text.hpp
	engine/core/io/save_archive.hpp engine/core/save/save_archive.hpp
)

if(BASE_ZIP)
	if(NOT TARGET ZLIB::ZLIB)
		find_package(ZLIB 1.2.9 REQUIRED)
	endif()
	openbof_library(engine_archive
		ALIAS engine::archive
		HEADER_BASE "${_engine_root}"
		SOURCES
			zip/zip_directory.cpp
			zip/zip_mount.cpp
		HEADERS zip/zip_mount.hpp
		PUBLIC_LIBS engine::io
		PRIVATE_LIBS ZLIB::ZLIB
	)
	_stage_core_compat_headers(engine_archive
		engine/core/io/zip_mount.hpp engine/core/zip/zip_mount.hpp
	)
endif()

if(BASE_BUILD_PLATFORM)
	if(WIN32)
		set(engine_platform_os_source fs/windows.cpp fs/windows_files.cpp)
	else()
		set(engine_platform_os_source fs/posix.cpp)
	endif()
	openbof_library(engine_platform
		ALIAS engine::platform
		HEADER_BASE "${_engine_root}"
		SOURCES
			fs/directory_mount.cpp
			fs/files.cpp
			iso/iso_mount.cpp
			fs/source_mount.cpp
			fs/writable_directory.cpp
			${engine_platform_os_source}
		HEADERS
			fs/directory_mount.hpp
			fs/files.hpp
			iso/iso_mount.hpp
			fs/source_mount.hpp
			fs/writable_directory.hpp
		PUBLIC_LIBS engine::io
		PRIVATE_LIBS engine::paths
	)
	_stage_core_compat_headers(engine_platform
		engine/core/platform/directory_mount.hpp engine/core/fs/directory_mount.hpp
		engine/core/platform/files.hpp engine/core/fs/files.hpp
		engine/core/platform/iso_mount.hpp engine/core/iso/iso_mount.hpp
		engine/core/platform/source_mount.hpp engine/core/fs/source_mount.hpp
		engine/core/platform/writable_directory.hpp engine/core/fs/writable_directory.hpp
	)
	if(BASE_ZIP)
		target_sources(engine_platform
			PRIVATE zip/zip_file_mount.cpp
			PUBLIC
				FILE_SET HEADERS
				BASE_DIRS "${_engine_root}"
				FILES zip/zip_file_mount.hpp
		)
		_stage_core_compat_headers(engine_platform
			engine/core/platform/zip_mount.hpp engine/core/zip/zip_file_mount.hpp
		)
		target_compile_definitions(engine_platform PRIVATE ENGINE_PLATFORM_HAS_ZIP=1)
		target_link_libraries(engine_platform PUBLIC engine::archive)
	endif()
endif()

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
		random/rng.cpp
		random/rng_block.cpp
		vfs/async_vfs.cpp
		save/vfs_save_store.cpp
		json/json.cpp
		json/json_parse.cpp
		toml/toml.cpp
		toml/toml_serialize.cpp
		asset_store.cpp
		format/format_registry.cpp
		format/format_adapters.cpp
		format/sha256.cpp
		image/image.cpp
		image/ktx2.cpp
		gltf/gltf.cpp
		gltf/gltf_uri.cpp
		markdown/markdown.cpp
		markdown/markdown_emit.cpp
		markdown/markdown_text.cpp
		dynlib_common.cpp
	)
	if(EMSCRIPTEN)
		list(APPEND _engine_core_sources
			log/log_emscripten.cpp
			jobs/jobs_emscripten.cpp
			video/webm_emscripten.cpp
			zstd/zstd_codec_emscripten.cpp
			memory/arena_vm_emscripten.cpp
			dynlib_emscripten.cpp
		)
	else()
		list(APPEND _engine_core_sources
			log/log.cpp
			log/log_filter.cpp
			jobs/jobs.cpp
			jobs/jobs_dispatch.cpp
			video/webm.cpp
			video/webm_demux.cpp
			zstd/zstd_codec.cpp
		)
		if(WIN32)
			list(APPEND _engine_core_sources memory/arena_vm_win32.cpp dynlib_win32.cpp)
		elseif(UNIX)
			list(APPEND _engine_core_sources memory/arena_vm_posix.cpp dynlib_posix.cpp)
		endif()
	endif()

	openbof_library(engine_core
		TYPE ${_engine_core_lib_type}
		ALIAS engine::core engine::base openbof::base
		HEADER_BASE "${_engine_root}"
		SOURCES ${_engine_core_sources}
		HEADERS
			core.hpp
			base.hpp
			fn_view.hpp
			color.hpp
			bounds.hpp
			audio_clip.hpp
			audio_synth.h
			log/log.hpp
			memory/arena.hpp
			memory/arena_concepts.hpp
			memory/arena_storage.hpp
			memory/arena_basic.hpp
			memory/arena_pmr.hpp
			memory/heap_box.hpp
			memory/memory.hpp
			memory/vm.hpp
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
			random/rng.hpp
			jobs/jobs.hpp
			vfs/async_vfs.hpp
			save/vfs_save_store.hpp
			json/json.hpp
			toml/toml.hpp
			asset_store.hpp
			format_adapters.hpp
			format/format.hpp
			sha256.hpp
			crash_report.hpp
			achievements.hpp
			menu_edit.hpp
			dynlib.hpp
		PUBLIC_LIBS
			engine::math
			engine::primitives
			engine::raii
			engine::io
			Threads::Threads
			ankerl::unordered_dense
		PRIVATE_LIBS
			engine::paths
			cgltf::cgltf
			md4c::md4c
			wuffs::wuffs
			stb::stb
			PkgConfig::SIMDJSON
			tomlplusplus::tomlplusplus
			${CMAKE_DL_LIBS}
		PRIVATE_DEFS ENGINE_HAS_WUFFS=1
	)
	_stage_core_compat_headers(engine_core
		engine/core/io/async_vfs.hpp engine/core/vfs/async_vfs.hpp
		engine/core/io/json.hpp engine/core/json/json.hpp
		engine/core/io/toml.hpp engine/core/toml/toml.hpp
		engine/core/jobs.hpp engine/core/jobs/jobs.hpp
		engine/core/log.hpp engine/core/log/log.hpp
		engine/core/rng.hpp engine/core/random/rng.hpp
	)

	if(ENABLE_TRACY)
		find_package(Tracy REQUIRED)
		target_link_libraries(engine_core PUBLIC Tracy::TracyClient)
		target_compile_definitions(engine_core PUBLIC ENGINE_ENABLE_TRACY=1)
	endif()

	if(ENGINE_ALLOCATOR STREQUAL "mimalloc" AND TARGET mimalloc-static)
		target_compile_definitions(engine_core PRIVATE ENGINE_ALLOCATOR_MIMALLOC=1)
		target_link_libraries(engine_core PRIVATE mimalloc-static)
	endif()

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

	if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
		openbof_test(base_platform_faults_tests
			TEST_NAME base_platform_faults
			SOURCES tests/faults.cpp
			LIBS engine::platform
		)
		target_link_options(base_platform_faults_tests PRIVATE "LINKER:--wrap=readdir,--wrap=fstatat,--wrap=fsync")
	endif()

	# A host or OS header reached from a primitive or io header resolves to poison and fails that build.
	add_library(base_purity OBJECT EXCLUDE_FROM_ALL tests/purity.cpp ${engine_io_sources})
	target_include_directories(base_purity BEFORE PRIVATE tests/fixtures/poison "${_core_staged_inc}")
	target_link_libraries(base_purity PRIVATE engine::primitives)
	if(CMAKE_CONFIGURATION_TYPES)
		set(_base_purity_config_args --config "$<CONFIG>")
	endif()
	add_test(NAME base_purity COMMAND
		"${CMAKE_COMMAND}" --build "${CMAKE_BINARY_DIR}" --target base_purity ${_base_purity_config_args})
endif()

if(BUILD_TESTING AND TARGET engine::test_main AND TARGET engine::core)
	openbof_test(engine_core_tests
		SOURCES
			tests/base.cpp
			tests/fn_view_test.cpp
			tests/raii_test.cpp
			tests/record.cpp
			tests/source.cpp
			tests/path.cpp
			tests/vfs.cpp
			tests/packages.cpp
			tests/read_queue.cpp
			tests/save_archive.cpp
			tests/vfs_save_store_test.cpp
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
		LIBS engine::core engine::platform engine::paths Threads::Threads
	)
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
endif()
