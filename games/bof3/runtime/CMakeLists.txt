# BOF3 PSX runtime layer: PsyQ compatibility headers, non-GPU runtime, and GPU primitives.
# Engine, hosts, and SDK targets never depend on or include anything from here.

add_subdirectory("${PROJECT_SOURCE_DIR}/third_party" "${CMAKE_CURRENT_BINARY_DIR}/third_party")

# Clean-room fixed-width PsyQ compatibility headers (header-only INTERFACE target).
add_library(psyq_compat INTERFACE)
target_include_directories(psyq_compat SYSTEM INTERFACE
	$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/psyq>
)

file(GLOB _psx_runtime_sources CONFIGURE_DEPENDS
	"${CMAKE_CURRENT_SOURCE_DIR}/bus/*.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/cdrom/*.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/kernel/*.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/memcard/*.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/spu/*.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/state/*.cpp"
)
list(FILTER _psx_runtime_sources EXCLUDE REGEX "(/tests/|/spu/libsnd\\.c$)")

if(_psx_runtime_sources)
	add_library(bof3_psx_runtime STATIC ${_psx_runtime_sources})
	set_target_properties(bof3_psx_runtime PROPERTIES
		CXX_STANDARD 23
		CXX_STANDARD_REQUIRED ON
		CXX_EXTENSIONS OFF
		POSITION_INDEPENDENT_CODE ON
	)
	target_include_directories(bof3_psx_runtime PUBLIC
		"${PROJECT_SOURCE_DIR}"
		"${CMAKE_CURRENT_SOURCE_DIR}"
	)
	target_link_libraries(bof3_psx_runtime
		PUBLIC engine::core
		PRIVATE bof3::formats minicoro sha1 ankerl::unordered_dense
	)
	if(TARGET psx_backend_headers)
		target_link_libraries(bof3_psx_runtime PRIVATE psx_backend_headers)
	endif()
	if(WIN32 AND NOT MSVC)
		target_compile_options(bof3_psx_runtime PRIVATE -Wno-array-bounds)
	endif()
	if(UNIX AND NOT APPLE AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
		target_compile_options(bof3_psx_runtime PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
	endif()
else()
	message(STATUS "bof3_psx_runtime: waiting for games/bof3/runtime/**/*.cpp")
endif()

file(GLOB _psx_gpu_sources CONFIGURE_DEPENDS
	"${CMAKE_CURRENT_SOURCE_DIR}/gpu/*.cpp"
)
list(FILTER _psx_gpu_sources EXCLUDE REGEX "/tests/")

if(_psx_gpu_sources)
	add_library(bof3_psx_gpu STATIC ${_psx_gpu_sources})
	set_target_properties(bof3_psx_gpu PROPERTIES
		CXX_STANDARD 23
		CXX_STANDARD_REQUIRED ON
		CXX_EXTENSIONS OFF
		POSITION_INDEPENDENT_CODE ON
	)
	target_include_directories(bof3_psx_gpu PUBLIC
		"${PROJECT_SOURCE_DIR}"
		"${CMAKE_CURRENT_SOURCE_DIR}"
	)
	target_link_libraries(bof3_psx_gpu
		PUBLIC engine::core
	)
	if(TARGET bof3_psx_runtime)
		target_link_libraries(bof3_psx_gpu PUBLIC bof3_psx_runtime)
	endif()
	if(TARGET psx_backend_headers)
		target_link_libraries(bof3_psx_gpu PRIVATE psx_backend_headers)
	endif()
	if(WIN32 AND NOT MSVC)
		target_compile_options(bof3_psx_gpu PRIVATE -Wno-array-bounds)
	endif()
	if(UNIX AND NOT APPLE AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
		target_compile_options(bof3_psx_gpu PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
	endif()
else()
	message(STATUS "bof3_psx_gpu: waiting for games/bof3/runtime/gpu/*.cpp")
endif()
