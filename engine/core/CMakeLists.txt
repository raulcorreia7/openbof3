cmake_minimum_required(VERSION 3.25)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
	project(EngineCore LANGUAGES CXX)
endif()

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
		audio_dsp.hpp
		audio_ramp.hpp
		audio_resampler.hpp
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

if(TARGET tomlplusplus::tomlplusplus AND TARGET yyjson::yyjson)
	engine_library(engine_text_codecs
		ALIAS engine::text_codecs
		HEADER_BASE "${_engine_root}"
		SOURCES
			json/json.cpp
			json/parse.cpp
			toml/toml.cpp
			toml/serialize.cpp
		HEADERS
			json/json.hpp
			toml/toml.hpp
		PUBLIC_LIBS engine::primitives
		PRIVATE_LIBS
			yyjson::yyjson
			tomlplusplus::tomlplusplus
	)
endif()

set(engine_io_sources
	vfs/path.cpp
	vfs/source.cpp
	vfs/chunked_source.cpp
	vfs/name_table.cpp
	vfs/memory_mount.cpp
	vfs/aliases.cpp
	vfs/mount.cpp
	vfs/overlay.cpp
	vfs/text.cpp
	vfs/packages.cpp
	vfs/dev_overlay.cpp
	save/archive.cpp
	save/archive_codec.cpp
	save/state_slots.cpp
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
		vfs/chunked_source.hpp
		vfs/vfs.hpp
		vfs/alias.hpp
		vfs/entry.hpp
		vfs/error.hpp
		vfs/mount.hpp
		vfs/overlay.hpp
		vfs/text.hpp
		save/archive.hpp
		save/state_slots.hpp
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
			zip/mount.cpp
		HEADERS
			zip/mount.hpp
		PUBLIC_LIBS engine::io
		PRIVATE_LIBS minizip::minizip
	)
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
		i18n/locale_id.cpp
		i18n/plural.cpp
		i18n/format.cpp
		i18n/catalog.cpp
		i18n/text_metrics.cpp
		crash_report.cpp
		crash_sanitize.cpp
		math/batch_simd.cpp
		math/pixel_simd.cpp
		zip/writer.cpp
		hardware_caps.cpp
		memory/arena.cpp
		memory/dynamic_bitset.cpp
		memory/context.cpp
		random/rng.cpp
		vfs/async_vfs.cpp
		vfs/remote_stream.cpp
		rules/data_pipeline.cpp
		rules/patch_operation.cpp
		save/mod_bag_codec.cpp
		achievements.cpp
		asset_system.cpp
		asset_semantic_vfs.cpp
		asset_loader_texture.cpp
		asset_loader_mesh.cpp
		asset_loader_material.cpp
		cook/asset_pipeline.cpp
		cook/default_processors.cpp
		qa_attestation.cpp
		format/registry.cpp
		format/adapters.cpp
		format/sha256.cpp
		blake3.cpp
		image/image.cpp
		image/ktx2.cpp
		image/png_encode.cpp
		log/log.cpp
		log/filter.cpp
	)
	if(EMSCRIPTEN)
		list(APPEND _engine_core_sources
			jobs/single_threaded.cpp
			video/webm_stub.cpp
			zstd/codec_zlib.cpp
		)
	else()
		list(APPEND _engine_core_sources
			jobs/jobs.cpp
			jobs/dispatch.cpp
			zstd/codec.cpp
		)
		if(ENGINE_ENABLE_AV1)
			list(APPEND _engine_core_sources
				video/webm.cpp
				video/webm_demux.cpp
			)
		else()
			list(APPEND _engine_core_sources video/webm_stub.cpp)
		endif()
	endif()

	engine_library(engine_core
		TYPE ${_engine_core_lib_type}
		ALIAS engine::core
		HEADER_BASE "${_engine_root}"
		SOURCES ${_engine_core_sources}
		HEADERS
			core.hpp
			base.hpp
			fn_view.hpp
			i18n/locale_id.hpp
			i18n/plural.hpp
			i18n/format.hpp
			i18n/catalog.hpp
			i18n/text_metrics.hpp
			hardware_caps.hpp
			color.hpp
			bounds.hpp
			audio_clip.hpp
			audio_synth.h
			cook/asset_pipeline.hpp
			cook/default_processors.hpp
			qa_attestation.hpp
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
			memory/dynamic_bitset.hpp
			memory/lru_cache.hpp
			memory/small_vector.hpp
			memory/spsc_ring.hpp
			memory/string_map.hpp
			memory/context.hpp
			perf_config.hpp
			profile.hpp
			clock.hpp
			random/rng.hpp
			jobs/jobs.hpp
			vfs/async_vfs.hpp
			vfs/remote_stream.hpp
			rules/attribute_set.hpp
			rules/data_pipeline.hpp
			rules/patch_operation.hpp
			save/mod_bag_codec.hpp
			achievements.hpp
			asset_store.hpp
			format_adapters.hpp
			format/format.hpp
			sha256.hpp
			blake3.hpp
			crash_report.hpp
			zip/writer.hpp
		PUBLIC_LIBS
			engine::math
			engine::primitives
			engine::text_codecs
			engine::raii
			engine::io
			ankerl::unordered_dense
		PRIVATE_LIBS
			Threads::Threads
			engine::paths
			cgltf::cgltf
			minizip::minizip
			ZLIB::ZLIB
			wuffs::wuffs
			stb::stb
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

	engine_enable_pch(engine_core)
endif()

if(BUILD_TESTING AND TARGET engine::test_main AND CORE_BUILD_RUNTIME)
	find_package(Threads REQUIRED)
	if(NOT CMAKE_CROSSCOMPILING)
		add_test(NAME core_consumer COMMAND "${CMAKE_CTEST_COMMAND}"
			--build-and-test "${CMAKE_CURRENT_SOURCE_DIR}/tests/consumer" "${CMAKE_CURRENT_BINARY_DIR}/consumer"
			--build-generator "${CMAKE_GENERATOR}" --build-config "$<CONFIG>"
			--build-options "-DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER}"
			--test-command "${CMAKE_CTEST_COMMAND}" -C "$<CONFIG>" --output-on-failure)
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
			tests/primitives_types_test.cpp
			tests/vfs_test.cpp
			tests/runtime_utils_test.cpp
			tests/codecs_test.cpp
			tests/format_adapters.cpp
			tests/logging_memory.cpp
			tests/math_test.cpp
			tests/containers_test.cpp
			tests/i18n_test.cpp
		LIBS engine::core engine::archive engine::paths Threads::Threads
	)
	engine_enable_pch(engine_core_tests)
endif()
