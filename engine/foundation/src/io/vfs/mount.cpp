#include <foundation/io/vfs/mount.hpp>

#include "walk.hpp"

#include <algorithm>
#include <expected>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace foundation::io {

std::expected<std::vector<std::string>, vfs_error> mount::list_files(std::string_view directory) const {
    std::vector<std::string> files;
    const auto result =
        detail::collect_files(*this, directory, [&](std::string path) { files.push_back(std::move(path)); });
    if (!result) return std::unexpected(result.error());
    std::ranges::sort(files);
    return files;
}

} // namespace foundation::io
