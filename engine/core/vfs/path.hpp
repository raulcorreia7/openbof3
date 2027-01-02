#pragma once

#include <engine/core/strings.hpp>

#include <array>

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
[[nodiscard]] core::Expected<core::Str, PathError> NormalizePath(core::StrView path);

// Immediate lookups borrow this buffer. Long paths grow beyond inline storage without truncation.
class PathBuffer {
public:
    [[nodiscard]] core::Expected<core::StrView, PathError> Normalize(core::StrView path) &;

private:
    std::array<char, kMaxComponentSize + 1u> m_local;
    core::Str m_extended;
};

// The same rules for a directory; "" and "." name the root and a trailing separator is allowed.
[[nodiscard]] core::Expected<core::Str, PathError> NormalizeDirectory(core::StrView path);

} // namespace io
