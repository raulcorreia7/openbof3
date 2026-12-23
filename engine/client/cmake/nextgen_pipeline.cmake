target_sources(engine_client PRIVATE
	src/render/nextgen_pipeline.cpp
	src/render/nextgen_pipeline_subsystems.cpp
	src/render/nextgen_pipeline_graph.cpp
)
target_sources(engine_client PUBLIC
	FILE_SET HEADERS
	BASE_DIRS include
	FILES
		include/engine/client/nextgen_pipeline.hpp
)
if(BUILD_TESTING)
	add_executable(engine_client_nextgen_pipeline_tests
		tests/nextgen_pipeline_test.cpp
		${PROJECT_SOURCE_DIR}/tests/fixtures/allocation_counter.cpp
	)
	target_link_libraries(engine_client_nextgen_pipeline_tests PRIVATE engine::client engine::sim engine::base engine::test_main engine::warnings)
	add_test(NAME engine_client_nextgen_pipeline COMMAND engine_client_nextgen_pipeline_tests)
endif()
