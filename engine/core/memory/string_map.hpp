#pragma once

// Heterogeneous dense string map and set (zero-allocation StrView lookup).

#include <engine/core/strings.hpp>

#include <ankerl/unordered_dense.h>
#include <functional>

struct StringHash : ankerl::unordered_dense::hash<StrView> {
    using is_transparent = void;
};

template <class Value> using StringMap = ankerl::unordered_dense::map<Str, Value, StringHash, std::equal_to<>>;

using StringSet = ankerl::unordered_dense::set<Str, StringHash, std::equal_to<>>;

namespace core {

using ::StringHash;
using ::StringMap;
using ::StringSet;

} // namespace core
