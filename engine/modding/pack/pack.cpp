#include "internal.hpp"
#include "toml_internal.hpp"

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <utility>

namespace sdk {

namespace {

[[nodiscard]] Expected<PackKind, PackError> ParsePackKind(StrView text) {
    if (text == "base") return PackKind::Base;
    if (text == "dlc") return PackKind::Dlc;
    if (text == "mod") return PackKind::Mod;
    if (text == "total_conversion") return PackKind::TotalConversion;
    return std::unexpected(PackError{"unknown pack kind: " + Str(text)});
}

[[nodiscard]] Expected<StrView, PackError> ReadStringWithFallback(const core::toml::Table& section, StrView primary,
                                                                  StrView fallback, StrView error_msg) {
    if (const auto value = section.GetString(primary)) return *value;
    if (const auto value = section.GetString(fallback)) return *value;
    return std::unexpected(PackError{Str(error_msg)});
}

[[nodiscard]] Expected<io::Version, PackError> ParseRequiredSdkVersion(const core::toml::Table& section) {
    auto sdk_ver_str = ReadStringWithFallback(section, "sdk_api_version", "requires_sdk",
                                              "pack manifest missing required 'sdk_api_version' / 'requires_sdk'");
    if (!sdk_ver_str) return std::unexpected(sdk_ver_str.error());
    return detail::ParseSemver(*sdk_ver_str, "sdk_api_version");
}

[[nodiscard]] Expected<PackKind, PackError> ParseRequiredPackKind(const core::toml::Table& section) {
    auto kind_str = ReadStringWithFallback(section, "kind", "type", "pack manifest missing required 'kind' / 'type'");
    if (!kind_str) return std::unexpected(kind_str.error());
    return ParsePackKind(*kind_str);
}

[[nodiscard]] bool IsCapabilityChar(char ch) noexcept {
    return (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_' || ch == '.' || ch == '-';
}

[[nodiscard]] Expected<u32, PackError> ParseFormatVersion(const core::toml::Table& root,
                                                          const core::toml::Table& section) {
    const core::toml::Value* node = section.find("format_version");
    if (node == nullptr && &root != &section) {
        node = root.find("format_version");
    }
    if (node == nullptr) return kPackFormatVersion;

    const auto integer = node->AsI64();
    if (!integer) {
        return std::unexpected(PackError{"'format_version' must be integer 1"});
    }
    if (std::cmp_not_equal(*integer, kPackFormatVersion)) {
        return std::unexpected(PackError{"unsupported pack 'format_version'; expected 1"});
    }
    return kPackFormatVersion;
}

[[nodiscard]] Expected<std::vector<Str>, PackError> ParseCapabilities(const core::toml::Table& tbl) {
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

[[nodiscard]] Expected<Str, PackError> ParseContentDigest(const core::toml::Table& tbl) {
    const core::toml::Value* node = tbl.find("content_digest");
    if (node == nullptr) return Str{};

    const auto digest = node->AsString();
    constexpr StrView kPrefix = "sha256:";
    if (!digest || !digest->starts_with(kPrefix) || !detail::IsSha256Hex(digest->substr(kPrefix.size()))) {
        return std::unexpected(PackError{"'content_digest' must be 'sha256:' followed by 64 lowercase hex chars"});
    }
    return Str(*digest);
}

[[nodiscard]] Expected<void, PackError> ParsePackRelations(const core::toml::Table& root,
                                                           const core::toml::Table& section, PackManifest& manifest) {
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

} // namespace

Expected<PackManifest, PackError> ParsePackManifest(StrView toml_text) {
    auto parsed = core::toml::ParseText(toml_text);
    if (!parsed) {
        return std::unexpected(PackError{std::move(parsed.error())});
    }
    const core::toml::Table& root = *parsed;

    const core::toml::Table* section = &root;
    if (const core::toml::Table* pack_tbl = root.GetTable("pack")) {
        section = pack_tbl;
    }

    const auto id = section->GetString("id");
    if (!id || id->empty()) {
        return std::unexpected(PackError{"pack manifest missing required non-empty 'id'"});
    }

    const auto ver_str = section->GetString("version");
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
    auto format_version = ParseFormatVersion(root, *section);
    if (!format_version) return std::unexpected(format_version.error());
    auto capabilities = ParseCapabilities(*section);
    if (!capabilities) return std::unexpected(capabilities.error());
    auto content_digest = ParseContentDigest(*section);
    if (!content_digest) return std::unexpected(content_digest.error());

    manifest.format_version = *format_version;
    manifest.capabilities = std::move(*capabilities);
    manifest.content_digest = std::move(*content_digest);
    return manifest;
}

} // namespace sdk
