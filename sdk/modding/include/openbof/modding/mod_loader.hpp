#pragma once

// Factorio-style Two-Stage Mod Loader for OpenBOF3:
//   Stage 0 (Plan):    Parse pack.toml/mod.toml manifests, validate SDK API & conflicts, compute topological order.
//   Stage 1 (Data):    Load data/*.toml & merge locales/*.toml, run data.luau -> data-updates.luau ->
//                      data-final-fixes.luau in topological order, validate & freeze PrototypeRegistry.
//   Stage 2 (Control): Run control.luau per mod in isolated sandbox with mod saves, wiring HookRegistry &
//                      TriggerRegistry, and supporting safe Stage 2 live control hot-reload.

#include <engine/base/io/vfs.hpp>
#include <engine/sim/luau_host.hpp>
#include <engine/sim/world.hpp>
#include <openbof/modding/hook_registry.hpp>
#include <openbof/modding/package_host.hpp>
#include <openbof/modding/prototype_registry.hpp>
#include <openbof/modding/trigger_registry.hpp>
#include <openbof/sdk/pack.hpp>
#include <openbof/sdk/types.hpp>

#include <ankerl/unordered_dense.h>
#include <memory>
#include <utility>
#include <vector>

namespace openbof::modding {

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

class TwoStageModLoader {
public:
    explicit TwoStageModLoader(sim::SimWorld& world, sim::LuauQuotas quotas = {});

    TwoStageModLoader(const TwoStageModLoader&) = delete;
    TwoStageModLoader& operator=(const TwoStageModLoader&) = delete;

    // Stage 0: Resolve dependencies, SDK API compatibility, conflicts, and TotalConversion replacements.
    [[nodiscard]] Expected<PackPlan, ModLoadError> PlanMods(std::vector<ModPackage> packages,
                                                            io::Version sdk_version = {1, 0, 0},
                                                            io::PackageOrder order = io::PackageOrder::ByLevel);

    // Stage 1: Load data/*.toml + locales/*.toml, run data -> data-updates -> data-final-fixes, validate & freeze.
    [[nodiscard]] Expected<Stage1Report, ModLoadError> RunStage1Data();

    // Stage 2: Run control.luau per mod in topological order against frozen prototypes.
    [[nodiscard]] Expected<Stage2Report, ModLoadError> RunStage2Control(const sim::ControlActivation& activation = {});

    // Full convenience pipeline: Stage 0 -> Stage 1 -> Stage 2.
    [[nodiscard]] Expected<ModLoadReport, ModLoadError> LoadAll(std::vector<ModPackage> packages,
                                                                io::Version sdk_version = {1, 0, 0},
                                                                io::PackageOrder order = io::PackageOrder::ByLevel);

    // Live Stage 2 hot-reload for a single mod: preserves frozen PrototypeRegistry and isolated mod saves.
    [[nodiscard]] Expected<void, ModLoadError> ReloadControl(StrView mod_id, StrView new_control_source);

    void Reset();

    [[nodiscard]] ModLoaderStage Stage() const noexcept { return m_stage; }
    [[nodiscard]] const PackPlan& Plan() const noexcept { return m_plan; }
    [[nodiscard]] PrototypeRegistry& Prototypes() noexcept { return m_prototypes; }
    [[nodiscard]] const PrototypeRegistry& Prototypes() const noexcept { return m_prototypes; }
    [[nodiscard]] HookRegistry& Hooks() noexcept { return m_hooks; }
    [[nodiscard]] const HookRegistry& Hooks() const noexcept { return m_hooks; }
    [[nodiscard]] TriggerRegistry& Triggers() noexcept { return m_triggers; }
    [[nodiscard]] const TriggerRegistry& Triggers() const noexcept { return m_triggers; }
    [[nodiscard]] sim::LuauHost& Luau() noexcept { return m_luau; }
    [[nodiscard]] const sim::LuauHost& Luau() const noexcept { return m_luau; }
    [[nodiscard]] Opt<StrView> MergedLocale(StrView locale_key) const noexcept;

private:
    sim::LuauQuotas m_quotas;
    sim::LuauHost m_luau;
    PrototypeRegistry m_prototypes;
    HookRegistry m_hooks;
    TriggerRegistry m_triggers;

    ModLoaderStage m_stage = ModLoaderStage::Idle;
    PackPlan m_plan{};
    std::vector<ModPackage> m_ordered_packages;
    ankerl::unordered_dense::map<Str, Str> m_merged_locales;
};

} // namespace openbof::modding
