find_package(PkgConfig REQUIRED)
pkg_check_modules(OPENBOF3_SHADERC REQUIRED IMPORTED_TARGET shaderc)

add_library(engine_slang STATIC
	src/shader_compiler.cpp
)
add_library(engine::slang ALIAS engine_slang)
add_library(openbof3::engine_slang ALIAS engine_slang)
target_compile_features(engine_slang PUBLIC cxx_std_23)
target_sources(engine_slang PUBLIC
	FILE_SET HEADERS
	BASE_DIRS include
	FILES
		include/engine/slang/shader_compiler.hpp
)
target_link_libraries(engine_slang
	PUBLIC
		engine::core
	PRIVATE
		openbof3::warnings
		PkgConfig::OPENBOF3_SHADERC
)
