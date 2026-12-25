# Layer 3: games/bof3/story/{prologue,childhood,adult,data}/
set(_games_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")

add_library(bof3_scenario STATIC
	prologue/area_act1.cpp
	prologue/boss001.cpp
	prologue/scena00.cpp
	childhood/area_childhood.cpp
	childhood/bmagic_act1.cpp
	childhood/scena01.cpp
	childhood/scena_childhood_early.cpp
	childhood/scena_childhood_late.cpp
	adult/area_adult.cpp
	adult/area_adult_minigames.cpp
	adult/scena_early_adult.cpp
	adult/scena_late_adult.cpp
	data/area_shared.cpp
	data/batl_overlays.cpp
	data/bmagic_registry.cpp
	data/bmagic_shared.cpp
	data/boss_registry.cpp
	data/boss_shared.cpp
	data/plchar_programs.cpp
)
add_library(bof3::story ALIAS bof3_scenario)
add_library(bof3::overlays_scenario ALIAS bof3_scenario)
add_library(bof3::overlays_area ALIAS bof3_scenario)
add_library(bof3::overlays_bmagic ALIAS bof3_scenario)
add_library(bof3::overlays_boss ALIAS bof3_scenario)
add_library(bof3::overlays_plchar ALIAS bof3_scenario)
target_compile_features(bof3_scenario PUBLIC cxx_std_23)
target_sources(bof3_scenario PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_games_root}"
	FILES
		prologue/boss001.hpp
		childhood/area_childhood.hpp
		childhood/bmagic_act1.hpp
		childhood/scena_childhood.hpp
		adult/area_adult.hpp
		adult/scena_adult.hpp
		data/area_program.hpp
		data/batl_overlays.hpp
		data/bmagic_prim_emitter.hpp
		data/bmagic_program.hpp
		data/boss_program.hpp
		data/plchar_program.hpp
		data/program_registry.hpp
		data/scenario_program.hpp
		data/source_catalog.hpp
)
target_link_libraries(bof3_scenario
	PUBLIC
		bof3::core
		bof3::party
		bof3::field
		bof3::battle
		bof3::save
		bof3::gameplay
		bof3::schema
		openbof::sdk_api
	PRIVATE
		engine::warnings
)
if(UNIX AND NOT APPLE AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
	target_compile_options(bof3_scenario PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
endif()

if(BUILD_TESTING AND TARGET engine::test_main)
	add_executable(bof3_overlays_tests tests/overlays_test.cpp)
	target_link_libraries(bof3_overlays_tests PRIVATE bof3::story engine::test_main engine::warnings)
	add_test(NAME bof3_overlays_tests COMMAND bof3_overlays_tests)
	set_tests_properties(bof3_overlays_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")

	add_executable(bof3_childhood_tests tests/childhood_test.cpp)
	target_link_libraries(bof3_childhood_tests PRIVATE bof3::story engine::test_main engine::warnings)
	add_test(NAME bof3_childhood_tests COMMAND bof3_childhood_tests)
	set_tests_properties(bof3_childhood_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")

	add_executable(bof3_adult_tests tests/adult_test.cpp)
	target_link_libraries(bof3_adult_tests PRIVATE bof3::story engine::test_main engine::warnings)
	add_test(NAME bof3_adult_tests COMMAND bof3_adult_tests)
	set_tests_properties(bof3_adult_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")

	add_executable(bof3_combat_overlays_tests tests/combat_overlays_test.cpp)
	target_link_libraries(bof3_combat_overlays_tests PRIVATE bof3::story engine::test_main engine::warnings)
	add_test(NAME bof3_combat_overlays_tests COMMAND bof3_combat_overlays_tests)
	set_tests_properties(bof3_combat_overlays_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")

	add_executable(bof3_battle_tests tests/battle_domain_test.cpp)
	target_link_libraries(bof3_battle_tests PRIVATE bof3::story engine::test_main engine::warnings)
	add_test(NAME bof3_battle_tests COMMAND bof3_battle_tests)
	set_tests_properties(bof3_battle_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")
endif()
