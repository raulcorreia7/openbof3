set(_games_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")

add_library(bof3_battle STATIC
	command_ring.cpp
	turn_scheduler.cpp
	combat_actions.cpp
	combat_resolver.cpp
	../overlays/battle/batl_overlays.cpp
	../overlays/boss/boss001.cpp
	../overlays/bmagic/bmagic_act1.cpp
)
add_library(bof3::battle ALIAS bof3_battle)
target_compile_features(bof3_battle PUBLIC cxx_std_23)
target_sources(bof3_battle PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_games_root}"
	FILES
		battle_contracts.hpp
		command_ring.hpp
		turn_scheduler.hpp
		combat_resolver.hpp
		../overlays/battle/batl_overlays.hpp
		../overlays/boss/boss001.hpp
		../overlays/bmagic/bmagic_prim_emitter.hpp
		../overlays/bmagic/bmagic_act1.hpp
)
target_link_libraries(bof3_battle
	PUBLIC
		bof3::core
		bof3::gameplay
		bof3::party
		bof3::schema
		bof3::ui
		openbof::sdk_api
	PRIVATE
		engine::warnings
)
if(UNIX AND NOT APPLE AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
	target_compile_options(bof3_battle PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
endif()

if(BUILD_TESTING AND TARGET engine::test_main)
	add_executable(bof3_battle_tests
		tests/battle_domain_test.cpp
	)
	target_link_libraries(bof3_battle_tests
		PRIVATE
			bof3::battle
			engine::test_main
			engine::warnings
	)
	add_test(NAME bof3_battle_tests COMMAND bof3_battle_tests)
	set_tests_properties(bof3_battle_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")
endif()
