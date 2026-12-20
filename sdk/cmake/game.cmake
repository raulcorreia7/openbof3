# Build a shared game module against the portable OpenBOF::GameSDK contract.
# Shared-world games must link openbof3::sdk_api explicitly.
# With PACK <dir>, also creates <target>_run to tick the game in the headless host.
include(CheckCompilerFlag)

function(openbof_add_game)
	if(ARGC EQUAL 0 OR "${ARGV0}" STREQUAL "")
		message(FATAL_ERROR "openbof_add_game: expected <target> [PACK <dir>] <source>...")
	endif()
	set(target "${ARGV0}")

	set(sources)
	set(pack_dir)
	set(expect_pack FALSE)
	set(index 1)
	while(index LESS ARGC)
		set(arg "${ARGV${index}}")
		if(expect_pack)
			if(arg STREQUAL "" OR arg STREQUAL "PACK")
				message(FATAL_ERROR "openbof_add_game(${target}): PACK requires a pack directory")
			endif()
			set(pack_dir "${arg}")
			set(expect_pack FALSE)
		elseif(arg STREQUAL "PACK")
			if(DEFINED pack_dir)
				message(FATAL_ERROR "openbof_add_game(${target}): PACK may only be given once")
			endif()
			set(expect_pack TRUE)
		else()
			list(APPEND sources "${arg}")
		endif()
		math(EXPR index "${index} + 1")
	endwhile()

	if(expect_pack)
		message(FATAL_ERROR "openbof_add_game(${target}): PACK requires a pack directory")
	endif()
	if("${sources}" STREQUAL "")
		message(FATAL_ERROR "openbof_add_game(${target}): expected at least one source file")
	endif()

	if(NOT TARGET OpenBOF::GameSDK)
		message(FATAL_ERROR "openbof_add_game(${target}): no OpenBOF::GameSDK target found")
	endif()

	add_library(${target} SHARED ${sources})
	set_target_properties(${target} PROPERTIES
		C_VISIBILITY_PRESET hidden
		CXX_VISIBILITY_PRESET hidden
		VISIBILITY_INLINES_HIDDEN ON
	)
	target_link_libraries(${target} PRIVATE OpenBOF::GameSDK)
	if(UNIX AND NOT APPLE)
		if(CMAKE_C_COMPILER_LOADED)
			check_compiler_flag(C "-fno-gnu-unique" OPENBOF_SDK_HAS_FNO_GNU_UNIQUE_C)
		endif()
		if(CMAKE_CXX_COMPILER_LOADED)
			check_compiler_flag(CXX "-fno-gnu-unique" OPENBOF_SDK_HAS_FNO_GNU_UNIQUE_CXX)
		endif()
		if(CMAKE_C_COMPILER_LOADED AND OPENBOF_SDK_HAS_FNO_GNU_UNIQUE_C)
			target_compile_options(${target} PRIVATE "$<$<COMPILE_LANGUAGE:C>:-fno-gnu-unique>")
		endif()
		if(CMAKE_CXX_COMPILER_LOADED AND OPENBOF_SDK_HAS_FNO_GNU_UNIQUE_CXX)
			target_compile_options(${target} PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:-fno-gnu-unique>")
		endif()
	endif()

	if(NOT DEFINED pack_dir)
		return()
	endif()

	get_filename_component(pack_dir "${pack_dir}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
	if(NOT IS_DIRECTORY "${pack_dir}")
		message(FATAL_ERROR "openbof_add_game(${target}): PACK directory does not exist: ${pack_dir}")
	endif()

	if(TARGET openbof3_headless)
		set(headless_target openbof3_headless)
		set(run_depends ${target} openbof3_headless)
	elseif(TARGET OpenBOF::Headless)
		set(headless_target OpenBOF::Headless)
		set(run_depends ${target})
	else()
		message(FATAL_ERROR "openbof_add_game(${target}): PACK requires a headless host target")
	endif()

	add_custom_target(${target}_run
		COMMAND "$<TARGET_FILE:${headless_target}>" --pack "${pack_dir}" --game "$<TARGET_FILE:${target}>"
		DEPENDS ${run_depends}
		USES_TERMINAL
		VERBATIM
	)
endfunction()
