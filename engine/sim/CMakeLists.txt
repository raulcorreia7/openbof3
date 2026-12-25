find_package(Threads REQUIRED)
set(_engine_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")

set(_engine_sim_lib_type SHARED)
if(DEFINED OPENBOF_RUNTIME_LIB_TYPE)
	set(_engine_sim_lib_type "${OPENBOF_RUNTIME_LIB_TYPE}")
endif()

set(_engine_sim_sources
	world/world.cpp
	world/hierarchy.cpp
	world/relations.cpp
	world/reflection.cpp
	world/reflection_json.cpp
	world/reflection_json_read.cpp
	world/dynamic_pod_storage.cpp
	world/prefab.cpp
	events.cpp
	scheduler.cpp
	scaling_math.cpp
	rng_modes.cpp
	snapshot/snapshot.cpp
	snapshot/snapshot_binary.cpp
	snapshot/snapshot_json.cpp
	snapshot/snapshot_async.cpp
	snapshot/rewind.cpp
	snapshot/replay.cpp
	snapshot/replay_codec.cpp
	snapshot/save_schema.cpp
	snapshot/save_schema_codec.cpp
	module/mod_options.cpp
	module/mod_options_validation.cpp
	module/mod_profile.cpp
	module/game_host.cpp
	module/game_host_callbacks.cpp
	module/game_host_loading.cpp
	module/game_host_reload.cpp
	module/game_host_play.cpp
	module/game_host_services.cpp
	script/luau_host.cpp
	script/luau_sandbox.cpp
	script/luau_prototypes.cpp
	script/luau_ecs_bridge.cpp
	script/luau_fields.cpp
	script/luau_mod_bridge.cpp
	script/luau_callbacks.cpp
	script/luau_rules.cpp
	script/luau_systems.cpp
	script/luau_activation.cpp
	script/luau_saves.cpp
	script/luau_reload.cpp
	script/luau_dts_emitter.cpp
	physics/physics.cpp
	physics/physics_bodies.cpp
	physics/physics_character.cpp
	physics/spatial_hash.cpp
	physics/nav.cpp
	physics/nav_build.cpp
	anim.cpp
	behavior_tree.cpp
	behavior_tree_loader.cpp
	state_machine.cpp
	ai_tickets.cpp
	ai_tickets_pools.cpp
	ai_tickets_bridge.cpp
)
if(EMSCRIPTEN)
	list(APPEND _engine_sim_sources snapshot/rewind_codec_emscripten.cpp)
else()
	list(APPEND _engine_sim_sources snapshot/rewind_codec_lz4.cpp)
endif()

openbof_library(engine_sim
	TYPE ${_engine_sim_lib_type}
	ALIAS engine::sim
	HEADER_BASE "${_engine_root}"
	SOURCES ${_engine_sim_sources}
	HEADERS
		sim.hpp
		components.hpp
		world.hpp
		hierarchy.hpp
		reactive.hpp
		relations.hpp
		reflection.hpp
		prefab.hpp
		connection_group.hpp
		event_queue.hpp
		rule_pipeline.hpp
		events.hpp
		event_bus.hpp
		scheduler.hpp
		scaling_math.hpp
		rng_modes.hpp
		snapshot.hpp
		mod_data.hpp
		mod_options.hpp
		mod_profile.hpp
		game_host.hpp
		host_bridge.hpp
		luau_host.hpp
		luau_sandbox.hpp
		physics.hpp
		spatial_hash.hpp
		nav.hpp
		anim.hpp
		rewind.hpp
		replay.hpp
		save_schema.hpp
		behavior_tree.hpp
		state_machine.hpp
		ai_tickets.hpp
	PUBLIC_LIBS
		engine::core
		EnTT::EnTT
		ankerl::unordered_dense
		engine::game_abi
	PRIVATE_LIBS
		engine::primitives
		engine::io
		Threads::Threads
		Luau::Compiler
		Luau::VM
		Luau::Ast
		PkgConfig::SIMDJSON
)
if(NOT EMSCRIPTEN)
	target_compile_definitions(engine_sim PRIVATE ENTT_API_EXPORT INTERFACE ENTT_API_IMPORT)
endif()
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
		"$<$<COMPILE_LANGUAGE:CXX>:<entt/entity/registry.hpp$<ANGLE-R>>"
		"$<$<COMPILE_LANGUAGE:CXX>:<entt/entity/entity.hpp$<ANGLE-R>>"
		"$<$<COMPILE_LANGUAGE:CXX>:<entt/meta/meta.hpp$<ANGLE-R>>"
		"$<$<COMPILE_LANGUAGE:CXX>:<entt/signal/dispatcher.hpp$<ANGLE-R>>"
		"$<$<COMPILE_LANGUAGE:CXX>:<algorithm$<ANGLE-R>>"
		"$<$<COMPILE_LANGUAGE:CXX>:<cstdint$<ANGLE-R>>"
		"$<$<COMPILE_LANGUAGE:CXX>:<memory$<ANGLE-R>>"
		"$<$<COMPILE_LANGUAGE:CXX>:<optional$<ANGLE-R>>"
		"$<$<COMPILE_LANGUAGE:CXX>:<span$<ANGLE-R>>"
		"$<$<COMPILE_LANGUAGE:CXX>:<string$<ANGLE-R>>"
		"$<$<COMPILE_LANGUAGE:CXX>:<string_view$<ANGLE-R>>"
		"$<$<COMPILE_LANGUAGE:CXX>:<vector$<ANGLE-R>>"
	)
