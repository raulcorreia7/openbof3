# Static layer-hygiene & independence check for the unified OpenBOF3 tree.
# Enforces:
#   1. engine/ contains zero game, publisher, console, or retail format tokens.
#   2. SDL includes appear only in the client and GPU backends.
#   3. POSIX file/socket headers are forbidden in engine/core/ except arena_vm_*.cpp.
#   4. content/retail/ includes appear only under sdk/content/retail/, games/bof3/legacy/, or sdk/cook/.
#
#   cmake -DROOT=<checkout> -P cmake/CheckLayerHygiene.cmake

if(NOT ROOT)
	message(FATAL_ERROR "layer-hygiene: pass -DROOT=<checkout>")
endif()
get_filename_component(ROOT "${ROOT}" ABSOLUTE)

set(globs)
foreach(dir IN ITEMS engine sdk games)
	if(EXISTS "${ROOT}/${dir}")
		foreach(ext IN ITEMS c cc cpp cxx h hh hpp inl)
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
set(ffmpeg_pattern "(^|[^a-z0-9])(ffmpeg|libavcodec|libavformat|libavutil|libswscale)([^a-z0-9]|$)")
set(sdk_forbidden_lore
	"breath of fire"
	"capcom"
	"psyq"
	"(^|[^a-z0-9])(ryu|nina|garr|teepo|rei|momo|peco|zenny|psx)([^a-z0-9]|$)"
)

set(violations 0)
foreach(file IN LISTS files)
	file(RELATIVE_PATH path "${ROOT}" "${file}")
	# Skip third_party or poison test headers
	if(path MATCHES "(^|/)tests/base/poison/")
		continue()
	endif()

	file(READ "${file}" raw_text)
	string(TOLOWER "${raw_text}" text)

	# 1. engine/ must remain 100% game-agnostic
	if(path MATCHES "^engine/")
		foreach(name IN LISTS forbidden_engine_names)
			if(text MATCHES "${name}")
				message(STATUS "layer-hygiene: forbidden game/retail token '${CMAKE_MATCH_0}' in ${path}")
				math(EXPR violations "${violations} + 1")
			endif()
		endforeach()
	endif()

	# 1b. sdk/include/ must remain 100% game-agnostic (zero BOF3 lore/character tokens)
	if(path MATCHES "^sdk/include/")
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
	if(text MATCHES "${sdl_include}" AND NOT path MATCHES "^engine/client/" AND NOT path STREQUAL "engine/rhi/src/rhi_sdl_gpu.cpp" AND NOT path STREQUAL "engine/rhi/src/rhi_bgfx.cpp")
		message(STATUS "layer-hygiene: SDL include outside engine/client/ or engine/rhi/src/rhi_{sdl_gpu,bgfx}.cpp in ${path}")
		math(EXPR violations "${violations} + 1")
	endif()
	if(path MATCHES "^engine/(core|sim|hosts/headless)/" AND text MATCHES "${gpu_win_include}")
		message(STATUS "layer-hygiene: GPU/windowing include '${CMAKE_MATCH_0}' in ${path}")
		math(EXPR violations "${violations} + 1")
	endif()

	# 3. No POSIX file I/O bypasses inside engine/core/
	if(path MATCHES "^engine/core/" AND NOT path MATCHES "^engine/core/src/arena_vm_")
		if(text MATCHES "${posix_io_include}")
			message(STATUS "layer-hygiene: forbidden POSIX I/O header '${CMAKE_MATCH_0}' in ${path}")
			math(EXPR violations "${violations} + 1")
		endif()
	endif()

	# 4. content/retail/ isolated strictly to sdk/content/retail/, sdk/content/src/localization/, sdk/content/tests/, games/bof3/legacy/, sdk/cook/
	if(text MATCHES "${retail_include}")
		if(NOT path MATCHES "^(sdk/content/|games/bof3/legacy/|sdk/cook/)")
			message(STATUS "layer-hygiene: content/retail include outside legacy/cook in ${path}")
			math(EXPR violations "${violations} + 1")
		endif()
	endif()

	# 5. Zero FFmpeg/LGPL-GPL codec linkage anywhere in engine/, sdk/, games/
	if(text MATCHES "${ffmpeg_pattern}")
		message(STATUS "layer-hygiene: forbidden FFmpeg token '${CMAKE_MATCH_0}' in ${path}")
		math(EXPR violations "${violations} + 1")
	endif()
endforeach()

# 6. Zero FFmpeg or non-portable -march/-mtune/-mavx flags in CMake & docs
set(build_and_doc_files "${ROOT}/CMakeLists.txt" "${ROOT}/CMakePresets.json")
file(GLOB_RECURSE cmake_files LIST_DIRECTORIES false "${ROOT}/cmake/*.cmake")
file(GLOB_RECURSE doc_files LIST_DIRECTORIES false "${ROOT}/docs/*.md")
list(APPEND build_and_doc_files ${cmake_files} ${doc_files})

set(non_portable_flags "(^|[ \t\"'])-(march|mtune|mavx|mavx2|mavx512)")
foreach(bf IN LISTS build_and_doc_files)
	if(NOT EXISTS "${bf}")
		continue()
	endif()
	file(RELATIVE_PATH bpath "${ROOT}" "${bf}")
	if(bpath STREQUAL "cmake/CheckLayerHygiene.cmake" OR bpath STREQUAL "docs/REWRITE_LEAVES.md")
		continue()
	endif()
	file(READ "${bf}" braw)
	string(TOLOWER "${braw}" btext)
	if(bpath MATCHES "^(CMakeLists\\.txt|CMakePresets\\.json|cmake/)" AND btext MATCHES "${ffmpeg_pattern}")
		message(STATUS "layer-hygiene: forbidden FFmpeg token '${CMAKE_MATCH_0}' in ${bpath}")
		math(EXPR violations "${violations} + 1")
	endif()
	if(bpath MATCHES "^(CMakeLists\\.txt|CMakePresets\\.json|cmake/)" AND btext MATCHES "${non_portable_flags}")
		message(STATUS "layer-hygiene: forbidden non-portable CPU flag '${CMAKE_MATCH_0}' in ${bpath}")
		math(EXPR violations "${violations} + 1")
	endif()
endforeach()

if(violations GREATER 0)
	message(FATAL_ERROR "layer-hygiene: ${violations} violation(s) across ${count} files")
endif()
message(STATUS "layer-hygiene: ${count} files clean")
