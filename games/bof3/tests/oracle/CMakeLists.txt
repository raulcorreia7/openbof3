# Phase 2.2: Executable Differential Oracle Harness & Rules Verification Suite.

set(_decomp_root "${PROJECT_SOURCE_DIR}/third_party/bof3-decomp")
set(_bridge_gen_root "${PROJECT_BINARY_DIR}/games/bof3/bridge/generated")
set(_decomp_native_root "${PROJECT_BINARY_DIR}/games/bof3/bridge/decomp/native")

add_executable(bof3_oracle_tests
	oracle_harness.cpp
	rules_oracle_test.cpp
)

set_target_properties(bof3_oracle_tests PROPERTIES
	CXX_STANDARD 23
	CXX_STANDARD_REQUIRED ON
	CXX_EXTENSIONS OFF
)

target_include_directories(bof3_oracle_tests PRIVATE
	"${PROJECT_SOURCE_DIR}"
	"${PROJECT_SOURCE_DIR}/games/bof3/runtime"
	"${PROJECT_SOURCE_DIR}/games/bof3/bridge"
	"${_bridge_gen_root}"
)

target_include_directories(bof3_oracle_tests SYSTEM PRIVATE
	"${_decomp_root}/src"
	"${_decomp_root}/include"
	"${_decomp_native_root}"
)

if(MSVC)
	target_compile_options(bof3_oracle_tests PRIVATE /J -DTARGET_PSX=0 -DBOF3_PORT=1)
else()
	target_compile_options(bof3_oracle_tests PRIVATE -funsigned-char -fwrapv -DTARGET_PSX=0 -DBOF3_PORT=1)
endif()

set(_oracle_rescan_libs bof3_decomp_bridge bof3_code)
foreach(_dep IN ITEMS bof3_psx_runtime bof3_psx_gpu psx_backend)
	if(TARGET ${_dep})
		list(APPEND _oracle_rescan_libs ${_dep})
	endif()
endforeach()

if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND NOT APPLE)
	target_link_libraries(bof3_oracle_tests PRIVATE
		psyq_compat
		"$<LINK_GROUP:RESCAN,${_oracle_rescan_libs}>"
		bof3::data
		bof3::sim_rules
		bof3::systems
		bof3::formats
		engine::core
		engine::sim
		sdk::api
		engine::test_main
		engine::warnings
	)
else()
	target_link_libraries(bof3_oracle_tests PRIVATE
		psyq_compat
		${_oracle_rescan_libs}
		bof3::data
		bof3::sim_rules
		bof3::systems
		bof3::formats
		engine::core
		engine::sim
		sdk::api
		engine::test_main
		engine::warnings
	)
endif()

add_test(NAME bof3_oracle_tests COMMAND bof3_oracle_tests)
set_tests_properties(bof3_oracle_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")

# Phase 2.4: Party, Shop, Master, Gene, Save/Load .mcr, World Map, Boat, Phase Stack, and i18n Dialogue Oracle Suite.
add_executable(bof3_party_world_oracle_tests
	oracle_harness.cpp
	party_world_oracle_test.cpp
)

set_target_properties(bof3_party_world_oracle_tests PROPERTIES
	CXX_STANDARD 23
	CXX_STANDARD_REQUIRED ON
	CXX_EXTENSIONS OFF
)

target_include_directories(bof3_party_world_oracle_tests PRIVATE
	"${PROJECT_SOURCE_DIR}"
	"${PROJECT_SOURCE_DIR}/games/bof3/runtime"
	"${PROJECT_SOURCE_DIR}/games/bof3/bridge"
	"${_bridge_gen_root}"
)

target_include_directories(bof3_party_world_oracle_tests SYSTEM PRIVATE
	"${_decomp_root}/src"
	"${_decomp_root}/include"
	"${_decomp_native_root}"
)

if(MSVC)
	target_compile_options(bof3_party_world_oracle_tests PRIVATE /J -DTARGET_PSX=0 -DBOF3_PORT=1)
else()
	target_compile_options(bof3_party_world_oracle_tests PRIVATE -funsigned-char -fwrapv -DTARGET_PSX=0 -DBOF3_PORT=1)
endif()

if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND NOT APPLE)
	target_link_libraries(bof3_party_world_oracle_tests PRIVATE
		psyq_compat
		"$<LINK_GROUP:RESCAN,${_oracle_rescan_libs}>"
		bof3::data
		bof3::sim_rules
		bof3::sim_party
		bof3::sim_world
		bof3::systems
		bof3::formats
		engine::core
		engine::sim
		sdk::api
		engine::test_main
		engine::warnings
	)
