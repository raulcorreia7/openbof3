find_package(Threads REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(OPENBOF3_ZSTD REQUIRED IMPORTED_TARGET libzstd)
pkg_check_modules(OPENBOF3_DAV1D REQUIRED IMPORTED_TARGET dav1d)
pkg_check_modules(OPENBOF3_OPUS REQUIRED IMPORTED_TARGET opus)
pkg_check_modules(OPENBOF3_OPUSFILE REQUIRED IMPORTED_TARGET opusfile)
find_path(GLM_INCLUDE_DIR glm/glm.hpp)

add_library(engine_core SHARED
	src/clock.cpp
	src/strings.cpp
	src/log.cpp
	src/arena.cpp
	src/memory_context.cpp
	src/tlsf_pool.cpp
	src/rng.cpp
	src/jobs.cpp
	src/vfs.cpp
	src/asset_store.cpp
	src/format_adapters.cpp
	src/crash_report.cpp
	src/dynlib_common.cpp
)
add_library(engine::core ALIAS engine_core)
target_compile_features(engine_core PUBLIC cxx_std_23)
target_sources(engine_core PUBLIC
	FILE_SET HEADERS
	BASE_DIRS include
	FILES
		include/engine/core/types.hpp
		include/engine/core/strings.hpp
		include/engine/core/log.hpp
		include/engine/core/arena.hpp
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
		include/engine/core/crash_report.hpp
		include/engine/core/menu_edit.hpp
		include/engine/core/dynlib.hpp
)
if(WIN32)
	target_sources(engine_core PRIVATE src/arena_vm_win32.cpp src/dynlib_win32.cpp)
elseif(UNIX)
	target_sources(engine_core PRIVATE src/arena_vm_posix.cpp src/dynlib_posix.cpp)
endif()
if(GLM_INCLUDE_DIR)
	target_include_directories(engine_core SYSTEM PUBLIC ${GLM_INCLUDE_DIR})
endif()

if(ENABLE_TRACY)
	target_compile_definitions(engine_core PUBLIC ENGINE_ENABLE_TRACY=1)
endif()

if(OPENBOF3_ALLOCATOR STREQUAL "mimalloc" AND TARGET mimalloc-static)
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
		openbof3::warnings
		PkgConfig::OPENBOF3_ZSTD
		PkgConfig::OPENBOF3_DAV1D
		PkgConfig::OPENBOF3_OPUS
		PkgConfig::OPENBOF3_OPUSFILE
		stb::stb
		cgltf::cgltf
		PhysFS::PhysFS
		spdlog::spdlog
		ZLIB::ZLIB
		${CMAKE_DL_LIBS}
)
if(TARGET wuffs::wuffs)
	target_link_libraries(engine_core PRIVATE wuffs::wuffs)
	target_compile_definitions(engine_core PRIVATE ENGINE_HAS_WUFFS=1)
endif()
if(ENGINE_FASTGLTF_FOUND AND TARGET fastgltf::fastgltf)
	target_link_libraries(engine_core PRIVATE fastgltf::fastgltf)
	target_compile_definitions(engine_core PRIVATE ENGINE_HAS_FASTGLTF=1)
endif()
if(ENGINE_KTX_FOUND AND TARGET KTX::ktx)
	target_link_libraries(engine_core PRIVATE KTX::ktx)
	target_compile_definitions(engine_core PRIVATE ENGINE_HAS_KTX=1)
endif()

if(BUILD_TESTING)
	add_executable(engine_core_tests)
	target_link_libraries(engine_core_tests PRIVATE engine::core openbof3::test_main openbof3::warnings)
	foreach(name IN ITEMS clock types_strings arena rng jobs vfs_assets format_adapters logging_memory)
		add_doctest_source(engine_core_tests engine_core_${name} tests/${name}.cpp)
	endforeach()
	add_doctest_source(engine_core_tests engine_core_crash_report tests/crash_report_test.cpp)
	add_doctest_source(engine_core_tests engine_core_perf_primitives tests/perf_primitives_test.cpp)
endif()
