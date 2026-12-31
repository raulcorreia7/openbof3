#pragma once

#include <engine/core/types.hpp>
#include <engine/core/vfs/vfs.hpp>

#include <cstddef>
#include <filesystem>
#include <limits>
#include <memory>

namespace platform {

struct DirectoryLimits {
    static constexpr core::usize kDefaultMaxFiles = std::numeric_limits<core::usize>::max();
    static constexpr core::usize kDefaultMaxDepth = std::numeric_limits<core::usize>::max();

    core::usize max_files = kDefaultMaxFiles;
    core::usize max_depth = kDefaultMaxDepth;
};

// Read-only mount of a host directory tree. The caller trusts root itself. The tree's names are
// indexed once, here: symbolic links and non-regular files inside root are left out, so nothing
// can lead outside it. Opening walks the path again with O_NOFOLLOW from the root descriptor, so
// a link swapped in later is denied, not followed. Empty directories are not listed.
// Fails with invalid_path for a name that is not a valid virtual path, ambiguous for two names
// with one canonical key (such as "A.BIN" and "a.bin"), too_large past the limits, or the error
// that opening root produced.
[[nodiscard]] core::Expected<std::shared_ptr<const io::Mount>, io::VfsError>
MakeDirectoryMount(const std::filesystem::path& root, DirectoryLimits limits = {});

} // namespace platform
