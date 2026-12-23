add_library(openbof_game_sdk INTERFACE)
add_library(OpenBOF::GameSDK ALIAS openbof_game_sdk)
set_target_properties(openbof_game_sdk PROPERTIES EXPORT_NAME GameSDK)
target_sources(openbof_game_sdk INTERFACE
	FILE_SET HEADERS
	BASE_DIRS include
	FILES include/contract/game_module.hpp include/openbof/contract.hpp include/openbof/sdk/game_api.h include/engine/sim/game_api_abi.h
)
