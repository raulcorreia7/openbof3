# A format-specific drawing surface that works without a console, host or engine.
include("${CMAKE_CURRENT_LIST_DIR}/../../../engine/foundation/scalars.cmake")
add_library(bof3_video STATIC src/surface.cpp)
add_library(OpenBOF::Video ALIAS bof3_video)
add_library(bof3::video ALIAS bof3_video)
target_compile_features(bof3_video PUBLIC cxx_std_23)
set_target_properties(bof3_video PROPERTIES EXPORT_NAME Video POSITION_INDEPENDENT_CODE ON)
target_link_libraries(bof3_video PUBLIC $<BUILD_INTERFACE:foundation::scalars>)
target_sources(bof3_video PUBLIC FILE_SET HEADERS
	BASE_DIRS ../include
	FILES ../include/bof3/types.hpp ../include/bof3/video/surface.hpp ../include/bof3/video/texture_source.hpp)
if(TARGET openbof3::warnings)
	target_link_libraries(bof3_video PRIVATE $<BUILD_INTERFACE:openbof3::warnings>)
endif()
if(UNIX AND NOT APPLE AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
	target_compile_options(bof3_video PRIVATE -fno-gnu-unique)
endif()

if(BUILD_TESTING)
	add_executable(bof3_video_tests tests/surface_test.cpp)
	target_link_libraries(bof3_video_tests PRIVATE bof3::video)
	add_test(NAME bof3_video COMMAND bof3_video_tests)
endif()
if(OPENBOF_GAMEPLAY_BENCHMARK)
	add_executable(video_bench benchmarks/surface.cpp)
	target_link_libraries(video_bench PRIVATE bof3::video)
endif()

# The fourfold texture cache can exceed the default WebAssembly heap.
# Applications linking the library choose their own heap policy.
if(EMSCRIPTEN)
	foreach(program IN ITEMS bof3_video_tests video_bench)
		if(TARGET ${program})
			target_link_options(${program} PRIVATE -sALLOW_MEMORY_GROWTH=1)
		endif()
	endforeach()
endif()
