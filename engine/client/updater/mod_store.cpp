#include <engine/client/updater/mod_store.hpp>
#include <engine/core/json/json.hpp>
#include <engine/core/sha256.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/toml/toml.hpp>
#include <engine/core/vfs/source.hpp>
#include <engine/core/zip/mount.hpp>
#include <engine/platform/fs/files.hpp>

#include "updater_internal.hpp"

#include <algorithm>
#include <exception>
#include <filesystem>
#include <format>
#include <fstream>
#include <memory>
#include <span>
#include <system_error>
#include <utility>

namespace client::updater {
namespace {

using core::ByteSpan;
using core::c8;
using core::Expected;
using core::IsAsciiDigit;
using core::Opt;
using core::Span;
using core::Str;
using core::StrView;
using core::ToLowerAscii;
using core::u64;
using core::u8;
using core::usize;

constexpr usize kMaxModIdChars = 64u;
constexpr usize kMaxManifestBytes = 256u * core::kBytesPerKiB;
constexpr u8 kAsciiDelete = 0x7Fu;
constexpr StrView kHttpsScheme = "https://";
constexpr StrView kRawGithubHost = "raw.githubusercontent.com";
constexpr StrView kModArchivePrefix = "mod-";
constexpr StrView kZipExt = ".zip";
constexpr StrView kTmpExt = ".zip.tmp";
constexpr StrView kLegacyPk4Ext = ".pk4";

[[nodiscard]] bool IsSafeModId(StrView id) noexcept {
    if (id.empty() || id.size() > kMaxModIdChars || id == "." || id == ".." || id.find("..") != StrView::npos) {
        return false;
    }
    return std::ranges::all_of(id, [](c8 ch) noexcept {
        return (ch >= 'a' && ch <= 'z') || IsAsciiDigit(ch) || ch == '.' || ch == '_' || ch == '-';
    });
}

[[nodiscard]] bool HasDisallowedUrlChars(StrView url) noexcept {
    return std::ranges::any_of(url, [](c8 ch) noexcept {
        const auto byte = static_cast<u8>(ch);
        return byte <= internal::kMinPrintableAscii || byte >= kAsciiDelete || ch == '\\';
    });
}

[[nodiscard]] StrView ExtractAuthority(StrView https_url) noexcept {
    const StrView after_scheme = https_url.substr(kHttpsScheme.size());
    const usize host_end = after_scheme.find_first_of("/?#\\");
    return host_end == StrView::npos ? after_scheme : after_scheme.substr(0u, host_end);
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

[[nodiscard]] Expected<ModCatalogEntry, Str> ParseModCatalogEntry(const core::json::Value& item) {
    if (!item.IsObject()) return std::unexpected(Str{"mod catalog entry must be a JSON object"});

    ModCatalogEntry entry{};
    auto id = ReadRequiredJsonString(item, "id");
    if (!id) return std::unexpected(std::move(id.error()));
    if (!IsSafeModId(*id)) return std::unexpected(std::format("mod catalog entry has unsafe id '{}'", *id));
    entry.id = std::move(*id);

    auto name = ReadOptionalJsonString(item, "name", entry.id);
    if (!name) return std::unexpected(std::move(name.error()));
    entry.name = std::move(*name);

    auto version = ReadRequiredJsonString(item, "version");
    if (!version) return std::unexpected(std::move(version.error()));
    if (!ParseVersion(*version)) {
        return std::unexpected(std::format("mod '{}' has invalid version '{}'", entry.id, *version));
    }
    entry.version = std::move(*version);

    auto category = ReadOptionalJsonString(item, "category");
    if (!category) return std::unexpected(std::move(category.error()));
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
    if (auto valid_url = ValidateModStoreUrl(*url_str, true); !valid_url) {
        return std::unexpected(std::format("mod '{}': {}", entry.id, valid_url.error()));
    }
    entry.download_url = Str{*url_str};

    auto sha = ReadRequiredJsonString(item, "sha256");
    if (!sha) return std::unexpected(std::move(sha.error()));
    if (!IsValidSha256Hex(*sha)) {
        return std::unexpected(std::format("mod '{}' has invalid sha256 digest", entry.id));
    }
    entry.sha256 = ToLowerAscii(*sha);

    const core::json::Value* size_field = item.find("size_bytes");
    if (size_field == nullptr) {
        return std::unexpected(std::format("mod '{}' missing required field 'size_bytes'", entry.id));
    }
    const auto size_val = size_field->AsU64();
    if (!size_val || *size_val == 0u || *size_val > kModStoreMaxDownloadBytes) {
        return std::unexpected(
            std::format("mod '{}' size_bytes must be within 1..{}", entry.id, kModStoreMaxDownloadBytes));
    }
    entry.size_bytes = *size_val;

    auto min_ver = ReadOptionalJsonString(item, "min_engine_version");
    if (!min_ver) return std::unexpected(std::move(min_ver.error()));
    if (!min_ver->empty() && !ParseVersion(*min_ver)) {
        return std::unexpected(std::format("mod '{}' has invalid min_engine_version '{}'", entry.id, *min_ver));
    }
    entry.min_engine_version = std::move(*min_ver);

    if (const core::json::Value* deps_field = item.find("dependencies");
        deps_field != nullptr && !deps_field->IsNull()) {
        const auto* deps = deps_field->AsArray();
        if (deps == nullptr) {
            return std::unexpected(std::format("mod '{}' field 'dependencies' must be an array", entry.id));
        }
        entry.dependencies.reserve(deps->size());
        for (const core::json::Value& dep_val : *deps) {
            const auto dep = dep_val.AsString();
            if (!dep || !IsSafeModId(*dep)) {
                return std::unexpected(std::format("mod '{}' has invalid dependency id", entry.id));
            }
            entry.dependencies.emplace_back(*dep);
        }
    }

    auto def_en = ReadOptionalJsonBool(item, "default_enabled", false);
    if (!def_en) return std::unexpected(std::move(def_en.error()));
    entry.default_enabled = *def_en;

    auto native_flag = ReadOptionalJsonBool(item, "has_native_payload", false);
    if (!native_flag) return std::unexpected(std::move(native_flag.error()));
    entry.has_native_payload = *native_flag;

    return entry;
}

[[nodiscard]] Opt<StrView> ExtractManifestId(const core::toml::Table& table) noexcept {
    if (const auto id = table.GetString("id")) return id;
    if (const core::toml::Table* pack = table.GetTable("pack"); pack != nullptr) {
        if (const auto id = pack->GetString("id")) return id;
    }
    if (const core::toml::Table* mod = table.GetTable("mod"); mod != nullptr) {
        if (const auto id = mod->GetString("id")) return id;
    }
    return std::nullopt;
}

[[nodiscard]] Expected<void, Str> VerifyModArchiveManifest(ByteSpan archive_bytes, StrView expected_id) {
    auto source = std::make_shared<io::MemorySource>(archive_bytes);
    auto mount = io::MakeZipMount(std::move(source), io::ZipLimits::ModArchive());
    if (!mount) {
        return std::unexpected(Str{"mod archive failed ZIP verification under ModArchive limits"});
    }

    auto manifest_bytes = io::ReadBoundedFromMount(**mount, "pack.toml", kMaxManifestBytes);
    if (!manifest_bytes) {
        manifest_bytes = io::ReadBoundedFromMount(**mount, "mod.toml", kMaxManifestBytes);
    }
    if (!manifest_bytes) {
        return std::unexpected(Str{"mod archive is missing readable pack.toml or mod.toml"});
    }

    const StrView manifest_text{reinterpret_cast<const c8*>(manifest_bytes->data()), manifest_bytes->size()};
    const auto parsed = core::toml::ParseText(manifest_text);
    if (!parsed) {
        return std::unexpected(std::format("mod archive manifest is invalid TOML: {}", parsed.error()));
    }

    const Opt<StrView> declared_id = ExtractManifestId(*parsed);
    if (!declared_id || *declared_id != expected_id) {
        return std::unexpected(std::format("mod archive manifest id mismatch for '{}'", expected_id));
    }
    return {};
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
    const std::filesystem::path legacy_pk4 = mods_path / (base_name + Str{kLegacyPk4Ext});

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

    removed_legacy_out = false;
    std::error_code legacy_ec;
    if (std::filesystem::exists(legacy_pk4, legacy_ec) && !legacy_ec) {
        removed_legacy_out = std::filesystem::remove(legacy_pk4, legacy_ec) && !legacy_ec;
    }

    target_out = target_zip;
    return {};
}

} // namespace

Expected<void, Str> ValidateModStoreUrl(StrView url, bool allow_custom_source) {
    if (url.empty()) return std::unexpected(Str{"mod store URL is empty"});
    if (HasDisallowedUrlChars(url)) {
        return std::unexpected(Str{"mod store URL contains whitespace, control characters, or backslashes"});
    }
    if (!url.starts_with(kHttpsScheme)) {
        return std::unexpected(Str{"mod store URL must use https://"});
    }
    if (url.find("..") != StrView::npos) {
        return std::unexpected(Str{"mod store URL must not contain path traversal '..'"});
    }
    const Str lower = ToLowerAscii(url);
    if (lower.find("%2e%2e") != Str::npos) {
        return std::unexpected(Str{"mod store URL must not contain encoded path traversal"});
    }

    const StrView authority = ExtractAuthority(url);
    if (authority.empty() || authority.find('@') != StrView::npos) {
        return std::unexpected(Str{"mod store URL has invalid authority"});
    }
    if (!allow_custom_source && !IsAllowedUpdateUrl(url, false) &&
        !core::EqualsIgnoreCaseAscii(authority, kRawGithubHost)) {
        return std::unexpected(std::format("mod store URL host '{}' requires custom source opt-in", authority));
    }
    return {};
}

Expected<std::vector<ModCatalogEntry>, Str> ParseModCatalogJson(StrView json_text) {
    const auto parsed = core::json::ParseText(json_text);
    if (!parsed) return std::unexpected(std::format("invalid mod catalog JSON: {}", parsed.error()));

    const core::json::Value::Array* raw_entries = nullptr;
    if (parsed->IsArray()) {
        raw_entries = parsed->AsArray();
    } else if (parsed->IsObject()) {
        const core::json::Value* field = parsed->find("mods");
        if (field == nullptr) field = parsed->find("entries");
        if (field != nullptr) raw_entries = field->AsArray();
    }
    if (raw_entries == nullptr) {
        return std::unexpected(Str{"mod catalog JSON must be an array or an object with a 'mods' array"});
    }
    if (raw_entries->size() > kModStoreMaxCatalogEntries) {
        return std::unexpected(std::format("mod catalog exceeds maximum entry cap ({})", kModStoreMaxCatalogEntries));
    }

    std::vector<ModCatalogEntry> out;
    out.reserve(raw_entries->size());
    for (const core::json::Value& item : *raw_entries) {
        auto entry = ParseModCatalogEntry(item);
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
        if (CompareVersions(entry.version, it->version) > 0) {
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
    if (entry.size_bytes == 0u || entry.size_bytes > kModStoreMaxDownloadBytes) {
        return std::unexpected(
            std::format("mod '{}' size_bytes must be within 1..{}", entry.id, kModStoreMaxDownloadBytes));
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

    const UpdateFetchResponse resp = fetch_fn(entry.download_url, static_cast<usize>(kModStoreMaxDownloadBytes));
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
    if (auto manifest_ok = VerifyModArchiveManifest(payload, entry.id); !manifest_ok) {
        return std::unexpected(std::move(manifest_ok.error()));
    }

    std::filesystem::path installed_path;
    bool removed_legacy_pk4 = false;
    const std::filesystem::path mods_path{mods_dir};
    if (auto committed = StageAndCommitArchive(mods_path, entry.id, resp.body, installed_path, removed_legacy_pk4);
        !committed) {
        return std::unexpected(std::move(committed.error()));
    }

    ModInstallOutcome outcome{};
    outcome.id = entry.id;
    outcome.installed_path = installed_path.string();
    outcome.sha256 = ToLowerAscii(entry.sha256);
    outcome.removed_legacy_pk4 = removed_legacy_pk4;
    return outcome;
}

} // namespace client::updater
