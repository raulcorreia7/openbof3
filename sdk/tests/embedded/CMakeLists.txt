cmake_minimum_required(VERSION 3.25)
project(OpenBOFEmbeddedGame LANGUAGES C CXX)

if(NOT DEFINED OPENBOF_SOURCE_DIR OR OPENBOF_SOURCE_DIR STREQUAL "")
	message(FATAL_ERROR "OPENBOF_SOURCE_DIR must point to the OpenBOF source tree")
endif()

set(OPENBOF_BUILD_BOF3 OFF CACHE BOOL "" FORCE)
set(OPENBOF_BUILD_SANDBOX OFF CACHE BOOL "" FORCE)
set(OPENBOF_BUILD_CLIENT OFF CACHE BOOL "" FORCE)
set(OPENBOF_BUILD_CONTENT OFF CACHE BOOL "" FORCE)
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
add_subdirectory("${OPENBOF_SOURCE_DIR}" openbof EXCLUDE_FROM_ALL)

set(external_example_dir "${OPENBOF_SOURCE_DIR}/sdk/tests/external")

openbof_add_game(embedded_sandbox
	"${OPENBOF_SOURCE_DIR}/games/sandbox/src/sandbox_game.cpp"
	PACK "${OPENBOF_SOURCE_DIR}/games/sandbox"
)
target_link_libraries(embedded_sandbox PRIVATE openbof3::sdk_api)

openbof_add_game(embedded_c_example
	"${external_example_dir}/game.c"
	PACK "${external_example_dir}"
)
target_compile_features(embedded_c_example PRIVATE c_std_11)

openbof_add_game(embedded_cpp_example
	"${external_example_dir}/game.cpp"
	PACK "${external_example_dir}"
)
target_compile_features(embedded_cpp_example PRIVATE cxx_std_17)

foreach(example IN ITEMS embedded_c_example embedded_cpp_example)
	get_target_property(links ${example} LINK_LIBRARIES)
	if(NOT links STREQUAL "OpenBOF::GameSDK")
		message(FATAL_ERROR "${example} unexpectedly links ${links}")
	endif()
endforeach()
get_target_property(links OpenBOF::GameSDK INTERFACE_LINK_LIBRARIES)
if(links)
	message(FATAL_ERROR "The C ABI unexpectedly pulls in ${links}")
endif()

enable_testing()
add_test(NAME embedded_sandbox_run
	COMMAND "${CMAKE_COMMAND}" --build "${CMAKE_BINARY_DIR}" --target embedded_sandbox_run
)
set_tests_properties(embedded_sandbox_run PROPERTIES
	PASS_REGULAR_EXPRESSION "headless_telemetry pack_id=sandbox[.]tc .*prototypes=3 .*steady_state_allocs=0"
)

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
set_tests_properties(embedded_sandbox_run embedded_c_example_run embedded_cpp_example_run
	PROPERTIES RESOURCE_LOCK openbof_embedded_build)
