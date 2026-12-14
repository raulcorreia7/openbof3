cmake_minimum_required(VERSION 3.24)
project(OpenBOF3 VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_BUILD_RPATH_USE_ORIGIN ON)
set(CMAKE_VERIFY_INTERFACE_HEADER_SETS ON)

option(ENGINE_STATIC_GAME "Statically link game module instead of dynamic game.so" OFF)
option(OPENBOF3_STRICT_WARNINGS "Treat compiler warnings as errors" ON)
set(OPENBOF3_RHI_BACKEND "null" CACHE STRING "RHI link-seam backend: null | vulkan | dx12")
option(OPENBOF3_ENABLE_SLANG "Enable engine::slang shader compilation and PSO cache seam" ON)
option(OPENBOF3_TRACY "Enable Tracy profiler instrumentation macros" OFF)

add_library(openbof3_warnings INTERFACE)
add_library(openbof3::warnings ALIAS openbof3_warnings)
target_compile_options(openbof3_warnings INTERFACE
	$<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wall -Wextra -Wconversion -Wsign-conversion>
	$<$<AND:$<BOOL:${OPENBOF3_STRICT_WARNINGS}>,$<CXX_COMPILER_ID:GNU,Clang,AppleClang>>:-Werror>
	$<$<CXX_COMPILER_ID:MSVC>:/W4>
	$<$<AND:$<BOOL:${OPENBOF3_STRICT_WARNINGS}>,$<CXX_COMPILER_ID:MSVC>>:/WX>
)

include(CTest)
include(cmake/entt.cmake)
include(cmake/tomlplusplus.cmake)
include(cmake/luau.cmake)
include(cmake/unordered_dense.cmake)
include(cmake/nanobench.cmake)
include(cmake/stb.cmake)
include(cmake/qoi.cmake)
include(cmake/cgltf.cmake)
include(cmake/pl_mpeg.cmake)
include(cmake/allocators.cmake)
if(BUILD_TESTING)
	include(cmake/doctest.cmake)
endif()

add_subdirectory(engine/foundation)
add_subdirectory(engine/core)
add_subdirectory(engine/sim)
add_subdirectory(engine/rhi)
if(OPENBOF3_ENABLE_SLANG)
	add_subdirectory(engine/slang)
endif()
add_subdirectory(engine/client)
add_subdirectory(engine/hosts/headless)
add_subdirectory(sdk)
add_subdirectory(games/sandbox)
add_subdirectory(games/bof3)
add_subdirectory(games/bof3/legacy)
add_subdirectory(benchmarks)

if(BUILD_TESTING)
	add_test(
		NAME openbof3_layer_hygiene
		COMMAND ${CMAKE_COMMAND} -DROOT=${CMAKE_CURRENT_SOURCE_DIR} -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/CheckLayerHygiene.cmake
	)
endif()
