# Non-original-game BOF3 extras: scaling runtime, enhanced settings, achievements,
# StudioHd FDN reverb, Dev Room map/roster, and extra HUD overlay planning.
# Zero dependency on bof3_systems, bof3_story, or bof3_render.
set(_games_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")

add_library(bof3_extras STATIC
	achievements.cpp
	dev_room_map.cpp
	dev_room_roster.cpp
	hud_overlays.cpp
	scaling_runtime.cpp
	studio_hd_reverb.cpp
)
add_library(bof3::extras ALIAS bof3_extras)
target_compile_features(bof3_extras PUBLIC cxx_std_23)
target_sources(bof3_extras PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_games_root}"
	FILES
		achievements.hpp
		cheats.hpp
		dev_room.hpp
		enhanced_settings.hpp
		feedback.hpp
		gameplay_fixes.hpp
		hud_overlays.hpp
		qol.hpp
		scaling_runtime.hpp
		studio_hd_reverb.hpp
)
target_link_libraries(bof3_extras
	PUBLIC
		bof3::schema
		engine::core
		engine::sim
		engine::scaling
	PRIVATE
		engine::scaling_toml
		engine::warnings
)
if(UNIX AND NOT APPLE AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
	target_compile_options(bof3_extras PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
endif()

if(BUILD_TESTING AND TARGET engine::test_main)
	add_executable(bof3_extras_tests
		tests/scaling_integration_test.cpp
		tests/extras_test.cpp
	)
	target_link_libraries(bof3_extras_tests PRIVATE bof3::extras engine::test_main engine::warnings)
	add_test(NAME bof3_extras_tests COMMAND bof3_extras_tests)
	set_tests_properties(bof3_extras_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")
endif()
