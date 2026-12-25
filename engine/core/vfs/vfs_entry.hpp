#pragma once

#include <engine/core/scalars.hpp>

#include <compare>
#include <string>

namespace io {

struct EntryInfo {
    core::u64 size = 0; // 0 for a directory
    bool directory = false;
};

struct DirEntry {
    std::string name; // one component, canonical
    bool directory = false;
    auto operator<=>(const DirEntry&) const = default;
};

} // namespace io
