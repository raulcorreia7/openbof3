#pragma once

#include <foundation/base/scalars.hpp>
#include <foundation/io/vfs.hpp>

#include <cstddef>
#include <expected>
#include <filesystem>
#include <memory>

namespace foundation::host {

struct directory_limits {
    scalars::usize max_files = 65536;
    scalars::usize max_depth = 32;
};

// Read-only mount of a host directory tree. The caller trusts root itself. The tree's names are
// indexed once, here: symbolic links and non-regular files inside root are left out, so nothing
// can lead outside it. Opening walks the path again with O_NOFOLLOW from the root descriptor, so
// a link swapped in later is denied, not followed. Empty directories are not listed.
// Fails with invalid_path for a name that is not a valid virtual path, ambiguous for two names
// with one canonical key (such as "A.BIN" and "a.bin"), too_large past the limits, or the error
// that opening root produced.
[[nodiscard]] std::expected<std::shared_ptr<const io::mount>, io::vfs_error>
make_directory_mount(const std::filesystem::path& root, directory_limits limits = {});

} // namespace foundation::host
