add_library(openbof3_sdk_pack STATIC
	src/pack.cpp
)
add_library(openbof3::sdk_pack ALIAS openbof3_sdk_pack)
target_compile_features(openbof3_sdk_pack PUBLIC cxx_std_23)
target_sources(openbof3_sdk_pack PUBLIC
	FILE_SET HEADERS
	BASE_DIRS ${PROJECT_SOURCE_DIR}/sdk/include
	FILES
		${PROJECT_SOURCE_DIR}/sdk/include/openbof3/sdk/pack.hpp
)
target_link_libraries(openbof3_sdk_pack
	PUBLIC
		openbof3::sdk_api
		foundation::io
		engine::core
	PRIVATE
		tomlplusplus::tomlplusplus
		openbof3::warnings
)

if(BUILD_TESTING)
	add_executable(openbof3_sdk_pack_test tests/pack_test.cpp)
	target_link_libraries(openbof3_sdk_pack_test PRIVATE openbof3::sdk_pack openbof3::sdk_client openbof3::test_main openbof3::warnings)
	add_test(NAME openbof3_sdk_pack COMMAND openbof3_sdk_pack_test)

	add_executable(sdk_pack_compat_test tests/pack_compat_test.cpp)
	target_link_libraries(sdk_pack_compat_test PRIVATE openbof3::sdk_pack foundation::host openbof3::test_main openbof3::warnings)
	add_test(NAME sdk_pack_compat COMMAND sdk_pack_compat_test)
endif()
