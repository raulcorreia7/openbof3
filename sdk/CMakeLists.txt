add_library(openbof3_sdk_api INTERFACE)
add_library(openbof3::sdk_api ALIAS openbof3_sdk_api)
target_compile_features(openbof3_sdk_api INTERFACE cxx_std_23)
target_sources(openbof3_sdk_api INTERFACE
	FILE_SET HEADERS
	BASE_DIRS include
	FILES
		include/openbof3/sdk/types.hpp
)
target_link_libraries(openbof3_sdk_api INTERFACE engine::core foundation::base)

add_subdirectory(content)
