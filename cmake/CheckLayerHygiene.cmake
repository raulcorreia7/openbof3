# Static layer-hygiene, directory-depth, namespace, header, and independence check.
# Fast batched `rg` path across all source trees.
#   cmake -DROOT=<checkout> -P cmake/CheckLayerHygiene.cmake

if(NOT ROOT)
	message(FATAL_ERROR "layer-hygiene: pass -DROOT=<checkout>")
endif()
get_filename_component(ROOT "${ROOT}" ABSOLUTE)

set(globs)
foreach(dir IN ITEMS engine hosts sdk games)
	if(EXISTS "${ROOT}/${dir}")
		foreach(ext IN ITEMS c cpp h hpp inl)
			list(APPEND globs "${ROOT}/${dir}/*.${ext}")
		endforeach()
	endif()
endforeach()
file(GLOB_RECURSE files LIST_DIRECTORIES false ${globs})
list(LENGTH files count)
if(count EQUAL 0)
	message(FATAL_ERROR "layer-hygiene: no sources found under ${ROOT}")
endif()

set(violations 0)

# 0. Directory depth <= 4 (exempting packs/, tests/poison/, and games/bof3/runtime/psyq/sys/) and zero stutter include dirs.
foreach(dir IN ITEMS engine hosts sdk games)
	if(NOT EXISTS "${ROOT}/${dir}")
		continue()
	endif()
	file(GLOB_RECURSE all_entries LIST_DIRECTORIES true "${ROOT}/${dir}/*")
	foreach(entry IN LISTS all_entries)
		if(NOT IS_DIRECTORY "${entry}")
			continue()
		endif()
		file(RELATIVE_PATH rel_dir "${ROOT}" "${entry}")
		if(rel_dir MATCHES "/include/(engine|openbof|bof3|content)(/|$)")
			message(STATUS "layer-hygiene: stutter include directory '${rel_dir}'")
			math(EXPR violations "${violations} + 1")
		endif()
		if(rel_dir MATCHES "(^|/)packs(/|$)" OR rel_dir MATCHES "(^|/)tests/poison(/|$)" OR rel_dir MATCHES "(^|/)games/bof3/runtime/psyq/sys(/|$)")
			continue()
		endif()
		string(REPLACE "/" ";" parts "${rel_dir}")
		list(LENGTH parts depth)
		if(depth GREATER 4)
			message(STATUS "layer-hygiene: directory exceeds max depth 4 (depth=${depth}): ${rel_dir}")
			math(EXPR violations "${violations} + 1")
		endif()
	endforeach()
endforeach()

# 0b. Misplaced test files (Python & C/C++ filenames outside tests/).
foreach(dir IN ITEMS engine hosts sdk games tools)
	if(EXISTS "${ROOT}/${dir}")
		file(GLOB_RECURSE python_tests LIST_DIRECTORIES false "${ROOT}/${dir}/test_*.py" "${ROOT}/${dir}/*_test.py")
		foreach(test IN LISTS python_tests)
			file(RELATIVE_PATH path "${ROOT}" "${test}")
			if(NOT path MATCHES "(^|/)tests/")
				message(STATUS "layer-hygiene: test outside tests/ in ${path}")
				math(EXPR violations "${violations} + 1")
			endif()
		endforeach()
	endif()
endforeach()

function(_join_tokens out)
	string(JOIN "|" _joined ${ARGN})
	set(${out} "${_joined}" PARENT_SCOPE)
endfunction()

