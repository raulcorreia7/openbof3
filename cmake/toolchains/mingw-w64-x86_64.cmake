# Linux-hosted MinGW-w64 x86_64 cross toolchain for Windows x64 builds.
# Uses the mingw-w64 GCC cross compiler with Ninja and statically links the
# C and C++ runtime plus winpthreads, so no MSVC or MinGW DLLs are required.

set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86_64)

set(CMAKE_C_COMPILER x86_64-w64-mingw32-gcc)
set(CMAKE_CXX_COMPILER x86_64-w64-mingw32-g++)
set(CMAKE_RC_COMPILER x86_64-w64-mingw32-windres)

set(CMAKE_FIND_ROOT_PATH /usr/x86_64-w64-mingw32)
if(DEFINED ENV{MINGW_SYSROOT} AND NOT "$ENV{MINGW_SYSROOT}" STREQUAL "")
	list(APPEND CMAKE_FIND_ROOT_PATH "$ENV{MINGW_SYSROOT}")
endif()

# Host tools stay usable; headers, libraries, and packages resolve only
# against the MinGW sysroot.
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)

# The C driver rejects the C++ runtime option under strict diagnostics.
add_link_options("$<$<LINK_LANGUAGE:CXX>:-static-libstdc++>")
set(_mingw_static_runtime
	"-static-libgcc -Wl,-Bstatic,-lwinpthread,-Bdynamic")
set(CMAKE_EXE_LINKER_FLAGS_INIT "${_mingw_static_runtime}")
set(CMAKE_SHARED_LINKER_FLAGS_INIT "${_mingw_static_runtime}")
set(CMAKE_MODULE_LINKER_FLAGS_INIT "${_mingw_static_runtime}")
unset(_mingw_static_runtime)
