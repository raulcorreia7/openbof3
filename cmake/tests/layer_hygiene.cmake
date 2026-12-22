# Exercises CheckLayerHygiene.cmake against synthetic allow/forbid trees.
#   cmake -DCHECK=<...>/CheckLayerHygiene.cmake
#         -DWORKDIR=<scratch-dir>
#         -P cmake/tests/layer_hygiene.cmake

if(NOT CHECK)
	get_filename_component(CHECK "${CMAKE_CURRENT_LIST_DIR}/../CheckLayerHygiene.cmake" ABSOLUTE)
endif()
if(NOT WORKDIR)
	message(FATAL_ERROR "layer-hygiene test: pass -DWORKDIR=<scratch-dir>")
endif()
get_filename_component(WORKDIR "${WORKDIR}" ABSOLUTE)

function(openbof_write_fixture root relpath content)
	get_filename_component(full "${root}/${relpath}" ABSOLUTE)
	get_filename_component(dir "${full}" DIRECTORY)
	file(MAKE_DIRECTORY "${dir}")
	file(WRITE "${full}" "${content}")
endfunction()

function(openbof_new_fixture name)
	set(root "${WORKDIR}/${name}")
	file(REMOVE_RECURSE "${root}")
	file(MAKE_DIRECTORY "${root}")
	set(OPENBOF_LAYER_ROOT "${root}" PARENT_SCOPE)
endfunction()

function(openbof_run_layer name)
	cmake_parse_arguments(ARG "FAIL" "" "EXPECT" ${ARGN})
	set(root "${WORKDIR}/${name}")
	execute_process(
		COMMAND "${CMAKE_COMMAND}" "-DROOT=${root}" -P "${CHECK}"
		RESULT_VARIABLE result
		OUTPUT_VARIABLE stdout
		ERROR_VARIABLE stderr
	)
	string(CONCAT output "${stdout}" "${stderr}")
	if(ARG_FAIL)
		if(result EQUAL 0)
			message(FATAL_ERROR "layer-hygiene test: '${name}' unexpectedly passed:\n${output}")
		endif()
		foreach(needle IN LISTS ARG_EXPECT)
			string(FIND "${output}" "${needle}" found)
			if(found EQUAL -1)
				message(FATAL_ERROR "layer-hygiene test: '${name}' missing '${needle}':\n${output}")
			endif()
		endforeach()
	else()
		if(NOT result EQUAL 0)
			message(FATAL_ERROR "layer-hygiene test: '${name}' failed:\n${output}")
		endif()
		string(FIND "${output}" "files clean" found)
		if(found EQUAL -1)
			message(FATAL_ERROR "layer-hygiene test: '${name}' made no clean inventory:\n${output}")
		endif()
	endif()
endfunction()

function(openbof_forbidden_fixture name relpath content)
	openbof_new_fixture(${name})
	openbof_write_fixture("${OPENBOF_LAYER_ROOT}" "engine/base/src/base.cpp" "int answer = 42;\n")
	openbof_write_fixture("${OPENBOF_LAYER_ROOT}" "${relpath}" "${content}")
	openbof_run_layer(${name} FAIL EXPECT "${relpath}")
endfunction()

openbof_new_fixture(allowed)
openbof_write_fixture("${OPENBOF_LAYER_ROOT}" "engine/base/include/engine/base/array.hpp"
	"#pragma once\n#include <array>\n")
openbof_write_fixture("${OPENBOF_LAYER_ROOT}" "engine/client/src/paths.cpp"
	"#pragma once\n#include <filesystem>\n")
openbof_write_fixture("${OPENBOF_LAYER_ROOT}" "engine/sim/tests/events_test.cpp"
	"#include <doctest/doctest.h>\nTEST_CASE(\"test\") {}\n")
openbof_write_fixture("${OPENBOF_LAYER_ROOT}" "tools/tests/test_content.py" "import unittest\n")
openbof_write_fixture("${OPENBOF_LAYER_ROOT}" "sdk/include/openbof/sdk/types.hpp"
	"namespace openbof { struct Record; }\n")
