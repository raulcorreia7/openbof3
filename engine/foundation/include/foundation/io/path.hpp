#pragma once

#include <foundation/base/scalars.hpp>

#include <cstddef>
#include <cstdint>
#include <expected>
#include <string>
#include <string_view>

namespace foundation::io {

enum class path_error : scalars::u8 {
    empty,             // no file name
    absolute,          // starts at a root or drive
    traversal,         // contains a ".." component
    invalid_character, // control byte, ':' or a ';' that is not an ISO version suffix
    too_long,          // longer than max_path_size, or a component longer than max_component_size
};

inline constexpr scalars::usize max_path_size = 4096;
inline constexpr scalars::usize max_component_size = 255;

// Canonical key for a file in the virtual namespace: '/' separators, no empty or "." components,
// ASCII lowercase, and no ISO 9660 version suffix (";1") or the bare '.' left before it.
// "Data\\BIN//Field.DAT;1" and "data/bin/field.dat" name the same file.
[[nodiscard]] std::expected<std::string, path_error> normalize_path(std::string_view path);

// The same rules for a directory; "" and "." name the root and a trailing separator is allowed.
[[nodiscard]] std::expected<std::string, path_error> normalize_directory(std::string_view path);

} // namespace foundation::io
