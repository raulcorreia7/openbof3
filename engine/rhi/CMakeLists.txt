# Both null-backend archives share one compilation of src/null/*.cpp.
add_library(engine_rhi_null_objects OBJECT
	src/null/device.cpp
	src/null/resources.cpp
	src/null/pipelines.cpp
	src/null/commands.cpp
)
target_compile_features(engine_rhi_null_objects PUBLIC cxx_std_23)
target_include_directories(engine_rhi_null_objects PRIVATE include)
if(UNIX AND NOT APPLE AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
	target_compile_options(engine_rhi_null_objects PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
endif()
target_link_libraries(engine_rhi_null_objects
	PRIVATE
		engine::base
		engine::primitives
		ankerl::unordered_dense
		engine::warnings
)

function(engine_configure_rhi_archive target)
	target_compile_features(${target} PUBLIC cxx_std_23)
	target_sources(${target} PUBLIC
		FILE_SET HEADERS
		BASE_DIRS include
		FILES
			include/engine/rhi.hpp
			include/engine/rhi/rhi.hpp
			include/engine/rhi/types.hpp
			include/engine/rhi/descriptors.hpp
	)
	target_link_libraries(${target}
		PUBLIC
			engine::base
		PRIVATE
			engine::warnings
			engine::primitives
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
	# Keep engine_rhi buildable with its own archive while compiling null objects once.
	target_sources(engine_rhi PRIVATE $<TARGET_OBJECTS:engine_rhi_null_objects>)
elseif(ENGINE_RHI_BACKEND STREQUAL "sdl_gpu")
	target_link_libraries(engine_rhi PRIVATE PkgConfig::ENGINE_SDL3)
	target_sources(engine_rhi PRIVATE
		src/sdl_gpu/device.cpp
		src/sdl_gpu/resources.cpp
		src/sdl_gpu/transfers.cpp
		src/sdl_gpu/pipelines.cpp
		src/sdl_gpu/compute.cpp
		src/sdl_gpu/swapchain.cpp
		src/sdl_gpu/commands.cpp
		src/sdl_gpu/draw_commands.cpp
	)
elseif(ENGINE_RHI_BACKEND STREQUAL "webgl2")
	if(NOT EMSCRIPTEN)
		message(FATAL_ERROR "engine_rhi: ENGINE_RHI_BACKEND='webgl2' requires Emscripten.")
	endif()
	target_sources(engine_rhi PRIVATE
		src/webgl2/device.cpp
		src/webgl2/resources.cpp
		src/webgl2/pipelines.cpp
		src/webgl2/commands.cpp
	)
else()
	message(FATAL_ERROR "engine_rhi: unsupported ENGINE_RHI_BACKEND='${ENGINE_RHI_BACKEND}'. Supported: null, sdl_gpu, webgl2.")
endif()

if(BUILD_TESTING)
	add_executable(engine_rhi_nextgen_tests tests/rhi_nextgen_test.cpp)
	target_link_libraries(engine_rhi_nextgen_tests PRIVATE engine::rhi engine::base engine::test_main engine::warnings)
	add_test(NAME engine_rhi_${ENGINE_RHI_BACKEND}_nextgen COMMAND engine_rhi_nextgen_tests)
endif()

if(BUILD_TESTING AND TARGET engine::slang AND ENGINE_RHI_BACKEND STREQUAL "sdl_gpu")
	add_executable(engine_rhi_gpu_tests tests/gpu_render_test.cpp)
	target_link_libraries(engine_rhi_gpu_tests PRIVATE engine::rhi engine::slang engine::test_main engine::warnings)
	add_test(NAME engine_rhi_${ENGINE_RHI_BACKEND}_render COMMAND engine_rhi_gpu_tests)
endif()
