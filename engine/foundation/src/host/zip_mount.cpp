#include <foundation/host/files.hpp>
#include <foundation/host/zip_mount.hpp>

#include <utility>

namespace foundation::host {

std::expected<std::shared_ptr<const io::mount>, io::vfs_error> make_zip_mount(const std::filesystem::path& path,
                                                                              zip_limits limits) {
    auto file = open_file_source(path);
    if (!file) return std::unexpected(file.error());
    return archive::make_zip_mount(std::move(*file), limits);
}

} // namespace foundation::host
