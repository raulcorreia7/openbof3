#include <engine/core/vfs/name_table.hpp>
#include <engine/core/vfs/vfs.hpp>

#include "pack_internal.hpp"

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <memory>
#include <simdjson.h>
#include <utility>

namespace openbof {

namespace {

constexpr usize kMaxCookManifestBytes = usize{64} * 1024u * 1024u;
constexpr usize kMaxCookJsonDepth = 64u;

// Metadata can contain nested objects, including fields this reader does not use yet.
[[nodiscard]] bool ValidMetadata(simdjson::dom::element value) {
    if (simdjson::dom::object object; value.get_object().get(object) == simdjson::SUCCESS) {
        ankerl::unordered_dense::set<StrView> seen;
        seen.reserve(object.size());
        for (const auto field : object) {
            if (field.key.contains('\0') || !seen.insert(field.key).second || !ValidMetadata(field.value)) return false;
        }
    } else if (simdjson::dom::array array; value.get_array().get(array) == simdjson::SUCCESS) {
        for (const auto item : array) {
            if (!ValidMetadata(item)) return false;
        }
    } else if (StrView str; value.get_string().get(str) == simdjson::SUCCESS) {
        return !str.contains('\0');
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

[[nodiscard]] bool ValidCookEntrySha256(simdjson::dom::object entry) {
    StrView digest;
    const auto err = entry["sha256"].get_string().get(digest);
    if (err == simdjson::NO_SUCH_FIELD) return true;
    return err == simdjson::SUCCESS && detail::IsSha256Hex(digest);
}

[[nodiscard]] Expected<void, PackError> ValidateCookEntriesV2(simdjson::dom::element root) {
    simdjson::dom::element entries;
    const auto err = root["entries"].get(entries);
    if (err == simdjson::NO_SUCH_FIELD) return {};
    if (err) return std::unexpected(PackError{"failed to read cook_manifest.json entries"});

    if (simdjson::dom::array arr; entries.get_array().get(arr) == simdjson::SUCCESS) {
        for (const auto item : arr) {
            simdjson::dom::object obj;
            if (item.get_object().get(obj) != simdjson::SUCCESS || !ValidCookEntrySha256(obj)) {
                return std::unexpected(PackError{"cook_manifest.json v2 entry has invalid sha256"});
            }
        }
        return {};
    }
    if (simdjson::dom::object obj; entries.get_object().get(obj) == simdjson::SUCCESS) {
        for (const auto field : obj) {
            StrView digest;
            simdjson::dom::object entry_obj;
            const bool ok =
                (field.value.get_string().get(digest) == simdjson::SUCCESS && detail::IsSha256Hex(digest)) ||
                (field.value.get_object().get(entry_obj) == simdjson::SUCCESS && ValidCookEntrySha256(entry_obj));
            if (!ok) {
                return std::unexpected(PackError{"cook_manifest.json v2 entry has invalid sha256"});
            }
        }
        return {};
    }
    return std::unexpected(PackError{"cook_manifest.json entries must be an object or array"});
}

[[nodiscard]] Expected<std::vector<io::PathAlias>, PackError> ParseCookAliases(simdjson::dom::element root) {
    std::vector<io::PathAlias> out;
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
    if (!ValidMetadata(root)) {
        return std::unexpected(PackError{"cook_manifest.json contains a duplicate key or embedded NUL"});
    }
    i64 version{};
    if (root["format_version"].get_int64().get(version) || (version != 1 && version != 2)) {
        return std::unexpected(PackError{"cook_manifest.json requires integer format_version 1 or 2"});
    }
    if (version == 2) {
        if (auto entries_ok = ValidateCookEntriesV2(root); !entries_ok) {
            return std::unexpected(entries_ok.error());
        }
    }
    auto aliases = ParseCookAliases(root);
    if (!aliases) return std::unexpected(aliases.error());
    return CookManifest{.format_version = static_cast<u32>(version), .aliases = std::move(*aliases)};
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

} // namespace openbof
