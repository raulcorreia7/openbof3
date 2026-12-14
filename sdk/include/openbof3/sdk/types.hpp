#pragma once

// Public OpenBOF3 SDK vocabulary types.
// Re-exports foundation::types and engine::core string/handle primitives into namespace openbof3::sdk.

#include <engine/core/strings.hpp>
#include <foundation/base/types.hpp>

namespace openbof3::sdk {

using namespace foundation::types;

using engine::core::ArenaStr;
using engine::core::hash_str64;
using engine::core::IStringInterner;
using engine::core::SmallStr;
using engine::core::Str;
using engine::core::StrId;
using engine::core::StrView;
using engine::core::TextId;
using engine::core::ZStrView;

inline namespace literals {
using engine::core::literals::operator""_id;
} // namespace literals

} // namespace openbof3::sdk
