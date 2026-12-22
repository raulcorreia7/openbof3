add_library(openbof_sdk_pack STATIC
	src/pack.cpp
	src/pack_toml.cpp
	src/pack_resolve.cpp
	src/cook_manifest.cpp
)
add_library(openbof::sdk_pack ALIAS openbof_sdk_pack)
target_compile_features(openbof_sdk_pack PUBLIC cxx_std_23)
target_sources(openbof_sdk_pack PUBLIC
	FILE_SET HEADERS
	BASE_DIRS ${PROJECT_SOURCE_DIR}/sdk/include
	FILES
		${PROJECT_SOURCE_DIR}/sdk/include/openbof/sdk/pack.hpp
)
target_link_libraries(openbof_sdk_pack
	PUBLIC
		engine::primitives
		engine::io
	PRIVATE
		ankerl::unordered_dense
		tomlplusplus::tomlplusplus
		PkgConfig::SIMDJSON
		engine::warnings
)
if(UNIX AND NOT APPLE)
	target_compile_options(openbof_sdk_pack PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
endif()

if(BUILD_TESTING)
	find_package(Python3 REQUIRED COMPONENTS Interpreter)
	add_executable(sdk_pack_tests tests/pack_test.cpp)
	target_link_libraries(sdk_pack_tests PRIVATE openbof::sdk_pack engine::base engine::platform engine::test_main engine::warnings)
	add_test(NAME sdk_pack_tests COMMAND sdk_pack_tests)
	set_tests_properties(sdk_pack_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")
	add_test(NAME test_migrate_pack COMMAND ${Python3_EXECUTABLE} -B
		${PROJECT_SOURCE_DIR}/tools/tests/test_migrate_pack.py)
endif()
