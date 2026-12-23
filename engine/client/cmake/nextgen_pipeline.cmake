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
	target_sources(engine_client_alloc_tests PRIVATE tests/nextgen_pipeline_test.cpp)
endif()
