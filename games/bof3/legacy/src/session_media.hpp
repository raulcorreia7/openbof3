#pragma once

#include <bof3/session_media.hpp>
#include <foundation/io/vfs.hpp>

#include <string>

namespace bof3::legacy {

// Loads sparse EMI overlays from the normalized VFS, validates every archive with the shared slot
// policy and publishes the complete replacement set through the session disc in one call.
[[nodiscard]] bool load_session_media(const bof3::SessionDisc& disc, const foundation::io::vfs& files,
                                      std::string& error) noexcept;

} // namespace bof3::legacy
