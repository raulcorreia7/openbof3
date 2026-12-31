#include <engine/client/updater/mod_store.hpp>
#include <engine/core/json/json.hpp>
#include <engine/core/sha256.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/toml/toml.hpp>
#include <engine/core/utf8.hpp>
#include <engine/core/vfs/source.hpp>
#include <engine/core/zip/mount.hpp>
#include <engine/platform/fs/files.hpp>

#include "updater_internal.hpp"

#include <algorithm>
#include <charconv>
#include <exception>
#include <filesystem>
#include <format>
#include <fstream>
#include <limits>
#include <memory>
#include <span>
#include <system_error>
#include <utility>

namespace client::updater {
namespace {

using core::ByteSpan;
using core::c8;
using core::Expected;
using core::i64;
using core::IsAsciiAlpha;
using core::IsAsciiDigit;
using core::Opt;
using core::Span;
using core::Str;
using core::StrView;
using core::ToLowerAscii;
using core::u16;
using core::u64;
using core::u8;
using core::usize;

constexpr usize kMaxModIdChars = 64u;
constexpr usize kMaxManifestBytes = std::numeric_limits<usize>::max();
constexpr u8 kAsciiDelete = 0x7Fu;
constexpr u8 kHexAlphaBase = 10u;
constexpr u8 kNibbleShiftBits = 4u;
constexpr u8 kLowNibbleMask = 0x0Fu;
constexpr StrView kHttpsScheme = "https://";
constexpr StrView kHttpScheme = "http://";
constexpr StrView kFileScheme = "file://";
constexpr StrView kLocalhostPrefix = "localhost/";
constexpr StrView kRawGithubHost = "raw.githubusercontent.com";
constexpr StrView kModArchivePrefix = "mod-";
constexpr StrView kZipExt = ".zip";
constexpr StrView kTmpExt = ".zip.tmp";
constexpr StrView kLegacyPk4Ext = ".pk4";
constexpr StrView kUtf8Bom = "\xEF\xBB\xBF";
constexpr StrView kHexDigits = "0123456789ABCDEF";

[[nodiscard]] bool HasDisallowedUrlChars(StrView url) noexcept {
    return std::ranges::any_of(url, [](c8 ch) noexcept {
        const auto byte = static_cast<u8>(ch);
        return byte <= internal::kMinPrintableAscii || byte >= kAsciiDelete || ch == '\\' || ch == '#';
    });
}

[[nodiscard]] bool HasDisallowedTextChars(StrView text) noexcept {
    return std::ranges::any_of(text, [](c8 ch) noexcept {
        const auto byte = static_cast<u8>(ch);
        return byte < internal::kMinPrintableAscii || byte == kAsciiDelete;
    });
}

[[nodiscard]] bool HasEncodedPathTraversal(StrView url, bool strict_local) noexcept {
    const Str lower = ToLowerAscii(url);
    if (lower.find("%2e%2e") != Str::npos || lower.find("%5c") != Str::npos || lower.find("%00") != Str::npos) {
        return true;
    }
    if (strict_local && (lower.find("%2e") != Str::npos || lower.find("%2f") != Str::npos)) {
        return true;
    }
    return false;
}

[[nodiscard]] Opt<u8> ParseHexNibble(c8 ch) noexcept {
    if (IsAsciiDigit(ch)) return static_cast<u8>(ch - '0');
    if (ch >= 'a' && ch <= 'f') return static_cast<u8>(ch - 'a' + kHexAlphaBase);
    if (ch >= 'A' && ch <= 'F') return static_cast<u8>(ch - 'A' + kHexAlphaBase);
    return std::nullopt;
}

[[nodiscard]] StrView ExtractAuthority(StrView url, usize scheme_len) noexcept {
    const StrView after_scheme = url.substr(scheme_len);
    const usize host_end = after_scheme.find_first_of("/?#\\");
    return host_end == StrView::npos ? after_scheme : after_scheme.substr(0u, host_end);
}

[[nodiscard]] Opt<StrView> ExtractHostValidatingPort(StrView authority) noexcept {
    if (authority.empty() || authority.find('@') != StrView::npos) return std::nullopt;
    StrView host{};
    StrView rest{};
    if (authority.front() == '[') {
        const usize close = authority.find(']');
        if (close == StrView::npos || close == 1u) return std::nullopt;
        host = authority.substr(1u, close - 1u);
        rest = authority.substr(close + 1u);
    } else {
        const usize colon = authority.find(':');
        host = colon == StrView::npos ? authority : authority.substr(0u, colon);
        rest = colon == StrView::npos ? StrView{} : authority.substr(colon);
    }
    if (host.empty()) return std::nullopt;
    if (!rest.empty()) {
        if (rest.front() != ':' || rest.size() == 1u) return std::nullopt;
        const StrView port_sv = rest.substr(1u);
        u16 port = 0u;
        const auto [ptr, ec] = std::from_chars(port_sv.data(), port_sv.data() + port_sv.size(), port);
        if (ec != std::errc{} || ptr != port_sv.data() + port_sv.size() || port == 0u) return std::nullopt;
    }
    return host;
}

[[nodiscard]] bool IsLoopbackHost(StrView host) noexcept {
    return host == "127.0.0.1" || host == "::1" || core::EqualsIgnoreCaseAscii(host, "localhost");
}

[[nodiscard]] bool IsUnreservedUriPathChar(c8 ch) noexcept {
    return IsAsciiAlpha(ch) || IsAsciiDigit(ch) || ch == '-' || ch == '.' || ch == '_' || ch == '~' || ch == '/' ||
           ch == ':';
}

[[nodiscard]] Expected<Str, Str> ValidateFileUriAndExtractRawPath(StrView file_uri, bool allow_custom_source) {
    if (!allow_custom_source) {
        return std::unexpected(Str{"file:// mod store URL requires custom source opt-in"});
    }
    if (file_uri.find('?') != StrView::npos || HasEncodedPathTraversal(file_uri, true)) {
        return std::unexpected(Str{"file:// mod store URL contains disallowed query or encoded path characters"});
    }
    const StrView after = file_uri.substr(kFileScheme.size());
    StrView raw_path{};
    if (after.starts_with('/')) {
        raw_path = after;
    } else if (after.size() >= kLocalhostPrefix.size() &&
               core::EqualsIgnoreCaseAscii(after.substr(0u, kLocalhostPrefix.size()), kLocalhostPrefix)) {
        raw_path = after.substr(kLocalhostPrefix.size() - 1u);
    } else {
        return std::unexpected(Str{"file:// mod store URL must target local filesystem without remote host"});
    }
    if (raw_path.size() <= 1u || raw_path.front() != '/') {
        return std::unexpected(Str{"file:// mod store URL path is empty"});
    }
    return Str{raw_path};
}

[[nodiscard]] Expected<Str, Str> ReadRequiredJsonString(const core::json::Value& obj, StrView key) {
    const core::json::Value* field = obj.find(key);
    if (field == nullptr) return std::unexpected(std::format("mod catalog entry missing required field '{}'", key));
    const auto str = field->AsString();
    if (!str || str->empty()) {
        return std::unexpected(std::format("mod catalog field '{}' must be a non-empty string", key));
    }
    return Str{*str};
}

[[nodiscard]] Expected<Str, Str> ReadOptionalJsonString(const core::json::Value& obj, StrView key,
                                                        StrView fallback = {}) {
    const core::json::Value* field = obj.find(key);
    if (field == nullptr || field->IsNull()) return Str{fallback};
    const auto str = field->AsString();
    if (!str) return std::unexpected(std::format("mod catalog field '{}' must be a string", key));
    return Str{*str};
}

[[nodiscard]] Expected<bool, Str> ReadOptionalJsonBool(const core::json::Value& obj, StrView key, bool fallback) {
    const core::json::Value* field = obj.find(key);
    if (field == nullptr || field->IsNull()) return fallback;
    const auto val = field->AsBool();
    if (!val) return std::unexpected(std::format("mod catalog field '{}' must be a boolean", key));
    return *val;
}

[[nodiscard]] Expected<std::vector<Str>, Str> ReadOptionalJsonIdArray(const core::json::Value& obj, StrView mod_id,
                                                                      StrView key) {
    std::vector<Str> out{};
    const core::json::Value* field = obj.find(key);
    if (field == nullptr || field->IsNull()) return out;
    const auto* arr = field->AsArray();
    if (arr == nullptr) {
        return std::unexpected(std::format("mod '{}' field '{}' must be an array", mod_id, key));
    }
    out.reserve(arr->size());
    for (const core::json::Value& val : *arr) {
        const auto str = val.AsString();
        if (!str || !IsSafeModId(*str)) {
            return std::unexpected(std::format("mod '{}' has invalid entry in '{}'", mod_id, key));
        }
        out.emplace_back(*str);
    }
    return out;
}

[[nodiscard]] Expected<std::vector<Str>, Str> ReadOptionalJsonStringArray(const core::json::Value& obj, StrView mod_id,
                                                                          StrView key) {
    std::vector<Str> out{};
    const core::json::Value* field = obj.find(key);
    if (field == nullptr || field->IsNull()) return out;
    const auto* arr = field->AsArray();
    if (arr == nullptr) {
        return std::unexpected(std::format("mod '{}' field '{}' must be an array", mod_id, key));
    }
    out.reserve(arr->size());
    for (const core::json::Value& val : *arr) {
        const auto str = val.AsString();
        if (!str || str->empty() || HasDisallowedTextChars(*str)) {
            return std::unexpected(std::format("mod '{}' has invalid string in '{}'", mod_id, key));
        }
        out.emplace_back(*str);
    }
    return out;
}

[[nodiscard]] Expected<ModCatalogEntry, Str> ParseModCatalogJsonEntry(const core::json::Value& item, StrView base_url) {
    if (!item.IsObject()) return std::unexpected(Str{"mod catalog entry must be a JSON object"});

    ModCatalogEntry entry{};
    auto id = ReadRequiredJsonString(item, "id");
    if (!id) return std::unexpected(std::move(id.error()));
    if (!IsSafeModId(*id)) return std::unexpected(std::format("mod catalog entry has unsafe id '{}'", *id));
    entry.id = std::move(*id);

    auto name = ReadOptionalJsonString(item, "name", entry.id);
    if (!name) return std::unexpected(std::move(name.error()));
    if (name->empty() || HasDisallowedTextChars(*name)) {
        return std::unexpected(std::format("mod '{}' has invalid name", entry.id));
    }
    entry.name = std::move(*name);

    auto description = ReadOptionalJsonString(item, "description");
    if (!description) return std::unexpected(std::move(description.error()));
    if (HasDisallowedTextChars(*description)) {
        return std::unexpected(std::format("mod '{}' has invalid description", entry.id));
    }
    entry.description = std::move(*description);

    auto version = ReadRequiredJsonString(item, "version");
    if (!version) return std::unexpected(std::move(version.error()));
    if (!ParseVersion(*version)) {
        return std::unexpected(std::format("mod '{}' has invalid version '{}'", entry.id, *version));
    }
    entry.version = std::move(*version);

    auto category = ReadOptionalJsonString(item, "category");
    if (!category) return std::unexpected(std::move(category.error()));
    if (HasDisallowedTextChars(*category)) {
        return std::unexpected(std::format("mod '{}' has invalid category", entry.id));
    }
    entry.category = std::move(*category);

    const core::json::Value* url_field = item.find("download_url");
    if (url_field == nullptr) url_field = item.find("url");
    if (url_field == nullptr) {
        return std::unexpected(std::format("mod '{}' missing required field 'download_url'", entry.id));
    }
    const auto url_str = url_field->AsString();
    if (!url_str || url_str->empty()) {
        return std::unexpected(std::format("mod '{}' field 'download_url' must be a non-empty string", entry.id));
    }
    auto resolved_url = ResolveModStoreUrl(*url_str, base_url);
    if (!resolved_url) {
        return std::unexpected(std::format("mod '{}': {}", entry.id, resolved_url.error()));
    }
    entry.download_url = std::move(*resolved_url);

    auto preview = ReadOptionalJsonString(item, "preview_url");
    if (!preview) return std::unexpected(std::move(preview.error()));
    if (!preview->empty()) {
        auto resolved_preview = ResolveModStoreUrl(*preview, base_url);
        if (!resolved_preview) {
            return std::unexpected(std::format("mod '{}' preview_url: {}", entry.id, resolved_preview.error()));
        }
        entry.preview_url = std::move(*resolved_preview);
    }

    auto sha = ReadRequiredJsonString(item, "sha256");
    if (!sha) return std::unexpected(std::move(sha.error()));
    if (!IsValidSha256Hex(*sha)) {
        return std::unexpected(std::format("mod '{}' has invalid sha256 digest", entry.id));
    }
    entry.sha256 = ToLowerAscii(*sha);

    const core::json::Value* size_field = item.find("size_bytes");
    if (size_field == nullptr) size_field = item.find("bytes");
    if (size_field == nullptr) {
        return std::unexpected(std::format("mod '{}' missing required field 'size_bytes'", entry.id));
    }
    const auto size_val = size_field->AsU64();
    if (!size_val || *size_val == 0u) {
        return std::unexpected(std::format("mod '{}' size_bytes must be a positive integer", entry.id));
    }
    entry.size_bytes = *size_val;

    auto min_ver = ReadOptionalJsonString(item, "min_engine_version");
    if (!min_ver) return std::unexpected(std::move(min_ver.error()));
    if (!min_ver->empty() && !ParseVersion(*min_ver)) {
        return std::unexpected(std::format("mod '{}' has invalid min_engine_version '{}'", entry.id, *min_ver));
    }
    entry.min_engine_version = std::move(*min_ver);

    auto deps = ReadOptionalJsonIdArray(item, entry.id, "dependencies");
    if (!deps) return std::unexpected(std::move(deps.error()));
    entry.dependencies = std::move(*deps);

    auto conflicts = ReadOptionalJsonIdArray(item, entry.id, "conflicts");
    if (!conflicts) return std::unexpected(std::move(conflicts.error()));
    entry.conflicts = std::move(*conflicts);

    auto tags = ReadOptionalJsonStringArray(item, entry.id, "tags");
    if (!tags) return std::unexpected(std::move(tags.error()));
    entry.tags = std::move(*tags);

    auto def_en = ReadOptionalJsonBool(item, "default_enabled", false);
    if (!def_en) return std::unexpected(std::move(def_en.error()));
    entry.default_enabled = *def_en;

    auto restart = ReadOptionalJsonBool(item, "restart_required", false);
    if (!restart) return std::unexpected(std::move(restart.error()));
    entry.restart_required = *restart;

    auto native_flag = ReadOptionalJsonBool(item, "has_native_payload", false);
    if (!native_flag) return std::unexpected(std::move(native_flag.error()));
    entry.has_native_payload = *native_flag;

    return entry;
}

[[nodiscard]] Expected<Str, Str> ReadOptionalTomlString(const core::toml::Table& tbl, StrView key,
                                                        StrView fallback = {}) {
    const core::toml::Value* field = tbl.find(key);
    if (field == nullptr) return Str{fallback};
    const auto str = field->AsString();
    if (!str) return std::unexpected(std::format("mod catalog field '{}' must be a string", key));
    return Str{*str};
}

[[nodiscard]] Expected<bool, Str> ReadOptionalTomlBool(const core::toml::Table& tbl, StrView key, bool fallback) {
    const core::toml::Value* field = tbl.find(key);
    if (field == nullptr) return fallback;
    const auto val = field->AsBool();
    if (!val) return std::unexpected(std::format("mod catalog field '{}' must be a boolean", key));
    return *val;
}

[[nodiscard]] Expected<std::vector<Str>, Str> ReadOptionalTomlIdList(const core::toml::Table& tbl, StrView mod_id,
                                                                     StrView key, bool allow_table_keys) {
    std::vector<Str> out{};
    const core::toml::Value* field = tbl.find(key);
    if (field == nullptr) return out;
    if (const auto* arr = field->AsArray(); arr != nullptr) {
        out.reserve(arr->size());
        for (const core::toml::Value& val : *arr) {
            const auto str = val.AsString();
            if (!str || !IsSafeModId(*str)) {
                return std::unexpected(std::format("mod '{}' has invalid entry in '{}'", mod_id, key));
            }
            out.emplace_back(*str);
        }
        return out;
    }
    if (allow_table_keys) {
        if (const auto* dep_tbl = field->AsTable(); dep_tbl != nullptr) {
            out.reserve(dep_tbl->entries.size());
            for (const auto& [dep_id, unused] : dep_tbl->entries) {
                (void)unused;
                if (!IsSafeModId(dep_id)) {
                    return std::unexpected(std::format("mod '{}' has invalid dependency id '{}'", mod_id, dep_id));
                }
                out.push_back(dep_id);
            }
            return out;
        }
    }
    return std::unexpected(std::format("mod '{}' field '{}' must be an array", mod_id, key));
}

[[nodiscard]] Expected<std::vector<Str>, Str> ReadOptionalTomlStringArray(const core::toml::Table& tbl, StrView mod_id,
                                                                          StrView key) {
    std::vector<Str> out{};
    const core::toml::Value* field = tbl.find(key);
    if (field == nullptr) return out;
    const auto* arr = field->AsArray();
    if (arr == nullptr) {
        return std::unexpected(std::format("mod '{}' field '{}' must be an array", mod_id, key));
    }
    out.reserve(arr->size());
    for (const core::toml::Value& val : *arr) {
        const auto str = val.AsString();
        if (!str || str->empty() || HasDisallowedTextChars(*str)) {
            return std::unexpected(std::format("mod '{}' has invalid string in '{}'", mod_id, key));
        }
        out.emplace_back(*str);
    }
    return out;
}

[[nodiscard]] Expected<ModCatalogEntry, Str> ParseModCatalogTomlEntry(const core::toml::Table& tbl, StrView base_url) {
    ModCatalogEntry entry{};
    const auto id = tbl.GetString("id");
    if (!id || id->empty()) {
        return std::unexpected(Str{"mod catalog entry missing required field 'id'"});
    }
    if (!IsSafeModId(*id)) {
        return std::unexpected(std::format("mod catalog entry has unsafe id '{}'", *id));
    }
    entry.id = Str{*id};

    auto name = ReadOptionalTomlString(tbl, "name", entry.id);
    if (!name) return std::unexpected(std::move(name.error()));
    if (name->empty() || HasDisallowedTextChars(*name)) {
        return std::unexpected(std::format("mod '{}' has invalid name", entry.id));
    }
    entry.name = std::move(*name);

    auto description = ReadOptionalTomlString(tbl, "description");
    if (!description) return std::unexpected(std::move(description.error()));
    if (HasDisallowedTextChars(*description)) {
        return std::unexpected(std::format("mod '{}' has invalid description", entry.id));
    }
    entry.description = std::move(*description);

    auto version = ReadOptionalTomlString(tbl, "version");
    if (!version) return std::unexpected(std::move(version.error()));
    if (!version->empty() && !ParseVersion(*version)) {
        return std::unexpected(std::format("mod '{}' has invalid version '{}'", entry.id, *version));
    }
    entry.version = std::move(*version);

    auto category = ReadOptionalTomlString(tbl, "category");
    if (!category) return std::unexpected(std::move(category.error()));
    if (HasDisallowedTextChars(*category)) {
        return std::unexpected(std::format("mod '{}' has invalid category", entry.id));
    }
    entry.category = std::move(*category);

    const core::toml::Value* url_field = tbl.find("url");
    if (url_field == nullptr) url_field = tbl.find("download_url");
    if (url_field == nullptr) {
        return std::unexpected(std::format("mod '{}' missing required field 'url'", entry.id));
    }
    const auto url_str = url_field->AsString();
    if (!url_str || url_str->empty()) {
        return std::unexpected(std::format("mod '{}' field 'url' must be a non-empty string", entry.id));
    }
    auto resolved_url = ResolveModStoreUrl(*url_str, base_url);
    if (!resolved_url) {
        return std::unexpected(std::format("mod '{}': {}", entry.id, resolved_url.error()));
    }
    entry.download_url = std::move(*resolved_url);

    auto preview = ReadOptionalTomlString(tbl, "preview_url");
    if (!preview) return std::unexpected(std::move(preview.error()));
    if (!preview->empty()) {
        auto resolved_preview = ResolveModStoreUrl(*preview, base_url);
        if (!resolved_preview) {
            return std::unexpected(std::format("mod '{}' preview_url: {}", entry.id, resolved_preview.error()));
        }
        entry.preview_url = std::move(*resolved_preview);
    }

    const auto sha = tbl.GetString("sha256");
    if (!sha || !IsValidSha256Hex(*sha)) {
        return std::unexpected(std::format("mod '{}' has missing or invalid sha256 digest", entry.id));
    }
    entry.sha256 = ToLowerAscii(*sha);

    const core::toml::Value* bytes_field = tbl.find("bytes");
    if (bytes_field == nullptr) bytes_field = tbl.find("size_bytes");
    if (bytes_field == nullptr) {
        return std::unexpected(std::format("mod '{}' missing required field 'bytes'", entry.id));
    }
    const auto bytes_val = bytes_field->AsI64();
    if (!bytes_val || *bytes_val <= 0) {
        return std::unexpected(std::format("mod '{}' bytes must be a positive integer", entry.id));
    }
    entry.size_bytes = static_cast<u64>(*bytes_val);

    auto min_ver = ReadOptionalTomlString(tbl, "min_engine_version");
    if (!min_ver) return std::unexpected(std::move(min_ver.error()));
    if (!min_ver->empty() && !ParseVersion(*min_ver)) {
        return std::unexpected(std::format("mod '{}' has invalid min_engine_version '{}'", entry.id, *min_ver));
    }
    entry.min_engine_version = std::move(*min_ver);

    auto deps = ReadOptionalTomlIdList(tbl, entry.id, "dependencies", true);
    if (!deps) return std::unexpected(std::move(deps.error()));
    entry.dependencies = std::move(*deps);

    auto conflicts = ReadOptionalTomlIdList(tbl, entry.id, "conflicts", false);
    if (!conflicts) return std::unexpected(std::move(conflicts.error()));
    entry.conflicts = std::move(*conflicts);

    auto tags = ReadOptionalTomlStringArray(tbl, entry.id, "tags");
    if (!tags) return std::unexpected(std::move(tags.error()));
    entry.tags = std::move(*tags);

    auto def_en = ReadOptionalTomlBool(tbl, "default_enabled", false);
    if (!def_en) return std::unexpected(std::move(def_en.error()));
    entry.default_enabled = *def_en;

    auto restart = ReadOptionalTomlBool(tbl, "restart_required", false);
    if (!restart) return std::unexpected(std::move(restart.error()));
    entry.restart_required = *restart;

    auto native_flag = ReadOptionalTomlBool(tbl, "has_native_payload", false);
    if (!native_flag) return std::unexpected(std::move(native_flag.error()));
    entry.has_native_payload = *native_flag;

    return entry;
}

[[nodiscard]] Opt<StrView> ReadManifestString(const core::toml::Table& root, const core::toml::Table* section,
                                              StrView key) noexcept {
    if (const auto val = root.GetString(key); val && !val->empty()) return val;
    if (section != nullptr) {
        if (const auto val = section->GetString(key); val && !val->empty()) return val;
    }
    return std::nullopt;
}

void CollectArchiveModIds(const core::toml::Table& src, StrView key, std::vector<Str>& dst, bool allow_table) {
    const core::toml::Value* field = src.find(key);
    if (field == nullptr) return;
    if (const auto* arr = field->AsArray(); arr != nullptr) {
        for (const core::toml::Value& elem : *arr) {
            if (const auto s = elem.AsString(); s && IsSafeModId(*s)) dst.emplace_back(*s);
        }
        return;
    }
    if (!allow_table) return;
    if (const auto* sub = field->AsTable(); sub != nullptr) {
        for (const auto& [k, unused] : sub->entries) {
            (void)unused;
            if (IsSafeModId(k)) dst.push_back(k);
        }
    }
}

void CollectArchiveModIdsWithFallback(const core::toml::Table& root, const core::toml::Table* meta, StrView key,
                                      std::vector<Str>& dst, bool allow_table) {
    CollectArchiveModIds(root, key, dst, allow_table);
    if (meta != nullptr && dst.empty()) {
        CollectArchiveModIds(*meta, key, dst, allow_table);
    }
}

[[nodiscard]] Str ResolveManifestDisplayName(const core::toml::Table& root, const core::toml::Table* meta,
                                             const Str& fallback_id) {
    if (const auto title = ReadManifestString(root, meta, "name")) return Str{*title};
    if (const auto alt = ReadManifestString(root, meta, "title")) return Str{*alt};
    return fallback_id;
}

[[nodiscard]] Expected<ModArchiveManifest, Str> ExtractArchiveManifest(const core::toml::Table& table) {
    const core::toml::Table* pack_tbl = table.GetTable("pack");
    const core::toml::Table* mod_tbl = table.GetTable("mod");
    const core::toml::Table* meta_tbl = pack_tbl != nullptr ? pack_tbl : mod_tbl;

    const Opt<StrView> id = ReadManifestString(table, meta_tbl, "id");
    if (!id || !IsSafeModId(*id)) {
        return std::unexpected(Str{"mod archive manifest is missing a valid id"});
    }

    ModArchiveManifest manifest{};
    manifest.id = Str{*id};
    manifest.name = ResolveManifestDisplayName(table, meta_tbl, manifest.id);
    if (const auto ver = ReadManifestString(table, meta_tbl, "version")) manifest.version = Str{*ver};
    if (const auto desc = ReadManifestString(table, meta_tbl, "description")) manifest.description = Str{*desc};
    if (const auto cat = ReadManifestString(table, meta_tbl, "category")) manifest.category = Str{*cat};

    CollectArchiveModIdsWithFallback(table, meta_tbl, "dependencies", manifest.dependencies, true);
    CollectArchiveModIdsWithFallback(table, meta_tbl, "conflicts", manifest.conflicts, false);
    return manifest;
}

[[nodiscard]] Expected<void, Str> ValidateHttpsModStoreUrl(StrView url, bool allow_custom_source) {
    const StrView authority = ExtractAuthority(url, kHttpsScheme.size());
    const auto host = ExtractHostValidatingPort(authority);
    if (!host) return std::unexpected(Str{"mod store URL has invalid authority"});
    if (!allow_custom_source && !IsAllowedUpdateUrl(url, false) &&
        !core::EqualsIgnoreCaseAscii(authority, kRawGithubHost)) {
        return std::unexpected(std::format("mod store URL host '{}' requires custom source opt-in", authority));
    }
    return {};
}

[[nodiscard]] Expected<void, Str> ValidateLoopbackHttpUrl(StrView url, bool allow_custom_source) {
    const StrView authority = ExtractAuthority(url, kHttpScheme.size());
    const auto host = ExtractHostValidatingPort(authority);
    if (!host) return std::unexpected(Str{"mod store URL has invalid authority"});
    if (!IsLoopbackHost(*host)) {
        return std::unexpected(Str{"mod store URL must use https:// for remote hosts"});
    }
    if (!allow_custom_source) {
        return std::unexpected(Str{"loopback http:// mod store URL requires custom source opt-in"});
    }
    return {};
}

[[nodiscard]] bool CleanupSupersededModArchives(const std::filesystem::path& mods_path, StrView mod_id,
                                                StrView base_name) noexcept {
    bool removed_legacy = false;
    const std::filesystem::path legacy_prefixed_pk4 = mods_path / (Str{base_name} + Str{kLegacyPk4Ext});
    const std::filesystem::path legacy_plain_pk4 = mods_path / (Str{mod_id} + Str{kLegacyPk4Ext});
    const std::filesystem::path alt_plain_zip = mods_path / (Str{mod_id} + Str{kZipExt});
    for (const std::filesystem::path& pk4 : {legacy_prefixed_pk4, legacy_plain_pk4}) {
        std::error_code legacy_ec;
        if (std::filesystem::exists(pk4, legacy_ec) && !legacy_ec && std::filesystem::remove(pk4, legacy_ec) &&
            !legacy_ec) {
            removed_legacy = true;
        }
    }
    std::error_code alt_ec;
    if (std::filesystem::exists(alt_plain_zip, alt_ec) && !alt_ec) {
        (void)std::filesystem::remove(alt_plain_zip, alt_ec);
    }
    return removed_legacy;
}

[[nodiscard]] Expected<void, Str> StageAndCommitArchive(const std::filesystem::path& mods_path, StrView mod_id,
                                                        StrView archive_bytes, std::filesystem::path& target_out,
                                                        bool& removed_legacy_out) {
    std::error_code ec;
    std::filesystem::create_directories(mods_path, ec);
    if (ec) {
        return std::unexpected(std::format("failed to prepare mods directory: {}", ec.message()));
    }

    const Str base_name = Str{kModArchivePrefix} + Str{mod_id};
    const std::filesystem::path target_zip = mods_path / (base_name + Str{kZipExt});
    const std::filesystem::path temp_zip = mods_path / (base_name + Str{kTmpExt});

    auto cleanup_temp = [&]() noexcept {
        std::error_code rm_ec;
        std::filesystem::remove(temp_zip, rm_ec);
    };

    {
        std::ofstream out(temp_zip, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) {
            cleanup_temp();
            return std::unexpected(Str{"failed to create staged mod archive"});
        }
        if (!archive_bytes.empty()) {
            out.write(archive_bytes.data(), static_cast<std::streamsize>(archive_bytes.size()));
        }
        out.flush();
        if (!out.good()) {
            out.close();
            cleanup_temp();
            return std::unexpected(Str{"failed to write staged mod archive"});
        }
    }

    std::filesystem::rename(temp_zip, target_zip, ec);
    if (ec) {
        try {
            platform::ReplaceFile(target_zip, archive_bytes);
        } catch (const std::exception& ex) {
            cleanup_temp();
            return std::unexpected(std::format("failed to atomically replace mod archive: {}", ex.what()));
        }
        cleanup_temp();
    }

    removed_legacy_out = CleanupSupersededModArchives(mods_path, mod_id, base_name);
    target_out = target_zip;
    return {};
}

} // namespace

bool IsSafeModId(StrView id) noexcept {
    if (id.empty() || id.size() > kMaxModIdChars || id == "." || id == ".." || id.front() == '.' || id.back() == '.' ||
        id.find("..") != StrView::npos) {
        return false;
    }
    return std::ranges::all_of(id, [](c8 ch) noexcept {
        return (ch >= 'a' && ch <= 'z') || IsAsciiDigit(ch) || ch == '.' || ch == '_' || ch == '-';
    });
}

Expected<void, Str> ValidateModStoreUrl(StrView url, bool allow_custom_source) {
    if (url.empty()) return std::unexpected(Str{"mod store URL is empty"});
    if (HasDisallowedUrlChars(url)) {
        return std::unexpected(Str{"mod store URL contains whitespace, control characters, fragment, or backslashes"});
    }
    if (url.find("..") != StrView::npos || HasEncodedPathTraversal(url, false)) {
        return std::unexpected(Str{"mod store URL must not contain path traversal"});
    }
    if (url.starts_with(kHttpsScheme)) return ValidateHttpsModStoreUrl(url, allow_custom_source);
    if (url.starts_with(kHttpScheme)) return ValidateLoopbackHttpUrl(url, allow_custom_source);
    if (url.starts_with(kFileScheme)) {
        auto raw_path = ValidateFileUriAndExtractRawPath(url, allow_custom_source);
        if (!raw_path) return std::unexpected(std::move(raw_path.error()));
        return {};
    }
    return std::unexpected(Str{"mod store URL must use https://, loopback http://, or file://"});
}

Expected<Str, Str> ResolveModStoreUrl(StrView url, StrView base_url) {
    if (url.empty()) return std::unexpected(Str{"mod store URL is empty"});
    if (HasDisallowedUrlChars(url)) {
        return std::unexpected(Str{"mod store URL contains disallowed characters"});
    }
    if (url.find("://") != StrView::npos) {
        if (auto ok = ValidateModStoreUrl(url, true); !ok) return std::unexpected(std::move(ok.error()));
        return Str{url};
    }

    if (url.front() == '/' || url.find('?') != StrView::npos || url.find("..") != StrView::npos ||
        HasEncodedPathTraversal(url, true)) {
        return std::unexpected(std::format("relative mod store URL '{}' is unsafe", url));
    }
    StrView rel = url;
    while (rel.starts_with("./")) rel.remove_prefix(2u);
    if (rel.empty() || rel == ".") {
        return std::unexpected(Str{"relative mod store URL is empty"});
    }
    if (base_url.empty()) {
        return std::unexpected(std::format("relative mod store URL '{}' requires a catalog base URL", url));
    }

    Str norm_base{};
    if (base_url.find("://") == StrView::npos) {
        norm_base = PathToModStoreFileUri(base_url);
        if (base_url.ends_with('/') && !norm_base.ends_with('/')) norm_base.push_back('/');
    } else {
        norm_base = Str{base_url};
    }
    if (auto base_ok = ValidateModStoreUrl(norm_base, true); !base_ok) {
        return std::unexpected(std::format("invalid catalog base URL: {}", base_ok.error()));
    }
    if (const usize query_pos = norm_base.find('?'); query_pos != Str::npos) {
        norm_base.resize(query_pos);
    }

    const usize scheme_sep = norm_base.find("://");
    if (scheme_sep == Str::npos) {
        return std::unexpected(Str{"catalog base URL is missing scheme separator"});
    }
    const usize scheme_end = scheme_sep + 3u;
    const usize first_slash = norm_base.find('/', scheme_end);
    Str prefix{};
    if (norm_base.ends_with('/')) {
        prefix = norm_base;
    } else if (const usize last_slash = norm_base.rfind('/');
               first_slash != Str::npos && last_slash != Str::npos && last_slash >= first_slash) {
        prefix = norm_base.substr(0u, last_slash + 1u);
    } else {
        prefix = norm_base + "/";
    }

    Str resolved = prefix + Str{rel};
    if (auto ok = ValidateModStoreUrl(resolved, true); !ok) {
        return std::unexpected(std::move(ok.error()));
    }
    return resolved;
}

Expected<Str, Str> ResolveModStoreFileUri(StrView file_uri) {
    if (!file_uri.starts_with(kFileScheme)) {
        return std::unexpected(Str{"URI is not a file:// URI"});
    }
    if (auto ok = ValidateModStoreUrl(file_uri, true); !ok) {
        return std::unexpected(std::move(ok.error()));
    }
    auto raw_path = ValidateFileUriAndExtractRawPath(file_uri, true);
    if (!raw_path) return std::unexpected(std::move(raw_path.error()));

    Str decoded{};
    decoded.reserve(raw_path->size());
    for (usize i = 0u; i < raw_path->size(); ++i) {
        const c8 ch = (*raw_path)[i];
        if (ch != '%') {
            decoded.push_back(ch);
            continue;
        }
        if (i + 2u >= raw_path->size()) {
            return std::unexpected(Str{"malformed percent-encoding in file:// URI"});
        }
        const auto hi = ParseHexNibble((*raw_path)[i + 1u]);
        const auto lo = ParseHexNibble((*raw_path)[i + 2u]);
        if (!hi || !lo) {
            return std::unexpected(Str{"invalid hex escape in file:// URI"});
        }
        const auto byte = static_cast<u8>((*hi << kNibbleShiftBits) | *lo);
        if (byte == 0u || byte == '\\' || byte == '/') {
            return std::unexpected(Str{"disallowed decoded character in file:// URI"});
        }
        decoded.push_back(static_cast<c8>(byte));
        i += 2u;
    }

#if defined(_WIN32)
    if (decoded.size() >= 3u && decoded[0] == '/' && IsAsciiAlpha(decoded[1]) && decoded[2] == ':') {
        decoded.erase(0u, 1u);
    }
#endif
    if (internal::ContainsPathTraversal(decoded)) {
        return std::unexpected(Str{"file:// URI contains path traversal"});
    }
    return decoded;
}

Str PathToModStoreFileUri(StrView local_path) {
    std::error_code ec;
    std::filesystem::path p = core::PathFromUtf8(local_path);
    if (p.is_relative()) {
        const std::filesystem::path abs = std::filesystem::absolute(p, ec);
        if (!ec) p = abs;
    }
    const Str generic = core::PathToUtf8(p.lexically_normal());
    Str out{kFileScheme};
    if (generic.empty() || generic.front() != '/') out.push_back('/');
    for (const c8 ch : generic) {
        const c8 norm = ch == '\\' ? '/' : ch;
        if (IsUnreservedUriPathChar(norm)) {
            out.push_back(norm);
        } else {
            const auto byte = static_cast<u8>(norm);
            out.push_back('%');
            out.push_back(kHexDigits[(byte >> kNibbleShiftBits) & kLowNibbleMask]);
            out.push_back(kHexDigits[byte & kLowNibbleMask]);
        }
    }
    return out;
}

Expected<std::vector<ModCatalogEntry>, Str> ParseModCatalogToml(StrView toml_text, StrView base_url) {
    if (toml_text.find('\0') != StrView::npos) {
        return std::unexpected(Str{"invalid mod catalog TOML: embedded NUL byte"});
    }
    const auto parsed = core::toml::ParseText(toml_text);
    if (!parsed) {
        return std::unexpected(std::format("invalid mod catalog TOML: {}", parsed.error()));
    }

    const core::toml::Value* schema_val = parsed->find("schema");
    const core::toml::Value* version_val = parsed->find("version");
    if (schema_val == nullptr && version_val == nullptr) {
        return std::unexpected(Str{"mod catalog TOML must declare schema = 1"});
    }
    if (schema_val != nullptr) {
        const auto s = schema_val->AsI64();
        if (!s || *s != i64{1}) {
            return std::unexpected(Str{"unsupported mod catalog TOML schema (expected schema = 1)"});
        }
    }
    if (version_val != nullptr) {
        const auto v = version_val->AsI64();
        if (!v || *v != i64{1}) {
            return std::unexpected(Str{"unsupported mod catalog TOML version (expected version = 1)"});
        }
    }

    const core::toml::Array* raw_packs = parsed->GetArray("packs");
    if (raw_packs == nullptr) raw_packs = parsed->GetArray("mods");
    if (raw_packs == nullptr) {
        return std::unexpected(Str{"mod catalog TOML missing required [[packs]] array"});
    }

    std::vector<ModCatalogEntry> out{};
    out.reserve(raw_packs->size());
    for (const core::toml::Value& item : *raw_packs) {
        const core::toml::Table* tbl = item.AsTable();
        if (tbl == nullptr) {
            return std::unexpected(Str{"mod catalog TOML pack entry must be a table"});
        }
        auto entry = ParseModCatalogTomlEntry(*tbl, base_url);
        if (!entry) return std::unexpected(std::move(entry.error()));
        const bool duplicate =
            std::ranges::any_of(out, [&entry](const ModCatalogEntry& existing) { return existing.id == entry->id; });
        if (duplicate) {
            return std::unexpected(std::format("mod catalog contains duplicate id '{}'", entry->id));
        }
        out.push_back(std::move(*entry));
    }
    return out;
}

Expected<std::vector<ModCatalogEntry>, Str> ParseModCatalogJson(StrView json_text, StrView base_url) {
    const auto parsed = core::json::ParseText(json_text);
    if (!parsed) return std::unexpected(std::format("invalid mod catalog JSON: {}", parsed.error()));

    const core::json::Value::Array* raw_entries = nullptr;
    if (parsed->IsArray()) {
        raw_entries = parsed->AsArray();
    } else if (parsed->IsObject()) {
        const core::json::Value* field = parsed->find("mods");
        if (field == nullptr) field = parsed->find("packs");
        if (field == nullptr) field = parsed->find("entries");
        if (field != nullptr) raw_entries = field->AsArray();
    }
    if (raw_entries == nullptr) {
        return std::unexpected(Str{"mod catalog JSON must be an array or an object with a 'mods'/'packs' array"});
    }

    std::vector<ModCatalogEntry> out{};
    out.reserve(raw_entries->size());
    for (const core::json::Value& item : *raw_entries) {
        auto entry = ParseModCatalogJsonEntry(item, base_url);
        if (!entry) return std::unexpected(std::move(entry.error()));
        const bool duplicate =
            std::ranges::any_of(out, [&entry](const ModCatalogEntry& existing) { return existing.id == entry->id; });
        if (duplicate) {
            return std::unexpected(std::format("mod catalog contains duplicate id '{}'", entry->id));
        }
        out.push_back(std::move(*entry));
    }
    return out;
}

Expected<std::vector<ModCatalogEntry>, Str> ParseModCatalog(StrView text, StrView base_url) {
    StrView trimmed = text;
    if (trimmed.starts_with(kUtf8Bom)) trimmed.remove_prefix(kUtf8Bom.size());
    trimmed = core::TrimAscii(trimmed);
    if (trimmed.empty()) {
        return std::unexpected(Str{"mod catalog text is empty"});
    }
    if (trimmed.front() == '{' || trimmed.front() == '[') {
        return ParseModCatalogJson(trimmed, base_url);
    }
    return ParseModCatalogToml(trimmed, base_url);
}

Expected<ModArchiveManifest, Str> InspectModArchiveBytes(ByteSpan archive_bytes) {
    auto source = std::make_shared<io::MemorySource>(archive_bytes);
    auto mount = io::MakeZipMount(std::move(source), io::ZipLimits::ModArchive());
    if (!mount) {
        return std::unexpected(Str{"mod archive failed ZIP verification"});
    }

    auto manifest_bytes = io::ReadBoundedFromMount(**mount, "pack.toml", kMaxManifestBytes);
    if (!manifest_bytes) {
        manifest_bytes = io::ReadBoundedFromMount(**mount, "mod.toml", kMaxManifestBytes);
    }
    if (!manifest_bytes) {
        return std::unexpected(Str{"mod archive is missing readable pack.toml or mod.toml"});
    }

    const StrView manifest_text{reinterpret_cast<const c8*>(manifest_bytes->data()), manifest_bytes->size()};
    if (manifest_text.find('\0') != StrView::npos) {
        return std::unexpected(Str{"mod archive manifest contains embedded NUL byte"});
    }
    const auto parsed = core::toml::ParseText(manifest_text);
    if (!parsed) {
        return std::unexpected(std::format("mod archive manifest is invalid TOML: {}", parsed.error()));
    }
    return ExtractArchiveManifest(*parsed);
}

ModStoreSummary ComputeModStoreSummary(Span<const InstalledModInfo> installed, Span<const ModCatalogEntry> catalog,
                                       StrView category_filter) {
    ModStoreSummary summary{};
    summary.updatable_ids.reserve(installed.size());

    if (category_filter.empty()) {
        summary.installed_count = installed.size();
    }

    for (const ModCatalogEntry& entry : catalog) {
        if (!category_filter.empty() && !core::EqualsIgnoreCaseAscii(entry.category, category_filter)) continue;
        const auto it =
            std::ranges::find_if(installed, [&](const InstalledModInfo& mod) { return mod.id == entry.id; });
        if (it == installed.end()) continue;
        if (!category_filter.empty()) ++summary.installed_count;
        const bool has_semvers =
            !entry.version.empty() && !it->version.empty() && ParseVersion(entry.version) && ParseVersion(it->version);
        const bool newer = has_semvers ? (CompareVersions(entry.version, it->version) > 0)
                                       : (!entry.sha256.empty() && !it->sha256.empty() &&
                                          !ConstantTimeSha256HexEqual(entry.sha256, it->sha256));
        if (newer) {
            summary.updatable_ids.push_back(entry.id);
        }
    }

    summary.update_available_count = summary.updatable_ids.size();
    return summary;
}

Expected<ModInstallOutcome, Str> InstallVerifiedMod(const ModCatalogEntry& entry, StrView mods_dir,
                                                    const UpdateFetchFn& fetch_fn, u64 request_gen, u64 active_gen,
                                                    bool allow_custom_source) {
    if (request_gen != active_gen) {
        return std::unexpected(Str{"mod install cancelled: stale request generation"});
    }
    if (entry.has_native_payload) {
        return std::unexpected(std::format("mod '{}' rejected: native payloads are not allowed", entry.id));
    }
    if (!IsSafeModId(entry.id)) {
        return std::unexpected(std::format("mod install rejected: unsafe id '{}'", entry.id));
    }
    if (mods_dir.empty()) {
        return std::unexpected(Str{"mod install rejected: mods directory path is empty"});
    }
    if (entry.size_bytes == 0u) {
        return std::unexpected(std::format("mod '{}' size_bytes must be positive", entry.id));
    }
    if (!IsValidSha256Hex(entry.sha256)) {
        return std::unexpected(std::format("mod '{}' has invalid expected sha256", entry.id));
    }
    if (auto valid_url = ValidateModStoreUrl(entry.download_url, allow_custom_source); !valid_url) {
        return std::unexpected(std::move(valid_url.error()));
    }
    if (!fetch_fn) {
        return std::unexpected(Str{"mod install requires a fetch callback"});
    }

    const usize max_fetch = static_cast<usize>(std::min<u64>(entry.size_bytes, std::numeric_limits<usize>::max()));
    const UpdateFetchResponse resp = fetch_fn(entry.download_url, max_fetch);
    if (!resp.ok) {
        const StrView detail = resp.error.empty() ? StrView{"fetch failed"} : StrView{resp.error};
        return std::unexpected(std::format("mod '{}' download failed: {}", entry.id, detail));
    }
    if (resp.truncated) {
        return std::unexpected(std::format("mod '{}' download was truncated", entry.id));
    }
    for (const Str& hop : resp.redirect_chain) {
        if (auto hop_ok = ValidateModStoreUrl(hop, allow_custom_source); !hop_ok) {
            return std::unexpected(std::format("mod '{}' redirect rejected: {}", entry.id, hop_ok.error()));
        }
    }
    if (!resp.final_url.empty()) {
        if (auto final_ok = ValidateModStoreUrl(resp.final_url, allow_custom_source); !final_ok) {
            return std::unexpected(std::format("mod '{}' final URL rejected: {}", entry.id, final_ok.error()));
        }
    }
    if (static_cast<u64>(resp.body.size()) != entry.size_bytes) {
        return std::unexpected(std::format("mod '{}' downloaded size {} does not match expected {}", entry.id,
                                           resp.body.size(), entry.size_bytes));
    }

    const ByteSpan payload = std::as_bytes(std::span{resp.body.data(), resp.body.size()});
    if (!VerifySha256Hex(payload, entry.sha256)) {
        return std::unexpected(std::format("mod '{}' SHA-256 verification failed", entry.id));
    }
    const auto manifest = InspectModArchiveBytes(payload);
    if (!manifest) {
        return std::unexpected(std::move(manifest.error()));
    }
    if (manifest->id != entry.id) {
        return std::unexpected(std::format("mod archive manifest id mismatch for '{}'", entry.id));
    }

    std::filesystem::path installed_path;
    bool removed_legacy_pk4 = false;
    const std::filesystem::path mods_path = core::PathFromUtf8(mods_dir);
    if (auto committed = StageAndCommitArchive(mods_path, entry.id, resp.body, installed_path, removed_legacy_pk4);
        !committed) {
        return std::unexpected(std::move(committed.error()));
    }

    ModInstallOutcome outcome{};
    outcome.id = entry.id;
    outcome.installed_path = core::PathToUtf8(installed_path);
    outcome.sha256 = ToLowerAscii(entry.sha256);
    outcome.removed_legacy_pk4 = removed_legacy_pk4;
    return outcome;
}

} // namespace client::updater
