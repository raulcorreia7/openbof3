option(OPENBOF_CONTENT_DATA "Build campaign and add-on JSON readers" ON)
if(OPENBOF_CONTENT_DATA)
	add_library(content_data STATIC src/data/manifest.cpp)
	add_library(content::data ALIAS content_data)
	target_compile_features(content_data PUBLIC cxx_std_23)
	target_sources(content_data PUBLIC
		FILE_SET HEADERS
		BASE_DIRS include
		FILES
			include/content/data/addon.hpp
			include/content/data/campaign.hpp
	)
	target_link_libraries(content_data PUBLIC engine::scalars PRIVATE PkgConfig::SIMDJSON)
endif()

add_library(content_localization STATIC
	src/localization/text.cpp
)
add_library(content::localization ALIAS content_localization)
target_compile_features(content_localization PUBLIC cxx_std_23)
target_compile_options(content_localization PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wall -Wextra>)
target_sources(content_localization PUBLIC
	FILE_SET HEADERS
	BASE_DIRS include
	FILES
		include/content/localization/text.hpp
)
target_link_libraries(content_localization PUBLIC engine::scalars)

if(BUILD_TESTING)
	add_executable(sdk_content_tests
		tests/localization/text.cpp
	)
	target_link_libraries(sdk_content_tests PRIVATE content::localization engine::test_main)

	if(TARGET content::data)
		target_sources(sdk_content_tests PRIVATE tests/addon_test.cpp tests/campaign_test.cpp)
		target_link_libraries(sdk_content_tests PRIVATE content::data)
		add_test(NAME sdk_content_data COMMAND sdk_content_tests --test-case=sdk_content_addon,sdk_content_campaign)
		set_tests_properties(sdk_content_data PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")
	endif()

	add_test(NAME sdk_content_localization COMMAND sdk_content_tests --test-case=sdk_content_localization_*)
	set_tests_properties(sdk_content_localization PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")
endif()
