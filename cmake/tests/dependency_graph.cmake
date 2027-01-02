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

function(engine_run_fixture name)
	cmake_parse_arguments(ARG "FAIL" "" "EXPECT" ${ARGN})
	set(source_dir "${WORKDIR}/${name}")
	set(build_dir "${WORKDIR}/${name}-build")
	file(REMOVE_RECURSE "${source_dir}" "${build_dir}")
	file(MAKE_DIRECTORY "${source_dir}")
	file(WRITE "${source_dir}/dummy.c" "int engine_dependency_graph_fixture(void) { return 0; }\n")

	if(name STREQUAL "valid")
		set(body [=[
add_library(engine_primitives INTERFACE)
add_library(engine::primitives ALIAS engine_primitives)
add_library(engine_io INTERFACE)
target_link_libraries(engine_io INTERFACE $<BUILD_INTERFACE:engine::primitives>)
add_library(engine::io ALIAS engine_io)
add_library(engine_platform_os STATIC dummy.c)
add_library(engine::platform_os ALIAS engine_platform_os)
target_link_libraries(engine_platform_os PUBLIC engine::primitives)
add_library(engine_core STATIC dummy.c)
add_library(engine::core ALIAS engine_core)
target_link_libraries(engine_core PUBLIC engine::io engine::platform_os)
add_library(engine_sim STATIC dummy.c)
add_library(engine::sim ALIAS engine_sim)
target_link_libraries(engine_core PRIVATE "$<$<TARGET_EXISTS:engine::sim>:engine_io>")
add_library(engine_pack STATIC dummy.c)
add_library(engine::pack ALIAS engine_pack)
target_link_libraries(engine_pack PUBLIC engine::io)
add_library(content_localization STATIC dummy.c)
add_library(content::localization ALIAS content_localization)
add_library(bof3_formats STATIC dummy.c)
add_library(bof3::formats ALIAS bof3_formats)
target_link_libraries(bof3_formats PUBLIC content::localization)
add_library(bof3_importer STATIC dummy.c)
target_link_libraries(bof3_importer PRIVATE engine::pack bof3::formats)
add_library(host_headless STATIC dummy.c)
target_link_libraries(host_headless PRIVATE engine_pack)
]=])
	elseif(name STREQUAL "reverse")
		set(body [=[
add_library(engine_core STATIC dummy.c)
add_library(engine::core ALIAS engine_core)
add_library(engine_primitives INTERFACE)
target_link_libraries(engine_primitives INTERFACE $<BUILD_INTERFACE:engine::core>)
add_library(bof3_gameplay INTERFACE)
target_link_libraries(bof3_gameplay INTERFACE $<LINK_ONLY:engine::core>)
add_library(bof3_emi STATIC dummy.c)
add_library(host_headless STATIC dummy.c)
target_link_libraries(host_headless PRIVATE $<TARGET_NAME_IF_EXISTS:bof3_emi>)
add_library(engine_io INTERFACE)
add_library(engine_platform_os INTERFACE)
add_library(engine_platform INTERFACE)
add_library(engine_archive INTERFACE)
target_link_libraries(engine_platform_os INTERFACE engine_io)
target_link_libraries(engine_archive INTERFACE engine_platform)
target_link_libraries(engine_core PRIVATE engine_archive)
target_link_libraries(engine_io INTERFACE $<INSTALL_INTERFACE:engine_platform>)
add_library(content_localization STATIC dummy.c)
add_library(bof3_formats STATIC dummy.c)
target_link_libraries(content_localization PRIVATE bof3_formats)
add_library(engine_sdk INTERFACE)
target_link_libraries(engine_sdk INTERFACE bof3_formats)
]=])
	elseif(name STREQUAL "missing")
		file(MAKE_DIRECTORY "${source_dir}/engine/core")
		file(WRITE "${source_dir}/engine/core/CMakeLists.txt"
			"add_library(accidental_bridge INTERFACE)\n"
			"target_link_libraries(accidental_bridge INTERFACE engine_core)\n")
		set(body [=[
add_library(engine_core STATIC dummy.c)
add_subdirectory(engine/core)
]=])
	elseif(name STREQUAL "indirect")
		set(body [=[
add_library(engine_sim OBJECT dummy.c)
add_library(engine::sim ALIAS engine_sim)
add_library(engine_client STATIC dummy.c)
add_library(engine_io STATIC dummy.c)
add_library(wrapper INTERFACE IMPORTED)
set_property(TARGET wrapper PROPERTY INTERFACE_LINK_LIBRARIES engine::sim)
target_link_libraries(engine_io PRIVATE "$<$<CONFIG:Release>:wrapper;engine_client>")
add_library(engine_core STATIC dummy.c)
set_property(TARGET engine_core PROPERTY INTERFACE_LINK_LIBRARIES_DIRECT "$<LINK_GROUP:RESCAN,engine_client>")
add_library(engine_game_sdk INTERFACE)
target_link_libraries(engine_game_sdk INTERFACE "$<IF:$<BOOL:0>,engine::sim,engine_core>")
add_library(engine_pack STATIC dummy.c)
target_link_libraries(engine_pack PRIVATE debug engine_core)
add_library(bof3_game STATIC dummy.c)
add_library(bof3_importer SHARED IMPORTED)
target_link_libraries(bof3_game PRIVATE bof3_importer)
add_library(extra_objects INTERFACE)
target_sources(extra_objects INTERFACE $<TARGET_OBJECTS:engine_sim>)
add_library(bof3_gameplay INTERFACE)
target_link_libraries(bof3_gameplay INTERFACE extra_objects)
add_library(engine_sdk_client INTERFACE)
target_link_libraries(engine_sdk_client INTERFACE engine_client)
target_link_libraries(bof3_game PRIVATE engine_sdk_client)
add_library(bof3_modern_game STATIC dummy.c)
add_library(bof3_view STATIC dummy.c)
add_library(bof3_decomp_bridge STATIC dummy.c)
target_link_libraries(bof3_modern_game PRIVATE bof3_view)
target_link_libraries(bof3_view PRIVATE bof3_decomp_bridge)
add_library(host_headless STATIC dummy.c)
target_link_libraries(host_headless PRIVATE engine_sdk_client)
]=])
	elseif(name STREQUAL "cycle")
		set(body [=[
add_library(bof3_game STATIC dummy.c)
add_library(bof3_importer STATIC dummy.c)
target_link_libraries(bof3_game PRIVATE bof3_importer)
target_link_libraries(bof3_importer PRIVATE bof3_game)
]=])
	else()
		message(FATAL_ERROR "dependency-graph test: unknown fixture '${name}'")
	endif()

	file(WRITE "${source_dir}/CMakeLists.txt"
		"cmake_minimum_required(VERSION 3.25)\n"
		"project(EngineDependencyGraphFixture LANGUAGES C)\n"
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

engine_run_fixture(valid)
engine_run_fixture(reverse FAIL
	EXPECT
		"engine_primitives -> engine_core"
		"forbidden gameplay base dependency: bof3_gameplay -> engine_core"
		"host_headless -> bof3_emi"
		"engine_io -> engine_platform"
		"engine_platform_os -> engine_io"
		"engine_archive -> engine_platform"
		"content_localization -> bof3_formats"
		"engine_sdk -> bof3_formats"
		"engine_core -> engine_archive"
)
engine_run_fixture(missing FAIL EXPECT "unclassified target accidental_bridge")
engine_run_fixture(indirect FAIL EXPECT
	"engine_io -> engine_sim"
	"engine_io -> engine_client"
	"engine_core -> engine_client"
	"engine_game_sdk -> engine_sim"
	"engine_game_sdk -> engine_core"
	"engine_pack -> engine_core"
	"bof3_game -> bof3_importer"
	"bof3_gameplay -> engine_sim"
	"bof3_game reaches engine_client"
	"bof3_modern_game reaches bof3_decomp_bridge"
	"host_headless reaches engine_client"
)
engine_run_fixture(cycle FAIL
	EXPECT
		"dependency cycle"
		"bof3_game -> bof3_importer -> bof3_game"
)
message(STATUS "dependency-graph tests: valid, reverse, missing, indirect, cycle passed")
