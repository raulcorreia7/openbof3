#include <engine/base/platform/files.hpp>
#include <engine/base/platform/zip_mount.hpp>

#include <utility>

namespace platform {

std::expected<std::shared_ptr<const io::Mount>, io::VfsError> MakeZipMount(const std::filesystem::path& path,
                                                                           ZipLimits limits) {
    auto file = OpenFileSource(path);
    if (!file) return std::unexpected(file.error());
    return io::MakeZipMount(std::move(*file), limits);
}

} // namespace platform