else()
	target_link_libraries(bof3_party_world_oracle_tests PRIVATE
		psyq_compat
		${_oracle_rescan_libs}
		bof3::data
		bof3::sim_rules
		bof3::sim_party
		bof3::sim_world
		bof3::systems
		bof3::formats
		engine::core
		engine::sim
		sdk::api
		engine::test_main
		engine::warnings
	)
endif()

add_test(NAME bof3_party_world_oracle_tests COMMAND bof3_party_world_oracle_tests)
set_tests_properties(bof3_party_world_oracle_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")

# Phase 2.5: Battle, Boss AI, Spell Pipeline, Fishing, and Fairy Village Differential Oracle Suite.
add_executable(bof3_battle_minigames_oracle_tests
	oracle_harness.cpp
	battle_minigames_oracle_test.cpp
)

set_target_properties(bof3_battle_minigames_oracle_tests PROPERTIES
	CXX_STANDARD 23
	CXX_STANDARD_REQUIRED ON
	CXX_EXTENSIONS OFF
)

target_include_directories(bof3_battle_minigames_oracle_tests PRIVATE
	"${PROJECT_SOURCE_DIR}"
	"${PROJECT_SOURCE_DIR}/games/bof3/runtime"
	"${PROJECT_SOURCE_DIR}/games/bof3/bridge"
	"${_bridge_gen_root}"
)

target_include_directories(bof3_battle_minigames_oracle_tests SYSTEM PRIVATE
	"${_decomp_root}/src"
	"${_decomp_root}/include"
	"${_decomp_native_root}"
)

if(MSVC)
	target_compile_options(bof3_battle_minigames_oracle_tests PRIVATE /J -DTARGET_PSX=0 -DBOF3_PORT=1)
else()
	target_compile_options(bof3_battle_minigames_oracle_tests PRIVATE -funsigned-char -fwrapv -DTARGET_PSX=0 -DBOF3_PORT=1)
endif()

if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND NOT APPLE)
	target_link_libraries(bof3_battle_minigames_oracle_tests PRIVATE
		psyq_compat
		"$<LINK_GROUP:RESCAN,${_oracle_rescan_libs}>"
		bof3::data
		bof3::sim_rules
		bof3::sim_battle
		bof3::sim_minigames
		bof3::systems
		bof3::formats
		engine::core
		engine::sim
		sdk::api
		engine::test_main
		engine::warnings
	)
else()
	target_link_libraries(bof3_battle_minigames_oracle_tests PRIVATE
		psyq_compat
		${_oracle_rescan_libs}
		bof3::data
		bof3::sim_rules
		bof3::sim_battle
		bof3::sim_minigames
		bof3::systems
		bof3::formats
		engine::core
		engine::sim
		sdk::api
		engine::test_main
		engine::warnings
	)
endif()

