set(_staged_inc "${CMAKE_CURRENT_BINARY_DIR}/include")

function(_modding_stage_header src dst_rel)
	configure_file("${CMAKE_CURRENT_SOURCE_DIR}/${src}" "${_staged_inc}/${dst_rel}" COPYONLY)
endfunction()

# Core two-stage engine modding library
add_library(engine_modding STATIC
	luau_vm_util.cpp
	pack_planner.cpp
	settings_stage.cpp
	prototype_store.cpp
	storage_codec.cpp
	control_stage.cpp
	control_bindings.cpp
	control_lifecycle.cpp
)
add_library(engine::modding ALIAS engine_modding)
target_compile_features(engine_modding PUBLIC cxx_std_23)
target_sources(engine_modding PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/.."
	FILES
		modding.hpp
		pack_planner.hpp
		settings_stage.hpp
		prototype_store.hpp
		control_stage.hpp
)
target_link_libraries(engine_modding
	PUBLIC
		engine::sim
		engine::core
		engine::io
		engine::primitives
		ankerl::unordered_dense
	PRIVATE
		tomlplusplus::tomlplusplus
		PkgConfig::SIMDJSON
		Luau::Compiler
		Luau::VM
		Luau::Ast
		engine::warnings
)

# Absorbed pack manifest library (preserving openbof::sdk_pack alias)
_modding_stage_header(pack/pack.hpp openbof/sdk/pack.hpp)
add_library(openbof_sdk_pack STATIC
	pack/pack.cpp
	pack/pack_toml.cpp
	pack/pack_resolve.cpp
	pack/cook_manifest.cpp
)
add_library(openbof::sdk_pack ALIAS openbof_sdk_pack)
target_compile_features(openbof_sdk_pack PUBLIC cxx_std_23)
target_sources(openbof_sdk_pack PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_staged_inc}"
	FILES
		"${_staged_inc}/openbof/sdk/pack.hpp"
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

# Absorbed portable modding data library
foreach(_h IN ITEMS string_map.hpp validation.hpp prototype_registry.hpp)
	_modding_stage_header(data/${_h} openbof/modding/${_h})
endforeach()
add_library(openbof_sdk_modding_data STATIC
	data/prototype.cpp
	data/prototype_schemas.cpp
	data/prototype_validation.cpp
	data/prototype_registry.cpp
	data/prototype_toml.cpp
)
add_library(openbof::sdk_modding_data ALIAS openbof_sdk_modding_data)
target_sources(openbof_sdk_modding_data PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_staged_inc}"
	FILES
		"${_staged_inc}/openbof/modding/string_map.hpp"
		"${_staged_inc}/openbof/modding/validation.hpp"
		"${_staged_inc}/openbof/modding/prototype_registry.hpp"
)
target_link_libraries(openbof_sdk_modding_data
	PUBLIC
		engine::primitives
		ankerl::unordered_dense
	PRIVATE
		tomlplusplus::tomlplusplus
		engine::warnings
)

# Absorbed portable modding package library
_modding_stage_header(package/package.hpp openbof/modding/package.hpp)
add_library(openbof_sdk_modding_package STATIC
	package/package.cpp
)
add_library(openbof::sdk_modding_package ALIAS openbof_sdk_modding_package)
target_sources(openbof_sdk_modding_package PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_staged_inc}"
	FILES
		"${_staged_inc}/openbof/modding/package.hpp"
)
target_link_libraries(openbof_sdk_modding_package
	PUBLIC
		openbof::sdk_modding_data
		openbof::sdk_pack
		engine::io
	PRIVATE
		engine::warnings
)

# Absorbed host modding package adapter
_modding_stage_header(host/package_host.hpp openbof/modding/package_host.hpp)
add_library(openbof_sdk_modding_host STATIC host/package_host.cpp)
add_library(openbof::sdk_modding_host ALIAS openbof_sdk_modding_host)
target_sources(openbof_sdk_modding_host PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_staged_inc}"
	FILES "${_staged_inc}/openbof/modding/package_host.hpp"
)
target_link_libraries(openbof_sdk_modding_host
	PUBLIC openbof::sdk_modding_package
	PRIVATE engine::platform engine::paths engine::warnings
)

# Absorbed modding runtime (preserving openbof::sdk_modding and openbof::modding aliases)
_modding_stage_header(runtime/sdk_modding.hpp openbof/modding/modding.hpp)
foreach(_h IN ITEMS prototype_luau.hpp hook_types.hpp hook_channel.hpp hook_registry.hpp
		trigger_registry.hpp mod_loader.hpp mod_runtime.hpp custom_area.hpp subsystem_registry.hpp)
	_modding_stage_header(runtime/${_h} openbof/modding/${_h})
