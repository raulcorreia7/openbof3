#pragma once

#include <foundation/io/vfs/mount.hpp>
#include <foundation/io/vfs/overlay.hpp>

#include <expected>
#include <string>
#include <string_view>

namespace foundation::io {

// Reads unmodified bytes into one string. Reject a directory, a file larger
// than the caller's budget, or a size change between lookup and open.
[[nodiscard]] std::expected<std::string, vfs_error> read_text(const mount& files, std::string_view path,
                                                              scalars::usize max_bytes);
[[nodiscard]] std::expected<std::string, vfs_error> read_text(const vfs& files, std::string_view path,
                                                              scalars::usize max_bytes);

} // namespace foundation::io
