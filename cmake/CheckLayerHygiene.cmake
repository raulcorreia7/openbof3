# Static layer-hygiene, directory-depth, and independence check for the unified OpenBOF3 tree.
# Enforces:
#   1. engine/ contains zero game, publisher, console, or retail format tokens.
#   2. SDL includes appear only in the client, platform host, and GPU backends.
#   3. Portable modules cannot include OS headers or depend on higher layers.
#   4. bof3/retail/ includes appear only under games/bof3/retail/, games/bof3/importer/, or sdk/ffi/.
#   5. Zero /include/(engine|openbof|bof3|content)/ stutter paths and zero directories > depth 4
#      (exempting packs/ and tests/fixtures/ subtrees).
#
#   cmake -DROOT=<checkout> -P cmake/CheckLayerHygiene.cmake

if(NOT ROOT)
	message(FATAL_ERROR "layer-hygiene: pass -DROOT=<checkout>")
endif()
get_filename_component(ROOT "${ROOT}" ABSOLUTE)

set(globs)
foreach(dir IN ITEMS engine hosts sdk games)
	if(EXISTS "${ROOT}/${dir}")
		foreach(ext IN ITEMS c cc cpp cxx h hh hpp hxx inl inc ixx cppm c.in cpp.in h.in hpp.in)
			list(APPEND globs "${ROOT}/${dir}/*.${ext}")
		endforeach()
	endif()
endforeach()
file(GLOB_RECURSE files LIST_DIRECTORIES false ${globs})
list(LENGTH files count)
if(count EQUAL 0)
	message(FATAL_ERROR "layer-hygiene: no sources found under ${ROOT}")
endif()

set(glm_include "#[ \t]*include[ \t]*[<\"]glm/")
set(container_math_include "#[ \t]*include[ \t]*[<\"](engine/core/math([.]hpp|/)|math[.]hpp)")
set(forbidden_engine_names
	"bof3"
	"openbof3"
	"breath of fire"
	"capcom"
	"playstation"
	"psx"
	"psyq"
	"retail"
	"(^|[^a-z0-9])(ryu|nina|garr|teepo|rei|momo|peco|zenny)([^a-z0-9]|$)"
	"(^|[^a-z0-9])decomp([^a-z]|$)"
	"(^|[^a-z0-9])v?emi([^a-z0-9]|$)"
)
set(sdl_include "#[ \t]*include[ \t]*[<\"]sdl")
set(gpu_win_include "#[ \t]*include[ \t]*[<\"]?(sdl3?/|vulkan/|d3d12|x11/|wayland-)")
set(posix_io_include "#[ \t]*include[ \t]*[<\"]?(unistd\\.h|fcntl\\.h|dirent\\.h|sys/stat\\.h)[>\"]")
set(retail_include "#[ \t]*include[ \t]*[<\"]?(bof3/)?(content/)?retail/")
set(include_prefix "#[ \t]*include[ \t]*[<\"]([.]+/)*")
set(systems_forbidden_include "${include_prefix}(games/bof3/(data|importer)|bof3/importer)/")
set(host_io "(filesystem|fstream|cstdio|stdio[.]h)[>\"]")
set(no_host_io "^(engine/(core/(bytes|checked|hash|record|scalars|strings|types)[.]hpp$|core/(io|vfs|save|raii)/|sim/([^/]+[.]hpp$|(world|physics|module|script|snapshot)/|[^/]+[.]cpp$)|modding/pack/)|sdk/abi/|games/[^/]+/[^/]+[.]hpp$)")
set(platform_header "(windows|winsock2?|dlfcn|unistd|fcntl|dirent|pthread|sys/(mman|socket|stat|resource|ioctl))[.]h[>\"]")
set(portable "^(engine/(core/(io/|vfs/|save/|raii/|math/|memory/|format/|json/|toml/|image/|gltf/|video/|markdown/|zstd/|jobs/|log/|random/|[^/]+[.](hpp|cpp)$)|sim/([^/]+[.](hpp|cpp)$|(world|physics|module|script|snapshot)/)|modding/(pack/|data/|package/|host/|runtime/|[^/]+[.](hpp|cpp)$))|hosts/headless/|sdk/abi/|games/[^/]+/(src/|domain/|systems/|battle/|[^/]+[.]hpp$))")
set(ffmpeg_pattern "(^|[^a-z0-9])(ffmpeg|libavcodec|libavformat|libavutil|libswscale)([^a-z0-9]|$)")
set(sdk_forbidden_lore
	"breath of fire"
	"capcom"
	"psyq"
	"(^|[^a-z0-9])(ryu|nina|garr|teepo|rei|momo|peco|zenny|psx)([^a-z0-9]|$)"
)

