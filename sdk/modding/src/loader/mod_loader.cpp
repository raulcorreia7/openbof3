#include <openbof3/modding/mod_loader.hpp>
#include <openbof3/modding/prototype_luau.hpp>

#include <utility>

namespace openbof3::sdk::modding {
namespace {

using LocaleLayers = ankerl::unordered_dense::map<Str, std::vector<StrView>>;
using MergedLocales = ankerl::unordered_dense::map<Str, Str>;

Expected<void, ModLoadError> load_stage1_toml(const std::vector<ModPackage>& packages, PrototypeRegistry& staged,
                                              Stage1Report& report, LocaleLayers& locale_layers) {
    for (const ModPackage& pkg : packages) {
        for (const auto& [path, toml_src] : pkg.data_toml_files) {
            auto loaded = staged.load_toml(toml_src, pkg.manifest.id);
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

Expected<void, ModLoadError> merge_stage1_locales(const LocaleLayers& locale_layers, MergedLocales& locales,
                                                  Stage1Report& report) {
    for (const auto& [lang, layers] : locale_layers) {
        auto merged = deep_merge_toml_layers(layers);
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

Expected<void, ModLoadError> run_stage1_luau_phase(const std::vector<ModPackage>& packages, engine::sim::LuauHost& data,
                                                   const Str ModPackage::* field, StrView phase_name) {
    for (const ModPackage& pkg : packages) {
        const Str& source = pkg.*field;
        if (source.empty()) continue;
        const Str chunk = pkg.manifest.id + "/" + Str(phase_name);
        if (auto r = data.eval_mod_chunk(pkg.manifest.id, chunk, source); !r) {
            return std::unexpected(ModLoadError{
                ModLoaderStage::Planned, pkg.manifest.id, "Stage 1 Luau error: " + r.error().message, {}});
        }
    }
    return {};
}

Expected<void, ModLoadError> run_stage1_luau_phases(const std::vector<ModPackage>& packages,
                                                    engine::sim::LuauHost& data) {
    if (auto r = run_stage1_luau_phase(packages, data, &ModPackage::data_luau, "data.luau"); !r) return r;
    if (auto r = run_stage1_luau_phase(packages, data, &ModPackage::data_updates_luau, "data-updates.luau"); !r)
        return r;
    return run_stage1_luau_phase(packages, data, &ModPackage::data_final_fixes_luau, "data-final-fixes.luau");
}

ModLoadError stage1_validation_error(const engine::sim::LuauHost& data, Str message,
                                     std::vector<ValidationIssue> issues) {
    Str culprit;
    if (!issues.empty()) {
        const auto& first = issues.front();
        if (const auto* record = data.prototypes().find(first.category, first.id))
            culprit = record->writer(first.field);
    }
    return ModLoadError{ModLoaderStage::Planned, std::move(culprit), std::move(message), std::move(issues)};
}

} // namespace

TwoStageModLoader::TwoStageModLoader(engine::sim::SimWorld& world, engine::sim::LuauQuotas quotas)
    : quotas_(quotas), luau_(world, quotas) {}

Expected<PackPlan, ModLoadError> TwoStageModLoader::plan_mods(std::vector<ModPackage> packages,
                                                              foundation::io::version sdk_version,
                                                              foundation::io::package_order order) {
    if (stage_ == ModLoaderStage::Stage2Active)
        return std::unexpected(ModLoadError{stage_, {}, "Reset active controls before selecting new packs", {}});
    std::vector<PackManifest> manifests;
    manifests.reserve(packages.size());
    ankerl::unordered_dense::map<Str, usize> by_id;

    for (usize i = 0; i < packages.size(); ++i) {
        manifests.push_back(packages[i].manifest);
        by_id.insert_or_assign(packages[i].manifest.id, i);
    }

    auto resolved = resolve_pack_load_order(manifests, sdk_version, order);
    if (!resolved) {
        return std::unexpected(
            ModLoadError{ModLoaderStage::Idle, resolved.error().pack_id, resolved.error().detail, {}});
    }

    ordered_packages_.clear();
    ordered_packages_.reserve(resolved->order.size());
    for (const PlannedPack& entry : resolved->order) {
        ordered_packages_.push_back(std::move(packages[by_id.at(entry.id)]));
    }

    plan_ = std::move(*resolved);
    stage_ = ModLoaderStage::Planned;
    return plan_;
}

Expected<Stage1Report, ModLoadError> TwoStageModLoader::run_stage1_data() {
    if (stage_ != ModLoaderStage::Planned) {
        return std::unexpected(ModLoadError{stage_, {}, "run_stage1_data requires loader to be in Planned stage", {}});
    }

    // Stage 1 is transactional. Script globals, systems and save writes live only in
    // this data VM. Stage 2 receives the frozen records after all validation succeeds.
    auto staged = prototypes_;
    staged.clear();
    engine::sim::SimWorld scratch;
    engine::sim::LuauHost data(scratch, quotas_);
    MergedLocales locales;
    Stage1Report report{};
    LocaleLayers locale_layers;

    if (auto r = load_stage1_toml(ordered_packages_, staged, report, locale_layers); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = merge_stage1_locales(locale_layers, locales, report); !r)
        return std::unexpected(std::move(r.error()));

    // Export TOML prototypes into Luau PrototypeDb so Stage 1 scripts can patch/extend them.
    export_to_luau_db(staged, data.prototypes());

    if (auto r = run_stage1_luau_phases(ordered_packages_, data); !r)
        return std::unexpected(std::move(r.error()));

    auto imported = import_from_luau_db(staged, data.prototypes(), "luau_stage1", true);
    if (!imported)
        return std::unexpected(
            stage1_validation_error(data, "Stage 1 Luau prototype validation failed", std::move(imported.error())));
    report.luau_prototypes_imported = *imported;
    if (auto frozen = staged.freeze(); !frozen)
        return std::unexpected(
            stage1_validation_error(data, "Stage 1 prototype reference validation failed", std::move(frozen.error())));
    report.total_prototypes = staged.total_count();

    prototypes_ = std::move(staged);
    data.prototypes().freeze();
    luau_.prototypes() = std::move(data.prototypes());
    merged_locales_ = std::move(locales);
    stage_ = ModLoaderStage::Stage1Frozen;
    return report;
}

Expected<Stage2Report, ModLoadError>
TwoStageModLoader::run_stage2_control(const engine::sim::ControlActivation& activation) {
    if (stage_ != ModLoaderStage::Stage1Frozen) {
        return std::unexpected(
            ModLoadError{stage_, {}, "run_stage2_control requires Stage 1 prototypes to be frozen first", {}});
    }

    std::vector<engine::sim::ModScriptSet> script_sets;
    script_sets.reserve(ordered_packages_.size());
    Stage2Report report{};

    for (const ModPackage& pkg : ordered_packages_) {
        if (!pkg.control_luau.empty()) ++report.control_scripts_executed;
        script_sets.push_back(engine::sim::ModScriptSet{
            pkg.manifest.id,
            {},
            {},
            {},
            pkg.control_luau,
        });
    }

    if (auto s2 = luau_.run_stage2_control(script_sets, activation); !s2) {
        return std::unexpected(
            ModLoadError{ModLoaderStage::Stage1Frozen, {}, "Stage 2 Luau error: " + s2.error().message, {}});
    }

    stage_ = ModLoaderStage::Stage2Active;
    return report;
}

Expected<ModLoadReport, ModLoadError> TwoStageModLoader::load_all(std::vector<ModPackage> packages,
                                                                  foundation::io::version sdk_version,
                                                                  foundation::io::package_order order) {
    auto planned = plan_mods(std::move(packages), sdk_version, order);
    if (!planned) return std::unexpected(std::move(planned.error()));

    auto s1 = run_stage1_data();
    if (!s1) return std::unexpected(std::move(s1.error()));

    auto s2 = run_stage2_control();
    if (!s2) return std::unexpected(std::move(s2.error()));

    return ModLoadReport{std::move(*planned), *s1, *s2};
}

Expected<void, ModLoadError> TwoStageModLoader::reload_control(StrView mod_id, StrView new_control_source) {
    if (stage_ != ModLoaderStage::Stage2Active) {
        return std::unexpected(
            ModLoadError{stage_, Str(mod_id), "reload_control requires loader to be in Stage2Active stage", {}});
    }
    if (auto res = luau_.reload_mod(mod_id, new_control_source); !res) {
        return std::unexpected(ModLoadError{stage_, Str(mod_id), "control reload failed: " + res.error().message, {}});
    }
    (void)hooks_.unregister_mod(mod_id);
    (void)triggers_.unregister_mod(mod_id);
    return {};
}

void TwoStageModLoader::reset() {
    hooks_.clear();
    triggers_.clear();
    prototypes_.clear();
    luau_.reset();
    merged_locales_.clear();
    ordered_packages_.clear();
    plan_ = PackPlan{};
    stage_ = ModLoaderStage::Idle;
}

Opt<StrView> TwoStageModLoader::merged_locale(StrView locale_key) const noexcept {
    const auto it = merged_locales_.find(Str(locale_key));
    if (it == merged_locales_.end()) return std::nullopt;
    return StrView{it->second};
}

} // namespace openbof3::sdk::modding