_join_tokens(_lore_words ryu nina garr teepo rei momo peco zenny frost)
_join_tokens(_engine_brand_words openbof bof3 bof_ "breath of fire" capcom playstation psx psyq retail)
set(_engine_game_re "${_engine_brand_words}|(^|[^a-z0-9])(${_lore_words})([^a-z0-9]|$)|(^|[^a-z0-9])decomp([^a-z]|$)|(^|[^a-z0-9])v?emi([^a-z0-9]|$)")
set(_sdk_lore_re "breath of fire|capcom|psyq|(^|[^a-z0-9])(${_lore_words}|psx)([^a-z0-9]|$)")
_join_tokens(_ffmpeg_libs ffmpeg libavcodec libavformat libavutil libswscale)
set(_ffmpeg_re "(^|[^a-z0-9])(${_ffmpeg_libs})([^a-z0-9]|$)")
string(CONCAT _priv_root "raulcorreia7/" "bof3")
string(CONCAT _priv_remaster "remaster" "-assets")
string(CONCAT _priv_secrets "bof3" "-private")
string(CONCAT _priv_new "bof3" "-new")
string(CONCAT _priv_mono "bof3" "-monorepo")
string(CONCAT _priv_simple "rebof3" "-simple")
_join_tokens(_private_repos "${_priv_root}" "${_priv_remaster}" "${_priv_secrets}" "${_priv_new}" "${_priv_mono}" "${_priv_simple}")
set(_privacy_re "(^|[^a-z0-9_-])(${_private_repos})([^a-z0-9_-]|$)|/home/[a-z0-9._-]+/|/Users/[a-z0-9._-]+/")
_join_tokens(_ecs_symbols EntityStore ComponentPool EntityView DynamicPodStorage RelationStore ReflectionCatalog PrefabRegistry SimWorld luau_ecs_bridge)
set(_ecs_re "\\b(${_ecs_symbols})\\b|entity_store[.]hpp|sdk/ecs[.]hpp")
set(_non_portable_flags "(^|[ \t\"'])-(march|mtune|mavx|mavx2|mavx512)")
set(_inc_re "#[ \t]*include[ \t]*[<\"]([.]+/)*")
set(_host_io_re "(filesystem|fstream|cstdio|stdio[.]h)[>\"]")
_join_tokens(_plat_hdr_names windows "winsock2?" dlfcn unistd fcntl dirent pthread "sys/(mman|socket|stat|resource|ioctl)")
set(_plat_hdr_re "(${_plat_hdr_names})[.]h[>\"]")

# Path-only checks (fast in CMake for any repo size).
foreach(file IN LISTS files)
	file(RELATIVE_PATH path "${ROOT}" "${file}")
	if(path MATCHES "(^|/)tests/poison/")
		continue()
	endif()
	string(TOLOWER "${path}" lower_path)
	if(NOT path MATCHES "(^|/)tests/" AND path MATCHES "(^|/)(test_[^/]+|[^/]+_tests?|[^/]+_fixture)[.]")
		message(STATUS "layer-hygiene: test file outside tests/ in ${path}")
		math(EXPR violations "${violations} + 1")
	endif()
	if(path MATCHES "^engine/" AND lower_path MATCHES "${_engine_game_re}")
		message(STATUS "layer-hygiene: forbidden game/retail token in path ${path}")
		math(EXPR violations "${violations} + 1")
	endif()
	if((path MATCHES "^sdk/(abi|content)/" OR path MATCHES "^sdk/ffi/ffi[.]h$") AND lower_path MATCHES "(^|[^a-z0-9])bof3")
		message(STATUS "layer-hygiene: game-specific prefix in path ${path}")
		math(EXPR violations "${violations} + 1")
	endif()
endforeach()

find_program(_rg_bin rg)
if(NOT _rg_bin)
	message(FATAL_ERROR "layer-hygiene: ripgrep (rg) is required on PATH")
endif()

# Fast batched ripgrep path (< 150ms).
set(_src_globs -g "*.c" -g "*.cpp" -g "*.h" -g "*.hpp" -g "*.inl" -g "!**/tests/poison/**")

function(_rg_check label extra_args pattern)
	set(_dirs ${ARGN})
	set(_existing)
	foreach(_d IN LISTS _dirs)
		if(EXISTS "${ROOT}/${_d}")
			list(APPEND _existing "${_d}")
		endif()
	endforeach()
	if(NOT _existing)
		return()
	endif()
	execute_process(
		COMMAND "${_rg_bin}" --no-config --no-ignore --files-with-matches ${_src_globs} ${extra_args} -e "${pattern}" ${_existing}
		WORKING_DIRECTORY "${ROOT}"
		OUTPUT_VARIABLE _out
		RESULT_VARIABLE _rc
	)
	if(_rc EQUAL 0 AND NOT _out STREQUAL "")
		string(STRIP "${_out}" _out)
		string(REPLACE "\n" ";" _hits "${_out}")
		foreach(_h IN LISTS _hits)
			message(STATUS "layer-hygiene: ${label} in ${_h}")
			math(EXPR _v "${violations} + 1")
			set(violations ${_v} PARENT_SCOPE)
		endforeach()
	endif()