endif()

if(BUILD_TESTING)
	openbof_test(engine_sim_tests
		SOURCES
			tests/hierarchy_relations_prefab.cpp
			tests/reflection_snapshot.cpp
			tests/events_scheduler.cpp
			tests/luau_mod_test.cpp
			tests/luau_extensibility_test.cpp
			tests/mod_options_test.cpp
			tests/mod_profile_test.cpp
			tests/luau_fields_test.cpp
			tests/rule_pipeline_test.cpp
			tests/scaling_math_test.cpp
			tests/system_layers_test.cpp
			tests/luau_system_override_test.cpp
			tests/physics_test.cpp
			tests/spatial_hash_test.cpp
			tests/nav_anim_test.cpp
			tests/replay_test.cpp
			tests/save_schema_test.cpp
			tests/entt_modern_test.cpp
			tests/behavior_tree_test.cpp
			tests/state_machine_test.cpp
			tests/ai_tickets_test.cpp
			tests/engine_contract_test.cpp
			tests/module_hot_reload_test.cpp
		LIBS engine::sim
	)
	if(ENGINE_PCH AND NOT CMAKE_DISABLE_PRECOMPILE_HEADERS AND NOT CMAKE_CXX_CLANG_TIDY)
		target_precompile_headers(engine_sim_tests PRIVATE
			"$<$<COMPILE_LANGUAGE:CXX>:<entt/entity/registry.hpp$<ANGLE-R>>"
			"$<$<COMPILE_LANGUAGE:CXX>:<entt/entity/entity.hpp$<ANGLE-R>>"
			"$<$<COMPILE_LANGUAGE:CXX>:<entt/meta/meta.hpp$<ANGLE-R>>"
			"$<$<COMPILE_LANGUAGE:CXX>:<entt/signal/dispatcher.hpp$<ANGLE-R>>"
			"$<$<COMPILE_LANGUAGE:CXX>:<algorithm$<ANGLE-R>>"
			"$<$<COMPILE_LANGUAGE:CXX>:<cstdint$<ANGLE-R>>"
			"$<$<COMPILE_LANGUAGE:CXX>:<memory$<ANGLE-R>>"
			"$<$<COMPILE_LANGUAGE:CXX>:<optional$<ANGLE-R>>"
			"$<$<COMPILE_LANGUAGE:CXX>:<span$<ANGLE-R>>"
			"$<$<COMPILE_LANGUAGE:CXX>:<string$<ANGLE-R>>"
			"$<$<COMPILE_LANGUAGE:CXX>:<string_view$<ANGLE-R>>"
			"$<$<COMPILE_LANGUAGE:CXX>:<vector$<ANGLE-R>>"
		)
	endif()
	if(ENGINE_RECAST_FOUND)
		set_source_files_properties(tests/nav_anim_test.cpp PROPERTIES COMPILE_DEFINITIONS ENGINE_HAS_RECAST=1)
	endif()

	openbof_test(engine_sim_alloc_tests
		SOURCES
			tests/behavior_tree_test.cpp
			tests/state_machine_test.cpp
			tests/ai_tickets_test.cpp
			${PROJECT_SOURCE_DIR}/tests/fixtures/allocation_counter.cpp
		LIBS engine::sim
		DEFS
			OPENBOF_BT_COUNT_ALLOCS=1
			OPENBOF_HFSM_COUNT_ALLOCS=1
			OPENBOF_AI_TICKETS_COUNT_ALLOCS=1
	)

	# Strictly flat C ABI game modules: zero link dependency on libengine_sim or libengine_core.
	openbof_library(test_module_v1 TYPE SHARED SOURCES tests/test_module_v1.cpp PRIVATE_LIBS engine::game_abi engine::scalars EnTT::EnTT)
	openbof_library(test_module_v2 TYPE SHARED SOURCES tests/test_module_v2.cpp PRIVATE_LIBS engine::game_abi engine::scalars EnTT::EnTT)
	openbof_library(test_module_bad_abi TYPE SHARED SOURCES tests/test_module_bad_abi.cpp PRIVATE_LIBS engine::game_abi engine::scalars)
	if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
		foreach(_mod IN ITEMS test_module_v1 test_module_v2 test_module_bad_abi)
			target_compile_options(${_mod} PRIVATE -fvisibility=hidden -fvisibility-inlines-hidden)
		endforeach()
	endif()

	target_compile_definitions(engine_sim_tests PRIVATE
		TEST_MODULE_V1_PATH="$<TARGET_FILE:test_module_v1>"
		TEST_MODULE_V2_PATH="$<TARGET_FILE:test_module_v2>"
		TEST_MODULE_BAD_ABI_PATH="$<TARGET_FILE:test_module_bad_abi>"
	)
	add_dependencies(engine_sim_tests test_module_v1 test_module_v2 test_module_bad_abi)
endif()
