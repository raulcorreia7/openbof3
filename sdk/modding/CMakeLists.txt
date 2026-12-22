add_library(openbof_sdk_modding_data STATIC
	src/portable/data/prototype.cpp
	src/portable/data/prototype_schemas.cpp
	src/portable/data/prototype_validation.cpp
	src/portable/data/prototype_registry.cpp
	src/portable/data/prototype_toml.cpp
)
add_library(openbof::sdk_modding_data ALIAS openbof_sdk_modding_data)
target_sources(openbof_sdk_modding_data PUBLIC
	FILE_SET HEADERS
	BASE_DIRS include
	FILES
		include/openbof/modding/string_map.hpp
		include/openbof/modding/validation.hpp
		include/openbof/modding/prototype_registry.hpp
)
target_link_libraries(openbof_sdk_modding_data
	PUBLIC
		engine::primitives
		ankerl::unordered_dense
	PRIVATE
		tomlplusplus::tomlplusplus
		engine::warnings
)

add_library(openbof_sdk_modding_package STATIC
	src/portable/package/package.cpp
)
add_library(openbof::sdk_modding_package ALIAS openbof_sdk_modding_package)
target_sources(openbof_sdk_modding_package PUBLIC
	FILE_SET HEADERS
	BASE_DIRS include
	FILES
		include/openbof/modding/package.hpp
)
target_link_libraries(openbof_sdk_modding_package
	PUBLIC
		openbof::sdk_modding_data
		openbof::sdk_pack
		engine::io
	PRIVATE
		engine::warnings
)

add_library(openbof_sdk_modding_host STATIC src/host/package_host.cpp)
add_library(openbof::sdk_modding_host ALIAS openbof_sdk_modding_host)
target_sources(openbof_sdk_modding_host PUBLIC
	FILE_SET HEADERS BASE_DIRS include FILES include/openbof/modding/package_host.hpp
)
target_link_libraries(openbof_sdk_modding_host
	PUBLIC openbof::sdk_modding_package
	PRIVATE engine::platform engine::paths engine::warnings
)

add_library(openbof_sdk_modding STATIC
	src/runtime/prototype_luau.cpp
	src/runtime/custom_area.cpp
	src/runtime/custom_area_extract.cpp
	src/runtime/custom_area_entities.cpp
	src/runtime/mod_runtime.cpp
	src/runtime/subsystem_registry.cpp
	src/registry/hook_channel.cpp
	src/registry/hook_registry.cpp
	src/registry/trigger_condition.cpp
	src/registry/trigger_dispatch.cpp
	src/registry/trigger_registry.cpp
	src/loader/mod_loader.cpp
)
add_library(openbof::sdk_modding ALIAS openbof_sdk_modding)
add_library(openbof::modding ALIAS openbof_sdk_modding)
target_sources(openbof_sdk_modding PUBLIC
	FILE_SET HEADERS
	BASE_DIRS include
	FILES
		include/openbof/modding/modding.hpp
		include/openbof/modding/prototype_luau.hpp
		include/openbof/modding/hook_types.hpp
		include/openbof/modding/hook_channel.hpp
		include/openbof/modding/hook_registry.hpp
		include/openbof/modding/trigger_registry.hpp
		include/openbof/modding/mod_loader.hpp
		include/openbof/modding/mod_runtime.hpp
		include/openbof/modding/custom_area.hpp
		include/openbof/modding/subsystem_registry.hpp
)
target_link_libraries(openbof_sdk_modding
	PUBLIC
		openbof::sdk_modding_data
		openbof::sdk_modding_host
		openbof::sdk_pack
		openbof::sdk_api
		engine::sim
		engine::io
	PRIVATE
		engine::warnings
)

foreach(target IN ITEMS openbof_sdk_modding_data openbof_sdk_modding_package openbof_sdk_modding_host openbof_sdk_modding)
	target_compile_features(${target} PUBLIC cxx_std_23)
	if(UNIX AND NOT APPLE AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
		target_compile_options(${target} PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
	endif()
endforeach()

if(BUILD_TESTING)
	add_executable(sdk_modding_data_tests)
	target_link_libraries(sdk_modding_data_tests
		PRIVATE
			openbof::sdk_modding_data
			engine::test_main
			engine::warnings
	)
	add_doctest_source(sdk_modding_data_tests sdk_modding_prototype_registry tests/prototype_registry_test.cpp)

	add_executable(sdk_modding_package_tests)
	target_link_libraries(sdk_modding_package_tests
		PRIVATE
			openbof::sdk_modding_package
			engine::test_main
			engine::warnings
	)
	add_doctest_source(sdk_modding_package_tests sdk_modding_package_read tests/package_read_test.cpp)

	add_executable(sdk_modding_tests)
	target_include_directories(sdk_modding_tests PRIVATE "${PROJECT_SOURCE_DIR}/sdk/tests/include")
	target_link_libraries(sdk_modding_tests
		PRIVATE
			openbof::sdk_modding
			engine::platform
			engine::test_main
			engine::warnings
	)
	add_doctest_source(sdk_modding_tests sdk_modding_hooks_triggers tests/hooks_triggers_test.cpp)
	add_doctest_source(sdk_modding_tests sdk_modding_trigger_lifetime tests/trigger_lifetime_test.cpp)
	add_doctest_source(sdk_modding_tests sdk_modding_two_stage_loader tests/two_stage_loader_test.cpp)
	add_doctest_source(sdk_modding_tests sdk_modding_transaction tests/transaction_test.cpp)
	add_doctest_source(sdk_modding_tests sdk_modding_mod_runtime tests/mod_runtime_test.cpp)
	add_doctest_source(sdk_modding_tests sdk_modding_custom_area tests/custom_area_test.cpp)
	add_doctest_source(sdk_modding_tests sdk_modding_unlocked_scale tests/unlocked_scale_test.cpp)
	add_doctest_source(sdk_modding_tests sdk_modding_subsystem_registry tests/subsystem_registry_test.cpp)

	find_package(Python3 COMPONENTS Interpreter)
	if(Python3_Interpreter_FOUND AND Python3_VERSION VERSION_GREATER_EQUAL "3.11")
		add_test(
			NAME openbof_cook_tests
			COMMAND ${Python3_EXECUTABLE} -B -m unittest discover -s ${PROJECT_SOURCE_DIR}/tools/cook/tests -p "test_*.py" -v
		)
	endif()
endif()
