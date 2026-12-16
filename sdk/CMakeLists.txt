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

find_package(PkgConfig REQUIRED)
pkg_check_modules(SIMDJSON REQUIRED IMPORTED_TARGET simdjson)

add_subdirectory(pack)
add_subdirectory(modding)
add_subdirectory(content)

add_library(openbof3_sdk INTERFACE)
add_library(openbof3::sdk ALIAS openbof3_sdk)
target_link_libraries(openbof3_sdk INTERFACE openbof3::sdk_api openbof3::sdk_pack openbof3::sdk_modding)
