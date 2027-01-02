cmake_minimum_required(VERSION 3.25)
set(work "${CMAKE_CURRENT_BINARY_DIR}/external-game")
if("${CONFIG}" STREQUAL "")
	set(build_config Debug)
	set(install_config_args)
else()
	set(build_config "${CONFIG}")
	set(install_config_args --config "${CONFIG}")
endif()
execute_process(COMMAND "${CMAKE_COMMAND}" --install "${ROOT}" --component GameSDK
	--prefix "${work}/stage" ${install_config_args} COMMAND_ERROR_IS_FATAL ANY)
if(HAS_EDITOR_FFI)
	execute_process(COMMAND "${CMAKE_COMMAND}" --install "${ROOT}" --component EditorFFI
		--prefix "${work}/stage" ${install_config_args} COMMAND_ERROR_IS_FATAL ANY)
endif()
file(REMOVE_RECURSE "${work}/relocated")
file(RENAME "${work}/stage" "${work}/relocated")
set(platform_args -G "${GENERATOR}")
if(GENERATOR_PLATFORM)
	list(APPEND platform_args -A "${GENERATOR_PLATFORM}")
endif()
if(GENERATOR_TOOLSET)
	list(APPEND platform_args -T "${GENERATOR_TOOLSET}")
endif()
if(CROSS)
	list(APPEND platform_args "-DEngineSDK_DIR=${work}/relocated/share/cmake/EngineSDK")
	if(HAS_EDITOR_FFI)
		list(APPEND platform_args "-DEngineEditorFFI_DIR=${work}/relocated/share/cmake/EngineEditorFFI")
	endif()
endif()
execute_process(COMMAND "${CMAKE_COMMAND}" --fresh -S "${CMAKE_CURRENT_LIST_DIR}/external" -B "${work}/build"
	${platform_args} ${CONSUMER_PLATFORM}
	"-DCMAKE_PREFIX_PATH=${work}/relocated" "-DREQUIRE_HOST=${REQUIRE_HOST}"
	"-DHAS_EDITOR_FFI=${HAS_EDITOR_FFI}"
	"-DEDITOR_FFI_TEST_SRC=${CMAKE_CURRENT_LIST_DIR}/../ffi/tests/editor_ffi_c_test.c"
	"-DCMAKE_BUILD_TYPE=${build_config}" "-DCMAKE_CONFIGURATION_TYPES=${build_config}"
	COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${CMAKE_COMMAND}" --build "${work}/build" --config "${build_config}"
	COMMAND_ERROR_IS_FATAL ANY)
if(REQUIRE_HOST)
	file(READ "${work}/build/host-${build_config}.txt" HOST)
endif()
if(HOST)
	file(READ "${work}/build/module-${build_config}.txt" module)
	# The C module has no reload_mods callback. Keep both its folder and an archive on the host VM.
	file(MAKE_DIRECTORY "${work}/addon/scripts")
	file(WRITE "${work}/addon/pack.toml" "[pack]\nid = \"starter.addon\"\ntype = \"mod\"\n")
	file(WRITE "${work}/addon/scripts/data.luau" [=[
assert(vfs.read_text("pack.toml"):find("starter.addon", 1, true))
data.extend({{ type="test", id="loaded", amount=10 }})
]=])
	execute_process(COMMAND "${CMAKE_COMMAND}" -E tar cf "${work}/addon.zip" --format=zip pack.toml scripts
		WORKING_DIRECTORY "${work}/addon" COMMAND_ERROR_IS_FATAL ANY)
	execute_process(COMMAND "${HOST}" --pack "${work}/addon.zip" --pack "${CMAKE_CURRENT_LIST_DIR}/external" --game "${module}"
		--ticks 120 --verify-zero-alloc OUTPUT_VARIABLE output COMMAND_ERROR_IS_FATAL ANY)
	message("${output}")
	if(NOT output MATCHES "external game tick")
		message(FATAL_ERROR "Host never ticked the external C game")
	endif()
	if(NOT output MATCHES "pack_id=external.tc .*prototypes=1 ")
		message(FATAL_ERROR "Missing folder or archive scripts on the fallback host VM")
	endif()

	file(READ "${work}/build/module_cpp-${build_config}.txt" module)
	execute_process(COMMAND "${HOST}" --pack "${CMAKE_CURRENT_LIST_DIR}/external" --game "${module}"
		--ticks 120 --verify-zero-alloc OUTPUT_VARIABLE output COMMAND_ERROR_IS_FATAL ANY)
	message("${output}")
	if(NOT output MATCHES "external cpp game tick")
		message(FATAL_ERROR "Host never ticked the external C++ game")
	endif()
endif()
if(HAS_EDITOR_FFI AND NOT CROSS)
	file(READ "${work}/build/editor_proof-${build_config}.txt" editor_proof)
	file(READ "${work}/build/module_cpp-${build_config}.txt" module)
	# Both editor proofs export the same relative ZIP during parallel CTest runs.
	execute_process(COMMAND "${editor_proof}" "${module}" "${CMAKE_CURRENT_LIST_DIR}/external"
		WORKING_DIRECTORY "${work}"
		OUTPUT_VARIABLE proof_out COMMAND_ERROR_IS_FATAL ANY)
	message("${proof_out}")
	if(NOT proof_out MATCHES "editor_ffi_c_test: PASS")
		message(FATAL_ERROR "Installed EditorFFI starter game proof failed")
	endif()
endif()

if(CLIENT)
	# Replay identical input with and without a library swap. The fresh
	# instance must restore the paddle and ball before the next tick.
	file(READ "${work}/build/module_cpp-${build_config}.txt" module)
	foreach(action IN ITEMS none module)
		file(WRITE "${work}/commands.txt"
			"up 12 ${work}/start.png\n${action} 1\nnone 8 ${work}/${action}.png\n")
		execute_process(
			COMMAND "${CLIENT}" --standalone --game "${module}" --offscreen --capture-only
				--size 640x360 --profile "${work}/profile" --mute-audio
			INPUT_FILE "${work}/commands.txt" OUTPUT_VARIABLE frames
			COMMAND_ERROR_IS_FATAL ANY)
		if(action STREQUAL "module" AND NOT frames MATCHES "generation=2 ")
			message(FATAL_ERROR "The module reload did not occur: ${frames}")
		endif()
		file(SHA256 "${work}/${action}.png" hash_${action})
	endforeach()
	file(SHA256 "${work}/start.png" initial)
	if(initial STREQUAL hash_module OR NOT hash_none STREQUAL hash_module)
		message(FATAL_ERROR "External game failed to animate or changed across reload (start=${initial}, none=${hash_none}, module=${hash_module})")
	endif()
endif()
