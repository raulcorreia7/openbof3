find_package(Threads REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(OPENBOF3_ZSTD REQUIRED IMPORTED_TARGET libzstd)
find_path(GLM_INCLUDE_DIR glm/glm.hpp)

add_library(engine_core SHARED
	src/clock.cpp
	src/strings.cpp
	src/arena.cpp
	src/tlsf_pool.cpp
	src/rng.cpp
	src/jobs.cpp
	src/vfs.cpp
	src/asset_store.cpp
	src/format_adapters.cpp
	src/crash_report.cpp
)
add_library(engine::core ALIAS engine_core)
target_compile_features(engine_core PUBLIC cxx_std_23)
target_sources(engine_core PUBLIC
	FILE_SET HEADERS
	BASE_DIRS include
	FILES
		include/engine/core/types.hpp
		include/engine/core/strings.hpp
		include/engine/core/arena.hpp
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

if(OPENBOF3_TRACY)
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
		stb::stb
		qoi::qoi
		cgltf::cgltf
		pl_mpeg::pl_mpeg
		zip
		${CMAKE_DL_LIBS}
)

if(BUILD_TESTING)
	function(engine_core_test name source)
		add_executable(engine_core_${name}_test ${source})
		target_link_libraries(engine_core_${name}_test PRIVATE engine::core openbof3::test_main openbof3::warnings)
		add_test(NAME engine_core_${name} COMMAND engine_core_${name}_test)
	endfunction()

	engine_core_test(clock tests/clock.cpp)
	engine_core_test(types_strings tests/types_strings.cpp)
	engine_core_test(arena tests/arena.cpp)
	engine_core_test(rng tests/rng.cpp)
	engine_core_test(jobs tests/jobs.cpp)
	engine_core_test(vfs_assets tests/vfs_assets.cpp)
	engine_core_test(format_adapters tests/format_adapters.cpp)

	add_executable(engine_core_crash_report_test tests/crash_report_test.cpp)
	target_link_libraries(engine_core_crash_report_test PRIVATE engine::core zip openbof3::test_main openbof3::warnings)
	add_test(NAME engine_core_crash_report COMMAND engine_core_crash_report_test)
endif()
