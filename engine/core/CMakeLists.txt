find_package(Threads REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(OPENBOF3_ZSTD REQUIRED IMPORTED_TARGET libzstd)
find_path(GLM_INCLUDE_DIR glm/glm.hpp)

add_library(engine_core SHARED
	src/clock.cpp
	src/strings.cpp
	src/arena.cpp
	src/rng.cpp
	src/jobs.cpp
	src/vfs.cpp
	src/asset_store.cpp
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
		include/engine/core/clock.hpp
		include/engine/core/rng.hpp
		include/engine/core/jobs.hpp
		include/engine/core/vfs.hpp
		include/engine/core/asset_store.hpp
)
if(UNIX)
	target_sources(engine_core PRIVATE src/arena_vm_posix.cpp)
endif()
if(GLM_INCLUDE_DIR)
	target_include_directories(engine_core SYSTEM PUBLIC ${GLM_INCLUDE_DIR})
endif()
target_link_libraries(engine_core
	PUBLIC
		foundation::base
		foundation::io
		Threads::Threads
	PRIVATE
		openbof3::warnings
		PkgConfig::OPENBOF3_ZSTD
)

if(BUILD_TESTING)
	function(engine_core_test name source)
		add_executable(engine_core_${name}_test ${source})
		target_link_libraries(engine_core_${name}_test PRIVATE engine::core openbof3::warnings)
		add_test(NAME engine_core_${name} COMMAND engine_core_${name}_test)
	endfunction()

	engine_core_test(clock tests/clock.cpp)
	engine_core_test(types_strings tests/types_strings.cpp)
	engine_core_test(arena tests/arena.cpp)
	engine_core_test(rng tests/rng.cpp)
	engine_core_test(jobs tests/jobs.cpp)
	engine_core_test(vfs_assets tests/vfs_assets.cpp)
endif()
