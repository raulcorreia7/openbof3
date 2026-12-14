find_package(PkgConfig REQUIRED)
pkg_check_modules(OPENBOF3_LZ4 REQUIRED IMPORTED_TARGET liblz4)

add_library(engine_sim SHARED
	src/world.cpp
	src/hierarchy.cpp
	src/relations.cpp
	src/reflection.cpp
	src/prefab.cpp
	src/events.cpp
	src/scheduler.cpp
	src/snapshot.cpp
	src/game_host.cpp
	src/luau_host.cpp
	src/luau_ecs_bridge.cpp
	src/luau_dts_emitter.cpp
	src/physics.cpp
	src/rewind.cpp
)
add_library(engine::sim ALIAS engine_sim)
target_compile_features(engine_sim PUBLIC cxx_std_23)
target_sources(engine_sim PUBLIC
	FILE_SET HEADERS
	BASE_DIRS include
	FILES
		include/engine/sim/components.hpp
		include/engine/sim/world.hpp
		include/engine/sim/hierarchy.hpp
		include/engine/sim/relations.hpp
		include/engine/sim/reflection.hpp
		include/engine/sim/prefab.hpp
		include/engine/sim/events.hpp
		include/engine/sim/scheduler.hpp
		include/engine/sim/snapshot.hpp
		include/engine/sim/game_api_abi.h
		include/engine/sim/game_host.hpp
		include/engine/sim/luau_host.hpp
		include/engine/sim/physics.hpp
		include/engine/sim/rewind.hpp
)
target_compile_definitions(engine_sim
	PUBLIC
		ENTT_ID_TYPE=std::uint64_t
	PRIVATE
		ENTT_API_EXPORT
	INTERFACE
		ENTT_API_IMPORT
)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
	target_compile_options(engine_sim PRIVATE -fno-gnu-unique)
endif()
target_link_libraries(engine_sim
	PUBLIC
		engine::core
		EnTT::EnTT
	PRIVATE
		openbof3::warnings
		Luau::Compiler
		Luau::VM
		Luau::Ast
		PkgConfig::OPENBOF3_LZ4
		${CMAKE_DL_LIBS}
)

if(BUILD_TESTING)
	function(engine_sim_test name source)
		add_executable(engine_sim_${name}_test ${source})
		target_link_libraries(engine_sim_${name}_test PRIVATE engine::sim openbof3::test_main openbof3::warnings)
		add_test(NAME engine_sim_${name} COMMAND engine_sim_${name}_test)
	endfunction()

	engine_sim_test(ecs_benchmark tests/ecs_benchmark.cpp)
	engine_sim_test(hierarchy_relations_prefab tests/hierarchy_relations_prefab.cpp)
	engine_sim_test(reflection_snapshot tests/reflection_snapshot.cpp)
	engine_sim_test(events_scheduler tests/events_scheduler.cpp)
	engine_sim_test(luau_mod tests/luau_mod_test.cpp)
	engine_sim_test(physics tests/physics_test.cpp)

	if(ENGINE_STATIC_GAME)
		add_executable(engine_sim_hot_reload_test tests/hot_reload_test.cpp tests/test_game_v1.cpp)
		target_compile_definitions(engine_sim_hot_reload_test PRIVATE ENGINE_STATIC_GAME=1)
		target_link_libraries(engine_sim_hot_reload_test PRIVATE engine::sim openbof3::test_main openbof3::warnings)
		add_test(NAME engine_sim_hot_reload COMMAND engine_sim_hot_reload_test)
	else()
		add_library(test_game_v1 SHARED tests/test_game_v1.cpp)
		target_link_libraries(test_game_v1 PRIVATE engine::sim openbof3::warnings)
		add_library(test_game_v2 SHARED tests/test_game_v2.cpp)
		target_link_libraries(test_game_v2 PRIVATE engine::sim openbof3::warnings)
		if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
			target_compile_options(test_game_v1 PRIVATE -fno-gnu-unique)
			target_compile_options(test_game_v2 PRIVATE -fno-gnu-unique)
		endif()

		add_executable(engine_sim_hot_reload_test tests/hot_reload_test.cpp)
		target_compile_definitions(engine_sim_hot_reload_test PRIVATE
			TEST_GAME_V1_PATH="$<TARGET_FILE:test_game_v1>"
			TEST_GAME_V2_PATH="$<TARGET_FILE:test_game_v2>"
		)
		target_link_libraries(engine_sim_hot_reload_test PRIVATE engine::sim openbof3::test_main openbof3::warnings)
		add_dependencies(engine_sim_hot_reload_test test_game_v1 test_game_v2)
		add_test(NAME engine_sim_hot_reload COMMAND engine_sim_hot_reload_test)
	endif()
endif()
