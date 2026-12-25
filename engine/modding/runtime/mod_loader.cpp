#include <openbof/modding/mod_loader.hpp>
#include <openbof/modding/prototype_luau.hpp>

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <utility>

namespace openbof::modding {
namespace {

using LocaleLayers = ankerl::unordered_dense::map<Str, std::vector<StrView>>;
using MergedLocales = ankerl::unordered_dense::map<Str, Str>;

Expected<void, ModLoadError> LoadStage1Toml(const std::vector<ModPackage>& packages, PrototypeRegistry& staged,
                                            Stage1Report& report, LocaleLayers& locale_layers) {
    for (const ModPackage& pkg : packages) {
        for (const auto& [path, toml_src] : pkg.data_toml_files) {
            auto loaded = staged.LoadToml(toml_src, pkg.manifest.id);
            if (!loaded) {
                return std::unexpected(ModLoadError{ModLoaderStage::Planned, pkg.manifest.id,
                                                    "validation failed for '" + path + "'", std::move(loaded.error())});
            }
            ++report.toml_files_loaded;
            report.toml_entries_applied += *loaded;
        }
        for (const auto& [lang, toml_src] : pkg.locale_toml_files) {
            locale_layers[lang].push_back(toml_src);
        }
    }
    return {};
}

Expected<void, ModLoadError> MergeStage1Locales(const LocaleLayers& locale_layers, MergedLocales& locales,
                                                Stage1Report& report) {
    for (const auto& [lang, layers] : locale_layers) {
        auto merged = DeepMergeTomlLayers(layers);
        if (!merged) {
            return std::unexpected(
                ModLoadError{ModLoaderStage::Planned,
                             {},
                             "locale deep-merge failed for '" + lang + "': " + merged.error().message,
                             {}});
        }
        locales.insert_or_assign(lang, std::move(*merged));
        ++report.merged_locale_count;
    }
    return {};
}

Expected<void, ModLoadError> RunStage1LuauPhase(const std::vector<ModPackage>& packages, sim::LuauHost& data,
                                                const Str ModPackage::* field, StrView phase_name) {
    for (const ModPackage& pkg : packages) {
        const Str& source = pkg.*field;
        if (source.empty()) continue;
        const Str chunk = pkg.manifest.id + "/" + Str(phase_name);
        if (auto r = data.EvalModChunk(pkg.manifest.id, chunk, source); !r) {
            return std::unexpected(
                ModLoadError{ModLoaderStage::Planned, pkg.manifest.id, "Stage 1 Luau error: " + r.error().message, {}});
        }
    }
    return {};
}

Expected<void, ModLoadError> RunStage1LuauPhases(const std::vector<ModPackage>& packages, sim::LuauHost& data) {
    if (auto r = RunStage1LuauPhase(packages, data, &ModPackage::data_luau, "data.luau"); !r) return r;
    if (auto r = RunStage1LuauPhase(packages, data, &ModPackage::data_updates_luau, "data-updates.luau"); !r) return r;
    return RunStage1LuauPhase(packages, data, &ModPackage::data_final_fixes_luau, "data-final-fixes.luau");
}

ModLoadError Stage1ValidationError(const sim::LuauHost& data, Str message, std::vector<ValidationIssue> issues) {
    Str culprit;
    if (!issues.empty()) {
        const auto& first = issues.front();
        if (const auto* record = data.Prototypes().find(first.category, first.id))
            culprit = record->Writer(first.field);
    }
    return ModLoadError{ModLoaderStage::Planned, std::move(culprit), std::move(message), std::move(issues)};
}

} // namespace

TwoStageModLoader::TwoStageModLoader(sim::SimWorld& world, sim::LuauQuotas quotas)
    : m_quotas(quotas), m_luau(world, quotas) {}

Expected<PackPlan, ModLoadError> TwoStageModLoader::PlanMods(std::vector<ModPackage> packages, io::Version sdk_version,
                                                             io::PackageOrder order) {
    if (m_stage == ModLoaderStage::Stage2Active)
        return std::unexpected(ModLoadError{m_stage, {}, "Reset active controls before selecting new packs", {}});
    std::vector<PackManifest> manifests;
    manifests.reserve(packages.size());
    ankerl::unordered_dense::map<Str, usize> by_id;

    for (usize i = 0; i < packages.size(); ++i) {
        manifests.push_back(packages[i].manifest);
        by_id.insert_or_assign(packages[i].manifest.id, i);
    }

    auto resolved = ResolvePackLoadOrder(manifests, sdk_version, order);
    if (!resolved) {
        return std::unexpected(
            ModLoadError{ModLoaderStage::Idle, resolved.error().pack_id, resolved.error().detail, {}});
    }

    m_ordered_packages.clear();
    m_ordered_packages.reserve(resolved->order.size());
    for (const PlannedPack& entry : resolved->order) {
        m_ordered_packages.push_back(std::move(packages[by_id.at(entry.id)]));
    }

    m_plan = std::move(*resolved);
    m_stage = ModLoaderStage::Planned;
    return m_plan;
}

Expected<Stage1Report, ModLoadError> TwoStageModLoader::RunStage1Data() {
    if (m_stage != ModLoaderStage::Planned) {
        return std::unexpected(ModLoadError{m_stage, {}, "run_stage1_data requires loader to be in Planned stage", {}});
    }

    // Stage 1 is transactional. Script globals, systems and save writes live only in
    // this data VM. Stage 2 receives the frozen records after all validation succeeds.
    auto staged = m_prototypes;
    staged.clear();
    sim::SimWorld scratch;
    sim::LuauHost data(scratch, m_quotas);
    MergedLocales locales;
    Stage1Report report{};
    LocaleLayers locale_layers;

    if (auto r = LoadStage1Toml(m_ordered_packages, staged, report, locale_layers); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = MergeStage1Locales(locale_layers, locales, report); !r) return std::unexpected(std::move(r.error()));

    // Export TOML prototypes into Luau PrototypeDb so Stage 1 scripts can patch/extend them.
    ExportToLuauDb(staged, data.Prototypes());

    if (auto r = RunStage1LuauPhases(m_ordered_packages, data); !r) return std::unexpected(std::move(r.error()));

    auto imported = ImportFromLuauDb(staged, data.Prototypes(), "luau_stage1", true);
    if (!imported)
        return std::unexpected(
            Stage1ValidationError(data, "Stage 1 Luau prototype validation failed", std::move(imported.error())));
    report.luau_prototypes_imported = *imported;
    if (auto frozen = staged.Freeze(); !frozen)
        return std::unexpected(
            Stage1ValidationError(data, "Stage 1 prototype reference validation failed", std::move(frozen.error())));
    report.total_prototypes = staged.TotalCount();

    m_prototypes = std::move(staged);
    data.Prototypes().Freeze();
    m_luau.Prototypes() = std::move(data.Prototypes());
    m_merged_locales.clear();
    m_merged_locales.reserve(locales.size());
    for (auto& [k, v] : locales) m_merged_locales.emplace_back(k, std::move(v));
    std::ranges::sort(m_merged_locales, {}, &std::pair<Str, Str>::first);
    m_stage = ModLoaderStage::Stage1Frozen;
    return report;
}

Expected<Stage2Report, ModLoadError> TwoStageModLoader::RunStage2Control(const sim::ControlActivation& activation) {
    if (m_stage != ModLoaderStage::Stage1Frozen) {
        return std::unexpected(
            ModLoadError{m_stage, {}, "run_stage2_control requires Stage 1 prototypes to be frozen first", {}});
    }

    std::vector<sim::ModScriptSet> script_sets;
    script_sets.reserve(m_ordered_packages.size());
    Stage2Report report{};

    for (const ModPackage& pkg : m_ordered_packages) {
        if (!pkg.control_luau.empty()) ++report.control_scripts_executed;
        script_sets.push_back(sim::ModScriptSet{
            pkg.manifest.id,
            {},
            {},
            {},
            pkg.control_luau,
        });
    }

    if (auto s2 = m_luau.RunStage2Control(script_sets, activation); !s2) {
        return std::unexpected(
            ModLoadError{ModLoaderStage::Stage1Frozen, {}, "Stage 2 Luau error: " + s2.error().message, {}});
    }

    m_stage = ModLoaderStage::Stage2Active;
    return report;
}

Expected<ModLoadReport, ModLoadError> TwoStageModLoader::LoadAll(std::vector<ModPackage> packages,
                                                                 io::Version sdk_version, io::PackageOrder order) {
    auto planned = PlanMods(std::move(packages), sdk_version, order);
    if (!planned) return std::unexpected(std::move(planned.error()));

    auto s1 = RunStage1Data();
    if (!s1) return std::unexpected(std::move(s1.error()));

    auto s2 = RunStage2Control();
    if (!s2) return std::unexpected(std::move(s2.error()));

    return ModLoadReport{std::move(*planned), *s1, *s2};
}

Expected<void, ModLoadError> TwoStageModLoader::ReloadControl(StrView mod_id, StrView new_control_source) {
    if (m_stage != ModLoaderStage::Stage2Active) {
        return std::unexpected(
            ModLoadError{m_stage, Str(mod_id), "reload_control requires loader to be in Stage2Active stage", {}});
    }
    const u64 hook_cutoff = m_hooks.CurrentToken();
    const u64 trigger_cutoff = m_triggers.CurrentSeq();
    if (auto res = m_luau.ReloadMod(mod_id, new_control_source); !res) {
        (void)m_hooks.UnregisterModAfter(mod_id, hook_cutoff);
        (void)m_triggers.UnregisterModAfter(mod_id, trigger_cutoff);
        return std::unexpected(ModLoadError{m_stage, Str(mod_id), "control reload failed: " + res.error().message, {}});
    }
    (void)m_hooks.UnregisterModBefore(mod_id, hook_cutoff);
    (void)m_triggers.UnregisterModBefore(mod_id, trigger_cutoff);
    return {};
}

void TwoStageModLoader::Reset() {
    m_hooks.clear();
    m_triggers.clear();
    m_prototypes.clear();
    m_luau.Reset();
    m_merged_locales.clear();
    m_ordered_packages.clear();
    m_plan = PackPlan{};
    m_stage = ModLoaderStage::Idle;
}

Opt<StrView> TwoStageModLoader::MergedLocale(StrView locale_key) const noexcept {
    const auto it = std::ranges::lower_bound(m_merged_locales, locale_key, {}, &std::pair<Str, Str>::first);
    if (it == m_merged_locales.end() || it->first != locale_key) return std::nullopt;
    return StrView{it->second};
}

} // namespace openbof::modding
