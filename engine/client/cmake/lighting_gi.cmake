target_sources(engine_client PRIVATE
	src/render/material_maps.cpp
)
target_sources(engine_client PUBLIC
	FILE_SET HEADERS
	BASE_DIRS include
	FILES
		include/engine/client/material_maps.hpp
)

if(BUILD_TESTING)
	target_sources(engine_client_tests PRIVATE tests/material_maps_test.cpp)
endif()
