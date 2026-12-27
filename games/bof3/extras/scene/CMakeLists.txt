# Scene/mechanics-aware BOF3 extras: Dev Room actions and QoL party/inventory adapters.
# Depends on bof3::extras, bof3::systems, bof3::story; ZERO dependency on bof3_render.
set(_games_root "${CMAKE_CURRENT_SOURCE_DIR}/../../..")

add_library(bof3_extras_scene STATIC
	dev_room_actions.cpp
	qol_actions.cpp
)
add_library(bof3::extras_scene ALIAS bof3_extras_scene)
target_compile_features(bof3_extras_scene PUBLIC cxx_std_23)
target_sources(bof3_extras_scene PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_games_root}"
	FILES
		dev_room_actions.hpp
		qol_actions.hpp
)
target_link_libraries(bof3_extras_scene
	PUBLIC
		bof3::extras
		bof3::systems
		bof3::story
	PRIVATE
		engine::warnings
)
if(UNIX AND NOT APPLE AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
	target_compile_options(bof3_extras_scene PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
endif()

if(BUILD_TESTING AND TARGET engine::test_main)
	add_executable(bof3_extras_tests
		../tests/scaling_integration_test.cpp
		../tests/extras_test.cpp
	)
	target_link_libraries(bof3_extras_tests PRIVATE bof3::extras_scene bof3::extras engine::test_main engine::warnings)
	add_test(NAME bof3_extras_tests COMMAND bof3_extras_tests)
	set_tests_properties(bof3_extras_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")
endif()
