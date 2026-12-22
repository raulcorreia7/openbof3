#pragma once

#include <engine/base/archive/zip_mount.hpp>

#include <filesystem>

namespace platform {

using io::ZipLimits;

// Pins the selected file. Replacing the path atomically publishes a new
// version to future mounts while existing worlds continue reading the old one.
[[nodiscard]] std::expected<std::shared_ptr<const io::Mount>, io::VfsError>
MakeZipMount(const std::filesystem::path& path, ZipLimits limits = {});

} // namespace platform
