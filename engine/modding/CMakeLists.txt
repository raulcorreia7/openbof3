set(_staged_inc "${CMAKE_CURRENT_BINARY_DIR}/include")

function(_modding_stage_header src dst_rel)
	configure_file("${CMAKE_CURRENT_SOURCE_DIR}/${src}" "${_staged_inc}/${dst_rel}" COPYONLY)
endfunction()

openbof_library(engine_modding
	ALIAS engine::modding
	HEADER_BASE "${CMAKE_CURRENT_SOURCE_DIR}/.."
	SOURCES
		luau_vm_util.cpp
		pack_planner.cpp
		settings_stage.cpp
		prototype_store.cpp
		storage_codec.cpp
		control_stage.cpp
		control_bindings.cpp
		control_lifecycle.cpp
	HEADERS
		modding.hpp
		pack_planner.hpp
		settings_stage.hpp
		prototype_store.hpp
		control_stage.hpp
	PUBLIC_LIBS
		engine::sim
		engine::core
		engine::io
		engine::primitives
		ankerl::unordered_dense
	PRIVATE_LIBS
		tomlplusplus::tomlplusplus
		PkgConfig::SIMDJSON
		Luau::Compiler
		Luau::VM
		Luau::Ast
)

_modding_stage_header(pack/pack.hpp openbof/sdk/pack.hpp)
openbof_library(openbof_sdk_pack
	ALIAS openbof::sdk_pack
	HEADER_BASE "${_staged_inc}"
	SOURCES
		pack/pack.cpp
		pack/pack_toml.cpp
		pack/pack_resolve.cpp
		pack/cook_manifest.cpp
	HEADERS "${_staged_inc}/openbof/sdk/pack.hpp"
	PUBLIC_LIBS engine::primitives engine::io
	PRIVATE_LIBS ankerl::unordered_dense tomlplusplus::tomlplusplus PkgConfig::SIMDJSON
)

foreach(_h IN ITEMS string_map.hpp validation.hpp prototype_registry.hpp)
	_modding_stage_header(data/${_h} openbof/modding/${_h})
endforeach()
openbof_library(openbof_sdk_modding_data
	ALIAS openbof::sdk_modding_data
	HEADER_BASE "${_staged_inc}"
	SOURCES
		data/prototype.cpp
		data/prototype_schemas.cpp
		data/prototype_validation.cpp
		data/prototype_registry.cpp
		data/prototype_toml.cpp
	HEADERS
		"${_staged_inc}/openbof/modding/string_map.hpp"
		"${_staged_inc}/openbof/modding/validation.hpp"
		"${_staged_inc}/openbof/modding/prototype_registry.hpp"
	PUBLIC_LIBS engine::primitives ankerl::unordered_dense
	PRIVATE_LIBS tomlplusplus::tomlplusplus
)

_modding_stage_header(package/package.hpp openbof/modding/package.hpp)
openbof_library(openbof_sdk_modding_package
	ALIAS openbof::sdk_modding_package
	HEADER_BASE "${_staged_inc}"
	SOURCES package/package.cpp
	HEADERS "${_staged_inc}/openbof/modding/package.hpp"
	PUBLIC_LIBS openbof::sdk_modding_data openbof::sdk_pack engine::io
)

_modding_stage_header(host/package_host.hpp openbof/modding/package_host.hpp)
openbof_library(openbof_sdk_modding_host
	ALIAS openbof::sdk_modding_host
	HEADER_BASE "${_staged_inc}"
	SOURCES host/package_host.cpp
	HEADERS "${_staged_inc}/openbof/modding/package_host.hpp"
	PUBLIC_LIBS openbof::sdk_modding_package
	PRIVATE_LIBS engine::platform engine::paths
)

_modding_stage_header(runtime/sdk_modding.hpp openbof/modding/modding.hpp)
foreach(_h IN ITEMS prototype_luau.hpp hook_types.hpp hook_channel.hpp hook_registry.hpp
		trigger_registry.hpp mod_loader.hpp mod_runtime.hpp custom_area.hpp subsystem_registry.hpp)
	_modding_stage_header(runtime/${_h} openbof/modding/${_h})
endforeach()
openbof_library(openbof_sdk_modding
	ALIAS openbof::sdk_modding openbof::modding
	HEADER_BASE "${_staged_inc}"
	SOURCES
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
	HEADERS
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
	PUBLIC_LIBS
		openbof::sdk_modding_data
		openbof::sdk_modding_host
		openbof::sdk_pack
		openbof::sdk_api
		engine::sim
		engine::io
)

if(TARGET openbof_sdk)
	target_link_libraries(openbof_sdk INTERFACE openbof::sdk_pack openbof::sdk_modding)
endif()

if(BUILD_TESTING)
	openbof_test(engine_modding_tests
		SOURCES tests/modding_core_test.cpp
		LIBS engine::modding
	)

	find_package(Python3 REQUIRED COMPONENTS Interpreter)
	openbof_test(sdk_pack_tests
		SOURCES tests/pack_test.cpp
		LIBS openbof::sdk_pack engine::core engine::platform
	)
	add_test(NAME test_migrate_pack COMMAND ${Python3_EXECUTABLE} -B
		${PROJECT_SOURCE_DIR}/tools/tests/test_migrate_pack.py)

	openbof_test(sdk_modding_tests
		SOURCES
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
		LIBS
			openbof::sdk_modding
			openbof::sdk_modding_package
			openbof::sdk_modding_data
			engine::platform
	)
	target_include_directories(sdk_modding_tests PRIVATE "${PROJECT_SOURCE_DIR}/sdk/tests")

	if(Python3_Interpreter_FOUND AND Python3_VERSION VERSION_GREATER_EQUAL "3.11")
		add_test(
			NAME openbof_cook_tests
			COMMAND ${Python3_EXECUTABLE} -B -m unittest discover -s ${PROJECT_SOURCE_DIR}/tools/cook/tests -p "test_*.py" -v
		)
	endif()
endif()
