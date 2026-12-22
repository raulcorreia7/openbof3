#pragma once

#include <engine/base/archive/zip_mount.hpp>

#include <filesystem>

namespace platform {

using io::zip_limits;

// Pins the selected file. Replacing the path atomically publishes a new
// version to future mounts while existing worlds continue reading the old one.
[[nodiscard]] std::expected<std::shared_ptr<const io::mount>, io::vfs_error>
make_zip_mount(const std::filesystem::path& path, zip_limits limits = {});

} // namespace platform
