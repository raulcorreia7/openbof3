target_sources(engine_client PRIVATE
	src/render/material_maps.cpp
	src/render/shadow_atlas.cpp
	src/render/gi_volumetrics.cpp
)
target_sources(engine_client PUBLIC
	FILE_SET HEADERS
	BASE_DIRS include
	FILES
		include/engine/client/material_maps.hpp
		include/engine/client/shadow_atlas.hpp
		include/engine/client/gi_volumetrics.hpp
)

if(BUILD_TESTING)
	foreach(name IN ITEMS material_maps shadow_atlas gi_volumetrics)
		add_doctest_source(engine_client_tests engine_client_${name} tests/${name}_test.cpp)
	endforeach()
endif()
