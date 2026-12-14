#include <openbof3/sdk/pack.hpp>

#include <algorithm>
#include <charconv>
#include <set>
#include <sstream>
#include <toml++/toml.hpp>
#include <unordered_map>

namespace openbof3::sdk {

namespace {

[[nodiscard]] Expected<foundation::io::version, PackError> parse_semver(StrView text, StrView field_name) {
    if (text.empty()) {
        return std::unexpected(PackError{"empty version string for " + Str(field_name)});
    }

    foundation::io::version out{};
    usize pos = 0;
    u32 parts[3] = {0, 0, 0};
    usize part_idx = 0;

    while (pos < text.size() && part_idx < 3) {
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

[[nodiscard]] Expected<PackKind, PackError> parse_pack_kind(StrView text) {
    if (text == "base") return PackKind::Base;
    if (text == "dlc") return PackKind::Dlc;
    if (text == "mod") return PackKind::Mod;
    if (text == "total_conversion") return PackKind::TotalConversion;
    return std::unexpected(PackError{"unknown pack kind: " + Str(text)});
}

[[nodiscard]] Expected<std::vector<Str>, PackError> parse_string_array(const toml::table& tbl, StrView key) {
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

[[nodiscard]] Expected<std::vector<foundation::io::dependency>, PackError>
parse_dependencies(const toml::table& root, const toml::table& section) {
    std::vector<foundation::io::dependency> deps;
    const toml::node* node = section.get("dependencies");
    if (node == nullptr && &root != &section) {
        node = root.get("dependencies");
    }
    if (node == nullptr) return deps;

    if (const toml::table* dep_tbl = node->as_table()) {
        for (const auto& [k, v] : *dep_tbl) {
            const auto ver_str = v.value<StrView>();
            if (!ver_str) {
                return std::unexpected(PackError{"dependency '" + Str(k.str()) + "' version must be a string"});
            }
            auto ver = parse_semver(*ver_str, k.str());
            if (!ver) return std::unexpected(ver.error());
            deps.push_back(foundation::io::dependency{Str(k.str()), *ver});
        }
        return deps;
    }

    if (const toml::array* dep_arr = node->as_array()) {
        for (const toml::node& elem : *dep_arr) {
            const toml::table* entry = elem.as_table();
            if (entry == nullptr) {
                return std::unexpected(PackError{"dependency array entries must be tables"});
            }
            const auto dep_id = (*entry)["id"].value<StrView>();
            if (!dep_id || dep_id->empty()) {
                return std::unexpected(PackError{"dependency entry missing non-empty 'id'"});
            }
            foundation::io::version min_ver{0, 0, 0};
            if (const auto ver_str = (*entry)["min_version"].value<StrView>()) {
                auto parsed = parse_semver(*ver_str, "min_version");
                if (!parsed) return std::unexpected(parsed.error());
                min_ver = *parsed;
            } else if (const auto ver_str2 = (*entry)["version"].value<StrView>()) {
                auto parsed = parse_semver(*ver_str2, "version");
                if (!parsed) return std::unexpected(parsed.error());
                min_ver = *parsed;
            }
            deps.push_back(foundation::io::dependency{Str(*dep_id), min_ver});
        }
        return deps;
    }

    return std::unexpected(PackError{"'dependencies' must be a table or array of tables"});
}

[[nodiscard]] PackProblemKind map_package_problem_kind(foundation::io::package_problem::kind k) noexcept {
    switch (k) {
    case foundation::io::package_problem::kind::duplicate_id:
        return PackProblemKind::DuplicateId;
    case foundation::io::package_problem::kind::missing_dependency:
        return PackProblemKind::MissingDependency;
    case foundation::io::package_problem::kind::version_too_old:
        return PackProblemKind::VersionTooOld;
    case foundation::io::package_problem::kind::conflict:
        return PackProblemKind::Conflict;
    case foundation::io::package_problem::kind::cycle:
        return PackProblemKind::Cycle;
    }
    return PackProblemKind::Conflict;
}

} // namespace

Expected<PackManifest, PackError> parse_pack_manifest(StrView toml_text) {
    toml::table root;
    try {
        root = toml::parse(toml_text);
    } catch (const toml::parse_error& err) {
        return std::unexpected(PackError{Str(err.description())});
    }

    const toml::table* section = &root;
    if (const toml::table* pack_tbl = root["pack"].as_table()) {
        section = pack_tbl;
    }

    const auto id = (*section)["id"].value<StrView>();
    if (!id || id->empty()) {
        return std::unexpected(PackError{"pack manifest missing required non-empty 'id'"});
    }

    const auto ver_str = (*section)["version"].value<StrView>();
    if (!ver_str) {
        return std::unexpected(PackError{"pack manifest missing required 'version'"});
    }
    auto ver = parse_semver(*ver_str, "version");
    if (!ver) return std::unexpected(ver.error());

    auto sdk_ver_str = (*section)["sdk_api_version"].value<StrView>();
    if (!sdk_ver_str) {
        sdk_ver_str = (*section)["requires_sdk"].value<StrView>();
    }
    if (!sdk_ver_str) {
        return std::unexpected(PackError{"pack manifest missing required 'sdk_api_version' / 'requires_sdk'"});
    }
    auto sdk_ver = parse_semver(*sdk_ver_str, "sdk_api_version");
    if (!sdk_ver) return std::unexpected(sdk_ver.error());

    auto kind_str = (*section)["kind"].value<StrView>();
    if (!kind_str) {
        kind_str = (*section)["type"].value<StrView>();
    }
    if (!kind_str) {
        return std::unexpected(PackError{"pack manifest missing required 'kind' / 'type'"});
    }
    auto kind = parse_pack_kind(*kind_str);
    if (!kind) return std::unexpected(kind.error());

    auto deps = parse_dependencies(root, *section);
    if (!deps) return std::unexpected(deps.error());

    auto load_after = parse_string_array(*section, "load_after");
    if (!load_after) return std::unexpected(load_after.error());

    auto conflicts = parse_string_array(*section, "conflicts");
    if (!conflicts) return std::unexpected(conflicts.error());

    auto replaces = parse_string_array(*section, "replaces");
    if (!replaces) return std::unexpected(replaces.error());

    PackManifest manifest{};
    manifest.id = Str(*id);
    manifest.version = *ver;
    manifest.sdk_api_version = *sdk_ver;
    manifest.kind = *kind;
    manifest.dependencies = std::move(*deps);
    manifest.load_after = std::move(*load_after);
    manifest.conflicts = std::move(*conflicts);
    manifest.replaces = std::move(*replaces);
    return manifest;
}

Expected<PackPlan, PackProblem> resolve_pack_load_order(Span<const PackManifest> packs,
                                                        foundation::io::version current_sdk_version) {
    // 1. Validate SDK API compatibility for all packs before planning.
    for (const PackManifest& pack : packs) {
        const bool major_mismatch = pack.sdk_api_version.major != current_sdk_version.major;
        const bool minor_too_new = pack.sdk_api_version.minor > current_sdk_version.minor;
        if (major_mismatch || minor_too_new) {
            return std::unexpected(PackProblem{
                PackProblemKind::IncompatibleSdkApi,
                pack.id,
                {},
                "pack requires incompatible sdk_api_version",
            });
        }
    }

    // 2. Collect replaced pack IDs (e.g. TotalConversion replacing base game).
    std::set<Str> replaced_set;
    for (const PackManifest& pack : packs) {
        for (const Str& rep : pack.replaces) {
            replaced_set.insert(rep);
        }
    }

    std::vector<foundation::io::package> packages;
    std::unordered_map<Str, PackKind> kind_by_id;
    std::set<Str> dropped_replaced;

    packages.reserve(packs.size());
    for (const PackManifest& pack : packs) {
        if (replaced_set.contains(pack.id)) {
            dropped_replaced.insert(pack.id);
            continue;
        }
        foundation::io::package pkg{};
        pkg.id = pack.id;
        pkg.version = pack.version;
        pkg.depends = pack.dependencies;
        pkg.after = pack.load_after;
        pkg.conflicts = pack.conflicts;
        packages.push_back(std::move(pkg));
        kind_by_id.emplace(pack.id, pack.kind);
    }

    // 3. Delegate topological ordering, missing/old dependencies, conflicts, and cycle detection to foundation::io.
    auto planned = foundation::io::plan_packages(packages);
    if (!planned) {
        const auto& prob = planned.error();
        const PackProblemKind kind = map_package_problem_kind(prob.what);
        Str detail = "pack resolution error";
        switch (kind) {
        case PackProblemKind::Conflict:
            detail = "pack '" + prob.package + "' conflicts with '" + prob.other + "'";
            break;
        case PackProblemKind::MissingDependency:
            detail = "pack '" + prob.package + "' missing dependency '" + prob.other + "'";
            break;
        case PackProblemKind::VersionTooOld:
            detail = "pack '" + prob.package + "' requires newer version of '" + prob.other + "'";
            break;
        case PackProblemKind::Cycle:
            detail = "dependency cycle involving '" + prob.package + "'";
            break;
        case PackProblemKind::DuplicateId:
            detail = "duplicate pack id '" + prob.package + "'";
            break;
        case PackProblemKind::IncompatibleSdkApi:
            detail = "pack '" + prob.package + "' requires incompatible sdk_api_version";
            break;
        }
        return std::unexpected(PackProblem{
            kind,
            prob.package,
            prob.other,
            std::move(detail),
        });
    }

    PackPlan plan{};
    plan.order.reserve(planned->size());
    for (const auto& entry : *planned) {
        plan.order.push_back(PlannedPack{
            entry.id,
            kind_by_id.at(entry.id),
            entry.level,
        });
    }
    plan.replaced_ids.assign(dropped_replaced.begin(), dropped_replaced.end());
    return plan;
}

namespace {

void merge_toml_table_into(toml::table& dst, const toml::table& src) {
    for (const auto& [k, v] : src) {
        if (const toml::table* src_tbl = v.as_table()) {
            if (toml::node* existing = dst.get(k); existing != nullptr && existing->is_table()) {
                merge_toml_table_into(*existing->as_table(), *src_tbl);
                continue;
            }
        }
        dst.insert_or_assign(k, v);
    }
}

} // namespace

Expected<Str, PackError> deep_merge_toml_layers(Span<const StrView> toml_layers) {
    toml::table merged;
    for (StrView layer : toml_layers) {
        if (layer.empty()) continue;
        try {
            toml::table parsed = toml::parse(layer);
            merge_toml_table_into(merged, parsed);
        } catch (const toml::parse_error& err) {
            return std::unexpected(PackError{Str(err.description())});
        }
    }
    std::ostringstream oss;
    oss << merged;
    return oss.str();
}

} // namespace openbof3::sdk
