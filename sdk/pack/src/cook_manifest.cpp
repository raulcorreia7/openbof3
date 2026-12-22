#include <engine/base/io/name_table.hpp>
#include <engine/base/io/vfs.hpp>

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

[[nodiscard]] Str describe_alias_vfs_error(io::vfs_error err) {
    switch (err) {
    case io::vfs_error::invalid_path:
        return "cook_manifest.json contains an invalid alias path";
    case io::vfs_error::ambiguous:
        return "cook_manifest.json aliases conflict with existing mount paths";
    case io::vfs_error::corrupt:
        return "cook_manifest.json aliases contain a cycle or invalid canonical target";
    case io::vfs_error::not_found:
        return "cook_manifest.json alias target was not found";
    case io::vfs_error::too_large:
        return "cook_manifest.json exceeds mount size limits";
    case io::vfs_error::denied:
        return "access denied while reading cook_manifest.json";
    case io::vfs_error::out_of_range:
    case io::vfs_error::io:
    case io::vfs_error::unsynced:
        return "I/O error while applying cook_manifest.json aliases";
    }
    return "failed to apply cook_manifest.json aliases";
}

[[nodiscard]] bool valid_cook_entry_sha256(simdjson::dom::object entry) {
    StrView digest;
    const auto err = entry["sha256"].get_string().get(digest);
    if (err == simdjson::NO_SUCH_FIELD) return true;
    return err == simdjson::SUCCESS && detail::is_sha256_hex(digest);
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
            const bool ok = (field.value.is_string() && detail::is_sha256_hex(field.value.get_string().value())) ||
                            (field.value.is_object() && valid_cook_entry_sha256(field.value.get_object().value()));
            if (!ok) {
                return std::unexpected(PackError{"cook_manifest.json v2 entry has invalid sha256"});
            }
        }
        return {};
    }
    return std::unexpected(PackError{"cook_manifest.json entries must be an object or array"});
}

[[nodiscard]] Expected<std::vector<io::path_alias>, PackError> parse_cook_aliases(simdjson::dom::element root) {
    std::vector<io::path_alias> out;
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
    if (auto table = io::name_table::build_aliases(parsed->aliases); !table) {
        return std::unexpected(PackError{describe_alias_vfs_error(table.error())});
    }
    std::ranges::sort(parsed->aliases, {}, &io::path_alias::logical);
    return parsed;
}

Expected<std::shared_ptr<const io::mount>, PackError> wrap_pack_mount(std::shared_ptr<const io::mount> provider,
                                                                      Opt<Str>* manifest_text, usize limit) {
    if (manifest_text) manifest_text->reset();
    if (!provider) {
        return std::unexpected(PackError{"pack mount provider is null"});
    }

    const usize read_limit = std::min(limit, kMaxCookManifestBytes);
    auto raw = io::read_text(*provider, "cook_manifest.json", read_limit);
    if (!raw) {
        const auto error = raw.error();
        if (error == io::vfs_error::not_found) return provider;
        if (error == io::vfs_error::invalid_path)
            return std::unexpected(PackError{"cook_manifest.json must be a regular file"});
        if (error == io::vfs_error::too_large)
            return std::unexpected(PackError{"cook_manifest.json exceeds maximum supported size"});
        if (error == io::vfs_error::io) return std::unexpected(PackError{"failed to read cook_manifest.json"});
        return std::unexpected(PackError{describe_alias_vfs_error(error)});
    }
    auto manifest = read_manifest(*raw);
    if (!manifest) {
        return std::unexpected(std::move(manifest.error()));
    }
    auto aliased = io::make_aliased_mount(std::move(provider), std::move(manifest->aliases));
    if (!aliased) {
        return std::unexpected(PackError{describe_alias_vfs_error(aliased.error())});
    }
    if (manifest_text) *manifest_text = std::move(*raw);
    return std::move(*aliased);
}

} // namespace openbof