set(violations 0)

# 0. Directory depth <= 4 (exempting packs/ and tests/fixtures/ subtrees) and zero stutter include dirs.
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
		if(rel_dir MATCHES "(^|/)packs(/|$)" OR rel_dir MATCHES "(^|/)tests/fixtures(/|$)")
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

# Test-only files belong to the owning module's tests/ tree. Check Python
# entry points separately so platform and C++ rules only scan compiled files.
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

foreach(file IN LISTS files)
	file(RELATIVE_PATH path "${ROOT}" "${file}")
	# Skip third_party or poison test headers
	if(path MATCHES "(^|/)tests/fixtures/poison/")
		continue()
	endif()

	file(READ "${file}" raw_text)
	string(TOLOWER "${path}" lower_path)
	string(TOLOWER "${raw_text}" text)

	if(NOT path MATCHES "(^|/)tests/")
		if(path MATCHES "(^|/)(test_[^/]+|[^/]+_tests?|[^/]+_fixture)[.]" OR
				text MATCHES "${include_prefix}(doctest/|([^>\"]+/)?tests/)" OR
				raw_text MATCHES "(^|\n)[ \t]*TEST_CASE(_TEMPLATE)?[ \t]*[(]")
			message(STATUS "layer-hygiene: test dependency or test outside tests/ in ${path}")
			math(EXPR violations "${violations} + 1")
		endif()
	endif()

	# 1. engine/ must remain 100% game-agnostic; GLM is encapsulated strictly in engine/core/math/
	if(path MATCHES "^engine/")
		if(NOT path MATCHES "^engine/core/math/" AND text MATCHES "${glm_include}")
			message(STATUS "layer-hygiene: forbidden GLM include outside engine/core/math/ in ${path}")
			math(EXPR violations "${violations} + 1")
		endif()
		foreach(name IN LISTS forbidden_engine_names)
			if(text MATCHES "${name}" OR lower_path MATCHES "${name}")
				message(STATUS "layer-hygiene: forbidden game/retail token '${CMAKE_MATCH_0}' in ${path}")
				math(EXPR violations "${violations} + 1")
			endif()
		endforeach()
	endif()

	if(path MATCHES "^engine/core/memory/" AND text MATCHES "${container_math_include}")
		message(STATUS "layer-hygiene: forbidden math include in container/memory header ${path}")
		math(EXPR violations "${violations} + 1")
	endif()

	# The SDK owns the openbof namespace and C11 module entry points. Game
	# names do not belong in game-agnostic SDK contracts or in standalone conversions.
	if(path MATCHES "^sdk/(abi|content)/" OR path MATCHES "^sdk/ffi/(ffi|editor_host)[.]h$")
		set(contract "${lower_path}\n${text}")
		if(contract MATCHES "(^|[^a-z0-9])bof3")
			message(STATUS "layer-hygiene: game-specific prefix in ${path}")
			math(EXPR violations "${violations} + 1")
		endif()
	endif()

	# 1b. sdk/abi/, sdk/content/, and sdk/ffi/ must remain 100% game-agnostic (zero BOF3 lore/character tokens)
	if(path MATCHES "^sdk/(abi|content|ffi)/")
		foreach(name IN LISTS sdk_forbidden_lore)
			if(text MATCHES "${name}")
				message(STATUS "layer-hygiene: forbidden lore token '${CMAKE_MATCH_0}' in ${path}")
				math(EXPR violations "${violations} + 1")
			endif()
		endforeach()
	endif()

	# Machine and provider headers must not become host, SDK or native game dependencies.
	if(text MATCHES "#[ \t]*include[ \t]*[<\"](console/|runtime/machine[.]h|native_slots[.]h|psyz[./]|([^>\"]*/)?transition/)")
		message(STATUS "layer-hygiene: private transition include in ${path}")
		math(EXPR violations "${violations} + 1")
	endif()

	# 2. SDL includes only under engine/client/, engine/platform/, or engine/rhi/sdl_gpu/; zero SDL/Vulkan/DX12/X11/Wayland in core/sim/headless
	if(text MATCHES "${sdl_include}" AND NOT path MATCHES "^engine/client/(render|audio|ui|dev|editor|fx|tests)/"
			AND NOT path MATCHES "^engine/platform/(sdl/)?[^/]+[.]cpp$"
			AND NOT path MATCHES "^engine/rhi/sdl_gpu/")
		message(STATUS "layer-hygiene: SDL include outside engine/client/, engine/platform/, or engine/rhi/sdl_gpu/ in ${path}")
		math(EXPR violations "${violations} + 1")
	endif()
	if((path MATCHES "^engine/(core|sim)/" OR path MATCHES "^hosts/headless/") AND text MATCHES "${gpu_win_include}")
		message(STATUS "layer-hygiene: GPU/windowing include '${CMAKE_MATCH_0}' in ${path}")
		math(EXPR violations "${violations} + 1")
	endif()

	# 3. No POSIX file I/O bypasses inside engine/core/ (outside fs/, iso/, platform/, tests/, and arena_vm_*)
	if(path MATCHES "^engine/core/" AND NOT path MATCHES "^engine/core/(fs/|iso/|platform/|tests/|memory/arena_vm_|dynlib_)")
		if(text MATCHES "${posix_io_include}")
			message(STATUS "layer-hygiene: forbidden POSIX I/O header '${CMAKE_MATCH_0}' in ${path}")
			math(EXPR violations "${violations} + 1")
		endif()
	endif()

	if(path MATCHES "${portable}" AND NOT path MATCHES "^engine/core/(fs/|iso/|platform/|memory/arena_vm_(posix|win32)[.]cpp$|dynlib_(posix|win32)[.]cpp$)"
			AND text MATCHES "${include_prefix}${platform_header}")
		message(STATUS "layer-hygiene: platform include '${CMAKE_MATCH_0}' in portable module ${path}")
		math(EXPR violations "${violations} + 1")
	endif()

	if(path MATCHES "^engine/modding/(data|package|host)/")
		set(package_host FALSE)
		if(path MATCHES "/package_host[.]")
			set(package_host TRUE)
		endif()
		set(script_header "(lua|luacode|luaconf|lualib)[.]h[>\"]")
		if(text MATCHES "${include_prefix}((engine/(sim|rhi|client)|hosts|entt|luau)/|${script_header})")
			message(STATUS "layer-hygiene: runtime dependency in package code ${path}: ${CMAKE_MATCH_0}")
			math(EXPR violations "${violations} + 1")
		endif()
		if(NOT package_host AND text MATCHES "${include_prefix}(${host_io}|engine/core/(platform/|io/zip_mount[.]hpp|utf8[.]hpp))")
			message(STATUS "layer-hygiene: host dependency in portable mod data ${path}: ${CMAKE_MATCH_0}")
			math(EXPR violations "${violations} + 1")
		endif()
		if(NOT path MATCHES "/package[.]" AND NOT package_host AND
				text MATCHES "${include_prefix}(engine/core/io/|openbof/(sdk/|modding/package))")
			message(STATUS "layer-hygiene: package dependency in prototype data ${path}: ${CMAKE_MATCH_0}")
			math(EXPR violations "${violations} + 1")
		endif()
		string(REGEX MATCHALL "${include_prefix}openbof/[^>\"\n]+" sdk_headers "${text}")
		foreach(header IN LISTS sdk_headers)
			if(header MATCHES "openbof/(sdk/pack|modding/(validation|string_map|prototype_registry|package))[.]hpp$" OR
					(package_host AND header MATCHES "openbof/modding/package_host[.]hpp$"))
				continue()
			endif()
			message(STATUS "layer-hygiene: runtime SDK dependency in package code ${path}: ${header}")
			math(EXPR violations "${violations} + 1")
		endforeach()
	endif()

	if(path MATCHES "${no_host_io}" AND text MATCHES "${include_prefix}${host_io}")
		message(STATUS "layer-hygiene: direct host file I/O in ${path}")
		math(EXPR violations "${violations} + 1")
	endif()
	if(path STREQUAL "engine/core/scalars.hpp" AND
			text MATCHES "${include_prefix}(engine|openbof3?|bof3|sdk|games|content|entt)/")
		message(STATUS "layer-hygiene: scalar header depends on '${CMAKE_MATCH_0}' in ${path}")
		math(EXPR violations "${violations} + 1")
	endif()
	if(path STREQUAL "games/bof3/types.hpp")
		if(text MATCHES "${include_prefix}(console|game|runtime|openbof3?|platform|entt|sdk|content)/")
			message(STATUS "layer-hygiene: scalar vocabulary reaches higher layer '${CMAKE_MATCH_0}' in ${path}")
			math(EXPR violations "${violations} + 1")
		endif()
		string(REGEX MATCHALL "#[ \t]*include[ \t]*[<\"]([^>\"]*/)?engine/[^>\"]*[>\"]"
			scalar_engine_includes "${text}")
		foreach(include IN LISTS scalar_engine_includes)
			if(NOT include MATCHES "[<\"]engine/core/scalars[.]hpp[>\"]")
				message(STATUS "layer-hygiene: scalar vocabulary includes '${include}' in ${path}")
				math(EXPR violations "${violations} + 1")
			endif()
		endforeach()
	endif()
	if((path MATCHES "^engine/core/io/" AND NOT path MATCHES "^engine/core/io/zip_" AND text MATCHES "${include_prefix}engine/core/(platform/|io/zip_mount[.]hpp)")
			OR (path MATCHES "^engine/core/io/zip_" AND text MATCHES "${include_prefix}engine/core/platform/")
			OR (path MATCHES "^engine/core/" AND NOT path MATCHES "^engine/core/tests/" AND text MATCHES "${include_prefix}engine/(sim|rhi|client)/")
			OR (path MATCHES "^engine/sim/" AND NOT path MATCHES "^engine/sim/tests/" AND text MATCHES "${include_prefix}engine/(rhi|client)/")
			OR (path MATCHES "^engine/rhi/" AND NOT path MATCHES "^engine/rhi/tests/" AND text MATCHES "${include_prefix}engine/(sim|client)/")
			OR (path MATCHES "^engine/(sim|rhi)/" AND NOT path MATCHES "/tests/" AND text MATCHES "${include_prefix}engine/core/(platform/|io/zip_mount[.]hpp)")
			OR (path MATCHES "^engine/(core|sim|rhi|platform|client)/" AND text MATCHES "${include_prefix}(openbof3?|games|sdk|content)/")
			OR (path MATCHES "^engine/modding/" AND text MATCHES "${include_prefix}(openbof3|games|sdk|content)/"))
		message(STATUS "layer-hygiene: upward include '${CMAKE_MATCH_0}' in ${path}")
		math(EXPR violations "${violations} + 1")
	endif()

	# 4. bof3/retail/ isolated strictly to games/bof3/retail/, games/bof3/importer/, and sdk/ffi/
	if(text MATCHES "${retail_include}")
		if(text MATCHES "#[ \t]*include[ \t]*[<\"]content/retail/" OR
				NOT path MATCHES "^(games/bof3/(retail|importer)/|sdk/ffi/)")
			message(STATUS "layer-hygiene: retail content include outside games/bof3/retail, importer, or sdk/ffi in ${path}")
			math(EXPR violations "${violations} + 1")
		endif()
	endif()

	# 4b. Tier 4: games/bof3/systems/ must not include games/bof3/data/, games/bof3/importer/, or bof3/importer/.
	if(path MATCHES "^games/bof3/(src/)?systems/" AND text MATCHES "${systems_forbidden_include}")
		message(STATUS "layer-hygiene: forbidden data/importer include '${CMAKE_MATCH_0}' in ${path}")
		math(EXPR violations "${violations} + 1")
	endif()

	# 5. Zero FFmpeg/LGPL-GPL codec linkage anywhere in engine/, hosts/, sdk/, games/
	if(text MATCHES "${ffmpeg_pattern}")
		message(STATUS "layer-hygiene: forbidden FFmpeg token '${CMAKE_MATCH_0}' in ${path}")
		math(EXPR violations "${violations} + 1")
	endif()

	# 5a. Namespace hygiene: zero global `namespace detail/math/anim/story {` and zero legacy `bof3::*` namespaces
	if(NOT path MATCHES "(^|/)tests/")
		if(raw_text MATCHES "(^|\n)namespace[ \t]+(detail|math|anim|story)[ \t]*\\{")
			message(STATUS "layer-hygiene: forbidden global namespace '${CMAKE_MATCH_2}' in ${path}")
			math(EXPR violations "${violations} + 1")
		endif()
		if(raw_text MATCHES "(^|\n)namespace[ \t]+bof3::(retail|importer|overlays|shell|media|domain|minigames|worldmap)([ \t]*\\{|::)")
			message(STATUS "layer-hygiene: forbidden legacy namespace 'bof3::${CMAKE_MATCH_2}' in ${path}")
			math(EXPR violations "${violations} + 1")
		endif()
	endif()

	# 5b. Header hygiene: zero `using namespace` in .hpp/.h, zero umbrella includes in internal headers, and <= 15 #includes in non-umbrella headers
	if(path MATCHES "[.](hpp|h)$" AND NOT path MATCHES "(^|/)tests/")
		if(raw_text MATCHES "(^|\n)[ \t]*using[ \t]+namespace[ \t]+")
			message(STATUS "layer-hygiene: forbidden 'using namespace' in header ${path}")
			math(EXPR violations "${violations} + 1")
		endif()
		if(NOT path STREQUAL "engine/core/core.hpp"
				AND text MATCHES "#[ \t]*include[ \t]*[<\"]engine/(core/(base|core)|sim/sim|client/client)[.]hpp[>\"]")
			message(STATUS "layer-hygiene: umbrella include '${CMAKE_MATCH_0}' in header ${path}")
			math(EXPR violations "${violations} + 1")
		endif()
		get_filename_component(hdr_name "${path}" NAME)
		set(is_umbrella FALSE)
		if(hdr_name MATCHES "^(base|core|sim|client|platform|modding|rhi|raii|format|math|vfs)[.]hpp$"
				OR hdr_name MATCHES "_internal[.]hpp$"
				OR hdr_name STREQUAL "internal.hpp")
			set(is_umbrella TRUE)
		endif()
		if(NOT is_umbrella)
			string(REGEX MATCHALL "(^|\n)[ \t]*#[ \t]*include[ \t]*[<\"]" hdr_includes "${raw_text}")
			list(LENGTH hdr_includes hdr_inc_count)
			if(hdr_inc_count GREATER 15)
				message(STATUS "layer-hygiene: header exceeds 15 #includes (${hdr_inc_count}) in ${path}")
				math(EXPR violations "${violations} + 1")
			endif()
		endif()
	endif()
