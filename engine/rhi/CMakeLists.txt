add_library(engine_rhi_null STATIC src/rhi_null.cpp)
add_library(engine::rhi_null ALIAS engine_rhi_null)
target_compile_features(engine_rhi_null PUBLIC cxx_std_23)
if(UNIX AND NOT APPLE AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
	target_compile_options(engine_rhi_null PRIVATE -fno-gnu-unique)
endif()
target_sources(engine_rhi_null PUBLIC
	FILE_SET HEADERS
	BASE_DIRS include
	FILES
		include/engine/rhi/rhi.hpp
)
target_link_libraries(engine_rhi_null
	PUBLIC
		engine::core
	PRIVATE
		openbof3::warnings
)

add_library(engine_rhi STATIC)
add_library(engine::rhi ALIAS engine_rhi)
add_library(openbof3::engine_rhi ALIAS engine_rhi)
target_compile_features(engine_rhi PUBLIC cxx_std_23)
target_sources(engine_rhi PUBLIC
	FILE_SET HEADERS
	BASE_DIRS include
	FILES
		include/engine/rhi/rhi.hpp
)

if(ENGINE_RHI_BACKEND STREQUAL "null")
	target_sources(engine_rhi PRIVATE src/rhi_null.cpp)
elseif(ENGINE_RHI_BACKEND STREQUAL "sdl_gpu" OR ENGINE_RHI_BACKEND STREQUAL "bgfx")
	find_package(PkgConfig REQUIRED)
	pkg_check_modules(ENGINE_SDL3 REQUIRED IMPORTED_TARGET sdl3)
	target_link_libraries(engine_rhi PRIVATE PkgConfig::ENGINE_SDL3)
	target_sources(engine_rhi PRIVATE src/rhi_${ENGINE_RHI_BACKEND}.cpp)
	if(ENGINE_RHI_BACKEND STREQUAL "bgfx")
		include("${PROJECT_SOURCE_DIR}/cmake/bgfx.cmake")
		target_link_libraries(engine_rhi PRIVATE bgfx bx)
	endif()
else()
	message(FATAL_ERROR "engine_rhi: unsupported ENGINE_RHI_BACKEND='${ENGINE_RHI_BACKEND}'. Supported: null, sdl_gpu, bgfx.")
endif()

target_link_libraries(engine_rhi
	PUBLIC
		engine::core
	PRIVATE
		openbof3::warnings
)

if(BUILD_TESTING AND (ENGINE_RHI_BACKEND STREQUAL "sdl_gpu" OR ENGINE_RHI_BACKEND STREQUAL "bgfx"))
	add_executable(engine_rhi_gpu_tests tests/gpu_render_test.cpp)
	target_link_libraries(engine_rhi_gpu_tests PRIVATE engine::rhi engine::slang openbof3::test_main openbof3::warnings)
	add_test(NAME engine_rhi_${ENGINE_RHI_BACKEND}_render COMMAND engine_rhi_gpu_tests)
endif()
