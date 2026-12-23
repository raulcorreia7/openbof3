target_sources(engine_client PRIVATE
	src/render/display_layout.cpp
)
target_sources(engine_client PUBLIC
	FILE_SET HEADERS
	BASE_DIRS include
	FILES
		include/engine/client/display_layout.hpp
)
if(BUILD_TESTING)
	add_doctest_source(engine_client_tests engine_client_display_layout tests/display_layout_test.cpp)
endif()
