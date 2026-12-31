#pragma once

// Multi-catalog mod store service: catalog fetch/merge, installed .zip/.pk4 scan,
// persistent mod_state.toml, dependency/conflict planning, and atomic batch install/rollback.

#include <engine/client/updater/mod_store.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <vector>

namespace client::updater {

inline constexpr core::StrView kModStateFileName = "mod_state.toml";

struct ModCatalogSource {
    core::Str url{};
    core::Str label{};
    bool allow_custom_source = true;
};

struct ModStateEntry {
    core::Str id{};
    bool enabled = true;
};

struct ModState {
    core::i32 schema = 1;
    std::vector<core::Str> load_order{};
    std::vector<ModStateEntry> entries{};

    [[nodiscard]] bool HasEntry(core::StrView id) const noexcept;
    [[nodiscard]] bool IsEnabled(core::StrView id, bool fallback = true) const noexcept;
    void SetEnabled(core::StrView id, bool enabled);
    void EnsureInLoadOrder(core::StrView id);
    void Remove(core::StrView id);
    bool MoveInLoadOrder(core::StrView id, core::i32 delta);
    bool SetLoadOrder(core::Span<const core::Str> order);
};

enum class ModStoreItemStatus : core::u8 {
    Available = 0u,
    Installed,
    UpdateAvailable,
    Incompatible,
};

struct InstalledModRecord {
    core::Str id{};
    core::Str name{};
    core::Str version{};
    core::Str description{};
    core::Str category{};
    core::Str sha256{};
    core::Str archive_path{};
    core::u64 size_bytes = 0u;
    std::vector<core::Str> dependencies{};
    std::vector<core::Str> conflicts{};
    bool enabled = true;
    bool is_legacy_pk4 = false;
    core::usize load_order_index = 0u;
};

struct ModStoreItem {
    ModCatalogEntry entry{};
    ModStoreItemStatus status = ModStoreItemStatus::Available;
    core::Str installed_version{};
    core::Str installed_path{};
    core::Str status_reason{};
    bool installed = false;
    bool enabled = false;
    bool selected = false;
    bool allow_custom_source = false;
};

struct ModStoreQuery {
    core::Str category{};
    core::Str search_text{};
    core::Opt<ModStoreItemStatus> status_filter{};
    bool installed_only = false;
    bool updates_only = false;
};

struct ModInstallPlan {
    std::vector<core::Str> ordered_ids{};
    std::vector<core::Str> auto_added_dependencies{};
    std::vector<core::Str> already_up_to_date{};
};

struct ModCatalogRefreshResult {
    bool ok = false;
    core::usize catalogs_loaded = 0u;
    core::usize entries_loaded = 0u;
    std::vector<core::Str> errors{};
};

struct ModBatchOutcome {
    bool ok = false;
    bool rolled_back = false;
    std::vector<ModInstallOutcome> installed{};
    std::vector<core::Str> skipped{};
    core::Str error{};
};

struct ModStoreConfig {
    core::Str mods_dir{};
    core::Str engine_version{};
    std::vector<ModCatalogSource> catalogs{};
    UpdateFetchFn fetch_fn{};
    bool allow_custom_sources = true;
};

[[nodiscard]] core::Str SerializeModStateToml(const ModState& state);
[[nodiscard]] core::Expected<ModState, core::Str> ParseModStateToml(core::StrView toml_text);

// Default fetch callback supporting file:// (files and local pack directories) and loopback http://.
[[nodiscard]] UpdateFetchFn MakeDefaultModStoreFetch();

// Normalizes a catalog URL or local file/directory path into a catalog URI (appending catalog.toml for directories).
[[nodiscard]] core::Expected<core::Str, core::Str> NormalizeModCatalogSource(core::StrView raw_source);

// Inspects a .zip or .pk4 mod archive on disk (reading pack.toml or mod.toml).
[[nodiscard]] core::Expected<InstalledModRecord, core::Str> InspectModArchiveFile(core::StrView archive_path);

class ModStoreService {
public:
    explicit ModStoreService(ModStoreConfig config = {});

