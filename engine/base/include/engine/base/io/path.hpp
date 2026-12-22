#pragma once

#include <engine/base/scalars.hpp>

#include <cstddef>
#include <cstdint>
#include <expected>
#include <string>
#include <string_view>

namespace io {

enum class PathError : core::u8 {
    Empty,            // no file name
    Absolute,         // starts at a root or drive
    Traversal,        // contains a ".." component
    InvalidCharacter, // control byte, ':' or a ';' that is not an ISO version suffix
    TooLong,          // longer than max_path_size, or a component longer than max_component_size
};

inline constexpr core::usize kMaxPathSize = 4096;
inline constexpr core::usize kMaxComponentSize = 255;

// Canonical key for a file in the virtual namespace: '/' separators, no empty or "." components,
// ASCII lowercase, and no ISO 9660 version suffix (";1") or the bare '.' left before it.
// "Data\\BIN//Field.DAT;1" and "data/bin/field.dat" name the same file.
[[nodiscard]] std::expected<std::string, PathError> NormalizePath(std::string_view path);

// The same rules for a directory; "" and "." name the root and a trailing separator is allowed.
[[nodiscard]] std::expected<std::string, PathError> NormalizeDirectory(std::string_view path);

} // namespace io
