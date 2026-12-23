target_sources(engine_client PRIVATE
	src/anim/skeletal_rig.cpp
	src/anim/skeletal_rig_gltf.cpp
	src/anim/anim_graph.cpp
	src/anim/cloth_sim.cpp
	src/anim/facial_anim.cpp
)
target_sources(engine_client PUBLIC
	FILE_SET HEADERS
	BASE_DIRS include
	FILES
		include/engine/client/skeletal_rig.hpp
		include/engine/client/anim_graph.hpp
		include/engine/client/cloth_sim.hpp
		include/engine/client/facial_anim.hpp
)
target_link_libraries(engine_client PRIVATE cgltf::cgltf)

if(BUILD_TESTING)
	add_doctest_source(engine_client_tests engine_client_skeletal_rig tests/skeletal_rig_test.cpp)
	add_doctest_source(engine_client_tests engine_client_anim_graph tests/anim_graph_test.cpp)
	add_doctest_source(engine_client_tests engine_client_facial_anim tests/facial_anim_test.cpp)

	add_executable(engine_client_cloth_sim_tests tests/cloth_sim_test.cpp ${PROJECT_SOURCE_DIR}/tests/fixtures/allocation_counter.cpp)
	target_link_libraries(engine_client_cloth_sim_tests PRIVATE engine::client engine::base engine::test_main engine::warnings)
	add_test(NAME engine_client_cloth_sim COMMAND engine_client_cloth_sim_tests)
endif()
