#pragma once

#include <engine/base/scalars.hpp>

#include <compare>
#include <string>

namespace io {

struct entry_info {
    core::u64 size = 0; // 0 for a directory
    bool directory = false;
};

struct dir_entry {
    std::string name; // one component, canonical
    bool directory = false;
    auto operator<=>(const dir_entry&) const = default;
};

} // namespace io
