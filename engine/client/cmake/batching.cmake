target_sources(engine_client PRIVATE src/render/draw_batcher.cpp)
target_sources(engine_client PUBLIC
	FILE_SET HEADERS
	BASE_DIRS include
	FILES
		include/engine/client/draw_batcher.hpp
)

if(BUILD_TESTING)
	target_sources(engine_client_alloc_tests PRIVATE tests/draw_batcher_test.cpp)
endif()