endfunction()

	# 1. Tests outside tests/
	_rg_check("test dependency or TEST_CASE outside tests/" "-g;!**/tests/**"
		"#[ \t]*include[ \t]*[<\"]([.]+/)*(doctest/|([^>\"]+/)?tests/)|^[ \t]*TEST_CASE(_TEMPLATE)?[ \t]*\\("
		engine hosts sdk games)

	# 2. Game-agnostic engine/ & sdk/
	_rg_check("forbidden game/retail token" "-i" "${_engine_game_re}" engine)
	_rg_check("forbidden GLM include outside engine/core/math/" "-i;-g;!engine/core/math/**" "#[ \t]*include[ \t]*[<\"]glm/" engine)
	_rg_check("forbidden math include in engine/core/memory/" "-i" "#[ \t]*include[ \t]*[<\"](engine/core/math([.]hpp|/)|math[.]hpp)" engine/core/memory)
	_rg_check("game-specific prefix in sdk or hosts" "-i" "(^|[^a-z0-9])(openbof|bof3|bof_)" sdk/abi sdk/content sdk/cpp hosts)
	_rg_check("game-specific prefix in sdk/ffi/ffi.h" "-i" "(^|[^a-z0-9])bof3" sdk/ffi/ffi.h)
	_rg_check("forbidden lore token in sdk" "-i" "${_sdk_lore_re}" sdk/abi sdk/content sdk/ffi)
	_rg_check("forbidden decomp/compat/psyq reference in engine, hosts, or sdk" "-i"
		"bof3[-_]decomp|psyq|psyz|minicoro|native_game_widescreen|compat/(psx|gpu)|runtime/compat|games/bof3/runtime"
		engine hosts sdk)

	# 3. SDL / GPU / OS-I/O / platform header isolation
	_rg_check("SDL include outside allowed layers"
		"-i;-g;!engine/platform/sdl/**;-g;!engine/platform/tests/**;-g;!engine/rhi/sdl_gpu/**"
		"#[ \t]*include[ \t]*[<\"]sdl" engine hosts sdk games)
	_rg_check("forbidden third_party/ or legacy shim include"
		"-i"
		"#[ \t]*include[ \t]*[<\"]?(third_party/|modding/)" engine hosts sdk games)
	_rg_check("forbidden legacy platform/ shim include"
		"-i;-g;!games/bof3/bridge/host/port.h"
		"#[ \t]*include[ \t]*[<\"]?platform/" engine hosts sdk games)
	_rg_check("forbidden BOF3 hex literal in engine or hosts"
		"-i"
		"0xb0f3" engine hosts)
	_rg_check("GPU/windowing include in core/sim/net/headless" "-i"
		"#[ \t]*include[ \t]*[<\"]?(sdl3?/|vulkan/|d3d12|x11/|wayland-)" engine/core engine/sim engine/net hosts/headless)
	_rg_check("forbidden POSIX I/O header in engine/core/"
		"-i;-g;!engine/core/tests/**"
		"#[ \t]*include[ \t]*[<\"]?(unistd\\.h|fcntl\\.h|dirent\\.h|sys/stat\\.h)[>\"]" engine/core)
	_rg_check("platform header in portable module"
		"-i;-g;!**/tests/**"
		"${_inc_re}${_plat_hdr_re}" engine/core engine/sim engine/net engine/modding hosts/headless sdk/abi games/bof3/systems)
	_rg_check("direct host file I/O in portable module" "-i;-g;!**/tests/**"
		"${_inc_re}${_host_io_re}" engine/core/vfs engine/core/save engine/core/raii engine/sim engine/net engine/modding/pack sdk/abi)

	# 4. Upward includes & games/bof3 DAG (assets <- systems <- story <- render)
	_rg_check("scalar header depends on higher layer" "-i"
		"${_inc_re}(engine|openbof3?|bof3|sdk|games|content|entt)/" engine/core/scalars.hpp)
	_rg_check("upward include in engine/core/vfs/" "-i"
		"${_inc_re}(engine/core/(fs|iso|zip)|engine/platform)/" engine/core/vfs)
	_rg_check("upward include in engine/core/" "-i;-g;!engine/core/tests/**"
		"${_inc_re}(engine/(sim|net|rhi|client)|engine/platform/(fs|iso|zip|sdl|watch)|openbof3?|games|sdk)/" engine/core)
	_rg_check("upward include in engine/sim/" "-i;-g;!engine/sim/tests/**"
		"${_inc_re}(engine/(net|rhi|client)|engine/core/(fs|iso|zip)|engine/platform/(fs|iso|zip|sdl|watch)|openbof3?|games|sdk)/" engine/sim)
	_rg_check("upward include in engine/net/" "-i;-g;!engine/net/tests/**"
		"${_inc_re}(engine/(rhi|client)|engine/core/(fs|iso|zip)|engine/platform/(fs|iso|zip|sdl|watch)|openbof3?|games|sdk)/" engine/net)
	_rg_check("upward include in engine/rhi/" "-i;-g;!engine/rhi/tests/**"
		"${_inc_re}(engine/(sim|net|client)|engine/core/(fs|iso|zip)|engine/platform/(fs|iso|zip|sdl|watch)|openbof3?|games|sdk)/" engine/rhi)
	_rg_check("upward include in engine/platform or engine/client" "-i"
		"${_inc_re}(openbof3?|games|sdk)/" engine/platform engine/client)
	_rg_check("upward include in engine/modding" "-i;-g;!engine/modding/tests/**"
		"${_inc_re}(openbof3?|games|sdk)/" engine/modding)
	_rg_check("DAG violation in games/bof3/assets/" "-i;-g;!**/tests/**"
		"${_inc_re}(games/)?bof3/(extras|systems|story|render)/" games/bof3/assets)
	_rg_check("DAG violation in games/bof3/extras/" "-i;-g;!**/tests/**"
		"${_inc_re}(games/)?bof3/(systems|story|render)/" games/bof3/extras)
	_rg_check("DAG violation in games/bof3/systems/" "-i;-g;!**/tests/**"
		"${_inc_re}(games/)?bof3/(story|render|data|importer|assets/import)/" games/bof3/systems)
	_rg_check("DAG violation in games/bof3/story/" "-i;-g;!**/tests/**"
		"${_inc_re}(games/)?bof3/render/" games/bof3/story)
	_rg_check("DAG violation in games/bof3/bridge/state/" "-i;-g;!**/tests/**"
		"${_inc_re}games/bof3/bridge/(scene|ext|video)/|${_inc_re}games/bof3/bridge/host/(decomp_module_host|dev_bridge|game_module)"
		games/bof3/bridge/state)
	_rg_check("DAG violation in games/bof3/bridge/scene/" "-i;-g;!**/tests/**"
		"${_inc_re}games/bof3/bridge/video/|${_inc_re}games/bof3/bridge/host/(decomp_module_host|dev_bridge|game_module)"
		games/bof3/bridge/scene)
	_rg_check("DAG violation in games/bof3/bridge/ext/" "-i;-g;!**/tests/**"
		"${_inc_re}games/bof3/bridge/video/|${_inc_re}games/bof3/bridge/host/(decomp_module_host|dev_bridge|game_module)"
		games/bof3/bridge/ext)
	_rg_check("DAG violation in games/bof3/bridge/video/" "-i;-g;!**/tests/**"
		"${_inc_re}games/bof3/bridge/host/(decomp_module_host|dev_bridge|game_module)"
		games/bof3/bridge/video)
	_rg_check("memcard include outside assets/formats/ or MemoryCardFormat"
		"-i;-g;!**/tests/**;-g;!games/bof3/assets/formats/**;-g;!games/bof3/systems/save/memory_card*;-g;!games/bof3/codecs/psx_memcard.cpp;-g;!games/bof3/runtime/memcard/memcard_leaf.cpp"
		"${_inc_re}(games/)?bof3/assets/formats/memcard" games/bof3)

	# 5. Zero FFmpeg / EnTT / ECS tokens & public-repo privacy hygiene
	_rg_check("forbidden FFmpeg token" "-i" "${_ffmpeg_re}" engine hosts sdk games)
	_rg_check("forbidden EnTT include or symbol" "" "#[ \t]*include[ \t]*[<\"]entt/|\\bentt::" engine hosts sdk games)
	_rg_check("forbidden ECS include or symbol" "" "${_ecs_re}" engine hosts sdk games)
	_rg_check("forbidden private repo or local path reference" "-i;-g;!engine/core/tests/runtime_utils_test.cpp" "${_privacy_re}" engine hosts sdk games)

	set(_privacy_targets)
	foreach(_t IN ITEMS docs tools cmake .github README.md AGENTS.md llms.txt CHANGELOG.md Makefile CMakeLists.txt CMakePresets.json dprint.json sdk/abi/README.md)
		if(EXISTS "${ROOT}/${_t}")
			list(APPEND _privacy_targets "${_t}")
		endif()
	endforeach()
	if(_privacy_targets)
		execute_process(
			COMMAND "${_rg_bin}" --no-config --no-ignore --files-with-matches -i
				-g "!build/**" -g "!third_party/**"
				-g "!cmake/CheckLayerHygiene.cmake" -g "!cmake/tests/layer_hygiene.cmake"
				-g "!**/tests/poison/**"
				-e "${_privacy_re}" ${_privacy_targets}
			WORKING_DIRECTORY "${ROOT}"
			OUTPUT_VARIABLE _cr_out
			RESULT_VARIABLE _cr_rc
		)
		if(_cr_rc EQUAL 0 AND NOT _cr_out STREQUAL "")
			string(STRIP "${_cr_out}" _cr_out)
			string(REPLACE "\n" ";" _cr_hits "${_cr_out}")
			foreach(_h IN LISTS _cr_hits)
				message(STATUS "layer-hygiene: forbidden private repo or local path reference in ${_h}")
				math(EXPR violations "${violations} + 1")
			endforeach()
		endif()
	endif()

	# 6. Namespace hygiene
	_rg_check("forbidden global namespace (detail/math/anim/story)" "-g;!**/tests/**"
		"^namespace[ \t]+(detail|math|anim|story)[ \t]*\\{" engine hosts sdk games)
	_rg_check("forbidden legacy bof3:: namespace" "-g;!**/tests/**"
		"^namespace[ \t]+bof3::(retail|importer|overlays|shell|media|domain|minigames|worldmap)([ \t]*\\{|::)"
		engine hosts sdk games)

	# 7. Header hygiene: zero `using namespace`, zero internal umbrella includes, zero heavy STL I/O/CV includes, <= 15 #includes
	_rg_check("forbidden 'using namespace' in header" "-g;!*.c;-g;!*.cpp;-g;!*.inl;-g;!**/tests/**"
		"^[ \t]*using[ \t]+namespace[ \t]+" engine hosts sdk games)
	_rg_check("umbrella include in header" "-i;-g;!*.c;-g;!*.cpp;-g;!*.inl;-g;!**/tests/**;-g;!engine/core/core.hpp"
		"#[ \t]*include[ \t]*[<\"]engine/(core/(base|core)|sim/sim|client/client)[.]hpp[>\"]" engine hosts sdk games)
	_rg_check("heavy STL include in public header" "-g;!*.c;-g;!*.cpp;-g;!*.inl;-g;!**/tests/**;-g;!*_internal.hpp;-g;!internal.hpp"
		"#[ \t]*include[ \t]*<(fstream|iostream|sstream|condition_variable)>" engine hosts sdk games)
	_rg_check("forbidden iostream/iomanip include in engine" "-g;!**/tests/**"
		"#[ \t]*include[ \t]*<(iostream|iomanip)>" engine)
	_rg_check("forbidden sstream include in engine outside core/toml/serialize.cpp"
		"-g;!**/tests/**;-g;!engine/core/toml/serialize.cpp"
		"#[ \t]*include[ \t]*<sstream>" engine)
	_rg_check("forbidden direct toml++ include outside engine/core/toml/"
		"-g;!**/tests/**;-g;!engine/core/toml/**"
		"#[ \t]*include[ \t]*[<\"]toml\\+\\+/" engine hosts sdk games)
	_rg_check("forbidden direct yyjson include outside engine/core/json/"
		"-g;!**/tests/**;-g;!engine/core/json/**"
		"#[ \t]*include[ \t]*[<\"]yyjson\\.h[>\"]" engine hosts sdk games)
	_rg_check("forbidden direct RmlUi include outside engine/client/ui/overlay_host_rml.cpp"
		"-i;-g;!engine/client/ui/overlay_host_rml.cpp;-g;!engine/client/ui/overlay_rml_*.cpp;-g;!engine/client/ui/overlay_rml_internal.hpp"
		"#[ \t]*include[ \t]*[<\"]RmlUi/" engine hosts sdk games)
	_rg_check("forbidden RmlUi backend symbol outside engine/client/ui/overlay_host_rml.cpp"
		"-g;!engine/client/ui/overlay_host_rml.cpp;-g;!engine/client/ui/overlay_rml_*.cpp;-g;!engine/client/ui/overlay_rml_internal.hpp"
		"\\b(RmlUi|RmlUiHost|RmlFrameOutput|RmlVertex|RmlScissorRect|RmlTexture|RmlDrawCommand|RmlFileLoader|OpenRmlOverlay|RenderRmlOverlay|EmitRmlFrameQuads|EmitRmlOverlayFrame|rml_backend)\\b" engine hosts sdk games)

	_rg_check("cross-directory private internal header include" "-g;!**/tests/**;-g;!hosts/client/media_*.cpp"
		"^[ \t]*#[ \t]*include[ \t]*[<\"][^>\"]+/([^/\"]*_(internal|impl)|internal)[.]hpp[>\"]"
		engine hosts sdk games)

	set(_hdr_dirs)
	foreach(_d IN ITEMS engine hosts sdk games)
		if(EXISTS "${ROOT}/${_d}")
			list(APPEND _hdr_dirs "${_d}")
		endif()
	endforeach()
	if(_hdr_dirs)
		execute_process(
			COMMAND "${_rg_bin}" --no-config --no-ignore --count-matches
				-g "*.hpp" -g "*.h"
				-g "!**/tests/**"
				-g "!**/*_internal.hpp" -g "!**/internal.hpp"
				-g "!**/base.hpp" -g "!**/core.hpp" -g "!**/sim.hpp" -g "!**/client.hpp"
				-g "!**/platform.hpp" -g "!**/modding.hpp" -g "!**/rhi.hpp" -g "!**/raii.hpp"
				-g "!**/format.hpp" -g "!**/math.hpp" -g "!**/vfs.hpp"
				-e "^[ \t]*#[ \t]*include[ \t]*[<\"]" ${_hdr_dirs}
			WORKING_DIRECTORY "${ROOT}"
			OUTPUT_VARIABLE _cnt_out
			RESULT_VARIABLE _cnt_rc
		)
		if(_cnt_rc EQUAL 0 AND NOT _cnt_out STREQUAL "")
			string(STRIP "${_cnt_out}" _cnt_out)
			string(REPLACE "\n" ";" _cnt_lines "${_cnt_out}")
			foreach(_line IN LISTS _cnt_lines)
				if(_line MATCHES "^(.+):([0-9]+)$")
					set(_hpath "${CMAKE_MATCH_1}")
					set(_hcnt "${CMAKE_MATCH_2}")
					if(_hcnt GREATER 15)
						message(STATUS "layer-hygiene: header exceeds 15 #includes (${_hcnt}) in ${_hpath}")
						math(EXPR violations "${violations} + 1")
					endif()
				endif()
			endforeach()
		endif()
	endif()

