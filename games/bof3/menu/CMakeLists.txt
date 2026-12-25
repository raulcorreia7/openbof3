set(_games_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")

add_library(bof3_menu STATIC
	camp_menu.cpp
	inn_controller.cpp
	shop_controller.cpp
	camp_scene.cpp
)
add_library(bof3::menu ALIAS bof3_menu)
target_compile_features(bof3_menu PUBLIC cxx_std_23)
target_sources(bof3_menu PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_games_root}"
	FILES
		camp_menu.hpp
		inn_controller.hpp
		shop_controller.hpp
		camp_scene.hpp
)
target_link_libraries(bof3_menu
	PUBLIC
		bof3::gameplay
		bof3::schema
		bof3::ui
		openbof::sdk_api
	PRIVATE
		bof3::slice
		engine::warnings
)
if(UNIX AND NOT APPLE AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
	target_compile_options(bof3_menu PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
endif()

if(BUILD_TESTING AND TARGET engine::test_main)
	add_executable(bof3_menu_tests
		tests/menu_domain_test.cpp
	)
	target_link_libraries(bof3_menu_tests
		PRIVATE
			bof3::menu
			bof3::slice
			engine::test_main
			engine::warnings
	)
	add_test(NAME bof3_menu_tests COMMAND bof3_menu_tests)
	set_tests_properties(bof3_menu_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")
endif()
