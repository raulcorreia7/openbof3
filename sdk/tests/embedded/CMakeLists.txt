cmake_minimum_required(VERSION 3.24)
project(OpenBOFEmbeddedGame LANGUAGES CXX)

if(NOT DEFINED OPENBOF_SOURCE_DIR OR OPENBOF_SOURCE_DIR STREQUAL "")
	message(FATAL_ERROR "OPENBOF_SOURCE_DIR must point to the OpenBOF source tree")
endif()

set(OPENBOF_BUILD_BOF3 OFF CACHE BOOL "" FORCE)
set(OPENBOF_BUILD_SANDBOX OFF CACHE BOOL "" FORCE)
set(OPENBOF_BUILD_CLIENT OFF CACHE BOOL "" FORCE)
set(OPENBOF_BUILD_CONTENT OFF CACHE BOOL "" FORCE)
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
add_subdirectory("${OPENBOF_SOURCE_DIR}" openbof EXCLUDE_FROM_ALL)

openbof_add_game(embedded_sandbox
	"${OPENBOF_SOURCE_DIR}/games/sandbox/src/sandbox_game.cpp"
	PACK "${OPENBOF_SOURCE_DIR}/games/sandbox"
)

enable_testing()
add_test(NAME embedded_sandbox_run
	COMMAND "${CMAKE_COMMAND}" --build "${CMAKE_BINARY_DIR}" --target embedded_sandbox_run
)
set_tests_properties(embedded_sandbox_run PROPERTIES
	PASS_REGULAR_EXPRESSION "headless_telemetry pack_id=sandbox[.]tc .*prototypes=3 .*steady_state_allocs=0"
)
