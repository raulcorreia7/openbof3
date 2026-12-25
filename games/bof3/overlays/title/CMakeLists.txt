set(_games_root "${CMAKE_CURRENT_SOURCE_DIR}/../../..")

add_library(bof3_title STATIC
	fmv_stage.cpp
	title_overlay.cpp
	title_overlay_render.cpp
	title_overlay_ui_render.cpp
)
add_library(bof3::overlays::title ALIAS bof3_title)
target_compile_features(bof3_title PUBLIC cxx_std_23)
target_sources(bof3_title PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_games_root}"
	FILES
		fmv_stage.hpp
		title_overlay.hpp
)
target_link_libraries(bof3_title
	PUBLIC
		bof3::media
		bof3::save
		bof3::schema
		bof3::ui
		openbof::sdk_api
		engine::core
	PRIVATE
		engine::warnings
)

if(BUILD_TESTING)
	add_executable(bof3_title_tests
		../tests/title_test.cpp
	)
	target_link_libraries(bof3_title_tests
		PRIVATE
			bof3::overlays::title
			engine::platform
			engine::test_main
			engine::warnings
	)
	add_test(NAME bof3_title_tests COMMAND bof3_title_tests)
	set_tests_properties(bof3_title_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")
endif()