openbof_write_fixture("${OPENBOF_LAYER_ROOT}" "games/bof3/include/bof3/party.hpp"
	"namespace bof3 { struct Party; }\n")
openbof_write_fixture("${OPENBOF_LAYER_ROOT}" "engine/client/src/window.cpp"
	"#include <SDL3/SDL.h>\n")
openbof_write_fixture("${OPENBOF_LAYER_ROOT}" "sdk/modding/src/portable/data/prototype_registry.cpp"
	"#include <openbof/modding/prototype_registry.hpp>\n")
openbof_write_fixture("${OPENBOF_LAYER_ROOT}" "sdk/modding/src/portable/package/package.cpp"
	"#include <openbof/modding/package.hpp>\n")
openbof_write_fixture("${OPENBOF_LAYER_ROOT}" "sdk/modding/src/host/package_host.cpp"
	"#include <engine/base/platform/directory_mount.hpp>\n")
openbof_write_fixture("${OPENBOF_LAYER_ROOT}" "engine/base/src/io/vfs/text.cpp"
	"#include <engine/base/io/vfs/text.hpp>\n")
openbof_write_fixture("${OPENBOF_LAYER_ROOT}" "engine/base/src/format/image.cpp"
	"#include <engine/base/format_adapters.hpp>\n")
openbof_write_fixture("${OPENBOF_LAYER_ROOT}" "games/bof3/content/retail/include/bof3/content/retail/item.hpp"
	"namespace bof3::retail { struct Item; }\n")
openbof_write_fixture("${OPENBOF_LAYER_ROOT}" "games/bof3/src/sys/dialogue/dialogue_state.cpp"
	"#include <bof3/dialogue.hpp>\n")
openbof_write_fixture("${OPENBOF_LAYER_ROOT}" "games/bof3/src/battle/battle_members.hpp"
	"#include <bof3/battle_members.hpp>\n")
openbof_write_fixture("${OPENBOF_LAYER_ROOT}" "engine/base/include/engine/base/math/vector.hpp"
	"#pragma once\n#include <glm/vec3.hpp>\n")
openbof_run_layer(allowed)

