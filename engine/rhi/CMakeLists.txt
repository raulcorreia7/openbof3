set(_engine_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")

if(OPENBOF_BUILD_CLIENT AND ENABLE_SLANG)
	add_library(engine_slang STATIC
		shader_compiler.cpp
	)
	add_library(engine::slang ALIAS engine_slang)
	target_compile_features(engine_slang PUBLIC cxx_std_23)
	target_sources(engine_slang PUBLIC
		FILE_SET HEADERS
		BASE_DIRS "${_engine_root}"
		FILES
			shader_compiler.hpp
	)
	target_link_libraries(engine_slang
		PUBLIC
			engine::core
		PRIVATE
			engine::warnings
			PkgConfig::ENGINE_SHADERC
	)
endif()

# Both null-backend archives share one compilation of null/*.cpp.
add_library(engine_rhi_null_objects OBJECT
	null/device.cpp
	null/resources.cpp
	null/pipelines.cpp
	null/commands.cpp
)
target_compile_features(engine_rhi_null_objects PUBLIC cxx_std_23)
target_include_directories(engine_rhi_null_objects PRIVATE "${_engine_root}")
if(UNIX AND NOT APPLE AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
	target_compile_options(engine_rhi_null_objects PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
endif()
target_link_libraries(engine_rhi_null_objects
	PRIVATE
		engine::core
		engine::primitives
		ankerl::unordered_dense
		engine::warnings
)

function(engine_configure_rhi_archive target)
	target_compile_features(${target} PUBLIC cxx_std_23)
	target_sources(${target} PUBLIC
		FILE_SET HEADERS
		BASE_DIRS "${_engine_root}"
		FILES
			rhi.hpp
			types.hpp
			descriptors.hpp
	)
	target_link_libraries(${target}
		PUBLIC
			engine::core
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
		sdl_gpu/device.cpp
		sdl_gpu/resources.cpp
		sdl_gpu/transfers.cpp
		sdl_gpu/pipelines.cpp
		sdl_gpu/compute.cpp
		sdl_gpu/swapchain.cpp
		sdl_gpu/commands.cpp
		sdl_gpu/draw_commands.cpp
	)
elseif(ENGINE_RHI_BACKEND STREQUAL "webgl2")
	if(NOT EMSCRIPTEN)
		message(FATAL_ERROR "engine_rhi: ENGINE_RHI_BACKEND='webgl2' requires Emscripten.")
	endif()
	target_sources(engine_rhi PRIVATE
		webgl2/device.cpp
		webgl2/resources.cpp
		webgl2/pipelines.cpp
		webgl2/commands.cpp
	)
else()
	message(FATAL_ERROR "engine_rhi: unsupported ENGINE_RHI_BACKEND='${ENGINE_RHI_BACKEND}'. Supported: null, sdl_gpu, webgl2.")
endif()

if(BUILD_TESTING)
	add_executable(engine_rhi_nextgen_tests tests/rhi_nextgen_test.cpp)
	target_link_libraries(engine_rhi_nextgen_tests PRIVATE engine::rhi engine::core engine::test_main engine::warnings)
	add_test(NAME engine_rhi_${ENGINE_RHI_BACKEND}_nextgen COMMAND engine_rhi_nextgen_tests)
endif()

if(BUILD_TESTING AND TARGET engine::slang AND ENGINE_RHI_BACKEND STREQUAL "sdl_gpu")
	add_executable(engine_rhi_gpu_tests tests/gpu_render_test.cpp)
	target_link_libraries(engine_rhi_gpu_tests PRIVATE engine::rhi engine::slang engine::test_main engine::warnings)
	add_test(NAME engine_rhi_${ENGINE_RHI_BACKEND}_render COMMAND engine_rhi_gpu_tests)
endif()
