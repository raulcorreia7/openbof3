add_library(openbof3_sdk_modding STATIC
	src/prototype_registry.cpp
	src/hook_registry.cpp
	src/trigger_registry.cpp
	src/mod_loader.cpp
	src/custom_area.cpp
)
add_library(openbof3::sdk_modding ALIAS openbof3_sdk_modding)
target_compile_features(openbof3_sdk_modding PUBLIC cxx_std_23)
target_sources(openbof3_sdk_modding PUBLIC
	FILE_SET HEADERS
	BASE_DIRS include
	FILES
		include/openbof3/modding/prototype_registry.hpp
		include/openbof3/modding/hook_registry.hpp
		include/openbof3/modding/trigger_registry.hpp
		include/openbof3/modding/mod_loader.hpp
		include/openbof3/modding/custom_area.hpp
)
target_link_libraries(openbof3_sdk_modding
	PUBLIC
		openbof3::sdk_pack
		openbof3::sdk_api
		engine::sim
		foundation::io
	PRIVATE
		foundation::host
		tomlplusplus::tomlplusplus
		openbof3::warnings
)
if(UNIX AND NOT APPLE)
	target_compile_options(openbof3_sdk_modding PRIVATE -fno-gnu-unique)
endif()

if(BUILD_TESTING)
	add_executable(sdk_modding_tests)
	target_include_directories(sdk_modding_tests PRIVATE "${PROJECT_SOURCE_DIR}/sdk/tests/include")
	target_link_libraries(sdk_modding_tests
		PRIVATE
			openbof3::sdk_modding
			foundation::host
			openbof3::test_main
			openbof3::warnings
	)
	add_doctest_source(sdk_modding_tests sdk_modding_prototype_registry tests/prototype_registry_test.cpp)
	add_doctest_source(sdk_modding_tests sdk_modding_hooks_triggers tests/hooks_triggers_test.cpp)
	add_doctest_source(sdk_modding_tests sdk_modding_trigger_lifetime tests/trigger_lifetime_test.cpp)
	add_doctest_source(sdk_modding_tests sdk_modding_two_stage_loader tests/two_stage_loader_test.cpp)
	add_doctest_source(sdk_modding_tests sdk_modding_custom_area tests/custom_area_test.cpp)

	find_package(Python3 COMPONENTS Interpreter)
	if(Python3_Interpreter_FOUND AND Python3_VERSION VERSION_GREATER_EQUAL "3.11")
		add_test(
			NAME openbof_cook_tests
			COMMAND ${Python3_EXECUTABLE} -B -m unittest discover -s ${PROJECT_SOURCE_DIR}/tools/cook/tests -p "test_*.py" -v
		)
	endif()
endif()
