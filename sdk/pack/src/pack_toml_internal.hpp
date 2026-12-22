#pragma once

#include <openbof/sdk/pack.hpp>

#include <toml++/toml.hpp>

namespace openbof::detail {

[[nodiscard]] Expected<io::version, PackError> parse_semver(StrView text, StrView field_name);
[[nodiscard]] Expected<std::vector<Str>, PackError> parse_string_array(const toml::table& tbl, StrView key);
[[nodiscard]] Expected<std::vector<io::dependency>, PackError> parse_dependencies(const toml::table& root,
                                                                                  const toml::table& section);

} // namespace openbof::detail