endforeach()

# 6. Zero FFmpeg or non-portable -march/-mtune/-mavx flags in CMake build definitions
set(build_files "${ROOT}/CMakeLists.txt" "${ROOT}/CMakePresets.json")
file(GLOB_RECURSE cmake_files LIST_DIRECTORIES false "${ROOT}/cmake/*.cmake")
list(APPEND build_files ${cmake_files})
foreach(dir IN ITEMS engine hosts sdk games)
	if(EXISTS "${ROOT}/${dir}")
		file(GLOB_RECURSE modules LIST_DIRECTORIES false "${ROOT}/${dir}/CMakeLists.txt" "${ROOT}/${dir}/*.cmake")
		list(APPEND build_files ${modules})
	endif()
endforeach()

set(non_portable_flags "(^|[ \t\"'])-(march|mtune|mavx|mavx2|mavx512)")
foreach(bf IN LISTS build_files)
	if(NOT EXISTS "${bf}")
		continue()
	endif()
	file(RELATIVE_PATH bpath "${ROOT}" "${bf}")
	if(bpath STREQUAL "cmake/CheckLayerHygiene.cmake")
		continue()
	endif()
	file(READ "${bf}" braw)
	string(TOLOWER "${braw}" btext)
	string(TOLOWER "${bpath}" lower_path)
	if(lower_path MATCHES "^engine/" AND NOT lower_path STREQUAL "engine/modding/cmakelists.txt"
			AND (lower_path MATCHES "(open)?bof3" OR btext MATCHES "(open)?bof3"))
		message(STATUS "layer-hygiene: project prefix in engine build definition ${bpath}")
		math(EXPR violations "${violations} + 1")
	endif()
	if(btext MATCHES "${ffmpeg_pattern}")
		message(STATUS "layer-hygiene: forbidden FFmpeg token '${CMAKE_MATCH_0}' in ${bpath}")
		math(EXPR violations "${violations} + 1")
	endif()
	if(btext MATCHES "${non_portable_flags}")
		message(STATUS "layer-hygiene: forbidden non-portable CPU flag '${CMAKE_MATCH_0}' in ${bpath}")
		math(EXPR violations "${violations} + 1")
	endif()
endforeach()

if(violations GREATER 0)
	message(FATAL_ERROR "layer-hygiene: ${violations} violation(s) across ${count} files")
endif()
message(STATUS "layer-hygiene: ${count} files clean")