    void AddCatalogSource(ModCatalogSource source);

    [[nodiscard]] core::StrView ModsDir() const noexcept { return m_config.mods_dir; }
    [[nodiscard]] const std::vector<ModCatalogEntry>& CatalogEntries() const noexcept { return m_catalog; }
    [[nodiscard]] const std::vector<InstalledModRecord>& InstalledMods() const noexcept { return m_installed; }
    [[nodiscard]] const ModState& State() const noexcept { return m_state; }
    [[nodiscard]] core::u64 Revision() const noexcept { return m_revision; }

    // Fetch, validate, and merge all configured catalogs (first catalog wins on duplicate IDs).
    [[nodiscard]] ModCatalogRefreshResult RefreshCatalogs();

    // Scan mods_dir for .zip/.pk4 archives and synchronize persistent mod_state.toml.
    [[nodiscard]] core::Expected<void, core::Str> ScanInstalled();
    [[nodiscard]] core::Expected<void, core::Str> SaveState() const;

    // Browse, filter, and pick-and-choose selection.
    [[nodiscard]] std::vector<core::Str> Categories() const;
    [[nodiscard]] std::vector<ModStoreItem> Query(const ModStoreQuery& query = {}) const;
    [[nodiscard]] const ModCatalogEntry* FindCatalogEntry(core::StrView id) const noexcept;
    [[nodiscard]] const InstalledModRecord* FindInstalled(core::StrView id) const noexcept;
    [[nodiscard]] ModStoreSummary Summary(core::StrView category_filter = {}) const;

    void SetSelected(core::StrView id, bool selected);
    bool ToggleSelected(core::StrView id);
    void ClearSelection();
    [[nodiscard]] bool IsSelected(core::StrView id) const noexcept;
    [[nodiscard]] const std::vector<core::Str>& SelectedIds() const noexcept { return m_selected_ids; }

    // Transitive dependency & conflict resolution (topologically ordered, cycle-safe, conflict-checked).
    [[nodiscard]] core::Expected<ModInstallPlan, core::Str>
    ResolveInstallPlan(core::Span<const core::Str> requested_ids, bool include_updates = true) const;

    // Atomic batch install / update / update-all with full rollback on any failure.
    [[nodiscard]] ModBatchOutcome InstallBatch(core::Span<const core::Str> requested_ids);
    [[nodiscard]] ModBatchOutcome InstallSelected();
    [[nodiscard]] ModBatchOutcome UpdateMods(core::Span<const core::Str> requested_ids = {});
    [[nodiscard]] ModBatchOutcome UpdateAll();

    // Uninstall, enable/disable, and load-order reordering (persists mod_state.toml).
    [[nodiscard]] core::Expected<void, core::Str> Uninstall(core::StrView id);
    [[nodiscard]] core::Expected<void, core::Str> SetEnabled(core::StrView id, bool enabled);
    [[nodiscard]] core::Expected<void, core::Str> MoveLoadOrder(core::StrView id, core::i32 delta);
    [[nodiscard]] core::Expected<void, core::Str> SetLoadOrder(core::Span<const core::Str> order);

private:
    struct CatalogEntryMeta {
        bool allow_custom_source = false;
    };

    [[nodiscard]] ModStoreItemStatus ClassifyItem(const ModCatalogEntry& entry, const InstalledModRecord* installed,
                                                  core::Str& reason_out) const;
    [[nodiscard]] ModBatchOutcome ExecutePlannedBatch(const ModInstallPlan& plan);
    [[nodiscard]] bool EntryAllowsCustomSource(core::StrView id) const noexcept;
    void SortInstalledByLoadOrder();

    ModStoreConfig m_config{};
    std::vector<ModCatalogEntry> m_catalog{};
    std::vector<CatalogEntryMeta> m_catalog_meta{};
    std::vector<InstalledModRecord> m_installed{};
    ModState m_state{};
    std::vector<core::Str> m_selected_ids{};
    core::u64 m_generation = 0u;
    core::u64 m_revision = 0u;
};

} // namespace client::updater
