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
add_library(engine_primitives INTERFACE)
add_library(engine::primitives ALIAS engine_primitives)
add_library(engine_io INTERFACE)
target_link_libraries(engine_io INTERFACE $<BUILD_INTERFACE:engine::primitives>)
add_library(engine::io ALIAS engine_io)
add_library(engine_base STATIC dummy.c)
add_library(engine::base ALIAS engine_base)
target_link_libraries(engine_base PUBLIC engine::io)
add_library(engine_sim STATIC dummy.c)
add_library(engine::sim ALIAS engine_sim)
target_link_libraries(engine_base PRIVATE "$<$<TARGET_EXISTS:engine::sim>:engine_io>")
add_library(openbof_sdk_pack STATIC dummy.c)
add_library(openbof::sdk_pack ALIAS openbof_sdk_pack)
target_link_libraries(openbof_sdk_pack PUBLIC engine::io)
add_library(openbof_sdk_modding_data STATIC dummy.c)
target_link_libraries(openbof_sdk_modding_data PUBLIC engine::primitives)
add_library(openbof_sdk_modding_package STATIC dummy.c)
target_link_libraries(openbof_sdk_modding_package PUBLIC engine::io openbof_sdk_pack openbof_sdk_modding_data)
add_library(content_localization STATIC dummy.c)
add_library(content::localization ALIAS content_localization)
add_library(bof3_retail STATIC dummy.c)
add_library(bof3::retail ALIAS bof3_retail)
target_link_libraries(bof3_retail PUBLIC content::localization)
add_library(bof3_legacy STATIC dummy.c)
target_link_libraries(bof3_legacy PRIVATE openbof::sdk_pack bof3::retail)
add_library(openbof_headless STATIC dummy.c)
target_link_libraries(openbof_headless PRIVATE openbof_sdk_pack)
]=])
	elseif(name STREQUAL "reverse")
		set(body [=[
add_library(engine_base STATIC dummy.c)
add_library(engine::base ALIAS engine_base)
add_library(engine_primitives INTERFACE)
target_link_libraries(engine_primitives INTERFACE $<BUILD_INTERFACE:engine::base>)
add_library(bof3_gameplay INTERFACE)
target_link_libraries(bof3_gameplay INTERFACE $<LINK_ONLY:engine::base>)
add_library(compat_native_mine STATIC dummy.c)
add_library(openbof_headless STATIC dummy.c)
target_link_libraries(openbof_headless PRIVATE $<TARGET_NAME_IF_EXISTS:compat_native_mine>)
add_library(engine_io INTERFACE)
add_library(engine_platform INTERFACE)
add_library(engine_archive INTERFACE)
target_link_libraries(engine_archive INTERFACE engine_platform)
add_library(openbof_sdk_modding_data INTERFACE)
target_link_libraries(openbof_sdk_modding_data INTERFACE engine_io)
add_library(openbof_sdk_modding_host INTERFACE)
target_link_libraries(openbof_sdk_modding_host INTERFACE engine_base)
add_library(openbof_sdk_modding_package INTERFACE)
target_link_libraries(openbof_sdk_modding_package INTERFACE engine_base engine_platform)
target_link_libraries(engine_base PRIVATE engine_archive)
target_link_libraries(engine_io INTERFACE $<INSTALL_INTERFACE:engine_platform>)
add_library(content_localization STATIC dummy.c)
add_library(bof3_retail STATIC dummy.c)
target_link_libraries(content_localization PRIVATE bof3_retail)
add_library(openbof_sdk INTERFACE)
target_link_libraries(openbof_sdk INTERFACE bof3_retail)
]=])
	elseif(name STREQUAL "missing")
		file(MAKE_DIRECTORY "${source_dir}/engine/base")
		file(WRITE "${source_dir}/engine/base/CMakeLists.txt"
			"add_library(accidental_bridge INTERFACE)\n"
			"target_link_libraries(accidental_bridge INTERFACE engine_base)\n")
		set(body [=[
add_library(engine_base STATIC dummy.c)
add_subdirectory(engine/base)
]=])
	elseif(name STREQUAL "indirect")
		set(body [=[
add_library(engine_sim OBJECT dummy.c)
add_library(engine::sim ALIAS engine_sim)
add_library(engine_client STATIC dummy.c)
add_library(bof3_video STATIC dummy.c $<TARGET_OBJECTS:engine_sim>)
add_library(engine_io STATIC dummy.c)
add_library(wrapper INTERFACE IMPORTED)
set_property(TARGET wrapper PROPERTY INTERFACE_LINK_LIBRARIES engine::sim)
target_link_libraries(engine_io PRIVATE "$<$<CONFIG:Release>:wrapper;engine_client>")
add_library(engine_base STATIC dummy.c)
set_property(TARGET engine_base PROPERTY INTERFACE_LINK_LIBRARIES_DIRECT "$<LINK_GROUP:RESCAN,engine_client>")
add_library(openbof_game_sdk INTERFACE)
target_link_libraries(openbof_game_sdk INTERFACE "$<IF:$<BOOL:0>,engine::sim,engine_base>")
add_library(openbof_sdk_pack STATIC dummy.c)
target_link_libraries(openbof_sdk_pack PRIVATE debug engine_base)
add_library(bof3_game STATIC dummy.c)
add_library(bof3_transition SHARED IMPORTED)
target_link_libraries(bof3_game PRIVATE bof3_transition)
add_library(extra_objects INTERFACE)
target_sources(extra_objects INTERFACE $<TARGET_OBJECTS:engine_sim>)
add_library(bof3_gameplay INTERFACE)
target_link_libraries(bof3_gameplay INTERFACE extra_objects)
add_library(openbof_sdk_client INTERFACE)
target_link_libraries(openbof_sdk_client INTERFACE engine_client)
target_link_libraries(bof3_game PRIVATE openbof_sdk_client)
add_library(openbof_headless STATIC dummy.c)
target_link_libraries(openbof_headless PRIVATE openbof_sdk_client)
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
		"cmake_minimum_required(VERSION 3.25)\n"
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
		"engine_primitives -> engine_base"
		"forbidden gameplay base dependency: bof3_gameplay -> engine_base"
		"openbof_headless -> compat_native_mine"
		"engine_io -> engine_platform"
		"engine_archive -> engine_platform"
		"content_localization -> bof3_retail"
		"openbof_sdk -> bof3_retail"
		"engine_base -> engine_archive"
		"openbof_sdk_modding_data -> engine_io"
		"openbof_sdk_modding_package -> engine_base"
		"openbof_sdk_modding_host -> engine_base"
		"openbof_sdk_modding_package -> engine_platform"
)
openbof_run_fixture(missing FAIL EXPECT "unclassified target accidental_bridge")
openbof_run_fixture(indirect FAIL EXPECT
	"bof3_video -> engine_sim"
	"engine_io -> engine_sim"
	"engine_io -> engine_client"
	"engine_base -> engine_client"
	"openbof_game_sdk -> engine_sim"
	"openbof_game_sdk -> engine_base"
	"openbof_sdk_pack -> engine_base"
	"bof3_game -> bof3_transition"
	"bof3_gameplay -> engine_sim"
	"bof3_game reaches engine_client"
	"openbof_headless reaches engine_client"
)
openbof_run_fixture(cycle FAIL
	EXPECT
		"dependency cycle"
		"bof3_game -> bof3_legacy -> bof3_game"
)
message(STATUS "dependency-graph tests: valid, reverse, missing, indirect, cycle passed")
