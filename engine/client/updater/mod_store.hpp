#pragma once

// Verified mod store catalog parser, update summary, and atomic install/rollback service.

#include <engine/client/updater/updater.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <vector>

namespace client::updater {

inline constexpr core::usize kModStoreMaxCatalogEntries = 512u;
inline constexpr core::u64 kModStoreMaxDownloadBytes = core::u64{256u} << 20u;

struct ModCatalogEntry {
    core::Str id;
    core::Str name;
    core::Str version;
    core::Str category;
    core::Str download_url;
    core::Str sha256;
    core::u64 size_bytes = 0u;
    core::Str min_engine_version;
    std::vector<core::Str> dependencies;
    bool default_enabled = false;
    bool has_native_payload = false;
};

struct InstalledModInfo {
    core::Str id;
    core::Str version;
    core::Str sha256;
    bool enabled = true;
};

struct ModStoreSummary {
    core::usize installed_count = 0u;
    core::usize update_available_count = 0u;
    std::vector<core::Str> updatable_ids;
};

struct ModInstallOutcome {
    core::Str id;
    core::Str installed_path;
    core::Str sha256;
    bool removed_legacy_pk4 = false;
};

[[nodiscard]] core::Expected<void, core::Str> ValidateModStoreUrl(core::StrView url, bool allow_custom_source);

[[nodiscard]] core::Expected<std::vector<ModCatalogEntry>, core::Str> ParseModCatalogJson(core::StrView json_text);

[[nodiscard]] ModStoreSummary ComputeModStoreSummary(core::Span<const InstalledModInfo> installed,
                                                     core::Span<const ModCatalogEntry> catalog,
                                                     core::StrView category_filter = {});

[[nodiscard]] core::Expected<ModInstallOutcome, core::Str>
InstallVerifiedMod(const ModCatalogEntry& entry, core::StrView mods_dir, const UpdateFetchFn& fetch_fn,
                   core::u64 request_gen, core::u64 active_gen, bool allow_custom_source = false);

} // namespace client::updater
