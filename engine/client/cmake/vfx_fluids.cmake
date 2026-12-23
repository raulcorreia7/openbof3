target_sources(engine_client PRIVATE
	src/render/gpu_particles.cpp
	src/render/fluid_sim.cpp
	src/feedback/camera_shake.cpp
)
target_sources(engine_client PUBLIC
	FILE_SET HEADERS
	BASE_DIRS include
	FILES
		include/engine/client/gpu_particles.hpp
		include/engine/client/fluid_sim.hpp
		include/engine/client/camera_shake.hpp
)

if(BUILD_TESTING)
	add_executable(engine_client_gpu_particles_tests tests/gpu_particles_test.cpp ${PROJECT_SOURCE_DIR}/tests/fixtures/allocation_counter.cpp)
	target_link_libraries(engine_client_gpu_particles_tests PRIVATE engine::client engine::base engine::test_main engine::warnings)
	add_test(NAME engine_client_gpu_particles COMMAND engine_client_gpu_particles_tests)

	add_executable(engine_client_fluid_sim_tests tests/fluid_sim_test.cpp ${PROJECT_SOURCE_DIR}/tests/fixtures/allocation_counter.cpp)
	target_link_libraries(engine_client_fluid_sim_tests PRIVATE engine::client engine::base engine::test_main engine::warnings)
	add_test(NAME engine_client_fluid_sim COMMAND engine_client_fluid_sim_tests)

	add_executable(engine_client_camera_shake_tests tests/camera_shake_test.cpp ${PROJECT_SOURCE_DIR}/tests/fixtures/allocation_counter.cpp)
	target_link_libraries(engine_client_camera_shake_tests PRIVATE engine::client engine::base engine::test_main engine::warnings)
	add_test(NAME engine_client_camera_shake COMMAND engine_client_camera_shake_tests)
endif()
