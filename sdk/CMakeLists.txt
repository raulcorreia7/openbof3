cmake_minimum_required(VERSION 3.24)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
	project(OpenBOFGameSDK LANGUAGES NONE)
	include(CTest)
	set(OPENBOF_HEADLESS "" CACHE FILEPATH "Optional headless host for the installed SDK test")
elseif(TARGET openbof3_headless AND NOT TARGET OpenBOF::Headless)
	set(OPENBOF_HEADLESS "$<TARGET_FILE:openbof3_headless>")
endif()

add_library(openbof_game_sdk INTERFACE)
add_library(OpenBOF::GameSDK ALIAS openbof_game_sdk)
set_target_properties(openbof_game_sdk PROPERTIES EXPORT_NAME GameSDK)
target_sources(openbof_game_sdk INTERFACE
	FILE_SET HEADERS
	BASE_DIRS include ../engine/sim/include
	FILES include/openbof3/sdk/game_api.h ../engine/sim/include/engine/sim/game_api_abi.h
)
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
	add_test(NAME sdk_external_c_game
		COMMAND "${CMAKE_COMMAND}"
			"-DHOST=${OPENBOF_HEADLESS}"
			"-DCLIENT=$<$<TARGET_EXISTS:openbof3_client>:$<TARGET_FILE:openbof3_client>>"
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

add_library(openbof3_sdk_api INTERFACE)
add_library(openbof3::sdk_api ALIAS openbof3_sdk_api)
target_compile_features(openbof3_sdk_api INTERFACE cxx_std_23)
target_sources(openbof3_sdk_api INTERFACE
	FILE_SET HEADERS
	BASE_DIRS include
	FILES
		include/openbof3/sdk/types.hpp
		include/openbof3/sdk/pack.hpp
		include/openbof3/sdk/ecs.hpp
		include/openbof3/sdk/game_api.h
		include/openbof3/sdk/game_api.hpp
		include/openbof3/sdk/host_bridge.hpp
		include/openbof3/sdk/menu_edit.hpp
)
target_link_libraries(openbof3_sdk_api INTERFACE engine::sim engine::core foundation::base)

if(TARGET engine_client)
	add_library(openbof3_sdk_client INTERFACE)
	add_library(openbof3::sdk_client ALIAS openbof3_sdk_client)
	target_sources(openbof3_sdk_client INTERFACE
		FILE_SET HEADERS
		BASE_DIRS include
		FILES
			include/openbof3/sdk/render.hpp
			include/openbof3/sdk/ui.hpp
	)
	target_link_libraries(openbof3_sdk_client INTERFACE openbof3::sdk_api engine::client)
endif()

find_package(PkgConfig REQUIRED)
pkg_check_modules(SIMDJSON REQUIRED IMPORTED_TARGET simdjson)

add_subdirectory(pack)
add_subdirectory(modding)
if(OPENBOF_BUILD_BOF3 OR OPENBOF_BUILD_CONTENT)
	add_subdirectory(content)
endif()

add_library(openbof3_sdk INTERFACE)
add_library(openbof3::sdk ALIAS openbof3_sdk)
target_link_libraries(openbof3_sdk INTERFACE openbof3::sdk_api openbof3::sdk_pack openbof3::sdk_modding)
