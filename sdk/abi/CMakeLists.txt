set(_abi_staged_inc "${CMAKE_CURRENT_BINARY_DIR}/include")
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/game_module.hpp" "${_abi_staged_inc}/contract/game_module.hpp" COPYONLY)
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/mount_provider.h" "${_abi_staged_inc}/contract/mount_provider.h" COPYONLY)
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/contract.hpp" "${_abi_staged_inc}/sdk/contract.hpp" COPYONLY)
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/game_api.h" "${_abi_staged_inc}/sdk/game_api.h" COPYONLY)
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/game_api_abi.h" "${_abi_staged_inc}/engine/sim/game_api_abi.h" COPYONLY)
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/render_world_abi.h" "${_abi_staged_inc}/engine/sim/render_world_abi.h" COPYONLY)

add_library(engine_game_sdk INTERFACE)
add_library(Engine::GameSDK ALIAS engine_game_sdk)
set_target_properties(engine_game_sdk PROPERTIES EXPORT_NAME GameSDK)
target_sources(engine_game_sdk INTERFACE
	FILE_SET HEADERS
	BASE_DIRS "${_abi_staged_inc}"
	FILES
		"${_abi_staged_inc}/contract/game_module.hpp"
		"${_abi_staged_inc}/contract/mount_provider.h"
		"${_abi_staged_inc}/sdk/contract.hpp"
		"${_abi_staged_inc}/sdk/game_api.h"
		"${_abi_staged_inc}/engine/sim/game_api_abi.h"
		"${_abi_staged_inc}/engine/sim/render_world_abi.h"
)
