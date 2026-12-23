find_package(Threads REQUIRED)

set(_engine_sim_lib_type SHARED)
if(DEFINED OPENBOF_RUNTIME_LIB_TYPE)
	set(_engine_sim_lib_type "${OPENBOF_RUNTIME_LIB_TYPE}")
endif()
add_library(engine_sim ${_engine_sim_lib_type}
	src/world/world.cpp
	src/world/hierarchy.cpp
	src/world/relations.cpp
	src/world/reflection.cpp
	src/world/reflection_json.cpp
	src/world/reflection_json_read.cpp
	src/world/dynamic_pod_storage.cpp
	src/world/prefab.cpp
	src/events/events.cpp
	src/rules/scheduler.cpp
	src/rules/scaling_math.cpp
	src/rules/rng_modes.cpp
	src/snapshot/snapshot.cpp
	src/snapshot/snapshot_binary.cpp
	src/snapshot/snapshot_json.cpp
	src/snapshot/snapshot_async.cpp
	src/snapshot/rewind.cpp
	src/snapshot/replay.cpp
	src/snapshot/replay_codec.cpp
	src/snapshot/save_schema.cpp
	src/snapshot/save_schema_codec.cpp
	src/module/mod_options.cpp
	src/module/mod_options_validation.cpp
	src/module/mod_profile.cpp
	src/module/game_host.cpp
	src/module/game_host_callbacks.cpp
	src/module/game_host_loading.cpp
	src/module/game_host_reload.cpp
	src/module/game_host_play.cpp
	src/script/luau_host.cpp
	src/script/luau_prototypes.cpp
	src/script/luau_ecs_bridge.cpp
	src/script/luau_fields.cpp
	src/script/luau_mod_bridge.cpp
	src/script/luau_callbacks.cpp
	src/script/luau_rules.cpp
	src/script/luau_systems.cpp
	src/script/luau_activation.cpp
	src/script/luau_saves.cpp
	src/script/luau_reload.cpp
	src/script/luau_dts_emitter.cpp
	src/physics/physics.cpp
	src/physics/physics_bodies.cpp
	src/physics/physics_character.cpp
	src/physics/spatial_hash.cpp
	src/physics/nav.cpp
	src/physics/nav_build.cpp
	src/anim/anim.cpp
	src/ai/behavior_tree.cpp
	src/ai/behavior_tree_loader.cpp
	src/ai/state_machine.cpp
	src/ai/ai_tickets.cpp
	src/ai/ai_tickets_pools.cpp
	src/ai/ai_tickets_bridge.cpp
)
add_library(engine::sim ALIAS engine_sim)
target_compile_features(engine_sim PUBLIC cxx_std_23)
target_sources(engine_sim PUBLIC
	FILE_SET HEADERS
	BASE_DIRS include
	FILES
		include/engine/sim.hpp
		include/engine/sim/components.hpp
		include/engine/sim/world.hpp
		include/engine/sim/hierarchy.hpp
		include/engine/sim/reactive.hpp
		include/engine/sim/relations.hpp
		include/engine/sim/reflection.hpp
		include/engine/sim/prefab.hpp
		include/engine/sim/connection_group.hpp
		include/engine/sim/event_queue.hpp
		include/engine/sim/rule_pipeline.hpp
		include/engine/sim/events.hpp
		include/engine/sim/event_bus.hpp
		include/engine/sim/scheduler.hpp
		include/engine/sim/scaling_math.hpp
		include/engine/sim/rng_modes.hpp
		include/engine/sim/snapshot.hpp
		include/engine/sim/mod_data.hpp
		include/engine/sim/mod_options.hpp
		include/engine/sim/mod_profile.hpp
		include/engine/sim/game_host.hpp
		include/engine/sim/host_bridge.hpp
		include/engine/sim/luau_host.hpp
		include/engine/sim/physics.hpp
		include/engine/sim/spatial_hash.hpp
		include/engine/sim/nav.hpp
		include/engine/sim/anim.hpp
		include/engine/sim/rewind.hpp
		include/engine/sim/replay.hpp
		include/engine/sim/save_schema.hpp
		include/engine/sim/behavior_tree.hpp
		include/engine/sim/state_machine.hpp
		include/engine/sim/ai_tickets.hpp
)
if(NOT EMSCRIPTEN)
	target_compile_definitions(engine_sim
		PRIVATE
			ENTT_API_EXPORT
		INTERFACE
			ENTT_API_IMPORT
	)
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
	target_compile_options(engine_sim PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
endif()
if(EMSCRIPTEN)
	target_sources(engine_sim PRIVATE src/snapshot/rewind_codec_emscripten.cpp)
else()
	target_sources(engine_sim PRIVATE src/snapshot/rewind_codec_lz4.cpp)
endif()
target_link_libraries(engine_sim
	PUBLIC
		engine::base
		EnTT::EnTT
		ankerl::unordered_dense
		engine::game_abi
	PRIVATE
		engine::warnings
		engine::primitives
		engine::io
		Threads::Threads
		Luau::Compiler
		Luau::VM
		Luau::Ast
		PkgConfig::SIMDJSON
)
if(EMSCRIPTEN)
	target_link_libraries(engine_sim PRIVATE ZLIB::ZLIB)
else()
	target_link_libraries(engine_sim PRIVATE PkgConfig::ENGINE_LZ4)
endif()
if(TARGET box3d::box3d)
	target_link_libraries(engine_sim PRIVATE box3d::box3d)
	target_compile_definitions(engine_sim PRIVATE ENGINE_HAS_BOX3D=1)
endif()
if(ENGINE_RECAST_FOUND AND TARGET RecastNavigation::Recast AND TARGET RecastNavigation::Detour)
	target_link_libraries(engine_sim PRIVATE RecastNavigation::Recast RecastNavigation::Detour)
	target_compile_definitions(engine_sim PRIVATE ENGINE_HAS_RECAST=1)
endif()
if(ENGINE_PCH AND NOT CMAKE_DISABLE_PRECOMPILE_HEADERS AND NOT CMAKE_CXX_CLANG_TIDY)
	target_precompile_headers(engine_sim PRIVATE
		<entt/entity/registry.hpp>
		<entt/entity/entity.hpp>
		<entt/meta/meta.hpp>
		<entt/signal/dispatcher.hpp>
		<algorithm>
		<cstdint>
		<memory>
		<optional>
		<span>
		<string>
		<string_view>
		<vector>
	)
endif()

if(BUILD_TESTING)
	add_executable(engine_sim_tests)
	target_link_libraries(engine_sim_tests PRIVATE engine::sim engine::test_main engine::warnings)
	if(ENGINE_PCH AND NOT CMAKE_DISABLE_PRECOMPILE_HEADERS AND NOT CMAKE_CXX_CLANG_TIDY)
		# Shared library uses -fPIC + ENTT_API_EXPORT; executable uses -fPIE + ENTT_API_IMPORT.
		target_precompile_headers(engine_sim_tests PRIVATE
			<entt/entity/registry.hpp>
			<entt/entity/entity.hpp>
			<entt/meta/meta.hpp>
			<entt/signal/dispatcher.hpp>
			<algorithm>
			<cstdint>
			<memory>
			<optional>
			<span>
			<string>
			<string_view>
			<vector>
		)
	endif()
	foreach(name IN ITEMS ecs_churn hierarchy_relations_prefab reflection_snapshot events_scheduler)
		add_doctest_source(engine_sim_tests engine_sim_${name} tests/${name}.cpp)
	endforeach()
	add_doctest_source(engine_sim_tests engine_sim_luau_mod tests/luau_mod_test.cpp)
	add_doctest_source(engine_sim_tests engine_sim_mod_options tests/mod_options_test.cpp)
	add_doctest_source(engine_sim_tests engine_sim_mod_profile tests/mod_profile_test.cpp)
	add_doctest_source(engine_sim_tests engine_sim_luau_fields tests/luau_fields_test.cpp)
	add_doctest_source(engine_sim_tests engine_sim_rule_pipeline tests/rule_pipeline_test.cpp)
	add_doctest_source(engine_sim_tests engine_sim_scaling_math tests/scaling_math_test.cpp)
	add_doctest_source(engine_sim_tests engine_sim_system_layers tests/system_layers_test.cpp)
	add_doctest_source(engine_sim_tests engine_sim_luau_system_override tests/luau_system_override_test.cpp)
	add_doctest_source(engine_sim_tests engine_sim_physics tests/physics_test.cpp)
	add_doctest_source(engine_sim_tests engine_sim_spatial_hash tests/spatial_hash_test.cpp)
	add_doctest_source(engine_sim_tests engine_sim_nav_anim tests/nav_anim_test.cpp)
	add_doctest_source(engine_sim_tests engine_sim_replay tests/replay_test.cpp)
	add_doctest_source(engine_sim_tests engine_sim_save_schema tests/save_schema_test.cpp)
	add_doctest_source(engine_sim_tests engine_sim_entt_modern tests/entt_modern_test.cpp)
	add_doctest_source(engine_sim_tests engine_sim_behavior_tree tests/behavior_tree_test.cpp)
	add_doctest_source(engine_sim_tests engine_sim_state_machine tests/state_machine_test.cpp)
	add_doctest_source(engine_sim_tests engine_sim_ai_tickets tests/ai_tickets_test.cpp)
	add_executable(engine_sim_behavior_tree_alloc_tests tests/behavior_tree_test.cpp)
	target_link_libraries(engine_sim_behavior_tree_alloc_tests PRIVATE engine::sim engine::test_main engine::warnings)
	target_compile_definitions(engine_sim_behavior_tree_alloc_tests PRIVATE OPENBOF_BT_COUNT_ALLOCS=1)
	add_test(NAME engine_sim_behavior_tree_alloc COMMAND engine_sim_behavior_tree_alloc_tests)
	add_executable(engine_sim_state_machine_alloc_tests tests/state_machine_test.cpp)
	target_link_libraries(engine_sim_state_machine_alloc_tests PRIVATE engine::sim engine::test_main engine::warnings)
	target_compile_definitions(engine_sim_state_machine_alloc_tests PRIVATE OPENBOF_HFSM_COUNT_ALLOCS=1)
	add_test(NAME engine_sim_state_machine_alloc COMMAND engine_sim_state_machine_alloc_tests)
	add_executable(engine_sim_ai_tickets_alloc_tests tests/ai_tickets_test.cpp)
	target_link_libraries(engine_sim_ai_tickets_alloc_tests PRIVATE engine::sim engine::test_main engine::warnings)
	target_compile_definitions(engine_sim_ai_tickets_alloc_tests PRIVATE OPENBOF_AI_TICKETS_COUNT_ALLOCS=1)
	add_test(NAME engine_sim_ai_tickets_alloc COMMAND engine_sim_ai_tickets_alloc_tests)
	if(ENGINE_RECAST_FOUND)
		set_source_files_properties(tests/nav_anim_test.cpp PROPERTIES COMPILE_DEFINITIONS ENGINE_HAS_RECAST=1)
	endif()
	add_doctest_source(engine_sim_tests engine_sim_engine_contract tests/engine_contract_test.cpp)

	add_library(test_game_v1 SHARED tests/test_game_v1.cpp)
	target_link_libraries(test_game_v1 PRIVATE engine::sim engine::warnings)
	add_library(test_game_v2 SHARED tests/test_game_v2.cpp)
	target_link_libraries(test_game_v2 PRIVATE engine::sim engine::warnings)
	if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
		target_compile_options(test_game_v1 PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
		target_compile_options(test_game_v2 PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
	endif()

	# Strictly flat C ABI game modules: zero link dependency on libengine_sim or libengine_core.
	add_library(test_module_v1 SHARED tests/test_module_v1.cpp)
	target_link_libraries(test_module_v1 PRIVATE engine::game_abi engine::scalars EnTT::EnTT engine::warnings)
	add_library(test_module_v2 SHARED tests/test_module_v2.cpp)
	target_link_libraries(test_module_v2 PRIVATE engine::game_abi engine::scalars EnTT::EnTT engine::warnings)
	add_library(test_module_bad_abi SHARED tests/test_module_bad_abi.cpp)
	target_link_libraries(test_module_bad_abi PRIVATE engine::game_abi engine::scalars engine::warnings)
	if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
		target_compile_options(test_module_v1 PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>" -fvisibility=hidden -fvisibility-inlines-hidden)
		target_compile_options(test_module_v2 PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>" -fvisibility=hidden -fvisibility-inlines-hidden)
		target_compile_options(test_module_bad_abi PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>" -fvisibility=hidden -fvisibility-inlines-hidden)
	endif()

	add_doctest_source(engine_sim_tests engine_sim_hot_reload tests/hot_reload_test.cpp)
	add_doctest_source(engine_sim_tests engine_sim_module_hot_reload tests/module_hot_reload_test.cpp)
	target_compile_definitions(engine_sim_tests PRIVATE
		TEST_GAME_V1_PATH="$<TARGET_FILE:test_game_v1>"
		TEST_GAME_V2_PATH="$<TARGET_FILE:test_game_v2>"
		TEST_MODULE_V1_PATH="$<TARGET_FILE:test_module_v1>"
		TEST_MODULE_V2_PATH="$<TARGET_FILE:test_module_v2>"
		TEST_MODULE_BAD_ABI_PATH="$<TARGET_FILE:test_module_bad_abi>"
	)
	add_dependencies(engine_sim_tests test_game_v1 test_game_v2 test_module_v1 test_module_v2 test_module_bad_abi)
endif()
