# Hide the same packages for both builds. A missing dependency should produce
# one complete list, without requiring the SDK user to install client packages.
function(check_diagnostics client av1)
	execute_process(
		COMMAND "${CMAKE_COMMAND}"
			-DCMAKE_DISABLE_FIND_PACKAGE_PkgConfig=ON
			-DCMAKE_DISABLE_FIND_PACKAGE_ZLIB=ON
			-DCMAKE_FIND_USE_CMAKE_SYSTEM_PATH=OFF
			-DCMAKE_FIND_USE_CMAKE_ENVIRONMENT_PATH=OFF
			-DCMAKE_FIND_USE_SYSTEM_ENVIRONMENT_PATH=OFF
			-DOPENBOF_BUILD_CLIENT=${client}
			-DENGINE_ENABLE_AV1=${av1}
			-DENGINE_RHI_BACKEND=sdl_gpu -DENABLE_SLANG=ON
			-P "${CMAKE_CURRENT_LIST_DIR}/../SystemPackages.cmake"
		RESULT_VARIABLE status ERROR_VARIABLE message)
	if(status EQUAL 0)
		message(FATAL_ERROR "Missing build dependencies went undetected")
	endif()
	foreach(part IN ITEMS "pkg-config" "zlib" "libzstd" "make doctor" "make setup")
		if(NOT message MATCHES "${part}")
			message(FATAL_ERROR "Expected '${part}' in ${message}")
		endif()
	endforeach()
	foreach(part IN ITEMS "dav1d" "opus")
		if((av1 AND NOT message MATCHES "${part}") OR (NOT av1 AND message MATCHES "${part}"))
			message(FATAL_ERROR "Unexpected AV1 dependency list for ENGINE_ENABLE_AV1=${av1}: ${message}")
		endif()
	endforeach()
	foreach(part IN ITEMS "shaderc" "sdl3" "harfbuzz" "freetype2")
		if((client AND NOT message MATCHES "${part}") OR (NOT client AND message MATCHES "${part}"))
			message(FATAL_ERROR "Unexpected client dependency list for OPENBOF_BUILD_CLIENT=${client}: ${message}")
		endif()
	endforeach()
	foreach(removed IN ITEMS "spdlog" "simdjson" "miniaudio" "GLM")
		if(message MATCHES "${removed}")
			message(FATAL_ERROR "Removed system dependency '${removed}' should not be required: ${message}")
		endif()
	endforeach()
endfunction()

check_diagnostics(OFF ON)
check_diagnostics(OFF OFF)
check_diagnostics(ON ON)
