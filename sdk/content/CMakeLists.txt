set(_content_base "${CMAKE_CURRENT_SOURCE_DIR}/..")

option(ENGINE_CONTENT_DATA "Build campaign and add-on JSON readers" ON)
if(ENGINE_CONTENT_DATA)
	engine_library(content_data
		ALIAS content::data
		HEADER_BASE "${_content_base}"
		SOURCES data/manifest.cpp
		HEADERS
			data/addon.hpp
			data/campaign.hpp
		PUBLIC_LIBS engine::scalars
		PRIVATE_LIBS engine::text_codecs
		NO_WARNINGS
	)
endif()

engine_library(content_localization
	ALIAS content::localization
	HEADER_BASE "${_content_base}"
	SOURCES localization/text.cpp
	HEADERS localization/text.hpp
	PUBLIC_LIBS engine::scalars
	NO_WARNINGS
)
target_compile_options(content_localization PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wall -Wextra>)

if(BUILD_TESTING)
	set(_content_test_libs content::localization)
	set(_content_test_defs)
	if(TARGET content::data)
		list(APPEND _content_test_libs content::data)
		list(APPEND _content_test_defs ENGINE_CONTENT_HAS_DATA=1)
	endif()
	engine_test(sdk_content_tests
		SOURCES tests/content_test.cpp
		LIBS ${_content_test_libs}
		DEFS ${_content_test_defs}
		NO_WARNINGS
	)
endif()
