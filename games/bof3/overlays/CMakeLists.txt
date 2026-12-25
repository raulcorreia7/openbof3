set(_games_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")

add_library(bof3_overlays_shared STATIC
	shared/psx_prim_emitter.cpp
)
add_library(bof3::overlays_shared ALIAS bof3_overlays_shared)
target_compile_features(bof3_overlays_shared PUBLIC cxx_std_23)
target_sources(bof3_overlays_shared PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_games_root}"
	FILES
		shared/program_registry.hpp
		shared/psx_prim_emitter.hpp
)
target_link_libraries(bof3_overlays_shared
	PUBLIC
		bof3::gameplay
		openbof::sdk_api
		engine::core
		engine::math
	PRIVATE
		engine::warnings
)

add_library(bof3_overlays_plchar STATIC
	plchar/plchar_programs.cpp
)
add_library(bof3::overlays_plchar ALIAS bof3_overlays_plchar)
target_compile_features(bof3_overlays_plchar PUBLIC cxx_std_23)
target_sources(bof3_overlays_plchar PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_games_root}"
	FILES
		plchar/plchar_program.hpp
)
target_link_libraries(bof3_overlays_plchar
	PUBLIC
		bof3::overlays_shared
		bof3::gameplay
	PRIVATE
		engine::warnings
)

add_library(bof3_overlays_scenario STATIC
	scenario/scena00.cpp
	scenario/scena01.cpp
	scenario/scena_childhood_early.cpp
	scenario/scena_childhood_late.cpp
	scenario/scena_early_adult.cpp
	scenario/scena_late_adult.cpp
)
add_library(bof3::overlays_scenario ALIAS bof3_overlays_scenario)
target_compile_features(bof3_overlays_scenario PUBLIC cxx_std_23)
target_sources(bof3_overlays_scenario PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_games_root}"
	FILES
		scenario/scenario_program.hpp
		scenario/scena_childhood.hpp
		scenario/scena_adult.hpp
)
target_link_libraries(bof3_overlays_scenario
	PUBLIC
		bof3::overlays_shared
	PRIVATE
		engine::warnings
)

add_library(bof3_overlays_area STATIC
	area/area_shared.cpp
	area/area_act1.cpp
	area/area_childhood.cpp
	area/area_adult.cpp
	area/area_adult_minigames.cpp
)
add_library(bof3::overlays_area ALIAS bof3_overlays_area)
target_compile_features(bof3_overlays_area PUBLIC cxx_std_23)
target_sources(bof3_overlays_area PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_games_root}"
	FILES
		area/area_program.hpp
		area/area_childhood.hpp
		area/area_adult.hpp
)
target_link_libraries(bof3_overlays_area
	PUBLIC
		bof3::overlays_shared
	PRIVATE
		engine::warnings
)

add_library(bof3_overlays_bmagic STATIC
	bmagic/bmagic_shared.cpp
	bmagic/bmagic_registry.cpp
)
add_library(bof3::overlays_bmagic ALIAS bof3_overlays_bmagic)
target_compile_features(bof3_overlays_bmagic PUBLIC cxx_std_23)
target_sources(bof3_overlays_bmagic PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_games_root}"
	FILES
		bmagic/bmagic_program.hpp
)
target_link_libraries(bof3_overlays_bmagic
	PUBLIC
		bof3::overlays_shared
		bof3::gameplay
	PRIVATE
		engine::warnings
)

add_library(bof3_overlays_boss STATIC
	boss/boss_shared.cpp
	boss/boss_registry.cpp
)
add_library(bof3::overlays_boss ALIAS bof3_overlays_boss)
target_compile_features(bof3_overlays_boss PUBLIC cxx_std_23)
target_sources(bof3_overlays_boss PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_games_root}"
	FILES
		boss/boss_program.hpp
)
target_link_libraries(bof3_overlays_boss
	PUBLIC
		bof3::overlays_shared
		bof3::gameplay
	PRIVATE
		engine::warnings
)

foreach(_ovl_tgt IN ITEMS bof3_overlays_shared bof3_overlays_plchar bof3_overlays_scenario bof3_overlays_area bof3_overlays_bmagic bof3_overlays_boss)
	if(UNIX AND NOT APPLE AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
		target_compile_options(${_ovl_tgt} PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
	endif()
endforeach()

if(BUILD_TESTING AND TARGET engine::test_main)
	add_executable(bof3_overlays_tests
		tests/overlays_test.cpp
		tests/childhood_test.cpp
		tests/adult_test.cpp
	)
	target_link_libraries(bof3_overlays_tests
		PRIVATE
			bof3::overlays_shared
			bof3::overlays_plchar
			bof3::overlays_scenario
			bof3::overlays_area
			engine::test_main
			engine::warnings
	)
	add_test(NAME bof3_overlays_tests COMMAND bof3_overlays_tests)
	set_tests_properties(bof3_overlays_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")

	add_executable(bof3_combat_overlays_tests
		tests/combat_overlays_test.cpp
	)
	target_link_libraries(bof3_combat_overlays_tests
		PRIVATE
			bof3::overlays_shared
			bof3::overlays_bmagic
			bof3::overlays_boss
			engine::test_main
			engine::warnings
	)
	add_test(NAME bof3_combat_overlays_tests COMMAND bof3_combat_overlays_tests)
	set_tests_properties(bof3_combat_overlays_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")
endif()
