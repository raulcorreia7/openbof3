#pragma once

#include <foundation/base/scalars.hpp>

#include <string_view>

namespace foundation::io {

enum class vfs_error : scalars::u8 {
    invalid_path, // the path failed normalize_path or normalize_directory
    not_found,
    ambiguous,    // two mounts of the same priority, or two names in one mount, claim the same path
    out_of_range, // a read offset lies past the end of the file
    denied,       // the mount refused access, for example a symlink leaving its root
    corrupt,      // the mount's backing data is malformed
    too_large,    // the entry exceeds a mount limit
    io,           // the backing source failed
    unsynced,     // a write is visible, but flushing it to storage failed; it may not survive power loss
};

[[nodiscard]] constexpr std::string_view vfs_error_name(vfs_error error) noexcept {
    switch (error) {
    case vfs_error::invalid_path:
        return "invalid path";
    case vfs_error::not_found:
        return "not found";
    case vfs_error::ambiguous:
        return "ambiguous";
    case vfs_error::out_of_range:
        return "out of range";
    case vfs_error::denied:
        return "denied";
    case vfs_error::corrupt:
        return "corrupt";
    case vfs_error::too_large:
        return "too large";
    case vfs_error::io:
        return "io error";
    case vfs_error::unsynced:
        return "unsynced";
    }
    return "unknown";
}

} // namespace foundation::io
