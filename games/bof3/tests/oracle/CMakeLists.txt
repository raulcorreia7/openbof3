get_target_property(_decomp_build native_slots BINARY_DIR)
set(_oracle_runtime bof3_decomp_bridge bof3_code)
foreach(dep IN ITEMS bof3_psx_runtime bof3_psx_gpu psx_backend)
	if(TARGET ${dep})
		list(APPEND _oracle_runtime ${dep})
	endif()
endforeach()
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND NOT APPLE)
	list(JOIN _oracle_runtime "," _oracle_group)
	set(_oracle_runtime "$<LINK_GROUP:RESCAN,${_oracle_group}>")
endif()

function(bof3_oracle_test target source)
	engine_test(${target}
		SOURCES oracle_harness.cpp ${source}
		LIBS
			psyq_compat
			${_oracle_runtime}
			bof3::data
			bof3::sim_rules
			${ARGN}
			bof3::systems
			bof3::formats
			engine::core
			engine::sim
			sdk::api
		DEFS TARGET_PSX=0 BOF3_PORT=1
	)
	target_include_directories(${target} SYSTEM PRIVATE
		"${_decomp_root}/src"
		"${_decomp_root}/include"
		"${_decomp_build}/native"
	)
	if(MSVC)
		target_compile_options(${target} PRIVATE /J)
	else()
		target_compile_options(${target} PRIVATE -funsigned-char -fwrapv)
	endif()
endfunction()

bof3_oracle_test(bof3_oracle_tests rules_oracle_test.cpp)
bof3_oracle_test(bof3_party_world_oracle_tests party_world_oracle_test.cpp
	bof3::sim_party bof3::sim_world)
bof3_oracle_test(bof3_battle_minigames_oracle_tests battle_minigames_oracle_test.cpp
	bof3::sim_battle bof3::sim_minigames)
bof3_oracle_test(bof3_field_scenario_oracle_tests field_scenario_oracle_test.cpp
	bof3::gameplay bof3::sim_party bof3::sim_world bof3::sim_field)
bof3_oracle_test(bof3_view_modern_tests view_modern_session_test.cpp
	bof3::view bof3::gameplay bof3::sim_party bof3::sim_world bof3::sim_battle
	bof3::sim_minigames bof3::sim_field engine::modding)
target_sources(bof3_view_modern_tests PRIVATE "${PROJECT_SOURCE_DIR}/tests/fixtures/allocation_counter.cpp")
