set(_content_base "${CMAKE_CURRENT_SOURCE_DIR}/..")

option(OPENBOF_CONTENT_DATA "Build campaign and add-on JSON readers" ON)
if(OPENBOF_CONTENT_DATA)
	add_library(content_data STATIC data/manifest.cpp)
	add_library(content::data ALIAS content_data)
	target_compile_features(content_data PUBLIC cxx_std_23)
	target_sources(content_data PUBLIC
		FILE_SET HEADERS
		BASE_DIRS "${_content_base}"
		FILES
			data/addon.hpp
			data/campaign.hpp
	)
	target_link_libraries(content_data PUBLIC engine::scalars PRIVATE PkgConfig::SIMDJSON)
endif()

add_library(content_localization STATIC
	localization/text.cpp
)
add_library(content::localization ALIAS content_localization)
target_compile_features(content_localization PUBLIC cxx_std_23)
target_compile_options(content_localization PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wall -Wextra>)
target_sources(content_localization PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_content_base}"
	FILES
		localization/text.hpp
)
target_link_libraries(content_localization PUBLIC engine::scalars)

if(BUILD_TESTING)
	add_executable(sdk_content_tests
		tests/text_test.cpp
	)
	target_link_libraries(sdk_content_tests PRIVATE content::localization engine::test_main)

	if(TARGET content::data)
		target_sources(sdk_content_tests PRIVATE tests/addon_test.cpp tests/campaign_test.cpp)
		target_link_libraries(sdk_content_tests PRIVATE content::data)
	endif()

	add_test(NAME sdk_content_tests COMMAND sdk_content_tests)
	set_tests_properties(sdk_content_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")
endif()
