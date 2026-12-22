# The C++ adapter and its comparison use the same pinned bytecode vocabulary.
# Provider structs, functions and includes remain private to the C projection.
function(actor_commands)
    set(commands "")
    foreach(header script/script ops/ops)
        if(BOF3_TRANSITION_LIVE_PORT)
            file(READ "${_bof3_decomp_resolved}/src/engine/actor/${header}.h" source)
        else()
            execute_process(COMMAND "${GIT_EXECUTABLE}" --no-replace-objects -C "${COMPAT_DECOMP_DIR}"
                cat-file blob "${revision}:src/engine/actor/${header}.h"
                OUTPUT_VARIABLE source COMMAND_ERROR_IS_FATAL ANY)
        endif()
        string(FIND "${source}" "typedef enum ActorScript" start)
        string(FIND "${source}" "/* func_" end)
        if(start LESS 0 OR end LESS_EQUAL start)
            message(FATAL_ERROR "Missing actor commands in ${header}")
        endif()
        math(EXPR length "${end} - ${start}")
        string(SUBSTRING "${source}" ${start} ${length} block)
        string(APPEND commands "${block}")
    endforeach()
    file(CONFIGURE OUTPUT actor_commands.h CONTENT "@commands@" @ONLY)
endfunction()
actor_commands()
