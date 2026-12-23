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
	target_sources(engine_client_alloc_tests PRIVATE
		tests/gpu_particles_test.cpp
		tests/fluid_sim_test.cpp
		tests/camera_shake_test.cpp
	)
endif()
