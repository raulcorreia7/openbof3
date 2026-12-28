#pragma once

#include <engine/core/strings.hpp>
#include <engine/core/vfs/mount.hpp>
#include <engine/core/vfs/overlay.hpp>

namespace io {

// Reads unmodified bytes into one string. Reject a directory, a file larger
// than the caller's budget, or a size change between lookup and open.
[[nodiscard]] core::Expected<core::Str, VfsError> ReadText(const Mount& files, core::StrView path,
                                                           core::usize max_bytes);
[[nodiscard]] core::Expected<core::Str, VfsError> ReadText(const Vfs& files, core::StrView path, core::usize max_bytes);

} // namespace io
