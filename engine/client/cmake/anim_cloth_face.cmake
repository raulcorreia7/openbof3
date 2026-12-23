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
	target_sources(engine_client_tests PRIVATE
		tests/skeletal_rig_test.cpp
		tests/anim_graph_test.cpp
		tests/facial_anim_test.cpp
	)
	target_sources(engine_client_alloc_tests PRIVATE tests/cloth_sim_test.cpp)
endif()
