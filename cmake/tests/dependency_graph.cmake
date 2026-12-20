# Exercises CheckDependencyGraph.cmake against small generated CMake projects.
#   cmake -DCHECK=<...>/CheckDependencyGraph.cmake
#         -DWORKDIR=<scratch-dir>
#         -P cmake/tests/dependency_graph.cmake

if(NOT CHECK)
	get_filename_component(CHECK "${CMAKE_CURRENT_LIST_DIR}/../CheckDependencyGraph.cmake" ABSOLUTE)
endif()
if(NOT WORKDIR)
	message(FATAL_ERROR "dependency-graph test: pass -DWORKDIR=<scratch-dir>")
endif()

function(openbof_run_fixture name)
	cmake_parse_arguments(ARG "FAIL" "" "EXPECT" ${ARGN})
	set(source_dir "${WORKDIR}/${name}")
	set(build_dir "${WORKDIR}/${name}-build")
	file(REMOVE_RECURSE "${source_dir}" "${build_dir}")
	file(MAKE_DIRECTORY "${source_dir}")
	file(WRITE "${source_dir}/dummy.c" "int openbof_dependency_graph_fixture(void) { return 0; }\n")

	if(name STREQUAL "valid")
		set(body [=[
add_library(foundation_base INTERFACE)
add_library(foundation::base ALIAS foundation_base)
add_library(foundation_io INTERFACE)
target_link_libraries(foundation_io INTERFACE $<BUILD_INTERFACE:foundation::base>)
add_library(foundation::io ALIAS foundation_io)
add_library(engine_core STATIC dummy.c)
add_library(engine::core ALIAS engine_core)
target_link_libraries(engine_core PUBLIC foundation::io)
add_library(openbof3_sdk_pack STATIC dummy.c)
add_library(openbof3::sdk_pack ALIAS openbof3_sdk_pack)
target_link_libraries(openbof3_sdk_pack PUBLIC engine::core)
add_library(bof3_legacy STATIC dummy.c)
target_link_libraries(bof3_legacy PRIVATE openbof3::sdk_pack)
add_library(openbof3_headless STATIC dummy.c)
target_link_libraries(openbof3_headless PRIVATE openbof3_sdk_pack)
]=])
	elseif(name STREQUAL "reverse")
		set(body [=[
add_library(engine_core STATIC dummy.c)
add_library(engine::core ALIAS engine_core)
add_library(foundation_base INTERFACE)
target_link_libraries(foundation_base INTERFACE $<BUILD_INTERFACE:engine::core>)
add_library(bof3_gameplay INTERFACE)
target_link_libraries(bof3_gameplay INTERFACE $<LINK_ONLY:engine::core>)
add_library(compat_native_mine STATIC dummy.c)
add_library(openbof3_headless STATIC dummy.c)
target_link_libraries(openbof3_headless PRIVATE $<TARGET_NAME_IF_EXISTS:compat_native_mine>)
add_library(foundation_io INTERFACE)
add_library(foundation_host INTERFACE)
target_link_libraries(foundation_io INTERFACE $<INSTALL_INTERFACE:foundation_host>)
]=])
	elseif(name STREQUAL "cycle")
		set(body [=[
add_library(bof3_game STATIC dummy.c)
add_library(bof3_legacy STATIC dummy.c)
target_link_libraries(bof3_game PRIVATE bof3_legacy)
target_link_libraries(bof3_legacy PRIVATE bof3_game)
]=])
	else()
		message(FATAL_ERROR "dependency-graph test: unknown fixture '${name}'")
	endif()

	file(WRITE "${source_dir}/CMakeLists.txt"
		"cmake_minimum_required(VERSION 3.24)\n"
		"project(OpenBOFDependencyGraphFixture LANGUAGES C)\n"
		"${body}\n"
		"include(\"\${CHECK}\")\n"
	)
	execute_process(
		COMMAND "${CMAKE_COMMAND}" -S "${source_dir}" -B "${build_dir}" "-DCHECK=${CHECK}"
		RESULT_VARIABLE result
		OUTPUT_VARIABLE stdout
		ERROR_VARIABLE stderr
	)
	string(CONCAT output "${stdout}" "${stderr}")
	if(ARG_FAIL)
		if(result EQUAL 0)
			message(FATAL_ERROR "dependency-graph test: '${name}' unexpectedly passed:\n${output}")
		endif()
		foreach(needle IN LISTS ARG_EXPECT)
			string(FIND "${output}" "${needle}" found)
			if(found EQUAL -1)
				message(FATAL_ERROR "dependency-graph test: '${name}' output missing '${needle}':\n${output}")
			endif()
		endforeach()
	else()
		if(NOT result EQUAL 0)
			message(FATAL_ERROR "dependency-graph test: '${name}' failed:\n${output}")
		endif()
		string(FIND "${output}" "dependency-graph:" found)
		if(found EQUAL -1)
			message(FATAL_ERROR "dependency-graph test: '${name}' produced no inventory:\n${output}")
		endif()
	endif()
endfunction()

openbof_run_fixture(valid)
openbof_run_fixture(reverse FAIL
	EXPECT
		"foundation -> core"
		"foundation_base -> engine_core"
		"gameplay -> engine"
		"bof3_gameplay -> engine_core"
		"openbof3_headless -> compat_native_mine"
		"foundation_io -> foundation_host"
)
openbof_run_fixture(cycle FAIL
	EXPECT
		"dependency cycle"
		"bof3_game -> bof3_legacy -> bof3_game"
)
message(STATUS "dependency-graph tests: valid, reverse, cycle passed")
