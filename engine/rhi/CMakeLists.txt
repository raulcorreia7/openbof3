# Both null-backend archives share one rhi_null.cpp compilation.
add_library(engine_rhi_null_objects OBJECT src/rhi_null.cpp)
target_compile_features(engine_rhi_null_objects PUBLIC cxx_std_23)
target_include_directories(engine_rhi_null_objects PRIVATE include)
if(UNIX AND NOT APPLE AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
	target_compile_options(engine_rhi_null_objects PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
endif()
target_link_libraries(engine_rhi_null_objects
	PRIVATE
		engine::core
		foundation::base
		ankerl::unordered_dense
		engine::warnings
)

function(engine_configure_rhi_archive target)
	target_compile_features(${target} PUBLIC cxx_std_23)
	target_sources(${target} PUBLIC
		FILE_SET HEADERS
		BASE_DIRS include
		FILES
			include/engine/rhi/rhi.hpp
	)
	target_link_libraries(${target}
		PUBLIC
			engine::core
		PRIVATE
			engine::warnings
			foundation::base
			ankerl::unordered_dense
	)
endfunction()

add_library(engine_rhi_null STATIC $<TARGET_OBJECTS:engine_rhi_null_objects>)
add_library(engine::rhi_null ALIAS engine_rhi_null)
engine_configure_rhi_archive(engine_rhi_null)

add_library(engine_rhi STATIC)
add_library(engine::rhi ALIAS engine_rhi)
engine_configure_rhi_archive(engine_rhi)

if(ENGINE_RHI_BACKEND STREQUAL "null")
	# Keep engine_rhi buildable with its own archive while compiling rhi_null.cpp once.
	target_sources(engine_rhi PRIVATE $<TARGET_OBJECTS:engine_rhi_null_objects>)
elseif(ENGINE_RHI_BACKEND STREQUAL "sdl_gpu" OR ENGINE_RHI_BACKEND STREQUAL "bgfx")
	target_link_libraries(engine_rhi PRIVATE PkgConfig::ENGINE_SDL3)
	target_sources(engine_rhi PRIVATE
		src/${ENGINE_RHI_BACKEND}/device.cpp
		src/${ENGINE_RHI_BACKEND}/resources.cpp
		src/${ENGINE_RHI_BACKEND}/pipelines.cpp
		src/${ENGINE_RHI_BACKEND}/commands.cpp
	)
	if(ENGINE_RHI_BACKEND STREQUAL "bgfx")
		include("${PROJECT_SOURCE_DIR}/cmake/bgfx.cmake")
		target_link_libraries(engine_rhi PRIVATE bgfx bx)
	endif()
else()
	message(FATAL_ERROR "engine_rhi: unsupported ENGINE_RHI_BACKEND='${ENGINE_RHI_BACKEND}'. Supported: null, sdl_gpu, bgfx.")
endif()

if(BUILD_TESTING AND TARGET engine::slang AND (ENGINE_RHI_BACKEND STREQUAL "sdl_gpu" OR ENGINE_RHI_BACKEND STREQUAL "bgfx"))
	add_executable(engine_rhi_gpu_tests tests/gpu_render_test.cpp)
	target_link_libraries(engine_rhi_gpu_tests PRIVATE engine::rhi engine::slang engine::test_main engine::warnings)
	add_test(NAME engine_rhi_${ENGINE_RHI_BACKEND}_render COMMAND engine_rhi_gpu_tests)
endif()
