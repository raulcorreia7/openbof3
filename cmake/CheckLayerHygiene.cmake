# Static layer-hygiene & independence check for the unified OpenBOF3 tree.
# Enforces:
#   1. engine/ contains zero game, publisher, console, or retail format tokens.
#   2. SDL includes appear only in the client and GPU backends.
#   3. Portable modules cannot include OS headers or depend on higher layers.
#   4. content/retail/ includes appear only under sdk/content/ or games/bof3/legacy/.
#
#   cmake -DROOT=<checkout> -P cmake/CheckLayerHygiene.cmake

if(NOT ROOT)
	message(FATAL_ERROR "layer-hygiene: pass -DROOT=<checkout>")
endif()
get_filename_component(ROOT "${ROOT}" ABSOLUTE)

set(globs)
foreach(dir IN ITEMS engine sdk games)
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

set(forbidden_engine_names
	"bof3"
	"breath of fire"
	"capcom"
	"playstation"
	"psx"
	"psyq"
	"retail"
	"(^|[^a-z0-9])decomp([^a-z]|$)"
	"(^|[^a-z0-9])v?emi([^a-z0-9]|$)"
)
set(sdl_include "#[ \t]*include[ \t]*[<\"]sdl")
set(gpu_win_include "#[ \t]*include[ \t]*[<\"]?(sdl3?/|vulkan/|d3d12|x11/|wayland-)")
set(posix_io_include "#[ \t]*include[ \t]*[<\"]?(unistd\\.h|fcntl\\.h|dirent\\.h|sys/stat\\.h)[>\"]")
set(retail_include "#[ \t]*include[ \t]*[<\"]content/retail/")
set(include_prefix "#[ \t]*include[ \t]*[<\"]([.]+/)*")
set(host_io "(filesystem|fstream|cstdio|stdio[.]h)[>\"]")
set(no_host_io "^(engine/(foundation/(include/foundation/(base|io|archive)|src/(io|archive))|sim/(include|src)|core/include)|sdk/(abi/include|include|pack/(src|include))|games/[^/]+/(include|video/src))/")
set(platform_header "(windows|winsock2?|dlfcn|unistd|fcntl|dirent|pthread|sys/(mman|socket|stat|resource|ioctl))[.]h[>\"]")
set(portable "^(engine/(foundation/(include|src/(io|archive))|core/(include|src)|sim/(include|src)|hosts/headless)|sdk/(abi/include|include|pack/(include|src)|modding/(include|src))|games/[^/]+/(include|src|video/src))/")
set(ffmpeg_pattern "(^|[^a-z0-9])(ffmpeg|libavcodec|libavformat|libavutil|libswscale)([^a-z0-9]|$)")
set(sdk_forbidden_lore
	"breath of fire"
	"capcom"
	"psyq"
	"(^|[^a-z0-9])(ryu|nina|garr|teepo|rei|momo|peco|zenny|psx)([^a-z0-9]|$)"
)

set(violations 0)
# Test-only files belong to the owning module's tests/ tree. Check Python
# entry points separately so platform and C++ rules only scan compiled files.
foreach(dir IN ITEMS engine sdk games tools)
	file(GLOB_RECURSE python_tests LIST_DIRECTORIES false "${ROOT}/${dir}/test_*.py" "${ROOT}/${dir}/*_test.py")
	foreach(test IN LISTS python_tests)
		file(RELATIVE_PATH path "${ROOT}" "${test}")
		if(NOT path MATCHES "(^|/)tests/")
			message(STATUS "layer-hygiene: test outside tests/ in ${path}")
			math(EXPR violations "${violations} + 1")
		endif()
	endforeach()
