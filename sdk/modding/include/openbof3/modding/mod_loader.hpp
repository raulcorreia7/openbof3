#pragma once

// Factorio-style Two-Stage Mod Loader for OpenBOF3:
//   Stage 0 (Plan):    Parse pack.toml/mod.toml manifests, validate SDK API & conflicts, compute topological order.
//   Stage 1 (Data):    Load data/*.toml & merge locales/*.toml, run data.luau -> data-updates.luau ->
//                      data-final-fixes.luau in topological order, validate & freeze PrototypeRegistry.
//   Stage 2 (Control): Run control.luau per mod in isolated sandbox with mod saves, wiring HookRegistry &
//                      TriggerRegistry, and supporting safe Stage 2 live control hot-reload.

#include <engine/sim/luau_host.hpp>
#include <engine/sim/world.hpp>
#include <foundation/io/vfs.hpp>
#include <openbof3/modding/hook_registry.hpp>
#include <openbof3/modding/prototype_registry.hpp>
#include <openbof3/modding/trigger_registry.hpp>
#include <openbof3/sdk/pack.hpp>
#include <openbof3/sdk/types.hpp>

#include <ankerl/unordered_dense.h>
#include <filesystem>
#include <memory>
#include <utility>
#include <vector>

namespace openbof3::sdk::modding {

enum class ModLoaderStage : u8 {
    Idle = 0,
    Planned,
    Stage1Frozen,
    Stage2Active,
};

struct ModPackage {
    PackManifest manifest{};
    std::vector<std::pair<Str, Str>> data_toml_files;   // (relative_path, toml_source)
    std::vector<std::pair<Str, Str>> locale_toml_files; // (locale_key, toml_source)
    Str data_luau;
    Str data_updates_luau;
    Str data_final_fixes_luau;
    Str control_luau;
    Opt<Str> cook_manifest_json;
};

struct ModLoadError {
    ModLoaderStage stage = ModLoaderStage::Idle;
    Str mod_id;
    Str message;
    std::vector<ValidationIssue> validation_issues;
};

struct Stage1Report {
    usize toml_files_loaded = 0;
    usize toml_entries_applied = 0;
    usize luau_prototypes_imported = 0;
    usize total_prototypes = 0;
    usize merged_locale_count = 0;
};

struct Stage2Report {
    usize control_scripts_executed = 0;
};

struct ModLoadReport {
    PackPlan plan;
    Stage1Report stage1;
    Stage2Report stage2;
};

// Keep the same alias-aware provider used for data and scripts. Mount assets in
// resolved pack order and decode loose files before publishing a reload.
struct MountedPackage {
    ModPackage package;
    std::shared_ptr<const foundation::io::mount> assets;
};

[[nodiscard]] Expected<MountedPackage, ModLoadError> mount_package_from_path(const std::filesystem::path& path);

// Loads a ModPackage from any foundation::io::mount (directory, .pk4 zip archive, or memory mount).
[[nodiscard]] Expected<ModPackage, ModLoadError> load_package_from_mount(const foundation::io::mount& source);
[[nodiscard]] Expected<ModPackage, ModLoadError> load_package_from_directory(const std::filesystem::path& dir);
[[nodiscard]] Expected<ModPackage, ModLoadError> load_package_from_pk4(const std::filesystem::path& pk4_path);
[[nodiscard]] Expected<ModPackage, ModLoadError> load_package_from_path(const std::filesystem::path& path);

class TwoStageModLoader {
public:
    explicit TwoStageModLoader(engine::sim::SimWorld& world, engine::sim::LuauQuotas quotas = {});

    TwoStageModLoader(const TwoStageModLoader&) = delete;
    TwoStageModLoader& operator=(const TwoStageModLoader&) = delete;

    // Stage 0: Resolve dependencies, SDK API compatibility, conflicts, and TotalConversion replacements.
    [[nodiscard]] Expected<PackPlan, ModLoadError>
    plan_mods(std::vector<ModPackage> packages, foundation::io::version sdk_version = {1, 0, 0},
              foundation::io::package_order order = foundation::io::package_order::by_level);

    // Stage 1: Load data/*.toml + locales/*.toml, run data -> data-updates -> data-final-fixes, validate & freeze.
    [[nodiscard]] Expected<Stage1Report, ModLoadError> run_stage1_data();

    // Stage 2: Run control.luau per mod in topological order against frozen prototypes.
    [[nodiscard]] Expected<Stage2Report, ModLoadError> run_stage2_control();

    // Full convenience pipeline: Stage 0 -> Stage 1 -> Stage 2.
    [[nodiscard]] Expected<ModLoadReport, ModLoadError>
    load_all(std::vector<ModPackage> packages, foundation::io::version sdk_version = {1, 0, 0},
             foundation::io::package_order order = foundation::io::package_order::by_level);

    // Live Stage 2 hot-reload for a single mod: preserves frozen PrototypeRegistry and isolated mod saves.
    [[nodiscard]] Expected<void, ModLoadError> reload_control(StrView mod_id, StrView new_control_source);

    void reset();

    [[nodiscard]] ModLoaderStage stage() const noexcept { return stage_; }
    [[nodiscard]] const PackPlan& plan() const noexcept { return plan_; }
    [[nodiscard]] PrototypeRegistry& prototypes() noexcept { return prototypes_; }
    [[nodiscard]] const PrototypeRegistry& prototypes() const noexcept { return prototypes_; }
    [[nodiscard]] HookRegistry& hooks() noexcept { return hooks_; }
    [[nodiscard]] const HookRegistry& hooks() const noexcept { return hooks_; }
    [[nodiscard]] TriggerRegistry& triggers() noexcept { return triggers_; }
    [[nodiscard]] const TriggerRegistry& triggers() const noexcept { return triggers_; }
    [[nodiscard]] engine::sim::LuauHost& luau() noexcept { return luau_; }
    [[nodiscard]] const engine::sim::LuauHost& luau() const noexcept { return luau_; }
    [[nodiscard]] Opt<StrView> merged_locale(StrView locale_key) const noexcept;

private:
    engine::sim::SimWorld& world_;
    engine::sim::LuauQuotas quotas_;
    engine::sim::LuauHost luau_;
    PrototypeRegistry prototypes_;
    HookRegistry hooks_;
    TriggerRegistry triggers_;

    ModLoaderStage stage_ = ModLoaderStage::Idle;
    PackPlan plan_{};
    std::vector<ModPackage> ordered_packages_;
    ankerl::unordered_dense::map<Str, Str> merged_locales_;
};

} // namespace openbof3::sdk::modding
