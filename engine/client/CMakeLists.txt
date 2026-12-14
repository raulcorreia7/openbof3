add_library(engine_client STATIC
	src/frame_graph.cpp
	src/interpolation.cpp
	src/platform.cpp
)
add_library(engine::client ALIAS engine_client)
add_library(openbof3::engine_client ALIAS engine_client)
target_compile_features(engine_client PUBLIC cxx_std_23)
target_sources(engine_client PUBLIC
	FILE_SET HEADERS
	BASE_DIRS include
	FILES
		include/engine/client/frame_graph.hpp
		include/engine/client/interpolation.hpp
		include/engine/client/platform.hpp
)
target_link_libraries(engine_client
	PUBLIC
		engine::rhi
		engine::sim
		engine::core
	PRIVATE
		openbof3::warnings
)
if(TARGET engine::slang)
	target_link_libraries(engine_client PUBLIC engine::slang)
endif()

if(BUILD_TESTING)
	add_executable(engine_rhi_frame_graph_test ${PROJECT_SOURCE_DIR}/engine/rhi/tests/frame_graph_test.cpp)
	target_link_libraries(engine_rhi_frame_graph_test PRIVATE engine::client engine::rhi openbof3::warnings)
	if(TARGET engine::slang)
		target_link_libraries(engine_rhi_frame_graph_test PRIVATE engine::slang)
	endif()
	add_test(NAME engine_rhi_frame_graph COMMAND engine_rhi_frame_graph_test)

	add_executable(engine_client_interpolation_test tests/interpolation_test.cpp)
	target_link_libraries(engine_client_interpolation_test PRIVATE engine::client openbof3::warnings)
	add_test(NAME engine_client_interpolation COMMAND engine_client_interpolation_test)

	add_executable(engine_core_zero_frame_alloc_test tests/zero_frame_alloc_test.cpp)
	target_link_libraries(engine_core_zero_frame_alloc_test PRIVATE engine::client engine::sim engine::core openbof3::warnings)
	add_test(NAME engine_core_zero_frame_alloc COMMAND engine_core_zero_frame_alloc_test)
endif()
