add_library(engine_modding STATIC
	src/luau_vm_util.cpp
	src/pack_planner.cpp
	src/settings_stage.cpp
	src/prototype_store.cpp
	src/storage_codec.cpp
	src/control_stage.cpp
)
add_library(engine::modding ALIAS engine_modding)
target_compile_features(engine_modding PUBLIC cxx_std_23)
target_sources(engine_modding PUBLIC
	FILE_SET HEADERS
	BASE_DIRS include
	FILES
		include/modding/modding.hpp
		include/modding/pack_planner.hpp
		include/modding/settings_stage.hpp
		include/modding/prototype_store.hpp
		include/modding/control_stage.hpp
)
target_link_libraries(engine_modding
	PUBLIC
		engine::sim
		engine::base
		engine::io
		engine::primitives
		ankerl::unordered_dense
	PRIVATE
		tomlplusplus::tomlplusplus
		PkgConfig::SIMDJSON
		Luau::Compiler
		Luau::VM
		Luau::Ast
		engine::warnings
)
if(UNIX AND NOT APPLE AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
	target_compile_options(engine_modding PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
endif()

if(BUILD_TESTING)
	add_executable(engine_modding_tests
		tests/modding_core_test.cpp
	)
	target_link_libraries(engine_modding_tests
		PRIVATE
			engine::modding
			engine::test_main
			engine::warnings
	)
	add_test(NAME engine_modding_tests COMMAND engine_modding_tests)
	set_tests_properties(engine_modding_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")
endif()
