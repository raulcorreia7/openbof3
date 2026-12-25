#pragma once

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

namespace client::detail {

[[nodiscard]] core::Str FormatBytes(core::usize bytes);

} // namespace client::detail
