# RmlUi component library and 1:1 legacy/modern UI screen validation targets.
# Kept strictly under a _test target so bof3_game and bof3_slice remain free of engine::client.
if(BUILD_TESTING AND TARGET openbof::sdk_client)
	add_library(bof3_ui_screens_test STATIC
		src/ui/bof3_ui_viewmodel.cpp
		src/ui/bof3_ui_system.cpp
		src/ui/ui_screen_validator.cpp
	)
	target_compile_features(bof3_ui_screens_test PUBLIC cxx_std_23)
	target_sources(bof3_ui_screens_test PUBLIC
		FILE_SET HEADERS
		BASE_DIRS include
		FILES
			include/bof3/ui/bof3_ui_viewmodel.hpp
			include/bof3/ui/bof3_ui_system.hpp
			include/bof3/ui/ui_screen_validator.hpp
	)
	target_link_libraries(bof3_ui_screens_test
		PUBLIC
			openbof::sdk_client
		PRIVATE
			engine::warnings
	)
	target_link_libraries(bof3_runtime_tests PRIVATE bof3_ui_screens_test)
	target_compile_definitions(bof3_runtime_tests PRIVATE BOF3_UI_DIR="${CMAKE_CURRENT_SOURCE_DIR}/ui")
	add_doctest_source(bof3_runtime_tests bof3_ui_screens tests/ui_screens_test.cpp)
endif()
