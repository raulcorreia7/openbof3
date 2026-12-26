set(_staged_inc "${CMAKE_CURRENT_BINARY_DIR}/include")

function(_modding_stage_header src dst_rel)
	configure_file("${CMAKE_CURRENT_SOURCE_DIR}/${src}" "${_staged_inc}/${dst_rel}" COPYONLY)
endfunction()

openbof_library(engine_modding
	ALIAS engine::modding
	HEADER_BASE "${CMAKE_CURRENT_SOURCE_DIR}/.."
	SOURCES
		pack_planner.cpp
		provider_mount.cpp
	HEADERS
		modding.hpp
		pack_planner.hpp
		provider_mount.hpp
	PUBLIC_LIBS
		engine::sim
		engine::core
		engine::io
		engine::primitives
		engine::game_abi
		ankerl::unordered_dense
	PRIVATE_LIBS
		tomlplusplus::tomlplusplus
		yyjson::yyjson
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
	PRIVATE_LIBS ankerl::unordered_dense tomlplusplus::tomlplusplus yyjson::yyjson
)

if(TARGET openbof_sdk)
	target_link_libraries(openbof_sdk INTERFACE openbof::sdk_pack)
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

	if(Python3_Interpreter_FOUND AND Python3_VERSION VERSION_GREATER_EQUAL "3.11")
		add_test(
			NAME openbof_cook_tests
			COMMAND ${Python3_EXECUTABLE} -B -m unittest discover -s ${PROJECT_SOURCE_DIR}/tools/cook/tests -p "test_*.py" -v
		)
	endif()
endif()
