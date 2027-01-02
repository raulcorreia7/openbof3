find_package(Threads REQUIRED)
set(_engine_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")

set(_engine_sim_lib_type SHARED)
if(DEFINED ENGINE_RUNTIME_LIB_TYPE)
	set(_engine_sim_lib_type "${ENGINE_RUNTIME_LIB_TYPE}")
endif()

set(ENGINE_SIM_ARENA_SCALE "2" CACHE STRING "64-bit native frame and scene reserve multiplier (1 through 4)")
if(NOT ENGINE_SIM_ARENA_SCALE MATCHES "^[1-4]$")
	message(FATAL_ERROR "ENGINE_SIM_ARENA_SCALE must be an integer from 1 through 4")
endif()
if(EMSCRIPTEN OR CMAKE_SIZEOF_VOID_P LESS 8)
	# Web reservations consume linear memory and 32-bit hosts have limited address space.
	set(ENGINE_SIM_ARENA_SCALE 1)
endif()
set_source_files_properties(runtime.cpp tests/engine_contract_test.cpp PROPERTIES
	COMPILE_DEFINITIONS "ENGINE_SIM_ARENA_SCALE=${ENGINE_SIM_ARENA_SCALE}"
)

set(_engine_sim_sources
	runtime.cpp
	events.cpp
	scheduler.cpp
	scaling_math.cpp
	rng_modes.cpp
	rewind.cpp
	replay.cpp
	dev_command_registry.cpp
	save_schema.cpp
	save_schema_codec.cpp
	module/host_vfs_bridge.cpp
	module/mod_options.cpp
	module/mod_profile.cpp
	module/game_host.cpp
	module/game_host_callbacks.cpp
	module/game_host_loading.cpp
	module/game_host_reload.cpp
	module/game_host_play.cpp
	module/services_render.cpp
	module/services_audio.cpp
	module/services_io_ui.cpp
	script/luau_host.cpp
	script/luau_host_trampoline.cpp
	script/luau_sandbox.cpp
	script/luau_prototype_tree.cpp
	script/luau_mod_settings.cpp
	script/luau_prototype_registry.cpp
	script/luau_bridge_data.cpp
	script/luau_bridge_gui.cpp
	script/luau_bridge_runtime.cpp
	script/luau_events.cpp
	script/luau_commands.cpp
	script/luau_rules.cpp
	script/luau_systems.cpp
	script/luau_activation.cpp
	script/luau_save_codec.cpp
	script/luau_save_lifecycle.cpp
	script/luau_dts_emitter.cpp
	physics/physics.cpp
	physics/bodies.cpp
	physics/character.cpp
	physics/spatial_hash.cpp
	studio/document_store.cpp
	studio/pie_coordinator.cpp
	anim.cpp
)

engine_library(engine_sim
	TYPE ${_engine_sim_lib_type}
	ALIAS engine::sim
	HEADER_BASE "${_engine_root}"
	SOURCES ${_engine_sim_sources}
	HEADERS
		runtime.hpp
		event_queue.hpp
		rule_pipeline.hpp
		event_bus.hpp
		scheduler.hpp
		scaling_math.hpp
		rng_modes.hpp
		identity.hpp
		input_frame.hpp
		input_glyphs.hpp
		rewind.hpp
		replay.hpp
		dev_command_registry.hpp
		mod_data.hpp
		mod_gui.hpp
		mod_options.hpp
		mod_profile.hpp
		game_host.hpp
		host_bridge.hpp
		module/host_vfs_bridge.hpp
		late_input_latch.hpp
		luau_host.hpp
		luau_sandbox.hpp
		physics.hpp
		spatial_hash.hpp
		anim.hpp
		save_schema.hpp
		studio/document_store.hpp
		studio/pie_coordinator.hpp
	PUBLIC_LIBS
		engine::core
		ankerl::unordered_dense
		engine::game_abi
	PRIVATE_LIBS
		engine::platform_os
		Threads::Threads
		Luau::Compiler
		Luau::VM
		Luau::Ast
)
if(TARGET box3d::box3d)
	target_link_libraries(engine_sim PRIVATE box3d::box3d)
	target_compile_definitions(engine_sim PRIVATE ENGINE_HAS_BOX3D=1)
endif()
engine_enable_pch(engine_sim)

if(BUILD_TESTING)
	engine_test(engine_sim_tests
		SOURCES
			tests/events_scheduler.cpp
			tests/luau_mod_test.cpp
			tests/mod_config_test.cpp
			tests/replay_test.cpp
			tests/snapshot_rewind_test.cpp
			tests/system_layers_test.cpp
			tests/physics_test.cpp
			tests/engine_contract_test.cpp
			tests/module_hot_reload_test.cpp
		LIBS engine::sim engine::platform_os
	)
	engine_enable_pch(engine_sim_tests)

	# Strictly flat C ABI game modules: zero link dependency on libengine_sim or libengine_core.
	engine_library(test_module_v1 TYPE SHARED SOURCES tests/test_module.cpp PRIVATE_LIBS engine::game_abi engine::scalars)
	target_compile_definitions(test_module_v1 PRIVATE TEST_MODULE_REV=1)
	engine_library(test_module_v2 TYPE SHARED SOURCES tests/test_module.cpp PRIVATE_LIBS engine::game_abi engine::scalars)
	target_compile_definitions(test_module_v2 PRIVATE TEST_MODULE_REV=2)
	engine_library(test_module_bad_abi TYPE SHARED SOURCES tests/test_module_bad_abi.cpp PRIVATE_LIBS engine::game_abi engine::scalars)
	foreach(_mod IN ITEMS test_module_v1 test_module_v2 test_module_bad_abi)
		set_target_properties(${_mod} PROPERTIES
			LIBRARY_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/tests"
			RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/tests"
		)
	endforeach()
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

add_subdirectory(scaling)
