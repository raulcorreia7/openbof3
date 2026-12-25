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
	openbof_write_fixture("${OPENBOF_LAYER_ROOT}" "engine/core/base.cpp" "int answer = 42;\n")
	openbof_write_fixture("${OPENBOF_LAYER_ROOT}" "${relpath}" "${content}")
	openbof_run_layer(${name} FAIL EXPECT "${relpath}")
endfunction()

openbof_new_fixture(allowed)
openbof_write_fixture("${OPENBOF_LAYER_ROOT}" "engine/core/array.hpp"
	"#pragma once\n#include <array>\n")
openbof_write_fixture("${OPENBOF_LAYER_ROOT}" "engine/client/dev/paths.cpp"
	"#pragma once\n#include <filesystem>\n")
openbof_write_fixture("${OPENBOF_LAYER_ROOT}" "engine/sim/tests/events_test.cpp"
	"#include <doctest/doctest.h>\nTEST_CASE(\"test\") {}\n")
openbof_write_fixture("${OPENBOF_LAYER_ROOT}" "tools/tests/test_content.py" "import unittest\n")
openbof_write_fixture("${OPENBOF_LAYER_ROOT}" "sdk/abi/types.hpp"
	"namespace openbof { struct Record; }\n")
openbof_write_fixture("${OPENBOF_LAYER_ROOT}" "games/bof3/party.hpp"
	"namespace bof3 { struct Party; }\n")
openbof_write_fixture("${OPENBOF_LAYER_ROOT}" "engine/client/dev/window.cpp"
	"#include <SDL3/SDL.h>\n")
openbof_write_fixture("${OPENBOF_LAYER_ROOT}" "engine/modding/data/prototype_registry.cpp"
	"#include <openbof/modding/prototype_registry.hpp>\n")
openbof_write_fixture("${OPENBOF_LAYER_ROOT}" "engine/modding/package/package.cpp"
	"#include <openbof/modding/package.hpp>\n")
openbof_write_fixture("${OPENBOF_LAYER_ROOT}" "engine/modding/host/package_host.cpp"
	"#include <engine/core/platform/directory_mount.hpp>\n")
openbof_write_fixture("${OPENBOF_LAYER_ROOT}" "engine/core/io/vfs_text.cpp"
	"#include <engine/core/io/vfs_text.hpp>\n")
openbof_write_fixture("${OPENBOF_LAYER_ROOT}" "engine/core/format/image.cpp"
	"#include <engine/core/format_adapters.hpp>\n")
openbof_write_fixture("${OPENBOF_LAYER_ROOT}" "games/bof3/assets/formats/item.hpp"
	"namespace bof3::assets::formats { struct Item; }\n")
openbof_write_fixture("${OPENBOF_LAYER_ROOT}" "games/bof3/src/dialogue/dialogue_state.cpp"
	"#include <bof3/dialogue.hpp>\n")
openbof_write_fixture("${OPENBOF_LAYER_ROOT}" "games/bof3/src/battle/battle_members.hpp"
	"#include <bof3/battle_members.hpp>\n")
openbof_write_fixture("${OPENBOF_LAYER_ROOT}" "engine/core/math/vector.hpp"
	"#pragma once\n#include <glm/vec3.hpp>\n")
openbof_write_fixture("${OPENBOF_LAYER_ROOT}" "games/bof3/packs/mod_a/scripts/deep/init.luau"
	"-- exempted pack subtree\n")
openbof_write_fixture("${OPENBOF_LAYER_ROOT}" "engine/core/tests/fixtures/poison/SDL3/SDL.h"
	"// exempted fixture subtree\n")
openbof_run_layer(allowed)