endforeach()
add_library(openbof_sdk_modding STATIC
	runtime/prototype_luau.cpp
	runtime/custom_area.cpp
	runtime/custom_area_extract.cpp
	runtime/custom_area_entities.cpp
	runtime/mod_runtime.cpp
	runtime/subsystem_registry.cpp
	runtime/hook_channel.cpp
	runtime/hook_registry.cpp
	runtime/trigger_condition.cpp
	runtime/trigger_dispatch.cpp
	runtime/trigger_registry.cpp
	runtime/mod_loader.cpp
)
add_library(openbof::sdk_modding ALIAS openbof_sdk_modding)
add_library(openbof::modding ALIAS openbof_sdk_modding)
target_sources(openbof_sdk_modding PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_staged_inc}"
	FILES
		"${_staged_inc}/openbof/modding/modding.hpp"
		"${_staged_inc}/openbof/modding/prototype_luau.hpp"
		"${_staged_inc}/openbof/modding/hook_types.hpp"
		"${_staged_inc}/openbof/modding/hook_channel.hpp"
		"${_staged_inc}/openbof/modding/hook_registry.hpp"
		"${_staged_inc}/openbof/modding/trigger_registry.hpp"
		"${_staged_inc}/openbof/modding/mod_loader.hpp"
		"${_staged_inc}/openbof/modding/mod_runtime.hpp"
		"${_staged_inc}/openbof/modding/custom_area.hpp"
		"${_staged_inc}/openbof/modding/subsystem_registry.hpp"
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

foreach(target IN ITEMS engine_modding openbof_sdk_pack openbof_sdk_modding_data openbof_sdk_modding_package openbof_sdk_modding_host openbof_sdk_modding)
	target_compile_features(${target} PUBLIC cxx_std_23)
	if(UNIX AND NOT APPLE AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
		target_compile_options(${target} PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
	endif()
endforeach()

if(TARGET openbof_sdk)
	target_link_libraries(openbof_sdk INTERFACE openbof::sdk_pack openbof::sdk_modding)
endif()

if(BUILD_TESTING)
	add_executable(engine_modding_tests
		tests/modding_core_test.cpp
	)
	target_link_libraries(engine_modding_tests
		PRIVATE
			engine::modding
			engine::test_main
			engine::warnings
	)
	add_test(NAME engine_modding_tests COMMAND engine_modding_tests)
	set_tests_properties(engine_modding_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")

	find_package(Python3 REQUIRED COMPONENTS Interpreter)
	add_executable(sdk_pack_tests tests/pack_test.cpp)
	target_link_libraries(sdk_pack_tests PRIVATE openbof::sdk_pack engine::core engine::platform engine::test_main engine::warnings)
	add_test(NAME sdk_pack_tests COMMAND sdk_pack_tests)
	set_tests_properties(sdk_pack_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")
	add_test(NAME test_migrate_pack COMMAND ${Python3_EXECUTABLE} -B
		${PROJECT_SOURCE_DIR}/tools/tests/test_migrate_pack.py)

	add_executable(sdk_modding_tests
		tests/prototype_registry_test.cpp
		tests/package_read_test.cpp
		tests/hooks_triggers_test.cpp
		tests/trigger_lifetime_test.cpp
		tests/two_stage_loader_test.cpp
		tests/transaction_test.cpp
		tests/mod_runtime_test.cpp
		tests/custom_area_test.cpp
		tests/unlocked_scale_test.cpp
		tests/subsystem_registry_test.cpp
	)
	target_include_directories(sdk_modding_tests PRIVATE "${PROJECT_SOURCE_DIR}/sdk/tests")
	target_link_libraries(sdk_modding_tests
		PRIVATE
			openbof::sdk_modding
			openbof::sdk_modding_package
			openbof::sdk_modding_data
			engine::platform
			engine::test_main
			engine::warnings
	)
	add_test(NAME sdk_modding_tests COMMAND sdk_modding_tests)
	set_tests_properties(sdk_modding_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")

	if(Python3_Interpreter_FOUND AND Python3_VERSION VERSION_GREATER_EQUAL "3.11")
		add_test(
			NAME openbof_cook_tests
			COMMAND ${Python3_EXECUTABLE} -B -m unittest discover -s ${PROJECT_SOURCE_DIR}/tools/cook/tests -p "test_*.py" -v
		)
	endif()
endif()
