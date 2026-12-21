#pragma once

#include <foundation/base/scalars.hpp>
#include <foundation/io/vfs.hpp>

#include <cstddef>
#include <expected>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>

namespace foundation::host {
std::string read_file(const std::filesystem::path& path, scalars::usize limit);
void replace_file(const std::filesystem::path& path, std::string_view bytes);

// Opens a regular file read-only as a source, resolving absolute and relative paths as the host
// does. The descriptor stays pinned to the opened file, so a later rename or replacement does not
// change what it reads. Fails with not_found when absent, denied for links, directories, and
// special files, or io for other host errors.
[[nodiscard]] std::expected<std::unique_ptr<io::byte_source>, io::vfs_error>
open_file_source(const std::filesystem::path& path);
} // namespace foundation::host
