find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
	pkg_check_modules(HWY QUIET IMPORTED_TARGET libhwy)
endif()

add_executable(openbof3_benchmarks openbof3_benchmarks.cpp arena.cpp ecs.cpp)
if(FOUNDATION_ZIP)
	add_executable(archive_bench archive.cpp)
	target_link_libraries(archive_bench PRIVATE foundation::host engine::core openbof3::warnings)
	set_target_properties(archive_bench PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/benchmarks")
endif()
set_target_properties(openbof3_benchmarks PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/benchmarks")
target_compile_features(openbof3_benchmarks PRIVATE cxx_std_23)
target_link_libraries(openbof3_benchmarks
	PRIVATE
		engine::client
		engine::core
		engine::sim
		ankerl::nanobench
		ankerl::unordered_dense
		mimalloc-static
		openbof3::warnings
)
if(HWY_FOUND)
	target_link_libraries(openbof3_benchmarks PRIVATE PkgConfig::HWY)
	target_compile_definitions(openbof3_benchmarks PRIVATE OPENBOF3_HAS_HWY=1)
endif()
