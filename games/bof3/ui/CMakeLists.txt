set(_games_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")

add_library(bof3_ui STATIC
	bitmap_font.cpp
	portrait_atlas.cpp
	retail_ui_presenter.cpp
	view_model_snapshot.cpp
	window_chrome.cpp
)
add_library(bof3::ui ALIAS bof3_ui)
target_compile_features(bof3_ui PUBLIC cxx_std_23)
target_sources(bof3_ui PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_games_root}"
	FILES
		bitmap_font.hpp
		portrait_atlas.hpp
		retail_ui_presenter.hpp
		view_model_snapshot.hpp
		window_chrome.hpp
)
target_link_libraries(bof3_ui
	PUBLIC
		bof3::schema
		openbof::sdk_api
		engine::core
	PRIVATE
		engine::warnings
)

if(BUILD_TESTING)
	add_executable(bof3_ui_tests
		tests/ui_test.cpp
	)
	target_link_libraries(bof3_ui_tests
		PRIVATE
			bof3::ui
			engine::platform
			engine::test_main
			engine::warnings
	)
	add_test(NAME bof3_ui_tests COMMAND bof3_ui_tests)
	set_tests_properties(bof3_ui_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")
endif()
