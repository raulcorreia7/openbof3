#pragma once

#include <engine/base/strings.hpp>
#include <engine/base/types.hpp>

namespace client::detail {

[[nodiscard]] core::Str FormatBytes(core::usize bytes);

} // namespace client::detail
