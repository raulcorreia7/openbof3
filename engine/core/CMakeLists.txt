find_package(Threads REQUIRED)

add_library(engine_core SHARED
	src/time/clock.cpp
	src/text/strings.cpp
	src/diagnostics/log.cpp
	src/diagnostics/crash_report.cpp
	src/achievements/achievements.cpp
	src/arena/arena.cpp
	src/memory/memory_context.cpp
	src/memory/tlsf_pool.cpp
	src/random/rng.cpp
	src/jobs/jobs.cpp
	src/vfs/vfs.cpp
	src/assets/asset_store.cpp
	src/format/format_adapters.cpp
	src/format/image.cpp
	src/format/sha256.cpp
	src/format/ktx2.cpp
	src/format/gltf.cpp
	src/format/webm.cpp
	src/format/markdown.cpp
	src/dynlib/dynlib_common.cpp
)
add_library(engine::core ALIAS engine_core)
add_library(openbof::core ALIAS engine_core)
target_compile_features(engine_core PUBLIC cxx_std_23)
target_sources(engine_core PUBLIC
	FILE_SET HEADERS
	BASE_DIRS include
	FILES
		include/engine/core.hpp
		include/engine/core/types.hpp
		include/engine/core/audio_clip.hpp
		include/engine/core/audio_synth.h
		include/engine/core/strings.hpp
		include/engine/core/log.hpp
		include/engine/core/arena.hpp
		include/engine/core/slot_pool.hpp
		include/engine/core/spsc_ring.hpp
		include/engine/core/lru_cache.hpp
		include/engine/core/memory_context.hpp
		include/engine/core/perf_config.hpp
		include/engine/core/tlsf_pool.hpp
		include/engine/core/profile.hpp
		include/engine/core/clock.hpp
		include/engine/core/rng.hpp
		include/engine/core/jobs.hpp
		include/engine/core/vfs.hpp
		include/engine/core/asset_store.hpp
		include/engine/core/format_adapters.hpp
		include/engine/core/sha256.hpp
		include/engine/core/crash_report.hpp
		include/engine/core/achievements.hpp
		include/engine/core/menu_edit.hpp
		include/engine/core/dynlib.hpp
)
if(WIN32)
	target_sources(engine_core PRIVATE src/arena/arena_vm_win32.cpp src/dynlib/dynlib_win32.cpp)
elseif(UNIX)
	target_sources(engine_core PRIVATE src/arena/arena_vm_posix.cpp src/dynlib/dynlib_posix.cpp)
endif()
if(GLM_INCLUDE_DIR)
	target_include_directories(engine_core SYSTEM PUBLIC ${GLM_INCLUDE_DIR})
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
		foundation::base
		foundation::io
		Threads::Threads
		ankerl::unordered_dense
	PRIVATE
		engine::warnings
		foundation::paths
		PkgConfig::ENGINE_ZSTD
		PkgConfig::ENGINE_DAV1D
		PkgConfig::ENGINE_OPUS
		cgltf::cgltf
		md4c::md4c
		wuffs::wuffs
		stb::stb
		spdlog::spdlog
		${CMAKE_DL_LIBS}
)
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

if(BUILD_TESTING)
	add_executable(engine_core_tests)
	target_link_libraries(engine_core_tests PRIVATE engine::core foundation::host foundation::paths engine::test_main engine::warnings)
	if(ENGINE_PCH AND NOT CMAKE_DISABLE_PRECOMPILE_HEADERS AND NOT CMAKE_CXX_CLANG_TIDY)
		# Shared library uses -fPIC while test executable uses -fPIE, so GCC cannot REUSE_FROM engine_core.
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
	foreach(name IN ITEMS clock types_strings arena spsc_ring rng jobs vfs_assets format_adapters sha256 markdown logging_memory)
		add_doctest_source(engine_core_tests engine_core_${name} tests/${name}.cpp)
	endforeach()
	add_doctest_source(engine_core_tests engine_core_crash_report tests/crash_report_test.cpp)
	add_doctest_source(engine_core_tests engine_core_achievements tests/achievements_test.cpp)
	add_doctest_source(engine_core_tests engine_core_perf_primitives tests/perf_primitives_test.cpp)
endif()
