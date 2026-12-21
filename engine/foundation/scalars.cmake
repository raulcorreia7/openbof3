# Portable scalar vocabulary leaf shared by foundation and standalone game libraries.
# Defines foundation_scalars / foundation::scalars with only the scalar header.
if(NOT TARGET foundation_scalars)
	add_library(foundation_scalars INTERFACE)
	add_library(foundation::scalars ALIAS foundation_scalars)
	target_compile_features(foundation_scalars INTERFACE cxx_std_23)
	target_sources(foundation_scalars INTERFACE
		FILE_SET HEADERS
		BASE_DIRS "${CMAKE_CURRENT_LIST_DIR}/include"
		FILES "${CMAKE_CURRENT_LIST_DIR}/include/foundation/base/scalars.hpp"
	)
endif()
