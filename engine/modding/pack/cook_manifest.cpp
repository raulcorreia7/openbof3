#include <engine/core/raii/unique_resource.hpp>
#include <engine/core/vfs/name_table.hpp>
#include <engine/core/vfs/vfs.hpp>

#include "pack_internal.hpp"

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <memory>
#include <utility>
#include <yyjson.h>

namespace openbof {

namespace {

constexpr usize kMaxCookManifestBytes = usize{64} * 1024u * 1024u;
constexpr usize kMaxCookJsonDepth = 64u;

// Metadata can contain nested objects, including fields this reader does not use yet.
[[nodiscard]] bool ValidMetadata(yyjson_val* value, usize depth = 0u) {
    if (value == nullptr || depth > kMaxCookJsonDepth) return false;
    if (yyjson_is_obj(value)) {
        ankerl::unordered_dense::set<StrView> seen;
        seen.reserve(yyjson_obj_size(value));
        usize idx = 0;
        usize max = 0;
        yyjson_val* key = nullptr;
        yyjson_val* val = nullptr;
        yyjson_obj_foreach(value, idx, max, key, val) {
            const StrView k{yyjson_get_str(key), yyjson_get_len(key)};
            if (k.contains('\0') || !seen.insert(k).second || !ValidMetadata(val, depth + 1u)) return false;
        }
    } else if (yyjson_is_arr(value)) {
        usize idx = 0;
        usize max = 0;
        yyjson_val* item = nullptr;
        yyjson_arr_foreach(value, idx, max, item) {
            if (!ValidMetadata(item, depth + 1u)) return false;
        }
    } else if (yyjson_is_str(value)) {
        const StrView str{yyjson_get_str(value), yyjson_get_len(value)};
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

[[nodiscard]] bool ValidCookEntrySha256(yyjson_val* entry) {
    yyjson_val* sha_val = yyjson_obj_get(entry, "sha256");
    if (sha_val == nullptr) return true;
    if (!yyjson_is_str(sha_val)) return false;
    return detail::IsSha256Hex(StrView{yyjson_get_str(sha_val), yyjson_get_len(sha_val)});
}

[[nodiscard]] Expected<void, PackError> ValidateCookEntriesV2(yyjson_val* root) {
    yyjson_val* entries = yyjson_obj_get(root, "entries");
    if (entries == nullptr) return {};

    if (yyjson_is_arr(entries)) {
        usize idx = 0;
        usize max = 0;
        yyjson_val* item = nullptr;
        yyjson_arr_foreach(entries, idx, max, item) {
            if (!yyjson_is_obj(item) || !ValidCookEntrySha256(item)) {
                return std::unexpected(PackError{"cook_manifest.json v2 entry has invalid sha256"});
            }
        }
        return {};
    }
    if (yyjson_is_obj(entries)) {
        usize idx = 0;
        usize max = 0;
        yyjson_val* key = nullptr;
        yyjson_val* val = nullptr;
        yyjson_obj_foreach(entries, idx, max, key, val) {
            (void)key;
            const bool ok =
                (yyjson_is_str(val) && detail::IsSha256Hex(StrView{yyjson_get_str(val), yyjson_get_len(val)})) ||
                (yyjson_is_obj(val) && ValidCookEntrySha256(val));
            if (!ok) {
                return std::unexpected(PackError{"cook_manifest.json v2 entry has invalid sha256"});
            }
        }
        return {};
    }
    return std::unexpected(PackError{"cook_manifest.json entries must be an object or array"});
}

[[nodiscard]] Expected<std::vector<io::PathAlias>, PackError> ParseCookAliases(yyjson_val* root) {
    std::vector<io::PathAlias> out;
    yyjson_val* aliases = yyjson_obj_get(root, "aliases");
    if (aliases == nullptr) return out;
    if (!yyjson_is_obj(aliases)) return std::unexpected(PackError{"cook_manifest.json aliases must be an object"});
    out.reserve(yyjson_obj_size(aliases));
    usize idx = 0;
    usize max = 0;
    yyjson_val* key = nullptr;
    yyjson_val* val = nullptr;
    yyjson_obj_foreach(aliases, idx, max, key, val) {
        if (!yyjson_is_str(val)) {
            return std::unexpected(PackError{"cook_manifest.json alias target must be a string"});
        }
        out.push_back({Str{yyjson_get_str(key), yyjson_get_len(key)}, Str{yyjson_get_str(val), yyjson_get_len(val)}});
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

    yyjson_read_err err{};
    auto doc = core::raii::MakeUniqueResource(
        yyjson_read_opts(const_cast<char*>(json_text.data()), json_text.size(), YYJSON_READ_NOFLAG, nullptr, &err),
        [](yyjson_doc* d) noexcept { yyjson_doc_free(d); });
    if (!doc) {
        return std::unexpected(
            PackError{Str("invalid cook_manifest.json: ") + (err.msg != nullptr ? err.msg : "parse error")});
    }
    yyjson_val* root = yyjson_doc_get_root(doc.Get());
    if (root == nullptr || !yyjson_is_obj(root)) {
        return std::unexpected(PackError{"invalid cook_manifest.json: root must be an object"});
    }
    if (!ValidMetadata(root)) {
        return std::unexpected(PackError{"cook_manifest.json contains a duplicate key or embedded NUL"});
    }
    yyjson_val* fv = yyjson_obj_get(root, "format_version");
    i64 version = 0;
    bool has_version = false;
    if (fv != nullptr && yyjson_is_uint(fv)) {
        version = static_cast<i64>(yyjson_get_uint(fv));
        has_version = true;
    } else if (fv != nullptr && yyjson_is_sint(fv)) {
        version = static_cast<i64>(yyjson_get_sint(fv));
        has_version = true;
    }
    if (!has_version || (version != 1 && version != 2)) {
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
