#pragma once

// Lightweight compile-time traceability anchor linking native BOF3 systems/story
// modules back to their original PS1 executable / EMI overlay modules and symbols.

#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

namespace bof3 {

struct SourceRef {
    core::StrView id{};
    core::StrView old_module{};
    core::StrView disc_path{};
    core::StrView old_symbol{};
    core::StrView source_file{};
    core::u32 retail_id = 0u;
};

} // namespace bof3
