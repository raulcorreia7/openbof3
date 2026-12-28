set(_staged_inc "${CMAKE_CURRENT_BINARY_DIR}/include")

function(_modding_stage_header src dst_rel)
	configure_file("${CMAKE_CURRENT_SOURCE_DIR}/${src}" "${_staged_inc}/${dst_rel}" COPYONLY)
endfunction()

engine_library(engine_modding
	ALIAS engine::modding
	HEADER_BASE "${CMAKE_CURRENT_SOURCE_DIR}/.."
	SOURCES
		data_loader.cpp
		message_table.cpp
		pack_planner.cpp
		provider_mount.cpp
		semantic_vfs.cpp
	HEADERS
		data_loader.hpp
		message_table.hpp
		modding.hpp
		pack_planner.hpp
		provider_mount.hpp
		semantic_vfs.hpp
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

_modding_stage_header(pack/pack.hpp sdk/pack.hpp)
engine_library(engine_pack
	ALIAS engine::pack
	HEADER_BASE "${_staged_inc}"
	SOURCES
		pack/pack.cpp
		pack/toml.cpp
		pack/resolve.cpp
		pack/cook_manifest.cpp
	HEADERS "${_staged_inc}/sdk/pack.hpp"
	PUBLIC_LIBS engine::primitives engine::io
	PRIVATE_LIBS ankerl::unordered_dense tomlplusplus::tomlplusplus yyjson::yyjson
)

if(TARGET engine_sdk)
	target_link_libraries(engine_sdk INTERFACE engine::pack)
endif()

if(BUILD_TESTING)
	engine_test(engine_modding_tests
		SOURCES tests/modding_core_test.cpp
		LIBS engine::modding
	)

	find_package(Python3 REQUIRED COMPONENTS Interpreter)
	engine_test(sdk_pack_tests
		SOURCES tests/pack_test.cpp
		LIBS engine::pack engine::core engine::platform
	)

	if(Python3_Interpreter_FOUND AND Python3_VERSION VERSION_GREATER_EQUAL "3.11")
		add_test(
			NAME engine_cook_tests
			COMMAND ${Python3_EXECUTABLE} -B -m unittest discover -s ${PROJECT_SOURCE_DIR}/tools/cook/tests -p "test_*.py" -v
		)
	endif()
endif()
