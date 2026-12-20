cmake_minimum_required(VERSION 3.24)
set(work "${CMAKE_CURRENT_BINARY_DIR}/external-game")
execute_process(COMMAND "${CMAKE_COMMAND}" --install "${ROOT}" --component GameSDK
	--prefix "${work}/stage" --config "${CONFIG}" COMMAND_ERROR_IS_FATAL ANY)
file(REMOVE_RECURSE "${work}/relocated")
file(RENAME "${work}/stage" "${work}/relocated")
execute_process(COMMAND "${CMAKE_COMMAND}" --fresh -S "${CMAKE_CURRENT_LIST_DIR}/external" -B "${work}/build"
	"-DCMAKE_PREFIX_PATH=${work}/relocated" "-DREQUIRE_HOST=${REQUIRE_HOST}" -DCMAKE_CONFIGURATION_TYPES=Debug COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${CMAKE_COMMAND}" --build "${work}/build" --config Debug COMMAND_ERROR_IS_FATAL ANY)
if(REQUIRE_HOST)
	file(READ "${work}/build/host.txt" HOST)
endif()
if(HOST)
	file(READ "${work}/build/module.txt" module)
	execute_process(COMMAND "${HOST}" --pack "${CMAKE_CURRENT_LIST_DIR}/external" --game "${module}"
		--ticks 120 --verify-zero-alloc OUTPUT_VARIABLE output COMMAND_ERROR_IS_FATAL ANY)
	message("${output}")
	if(NOT output MATCHES "external game tick")
		message(FATAL_ERROR "Host never ticked the external C game")
	endif()

	file(READ "${work}/build/module_cpp.txt" module)
	execute_process(COMMAND "${HOST}" --pack "${CMAKE_CURRENT_LIST_DIR}/external" --game "${module}"
		--ticks 120 --verify-zero-alloc OUTPUT_VARIABLE output COMMAND_ERROR_IS_FATAL ANY)
	message("${output}")
	if(NOT output MATCHES "external cpp game tick")
		message(FATAL_ERROR "Host never ticked the external C++ game")
	endif()
endif()
