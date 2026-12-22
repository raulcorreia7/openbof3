#include "pack_internal.hpp"
#include "pack_toml_internal.hpp"

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <utility>

namespace openbof {

namespace {

[[nodiscard]] Expected<PackKind, PackError> parse_pack_kind(StrView text) {
    if (text == "base") return PackKind::Base;
    if (text == "dlc") return PackKind::Dlc;
    if (text == "mod") return PackKind::Mod;
    if (text == "total_conversion") return PackKind::TotalConversion;
    return std::unexpected(PackError{"unknown pack kind: " + Str(text)});
}

[[nodiscard]] Expected<StrView, PackError> read_string_with_fallback(const toml::table& section, StrView primary,
                                                                     StrView fallback, StrView error_msg) {
    if (const auto value = section[primary].value<StrView>()) return *value;
    if (const auto value = section[fallback].value<StrView>()) return *value;
    return std::unexpected(PackError{Str(error_msg)});
}

[[nodiscard]] Expected<io::version, PackError> parse_required_sdk_version(const toml::table& section) {
    auto sdk_ver_str = read_string_with_fallback(section, "sdk_api_version", "requires_sdk",
                                                 "pack manifest missing required 'sdk_api_version' / 'requires_sdk'");
    if (!sdk_ver_str) return std::unexpected(sdk_ver_str.error());
    return detail::parse_semver(*sdk_ver_str, "sdk_api_version");
}

[[nodiscard]] Expected<PackKind, PackError> parse_required_pack_kind(const toml::table& section) {
    auto kind_str =
        read_string_with_fallback(section, "kind", "type", "pack manifest missing required 'kind' / 'type'");
    if (!kind_str) return std::unexpected(kind_str.error());
    return parse_pack_kind(*kind_str);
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
    auto caps = detail::parse_string_array(tbl, "capabilities");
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
    if (!digest || !digest->starts_with(kPrefix) || !detail::is_sha256_hex(digest->substr(kPrefix.size()))) {
        return std::unexpected(PackError{"'content_digest' must be 'sha256:' followed by 64 lowercase hex chars"});
    }
    return Str(*digest);
}

[[nodiscard]] Expected<void, PackError> parse_pack_relations(const toml::table& root, const toml::table& section,
                                                             PackManifest& manifest) {
    auto deps = detail::parse_dependencies(root, section);
    if (!deps) return std::unexpected(deps.error());

    auto load_after = detail::parse_string_array(section, "load_after");
    if (!load_after) return std::unexpected(load_after.error());

    auto conflicts = detail::parse_string_array(section, "conflicts");
    if (!conflicts) return std::unexpected(conflicts.error());

    auto replaces = detail::parse_string_array(section, "replaces");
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
    auto ver = detail::parse_semver(*ver_str, "version");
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

} // namespace openbof
