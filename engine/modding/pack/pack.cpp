#include "pack_internal.hpp"
#include "pack_toml_internal.hpp"

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <utility>

namespace openbof {

namespace {

[[nodiscard]] Expected<PackKind, PackError> ParsePackKind(StrView text) {
    if (text == "base") return PackKind::Base;
    if (text == "dlc") return PackKind::Dlc;
    if (text == "mod") return PackKind::Mod;
    if (text == "total_conversion") return PackKind::TotalConversion;
    return std::unexpected(PackError{"unknown pack kind: " + Str(text)});
}

[[nodiscard]] Expected<StrView, PackError> ReadStringWithFallback(const toml::table& section, StrView primary,
                                                                  StrView fallback, StrView error_msg) {
    if (const auto value = section[primary].value<StrView>()) return *value;
    if (const auto value = section[fallback].value<StrView>()) return *value;
    return std::unexpected(PackError{Str(error_msg)});
}

[[nodiscard]] Expected<io::Version, PackError> ParseRequiredSdkVersion(const toml::table& section) {
    auto sdk_ver_str = ReadStringWithFallback(section, "sdk_api_version", "requires_sdk",
                                              "pack manifest missing required 'sdk_api_version' / 'requires_sdk'");
    if (!sdk_ver_str) return std::unexpected(sdk_ver_str.error());
    return detail::ParseSemver(*sdk_ver_str, "sdk_api_version");
}

[[nodiscard]] Expected<PackKind, PackError> ParseRequiredPackKind(const toml::table& section) {
    auto kind_str = ReadStringWithFallback(section, "kind", "type", "pack manifest missing required 'kind' / 'type'");
    if (!kind_str) return std::unexpected(kind_str.error());
    return ParsePackKind(*kind_str);
}

[[nodiscard]] bool IsCapabilityChar(char ch) noexcept {
    return (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_' || ch == '.' || ch == '-';
}

[[nodiscard]] Expected<u32, PackError> ParseFormatVersion(const toml::table& root, const toml::table& section) {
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

[[nodiscard]] Expected<std::vector<Str>, PackError> ParseCapabilities(const toml::table& tbl) {
    auto caps = detail::ParseStringArray(tbl, "capabilities");
    if (!caps) return std::unexpected(caps.error());

    ankerl::unordered_dense::set<StrView> seen;
    seen.reserve(caps->size());
    for (const Str& cap : *caps) {
        if (!std::ranges::all_of(cap, IsCapabilityChar)) {
            return std::unexpected(PackError{"invalid capability identifier '" + cap + "'"});
        }
        if (!seen.insert(cap).second) {
            return std::unexpected(PackError{"duplicate capability identifier '" + cap + "'"});
        }
    }
    return caps;
}

[[nodiscard]] Expected<Str, PackError> ParseContentDigest(const toml::table& tbl) {
    const toml::node* node = tbl.get("content_digest");
    if (node == nullptr) return Str{};

    const auto digest = node->value<StrView>();
    constexpr StrView kPrefix = "sha256:";
    if (!digest || !digest->starts_with(kPrefix) || !detail::IsSha256Hex(digest->substr(kPrefix.size()))) {
        return std::unexpected(PackError{"'content_digest' must be 'sha256:' followed by 64 lowercase hex chars"});
    }
    return Str(*digest);
}

[[nodiscard]] Expected<void, PackError> ParsePackRelations(const toml::table& root, const toml::table& section,
                                                           PackManifest& manifest) {
    auto deps = detail::ParseDependencies(root, section);
    if (!deps) return std::unexpected(deps.error());

    auto load_after = detail::ParseStringArray(section, "load_after");
    if (!load_after) return std::unexpected(load_after.error());

    auto conflicts = detail::ParseStringArray(section, "conflicts");
    if (!conflicts) return std::unexpected(conflicts.error());

    auto replaces = detail::ParseStringArray(section, "replaces");
    if (!replaces) return std::unexpected(replaces.error());

    manifest.dependencies = std::move(*deps);
    manifest.load_after = std::move(*load_after);
    manifest.conflicts = std::move(*conflicts);
    manifest.replaces = std::move(*replaces);
    return {};
}

[[nodiscard]] Expected<void, PackError> ParsePackV2Fields(const toml::table& root, const toml::table& section,
                                                          PackManifest& manifest) {
    auto format_version = ParseFormatVersion(root, section);
    if (!format_version) return std::unexpected(format_version.error());

    auto capabilities = ParseCapabilities(section);
    if (!capabilities) return std::unexpected(capabilities.error());

    auto content_digest = ParseContentDigest(section);
    if (!content_digest) return std::unexpected(content_digest.error());

    manifest.format_version = *format_version;
    manifest.capabilities = std::move(*capabilities);
    manifest.content_digest = std::move(*content_digest);
    return {};
}

} // namespace

Expected<PackManifest, PackError> ParsePackManifest(StrView toml_text) {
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
    auto ver = detail::ParseSemver(*ver_str, "version");
    if (!ver) return std::unexpected(ver.error());

    auto sdk_ver = ParseRequiredSdkVersion(*section);
    if (!sdk_ver) return std::unexpected(sdk_ver.error());

    auto kind = ParseRequiredPackKind(*section);
    if (!kind) return std::unexpected(kind.error());

    PackManifest manifest{};
    manifest.id = Str(*id);
    manifest.version = *ver;
    manifest.sdk_api_version = *sdk_ver;
    manifest.kind = *kind;

    if (auto rel = ParsePackRelations(root, *section, manifest); !rel) {
        return std::unexpected(rel.error());
    }
    if (auto v2 = ParsePackV2Fields(root, *section, manifest); !v2) {
        return std::unexpected(v2.error());
    }
    return manifest;
}

} // namespace openbof
