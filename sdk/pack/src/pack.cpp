#include <foundation/io/name_table.hpp>
#include <foundation/io/path.hpp>
#include <foundation/io/vfs.hpp>
#include <openbof/sdk/pack.hpp>

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <charconv>
#include <memory>
#include <set>
#include <simdjson.h>
#include <span>
#include <sstream>
#include <toml++/toml.hpp>
#include <unordered_map>
#include <utility>

namespace openbof::sdk {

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
parse_dependencies_table(const toml::table& dep_tbl) {
    std::vector<foundation::io::dependency> deps;
    for (const auto& [k, v] : dep_tbl) {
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

[[nodiscard]] Expected<foundation::io::dependency, PackError> parse_dependency_entry(const toml::node& elem) {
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
    return foundation::io::dependency{Str(*dep_id), min_ver};
}

[[nodiscard]] Expected<std::vector<foundation::io::dependency>, PackError>
parse_dependencies_array(const toml::array& dep_arr) {
    std::vector<foundation::io::dependency> deps;
    for (const toml::node& elem : dep_arr) {
        auto dep = parse_dependency_entry(elem);
        if (!dep) return std::unexpected(dep.error());
        deps.push_back(std::move(*dep));
    }
    return deps;
}

[[nodiscard]] Expected<std::vector<foundation::io::dependency>, PackError>
parse_dependencies(const toml::table& root, const toml::table& section) {
    const toml::node* node = section.get("dependencies");
    if (node == nullptr && &root != &section) {
        node = root.get("dependencies");
    }
    if (node == nullptr) return std::vector<foundation::io::dependency>{};

    if (const toml::table* dep_tbl = node->as_table()) {
        return parse_dependencies_table(*dep_tbl);
    }
    if (const toml::array* dep_arr = node->as_array()) {
        return parse_dependencies_array(*dep_arr);
    }
    return std::unexpected(PackError{"'dependencies' must be a table or array of tables"});
}

[[nodiscard]] Expected<StrView, PackError> read_string_with_fallback(const toml::table& section, StrView primary,
                                                                     StrView fallback, StrView error_msg) {
    if (const auto value = section[primary].value<StrView>()) return *value;
    if (const auto value = section[fallback].value<StrView>()) return *value;
    return std::unexpected(PackError{Str(error_msg)});
}

[[nodiscard]] Expected<foundation::io::version, PackError> parse_required_sdk_version(const toml::table& section) {
    auto sdk_ver_str = read_string_with_fallback(section, "sdk_api_version", "requires_sdk",
                                                 "pack manifest missing required 'sdk_api_version' / 'requires_sdk'");
    if (!sdk_ver_str) return std::unexpected(sdk_ver_str.error());
    return parse_semver(*sdk_ver_str, "sdk_api_version");
}

[[nodiscard]] Expected<PackKind, PackError> parse_required_pack_kind(const toml::table& section) {
    auto kind_str =
        read_string_with_fallback(section, "kind", "type", "pack manifest missing required 'kind' / 'type'");
    if (!kind_str) return std::unexpected(kind_str.error());
    return parse_pack_kind(*kind_str);
}

[[nodiscard]] Opt<PackProblem> validate_sdk_compatibility(Span<const PackManifest> packs,
                                                          foundation::io::version current_sdk_version) {
    for (const PackManifest& pack : packs) {
        const bool major_mismatch = pack.sdk_api_version.major != current_sdk_version.major;
        const bool minor_too_new = pack.sdk_api_version.minor > current_sdk_version.minor;
        if (major_mismatch || minor_too_new) {
            return PackProblem{
                PackProblemKind::IncompatibleSdkApi,
                pack.id,
                {},
                "pack requires incompatible sdk_api_version",
            };
        }
    }
    return std::nullopt;
}

[[nodiscard]] Str describe_package_problem(PackProblemKind kind, const foundation::io::package_problem& prob) {
    switch (kind) {
    case PackProblemKind::Conflict:
        return "pack '" + prob.package + "' conflicts with '" + prob.other + "'";
    case PackProblemKind::MissingDependency:
        return "pack '" + prob.package + "' missing dependency '" + prob.other + "'";
    case PackProblemKind::VersionTooOld:
        return "pack '" + prob.package + "' requires newer version of '" + prob.other + "'";
    case PackProblemKind::Cycle:
        return "dependency cycle involving '" + prob.package + "'";
    case PackProblemKind::DuplicateId:
        return "duplicate pack id '" + prob.package + "'";
    case PackProblemKind::IncompatibleSdkApi:
        return "pack '" + prob.package + "' requires incompatible sdk_api_version";
    }
    return "pack resolution error";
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

[[nodiscard]] bool is_lower_hex(char ch) noexcept {
    return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f');
}

[[nodiscard]] bool is_sha256_hex(StrView text) noexcept {
    return text.size() == 64u && std::ranges::all_of(text, is_lower_hex);
}

[[nodiscard]] bool is_capability_char(char ch) noexcept {
    return (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_' || ch == '.' || ch == '-';
}

[[nodiscard]] Expected<u32, PackError> parse_format_version(const toml::table& root, const toml::table& section) {
    const toml::node* node = section.get("format_version");
    if (node == nullptr && &root != &section) {
        node = root.get("format_version");
    }
    if (node == nullptr) return 1u;

    const toml::value<i64>* integer = node->as_integer();
    if (integer == nullptr) {
        return std::unexpected(PackError{"'format_version' must be an integer (1 or 2)"});
    }
    const i64 value = integer->get();
    if (value != 1 && value != 2) {
        return std::unexpected(PackError{"unsupported pack 'format_version'; expected 1 or 2"});
    }
    return static_cast<u32>(value);
}

[[nodiscard]] Expected<std::vector<Str>, PackError> parse_capabilities(const toml::table& tbl) {
    auto caps = parse_string_array(tbl, "capabilities");
    if (!caps) return std::unexpected(caps.error());

    ankerl::unordered_dense::set<StrView> seen;
    seen.reserve(caps->size());
    for (const Str& cap : *caps) {
        if (!std::ranges::all_of(cap, is_capability_char)) {
            return std::unexpected(PackError{"invalid capability identifier '" + cap + "'"});
        }
        if (!seen.insert(cap).second) {
            return std::unexpected(PackError{"duplicate capability identifier '" + cap + "'"});
        }
    }
    return caps;
}

[[nodiscard]] Expected<Str, PackError> parse_content_digest(const toml::table& tbl) {
    const toml::node* node = tbl.get("content_digest");
    if (node == nullptr) return Str{};

    const auto digest = node->value<StrView>();
    constexpr StrView kPrefix = "sha256:";
    if (!digest || !digest->starts_with(kPrefix) || !is_sha256_hex(digest->substr(kPrefix.size()))) {
        return std::unexpected(PackError{"'content_digest' must be 'sha256:' followed by 64 lowercase hex chars"});
    }
    return Str(*digest);
}

[[nodiscard]] Expected<void, PackError> parse_pack_relations(const toml::table& root, const toml::table& section,
                                                             PackManifest& manifest) {
    auto deps = parse_dependencies(root, section);
    if (!deps) return std::unexpected(deps.error());

    auto load_after = parse_string_array(section, "load_after");
    if (!load_after) return std::unexpected(load_after.error());

    auto conflicts = parse_string_array(section, "conflicts");
    if (!conflicts) return std::unexpected(conflicts.error());

    auto replaces = parse_string_array(section, "replaces");
    if (!replaces) return std::unexpected(replaces.error());

    manifest.dependencies = std::move(*deps);
    manifest.load_after = std::move(*load_after);
    manifest.conflicts = std::move(*conflicts);
    manifest.replaces = std::move(*replaces);
    return {};
}

[[nodiscard]] Expected<void, PackError> parse_pack_v2_fields(const toml::table& root, const toml::table& section,
                                                             PackManifest& manifest) {
    auto format_version = parse_format_version(root, section);
    if (!format_version) return std::unexpected(format_version.error());

    auto capabilities = parse_capabilities(section);
    if (!capabilities) return std::unexpected(capabilities.error());

    auto content_digest = parse_content_digest(section);
    if (!content_digest) return std::unexpected(content_digest.error());

    manifest.format_version = *format_version;
    manifest.capabilities = std::move(*capabilities);
    manifest.content_digest = std::move(*content_digest);
    return {};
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

    auto sdk_ver = parse_required_sdk_version(*section);
    if (!sdk_ver) return std::unexpected(sdk_ver.error());

    auto kind = parse_required_pack_kind(*section);
    if (!kind) return std::unexpected(kind.error());

    PackManifest manifest{};
    manifest.id = Str(*id);
    manifest.version = *ver;
    manifest.sdk_api_version = *sdk_ver;
    manifest.kind = *kind;

    if (auto rel = parse_pack_relations(root, *section, manifest); !rel) {
        return std::unexpected(rel.error());
    }
    if (auto v2 = parse_pack_v2_fields(root, *section, manifest); !v2) {
        return std::unexpected(v2.error());
    }
    return manifest;
}

Expected<PackPlan, PackProblem> resolve_pack_load_order(Span<const PackManifest> packs,
                                                        foundation::io::version current_sdk_version,
                                                        foundation::io::package_order order) {
    // 1. Validate SDK API compatibility for all packs before planning.
    if (auto incompat = validate_sdk_compatibility(packs, current_sdk_version)) {
        return std::unexpected(std::move(*incompat));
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
    auto planned = foundation::io::plan_packages(packages, order);
    if (!planned) {
        const auto& prob = planned.error();
        const PackProblemKind kind = map_package_problem_kind(prob.what);
        return std::unexpected(PackProblem{
            kind,
            prob.package,
            prob.other,
            describe_package_problem(kind, prob),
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

namespace {

constexpr usize kMaxCookManifestBytes = usize{64} * 1024u * 1024u;
constexpr usize kMaxCookJsonDepth = 64u;

// Metadata can contain nested objects, including fields this reader does not use yet.
[[nodiscard]] bool valid_metadata(simdjson::dom::element value) {
    if (value.is_object()) {
        ankerl::unordered_dense::set<StrView> seen;
        const auto object = value.get_object().value();
        seen.reserve(object.size());
        for (const auto field : object) {
            if (field.key.contains('\0') || !seen.insert(field.key).second || !valid_metadata(field.value))
                return false;
        }
    } else if (value.is_array()) {
        const auto array = value.get_array().value();
        for (const auto item : array) {
            if (!valid_metadata(item)) return false;
        }
    } else if (value.is_string()) {
        return !value.get_string().value().contains('\0');
    }
    return true;
}

[[nodiscard]] Str describe_alias_vfs_error(foundation::io::vfs_error err) {
    switch (err) {
    case foundation::io::vfs_error::invalid_path:
        return "cook_manifest.json contains an invalid alias path";
    case foundation::io::vfs_error::ambiguous:
        return "cook_manifest.json aliases conflict with existing mount paths";
    case foundation::io::vfs_error::corrupt:
        return "cook_manifest.json aliases contain a cycle or invalid canonical target";
    case foundation::io::vfs_error::not_found:
        return "cook_manifest.json alias target was not found";
    case foundation::io::vfs_error::too_large:
        return "cook_manifest.json exceeds mount size limits";
    case foundation::io::vfs_error::denied:
        return "access denied while reading cook_manifest.json";
    case foundation::io::vfs_error::out_of_range:
    case foundation::io::vfs_error::io:
    case foundation::io::vfs_error::unsynced:
        return "I/O error while applying cook_manifest.json aliases";
    }
    return "failed to apply cook_manifest.json aliases";
}

[[nodiscard]] bool valid_cook_entry_sha256(simdjson::dom::object entry) {
    StrView digest;
    const auto err = entry["sha256"].get_string().get(digest);
    if (err == simdjson::NO_SUCH_FIELD) return true;
    return err == simdjson::SUCCESS && is_sha256_hex(digest);
}

[[nodiscard]] Expected<void, PackError> validate_cook_entries_v2(simdjson::dom::element root) {
    simdjson::dom::element entries;
    const auto err = root["entries"].get(entries);
    if (err == simdjson::NO_SUCH_FIELD) return {};
    if (err) return std::unexpected(PackError{"failed to read cook_manifest.json entries"});

    if (entries.is_array()) {
        for (const auto item : entries.get_array().value()) {
            if (!item.is_object() || !valid_cook_entry_sha256(item.get_object().value())) {
                return std::unexpected(PackError{"cook_manifest.json v2 entry has invalid sha256"});
            }
        }
        return {};
    }
    if (entries.is_object()) {
        for (const auto field : entries.get_object().value()) {
            const bool ok = (field.value.is_string() && is_sha256_hex(field.value.get_string().value())) ||
                            (field.value.is_object() && valid_cook_entry_sha256(field.value.get_object().value()));
            if (!ok) {
                return std::unexpected(PackError{"cook_manifest.json v2 entry has invalid sha256"});
            }
        }
        return {};
    }
    return std::unexpected(PackError{"cook_manifest.json entries must be an object or array"});
}

[[nodiscard]] Expected<std::vector<foundation::io::path_alias>, PackError>
parse_cook_aliases(simdjson::dom::element root) {
    std::vector<foundation::io::path_alias> out;
    simdjson::dom::object aliases;
    const auto error = root["aliases"].get_object().get(aliases);
    if (error == simdjson::NO_SUCH_FIELD) return out;
    if (error) return std::unexpected(PackError{"cook_manifest.json aliases must be an object"});
    out.reserve(aliases.size());
    for (const auto field : aliases) {
        StrView target;
        if (field.value.get_string().get(target)) {
            return std::unexpected(PackError{"cook_manifest.json alias target must be a string"});
        }
        out.push_back({Str(field.key), Str(target)});
    }
    return out;
}

Expected<CookManifest, PackError> read_manifest(StrView json_text) {
    if (json_text.empty()) {
        return std::unexpected(PackError{"cook_manifest.json is empty"});
    }
    if (json_text.size() > kMaxCookManifestBytes) {
        return std::unexpected(PackError{"cook_manifest.json exceeds maximum supported size"});
    }
    if (json_text.find('\0') != StrView::npos) {
        return std::unexpected(PackError{"cook_manifest.json contains embedded NUL byte"});
    }

    simdjson::dom::parser parser(kMaxCookManifestBytes);
    if (const auto alloc_err = parser.allocate(json_text.size(), kMaxCookJsonDepth); alloc_err != simdjson::SUCCESS) {
        return std::unexpected(PackError{Str("failed to allocate JSON parser for cook_manifest.json: ") +
                                         simdjson::error_message(alloc_err)});
    }

    simdjson::dom::element root;
    if (const auto parse_err = parser.parse(json_text.data(), json_text.size()).get(root);
        parse_err != simdjson::SUCCESS) {
        return std::unexpected(PackError{Str("invalid cook_manifest.json: ") + simdjson::error_message(parse_err)});
    }
    if (!valid_metadata(root)) {
        return std::unexpected(PackError{"cook_manifest.json contains a duplicate key or embedded NUL"});
    }
    i64 version{};
    if (root["format_version"].get_int64().get(version) || (version != 1 && version != 2)) {
        return std::unexpected(PackError{"cook_manifest.json requires integer format_version 1 or 2"});
    }
    if (version == 2) {
        if (auto entries_ok = validate_cook_entries_v2(root); !entries_ok) {
            return std::unexpected(entries_ok.error());
        }
    }
    auto aliases = parse_cook_aliases(root);
    if (!aliases) return std::unexpected(aliases.error());
    return CookManifest{.format_version = static_cast<u32>(version), .aliases = std::move(*aliases)};
}
} // namespace

Expected<CookManifest, PackError> parse_cook_manifest(StrView json_text) {
    auto parsed = read_manifest(json_text);
    if (!parsed) return parsed;
    if (auto table = foundation::io::name_table::build_aliases(parsed->aliases); !table) {
        return std::unexpected(PackError{describe_alias_vfs_error(table.error())});
    }
    std::ranges::sort(parsed->aliases, {}, &foundation::io::path_alias::logical);
    return parsed;
}

Expected<std::shared_ptr<const foundation::io::mount>, PackError>
wrap_pack_mount(std::shared_ptr<const foundation::io::mount> provider, Opt<Str>* manifest_text, usize limit) {
    if (manifest_text) manifest_text->reset();
    if (!provider) {
        return std::unexpected(PackError{"pack mount provider is null"});
    }

    const usize read_limit = std::min(limit, kMaxCookManifestBytes);
    auto raw = foundation::io::read_text(*provider, "cook_manifest.json", read_limit);
    if (!raw) {
        const auto error = raw.error();
        if (error == foundation::io::vfs_error::not_found) return provider;
        if (error == foundation::io::vfs_error::invalid_path)
            return std::unexpected(PackError{"cook_manifest.json must be a regular file"});
        if (error == foundation::io::vfs_error::too_large)
            return std::unexpected(PackError{"cook_manifest.json exceeds maximum supported size"});
        if (error == foundation::io::vfs_error::io)
            return std::unexpected(PackError{"failed to read cook_manifest.json"});
        return std::unexpected(PackError{describe_alias_vfs_error(error)});
    }
    auto manifest = read_manifest(*raw);
    if (!manifest) {
        return std::unexpected(std::move(manifest.error()));
    }
    auto aliased = foundation::io::make_aliased_mount(std::move(provider), std::move(manifest->aliases));
    if (!aliased) {
        return std::unexpected(PackError{describe_alias_vfs_error(aliased.error())});
    }
    if (manifest_text) *manifest_text = std::move(*raw);
    return std::move(*aliased);
}

} // namespace openbof::sdk
