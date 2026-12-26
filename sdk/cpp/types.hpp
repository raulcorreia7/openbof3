#pragma once

// Public Engine SDK vocabulary types.
// Re-exports core and core string/handle primitives into namespace sdk.

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

namespace sdk {

using core::HashStr64;
using core::SmallStr;
using core::Str;
using core::StrID;
using core::StringInterner;
using core::TextID;
using core::ZStrView;

inline namespace literals {
using core::literals::operator""_id;
} // namespace literals

} // namespace sdk
