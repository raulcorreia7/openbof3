include_guard(GLOBAL)

if(NOT TARGET engine_warnings)
	add_library(engine_warnings INTERFACE)
	add_library(engine::warnings ALIAS engine_warnings)
	target_compile_options(engine_warnings INTERFACE
		$<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wall -Wextra -Wconversion -Wsign-conversion>
		$<$<AND:$<BOOL:${ENABLE_STRICT_WARNINGS}>,$<CXX_COMPILER_ID:GNU,Clang,AppleClang>>:-Werror>
		$<$<CXX_COMPILER_ID:MSVC>:/W4>
		$<$<AND:$<BOOL:${ENABLE_STRICT_WARNINGS}>,$<CXX_COMPILER_ID:MSVC>>:/WX>
		$<$<AND:$<BOOL:${UNIX}>,$<NOT:$<BOOL:${APPLE}>>,$<COMPILE_LANG_AND_ID:CXX,GNU>>:-fno-gnu-unique>
		$<$<AND:$<BOOL:${UNIX}>,$<NOT:$<BOOL:${APPLE}>>,$<COMPILE_LANG_AND_ID:C,GNU>>:-fno-gnu-unique>
	)
	target_compile_definitions(engine_warnings INTERFACE
		$<$<PLATFORM_ID:Windows>:NOMINMAX WIN32_LEAN_AND_MEAN>
		$<$<CXX_COMPILER_ID:MSVC>:_CRT_SECURE_NO_WARNINGS>
	)
endif()

# Uniform target helper for Engine, SDK, host, and game libraries.
#
#   engine_library(<target>
#     [TYPE STATIC|SHARED|INTERFACE|OBJECT]
#     [ALIAS <alias>...]
#     [SOURCES <src>...]
#     [HEADERS <hdr>...]
#     [HEADER_BASE <dir>]
#     [PUBLIC_LIBS <lib>...]
#     [PRIVATE_LIBS <lib>...]
#     [PUBLIC_DEFS <def>...]
#     [PRIVATE_DEFS <def>...]
#     [NO_WARNINGS]
#   )
function(engine_library target)
	set(options NO_WARNINGS)
	set(one_value TYPE HEADER_BASE)
	set(multi_value ALIAS SOURCES HEADERS PUBLIC_LIBS PRIVATE_LIBS PUBLIC_DEFS PRIVATE_DEFS)
	cmake_parse_arguments(ARG "${options}" "${one_value}" "${multi_value}" ${ARGN})

	if(NOT ARG_TYPE)
		set(ARG_TYPE STATIC)
	endif()
	if(NOT ARG_HEADER_BASE)
		set(ARG_HEADER_BASE "${CMAKE_CURRENT_SOURCE_DIR}/../..")
	endif()

	if(ARG_TYPE STREQUAL "INTERFACE")
		add_library(${target} INTERFACE)
		set(_pub INTERFACE)
		set(_priv INTERFACE)
	else()
		add_library(${target} ${ARG_TYPE} ${ARG_SOURCES})
		set(_pub PUBLIC)
		set(_priv PRIVATE)
	endif()

	foreach(_alias IN LISTS ARG_ALIAS)
		add_library(${_alias} ALIAS ${target})
	endforeach()

	target_compile_features(${target} ${_pub} cxx_std_23)

	if(ARG_HEADERS)
		target_sources(${target} ${_pub}
			FILE_SET HEADERS
			BASE_DIRS "${ARG_HEADER_BASE}"
			FILES ${ARG_HEADERS}
		)
	endif()

	if(ARG_PUBLIC_LIBS)
		target_link_libraries(${target} ${_pub} ${ARG_PUBLIC_LIBS})
	endif()
	if(ARG_PRIVATE_LIBS)
		target_link_libraries(${target} ${_priv} ${ARG_PRIVATE_LIBS})
	endif()
	if(NOT ARG_NO_WARNINGS AND NOT ARG_TYPE STREQUAL "INTERFACE" AND TARGET engine::warnings)
		target_link_libraries(${target} PRIVATE engine::warnings)
	endif()
	if(ARG_PUBLIC_DEFS)
		target_compile_definitions(${target} ${_pub} ${ARG_PUBLIC_DEFS})
	endif()
	if(ARG_PRIVATE_DEFS)
		target_compile_definitions(${target} ${_priv} ${ARG_PRIVATE_DEFS})
	endif()
endfunction()

# Uniform test executable + CTest registration helper.
#
#   engine_test(<target>
#     SOURCES <src>...
#     [LIBS <lib>...]
#     [DEFS <def>...]
#     [TEST_NAME <name>]
#     [NO_TEST_MAIN]
#     [NO_WARNINGS]
#   )
function(engine_test target)
	set(options NO_TEST_MAIN NO_WARNINGS)
	set(one_value TEST_NAME)
	set(multi_value SOURCES LIBS DEFS)
	cmake_parse_arguments(ARG "${options}" "${one_value}" "${multi_value}" ${ARGN})

	if(NOT ARG_TEST_NAME)
		set(ARG_TEST_NAME "${target}")
	endif()

	add_executable(${target} ${ARG_SOURCES})
	if(ARG_LIBS)
		target_link_libraries(${target} PRIVATE ${ARG_LIBS})
	endif()
	if(NOT ARG_NO_TEST_MAIN AND TARGET engine::test_main)
		target_link_libraries(${target} PRIVATE engine::test_main)
	endif()
	if(NOT ARG_NO_WARNINGS AND TARGET engine::warnings)
		target_link_libraries(${target} PRIVATE engine::warnings)
	endif()
	if(ARG_DEFS)
		target_compile_definitions(${target} PRIVATE ${ARG_DEFS})
	endif()
	add_test(NAME "${ARG_TEST_NAME}" COMMAND ${target})
	if(NOT ARG_NO_TEST_MAIN)
		set_tests_properties("${ARG_TEST_NAME}" PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")
	endif()
endfunction()

# Targets can add their shared headers to the common C++23 precompiled headers.
function(engine_enable_pch target)
	if(ENGINE_PCH AND NOT CMAKE_DISABLE_PRECOMPILE_HEADERS AND NOT CMAKE_CXX_CLANG_TIDY)
		target_precompile_headers(${target} PRIVATE
			"$<$<COMPILE_LANGUAGE:CXX>:<algorithm$<ANGLE-R>>"
			"$<$<COMPILE_LANGUAGE:CXX>:<array$<ANGLE-R>>"
			"$<$<COMPILE_LANGUAGE:CXX>:<cstdint$<ANGLE-R>>"
			"$<$<COMPILE_LANGUAGE:CXX>:<cstring$<ANGLE-R>>"
			"$<$<COMPILE_LANGUAGE:CXX>:<expected$<ANGLE-R>>"
			"$<$<COMPILE_LANGUAGE:CXX>:<memory$<ANGLE-R>>"
			"$<$<COMPILE_LANGUAGE:CXX>:<optional$<ANGLE-R>>"
			"$<$<COMPILE_LANGUAGE:CXX>:<span$<ANGLE-R>>"
			"$<$<COMPILE_LANGUAGE:CXX>:<string$<ANGLE-R>>"
			"$<$<COMPILE_LANGUAGE:CXX>:<string_view$<ANGLE-R>>"
			"$<$<COMPILE_LANGUAGE:CXX>:<vector$<ANGLE-R>>"
			${ARGN}
		)
	endif()
endfunction()
