#pragma once

// Verified mod store catalog parser (TOML + JSON), URL resolver, update summary,
// archive manifest inspector, and atomic install/rollback primitive.

#include <engine/client/updater/updater.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <vector>

namespace client::updater {

struct ModCatalogEntry {
    core::Str id{};
    core::Str name{};
    core::Str description{};
    core::Str version{};
    core::Str category{};
    core::Str download_url{};
    core::Str sha256{};
    core::u64 size_bytes = 0u;
    core::Str min_engine_version{};
    core::Str preview_url{};
    std::vector<core::Str> dependencies{};
    std::vector<core::Str> conflicts{};
    std::vector<core::Str> tags{};
    bool default_enabled = false;
    bool restart_required = false;
    bool has_native_payload = false;
};

struct ModArchiveManifest {
    core::Str id{};
    core::Str name{};
    core::Str version{};
    core::Str description{};
    core::Str category{};
    std::vector<core::Str> dependencies{};
    std::vector<core::Str> conflicts{};
};

struct InstalledModInfo {
    core::Str id{};
    core::Str version{};
    core::Str sha256{};
    bool enabled = true;
};

struct ModStoreSummary {
    core::usize installed_count = 0u;
    core::usize update_available_count = 0u;
    std::vector<core::Str> updatable_ids{};
};

struct ModInstallOutcome {
    core::Str id{};
    core::Str installed_path{};
    core::Str sha256{};
    bool removed_legacy_pk4 = false;
};

[[nodiscard]] bool IsSafeModId(core::StrView id) noexcept;

[[nodiscard]] core::Expected<void, core::Str> ValidateModStoreUrl(core::StrView url, bool allow_custom_source);

[[nodiscard]] core::Expected<core::Str, core::Str> ResolveModStoreUrl(core::StrView url, core::StrView base_url = {});

[[nodiscard]] core::Expected<core::Str, core::Str> ResolveModStoreFileUri(core::StrView file_uri);

[[nodiscard]] core::Str PathToModStoreFileUri(core::StrView local_path);

[[nodiscard]] core::Expected<std::vector<ModCatalogEntry>, core::Str> ParseModCatalogToml(core::StrView toml_text,
                                                                                          core::StrView base_url = {});

[[nodiscard]] core::Expected<std::vector<ModCatalogEntry>, core::Str> ParseModCatalogJson(core::StrView json_text,
                                                                                          core::StrView base_url = {});

[[nodiscard]] core::Expected<std::vector<ModCatalogEntry>, core::Str> ParseModCatalog(core::StrView text,
                                                                                      core::StrView base_url = {});

[[nodiscard]] core::Expected<ModArchiveManifest, core::Str> InspectModArchiveBytes(core::ByteSpan archive_bytes);

[[nodiscard]] ModStoreSummary ComputeModStoreSummary(core::Span<const InstalledModInfo> installed,
                                                     core::Span<const ModCatalogEntry> catalog,
                                                     core::StrView category_filter = {});

[[nodiscard]] core::Expected<ModInstallOutcome, core::Str>
InstallVerifiedMod(const ModCatalogEntry& entry, core::StrView mods_dir, const UpdateFetchFn& fetch_fn,
                   core::u64 request_gen, core::u64 active_gen, bool allow_custom_source = false);

} // namespace client::updater
