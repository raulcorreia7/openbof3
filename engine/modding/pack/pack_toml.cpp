#include "pack_toml_internal.hpp"

#include <charconv>
#include <sstream>
#include <utility>

namespace openbof {

namespace {

[[nodiscard]] Expected<std::vector<io::Dependency>, PackError> ParseDependenciesTable(const toml::table& dep_tbl) {
    std::vector<io::Dependency> deps;
    for (const auto& [k, v] : dep_tbl) {
        const auto ver_str = v.value<StrView>();
        if (!ver_str) {
            return std::unexpected(PackError{"dependency '" + Str(k.str()) + "' version must be a string"});
        }
        auto ver = detail::ParseSemver(*ver_str, k.str());
        if (!ver) return std::unexpected(ver.error());
        deps.push_back(io::Dependency{Str(k.str()), *ver});
    }
    return deps;
}

[[nodiscard]] Expected<io::Dependency, PackError> ParseDependencyEntry(const toml::node& elem) {
    const toml::table* entry = elem.as_table();
    if (entry == nullptr) {
        return std::unexpected(PackError{"dependency array entries must be tables"});
    }
    const auto dep_id = (*entry)["id"].value<StrView>();
    if (!dep_id || dep_id->empty()) {
        return std::unexpected(PackError{"dependency entry missing non-empty 'id'"});
    }
    io::Version min_ver{0, 0, 0};
    if (const auto ver_str = (*entry)["min_version"].value<StrView>()) {
        auto parsed = detail::ParseSemver(*ver_str, "min_version");
        if (!parsed) return std::unexpected(parsed.error());
        min_ver = *parsed;
    } else if (const auto ver_str2 = (*entry)["version"].value<StrView>()) {
        auto parsed = detail::ParseSemver(*ver_str2, "version");
        if (!parsed) return std::unexpected(parsed.error());
        min_ver = *parsed;
    }
    return io::Dependency{Str(*dep_id), min_ver};
}

[[nodiscard]] Expected<std::vector<io::Dependency>, PackError> ParseDependenciesArray(const toml::array& dep_arr) {
    std::vector<io::Dependency> deps;
    for (const toml::node& elem : dep_arr) {
        auto dep = ParseDependencyEntry(elem);
        if (!dep) return std::unexpected(dep.error());
        deps.push_back(std::move(*dep));
    }
    return deps;
}

void MergeTomlTableInto(toml::table& dst, const toml::table& src) {
    for (const auto& [k, v] : src) {
        if (const toml::table* src_tbl = v.as_table()) {
            if (toml::node* existing = dst.get(k); existing != nullptr && existing->is_table()) {
                MergeTomlTableInto(*existing->as_table(), *src_tbl);
                continue;
            }
        }
        dst.insert_or_assign(k, v);
    }
}

} // namespace

} // namespace openbof

namespace openbof::detail {

Expected<io::Version, PackError> ParseSemver(StrView text, StrView field_name) {
    if (text.empty()) {
        return std::unexpected(PackError{"empty version string for " + Str(field_name)});
    }

    constexpr usize kSemverPartCount = 3;
    io::Version out{};
    usize pos = 0;
    u32 parts[kSemverPartCount] = {0, 0, 0};
    usize part_idx = 0;

    while (pos < text.size() && part_idx < kSemverPartCount) {
        const usize dot = text.find('.', pos);
        const StrView token = dot == StrView::npos ? text.substr(pos) : text.substr(pos, dot - pos);
        if (token.empty()) {
            return std::unexpected(PackError{"malformed version component in " + Str(field_name)});
        }
        u32 value = 0;
        const auto [ptr, ec] = std::from_chars(token.data(), token.data() + token.size(), value);
        if (ec != std::errc{} || ptr != token.data() + token.size()) {
            return std::unexpected(PackError{"non-numeric version component in " + Str(field_name)});
        }
        parts[part_idx++] = value;
        if (dot == StrView::npos) {
            pos = text.size();
            break;
        }
        pos = dot + 1;
        if (pos == text.size()) {
            return std::unexpected(PackError{"trailing dot in version for " + Str(field_name)});
        }
    }

    if (pos < text.size() || part_idx < 2) {
        return std::unexpected(PackError{"expected MAJOR.MINOR[.PATCH] for " + Str(field_name)});
    }

    out.major = parts[0];
    out.minor = parts[1];
    out.patch = parts[2];
    return out;
}

Expected<std::vector<Str>, PackError> ParseStringArray(const toml::table& tbl, StrView key) {
    std::vector<Str> out;
    const toml::node* node = tbl.get(key);
    if (node == nullptr) return out;

    const toml::array* arr = node->as_array();
    if (arr == nullptr) {
        return std::unexpected(PackError{"expected array of strings for '" + Str(key) + "'"});
    }
    out.reserve(arr->size());
    for (const toml::node& elem : *arr) {
        const auto str = elem.value<StrView>();
        if (!str || str->empty()) {
            return std::unexpected(PackError{"expected non-empty string element in '" + Str(key) + "'"});
        }
        out.emplace_back(*str);
    }
    return out;
}

Expected<std::vector<io::Dependency>, PackError> ParseDependencies(const toml::table& root,
                                                                   const toml::table& section) {
    const toml::node* node = section.get("dependencies");
    if (node == nullptr && &root != &section) {
        node = root.get("dependencies");
    }
    if (node == nullptr) return std::vector<io::Dependency>{};

    if (const toml::table* dep_tbl = node->as_table()) {
        return ParseDependenciesTable(*dep_tbl);
    }
    if (const toml::array* dep_arr = node->as_array()) {
        return ParseDependenciesArray(*dep_arr);
    }
    return std::unexpected(PackError{"'dependencies' must be a table or array of tables"});
}

} // namespace openbof::detail

namespace openbof {

Expected<Str, PackError> DeepMergeTomlLayers(Span<const StrView> toml_layers) {
    toml::table merged;
    for (StrView layer : toml_layers) {
        if (layer.empty()) continue;
        try {
            toml::table parsed = toml::parse(layer);
            MergeTomlTableInto(merged, parsed);
        } catch (const toml::parse_error& err) {
            return std::unexpected(PackError{Str(err.description())});
        }
    }
    std::ostringstream oss;
    oss << merged;
    return oss.str();
}

} // namespace openbof
