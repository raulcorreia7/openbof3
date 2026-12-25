set(_games_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")

add_library(bof3_dialogue STATIC
	dialogue_box.cpp
)
add_library(bof3::dialogue ALIAS bof3_dialogue)
target_compile_features(bof3_dialogue PUBLIC cxx_std_23)
target_sources(bof3_dialogue PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_games_root}"
	FILES
		dialogue_box.hpp
)
target_link_libraries(bof3_dialogue
	PUBLIC
		bof3::gameplay
		bof3::ui
		openbof::sdk_api
		EnTT::EnTT
	PRIVATE
		engine::warnings
)
if(UNIX AND NOT APPLE AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
	target_compile_options(bof3_dialogue PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
endif()

if(BUILD_TESTING AND TARGET engine::test_main)
	add_executable(bof3_dialogue_tests
		tests/dialogue_box_test.cpp
	)
	target_link_libraries(bof3_dialogue_tests
		PRIVATE
			bof3::dialogue
			engine::test_main
			engine::warnings
	)
	add_test(NAME bof3_dialogue_tests COMMAND bof3_dialogue_tests)
	set_tests_properties(bof3_dialogue_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")
endif()
