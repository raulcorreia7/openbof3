add_library(engine_rhi STATIC)
add_library(engine::rhi ALIAS engine_rhi)
add_library(openbof3::engine_rhi ALIAS engine_rhi)
target_compile_features(engine_rhi PUBLIC cxx_std_23)
target_sources(engine_rhi PUBLIC
	FILE_SET HEADERS
	BASE_DIRS include
	FILES
		include/engine/rhi/rhi.hpp
)

if(OPENBOF3_RHI_BACKEND STREQUAL "null")
	target_sources(engine_rhi PRIVATE src/rhi_null.cpp)
else()
	message(STATUS "engine_rhi: backend '${OPENBOF3_RHI_BACKEND}' falling back to deterministic headless null seam")
	target_sources(engine_rhi PRIVATE src/rhi_null.cpp)
endif()

target_link_libraries(engine_rhi
	PUBLIC
		engine::core
	PRIVATE
		openbof3::warnings
)
if(OPENBOF3_USE_VMA AND TARGET vma::vma)
	target_link_libraries(engine_rhi PRIVATE vma::vma)
	target_compile_definitions(engine_rhi PRIVATE ENGINE_RHI_HAS_VMA=1)
endif()
