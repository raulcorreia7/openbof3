# Portable scalar vocabulary leaf shared by engine::base and standalone game libraries.
# Defines engine_scalars / engine::scalars with only the scalar header.
if(NOT TARGET engine_scalars)
	add_library(engine_scalars INTERFACE)
	add_library(engine::scalars ALIAS engine_scalars)
	target_compile_features(engine_scalars INTERFACE cxx_std_23)
	target_sources(engine_scalars INTERFACE
		FILE_SET HEADERS
		BASE_DIRS "${CMAKE_CURRENT_LIST_DIR}/include"
		FILES "${CMAKE_CURRENT_LIST_DIR}/include/engine/base/scalars.hpp"
	)
endif()