# 7b. Shrink-only file size ratchets (non-test headers <= 800 LOC, TUs <= 2000 LOC).
set(_max_header_loc 800)
set(_max_tu_loc 2000)
foreach(_f IN LISTS files)
	file(RELATIVE_PATH _rel "${ROOT}" "${_f}")
	if(_rel MATCHES "(^|/)tests/")
		continue()
	endif()
	if(_rel MATCHES "[.](h|hpp)$")
		set(_limit ${_max_header_loc})
		set(_kind "header")
	elseif(_rel MATCHES "[.](c|cpp)$")
		set(_limit ${_max_tu_loc})
		set(_kind "TU")
	else()
		continue()
	endif()
	file(READ "${_f}" _content)
	string(REGEX REPLACE "[^\n]" "" _newlines "${_content}")
	string(LENGTH "${_newlines}" _loc)
	if(_loc GREATER _limit)
		message(STATUS "layer-hygiene: ${_kind} exceeds ${_limit} LOC (${_loc}) in ${_rel}")
		math(EXPR violations "${violations} + 1")
	endif()
endforeach()

# 8. Zero FFmpeg, non-portable CPU flags, or game prefixes in CMake build definitions.
set(build_files "${ROOT}/CMakeLists.txt" "${ROOT}/CMakePresets.json")
file(GLOB_RECURSE cmake_files LIST_DIRECTORIES false "${ROOT}/cmake/*.cmake")
list(APPEND build_files ${cmake_files})
foreach(dir IN ITEMS engine hosts sdk games)
	if(EXISTS "${ROOT}/${dir}")
		file(GLOB_RECURSE modules LIST_DIRECTORIES false "${ROOT}/${dir}/CMakeLists.txt" "${ROOT}/${dir}/*.cmake")
		list(APPEND build_files ${modules})
	endif()
