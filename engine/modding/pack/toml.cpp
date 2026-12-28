#include "toml_internal.hpp"

#include <charconv>
#include <utility>

namespace sdk {

namespace {

[[nodiscard]] Expected<std::vector<io::Dependency>, PackError>
ParseDependenciesTable(const core::toml::Table& dep_tbl) {
    std::vector<io::Dependency> deps;
    for (const auto& [k, v] : dep_tbl.entries) {
        const auto ver_str = v.AsString();
        if (!ver_str) {
            return std::unexpected(PackError{"dependency '" + k + "' version must be a string"});
        }
        auto ver = detail::ParseSemver(*ver_str, k);
        if (!ver) return std::unexpected(ver.error());
        deps.push_back(io::Dependency{k, *ver});
    }
    return deps;
}

[[nodiscard]] Expected<io::Dependency, PackError> ParseDependencyEntry(const core::toml::Value& elem) {
    const core::toml::Table* entry = elem.AsTable();
    if (entry == nullptr) {
        return std::unexpected(PackError{"dependency array entries must be tables"});
    }
    const auto dep_id = entry->GetString("id");
    if (!dep_id || dep_id->empty()) {
        return std::unexpected(PackError{"dependency entry missing non-empty 'id'"});
    }
    io::Version min_ver{0, 0, 0};
    if (const auto ver_str = entry->GetString("min_version")) {
        auto parsed = detail::ParseSemver(*ver_str, "min_version");
        if (!parsed) return std::unexpected(parsed.error());
        min_ver = *parsed;
    } else if (const auto ver_str2 = entry->GetString("version")) {
        auto parsed = detail::ParseSemver(*ver_str2, "version");
        if (!parsed) return std::unexpected(parsed.error());
        min_ver = *parsed;
    }
    return io::Dependency{Str(*dep_id), min_ver};
}

[[nodiscard]] Expected<std::vector<io::Dependency>, PackError>
ParseDependenciesArray(const core::toml::Array& dep_arr) {
    std::vector<io::Dependency> deps;
    for (const core::toml::Value& elem : dep_arr) {
        auto dep = ParseDependencyEntry(elem);
        if (!dep) return std::unexpected(dep.error());
        deps.push_back(std::move(*dep));
    }
    return deps;
}

} // namespace

} // namespace sdk

namespace sdk::detail {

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

Expected<std::vector<Str>, PackError> ParseStringArray(const core::toml::Table& tbl, StrView key) {
    std::vector<Str> out;
    const core::toml::Value* node = tbl.find(key);
    if (node == nullptr) return out;

    const core::toml::Array* arr = node->AsArray();
    if (arr == nullptr) {
        return std::unexpected(PackError{"expected array of strings for '" + Str(key) + "'"});
    }
    out.reserve(arr->size());
    for (const core::toml::Value& elem : *arr) {
        const auto str = elem.AsString();
        if (!str || str->empty()) {
            return std::unexpected(PackError{"expected non-empty string element in '" + Str(key) + "'"});
        }
        out.emplace_back(*str);
    }
    return out;
}

Expected<std::vector<io::Dependency>, PackError> ParseDependencies(const core::toml::Table& root,
                                                                   const core::toml::Table& section) {
    const core::toml::Value* node = section.find("dependencies");
    if (node == nullptr && &root != &section) {
        node = root.find("dependencies");
    }
    if (node == nullptr) return std::vector<io::Dependency>{};

    if (const core::toml::Table* dep_tbl = node->AsTable()) {
        return ParseDependenciesTable(*dep_tbl);
    }
    if (const core::toml::Array* dep_arr = node->AsArray()) {
        return ParseDependenciesArray(*dep_arr);
    }
    return std::unexpected(PackError{"'dependencies' must be a table or array of tables"});
}

} // namespace sdk::detail

namespace sdk {

Expected<Str, PackError> DeepMergeTomlLayers(Span<const StrView> toml_layers) {
    core::toml::Table merged;
    for (StrView layer : toml_layers) {
        if (layer.empty()) continue;
        auto parsed = core::toml::ParseText(layer);
        if (!parsed) {
            return std::unexpected(PackError{std::move(parsed.error())});
        }
        merged.MergeFrom(*parsed);
    }
    return core::toml::Serialize(merged);
}

} // namespace sdk
