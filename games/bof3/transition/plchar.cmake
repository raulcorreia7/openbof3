# PLP filenames encode the character form for each script section as a hex digit.
# Keep the disc order. Different images can export the same callback address.
function(plchar_forms target)
    if(BOF3_TRANSITION_LIVE_PORT)
        file(READ "${_bof3_decomp_resolved}/config/disc.toml" manifest)
    else()
        execute_process(COMMAND "${GIT_EXECUTABLE}" --no-replace-objects -C "${COMPAT_DECOMP_DIR}"
            cat-file blob "${revision}:config/disc.toml"
            OUTPUT_VARIABLE manifest COMMAND_ERROR_IS_FATAL ANY)
    endif()
    string(REGEX MATCHALL "BIN/PLCHAR/PLP[0-9A-F][0-9A-F][0-9A-F][.]EMI" images "${manifest}")
    if(NOT images)
        message(FATAL_ERROR "No personal-action images in the disc manifest")
    endif()
    set(rows "")
    foreach(image IN LISTS images)
        string(REGEX REPLACE ".*/PLP([0-9A-F])([0-9A-F])([0-9A-F])[.]EMI" "{0x\\1, 0x\\2, 0x\\3},\n" row "${image}")
        string(APPEND rows "${row}")
    endforeach()
    file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/plchar_forms.inc" CONTENT "${rows}")
    target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
endfunction()
