# Cargo may distribute transitive dependencies across per-package build directories.
file(GLOB_RECURSE artifacts "${oracle_dir}/debug/*.rlib" "${oracle_dir}/debug/*.so")
list(TRANSFORM artifacts REPLACE "/[^/]+$" "")
list(REMOVE_DUPLICATES artifacts)
list(TRANSFORM artifacts PREPEND "-Ldependency=")
foreach(package IN LISTS packages)
    string(REPLACE "-" "_" crate "${package}")
    list(APPEND crates --extern "${crate}=${oracle_dir}/debug/lib${crate}.rlib")
endforeach()
execute_process(
    COMMAND rustc --edition 2024 -D warnings --crate-type staticlib
        "${CMAKE_CURRENT_LIST_DIR}/${source}.rs" ${artifacts} ${crates}
        -o "${oracle_dir}/entries.a"
    COMMAND_ERROR_IS_FATAL ANY)
