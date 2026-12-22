#pragma once

// Public OpenBOF3 SDK vocabulary types.
// Re-exports core and core string/handle primitives into namespace openbof.

#include <engine/base/strings.hpp>
#include <engine/base/types.hpp>

namespace openbof {

using namespace core;

using core::ArenaStr;
using core::hash_str64;
using core::SmallStr;
using core::Str;
using core::StrID;
using core::StringInterner;
using core::StrView;
using core::TextID;
using core::ZStrView;

inline namespace literals {
using core::literals::operator""_id;
} // namespace literals

} // namespace openbof
