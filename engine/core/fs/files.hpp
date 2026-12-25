#pragma once

#include <engine/core/scalars.hpp>
#include <engine/core/vfs/vfs.hpp>

#include <cstddef>
#include <expected>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>

namespace platform {
std::string ReadFile(const std::filesystem::path& path, core::usize limit);
void ReplaceFile(const std::filesystem::path& path, std::string_view bytes);

// Opens a regular file read-only as a source, resolving absolute and relative paths as the host
// does. The descriptor stays pinned to the opened file, so a later rename or replacement does not
// change what it reads. Fails with not_found when absent, denied for links, directories, and
// special files, or io for other host errors.
[[nodiscard]] std::expected<std::unique_ptr<io::ByteSource>, io::VfsError>
OpenFileSource(const std::filesystem::path& path);
} // namespace platform
