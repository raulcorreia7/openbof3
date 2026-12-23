target_sources(engine_client PRIVATE
	src/render/vsm.cpp
	src/render/sky_light.cpp
	src/render/lightmaps.cpp
)
target_sources(engine_client PUBLIC
	FILE_SET HEADERS
	BASE_DIRS include
	FILES
		include/engine/client/vsm.hpp
		include/engine/client/sky_light.hpp
		include/engine/client/lightmaps.hpp
)
if(BUILD_TESTING)
	add_doctest_source(engine_client_tests engine_client_vsm tests/vsm_test.cpp)
	add_doctest_source(engine_client_tests engine_client_sky_light tests/sky_light_test.cpp)
	add_doctest_source(engine_client_tests engine_client_lightmaps tests/lightmaps_test.cpp)
endif()
