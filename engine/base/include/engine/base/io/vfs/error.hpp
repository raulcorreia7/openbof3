#pragma once

#include <engine/base/scalars.hpp>

#include <string_view>

namespace io {

enum class VfsError : core::u8 {
    InvalidPath, // the path failed normalize_path or normalize_directory
    NotFound,
    Ambiguous,  // two mounts of the same priority, or two names in one mount, claim the same path
    OutOfRange, // a read offset lies past the end of the file
    Denied,     // the mount refused access, for example a symlink leaving its root
    Corrupt,    // the mount's backing data is malformed
    TooLarge,   // the entry exceeds a mount limit
    Io,         // the backing source failed
    Unsynced,   // a write is visible, but flushing it to storage failed; it may not survive power loss
};

[[nodiscard]] constexpr std::string_view VfsErrorName(VfsError error) noexcept {
    switch (error) {
    case VfsError::InvalidPath:
        return "invalid path";
    case VfsError::NotFound:
        return "not found";
    case VfsError::Ambiguous:
        return "ambiguous";
    case VfsError::OutOfRange:
        return "out of range";
    case VfsError::Denied:
        return "denied";
    case VfsError::Corrupt:
        return "corrupt";
    case VfsError::TooLarge:
        return "too large";
    case VfsError::Io:
        return "io error";
    case VfsError::Unsynced:
        return "unsynced";
    }
    return "unknown";
}

} // namespace io
