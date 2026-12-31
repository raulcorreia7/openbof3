#include <engine/core/json/json.hpp>
#include <engine/core/vfs/name_table.hpp>
#include <engine/core/vfs/vfs.hpp>

#include "pack.hpp"

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <limits>
#include <memory>
#include <utility>

namespace sdk {

namespace {

constexpr usize kMaxCookManifestBytes = std::numeric_limits<usize>::max();
constexpr usize kMaxCookJsonDepth = 64u;

// Metadata can contain nested objects, including fields this reader does not use yet.
[[nodiscard]] bool ValidMetadata(const core::json::Value& value, usize depth = 0u) {
    if (depth > kMaxCookJsonDepth) return false;
    if (const auto* obj = value.AsObject()) {
        ankerl::unordered_dense::set<StrView> seen;
        seen.reserve(obj->size());
        for (const auto& [k, val] : *obj) {
            if (k.contains('\0') || !seen.insert(k).second || !ValidMetadata(val, depth + 1u)) return false;
        }
    } else if (const auto* arr = value.AsArray()) {
        for (const auto& item : *arr) {
            if (!ValidMetadata(item, depth + 1u)) return false;
        }
    } else if (const auto str = value.AsString()) {
        return !str->contains('\0');
    }
    return true;
}

[[nodiscard]] Str DescribeAliasVfsError(io::VfsError err) {
    switch (err) {
    case io::VfsError::InvalidPath:
        return "cook_manifest.json contains an invalid alias path";
    case io::VfsError::Ambiguous:
        return "cook_manifest.json aliases conflict with existing mount paths";
    case io::VfsError::Corrupt:
        return "cook_manifest.json aliases contain a cycle or invalid canonical target";
    case io::VfsError::NotFound:
        return "cook_manifest.json alias target was not found";
    case io::VfsError::TooLarge:
        return "cook_manifest.json exceeds mount size limits";
    case io::VfsError::Denied:
        return "access denied while reading cook_manifest.json";
    case io::VfsError::OutOfRange:
    case io::VfsError::Io:
    case io::VfsError::Unsynced:
        return "I/O error while applying cook_manifest.json aliases";
    }
    return "failed to apply cook_manifest.json aliases";
}

constexpr StrView kInvalidSha256Error = "cook_manifest.json entry has invalid sha256";

[[nodiscard]] Expected<std::optional<Str>, PackError> ParseEntrySha256Field(const core::json::Value& obj) {
    const auto* sha_val = obj.find("sha256");
    if (sha_val == nullptr) return std::optional<Str>{std::nullopt};
    const auto sha = sha_val->AsString();
    if (!sha || !core::IsSha256Hex(*sha)) {
        return std::unexpected(PackError{Str{kInvalidSha256Error}});
    }
    return std::optional<Str>{Str{*sha}};
}

[[nodiscard]] Expected<std::vector<CookEntryDigest>, PackError> ParseCookEntriesArray(const auto& arr) {
    std::vector<CookEntryDigest> out;
    for (const auto& item : arr) {
        if (!item.IsObject()) return std::unexpected(PackError{Str{kInvalidSha256Error}});
        auto sha = ParseEntrySha256Field(item);
        if (!sha) return std::unexpected(sha.error());
        if (!sha->has_value()) continue;
        const auto* path_val = item.find("path");
        const auto path = path_val != nullptr ? path_val->AsString() : std::nullopt;
        out.push_back(CookEntryDigest{path ? Str{*path} : Str{}, std::move(**sha)});
    }
    return out;
}

[[nodiscard]] Expected<std::vector<CookEntryDigest>, PackError> ParseCookEntriesObject(const auto& obj) {
    std::vector<CookEntryDigest> out;
    for (const auto& [key, val] : obj) {
        if (const auto str = val.AsString()) {
            if (!core::IsSha256Hex(*str)) return std::unexpected(PackError{Str{kInvalidSha256Error}});
            out.push_back(CookEntryDigest{key, Str{*str}});
            continue;
        }
        if (!val.IsObject()) return std::unexpected(PackError{Str{kInvalidSha256Error}});
        auto sha = ParseEntrySha256Field(val);
        if (!sha) return std::unexpected(sha.error());
        if (sha->has_value()) out.push_back(CookEntryDigest{key, std::move(**sha)});
    }
    return out;
}

[[nodiscard]] Expected<std::vector<CookEntryDigest>, PackError> ParseCookEntries(const core::json::Value& root) {
    const auto* entries = root.find("entries");
    if (entries == nullptr) return std::vector<CookEntryDigest>{};
    if (const auto* arr = entries->AsArray()) return ParseCookEntriesArray(*arr);
    if (const auto* obj = entries->AsObject()) return ParseCookEntriesObject(*obj);
    return std::unexpected(PackError{"cook_manifest.json entries must be an object or array"});
}

[[nodiscard]] Expected<std::vector<io::PathAlias>, PackError> ParseCookAliases(const core::json::Value& root) {
    std::vector<io::PathAlias> out;
    const auto* aliases_val = root.find("aliases");
    if (aliases_val == nullptr) return out;
    const auto* aliases = aliases_val->AsObject();
    if (aliases == nullptr) return std::unexpected(PackError{"cook_manifest.json aliases must be an object"});
    out.reserve(aliases->size());
    for (const auto& [key, val] : *aliases) {
        const auto target = val.AsString();
        if (!target) {
            return std::unexpected(PackError{"cook_manifest.json alias target must be a string"});
        }
        out.push_back({key, Str{*target}});
    }
    return out;
}

Expected<CookManifest, PackError> ReadManifest(StrView json_text) {
    if (json_text.empty()) {
        return std::unexpected(PackError{"cook_manifest.json is empty"});
    }
    if (json_text.size() > kMaxCookManifestBytes) {
        return std::unexpected(PackError{"cook_manifest.json exceeds maximum supported size"});
    }
    if (json_text.find('\0') != StrView::npos) {
        return std::unexpected(PackError{"cook_manifest.json contains embedded NUL byte"});
    }

    const auto parsed = core::json::ParseText(json_text);
    if (!parsed) {
        return std::unexpected(PackError{Str("invalid cook_manifest.json: ") + parsed.error()});
    }
    if (!parsed->IsObject()) {
        return std::unexpected(PackError{"invalid cook_manifest.json: root must be an object"});
    }
    if (!ValidMetadata(*parsed)) {
        return std::unexpected(PackError{"cook_manifest.json contains a duplicate key or embedded NUL"});
    }
    const auto* fv = parsed->find("format_version");
    const auto version = (fv != nullptr && (fv->IsInt() || fv->IsUint())) ? fv->AsI64() : std::nullopt;
    if (!version || std::cmp_not_equal(*version, kCookManifestFormatVersion)) {
        return std::unexpected(PackError{"cook_manifest.json requires integer format_version 1"});
    }
    auto entries = ParseCookEntries(*parsed);
    if (!entries) {
        return std::unexpected(entries.error());
    }
    auto aliases = ParseCookAliases(*parsed);
    if (!aliases) return std::unexpected(aliases.error());
    return CookManifest{
        .format_version = static_cast<u32>(*version),
        .aliases = std::move(*aliases),
        .entries = std::move(*entries),
    };
}

} // namespace

Expected<CookManifest, PackError> ParseCookManifest(StrView json_text) {
    auto parsed = ReadManifest(json_text);
    if (!parsed) return parsed;
    if (auto table = io::NameTable::BuildAliases(parsed->aliases); !table) {
        return std::unexpected(PackError{DescribeAliasVfsError(table.error())});
    }
    std::ranges::sort(parsed->aliases, {}, &io::PathAlias::logical);
    return parsed;
}

Expected<std::shared_ptr<const io::Mount>, PackError> WrapPackMount(std::shared_ptr<const io::Mount> provider,
                                                                    Opt<Str>* manifest_text, usize limit) {
    if (manifest_text) manifest_text->reset();
    if (!provider) {
        return std::unexpected(PackError{"pack mount provider is null"});
    }

    const usize read_limit = std::min(limit, kMaxCookManifestBytes);
    auto raw = io::ReadText(*provider, "cook_manifest.json", read_limit);
    if (!raw) {
        const auto error = raw.error();
        if (error == io::VfsError::NotFound) return provider;
        if (error == io::VfsError::InvalidPath)
            return std::unexpected(PackError{"cook_manifest.json must be a regular file"});
        if (error == io::VfsError::TooLarge)
            return std::unexpected(PackError{"cook_manifest.json exceeds maximum supported size"});
        if (error == io::VfsError::Io) return std::unexpected(PackError{"failed to read cook_manifest.json"});
        return std::unexpected(PackError{DescribeAliasVfsError(error)});
    }
    auto manifest = ReadManifest(*raw);
    if (!manifest) {
        return std::unexpected(std::move(manifest.error()));
    }
    auto aliased = io::MakeAliasedMount(std::move(provider), std::move(manifest->aliases));
    if (!aliased) {
        return std::unexpected(PackError{DescribeAliasVfsError(aliased.error())});
    }
    if (manifest_text) *manifest_text = std::move(*raw);
    return std::move(*aliased);
}

} // namespace sdk
