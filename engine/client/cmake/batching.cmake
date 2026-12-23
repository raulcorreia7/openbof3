target_sources(engine_client PRIVATE src/render/draw_batcher.cpp)
target_sources(engine_client PUBLIC
	FILE_SET HEADERS
	BASE_DIRS include
	FILES
		include/engine/client/draw_batcher.hpp
)

if(BUILD_TESTING)
	add_executable(engine_client_draw_batcher_tests
		tests/draw_batcher_test.cpp
		${PROJECT_SOURCE_DIR}/tests/fixtures/allocation_counter.cpp
	)
	target_link_libraries(engine_client_draw_batcher_tests PRIVATE engine::client engine::base engine::test_main engine::warnings)
	add_test(NAME engine_client_draw_batcher COMMAND engine_client_draw_batcher_tests)
endif()