endforeach()
foreach(file IN LISTS files)
	file(RELATIVE_PATH path "${ROOT}" "${file}")
	# Skip third_party or poison test headers
	if(path MATCHES "(^|/)tests/base/poison/")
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

	# 1. engine/ must remain 100% game-agnostic
	if(path MATCHES "^engine/")
		foreach(name IN LISTS forbidden_engine_names)
			if(text MATCHES "${name}" OR lower_path MATCHES "${name}")
				message(STATUS "layer-hygiene: forbidden game/retail token '${CMAKE_MATCH_0}' in ${path}")
				math(EXPR violations "${violations} + 1")
			endif()
		endforeach()
	endif()

	# The SDK owns the openbof3 namespace and legacy C entry points. Game
	# names do not belong in SDK contracts or in standalone conversions.
	if(path MATCHES "^(sdk/|games/sandbox/)")
		set(contract "${lower_path}\n${text}")
		if(path STREQUAL "sdk/content/tests/corpus.hpp")
			string(REPLACE "bof3_disc_dir" "" contract "${contract}")
		endif()
		if(contract MATCHES "(^|[^a-z0-9])bof3")
			message(STATUS "layer-hygiene: game-specific prefix in ${path}")
			math(EXPR violations "${violations} + 1")
		endif()
	endif()

	# 1b. sdk/include/ must remain 100% game-agnostic (zero BOF3 lore/character tokens)
	if(path MATCHES "^sdk/(abi/)?include/")
		foreach(name IN LISTS sdk_forbidden_lore)
			if(text MATCHES "${name}")
				message(STATUS "layer-hygiene: forbidden lore token '${CMAKE_MATCH_0}' in ${path}")
				math(EXPR violations "${violations} + 1")
			endif()
		endforeach()
	endif()

	# Machine and provider headers must not become host, SDK or native game dependencies.
	if(NOT path MATCHES "^games/bof3/transition/" AND
			text MATCHES "#[ \t]*include[ \t]*[<\"](console/|runtime/machine[.]h|native_slots[.]h|psyz[./]|([^>\"]*/)?transition/)")
		message(STATUS "layer-hygiene: private transition include in ${path}")
		math(EXPR violations "${violations} + 1")
	endif()

	# 2. SDL includes only under engine/client/ or engine/rhi/src/rhi_{sdl_gpu,bgfx}.cpp; zero SDL/Vulkan/DX12/X11/Wayland in core/sim/headless
	if(text MATCHES "${sdl_include}" AND NOT path MATCHES "^engine/client/(src|tests)/" AND NOT path STREQUAL "engine/rhi/src/rhi_sdl_gpu.cpp" AND NOT path STREQUAL "engine/rhi/src/rhi_bgfx.cpp")
		message(STATUS "layer-hygiene: SDL include outside engine/client/ or engine/rhi/src/rhi_{sdl_gpu,bgfx}.cpp in ${path}")
		math(EXPR violations "${violations} + 1")
	endif()
	if(path MATCHES "^engine/(core|sim|hosts/headless)/" AND text MATCHES "${gpu_win_include}")
		message(STATUS "layer-hygiene: GPU/windowing include '${CMAKE_MATCH_0}' in ${path}")
		math(EXPR violations "${violations} + 1")
	endif()

	# 3. No POSIX file I/O bypasses inside engine/core/
	if(path MATCHES "^engine/core/" AND NOT path MATCHES "^engine/core/src/(arena/)?arena_vm_")
		if(text MATCHES "${posix_io_include}")
			message(STATUS "layer-hygiene: forbidden POSIX I/O header '${CMAKE_MATCH_0}' in ${path}")
			math(EXPR violations "${violations} + 1")
		endif()
	endif()

	if(path MATCHES "${portable}" AND NOT path MATCHES "^engine/core/src/((arena|dynlib)/)?(arena_vm|dynlib)_(posix|win32)[.]cpp$"
			AND text MATCHES "${include_prefix}${platform_header}")
		message(STATUS "layer-hygiene: platform include '${CMAKE_MATCH_0}' in portable module ${path}")
		math(EXPR violations "${violations} + 1")
	endif()

	if(path MATCHES "^sdk/modding/(src/(portable/|package_host[.])|include/openbof3/modding/(validation|string_map|prototype_registry|package|package_host)[.]hpp$)")
		set(package_host FALSE)
		if(path MATCHES "/package_host[.]")
			set(package_host TRUE)
		endif()
		set(script_header "(lua|luacode|luaconf|lualib)[.]h[>\"]")
		if(text MATCHES "${include_prefix}((engine|entt|luau)/|${script_header})")
			message(STATUS "layer-hygiene: runtime dependency in package code ${path}: ${CMAKE_MATCH_0}")
			math(EXPR violations "${violations} + 1")
		endif()
		if(NOT package_host AND text MATCHES "${include_prefix}(${host_io}|foundation/(host|archive|paths)/)")
			message(STATUS "layer-hygiene: host dependency in portable mod data ${path}: ${CMAKE_MATCH_0}")
			math(EXPR violations "${violations} + 1")
		endif()
		if(NOT path MATCHES "/package[.]" AND NOT package_host AND
				text MATCHES "${include_prefix}(foundation/io/|openbof3/(sdk/|modding/package))")
			message(STATUS "layer-hygiene: package dependency in prototype data ${path}: ${CMAKE_MATCH_0}")
			math(EXPR violations "${violations} + 1")
		endif()
		string(REGEX MATCHALL "${include_prefix}openbof3/[^>\"\n]+" sdk_headers "${text}")
		foreach(header IN LISTS sdk_headers)
			if(header MATCHES "openbof3/(sdk/pack|modding/(validation|string_map|prototype_registry|package))[.]hpp$" OR
					(package_host AND header MATCHES "openbof3/modding/package_host[.]hpp$"))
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
	if(path MATCHES "^games/bof3/(include/bof3/video|video/src)/" AND
			(text MATCHES "${include_prefix}(console|game|runtime|engine|openbof3|foundation|platform|entt)/" OR
			 text MATCHES "${gpu_win_include}"))
		message(STATUS "layer-hygiene: video surface depends on runtime or platform in ${path}")
		math(EXPR violations "${violations} + 1")
	endif()
	if(path STREQUAL "engine/foundation/include/foundation/base/scalars.hpp" AND
			text MATCHES "${include_prefix}(engine|foundation|openbof3|bof3|sdk|games|content|entt)/")
		message(STATUS "layer-hygiene: scalar header depends on '${CMAKE_MATCH_0}' in ${path}")
		math(EXPR violations "${violations} + 1")
	endif()
	if(path STREQUAL "games/bof3/include/bof3/types.hpp")
		if(text MATCHES "${include_prefix}(engine|console|game|runtime|openbof3|platform|entt|sdk|content)/")
			message(STATUS "layer-hygiene: scalar vocabulary reaches higher layer '${CMAKE_MATCH_0}' in ${path}")
			math(EXPR violations "${violations} + 1")
		endif()
		string(REGEX MATCHALL "#[ \t]*include[ \t]*[<\"]([^>\"]*/)?foundation/[^>\"]*[>\"]"
			scalar_foundation_includes "${text}")
		foreach(include IN LISTS scalar_foundation_includes)
			if(NOT include MATCHES "[<\"]foundation/base/scalars[.]hpp[>\"]")
				message(STATUS "layer-hygiene: scalar vocabulary includes '${include}' in ${path}")
				math(EXPR violations "${violations} + 1")
			endif()
		endforeach()
	endif()
	if((path MATCHES "^engine/foundation/(include/foundation|src)/base/" AND text MATCHES "${include_prefix}foundation/(io|host|archive)/")
			OR (path MATCHES "^engine/foundation/(include/foundation|src)/io/" AND text MATCHES "${include_prefix}foundation/(host|archive)/")
			OR (path MATCHES "^engine/foundation/(include/foundation|src)/archive/" AND text MATCHES "${include_prefix}foundation/host/")
			OR (path MATCHES "^engine/foundation/(include|src)/" AND text MATCHES "${include_prefix}engine/")
			OR (path MATCHES "^engine/core/(include|src)/" AND text MATCHES "${include_prefix}engine/(sim|rhi|client|slang)/")
			OR (path MATCHES "^engine/sim/(include|src)/" AND text MATCHES "${include_prefix}engine/(rhi|client|slang)/")
			OR (path MATCHES "^engine/rhi/(include|src)/" AND text MATCHES "${include_prefix}engine/(sim|client|slang)/")
			OR (path MATCHES "^engine/(core|sim|rhi)/(include|src)/" AND text MATCHES "${include_prefix}foundation/(host|archive)/")
			OR (path MATCHES "^engine/" AND text MATCHES "${include_prefix}(openbof3|games|sdk|content)/"))
		message(STATUS "layer-hygiene: upward include '${CMAKE_MATCH_0}' in ${path}")
		math(EXPR violations "${violations} + 1")
	endif()

	# 4. content/retail/ isolated strictly to sdk/content/ and games/bof3/legacy/
	if(text MATCHES "${retail_include}")
		if(NOT path MATCHES "^(sdk/content/|games/bof3/legacy/)")
			message(STATUS "layer-hygiene: content/retail include outside legacy/content in ${path}")
			math(EXPR violations "${violations} + 1")
		endif()
	endif()

	# 5. Zero FFmpeg/LGPL-GPL codec linkage anywhere in engine/, sdk/, games/
	if(text MATCHES "${ffmpeg_pattern}")
		message(STATUS "layer-hygiene: forbidden FFmpeg token '${CMAKE_MATCH_0}' in ${path}")
		math(EXPR violations "${violations} + 1")
	endif()
endforeach()

# 6. Zero FFmpeg or non-portable -march/-mtune/-mavx flags in CMake build definitions
set(build_files "${ROOT}/CMakeLists.txt" "${ROOT}/CMakePresets.json")
file(GLOB_RECURSE cmake_files LIST_DIRECTORIES false "${ROOT}/cmake/*.cmake")
list(APPEND build_files ${cmake_files})
foreach(dir IN ITEMS engine sdk games)
	file(GLOB_RECURSE modules LIST_DIRECTORIES false "${ROOT}/${dir}/CMakeLists.txt" "${ROOT}/${dir}/*.cmake")
	list(APPEND build_files ${modules})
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
	if(lower_path MATCHES "^engine/" AND (lower_path MATCHES "bof3" OR btext MATCHES "bof3"))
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
