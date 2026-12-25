set(_games_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")

add_library(bof3_field STATIC
	field_camera.cpp
	personal_action_entity.cpp
	area_presenter.cpp
	field_collision.cpp
	field_controller.cpp
	field_party_actions.cpp
)
add_library(bof3::field ALIAS bof3_field)
target_compile_features(bof3_field PUBLIC cxx_std_23)
target_sources(bof3_field PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_games_root}"
	FILES
		field_camera.hpp
		personal_action_entity.hpp
		area_presenter.hpp
		field_controller.hpp
)
target_link_libraries(bof3_field
	PUBLIC
		bof3::core
		bof3::gameplay
		bof3::schema
		bof3::overlays_shared
		engine::core
		engine::sim
		openbof::sdk_api
	PRIVATE
		engine::warnings
)
if(UNIX AND NOT APPLE AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
	target_compile_options(bof3_field PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
endif()

if(BUILD_TESTING AND TARGET engine::test_main)
	add_executable(bof3_field_tests
		tests/field_controller_test.cpp
		tests/precision_parity_test.cpp
	)
	target_link_libraries(bof3_field_tests
		PRIVATE
			bof3::field
			bof3::importer
			engine::test_main
			engine::warnings
	)
	add_test(NAME bof3_field_tests COMMAND bof3_field_tests)
	set_tests_properties(bof3_field_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")
endif()
