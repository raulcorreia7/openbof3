#pragma once

#include <engine/base/strings.hpp>

#include <ankerl/unordered_dense.h>
#include <functional>

namespace openbof::modding {

struct StringHash : ankerl::unordered_dense::hash<core::StrView> {
    using is_transparent = void;
};

template <class Value> using StringMap = ankerl::unordered_dense::map<core::Str, Value, StringHash, std::equal_to<>>;

} // namespace openbof::modding