add_test(NAME bof3_battle_minigames_oracle_tests COMMAND bof3_battle_minigames_oracle_tests)
set_tests_properties(bof3_battle_minigames_oracle_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")

# Phase 2.6: Field Movement, Height/Collision, Party Gather/Jump, Camera, Actor/Setup Script VM, Portals, and SCENA00..SCENA19 Oracle Suite.
add_executable(bof3_field_scenario_oracle_tests
	oracle_harness.cpp
	field_scenario_oracle_test.cpp
)

set_target_properties(bof3_field_scenario_oracle_tests PROPERTIES
	CXX_STANDARD 23
	CXX_STANDARD_REQUIRED ON
	CXX_EXTENSIONS OFF
)

target_include_directories(bof3_field_scenario_oracle_tests PRIVATE
	"${PROJECT_SOURCE_DIR}"
	"${PROJECT_SOURCE_DIR}/games/bof3/runtime"
	"${PROJECT_SOURCE_DIR}/games/bof3/bridge"
	"${_bridge_gen_root}"
)

target_include_directories(bof3_field_scenario_oracle_tests SYSTEM PRIVATE
	"${_decomp_root}/src"
	"${_decomp_root}/include"
	"${_decomp_native_root}"
)

if(MSVC)
	target_compile_options(bof3_field_scenario_oracle_tests PRIVATE /J -DTARGET_PSX=0 -DBOF3_PORT=1)
else()
	target_compile_options(bof3_field_scenario_oracle_tests PRIVATE -funsigned-char -fwrapv -DTARGET_PSX=0 -DBOF3_PORT=1)
endif()

if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND NOT APPLE)
	target_link_libraries(bof3_field_scenario_oracle_tests PRIVATE
		psyq_compat
		"$<LINK_GROUP:RESCAN,${_oracle_rescan_libs}>"
		bof3::data
		bof3::gameplay
		bof3::sim_rules
		bof3::sim_party
		bof3::sim_world
		bof3::sim_field
		bof3::systems
		bof3::formats
		engine::core
		engine::sim
		sdk::api
		engine::test_main
		engine::warnings
	)
else()
	target_link_libraries(bof3_field_scenario_oracle_tests PRIVATE
		psyq_compat
		${_oracle_rescan_libs}
		bof3::data
		bof3::gameplay
		bof3::sim_rules
		bof3::sim_party
		bof3::sim_world
		bof3::sim_field
		bof3::systems
		bof3::formats
		engine::core
		engine::sim
		sdk::api
		engine::test_main
		engine::warnings
	)
endif()

add_test(NAME bof3_field_scenario_oracle_tests COMMAND bof3_field_scenario_oracle_tests)
set_tests_properties(bof3_field_scenario_oracle_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")

# Plane 4 View Adapter, Option D Hybrid 3D Shadows, Tangent-Space PBR, and 4-Plane ModernGameSession Suite.
add_executable(bof3_view_modern_tests
	oracle_harness.cpp
	view_modern_session_test.cpp
)

set_target_properties(bof3_view_modern_tests PROPERTIES
	CXX_STANDARD 23
	CXX_STANDARD_REQUIRED ON
	CXX_EXTENSIONS OFF
)

target_include_directories(bof3_view_modern_tests PRIVATE
	"${PROJECT_SOURCE_DIR}"
	"${PROJECT_SOURCE_DIR}/games/bof3/runtime"
	"${PROJECT_SOURCE_DIR}/games/bof3/bridge"
	"${_bridge_gen_root}"
)

target_include_directories(bof3_view_modern_tests SYSTEM PRIVATE
	"${_decomp_root}/src"
	"${_decomp_root}/include"
	"${_decomp_native_root}"
)

if(MSVC)
	target_compile_options(bof3_view_modern_tests PRIVATE /J -DTARGET_PSX=0 -DBOF3_PORT=1)
else()
	target_compile_options(bof3_view_modern_tests PRIVATE -funsigned-char -fwrapv -DTARGET_PSX=0 -DBOF3_PORT=1)
endif()

if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND NOT APPLE)
	target_link_libraries(bof3_view_modern_tests PRIVATE
		psyq_compat
		"$<LINK_GROUP:RESCAN,${_oracle_rescan_libs}>"
		bof3::view
		bof3::data
		bof3::gameplay
		bof3::sim_rules
		bof3::sim_party
		bof3::sim_world
		bof3::sim_battle
		bof3::sim_minigames
		bof3::sim_field
		bof3::systems
		bof3::formats
		engine::core
		engine::sim
		engine::modding
		sdk::api
		engine::test_main
		engine::warnings
	)
else()
	target_link_libraries(bof3_view_modern_tests PRIVATE
		psyq_compat
		${_oracle_rescan_libs}
		bof3::view
		bof3::data
		bof3::gameplay
		bof3::sim_rules
		bof3::sim_party
		bof3::sim_world
		bof3::sim_battle
		bof3::sim_minigames
		bof3::sim_field
		bof3::systems
		bof3::formats
		engine::core
		engine::sim
		engine::modding
		sdk::api
		engine::test_main
		engine::warnings
	)
endif()

add_test(NAME bof3_view_modern_tests COMMAND bof3_view_modern_tests)
set_tests_properties(bof3_view_modern_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")
