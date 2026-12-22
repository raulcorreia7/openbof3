#include <engine/base/platform/files.hpp>
#include <engine/base/platform/zip_mount.hpp>

#include <utility>

namespace platform {

std::expected<std::shared_ptr<const io::mount>, io::vfs_error> make_zip_mount(const std::filesystem::path& path,
                                                                              zip_limits limits) {
    auto file = open_file_source(path);
    if (!file) return std::unexpected(file.error());
    return io::make_zip_mount(std::move(*file), limits);
}

} // namespace platform
