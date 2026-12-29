set(_staged_inc "${CMAKE_CURRENT_BINARY_DIR}/include")

function(_modding_stage_header src dst_rel)
	configure_file("${CMAKE_CURRENT_SOURCE_DIR}/${src}" "${_staged_inc}/${dst_rel}" COPYONLY)
endfunction()

set(_engine_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")

engine_library(engine_modding
	ALIAS engine::modding
	HEADER_BASE "${_engine_root}"
	SOURCES
		data_loader.cpp
		message_table.cpp
		pack_planner.cpp
		provider_mount.cpp
		semantic_vfs.cpp
	HEADERS
		conflicts.hpp
		data_loader.hpp
		message_table.hpp
		modding.hpp
		pack_planner.hpp
		provider_mount.hpp
		semantic_vfs.hpp
	PUBLIC_LIBS
		engine::core
		engine::game_abi
		engine::pack
	PRIVATE_LIBS
		engine::platform_os
		ankerl::unordered_dense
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
	PRIVATE_LIBS ankerl::unordered_dense engine::text_codecs
)

if(TARGET engine_sdk)
	target_link_libraries(engine_sdk INTERFACE engine::pack)
endif()

if(BUILD_TESTING)
	engine_test(engine_modding_tests
		SOURCES tests/modding_core_test.cpp
		LIBS engine::modding
	)

	engine_test(sdk_pack_tests
		SOURCES tests/pack_test.cpp
		LIBS engine::pack engine::core engine::platform
	)
endif()
