# Portable Emscripten toolchain auto-discovery for Linux, macOS, and Windows.
# Resolves EMSDK -> emcc on PATH (realpath) -> Homebrew -> /usr/lib/emscripten.

set(_em_candidates)

if(DEFINED ENV{EMSDK} AND NOT "$ENV{EMSDK}" STREQUAL "")
	list(APPEND _em_candidates
		"$ENV{EMSDK}/upstream/emscripten"
		"$ENV{EMSDK}"
	)
endif()

find_program(_emcc_bin NAMES emcc emcc.bat emcc.py)
if(_emcc_bin)
	file(REAL_PATH "${_emcc_bin}" _emcc_real)
	get_filename_component(_emcc_dir "${_emcc_real}" DIRECTORY)
	list(APPEND _em_candidates "${_emcc_dir}")
endif()

list(APPEND _em_candidates
	"/opt/homebrew/opt/emscripten/libexec"
	"/usr/local/opt/emscripten/libexec"
	"/usr/lib/emscripten"
	"/usr/share/emscripten"
)

set(_em_toolchain "")
foreach(_dir IN LISTS _em_candidates)
	if(EXISTS "${_dir}/cmake/Modules/Platform/Emscripten.cmake")
		set(_em_toolchain "${_dir}/cmake/Modules/Platform/Emscripten.cmake")
		break()
	endif()
endforeach()

if(NOT _em_toolchain)
	message(FATAL_ERROR
		"EmscriptenToolchain: unable to locate Emscripten.cmake. "
		"Activate EMSDK (set EMSDK) or add emcc to PATH.")
endif()

include("${_em_toolchain}")
