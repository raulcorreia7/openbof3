engine_test(vfx_tests
	SOURCES
		vfx_test.cpp
		${VFX_SOURCES}
		${PROJECT_SOURCE_DIR}/tests/fixtures/allocation_counter.cpp
	LIBS
		engine::core
)
target_include_directories(vfx_tests PRIVATE "${PROJECT_SOURCE_DIR}")
