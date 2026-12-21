#pragma once

#include <foundation/base/strings.hpp>

#include <ankerl/unordered_dense.h>
#include <functional>

namespace openbof3::sdk::modding {

struct StringHash : ankerl::unordered_dense::hash<foundation::types::StrView> {
    using is_transparent = void;
};

template <class Value>
using StringMap = ankerl::unordered_dense::map<foundation::types::Str, Value, StringHash, std::equal_to<>>;

} // namespace openbof3::sdk::modding
