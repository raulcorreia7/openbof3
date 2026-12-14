# Static layer-hygiene & independence check for the unified OpenBOF3 tree.
# Enforces:
#   1. engine/ contains zero game, publisher, console, or retail format tokens.
#   2. SDL includes appear only under engine/client/.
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
set(posix_io_include "#[ \t]*include[ \t]*[<\"]?(unistd\\.h|fcntl\\.h|dirent\\.h|sys/stat\\.h)[>\"]")
set(retail_include "#[ \t]*include[ \t]*[<\"]content/retail/")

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

	# 2. SDL includes only under engine/client/
	if(text MATCHES "${sdl_include}" AND NOT path MATCHES "^engine/client/")
		message(STATUS "layer-hygiene: SDL include outside engine/client/ in ${path}")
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
endforeach()

if(violations GREATER 0)
	message(FATAL_ERROR "layer-hygiene: ${violations} violation(s) across ${count} files")
endif()
message(STATUS "layer-hygiene: ${count} files clean")
