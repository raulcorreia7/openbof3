#pragma once

#include <engine/core/types.hpp>
#include <engine/core/zip/mount.hpp>

#include <filesystem>

namespace platform {

using io::ZipLimits;

// Pins the selected file. Replacing the path atomically publishes a new
// version to future mounts while existing worlds continue reading the old one.
[[nodiscard]] core::Expected<std::shared_ptr<const io::Mount>, io::VfsError>
MakeZipMount(const std::filesystem::path& path, ZipLimits limits = {});

} // namespace platform