endforeach()

foreach(bf IN LISTS build_files)
	if(NOT EXISTS "${bf}")
		continue()
	endif()
	file(RELATIVE_PATH bpath "${ROOT}" "${bf}")
	if(bpath STREQUAL "cmake/CheckLayerHygiene.cmake" OR bpath STREQUAL "cmake/tests/layer_hygiene.cmake")
		continue()
	endif()
	file(READ "${bf}" braw)
	string(TOLOWER "${braw}" btext)
	string(TOLOWER "${bpath}" lower_path)
	if((lower_path MATCHES "^(engine|hosts)/"
			OR (lower_path MATCHES "^sdk/" AND NOT lower_path MATCHES "^sdk/ffi/")
			OR (lower_path MATCHES "^cmake/" AND NOT bpath STREQUAL "cmake/CheckDependencyGraph.cmake" AND NOT bpath STREQUAL "cmake/tests/dependency_graph.cmake"))
			AND (lower_path MATCHES "(openbof|bof3|bof_)" OR btext MATCHES "(openbof|bof3|bof_)"))
		message(STATUS "layer-hygiene: project prefix in build definition ${bpath}")
		math(EXPR violations "${violations} + 1")
	endif()
	if(btext MATCHES "${_ffmpeg_re}")
		message(STATUS "layer-hygiene: forbidden FFmpeg token '${CMAKE_MATCH_0}' in ${bpath}")
		math(EXPR violations "${violations} + 1")
	endif()
	if(btext MATCHES "${_non_portable_flags}")
		message(STATUS "layer-hygiene: forbidden non-portable CPU flag '${CMAKE_MATCH_0}' in ${bpath}")
		math(EXPR violations "${violations} + 1")
	endif()
	if(btext MATCHES "${_privacy_re}")
		message(STATUS "layer-hygiene: forbidden private repo or local path reference '${CMAKE_MATCH_0}' in ${bpath}")
		math(EXPR violations "${violations} + 1")
	endif()
endforeach()

if(violations GREATER 0)
	message(FATAL_ERROR "layer-hygiene: ${violations} violation(s) across ${count} files")
endif()
message(STATUS "layer-hygiene: ${count} files clean")
