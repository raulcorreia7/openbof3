# Cross-platform static analysis driver (ruff, ast-grep, docs, Luau, clang-tidy).
# Usage:
#   cmake -DSELF_TEST=1 -P cmake/Lint.cmake
#   cmake -DBUILD_DIR=build/linux-debug [-DJOBS=N] [-DROOT=<dir>] -P cmake/Lint.cmake

if(NOT DEFINED ROOT)
	get_filename_component(ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
endif()
get_filename_component(ROOT "${ROOT}" ABSOLUTE)
if(NOT DEFINED BUILD_DIR)
	set(BUILD_DIR "${ROOT}/build/linux-debug")
elseif(NOT IS_ABSOLUTE "${BUILD_DIR}")
	get_filename_component(BUILD_DIR "${ROOT}/${BUILD_DIR}" ABSOLUTE)
endif()
if(NOT DEFINED JOBS OR JOBS LESS 1)
	cmake_host_system_information(RESULT JOBS QUERY NUMBER_OF_LOGICAL_CORES)
	if(JOBS LESS 1)
		set(JOBS 4)
	endif()
endif()
if(NOT DEFINED SELF_TEST)
	set(SELF_TEST 0)
endif()

function(_lint_resolve env_var fallback_names out_cmd)
	set(_raw "$ENV{${env_var}}")
	if(_raw)
		separate_arguments(_parts NATIVE_COMMAND "${_raw}")
		set(${out_cmd} "${_parts}" PARENT_SCOPE)
		return()
	endif()
	set(_hints)
	if(DEFINED ENV{HOME} AND NOT "$ENV{HOME}" STREQUAL "")
		list(APPEND _hints "$ENV{HOME}/.local/bin")
	endif()
	if(DEFINED ENV{USERPROFILE} AND NOT "$ENV{USERPROFILE}" STREQUAL "")
		list(APPEND _hints "$ENV{USERPROFILE}/.local/bin")
	endif()
	unset(_found CACHE)
	find_program(_found NAMES ${fallback_names} HINTS ${_hints})
	if(_found)
		set(${out_cmd} "${_found}" PARENT_SCOPE)
	else()
		set(${out_cmd} "" PARENT_SCOPE)
	endif()
endfunction()

function(_lint_escape_regex input out_var)
	string(REGEX REPLACE "([][\\\\.^$*+?(){}|])" "\\\\\\1" _escaped "${input}")
	set(${out_var} "${_escaped}" PARENT_SCOPE)
endfunction()

find_program(_python_bin NAMES python3 python REQUIRED)
_lint_resolve(AST_GREP "ast-grep;sg" _ast_grep_cmd)

function(_lint_ast_grep_self_test out_rc)
	if(NOT _ast_grep_cmd)
		message(WARNING "lint: ast-grep/sg not found on PATH")
		set(${out_rc} 1 PARENT_SCOPE)
		return()
	endif()
	execute_process(
		COMMAND ${_ast_grep_cmd} test --skip-snapshot-tests
		WORKING_DIRECTORY "${ROOT}"
		RESULT_VARIABLE _rc
	)
	if(NOT _rc EQUAL 0)
		set(${out_rc} 1 PARENT_SCOPE)
		return()
	endif()
	execute_process(
		COMMAND "${_python_bin}" -B tools/tests/test_architecture.py
		WORKING_DIRECTORY "${ROOT}"
		RESULT_VARIABLE _rc
	)
	if(NOT _rc EQUAL 0)
		set(${out_rc} 1 PARENT_SCOPE)
	endif()
endfunction()

set(_failed 0)

string(TOLOWER "${SELF_TEST}" _self_lower)
if(_self_lower MATCHES "^(1|on|true|yes)$")
	_lint_ast_grep_self_test(_failed)
	if(NOT _failed EQUAL 0)
		message(FATAL_ERROR "lint: ast-grep self-test failed")
	endif()
	return()
endif()

# 1. Python ruff check
set(_py_globs)
foreach(_dir IN ITEMS tools engine hosts sdk games benchmarks tests)
	if(EXISTS "${ROOT}/${_dir}")
		list(APPEND _py_globs "${ROOT}/${_dir}/*.py")
	endif()
endforeach()
file(GLOB_RECURSE _py_all LIST_DIRECTORIES false ${_py_globs})
set(_py_files)
foreach(_f IN LISTS _py_all)
	file(RELATIVE_PATH _rel "${ROOT}" "${_f}")
	if(_rel MATCHES "(^|/)(third_party|build|\\.cache|__pycache__)(/|$)")
		continue()
	endif()
	list(APPEND _py_files "${_rel}")
endforeach()
list(SORT _py_files)
if(_py_files)
	_lint_resolve(RUFF "ruff" _ruff_cmd)
	if(NOT _ruff_cmd)
		message(WARNING "lint: ruff not found on PATH or ~/.local/bin")
		set(_failed 1)
	else()
		set(_offset 0)
		list(LENGTH _py_files _total)
		while(_offset LESS _total)
			math(EXPR _rem "${_total} - ${_offset}")
			if(_rem GREATER 100)
				set(_count 100)
			else()
				set(_count ${_rem})
			endif()
			list(SUBLIST _py_files ${_offset} ${_count} _chunk)
			execute_process(COMMAND ${_ruff_cmd} check ${_chunk} WORKING_DIRECTORY "${ROOT}" RESULT_VARIABLE _rc)
			if(NOT _rc EQUAL 0)
				set(_failed 1)
			endif()
			math(EXPR _offset "${_offset} + ${_count}")
		endwhile()
	endif()
endif()

# 2. ast-grep self-test + repo scan
_lint_ast_grep_self_test(_failed)
if(NOT _ast_grep_cmd)
	message(WARNING "lint: ast-grep/sg not found on PATH")
	set(_failed 1)
else()
	execute_process(
		COMMAND ${_ast_grep_cmd} scan --config "${ROOT}/sgconfig.yml"
		WORKING_DIRECTORY "${ROOT}"
		RESULT_VARIABLE _rc
	)
	if(NOT _rc EQUAL 0)
		set(_failed 1)
	else()
		file(GLOB _rules "${ROOT}/rules/ast-grep/*.yml")
		list(LENGTH _rules _rule_count)
		message(STATUS "lint: ast-grep scan clean (${_rule_count} rules)")
	endif()
endif()

# 3. Markdown links & strict Luau checks
execute_process(COMMAND "${_python_bin}" "${ROOT}/tools/check_docs.py" WORKING_DIRECTORY "${ROOT}" RESULT_VARIABLE _rc)
if(NOT _rc EQUAL 0)
	set(_failed 1)
endif()
execute_process(COMMAND "${_python_bin}" "${ROOT}/tools/check_luau.py" WORKING_DIRECTORY "${ROOT}" RESULT_VARIABLE _rc)
if(NOT _rc EQUAL 0)
	set(_failed 1)
endif()

# 4. C/C++ clang-tidy across all repo TUs (third_party/ excluded)
set(_db_src "${BUILD_DIR}/compile_commands.json")
if(NOT EXISTS "${_db_src}")
	message(FATAL_ERROR "lint: missing ${_db_src}; configure the preset first")
endif()
set(_db_dir "${BUILD_DIR}/.clang-tidy-db")
file(MAKE_DIRECTORY "${_db_dir}")
file(READ "${_db_src}" _db_text)
foreach(_flag IN ITEMS "-fno-gnu-unique" "-gz=zstd")
	string(REPLACE " ${_flag}" "" _db_text "${_db_text}")
	string(REPLACE "\"${_flag}\", " "" _db_text "${_db_text}")
	string(REPLACE ", \"${_flag}\"" "" _db_text "${_db_text}")
	string(REPLACE "\"${_flag}\"" "" _db_text "${_db_text}")
endforeach()
file(WRITE "${_db_dir}/compile_commands.json" "${_db_text}")

_lint_resolve(CLANG_TIDY "clang-tidy" _ct_cmd)
if(NOT _ct_cmd)
	message(FATAL_ERROR "lint: clang-tidy not found on PATH")
endif()
list(GET _ct_cmd 0 _ct_bin)

# Implicit config discovery can print a parse error and still exit 0.
execute_process(
	COMMAND ${_ct_cmd} "--config-file=${ROOT}/.clang-tidy" --verify-config
	WORKING_DIRECTORY "${ROOT}"
	RESULT_VARIABLE _rc
)
if(NOT _rc EQUAL 0)
	message(FATAL_ERROR "lint: .clang-tidy verification failed")
endif()
execute_process(
	COMMAND ${_ct_cmd} "--config-file=${ROOT}/tests/.clang-tidy" --verify-config
	WORKING_DIRECTORY "${ROOT}/tests"
	RESULT_VARIABLE _rc
)
if(NOT _rc EQUAL 0)
	message(FATAL_ERROR "lint: tests/.clang-tidy verification failed")
endif()

_lint_escape_regex("${ROOT}" _root_re)
set(_source_filter "^${_root_re}/(engine|hosts|sdk|games|benchmarks|tests)/")
set(_test_filter "^${_root_re}/((engine|hosts|sdk|games)/(.+/)?tests/|tests/)")

find_program(_run_ct_bin NAMES run-clang-tidy)
if(_run_ct_bin)
	# Production TUs run with strict magic-number enforcement; test TUs inherit tests/.clang-tidy.
	foreach(_tier IN ITEMS "prod" "test")
		if(_tier STREQUAL "prod")
			set(_tier_cfg "${ROOT}/.clang-tidy")
			set(_tier_re "^${_root_re}/(?!.*/tests/|tests/)(engine|hosts|sdk|games|benchmarks)/")
		else()
			set(_tier_cfg "${ROOT}/tests/.clang-tidy")
			set(_tier_re "${_test_filter}")
		endif()
		message(STATUS "lint: running run-clang-tidy (${_tier}) -j ${JOBS} with ${_ct_bin}")
		execute_process(
			COMMAND "${_run_ct_bin}"
				-clang-tidy-binary "${_ct_bin}"
				-p "${_db_dir}"
				-j "${JOBS}"
				-quiet
				-hide-progress
				"-config-file=${_tier_cfg}"
				"${_tier_re}"
			WORKING_DIRECTORY "${ROOT}"
			RESULT_VARIABLE _rc
		)
		if(NOT _rc EQUAL 0)
			set(_failed 1)
			message(STATUS "lint: run-clang-tidy (${_tier}) failed (exit ${_rc})")
		endif()
	endforeach()
else()
	message(STATUS "lint: run-clang-tidy not found; falling back to direct clang-tidy invocation")
	string(JSON _entry_count LENGTH "${_db_text}")
	set(_tus)
	if(_entry_count GREATER 0)
		math(EXPR _last "${_entry_count} - 1")
		foreach(_idx RANGE 0 ${_last})
			string(JSON _file GET "${_db_text}" ${_idx} file)
			file(TO_CMAKE_PATH "${_file}" _file_norm)
			if(_file_norm MATCHES "${_source_filter}")
				list(APPEND _tus "${_file_norm}")
			endif()
		endforeach()
	endif()
	list(REMOVE_DUPLICATES _tus)
	list(SORT _tus)
	set(_tu_failed 0)
	foreach(_tu IN LISTS _tus)
		execute_process(
			COMMAND ${_ct_cmd} "--config-file=${ROOT}/.clang-tidy" "-p=${_db_dir}" --quiet "${_tu}"
			WORKING_DIRECTORY "${ROOT}"
			RESULT_VARIABLE _rc
		)
		if(NOT _rc EQUAL 0)
			math(EXPR _tu_failed "${_tu_failed} + 1")
			set(_failed 1)
		endif()
	endforeach()
	list(LENGTH _tus _tu_count)
	message(STATUS "lint: clang-tidy checked ${_tu_count} TUs (${_tu_failed} failed)")
endif()

if(NOT _failed EQUAL 0)
	message(FATAL_ERROR "lint: one or more static checks failed")
endif()
