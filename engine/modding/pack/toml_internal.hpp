#pragma once

#include "pack.hpp"

#include <toml++/toml.hpp>

namespace sdk::detail {

[[nodiscard]] Expected<io::Version, PackError> ParseSemver(StrView text, StrView field_name);
[[nodiscard]] Expected<std::vector<Str>, PackError> ParseStringArray(const toml::table& tbl, StrView key);
[[nodiscard]] Expected<std::vector<io::Dependency>, PackError> ParseDependencies(const toml::table& root,
                                                                                 const toml::table& section);

} // namespace sdk::detail
