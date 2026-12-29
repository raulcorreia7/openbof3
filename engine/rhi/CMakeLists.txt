set(_engine_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")

if(ENGINE_BUILD_CLIENT AND ENABLE_SLANG)
	engine_library(engine_slang
		ALIAS engine::slang
		HEADER_BASE "${_engine_root}"
		SOURCES shader_compiler.cpp
		HEADERS shader_compiler.hpp
		PUBLIC_LIBS engine::core
		PRIVATE_LIBS PkgConfig::ENGINE_SHADERC
	)
endif()

# Both null-backend archives share one compilation of null/*.cpp.
engine_library(engine_rhi_null_objects
	TYPE OBJECT
	SOURCES
		null/device.cpp
		null/resources.cpp
		null/pipelines.cpp
		null/commands.cpp
	PRIVATE_LIBS
		engine::core
		engine::primitives
		ankerl::unordered_dense
)
target_include_directories(engine_rhi_null_objects PRIVATE "${_engine_root}")

set(_rhi_headers rhi.hpp types.hpp descriptors.hpp)

engine_library(engine_rhi_null
	ALIAS engine::rhi_null
	HEADER_BASE "${_engine_root}"
	SOURCES $<TARGET_OBJECTS:engine_rhi_null_objects>
	HEADERS ${_rhi_headers}
	PUBLIC_LIBS engine::primitives engine::math
	PRIVATE_LIBS engine::core ankerl::unordered_dense
)

engine_library(engine_rhi
	ALIAS engine::rhi
	HEADER_BASE "${_engine_root}"
	HEADERS ${_rhi_headers}
	PUBLIC_LIBS engine::primitives engine::math
	PRIVATE_LIBS engine::core ankerl::unordered_dense
)

if(ENGINE_RHI_BACKEND STREQUAL "null")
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
	engine_test(engine_rhi_nextgen_tests
		TEST_NAME engine_rhi_${ENGINE_RHI_BACKEND}_nextgen
		SOURCES tests/rhi_nextgen_test.cpp
		LIBS engine::rhi engine::core
	)
endif()

if(BUILD_TESTING AND TARGET engine::slang AND ENGINE_RHI_BACKEND STREQUAL "sdl_gpu")
	engine_test(engine_rhi_gpu_tests
		TEST_NAME engine_rhi_${ENGINE_RHI_BACKEND}_render
		SOURCES tests/gpu_render_test.cpp
		LIBS engine::rhi engine::slang
	)
endif()
