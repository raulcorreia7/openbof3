cmake_minimum_required(VERSION 3.24)
project(OpenBOF3 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

include(CTest)
include(cmake/entt.cmake)

add_subdirectory(engine/foundation)
add_subdirectory(engine/core)
add_subdirectory(sdk/content)

if(BUILD_TESTING)
	add_test(
		NAME openbof3_layer_hygiene
		COMMAND ${CMAKE_COMMAND} -DROOT=${CMAKE_CURRENT_SOURCE_DIR} -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/CheckLayerHygiene.cmake
	)
endif()