openbof_forbidden_fixture(adapter_sim "sdk/modding/src/host/package_host.cpp" "#include <engine/sim/world.hpp>\n")
openbof_forbidden_fixture(package_host "sdk/modding/src/portable/package/package.cpp" "#include <engine/base/platform/files.hpp>\n")
openbof_forbidden_fixture(package_loader "sdk/modding/include/openbof/modding/package.hpp" "#include <openbof/modding/mod_loader.hpp>\n")
openbof_forbidden_fixture(package_script "sdk/modding/src/portable/package/package.cpp" "#include <lua.h>\n")
openbof_forbidden_fixture(package_ecs "sdk/modding/src/portable/package/package.cpp" "#include <openbof/sdk/pack.hpp>\n#include <openbof/sdk/ecs.hpp>\n")
openbof_forbidden_fixture(adapter_hooks "sdk/modding/src/host/package_host.cpp" "#include <openbof/modding/hook_registry.hpp>\n")
openbof_forbidden_fixture(schema_io "sdk/modding/src/portable/data/prototype_registry.cpp" "#include <engine/base/io/vfs.hpp>\n")
openbof_forbidden_fixture(schema_script "sdk/modding/include/openbof/modding/prototype_registry.hpp" "#include <engine/sim/luau_host.hpp>\n")
openbof_forbidden_fixture(misplaced_test "sdk/pack/src/data_test.cpp" "int main() { return 0; }\n")
openbof_forbidden_fixture(misplaced_tool_test "tools/cook/test_data.py" "import unittest\n")
openbof_forbidden_fixture(embedded_test "engine/sim/src/solver.cpp" "TEST_CASE(\"test\") {}\n")
openbof_forbidden_fixture(test_header "engine/base/src/io.cpp" "#include \"../tests/io.hpp\"\n")
openbof_forbidden_fixture(sdl_in_sim "engine/sim/src/display.cpp" "#include <SDL3/SDL.h>\n")
openbof_forbidden_fixture(filesystem_in_sim "engine/sim/src/paths.cpp" "#include <filesystem>\n")
openbof_forbidden_fixture(fstream_in_sim "engine/sim/src/loader.cpp" "#include <fstream>\n")
openbof_forbidden_fixture(host_in_archive "engine/base/src/archive/reader.cpp" "#include <engine/base/platform/files.hpp>\n")
openbof_forbidden_fixture(archive_in_io "engine/base/src/io/vfs.cpp" "#include <engine/base/archive/zip_mount.hpp>\n")
openbof_forbidden_fixture(file_in_archive "engine/base/src/archive/zip.cpp" "#include <fstream>\n")
openbof_forbidden_fixture(game_token_in_engine "engine/base/include/base/owner.hpp" "// bof3 owner reference\n")
openbof_forbidden_fixture(game_directory "engine/sim/src/Bof3/model.cpp" "struct Model {};\n")
openbof_forbidden_fixture(product_header "engine/base/include/engine/base/OpenBOF3.hpp" "#pragma once\n")
openbof_forbidden_fixture(product_target "engine/sim/CMakeLists.txt" "add_library(openbof3_sim STATIC sim.cpp)\n")
openbof_forbidden_fixture(game_template "engine/rhi/src/layout.c.in" "int BOF3_counter;\n")
openbof_forbidden_fixture(game_in_sdk "sdk/include/openbof/sdk/types.hpp" "namespace bof3 { struct Party; }\n")
openbof_forbidden_fixture(game_in_modding "sdk/modding/src/bof3_registry.cpp" "struct Table {};\n")
openbof_forbidden_fixture(snapshot_in_module "engine/base/src/import.cppm" "#include <engine/sim/world.hpp>\n")
openbof_forbidden_fixture(host_in_sim "engine/sim/src/state.inc" "#include <engine/base/platform/files.hpp>\n")
openbof_forbidden_fixture(rhi_in_sim "engine/sim/src/display.cpp" "#include <engine/rhi/rhi.hpp>\n")
openbof_forbidden_fixture(sim_in_rhi "engine/rhi/src/render.cpp" "#include <engine/sim/world.hpp>\n")
openbof_forbidden_fixture(sdl_in_public_client "engine/client/include/engine/client/audio.hpp" "#include <SDL3/SDL.h>\n")
openbof_forbidden_fixture(vfs_nested_archive "engine/base/src/io/vfs/text.cpp" "#include <engine/base/archive/zip_mount.hpp>\n")
openbof_forbidden_fixture(core_format_sim "engine/base/src/format/image.cpp" "#include <engine/sim/world.hpp>\n")
openbof_forbidden_fixture(dialogue_provider "games/bof3/src/sys/dialogue/dialogue_state.cpp" "#include <console/cdrom/disc.h>\n")
openbof_forbidden_fixture(battle_provider "games/bof3/src/battle/battle_members.hpp" "#include \"../transition/x.hpp\"\n")
openbof_forbidden_fixture(character_name_in_engine "engine/base/tests/base/name.cpp" "const char* hero = \"Ryu\";\n")
openbof_forbidden_fixture(bof3_in_sdk_content "sdk/content/include/content/data/x.hpp" "namespace bof3::data { struct X; }\n")
openbof_forbidden_fixture(retail_in_sdk_content "sdk/content/src/data/x.cpp" "#include <bof3/content/retail/emi.hpp>\n")
openbof_forbidden_fixture(retail_in_game_src "games/bof3/src/battle/x.cpp" "#include <bof3/content/retail/emi.hpp>\n")
openbof_forbidden_fixture(importer_retail_include "games/bof3/importer/src/x.cpp" "#include <content/retail/emi.hpp>\n")
openbof_forbidden_fixture(glm_in_engine "engine/sim/src/x.cpp" "#include <glm/vec3.hpp>\n")
openbof_forbidden_fixture(math_in_container "engine/base/include/engine/base/containers/x.hpp" "#include <engine/base/math.hpp>\n")

message(STATUS "layer-hygiene tests passed")
