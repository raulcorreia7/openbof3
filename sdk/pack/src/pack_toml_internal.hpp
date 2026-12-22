#pragma once

#include <openbof/sdk/pack.hpp>

#include <toml++/toml.hpp>

namespace openbof::detail {

[[nodiscard]] Expected<io::Version, PackError> ParseSemver(StrView text, StrView field_name);
[[nodiscard]] Expected<std::vector<Str>, PackError> ParseStringArray(const toml::table& tbl, StrView key);
[[nodiscard]] Expected<std::vector<io::Dependency>, PackError> ParseDependencies(const toml::table& root,
                                                                                 const toml::table& section);

} // namespace openbof::detail
