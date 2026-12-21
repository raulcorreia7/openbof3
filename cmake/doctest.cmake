# doctest v2.5.3 (MIT), pinned offline-first for OpenBOF3 C++23 tests.
# Commit: 2d0a9359a60c51affe2a9bebb1be1dca47868151 (docs/notices/doctest.txt).

set(OPENBOF3_DOCTEST_SOURCE_DIR "" CACHE PATH "Offline local override directory for doctest source tree")

if(NOT TARGET doctest::doctest)
	if(OPENBOF3_DOCTEST_SOURCE_DIR)
		set(_openbof3_doctest_dir "${OPENBOF3_DOCTEST_SOURCE_DIR}")
	else()
		set(_openbof3_doctest_dir "${CMAKE_CURRENT_LIST_DIR}/../third_party/doctest")
	endif()
	if(NOT EXISTS "${_openbof3_doctest_dir}/doctest/doctest.h")
		message(FATAL_ERROR "doctest header not found under '${_openbof3_doctest_dir}' (offline-first build; no network fetch)")
	endif()

	add_library(doctest INTERFACE)
	add_library(doctest::doctest ALIAS doctest)
	target_include_directories(doctest SYSTEM INTERFACE "${_openbof3_doctest_dir}")
endif()

if(NOT TARGET openbof3::test_main)
	add_library(openbof3_test_main STATIC "${CMAKE_CURRENT_LIST_DIR}/../third_party/doctest/doctest_main.cpp")
	add_library(openbof3::test_main ALIAS openbof3_test_main)
	target_compile_features(openbof3_test_main PUBLIC cxx_std_23)
	target_include_directories(openbof3_test_main INTERFACE "${CMAKE_CURRENT_LIST_DIR}/../tests")
	target_link_libraries(openbof3_test_main PUBLIC doctest::doctest)
endif()

# Keep CTest names, per-file isolation and sanitizer filters while sharing a domain executable.
# Match the separator too so e.g. sprite.cpp never runs packed_sprite.cpp.
function(add_doctest_source target name source)
	target_sources(${target} PRIVATE "${source}")
	cmake_path(GET source FILENAME filename)
	add_test(NAME ${name} COMMAND ${target} "--source-file=*/${filename},*\\${filename}")
	# doctest returns success even if a filter matches no cases.
	set_tests_properties(${name} PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")
endfunction()
