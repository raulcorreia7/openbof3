cmake_minimum_required(VERSION 3.25)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
	project(EngineCore LANGUAGES CXX)
endif()

option(CORE_BUILD_PLATFORM "Build the host/platform filesystem adapters" OFF)
option(CORE_BUILD_ZIP "Build the archive reader over portable byte sources" OFF)
option(CORE_BUILD_RUNTIME "Build the engine_core shared runtime library" OFF)

set(_engine_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")
if(NOT COMMAND engine_library)
	include("${_engine_root}/cmake/Targets.cmake")
endif()
include("${CMAKE_CURRENT_LIST_DIR}/scalars.cmake")

# Pure C++23 RAII leaf package (zero OS/game/engine dependencies).
engine_library(engine_raii
	TYPE INTERFACE
	ALIAS engine::raii
	HEADER_BASE "${_engine_root}"
	HEADERS
		raii/raii.hpp
		raii/scope_exit.hpp
		raii/unique_resource.hpp
		raii/value_guard.hpp
)

engine_library(engine_paths
	TYPE INTERFACE
	ALIAS engine::paths
	HEADER_BASE "${_engine_root}"
	HEADERS utf8.hpp
)

if(TARGET glm::glm OR GLM_INCLUDE_DIR)
	engine_library(engine_math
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
	if(TARGET glm::glm)
		target_link_libraries(engine_math INTERFACE glm::glm)
	else()
		target_include_directories(engine_math SYSTEM INTERFACE "${GLM_INCLUDE_DIR}")
	endif()
endif()

engine_library(engine_primitives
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
	vfs/dev_overlay.cpp
	save/save_archive.cpp
	save/save_archive_codec.cpp
)
engine_library(engine_io
	ALIAS engine::io
	HEADER_BASE "${_engine_root}"
	SOURCES ${engine_io_sources}
	HEADERS
		vfs/dev_overlay.hpp
		vfs/name_table.hpp
		vfs/packages.hpp
		vfs/path.hpp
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

if(CORE_BUILD_ZIP)
	if(NOT TARGET ZLIB::ZLIB)
		find_package(ZLIB 1.2.9 REQUIRED)
	endif()
	engine_library(engine_archive
		ALIAS engine::archive
		HEADER_BASE "${_engine_root}"
		SOURCES
			zip/zip_mount.cpp
		HEADERS
			zip/zip_mount.hpp
		PUBLIC_LIBS engine::io
		PRIVATE_LIBS minizip::minizip
	)
endif()

if(CORE_BUILD_PLATFORM)
	if(WIN32)
		set(engine_platform_os_source fs/windows.cpp fs/windows_files.cpp)
	else()
		set(engine_platform_os_source fs/posix.cpp)
	endif()
	engine_library(engine_platform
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
	if(CORE_BUILD_ZIP)
		target_sources(engine_platform
			PRIVATE zip/zip_file_mount.cpp
			PUBLIC
				FILE_SET HEADERS
				BASE_DIRS "${_engine_root}"
				FILES zip/zip_file_mount.hpp
		)
		target_compile_definitions(engine_platform PRIVATE ENGINE_PLATFORM_HAS_ZIP=1)
		target_link_libraries(engine_platform PUBLIC engine::archive)
	endif()
endif()

if(CORE_BUILD_RUNTIME)
	find_package(Threads REQUIRED)
	if(NOT TARGET ZLIB::ZLIB)
		find_package(ZLIB 1.2.9 REQUIRED)
	endif()

	set(_engine_core_lib_type SHARED)
	if(DEFINED ENGINE_RUNTIME_LIB_TYPE)
		set(_engine_core_lib_type "${ENGINE_RUNTIME_LIB_TYPE}")
	endif()
	set(_engine_core_sources
		clock.cpp
		strings.cpp
		crash_report.cpp
		crash_sanitize.cpp
		math/batch_simd.cpp
		math/pixel_simd.cpp
		zip/zip_writer.cpp
		hardware_caps.cpp
		memory/arena.cpp
		memory/dynamic_bitset.cpp
		memory/memory_context.cpp
		random/rng.cpp
		vfs/async_vfs.cpp
		json/json.cpp
		json/json_parse.cpp
		rules/data_pipeline.cpp
		rules/patch_operation.cpp
		save/mod_bag_codec.cpp
		toml/toml.cpp
		toml/toml_serialize.cpp
		achievements.cpp
		asset_store.cpp
		format/format_registry.cpp
		format/format_adapters.cpp
		format/sha256.cpp
		image/image.cpp
		image/ktx2.cpp
		image/png_encode.cpp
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
			hardware_caps_emscripten.cpp
		)
	else()
		list(APPEND _engine_core_sources
			log/log.cpp
			log/log_filter.cpp
			jobs/jobs.cpp
			jobs/jobs_dispatch.cpp
			zstd/zstd_codec.cpp
		)
		if(ENGINE_ENABLE_AV1)
			list(APPEND _engine_core_sources
				video/webm.cpp
				video/webm_demux.cpp
			)
		else()
			list(APPEND _engine_core_sources video/webm_emscripten.cpp)
		endif()
		if(WIN32)
			list(APPEND _engine_core_sources memory/arena_vm_win32.cpp dynlib_win32.cpp hardware_caps_win32.cpp)
		elseif(UNIX)
			list(APPEND _engine_core_sources memory/arena_vm_posix.cpp dynlib_posix.cpp hardware_caps_posix.cpp)
		endif()
	endif()

	engine_library(engine_core
		TYPE ${_engine_core_lib_type}
		ALIAS engine::core engine::base sdk::base
		HEADER_BASE "${_engine_root}"
		SOURCES ${_engine_core_sources}
		HEADERS
			core.hpp
			base.hpp
			fn_view.hpp
			hardware_caps.hpp
			color.hpp
			bounds.hpp
			audio_clip.hpp
			audio_synth.h
			log/log.hpp
			math/batch_simd.hpp
			math/pixel_simd.hpp
			memory/arena.hpp
			memory/arena_resource.hpp
			memory/gameplay_tags.hpp
			memory/heap_box.hpp
			memory/memory.hpp
			memory/mod_bag.hpp
			memory/slot_map.hpp
			memory/vm.hpp
			memory/dynamic_bitset.hpp
			memory/lru_cache.hpp
			memory/small_vector.hpp
			memory/spsc_ring.hpp
			memory/string_map.hpp
			memory/memory_context.hpp
			perf_config.hpp
			profile.hpp
			clock.hpp
			random/rng.hpp
			jobs/jobs.hpp
			vfs/async_vfs.hpp
			json/json.hpp
			rules/attribute_set.hpp
			rules/data_pipeline.hpp
			rules/patch_operation.hpp
			rules/rule_pipeline.hpp
			save/mod_bag_codec.hpp
			toml/toml.hpp
			achievements.hpp
			asset_store.hpp
			format_adapters.hpp
			format/format.hpp
			sha256.hpp
			crash_report.hpp
			zip/zip_writer.hpp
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
			minizip::minizip
			ZLIB::ZLIB
			wuffs::wuffs
			stb::stb
			yyjson::yyjson
			tomlplusplus::tomlplusplus
			${CMAKE_DL_LIBS}
		PRIVATE_DEFS ENGINE_HAS_WUFFS=1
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
		target_link_libraries(engine_core PRIVATE PkgConfig::ENGINE_ZSTD)
		if(ENGINE_ENABLE_AV1)
			target_link_libraries(engine_core PRIVATE
				PkgConfig::ENGINE_DAV1D
				PkgConfig::ENGINE_OPUS
			)
			target_compile_definitions(engine_core PUBLIC ENGINE_HAS_AV1=1)
		endif()
	endif()

	if(ENGINE_PCH AND NOT CMAKE_DISABLE_PRECOMPILE_HEADERS AND NOT CMAKE_CXX_CLANG_TIDY)
		target_precompile_headers(engine_core PRIVATE
			"$<$<COMPILE_LANGUAGE:CXX>:<algorithm$<ANGLE-R>>"
			"$<$<COMPILE_LANGUAGE:CXX>:<array$<ANGLE-R>>"
			"$<$<COMPILE_LANGUAGE:CXX>:<cstdint$<ANGLE-R>>"
			"$<$<COMPILE_LANGUAGE:CXX>:<cstring$<ANGLE-R>>"
			"$<$<COMPILE_LANGUAGE:CXX>:<expected$<ANGLE-R>>"
			"$<$<COMPILE_LANGUAGE:CXX>:<memory$<ANGLE-R>>"
			"$<$<COMPILE_LANGUAGE:CXX>:<optional$<ANGLE-R>>"
			"$<$<COMPILE_LANGUAGE:CXX>:<span$<ANGLE-R>>"
			"$<$<COMPILE_LANGUAGE:CXX>:<string$<ANGLE-R>>"
			"$<$<COMPILE_LANGUAGE:CXX>:<string_view$<ANGLE-R>>"
			"$<$<COMPILE_LANGUAGE:CXX>:<vector$<ANGLE-R>>"
		)
	endif()
endif()

if(BUILD_TESTING AND TARGET engine::test_main AND TARGET engine::platform)
	find_package(Threads REQUIRED)
	if(NOT CMAKE_CROSSCOMPILING)
		add_test(NAME core_consumer COMMAND "${CMAKE_CTEST_COMMAND}"
			--build-and-test "${CMAKE_CURRENT_SOURCE_DIR}/tests/consumer" "${CMAKE_CURRENT_BINARY_DIR}/consumer"
			--build-generator "${CMAKE_GENERATOR}" --build-config "$<CONFIG>"
			--build-options "-DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER}"
			--test-command "${CMAKE_CTEST_COMMAND}" -C "$<CONFIG>" --output-on-failure)
	endif()

	if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
		engine_test(core_platform_faults_tests
			TEST_NAME core_platform_faults
			SOURCES tests/faults.cpp
			LIBS engine::platform
		)
		target_link_options(core_platform_faults_tests PRIVATE "LINKER:--wrap=readdir,--wrap=fstatat,--wrap=fsync")
	endif()

	# A host or OS header reached from a primitive or io header resolves to poison and fails that build.
	add_library(core_purity OBJECT EXCLUDE_FROM_ALL tests/purity.cpp ${engine_io_sources})
	target_include_directories(core_purity BEFORE PRIVATE tests/fixtures/poison)
	target_link_libraries(core_purity PRIVATE engine::primitives)
	if(CMAKE_CONFIGURATION_TYPES)
		set(_core_purity_config_args --config "$<CONFIG>")
	endif()
	add_test(NAME core_purity COMMAND
		"${CMAKE_COMMAND}" --build "${CMAKE_BINARY_DIR}" --target core_purity ${_core_purity_config_args})
endif()

if(BUILD_TESTING AND TARGET engine::test_main AND TARGET engine::core)
	engine_test(engine_core_tests
		SOURCES
			tests/base.cpp
			tests/fn_view_test.cpp
			tests/raii_test.cpp
			tests/record.cpp
			tests/source.cpp
			tests/path.cpp
			tests/vfs.cpp
			tests/packages.cpp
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
			tests/logging_memory.cpp
			tests/crash_report_test.cpp
			tests/perf_primitives_test.cpp
			tests/color_bounds_test.cpp
			tests/math_test.cpp
			tests/primitives_test.cpp
			tests/containers_test.cpp
			tests/json_toml_test.cpp
		LIBS engine::core engine::platform engine::paths Threads::Threads
	)
	if(CORE_BUILD_ZIP)
		target_sources(engine_core_tests PRIVATE tests/zip_mount.cpp)
		target_link_libraries(engine_core_tests PRIVATE ZLIB::ZLIB)
	endif()
	if(ENGINE_PCH AND NOT CMAKE_DISABLE_PRECOMPILE_HEADERS AND NOT CMAKE_CXX_CLANG_TIDY)
		target_precompile_headers(engine_core_tests PRIVATE
			"$<$<COMPILE_LANGUAGE:CXX>:<algorithm$<ANGLE-R>>"
			"$<$<COMPILE_LANGUAGE:CXX>:<array$<ANGLE-R>>"
			"$<$<COMPILE_LANGUAGE:CXX>:<cstdint$<ANGLE-R>>"
			"$<$<COMPILE_LANGUAGE:CXX>:<cstring$<ANGLE-R>>"
			"$<$<COMPILE_LANGUAGE:CXX>:<expected$<ANGLE-R>>"
			"$<$<COMPILE_LANGUAGE:CXX>:<memory$<ANGLE-R>>"
			"$<$<COMPILE_LANGUAGE:CXX>:<optional$<ANGLE-R>>"
			"$<$<COMPILE_LANGUAGE:CXX>:<span$<ANGLE-R>>"
			"$<$<COMPILE_LANGUAGE:CXX>:<string$<ANGLE-R>>"
			"$<$<COMPILE_LANGUAGE:CXX>:<string_view$<ANGLE-R>>"
			"$<$<COMPILE_LANGUAGE:CXX>:<vector$<ANGLE-R>>"
		)
	endif()
endif()
