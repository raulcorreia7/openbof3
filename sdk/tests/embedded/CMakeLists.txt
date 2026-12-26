cmake_minimum_required(VERSION 3.25)
project(EngineEmbeddedGame LANGUAGES C CXX)

if(NOT DEFINED ENGINE_SOURCE_DIR OR ENGINE_SOURCE_DIR STREQUAL "")
	message(FATAL_ERROR "ENGINE_SOURCE_DIR must point to the Engine source tree")
endif()

set(ENGINE_BUILD_CLIENT OFF CACHE BOOL "" FORCE)
set(ENGINE_BUILD_CONTENT OFF CACHE BOOL "" FORCE)
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
add_subdirectory("${ENGINE_SOURCE_DIR}" engine EXCLUDE_FROM_ALL)

set(external_example_dir "${ENGINE_SOURCE_DIR}/sdk/tests/external")

engine_add_game(embedded_c_example
	"${external_example_dir}/game.c"
	PACK "${external_example_dir}"
)
target_compile_features(embedded_c_example PRIVATE c_std_11)

engine_add_game(embedded_cpp_example
	"${external_example_dir}/game.cpp"
	PACK "${external_example_dir}"
)
target_compile_features(embedded_cpp_example PRIVATE cxx_std_17)

foreach(example IN ITEMS embedded_c_example embedded_cpp_example)
	get_target_property(links ${example} LINK_LIBRARIES)
	if(NOT links STREQUAL "Engine::GameSDK")
		message(FATAL_ERROR "${example} unexpectedly links ${links}")
	endif()
endforeach()
get_target_property(links Engine::GameSDK INTERFACE_LINK_LIBRARIES)
if(links)
	message(FATAL_ERROR "The C ABI unexpectedly pulls in ${links}")
endif()

enable_testing()
add_test(NAME embedded_c_example_run
	COMMAND "${CMAKE_COMMAND}" --build "${CMAKE_BINARY_DIR}" --target embedded_c_example_run
)
set_tests_properties(embedded_c_example_run PROPERTIES
	PASS_REGULAR_EXPRESSION "external game tick"
)

add_test(NAME embedded_cpp_example_run
	COMMAND "${CMAKE_COMMAND}" --build "${CMAKE_BINARY_DIR}" --target embedded_cpp_example_run
)
set_tests_properties(embedded_cpp_example_run PROPERTIES
	PASS_REGULAR_EXPRESSION "external cpp game tick"
)
# Each test builds and launches a target in the same nested build directory.
set_tests_properties(embedded_c_example_run embedded_cpp_example_run
	PROPERTIES RESOURCE_LOCK engine_embedded_build)
