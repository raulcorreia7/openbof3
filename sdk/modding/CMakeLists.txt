add_library(openbof3_sdk_modding_data STATIC
	src/portable/data/prototype_registry.cpp
	src/portable/data/prototype_toml.cpp
)
add_library(openbof3::sdk_modding_data ALIAS openbof3_sdk_modding_data)
target_sources(openbof3_sdk_modding_data PUBLIC
	FILE_SET HEADERS
	BASE_DIRS include
	FILES
		include/openbof3/modding/string_map.hpp
		include/openbof3/modding/validation.hpp
		include/openbof3/modding/prototype_registry.hpp
)
target_link_libraries(openbof3_sdk_modding_data
	PUBLIC
		foundation::base
		ankerl::unordered_dense
	PRIVATE
		tomlplusplus::tomlplusplus
		openbof3::warnings
)

add_library(openbof3_sdk_modding_package STATIC
	src/portable/package/package.cpp
)
add_library(openbof3::sdk_modding_package ALIAS openbof3_sdk_modding_package)
target_sources(openbof3_sdk_modding_package PUBLIC
	FILE_SET HEADERS
	BASE_DIRS include
	FILES
		include/openbof3/modding/package.hpp
)
target_link_libraries(openbof3_sdk_modding_package
	PUBLIC
		openbof3::sdk_modding_data
		openbof3::sdk_pack
		foundation::io
	PRIVATE
		openbof3::warnings
)

add_library(openbof3_sdk_modding_host STATIC src/host/package_host.cpp)
add_library(openbof3::sdk_modding_host ALIAS openbof3_sdk_modding_host)
target_sources(openbof3_sdk_modding_host PUBLIC
	FILE_SET HEADERS BASE_DIRS include FILES include/openbof3/modding/package_host.hpp
)
target_link_libraries(openbof3_sdk_modding_host
	PUBLIC openbof3::sdk_modding_package
	PRIVATE foundation::host foundation::paths openbof3::warnings
)

add_library(openbof3_sdk_modding STATIC
	src/runtime/prototype_luau.cpp
	src/runtime/custom_area.cpp
	src/runtime/mod_runtime.cpp
	src/registry/hook_registry.cpp
	src/registry/trigger_registry.cpp
	src/loader/mod_loader.cpp
)
add_library(openbof3::sdk_modding ALIAS openbof3_sdk_modding)
add_library(openbof::modding ALIAS openbof3_sdk_modding)
target_sources(openbof3_sdk_modding PUBLIC
	FILE_SET HEADERS
	BASE_DIRS include
	FILES
		include/openbof3/modding/modding.hpp
		include/openbof3/modding/prototype_luau.hpp
		include/openbof3/modding/hook_registry.hpp
		include/openbof3/modding/trigger_registry.hpp
		include/openbof3/modding/mod_loader.hpp
		include/openbof3/modding/mod_runtime.hpp
		include/openbof3/modding/custom_area.hpp
)
target_link_libraries(openbof3_sdk_modding
	PUBLIC
		openbof3::sdk_modding_data
		openbof3::sdk_modding_host
		openbof3::sdk_pack
		openbof3::sdk_api
		engine::sim
		foundation::io
	PRIVATE
		openbof3::warnings
)

foreach(target IN ITEMS openbof3_sdk_modding_data openbof3_sdk_modding_package openbof3_sdk_modding_host openbof3_sdk_modding)
	target_compile_features(${target} PUBLIC cxx_std_23)
	if(UNIX AND NOT APPLE AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
		target_compile_options(${target} PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
	endif()
endforeach()

if(BUILD_TESTING)
	add_executable(sdk_modding_data_tests)
	target_link_libraries(sdk_modding_data_tests
		PRIVATE
			openbof3::sdk_modding_data
			openbof3::test_main
			openbof3::warnings
	)
	add_doctest_source(sdk_modding_data_tests sdk_modding_prototype_registry tests/prototype_registry_test.cpp)

	add_executable(sdk_modding_package_tests)
	target_link_libraries(sdk_modding_package_tests
		PRIVATE
			openbof3::sdk_modding_package
			openbof3::test_main
			openbof3::warnings
	)
	add_doctest_source(sdk_modding_package_tests sdk_modding_package_read tests/package_read_test.cpp)

	add_executable(sdk_modding_tests)
	target_include_directories(sdk_modding_tests PRIVATE "${PROJECT_SOURCE_DIR}/sdk/tests/include")
	target_link_libraries(sdk_modding_tests
		PRIVATE
			openbof3::sdk_modding
			foundation::host
			openbof3::test_main
			openbof3::warnings
	)
	add_doctest_source(sdk_modding_tests sdk_modding_hooks_triggers tests/hooks_triggers_test.cpp)
	add_doctest_source(sdk_modding_tests sdk_modding_trigger_lifetime tests/trigger_lifetime_test.cpp)
	add_doctest_source(sdk_modding_tests sdk_modding_two_stage_loader tests/two_stage_loader_test.cpp)
	add_doctest_source(sdk_modding_tests sdk_modding_transaction tests/transaction_test.cpp)
	add_doctest_source(sdk_modding_tests sdk_modding_mod_runtime tests/mod_runtime_test.cpp)
	add_doctest_source(sdk_modding_tests sdk_modding_custom_area tests/custom_area_test.cpp)
	add_doctest_source(sdk_modding_tests sdk_modding_unlocked_scale tests/unlocked_scale_test.cpp)

	find_package(Python3 COMPONENTS Interpreter)
	if(Python3_Interpreter_FOUND AND Python3_VERSION VERSION_GREATER_EQUAL "3.11")
		add_test(
			NAME openbof_cook_tests
			COMMAND ${Python3_EXECUTABLE} -B -m unittest discover -s ${PROJECT_SOURCE_DIR}/tools/cook/tests -p "test_*.py" -v
		)
	endif()
endif()
