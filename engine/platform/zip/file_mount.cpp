#include <engine/platform/fs/files.hpp>
#include <engine/platform/zip/file_mount.hpp>

#include <utility>

namespace platform {

core::Expected<std::shared_ptr<const io::Mount>, io::VfsError> MakeZipMount(const std::filesystem::path& path,
                                                                            ZipLimits limits) {
    auto file = OpenFileSource(path);
    if (!file) return std::unexpected(file.error());
    return io::MakeZipMount(std::move(*file), limits);
}

} // namespace platform
