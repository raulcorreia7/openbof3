# The shader container format is tied to bgfx. Keep these four sibling checkouts together.
# bgfx       90f126b95cfbc66479e4fd2d12db51f80955848d  BSD-2-Clause
# bx         e6256a3a2532116e845ed780945edf363c39019c  BSD-2-Clause
# bimg       8ac8ecf85671fb4923bf8e4ca53c1af38563298a  BSD-2-Clause
# bgfx.cmake a70ed301fbe8be84e34f9f19b8cc3750ccaf70f6  CC0-1.0
set(BGFX_SOURCE_ROOT "${PROJECT_SOURCE_DIR}/third_party" CACHE PATH
    "Directory containing local bgfx, bx, bimg and bgfx.cmake checkouts")

# Supply all paths to keep configuration offline. Scope upstream options to this build.
block()
    foreach(dep IN ITEMS bx bimg bgfx)
        string(TOUPPER "${dep}" name)
        set(${name}_DIR "${BGFX_SOURCE_ROOT}/${dep}")
        if(NOT EXISTS "${${name}_DIR}/include/${dep}/${dep}.h")
            message(FATAL_ERROR "Missing ${dep} under BGFX_SOURCE_ROOT=${BGFX_SOURCE_ROOT}")
        endif()
    endforeach()
    set(BX_AMALGAMATED ON)
    set(BGFX_AMALGAMATED ON)
    set(BIMG_CONFIG_DECODE_ENABLE OFF)
    set(BIMG_CONFIG_PARSE_ENABLE OFF)
    set(BGFX_BUILD_TOOLS OFF)
    set(BGFX_BUILD_EXAMPLES OFF)
    set(BGFX_BUILD_TESTS OFF)
    set(BGFX_INSTALL OFF)
    set(BGFX_CUSTOM_TARGETS OFF)
    set(BGFX_CONFIG_VIDEO OFF)
    set(CMAKE_VERIFY_INTERFACE_HEADER_SETS OFF)
    add_subdirectory("${BGFX_SOURCE_ROOT}/bgfx.cmake" "${PROJECT_BINARY_DIR}/third_party/bgfx"
                     EXCLUDE_FROM_ALL SYSTEM)
    if(UNIX AND NOT APPLE AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        foreach(dep IN ITEMS bx bimg bgfx)
            target_compile_options(${dep} PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
        endforeach()
    endif()
endblock()
