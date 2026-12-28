#pragma once

#include <engine/core/strings.hpp>

#include <compare>

namespace io {

struct EntryInfo {
    core::u64 size = 0; // 0 for a directory
    bool directory = false;
};

struct DirEntry {
    core::Str name; // one component, canonical
    bool directory = false;
    auto operator<=>(const DirEntry&) const = default;
};

} // namespace io
