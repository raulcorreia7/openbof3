cmake_minimum_required(VERSION 3.25)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
	project(EngineGameSDK LANGUAGES NONE)
	include(CTest)
	set(ENGINE_HEADLESS "" CACHE FILEPATH "Optional headless host for the installed SDK test")
elseif(TARGET host_headless AND NOT TARGET Engine::Headless)
	set(ENGINE_HEADLESS "$<TARGET_FILE:host_headless>")
endif()

if(NOT TARGET Engine::GameSDK)
	add_subdirectory(abi)
endif()
install(TARGETS engine_game_sdk EXPORT EngineSDK
	FILE_SET HEADERS DESTINATION include COMPONENT GameSDK
)
install(EXPORT EngineSDK NAMESPACE Engine:: FILE EngineSDKTargets.cmake
	DESTINATION share/cmake/EngineSDK COMPONENT GameSDK
)

install(FILES cmake/EngineSDKConfig.cmake cmake/game.cmake
	DESTINATION share/cmake/EngineSDK COMPONENT GameSDK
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
			"-DHOST=${ENGINE_HEADLESS}"
			"-DCLIENT=$<$<TARGET_EXISTS:host_desktop>:$<TARGET_FILE:host_desktop>>"
			"-DROOT=${PROJECT_BINARY_DIR}"
			"-DREQUIRE_HOST=$<TARGET_EXISTS:Engine::Headless>"
			"-DCONFIG=$<CONFIG>"
			-P "${CMAKE_CURRENT_SOURCE_DIR}/tests/external.cmake"
	)
endif()

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
	return()
endif()

include(cmake/game.cmake)

set(_sdk_staged_inc "${CMAKE_CURRENT_BINARY_DIR}/include")
foreach(_h IN ITEMS types.hpp runtime.hpp game_api.hpp host_bridge.hpp render.hpp ui.hpp)
	configure_file("${CMAKE_CURRENT_SOURCE_DIR}/cpp/${_h}" "${_sdk_staged_inc}/sdk/${_h}" COPYONLY)
endforeach()

engine_library(engine_sdk_api
	TYPE INTERFACE
	ALIAS sdk::api
	HEADER_BASE "${_sdk_staged_inc}"
	HEADERS
		"${_sdk_staged_inc}/sdk/types.hpp"
		"${_sdk_staged_inc}/sdk/runtime.hpp"
		"${_sdk_staged_inc}/sdk/game_api.hpp"
		"${_sdk_staged_inc}/sdk/host_bridge.hpp"
	PUBLIC_LIBS Engine::GameSDK engine::sim engine::core engine::primitives
)

if(TARGET engine_client)
	engine_library(engine_sdk_client
		TYPE INTERFACE
		ALIAS sdk::client
		HEADER_BASE "${_sdk_staged_inc}"
		HEADERS
			"${_sdk_staged_inc}/sdk/render.hpp"
			"${_sdk_staged_inc}/sdk/ui.hpp"
		PUBLIC_LIBS sdk::api engine::client
	)
endif()

if(ENGINE_BUILD_CONTENT)
	add_subdirectory(content)
endif()

engine_library(engine_sdk
	TYPE INTERFACE
	ALIAS sdk::sdk
	PUBLIC_LIBS sdk::api
)
