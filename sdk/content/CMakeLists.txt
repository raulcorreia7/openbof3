set(_content_base "${CMAKE_CURRENT_SOURCE_DIR}/..")

option(OPENBOF_CONTENT_DATA "Build campaign and add-on JSON readers" ON)
if(OPENBOF_CONTENT_DATA)
	openbof_library(content_data
		ALIAS content::data
		HEADER_BASE "${_content_base}"
		SOURCES data/manifest.cpp
		HEADERS
			data/addon.hpp
			data/campaign.hpp
		PUBLIC_LIBS engine::scalars
		PRIVATE_LIBS PkgConfig::SIMDJSON
		NO_WARNINGS
	)
endif()

openbof_library(content_localization
	ALIAS content::localization
	HEADER_BASE "${_content_base}"
	SOURCES localization/text.cpp
	HEADERS localization/text.hpp
	PUBLIC_LIBS engine::scalars
	NO_WARNINGS
)
target_compile_options(content_localization PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wall -Wextra>)

if(BUILD_TESTING)
	set(_content_test_sources tests/text_test.cpp)
	set(_content_test_libs content::localization)
	if(TARGET content::data)
		list(APPEND _content_test_sources tests/addon_test.cpp tests/campaign_test.cpp)
		list(APPEND _content_test_libs content::data)
	endif()
	openbof_test(sdk_content_tests
		SOURCES ${_content_test_sources}
		LIBS ${_content_test_libs}
		NO_WARNINGS
	)
endif()
