#pragma once

#include <engine/base/io/vfs/mount.hpp>
#include <engine/base/io/vfs/overlay.hpp>

#include <expected>
#include <string>
#include <string_view>

namespace io {

// Reads unmodified bytes into one string. Reject a directory, a file larger
// than the caller's budget, or a size change between lookup and open.
[[nodiscard]] std::expected<std::string, VfsError> ReadText(const Mount& files, std::string_view path,
                                                            core::usize max_bytes);
[[nodiscard]] std::expected<std::string, VfsError> ReadText(const Vfs& files, std::string_view path,
                                                            core::usize max_bytes);

} // namespace io
