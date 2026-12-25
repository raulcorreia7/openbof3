#include <engine/core/vfs/vfs_mount.hpp>

#include "vfs_walk.hpp"

#include <algorithm>
#include <expected>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace io {

std::expected<std::vector<std::string>, VfsError> Mount::ListFiles(std::string_view directory) const {
    std::vector<std::string> files;
    const auto result =
        detail::CollectFiles(*this, directory, [&](std::string path) { files.push_back(std::move(path)); });
    if (!result) return std::unexpected(result.error());
    std::ranges::sort(files);
    return files;
}

} // namespace io
