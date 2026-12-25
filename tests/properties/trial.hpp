#pragma once
#include <engine/core/random/rng.hpp>

#include <source_location>
#include <stdexcept>
#include <string>
#include <string_view>

namespace properties {
using Random = core::Xoshiro256PlusPlus;

inline void Check(bool passed, std::string_view property,
                  std::source_location where = std::source_location::current()) {
    if (!passed)
        throw std::runtime_error(std::string(where.file_name()) + ":" + std::to_string(where.line()) + ": " +
                                 std::string(property));
}

void CheckGameplay(Random&);
void CheckVfs(Random&);
void CheckEmi(Random&);
void CheckPacks(Random&);
void CheckWorld(Random&);
} // namespace properties
