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
	target_sources(engine_client_tests PRIVATE tests/display_layout_test.cpp)
endif()
