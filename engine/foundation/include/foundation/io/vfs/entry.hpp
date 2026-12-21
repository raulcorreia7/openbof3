#pragma once

#include <foundation/base/scalars.hpp>

#include <compare>
#include <string>

namespace foundation::io {

struct entry_info {
    scalars::u64 size = 0; // 0 for a directory
    bool directory = false;
};

struct dir_entry {
    std::string name; // one component, canonical
    bool directory = false;
    auto operator<=>(const dir_entry&) const = default;
};

} // namespace foundation::io
