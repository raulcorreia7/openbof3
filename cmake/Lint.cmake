# Cross-platform static analysis driver (ruff, ast-grep, docs, Luau, clang-tidy).
# Usage:
#   cmake -DSELF_TEST=1 -P cmake/Lint.cmake
#   cmake -DBUILD_DIR=build/linux-dev -DTIDY_DB_ONLY=1 -P cmake/Lint.cmake
#   cmake -DBUILD_DIR=build/linux-dev [-DJOBS=N] [-DTIDY_JOBS=N] [-DCHANGED_ONLY=1] [-DDIFF_BASE=origin/main] [-DROOT=<dir>] -P cmake/Lint.cmake

if(NOT DEFINED ROOT)
	get_filename_component(ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
endif()
get_filename_component(ROOT "${ROOT}" ABSOLUTE)
if(NOT DEFINED BUILD_DIR)
	set(BUILD_DIR "${ROOT}/build/linux-dev")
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
if(NOT DEFINED FAST_SCAN)
	set(FAST_SCAN 0)
endif()
if(NOT DEFINED CHANGED_ONLY)
	set(CHANGED_ONLY 0)
endif()
if(NOT DEFINED DIFF_BASE OR "${DIFF_BASE}" STREQUAL "")
	set(DIFF_BASE "origin/main")
endif()
if(NOT DEFINED TIDY_JOBS OR TIDY_JOBS LESS 1)
	cmake_host_system_information(RESULT _lint_ram_mib QUERY TOTAL_PHYSICAL_MEMORY)
	set(TIDY_JOBS "${JOBS}")
	if(TIDY_JOBS GREATER 8)
		set(TIDY_JOBS 8)
	endif()
	if(_lint_ram_mib GREATER 0)
		math(EXPR _lint_ram_cap "${_lint_ram_mib} / 3072")
		if(_lint_ram_cap LESS 1)
			set(_lint_ram_cap 1)
		endif()
		if(_lint_ram_cap LESS TIDY_JOBS)
			set(TIDY_JOBS "${_lint_ram_cap}")
		endif()
	endif()
endif()

include("${CMAKE_CURRENT_LIST_DIR}/ToolHelpers.cmake")

if(NOT SELF_TEST AND NOT FAST_SCAN)
	set(_db_src "${BUILD_DIR}/compile_commands.json")
	if(NOT EXISTS "${_db_src}")
		message(FATAL_ERROR "lint: missing ${_db_src}; configure the preset first")
	endif()
	set(_db_dir "${BUILD_DIR}/.clang-tidy-db")
	file(MAKE_DIRECTORY "${_db_dir}")
	file(READ "${_db_src}" _db_text)
	foreach(_flag IN ITEMS "-fno-gnu-unique" "-gz=zstd" "-fpch-preprocess")
		string(REPLACE " ${_flag}" "" _db_text "${_db_text}")
		string(REPLACE "\"${_flag}\", " "" _db_text "${_db_text}")
		string(REPLACE ", \"${_flag}\"" "" _db_text "${_db_text}")
		string(REPLACE "\"${_flag}\"" "" _db_text "${_db_text}")
	endforeach()
	# Ask the Clang frontend to read the forced header directly. Its driver probes for an incompatible GCC .gch.
	string(REPLACE " -Winvalid-pch -include " " -Xclang -include -Xclang " _db_text "${_db_text}")
	file(WRITE "${_db_dir}/compile_commands.json" "${_db_text}")
	if(TIDY_DB_ONLY)
		return()
	endif()
endif()

function(_lint_escape_regex input out_var)
	string(REGEX REPLACE "([][\\\\.^$*+?(){}|])" "\\\\\\1" _escaped "${input}")
	set(${out_var} "${_escaped}" PARENT_SCOPE)
endfunction()

find_program(_python_bin NAMES python3 python REQUIRED)
engine_resolve_tool(AST_GREP "ast-grep;sg" _ast_grep_cmd)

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
engine_collect_python_files("${ROOT}" _py_files)
if(_py_files)
	engine_resolve_tool(RUFF "ruff" _ruff_cmd)
	if(NOT _ruff_cmd)
		message(WARNING "lint: ruff not found on PATH or ~/.local/bin")
		set(_failed 1)
	else()
		execute_process(COMMAND ${_ruff_cmd} check ${_py_files} WORKING_DIRECTORY "${ROOT}" RESULT_VARIABLE _rc)
		if(NOT _rc EQUAL 0)
			set(_failed 1)
		endif()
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

string(TOLOWER "${FAST_SCAN}" _fast_lower)
if(_fast_lower MATCHES "^(1|on|true|yes)$")
	if(NOT _failed EQUAL 0)
		message(FATAL_ERROR "lint: one or more fast static checks failed")
	endif()
	return()
endif()

# 4. C/C++ clang-tidy across all repo TUs (third_party/ excluded)
engine_resolve_tool(CLANG_TIDY "clang-tidy" _ct_cmd)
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

string(TOLOWER "${CHANGED_ONLY}" _changed_lower)
set(_changed_mode OFF)
set(_changed_prod_tus)
set(_changed_test_tus)
if(_changed_lower MATCHES "^(1|on|true|yes)$")
	set(_changed_mode ON)
	find_program(_git_bin NAMES git)
	if(NOT _git_bin)
		message(FATAL_ERROR "lint: CHANGED_ONLY requires git on PATH")
	endif()
	set(_raw_changed "")
	foreach(_git_args IN ITEMS
		"diff;--name-only;--diff-filter=ACMR;${DIFF_BASE}"
		"diff;--name-only;--diff-filter=ACMR"
		"ls-files;--others;--exclude-standard"
	)
		execute_process(
			COMMAND "${_git_bin}" ${_git_args}
			WORKING_DIRECTORY "${ROOT}"
			OUTPUT_VARIABLE _part
			ERROR_QUIET
			RESULT_VARIABLE _grc
		)
		if(_grc EQUAL 0 AND NOT "${_part}" STREQUAL "")
			string(APPEND _raw_changed "${_part}\n")
		endif()
	endforeach()
	string(REPLACE "\r\n" "\n" _raw_changed "${_raw_changed}")
	string(REPLACE "\n" ";" _changed_list "${_raw_changed}")
	list(REMOVE_DUPLICATES _changed_list)
	foreach(_rel IN LISTS _changed_list)
		if(_rel MATCHES "^(engine|hosts|sdk|games|benchmarks|tests)/.+\\.(c|cc|cpp|cxx)$")
			set(_abs "${ROOT}/${_rel}")
			if(EXISTS "${_abs}")
				if(_abs MATCHES "${_test_filter}")
					list(APPEND _changed_test_tus "${_abs}")
				else()
					list(APPEND _changed_prod_tus "${_abs}")
				endif()
			endif()
		endif()
	endforeach()
	list(LENGTH _changed_prod_tus _cp_n)
	list(LENGTH _changed_test_tus _ct_n)
	if(_cp_n EQUAL 0 AND _ct_n EQUAL 0)
		message(STATUS "lint: CHANGED_ONLY=1 (base=${DIFF_BASE}): 0 changed C/C++ TUs; skipping clang-tidy")
		if(NOT _failed EQUAL 0)
			message(FATAL_ERROR "lint: one or more static checks failed")
		endif()
		return()
	endif()
	message(STATUS "lint: CHANGED_ONLY=1 (base=${DIFF_BASE}): ${_cp_n} prod, ${_ct_n} test TUs (TIDY_JOBS=${TIDY_JOBS})")
endif()

find_program(_run_ct_bin NAMES run-clang-tidy)
if(_run_ct_bin)
	# Production TUs run with strict magic-number enforcement; test TUs inherit tests/.clang-tidy.
	foreach(_tier IN ITEMS "prod" "test")
		if(_tier STREQUAL "prod")
			set(_tier_cfg "${ROOT}/.clang-tidy")
			set(_tier_re "^${_root_re}/(?!.*/tests/|tests/)(engine|hosts|sdk|games|benchmarks)/")
			set(_tier_files ${_changed_prod_tus})
		else()
			set(_tier_cfg "${ROOT}/tests/.clang-tidy")
			set(_tier_re "${_test_filter}")
			set(_tier_files ${_changed_test_tus})
		endif()
		if(_changed_mode)
			list(LENGTH _tier_files _tf_n)
			if(_tf_n EQUAL 0)
				continue()
			endif()
			set(_tier_patterns)
			foreach(_tf IN LISTS _tier_files)
				_lint_escape_regex("${_tf}" _tf_re)
				list(APPEND _tier_patterns "^${_tf_re}$")
			endforeach()
		else()
			set(_tier_patterns "${_tier_re}")
		endif()
		message(STATUS "lint: running run-clang-tidy (${_tier}) -j ${TIDY_JOBS} with ${_ct_bin}")
		execute_process(
			COMMAND "${_run_ct_bin}"
				-clang-tidy-binary "${_ct_bin}"
				-p "${_db_dir}"
				-j "${TIDY_JOBS}"
				-quiet
				-hide-progress
				"-config-file=${_tier_cfg}"
				${_tier_patterns}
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
	if(_changed_mode)
		set(_tus ${_changed_prod_tus} ${_changed_test_tus})
	else()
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
	endif()
	list(REMOVE_DUPLICATES _tus)
	list(SORT _tus)
	set(_tu_failed 0)
	foreach(_tu IN LISTS _tus)
		if(_tu MATCHES "${_test_filter}")
			set(_tu_cfg "${ROOT}/tests/.clang-tidy")
		else()
			set(_tu_cfg "${ROOT}/.clang-tidy")
		endif()
		execute_process(
			COMMAND ${_ct_cmd} "--config-file=${_tu_cfg}" "-p=${_db_dir}" --quiet "${_tu}"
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