openbof_forbidden_fixture(adapter_sim "engine/modding/host/package_host.cpp" "#include <engine/sim/world.hpp>\n")
openbof_forbidden_fixture(package_host "engine/modding/package/package.cpp" "#include <engine/core/platform/files.hpp>\n")
openbof_forbidden_fixture(package_loader "engine/modding/package/package.hpp" "#include <openbof/modding/mod_loader.hpp>\n")
openbof_forbidden_fixture(package_script "engine/modding/package/package.cpp" "#include <lua.h>\n")
openbof_forbidden_fixture(package_ecs "engine/modding/package/package.cpp" "#include <openbof/sdk/pack.hpp>\n#include <openbof/sdk/ecs.hpp>\n")
openbof_forbidden_fixture(adapter_hooks "engine/modding/host/package_host.cpp" "#include <openbof/modding/hook_registry.hpp>\n")
openbof_forbidden_fixture(schema_io "engine/modding/data/prototype_registry.cpp" "#include <engine/core/io/vfs.hpp>\n")
openbof_forbidden_fixture(schema_script "engine/modding/data/prototype_registry.hpp" "#include <engine/sim/luau_host.hpp>\n")
openbof_forbidden_fixture(misplaced_test "engine/modding/pack/data_test.cpp" "int main() { return 0; }\n")
openbof_forbidden_fixture(misplaced_tool_test "tools/cook/test_data.py" "import unittest\n")
openbof_forbidden_fixture(embedded_test "engine/sim/solver.cpp" "TEST_CASE(\"test\") {}\n")
openbof_forbidden_fixture(test_header "engine/core/io.cpp" "#include \"../tests/io.hpp\"\n")
openbof_forbidden_fixture(global_detail "engine/core/bad.hpp" "namespace detail { int x; }\n")
openbof_forbidden_fixture(legacy_retail_ns "games/bof3/bad.hpp" "namespace bof3::retail { int x; }\n")
openbof_forbidden_fixture(sdl_in_sim "engine/sim/display.cpp" "#include <SDL3/SDL.h>\n")
openbof_forbidden_fixture(filesystem_in_sim "engine/sim/paths.cpp" "#include <filesystem>\n")
openbof_forbidden_fixture(fstream_in_sim "engine/sim/loader.cpp" "#include <fstream>\n")
openbof_forbidden_fixture(host_in_archive "engine/core/io/zip_reader.cpp" "#include <engine/core/platform/files.hpp>\n")
openbof_forbidden_fixture(archive_in_io "engine/core/io/vfs.cpp" "#include <engine/core/io/zip_mount.hpp>\n")
openbof_forbidden_fixture(file_in_archive "engine/core/io/zip.cpp" "#include <fstream>\n")
openbof_forbidden_fixture(game_token_in_engine "engine/core/owner.hpp" "// bof3 owner reference\n")
openbof_forbidden_fixture(game_directory "engine/sim/Bof3/model.cpp" "struct Model {};\n")
openbof_forbidden_fixture(product_header "engine/core/OpenBOF3.hpp" "#pragma once\n")
openbof_forbidden_fixture(product_target "engine/sim/CMakeLists.txt" "add_library(openbof3_sim STATIC sim.cpp)\n")
openbof_forbidden_fixture(game_template "engine/rhi/layout.c.in" "int BOF3_counter;\n")
openbof_forbidden_fixture(game_in_sdk "sdk/abi/types.hpp" "namespace bof3 { struct Party; }\n")
openbof_forbidden_fixture(game_in_modding "engine/modding/bof3_registry.cpp" "struct Table {};\n")
openbof_forbidden_fixture(snapshot_in_module "engine/core/import.cppm" "#include <engine/sim/world.hpp>\n")
openbof_forbidden_fixture(host_in_sim "engine/sim/state.inc" "#include <engine/core/platform/files.hpp>\n")
openbof_forbidden_fixture(rhi_in_sim "engine/sim/display.cpp" "#include <engine/rhi/rhi.hpp>\n")
openbof_forbidden_fixture(sim_in_rhi "engine/rhi/render.cpp" "#include <engine/sim/world.hpp>\n")
openbof_forbidden_fixture(sdl_in_public_client "engine/client/audio.hpp" "#include <SDL3/SDL.h>\n")
openbof_forbidden_fixture(vfs_nested_archive "engine/core/io/vfs_text.cpp" "#include <engine/core/io/zip_mount.hpp>\n")
openbof_forbidden_fixture(core_format_sim "engine/core/format/image.cpp" "#include <engine/sim/world.hpp>\n")
openbof_forbidden_fixture(dialogue_provider "games/bof3/src/dialogue/dialogue_state.cpp" "#include <console/cdrom/disc.h>\n")
openbof_forbidden_fixture(battle_provider "games/bof3/src/battle/battle_members.hpp" "#include \"../transition/x.hpp\"\n")
openbof_forbidden_fixture(character_name_in_engine "engine/core/tests/name.cpp" "const char* hero = \"Ryu\";\n")
openbof_forbidden_fixture(bof3_in_sdk_content "sdk/content/data/x.hpp" "namespace bof3::data { struct X; }\n")
openbof_forbidden_fixture(retail_in_sdk_content "sdk/content/data/x.cpp" "#include <bof3/retail/emi.hpp>\n")
openbof_forbidden_fixture(retail_in_game_src "games/bof3/src/battle/x.cpp" "#include <bof3/retail/emi.hpp>\n")
openbof_forbidden_fixture(importer_retail_include "games/bof3/importer/x.cpp" "#include <content/retail/emi.hpp>\n")
openbof_forbidden_fixture(glm_in_engine "engine/sim/x.cpp" "#include <glm/vec3.hpp>\n")
openbof_forbidden_fixture(math_in_container "engine/core/memory/x.hpp" "#include <engine/core/math.hpp>\n")
openbof_new_fixture(stutter_include_dir)
openbof_write_fixture("${OPENBOF_LAYER_ROOT}" "engine/core/base.cpp" "int answer = 42;\n")
openbof_write_fixture("${OPENBOF_LAYER_ROOT}" "engine/core/include/engine/x.hpp" "#pragma once\n")
openbof_run_layer(stutter_include_dir FAIL EXPECT "stutter include directory 'engine/core/include/engine'")

openbof_new_fixture(too_deep_dir)
openbof_write_fixture("${OPENBOF_LAYER_ROOT}" "engine/core/base.cpp" "int answer = 42;\n")
openbof_write_fixture("${OPENBOF_LAYER_ROOT}" "engine/core/a/b/c/x.hpp" "#pragma once\n")
openbof_run_layer(too_deep_dir FAIL EXPECT "directory exceeds max depth 4 (depth=5): engine/core/a/b/c")

message(STATUS "layer-hygiene tests passed")
