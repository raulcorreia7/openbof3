#pragma once

#include <engine/core/toml/toml.hpp>

#include "pack.hpp"

namespace sdk::detail {

[[nodiscard]] Expected<io::Version, PackError> ParseSemver(StrView text, StrView field_name);
[[nodiscard]] Expected<std::vector<Str>, PackError> ParseStringArray(const core::toml::Table& tbl, StrView key);
[[nodiscard]] Expected<std::vector<io::Dependency>, PackError> ParseDependencies(const core::toml::Table& root,
                                                                                 const core::toml::Table& section);

} // namespace sdk::detail
