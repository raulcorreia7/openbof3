#pragma once
#include <engine/core/rng.hpp>

#include <source_location>
#include <stdexcept>
#include <string>
#include <string_view>

namespace properties {
using Random = engine::core::Xoshiro256PlusPlus;

inline void check(bool passed, std::string_view property,
                  std::source_location where = std::source_location::current()) {
    if (!passed)
        throw std::runtime_error(std::string(where.file_name()) + ":" + std::to_string(where.line()) + ": " +
                                 std::string(property));
}

void check_video(Random&);
void check_gameplay(Random&);
void check_vfs(Random&);
void check_emi(Random&);
void check_packs(Random&);
void check_world(Random&);
} // namespace properties
