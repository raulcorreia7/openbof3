#include <engine/client/updater/mod_store_service.hpp>
#include <engine/core/sha256.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/toml/toml.hpp>
#include <engine/core/utf8.hpp>
#include <engine/core/zip/writer.hpp>
#include <engine/platform/fs/files.hpp>
#include <engine/platform/http/http_client.hpp>

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <array>
#include <exception>
#include <filesystem>
#include <format>
#include <fstream>
#include <limits>
#include <span>
#include <system_error>
#include <utility>

namespace client::updater {
namespace {

using core::ByteSpan;
using core::c8;
using core::Expected;
using core::i32;
using core::i64;
using core::Span;
using core::Str;
using core::StrView;
using core::ToLowerAscii;
using core::TrimAscii;
using core::u64;
using core::u8;
using core::usize;

namespace fs = std::filesystem;

constexpr StrView kRollbackDirName = ".mod-store-rollback";

[[nodiscard]] bool ContainsIgnoreCase(StrView haystack, StrView needle) {
    if (needle.empty()) return true;
    const Str h = ToLowerAscii(haystack);
    const Str n = ToLowerAscii(needle);
    return h.find(n) != Str::npos;
}

[[nodiscard]] Expected<Str, Str> ReadRegularFileBytes(const fs::path& file_path, usize max_bytes) {
    std::error_code ec;
    const fs::file_status st = fs::symlink_status(file_path, ec);
    if (ec || fs::is_symlink(st) || !fs::is_regular_file(st)) {
        return std::unexpected(std::format("path is not a regular file: '{}'", core::PathToUtf8(file_path)));
    }
    const auto fsize = fs::file_size(file_path, ec);
    if (ec) {
        return std::unexpected(std::format("failed to stat '{}': {}", core::PathToUtf8(file_path), ec.message()));
    }
    if (max_bytes > 0u && fsize > static_cast<u64>(max_bytes)) {
        return std::unexpected(std::format("file '{}' exceeds max_bytes limit", core::PathToUtf8(file_path)));
    }
    std::ifstream in(file_path, std::ios::binary);
    if (!in.is_open()) {
        return std::unexpected(std::format("failed to open '{}'", core::PathToUtf8(file_path)));
    }
    Str bytes(static_cast<usize>(fsize), '\0');
    if (fsize > 0u) {
        in.read(bytes.data(), static_cast<std::streamsize>(fsize));
        if (!in.good()) {
            return std::unexpected(std::format("failed to read '{}'", core::PathToUtf8(file_path)));
        }
    }
    return bytes;
}

[[nodiscard]] Expected<Str, Str> PackLocalDirectoryToStoredZip(const fs::path& dir_path, usize max_bytes) {
    std::error_code ec;
    const bool has_manifest =
        fs::is_regular_file(dir_path / "pack.toml", ec) || fs::is_regular_file(dir_path / "mod.toml", ec);
    if (!has_manifest) {
        return std::unexpected(
            std::format("local pack directory '{}' is missing pack.toml or mod.toml", core::PathToUtf8(dir_path)));
    }

    struct RawFile {
        Str rel_path{};
        Str bytes{};
    };
    std::vector<RawFile> files{};
    for (fs::recursive_directory_iterator it(dir_path, ec), end; !ec && it != end; it.increment(ec)) {
        const fs::file_status st = it->symlink_status(ec);
        if (ec) return std::unexpected(std::format("failed to inspect pack directory entry: {}", ec.message()));
        if (fs::is_symlink(st)) {
            return std::unexpected(
                std::format("local pack directory '{}' rejects symlink entries", core::PathToUtf8(dir_path)));
        }
        if (!fs::is_regular_file(st)) continue;
        const fs::path rel = fs::relative(it->path(), dir_path, ec);
        if (ec) return std::unexpected(std::format("failed to compute relative path: {}", ec.message()));
        Str rel_utf8 = core::PathToUtf8(rel);
        std::ranges::replace(rel_utf8, '\\', '/');
        if (rel_utf8.empty() || rel_utf8.find("..") != Str::npos) {
            return std::unexpected(std::format("unsafe relative path '{}' in local pack directory", rel_utf8));
        }
        auto data = ReadRegularFileBytes(it->path(), max_bytes);
        if (!data) return std::unexpected(std::move(data.error()));
        files.push_back(RawFile{.rel_path = std::move(rel_utf8), .bytes = std::move(*data)});
    }
    if (ec) return std::unexpected(std::format("failed walking pack directory: {}", ec.message()));

    std::ranges::sort(files, [](const RawFile& a, const RawFile& b) { return a.rel_path < b.rel_path; });
    std::vector<io::ZipWriteEntry> entries{};
    entries.reserve(files.size());
    for (const RawFile& f : files) {
        entries.push_back(io::ZipWriteEntry{
            .path = f.rel_path,
            .data = std::as_bytes(std::span{f.bytes.data(), f.bytes.size()}),
            .compression = io::ZipCompression::Stored,
        });
    }
    const auto zipped = io::WriteZipBytes(entries);
    if (!zipped) {
        return std::unexpected(Str{"failed to deterministically pack local directory archive"});
    }
    if (max_bytes > 0u && zipped->size() > max_bytes) {
        return std::unexpected(Str{"packed local directory archive exceeds max_bytes limit"});
    }
    return Str{reinterpret_cast<const c8*>(zipped->data()), zipped->size()};
}

[[nodiscard]] UpdateFetchResponse FetchLocalFileUri(StrView url, usize max_bytes) {
    UpdateFetchResponse resp{};
    resp.final_url = Str{url};
    const auto local_path = ResolveModStoreFileUri(url);
    if (!local_path) {
        resp.error = local_path.error();
        return resp;
    }
    const fs::path target = core::PathFromUtf8(*local_path);
    std::error_code ec;
    const fs::file_status st = fs::symlink_status(target, ec);
    if (ec || fs::is_symlink(st)) {
        resp.error = std::format("local mod store target is missing or a symlink: '{}'", *local_path);
        return resp;
    }
    if (fs::is_directory(st)) {
        auto packed = PackLocalDirectoryToStoredZip(target, max_bytes);
        if (!packed) {
            resp.error = std::move(packed.error());
            return resp;
        }
        resp.ok = true;
        resp.status_code = kHttpStatusOk;
        resp.body = std::move(*packed);
        return resp;
    }
    auto bytes = ReadRegularFileBytes(target, max_bytes);
    if (!bytes) {
        resp.error = std::move(bytes.error());
        return resp;
    }
    resp.ok = true;
    resp.status_code = kHttpStatusOk;
    resp.body = std::move(*bytes);
    return resp;
}

[[nodiscard]] UpdateFetchResponse FetchLoopbackHttp(StrView url, usize max_bytes) {
    UpdateFetchResponse resp{};
    resp.final_url = Str{url};
    if (auto valid = ValidateModStoreUrl(url, true); !valid) {
        resp.error = std::move(valid.error());
        return resp;
    }
    const auto http = platform::HttpGet(url);
    if (!http) {
        resp.error = std::format("HTTP GET failed for '{}'", url);
        return resp;
    }
    if (max_bytes > 0u && http->body.size() > max_bytes) {
        resp.truncated = true;
        resp.error = std::format("HTTP response exceeded max_bytes ({})", max_bytes);
        return resp;
    }
    resp.ok = true;
    resp.status_code = http->status;
    resp.body.assign(reinterpret_cast<const c8*>(http->body.data()), http->body.size());
    return resp;
}

[[nodiscard]] std::vector<fs::path> CandidateArchivePaths(const fs::path& mods_dir, StrView id,
                                                          const InstalledModRecord* existing) {
    std::vector<fs::path> paths{
        mods_dir / (Str{"mod-"} + Str{id} + ".zip"),
        mods_dir / (Str{id} + ".zip"),
        mods_dir / (Str{"mod-"} + Str{id} + ".pk4"),
        mods_dir / (Str{id} + ".pk4"),
    };
    if (existing != nullptr && !existing->archive_path.empty()) {
        const fs::path scanned = core::PathFromUtf8(existing->archive_path);
        const bool already = std::ranges::any_of(paths, [&](const fs::path& p) { return p == scanned; });
        if (!already) paths.push_back(scanned);
    }
    return paths;
}

[[nodiscard]] bool IsModArchiveExtension(const fs::path& p, bool& is_pk4_out) {
    const Str ext = ToLowerAscii(core::PathToUtf8(p.extension()));
    if (ext == ".zip") {
        is_pk4_out = false;
        return true;
    }
    if (ext == ".pk4") {
        is_pk4_out = true;
        return true;
    }
    return false;
}

[[nodiscard]] bool MatchesSearchQuery(const ModCatalogEntry& entry, StrView search_text) {
    if (search_text.empty()) return true;
    if (ContainsIgnoreCase(entry.id, search_text) || ContainsIgnoreCase(entry.name, search_text) ||
        ContainsIgnoreCase(entry.description, search_text) || ContainsIgnoreCase(entry.category, search_text)) {
        return true;
    }
    return std::ranges::any_of(entry.tags, [&](const Str& tag) { return ContainsIgnoreCase(tag, search_text); });
}

[[nodiscard]] bool IsVersionUpdateAvailable(const ModCatalogEntry& entry, const InstalledModRecord& installed) {
    const bool both_semver = !entry.version.empty() && !installed.version.empty() &&
                             ParseVersion(entry.version).has_value() && ParseVersion(installed.version).has_value();
    if (both_semver) {
        return CompareVersions(entry.version, installed.version) > 0;
    }
    return !entry.sha256.empty() && !installed.sha256.empty() &&
           !ConstantTimeSha256HexEqual(entry.sha256, installed.sha256);
}

} // namespace

bool ModState::HasEntry(StrView id) const noexcept {
    return std::ranges::any_of(entries, [id](const ModStateEntry& e) noexcept { return e.id == id; });
}

bool ModState::IsEnabled(StrView id, bool fallback) const noexcept {
    const auto it = std::ranges::find(entries, id, &ModStateEntry::id);
    return it == entries.end() ? fallback : it->enabled;
}

void ModState::SetEnabled(StrView id, bool enabled) {
    if (const auto it = std::ranges::find(entries, id, &ModStateEntry::id); it != entries.end()) {
        it->enabled = enabled;
    } else {
        entries.push_back(ModStateEntry{.id = Str{id}, .enabled = enabled});
    }
    EnsureInLoadOrder(id);
}

void ModState::EnsureInLoadOrder(StrView id) {
    if (std::ranges::find(load_order, id) == load_order.end()) {
        load_order.emplace_back(id);
    }
}

void ModState::Remove(StrView id) {
    std::erase_if(entries, [id](const ModStateEntry& e) noexcept { return e.id == id; });
    std::erase(load_order, id);
}

bool ModState::MoveInLoadOrder(StrView id, i32 delta) {
    if (delta == 0) return false;
    const auto it = std::ranges::find(load_order, id);
    if (it == load_order.end()) return false;
    const i64 cur = static_cast<i64>(std::distance(load_order.begin(), it));
    const i64 max_idx = static_cast<i64>(load_order.size()) - 1;
    const i64 target = std::clamp<i64>(cur + static_cast<i64>(delta), 0, max_idx);
    if (target == cur) return false;
    Str moved = std::move(*it);
    load_order.erase(it);
    load_order.insert(load_order.begin() + static_cast<core::isize>(target), std::move(moved));
    return true;
}

bool ModState::SetLoadOrder(Span<const Str> order) {
    std::vector<Str> next{};
    next.reserve(order.size());
    for (const Str& id : order) {
        if (!IsSafeModId(id)) return false;
        if (std::ranges::find(next, id) == next.end()) {
            next.push_back(id);
        }
    }
    for (const Str& existing : load_order) {
        if (std::ranges::find(next, existing) == next.end()) {
            next.push_back(existing);
        }
    }
    load_order = std::move(next);
    return true;
}

Str SerializeModStateToml(const ModState& state) {
    core::toml::Table root{};
    root.Set("schema", core::toml::Value{static_cast<i64>(state.schema)});

    core::toml::Array order_arr{};
    order_arr.reserve(state.load_order.size());
    for (const Str& id : state.load_order) {
        order_arr.emplace_back(id);
    }
    root.Set("load_order", core::toml::Value{std::move(order_arr)});

    core::toml::Table enabled_tbl{};
    for (const ModStateEntry& entry : state.entries) {
        enabled_tbl.Set(entry.id, core::toml::Value{entry.enabled});
    }
    root.Set("enabled", core::toml::Value{std::move(enabled_tbl)});
    return core::toml::Serialize(root);
}

Expected<ModState, Str> ParseModStateToml(StrView toml_text) {
    if (toml_text.find('\0') != StrView::npos) {
        return std::unexpected(Str{"invalid mod_state.toml: embedded NUL byte"});
    }
    const auto parsed = core::toml::ParseText(toml_text);
    if (!parsed) {
        return std::unexpected(std::format("invalid mod_state.toml: {}", parsed.error()));
    }

    ModState out{};
    if (const auto schema = parsed->GetI64("schema")) {
        if (*schema != i64{1}) {
            return std::unexpected(std::format("unsupported mod_state.toml schema {}", *schema));
        }
        out.schema = static_cast<i32>(*schema);
    }

    if (const core::toml::Array* arr = parsed->GetArray("load_order"); arr != nullptr) {
        out.load_order.reserve(arr->size());
        for (const core::toml::Value& elem : *arr) {
            const auto id = elem.AsString();
            if (!id || !IsSafeModId(*id)) {
                return std::unexpected(Str{"mod_state.toml load_order contains invalid mod id"});
            }
            out.EnsureInLoadOrder(*id);
        }
    }

    if (const core::toml::Table* enabled_tbl = parsed->GetTable("enabled"); enabled_tbl != nullptr) {
        for (const auto& [id, val] : enabled_tbl->entries) {
            if (!IsSafeModId(id)) {
                return std::unexpected(std::format("mod_state.toml enabled table contains invalid id '{}'", id));
            }
            const auto flag = val.AsBool();
            if (!flag) {
                return std::unexpected(std::format("mod_state.toml enabled entry '{}' must be a boolean", id));
            }
            out.SetEnabled(id, *flag);
        }
    }
    return out;
}

UpdateFetchFn MakeDefaultModStoreFetch() {
    return [](StrView url, usize max_bytes) -> UpdateFetchResponse {
        if (url.starts_with("file://")) return FetchLocalFileUri(url, max_bytes);
        if (url.starts_with("http://")) return FetchLoopbackHttp(url, max_bytes);
        UpdateFetchResponse resp{};
        resp.final_url = Str{url};
        resp.error = "HTTPS fetch requires a host transport callback";
        return resp;
    };
}

Expected<Str, Str> NormalizeModCatalogSource(StrView raw_source) {
    const StrView trimmed = TrimAscii(raw_source);
    if (trimmed.empty()) return std::unexpected(Str{"catalog source is empty"});
    if (trimmed.find("://") != StrView::npos) {
        if (auto ok = ValidateModStoreUrl(trimmed, true); !ok) return std::unexpected(std::move(ok.error()));
        return Str{trimmed};
    }

    fs::path p = core::PathFromUtf8(trimmed);
    std::error_code ec;
    if (fs::is_directory(p, ec) && !ec) {
        p /= "catalog.toml";
    }
    const Str uri = PathToModStoreFileUri(core::PathToUtf8(p));
    if (auto ok = ValidateModStoreUrl(uri, true); !ok) return std::unexpected(std::move(ok.error()));
    return uri;
}

Expected<InstalledModRecord, Str> InspectModArchiveFile(StrView archive_path) {
    const fs::path p = core::PathFromUtf8(archive_path);
    bool is_pk4 = false;
    if (!IsModArchiveExtension(p, is_pk4)) {
        return std::unexpected(std::format("unsupported mod archive extension: '{}'", archive_path));
    }
    auto bytes = ReadRegularFileBytes(p, 0u);
    if (!bytes) return std::unexpected(std::move(bytes.error()));

    const ByteSpan span = std::as_bytes(std::span{bytes->data(), bytes->size()});
    auto manifest = InspectModArchiveBytes(span);
    if (!manifest) return std::unexpected(std::move(manifest.error()));

    InstalledModRecord rec{};
    rec.id = std::move(manifest->id);
    rec.name = std::move(manifest->name);
    rec.version = std::move(manifest->version);
    rec.description = std::move(manifest->description);
    rec.category = std::move(manifest->category);
    rec.dependencies = std::move(manifest->dependencies);
    rec.conflicts = std::move(manifest->conflicts);
    rec.sha256 = core::Sha256Hex(span);
    rec.archive_path = core::PathToUtf8(p);
    rec.size_bytes = static_cast<u64>(bytes->size());
    rec.is_legacy_pk4 = is_pk4;
    return rec;
}

ModStoreService::ModStoreService(ModStoreConfig config) : m_config(std::move(config)) {
    if (!m_config.fetch_fn) {
        m_config.fetch_fn = MakeDefaultModStoreFetch();
    }
}

void ModStoreService::AddCatalogSource(ModCatalogSource source) {
    m_config.catalogs.push_back(std::move(source));
}

ModCatalogRefreshResult ModStoreService::RefreshCatalogs() {
    ModCatalogRefreshResult result{};
    if (m_config.catalogs.empty()) {
        result.errors.emplace_back("no mod store catalogs configured");
        return result;
    }

    std::vector<ModCatalogEntry> merged{};
    std::vector<CatalogEntryMeta> merged_meta{};
    ankerl::unordered_dense::set<Str> seen_ids{};

    for (const ModCatalogSource& source : m_config.catalogs) {
        const auto norm_url = NormalizeModCatalogSource(source.url);
        if (!norm_url) {
            result.errors.push_back(std::format("{}: {}", source.url, norm_url.error()));
            continue;
        }
        const bool allow_custom = source.allow_custom_source && m_config.allow_custom_sources;
        if (auto url_ok = ValidateModStoreUrl(*norm_url, allow_custom); !url_ok) {
            result.errors.push_back(std::format("{}: {}", *norm_url, url_ok.error()));
            continue;
        }
        const UpdateFetchResponse resp = m_config.fetch_fn(*norm_url, std::numeric_limits<usize>::max());
        if (!resp.ok) {
            const StrView detail = resp.error.empty() ? StrView{"fetch failed"} : StrView{resp.error};
            result.errors.push_back(std::format("{}: {}", *norm_url, detail));
            continue;
        }
        const StrView base_url = !resp.final_url.empty() ? StrView{resp.final_url} : StrView{*norm_url};
        auto parsed = ParseModCatalog(resp.body, base_url);
        if (!parsed) {
            result.errors.push_back(std::format("{}: {}", *norm_url, parsed.error()));
            continue;
        }
        ++result.catalogs_loaded;
        for (ModCatalogEntry& entry : *parsed) {
            if (auto dl_ok = ValidateModStoreUrl(entry.download_url, allow_custom); !dl_ok) {
                result.errors.push_back(std::format("{}: {}", entry.id, dl_ok.error()));
                continue;
            }
            if (seen_ids.insert(entry.id).second) {
                merged.push_back(std::move(entry));
                merged_meta.push_back(CatalogEntryMeta{.allow_custom_source = allow_custom});
            }
        }
    }

    if (result.catalogs_loaded > 0u) {
        m_catalog = std::move(merged);
        m_catalog_meta = std::move(merged_meta);
        result.entries_loaded = m_catalog.size();
        result.ok = true;
        ++m_revision;
    }
    return result;
}

Expected<void, Str> ModStoreService::ScanInstalled() {
    m_installed.clear();
    m_state = ModState{};

    if (m_config.mods_dir.empty()) {
        ++m_revision;
        return {};
    }

    const fs::path mods_path = core::PathFromUtf8(m_config.mods_dir);
    std::error_code ec;
    const fs::path state_path = mods_path / core::PathFromUtf8(kModStateFileName);
    if (fs::is_regular_file(state_path, ec) && !ec) {
        auto state_bytes = ReadRegularFileBytes(state_path, 0u);
        if (!state_bytes) return std::unexpected(std::move(state_bytes.error()));
        auto parsed_state = ParseModStateToml(*state_bytes);
        if (!parsed_state) return std::unexpected(std::move(parsed_state.error()));
        m_state = std::move(*parsed_state);
    }

    if (!fs::exists(mods_path, ec) || ec || !fs::is_directory(mods_path, ec)) {
        ++m_revision;
        return {};
    }

    struct ArchiveCandidate {
        fs::path path{};
        bool is_pk4 = false;
        bool has_mod_prefix = false;
    };
    std::vector<ArchiveCandidate> candidates{};
    for (const fs::directory_entry& dir_entry : fs::directory_iterator(mods_path, ec)) {
        if (ec) break;
        const fs::file_status st = dir_entry.symlink_status(ec);
        if (ec || fs::is_symlink(st) || !fs::is_regular_file(st)) continue;
        bool is_pk4 = false;
        if (!IsModArchiveExtension(dir_entry.path(), is_pk4)) continue;
        const Str fname = core::PathToUtf8(dir_entry.path().filename());
        candidates.push_back(ArchiveCandidate{
            .path = dir_entry.path(),
            .is_pk4 = is_pk4,
            .has_mod_prefix = fname.starts_with("mod-"),
        });
    }

    // Prefer .zip over .pk4, and canonical mod-<id>.zip over <id>.zip.
    std::ranges::sort(candidates, [](const ArchiveCandidate& a, const ArchiveCandidate& b) {
        if (a.is_pk4 != b.is_pk4) return !a.is_pk4;
        if (a.has_mod_prefix != b.has_mod_prefix) return a.has_mod_prefix;
        return core::PathToUtf8(a.path) < core::PathToUtf8(b.path);
    });

    ankerl::unordered_dense::set<Str> seen_ids{};
    for (const ArchiveCandidate& cand : candidates) {
        auto inspected = InspectModArchiveFile(core::PathToUtf8(cand.path));
        if (!inspected) continue;
        if (!seen_ids.insert(inspected->id).second) continue;
        inspected->enabled = m_state.IsEnabled(inspected->id, true);
        m_state.EnsureInLoadOrder(inspected->id);
        m_installed.push_back(std::move(*inspected));
    }

    SortInstalledByLoadOrder();
    ++m_revision;
    return {};
}

Expected<void, Str> ModStoreService::SaveState() const {
    if (m_config.mods_dir.empty()) {
        return std::unexpected(Str{"cannot save mod_state.toml: mods directory is empty"});
    }
    const fs::path mods_path = core::PathFromUtf8(m_config.mods_dir);
    std::error_code ec;
    fs::create_directories(mods_path, ec);
    if (ec) {
        return std::unexpected(std::format("failed to create mods directory: {}", ec.message()));
    }
    const fs::path state_path = mods_path / core::PathFromUtf8(kModStateFileName);
    const Str serialized = SerializeModStateToml(m_state);
    try {
        platform::ReplaceFile(state_path, serialized);
    } catch (const std::exception& ex) {
        return std::unexpected(std::format("failed to write mod_state.toml: {}", ex.what()));
    }
    return {};
}

std::vector<Str> ModStoreService::Categories() const {
    std::vector<Str> out{};
    for (const ModCatalogEntry& entry : m_catalog) {
        if (entry.category.empty()) continue;
        const bool exists =
            std::ranges::any_of(out, [&](const Str& c) { return core::EqualsIgnoreCaseAscii(c, entry.category); });
        if (!exists) out.push_back(entry.category);
    }
    std::ranges::sort(out, [](const Str& a, const Str& b) { return ToLowerAscii(a) < ToLowerAscii(b); });
    return out;
}

std::vector<ModStoreItem> ModStoreService::Query(const ModStoreQuery& query) const {
    std::vector<ModStoreItem> out{};
    out.reserve(m_catalog.size());
    for (usize i = 0u; i < m_catalog.size(); ++i) {
        const ModCatalogEntry& entry = m_catalog[i];
        if (!query.category.empty() && !core::EqualsIgnoreCaseAscii(query.category, "all") &&
            !core::EqualsIgnoreCaseAscii(entry.category, query.category)) {
            continue;
        }
        if (!MatchesSearchQuery(entry, query.search_text)) continue;

        const InstalledModRecord* inst = FindInstalled(entry.id);
        Str reason{};
        const ModStoreItemStatus status = ClassifyItem(entry, inst, reason);
        if (query.status_filter.has_value() && status != *query.status_filter) continue;
        if (query.installed_only && inst == nullptr) continue;
        if (query.updates_only && status != ModStoreItemStatus::UpdateAvailable) continue;

        ModStoreItem item{};
        item.entry = entry;
        item.status = status;
        item.status_reason = std::move(reason);
        item.installed = (inst != nullptr);
        if (inst != nullptr) {
            item.installed_version = inst->version;
            item.installed_path = inst->archive_path;
            item.enabled = inst->enabled;
        }
        item.selected = IsSelected(entry.id);
        item.allow_custom_source = i < m_catalog_meta.size() ? m_catalog_meta[i].allow_custom_source : false;
        out.push_back(std::move(item));
    }
    return out;
}

const ModCatalogEntry* ModStoreService::FindCatalogEntry(StrView id) const noexcept {
    const auto it = std::ranges::find(m_catalog, id, &ModCatalogEntry::id);
    return it == m_catalog.end() ? nullptr : &*it;
}

const InstalledModRecord* ModStoreService::FindInstalled(StrView id) const noexcept {
    const auto it = std::ranges::find(m_installed, id, &InstalledModRecord::id);
    return it == m_installed.end() ? nullptr : &*it;
}

ModStoreSummary ModStoreService::Summary(StrView category_filter) const {
    std::vector<InstalledModInfo> infos{};
    infos.reserve(m_installed.size());
    for (const InstalledModRecord& rec : m_installed) {
        infos.push_back(InstalledModInfo{
            .id = rec.id,
            .version = rec.version,
            .sha256 = rec.sha256,
            .enabled = rec.enabled,
        });
    }
    return ComputeModStoreSummary(infos, m_catalog, category_filter);
}

void ModStoreService::SetSelected(StrView id, bool selected) {
    const auto it = std::ranges::find(m_selected_ids, id);
    if (selected) {
        if (it == m_selected_ids.end()) {
            m_selected_ids.emplace_back(id);
            ++m_revision;
        }
    } else if (it != m_selected_ids.end()) {
        m_selected_ids.erase(it);
        ++m_revision;
    }
}

bool ModStoreService::ToggleSelected(StrView id) {
    const bool next = !IsSelected(id);
    SetSelected(id, next);
    return next;
}

void ModStoreService::ClearSelection() {
    if (!m_selected_ids.empty()) {
        m_selected_ids.clear();
        ++m_revision;
    }
}

bool ModStoreService::IsSelected(StrView id) const noexcept {
    return std::ranges::find(m_selected_ids, id) != m_selected_ids.end();
}

Expected<ModInstallPlan, Str> ModStoreService::ResolveInstallPlan(Span<const Str> requested_ids,
                                                                  bool include_updates) const {
    ModInstallPlan plan{};
    if (requested_ids.empty()) return plan;

    ankerl::unordered_dense::set<Str> explicit_set{};
    std::vector<Str> unique_requested{};
    unique_requested.reserve(requested_ids.size());
    for (const Str& id : requested_ids) {
        if (!IsSafeModId(id)) {
            return std::unexpected(std::format("invalid mod id '{}'", id));
        }
        if (explicit_set.insert(id).second) {
            unique_requested.push_back(id);
        }
    }

    // 0 = unvisited, 1 = visiting, 2 = visited
    ankerl::unordered_dense::map<Str, u8> visit_state{};
    ankerl::unordered_dense::set<Str> planned_set{};

    auto visit = [&](auto& self, StrView id, bool is_explicit) -> Expected<void, Str> {
        const Str id_str{id};
        const u8 st = visit_state[id_str];
        if (st == 2u) return {};
        if (st == 1u) {
            return std::unexpected(std::format("dependency cycle detected involving '{}'", id));
        }
        visit_state[id_str] = 1u;

        const ModCatalogEntry* entry = FindCatalogEntry(id);
        if (entry == nullptr) {
            if (!is_explicit && FindInstalled(id) != nullptr) {
                visit_state[id_str] = 2u;
                return {};
            }
            return std::unexpected(std::format("mod '{}' not found in loaded catalogs", id));
        }
        if (entry->has_native_payload) {
            return std::unexpected(std::format("mod '{}' rejected: native payloads are not allowed", id));
        }

        const InstalledModRecord* inst = FindInstalled(id);
        Str reason{};
        const ModStoreItemStatus status = ClassifyItem(*entry, inst, reason);
        if (status == ModStoreItemStatus::Incompatible) {
            return std::unexpected(std::format("mod '{}' is incompatible: {}", id, reason));
        }

        for (const Str& dep_id : entry->dependencies) {
            const auto dep_ok = self(self, dep_id, explicit_set.contains(dep_id));
            if (!dep_ok) return dep_ok;
        }

        visit_state[id_str] = 2u;
        const bool needs_action =
            (inst == nullptr) || (include_updates && status == ModStoreItemStatus::UpdateAvailable);
        if (needs_action) {
            if (planned_set.insert(entry->id).second) {
                plan.ordered_ids.push_back(entry->id);
                if (!is_explicit) {
                    plan.auto_added_dependencies.push_back(entry->id);
                }
            }
        } else if (is_explicit) {
            plan.already_up_to_date.push_back(entry->id);
        }
        return {};
    };

    for (const Str& id : unique_requested) {
        if (auto ok = visit(visit, id, true); !ok) return std::unexpected(std::move(ok.error()));
    }

    // Check conflicts across the effective active set (enabled installed mods + planned installs).
    ankerl::unordered_dense::set<Str> active_set{};
    for (const InstalledModRecord& rec : m_installed) {
        if (rec.enabled) active_set.insert(rec.id);
    }
    for (const Str& id : plan.ordered_ids) active_set.insert(id);
    for (const Str& id : plan.already_up_to_date) active_set.insert(id);

    std::vector<Str> sorted_active(active_set.begin(), active_set.end());
    std::ranges::sort(sorted_active);

    for (const Str& id : sorted_active) {
        const std::vector<Str>* conflicts = nullptr;
        if (const ModCatalogEntry* entry = FindCatalogEntry(id); entry != nullptr) {
            conflicts = &entry->conflicts;
        } else if (const InstalledModRecord* inst = FindInstalled(id); inst != nullptr) {
            conflicts = &inst->conflicts;
        }
        if (conflicts == nullptr) continue;
        for (const Str& other : *conflicts) {
            if (other != id && active_set.contains(other)) {
                return std::unexpected(std::format("mod '{}' conflicts with '{}'", id, other));
            }
        }
    }

    return plan;
}

ModBatchOutcome ModStoreService::InstallBatch(Span<const Str> requested_ids) {
    auto plan = ResolveInstallPlan(requested_ids, true);
    if (!plan) {
        return ModBatchOutcome{.ok = false, .error = std::move(plan.error())};
    }
    return ExecutePlannedBatch(*plan);
}

ModBatchOutcome ModStoreService::InstallSelected() {
    if (m_selected_ids.empty()) {
        return ModBatchOutcome{.ok = false, .error = "no mods selected"};
    }
    const std::vector<Str> snapshot = m_selected_ids;
    return InstallBatch(snapshot);
}

ModBatchOutcome ModStoreService::UpdateMods(Span<const Str> requested_ids) {
    if (requested_ids.empty()) return UpdateAll();
    return InstallBatch(requested_ids);
}

ModBatchOutcome ModStoreService::UpdateAll() {
    const ModStoreSummary summary = Summary();
    if (summary.updatable_ids.empty()) {
        return ModBatchOutcome{.ok = true};
    }
    return InstallBatch(summary.updatable_ids);
}

Expected<void, Str> ModStoreService::Uninstall(StrView id) {
    if (!IsSafeModId(id)) {
        return std::unexpected(std::format("invalid mod id '{}'", id));
    }
    if (m_config.mods_dir.empty()) {
        return std::unexpected(Str{"mods directory is not configured"});
    }

    const fs::path mods_path = core::PathFromUtf8(m_config.mods_dir);
    const InstalledModRecord* existing = FindInstalled(id);
    const auto candidates = CandidateArchivePaths(mods_path, id, existing);

    std::error_code ec;
    bool removed_any = false;
    for (const fs::path& candidate : candidates) {
        if (fs::exists(candidate, ec) && !ec) {
            if (!fs::remove(candidate, ec) || ec) {
                return std::unexpected(
                    std::format("failed to remove '{}': {}", core::PathToUtf8(candidate), ec.message()));
            }
            removed_any = true;
        }
    }
    if (!removed_any) {
        return std::unexpected(std::format("mod '{}' is not installed", id));
    }

    m_state.Remove(id);
    SetSelected(id, false);
    if (auto saved = SaveState(); !saved) return saved;
    return ScanInstalled();
}

Expected<void, Str> ModStoreService::SetEnabled(StrView id, bool enabled) {
    if (!IsSafeModId(id)) {
        return std::unexpected(std::format("invalid mod id '{}'", id));
    }
    if (FindInstalled(id) == nullptr) {
        return std::unexpected(std::format("mod '{}' is not installed", id));
    }
    m_state.SetEnabled(id, enabled);
    if (auto saved = SaveState(); !saved) return saved;
    for (InstalledModRecord& rec : m_installed) {
        if (rec.id == id) {
            rec.enabled = enabled;
            break;
        }
    }
    ++m_revision;
    return {};
}

Expected<void, Str> ModStoreService::MoveLoadOrder(StrView id, i32 delta) {
    if (!IsSafeModId(id)) {
        return std::unexpected(std::format("invalid mod id '{}'", id));
    }
    if (FindInstalled(id) == nullptr) {
        return std::unexpected(std::format("mod '{}' is not installed", id));
    }
    if (!m_state.MoveInLoadOrder(id, delta)) {
        return {};
    }
    if (auto saved = SaveState(); !saved) return saved;
    SortInstalledByLoadOrder();
    ++m_revision;
    return {};
}

Expected<void, Str> ModStoreService::SetLoadOrder(Span<const Str> order) {
    if (!m_state.SetLoadOrder(order)) {
        return std::unexpected(Str{"load order contains an invalid mod id"});
    }
    if (auto saved = SaveState(); !saved) return saved;
    SortInstalledByLoadOrder();
    ++m_revision;
    return {};
}

ModStoreItemStatus ModStoreService::ClassifyItem(const ModCatalogEntry& entry, const InstalledModRecord* installed,
                                                 Str& reason_out) const {
    reason_out.clear();
    if (!m_config.engine_version.empty() && !entry.min_engine_version.empty() &&
        ParseVersion(m_config.engine_version) && ParseVersion(entry.min_engine_version) &&
        CompareVersions(m_config.engine_version, entry.min_engine_version) < 0) {
        reason_out = std::format("Requires engine v{}", entry.min_engine_version);
        return ModStoreItemStatus::Incompatible;
    }
    if (installed == nullptr) return ModStoreItemStatus::Available;
    if (IsVersionUpdateAvailable(entry, *installed)) return ModStoreItemStatus::UpdateAvailable;
    return ModStoreItemStatus::Installed;
}

ModBatchOutcome ModStoreService::ExecutePlannedBatch(const ModInstallPlan& plan) {
    ModBatchOutcome outcome{};
    outcome.skipped = plan.already_up_to_date;
    if (plan.ordered_ids.empty()) {
        outcome.ok = true;
        return outcome;
    }
    if (m_config.mods_dir.empty()) {
        outcome.error = "mods directory is not configured";
        return outcome;
    }

    const fs::path mods_path = core::PathFromUtf8(m_config.mods_dir);
    const fs::path rollback_dir = mods_path / core::PathFromUtf8(kRollbackDirName);
    std::error_code ec;
    fs::create_directories(mods_path, ec);
    if (ec) {
        outcome.error = std::format("failed to prepare mods directory: {}", ec.message());
        return outcome;
    }
    fs::remove_all(rollback_dir, ec);
    ec.clear();
    fs::create_directories(rollback_dir, ec);
    if (ec) {
        outcome.error = std::format("failed to prepare rollback directory: {}", ec.message());
        return outcome;
    }

    struct BackupEntry {
        fs::path original{};
        fs::path backup{};
    };
    std::vector<BackupEntry> backups{};
    std::vector<fs::path> touched_targets{};
    usize backup_seq = 0u;

    for (const Str& id : plan.ordered_ids) {
        const auto candidates = CandidateArchivePaths(mods_path, id, FindInstalled(id));
        for (const fs::path& src : candidates) {
            if (!fs::exists(src, ec) || ec) continue;
            const fs::path bak =
                rollback_dir / std::format("bak-{}-{}", backup_seq++, core::PathToUtf8(src.filename()));
            fs::copy_file(src, bak, fs::copy_options::overwrite_existing, ec);
            if (ec) {
                fs::remove_all(rollback_dir, ec);
                outcome.error = std::format("failed to back up '{}': {}", core::PathToUtf8(src), ec.message());
                return outcome;
            }
            backups.push_back(BackupEntry{.original = src, .backup = bak});
        }
    }

    const ModState saved_state = m_state;
    auto rollback = [&](Str reason) -> ModBatchOutcome {
        std::error_code rb_ec;
        for (const fs::path& p : touched_targets) {
            fs::remove(p, rb_ec);
        }
        for (const BackupEntry& b : backups) {
            fs::copy_file(b.backup, b.original, fs::copy_options::overwrite_existing, rb_ec);
        }
        fs::remove_all(rollback_dir, rb_ec);
        m_state = saved_state;
        (void)ScanInstalled();
        return ModBatchOutcome{
            .ok = false,
            .rolled_back = true,
            .installed = {},
            .skipped = plan.already_up_to_date,
            .error = std::move(reason),
        };
    };

    ++m_generation;
    const u64 active_gen = m_generation;
    outcome.installed.reserve(plan.ordered_ids.size());
    for (const Str& id : plan.ordered_ids) {
        const ModCatalogEntry* entry = FindCatalogEntry(id);
        if (entry == nullptr) {
            return rollback(std::format("mod '{}' disappeared from catalog during batch install", id));
        }
        auto installed = InstallVerifiedMod(*entry, m_config.mods_dir, m_config.fetch_fn, active_gen, active_gen,
                                            EntryAllowsCustomSource(id));
        if (!installed) {
            return rollback(std::move(installed.error()));
        }
        touched_targets.push_back(core::PathFromUtf8(installed->installed_path));
        outcome.installed.push_back(std::move(*installed));
    }

    fs::remove_all(rollback_dir, ec);
    for (const ModInstallOutcome& inst : outcome.installed) {
        if (!m_state.HasEntry(inst.id)) {
            m_state.SetEnabled(inst.id, true);
        } else {
            m_state.EnsureInLoadOrder(inst.id);
        }
        SetSelected(inst.id, false);
    }
    if (auto saved = SaveState(); !saved) {
        outcome.ok = false;
        outcome.error = std::move(saved.error());
        return outcome;
    }
    if (auto scanned = ScanInstalled(); !scanned) {
        outcome.ok = false;
        outcome.error = std::move(scanned.error());
        return outcome;
    }

    outcome.ok = true;
    return outcome;
}

bool ModStoreService::EntryAllowsCustomSource(StrView id) const noexcept {
    for (usize i = 0u; i < m_catalog.size(); ++i) {
        if (m_catalog[i].id == id) {
            return i < m_catalog_meta.size() ? m_catalog_meta[i].allow_custom_source : false;
        }
    }
    return false;
}

void ModStoreService::SortInstalledByLoadOrder() {
    for (InstalledModRecord& rec : m_installed) {
        const auto it = std::ranges::find(m_state.load_order, rec.id);
        rec.load_order_index = it == m_state.load_order.end() ? m_state.load_order.size()
                                                              : static_cast<usize>(it - m_state.load_order.begin());
    }
    std::ranges::sort(m_installed, [](const InstalledModRecord& a, const InstalledModRecord& b) {
        if (a.load_order_index != b.load_order_index) return a.load_order_index < b.load_order_index;
        return a.id < b.id;
    });
}

} // namespace client::updater
