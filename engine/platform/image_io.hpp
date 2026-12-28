#pragma once

#include <engine/core/scalars.hpp>
#include <engine/core/types.hpp>

namespace platform {

[[nodiscard]] bool SavePngRgba8(core::cstr path, core::u32 width, core::u32 height, core::MutByteSpan pixels);

} // namespace platform
