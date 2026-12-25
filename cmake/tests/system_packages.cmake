# Hide the same packages for both builds. A missing dependency should produce
# one complete list, without requiring the SDK user to install client packages.
function(check_diagnostics client)
	execute_process(
		COMMAND "${CMAKE_COMMAND}"
			-DCMAKE_DISABLE_FIND_PACKAGE_PkgConfig=ON
			-DCMAKE_DISABLE_FIND_PACKAGE_spdlog=ON
			-DCMAKE_DISABLE_FIND_PACKAGE_ZLIB=ON
			-DCMAKE_FIND_USE_CMAKE_SYSTEM_PATH=OFF
			-DCMAKE_FIND_USE_SYSTEM_ENVIRONMENT_PATH=OFF
			-DCMAKE_FIND_USE_CMAKE_ENVIRONMENT_PATH=OFF
			-DOPENBOF_BUILD_CLIENT=${client}
			-DENGINE_RHI_BACKEND=sdl_gpu -DENABLE_SLANG=ON
			-P "${CMAKE_CURRENT_LIST_DIR}/../SystemPackages.cmake"
		RESULT_VARIABLE status ERROR_VARIABLE message)
	if(status EQUAL 0)
		message(FATAL_ERROR "Missing build dependencies went undetected")
	endif()
	foreach(part IN ITEMS "spdlog" "pkg-config" "zlib" "libzstd" "dav1d" "opus" "liblz4" "simdjson" "make doctor" "make setup")
		if(NOT message MATCHES "${part}")
			message(FATAL_ERROR "Expected '${part}' in ${message}")
		endif()
	endforeach()
	foreach(part IN ITEMS "miniaudio" "shaderc" "sdl3" "harfbuzz" "freetype2")
		if((client AND NOT message MATCHES "${part}") OR (NOT client AND message MATCHES "${part}"))
			message(FATAL_ERROR "Unexpected client dependency list for OPENBOF_BUILD_CLIENT=${client}: ${message}")
		endif()
	endforeach()
endfunction()

check_diagnostics(OFF)
check_diagnostics(ON)
