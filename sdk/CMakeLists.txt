cmake_minimum_required(VERSION 3.25)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
	project(OpenBOFGameSDK LANGUAGES NONE)
	include(CTest)
	set(OPENBOF_HEADLESS "" CACHE FILEPATH "Optional headless host for the installed SDK test")
elseif(TARGET openbof_headless AND NOT TARGET OpenBOF::Headless)
	set(OPENBOF_HEADLESS "$<TARGET_FILE:openbof_headless>")
endif()

if(NOT TARGET OpenBOF::GameSDK)
	add_subdirectory(abi)
endif()
install(TARGETS openbof_game_sdk EXPORT OpenBOF
	FILE_SET HEADERS DESTINATION include COMPONENT GameSDK
)
install(EXPORT OpenBOF NAMESPACE OpenBOF:: FILE OpenBOFTargets.cmake
	DESTINATION share/cmake/OpenBOF COMPONENT GameSDK
)

install(FILES cmake/OpenBOFConfig.cmake cmake/game.cmake
	DESTINATION share/cmake/OpenBOF COMPONENT GameSDK
)

if(BUILD_TESTING)
	set(consumer_platform)
	foreach(key IN ITEMS CMAKE_TOOLCHAIN_FILE CMAKE_SYSTEM_NAME CMAKE_SYSTEM_PROCESSOR CMAKE_C_COMPILER
			CMAKE_CXX_COMPILER CMAKE_RC_COMPILER CMAKE_SYSROOT ANDROID_ABI ANDROID_PLATFORM ANDROID_STL)
		if(DEFINED ${key} AND (CMAKE_CROSSCOMPILING OR CMAKE_TOOLCHAIN_FILE))
			list(APPEND consumer_platform "-D${key}=${${key}}")
		endif()
	endforeach()
	add_test(NAME sdk_external_c_game
		COMMAND "${CMAKE_COMMAND}"
			"-DCONSUMER_PLATFORM=${consumer_platform}"
			"-DGENERATOR=${CMAKE_GENERATOR}"
			"-DGENERATOR_PLATFORM=${CMAKE_GENERATOR_PLATFORM}"
			"-DGENERATOR_TOOLSET=${CMAKE_GENERATOR_TOOLSET}"
			"-DCROSS=${CMAKE_CROSSCOMPILING}"
			"-DHOST=${OPENBOF_HEADLESS}"
			"-DCLIENT=$<$<TARGET_EXISTS:openbof_client>:$<TARGET_FILE:openbof_client>>"
			"-DROOT=${PROJECT_BINARY_DIR}"
			"-DREQUIRE_HOST=$<TARGET_EXISTS:OpenBOF::Headless>"
			"-DCONFIG=$<CONFIG>"
			-P "${CMAKE_CURRENT_SOURCE_DIR}/tests/external.cmake"
	)
endif()

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
	return()
endif()

include(cmake/game.cmake)

set(_sdk_staged_inc "${CMAKE_CURRENT_BINARY_DIR}/include")
foreach(_h IN ITEMS types.hpp ecs.hpp game_api.hpp host_bridge.hpp menu_edit.hpp render.hpp ui.hpp)
	configure_file("${CMAKE_CURRENT_SOURCE_DIR}/cpp/${_h}" "${_sdk_staged_inc}/openbof/sdk/${_h}" COPYONLY)
endforeach()

add_library(openbof_sdk_api INTERFACE)
add_library(openbof::sdk_api ALIAS openbof_sdk_api)
target_compile_features(openbof_sdk_api INTERFACE cxx_std_23)
target_sources(openbof_sdk_api INTERFACE
	FILE_SET HEADERS
	BASE_DIRS "${_sdk_staged_inc}"
	FILES
		"${_sdk_staged_inc}/openbof/sdk/types.hpp"
		"${_sdk_staged_inc}/openbof/sdk/ecs.hpp"
		"${_sdk_staged_inc}/openbof/sdk/game_api.hpp"
		"${_sdk_staged_inc}/openbof/sdk/host_bridge.hpp"
		"${_sdk_staged_inc}/openbof/sdk/menu_edit.hpp"
)
target_link_libraries(openbof_sdk_api INTERFACE OpenBOF::GameSDK engine::sim engine::core engine::primitives)

if(TARGET engine_client)
	add_library(openbof_sdk_client INTERFACE)
	add_library(openbof::sdk_client ALIAS openbof_sdk_client)
	target_sources(openbof_sdk_client INTERFACE
		FILE_SET HEADERS
		BASE_DIRS "${_sdk_staged_inc}"
		FILES
			"${_sdk_staged_inc}/openbof/sdk/render.hpp"
			"${_sdk_staged_inc}/openbof/sdk/ui.hpp"
	)
	target_link_libraries(openbof_sdk_client INTERFACE openbof::sdk_api engine::client)
endif()

if(OPENBOF_BUILD_CONTENT)
	add_subdirectory(content)
endif()

add_library(openbof_sdk INTERFACE)
add_library(openbof::sdk ALIAS openbof_sdk)
target_link_libraries(openbof_sdk INTERFACE openbof::sdk_api)
