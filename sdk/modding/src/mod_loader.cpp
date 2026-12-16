#include <foundation/host/directory_mount.hpp>
#include <foundation/host/zip_mount.hpp>
#include <openbof3/modding/mod_loader.hpp>

#include <algorithm>
#include <utility>

namespace openbof3::sdk::modding {

namespace {

[[nodiscard]] Expected<Str, ModLoadError> read_mount_text(const foundation::io::mount& mount, StrView path) {
    auto opened = mount.open(path);
    if (!opened) {
        return std::unexpected(ModLoadError{ModLoaderStage::Idle, {}, "failed to open '" + Str(path) + "'", {}});
    }
    const u64 sz = (*opened)->size();
    std::vector<std::byte> buf(static_cast<usize>(sz));
    if (sz > 0) {
        if (auto r = foundation::io::read_exact(**opened, 0, buf); !r) {
            return std::unexpected(ModLoadError{ModLoaderStage::Idle, {}, "failed to read '" + Str(path) + "'", {}});
        }
    }
    return Str(reinterpret_cast<const char*>(buf.data()), buf.size());
}

[[nodiscard]] Opt<Str> try_read_mount_text(const foundation::io::mount& mount, StrView path) {
    auto st = mount.stat(path);
    if (!st || st->directory) return std::nullopt;
    auto res = read_mount_text(mount, path);
    if (!res) return std::nullopt;
    return std::move(*res);
}

void collect_toml_files(const foundation::io::mount& mount, StrView dir, std::vector<std::pair<Str, Str>>& out,
                        Str& err_out) {
    auto listed = mount.list(dir);
    if (!listed) return;

    std::vector<foundation::io::dir_entry> entries = std::move(*listed);
    std::ranges::sort(entries);

    for (const foundation::io::dir_entry& entry : entries) {
        const Str full_path = dir.empty() ? entry.name : (Str(dir) + "/" + entry.name);
        if (entry.directory) {
            collect_toml_files(mount, full_path, out, err_out);
            if (!err_out.empty()) return;
            continue;
        }
        if (!full_path.ends_with(".toml")) continue;
        auto txt = read_mount_text(mount, full_path);
        if (!txt) {
            err_out = txt.error().message;
            return;
        }
        out.emplace_back(full_path, std::move(*txt));
    }
}

[[nodiscard]] Str locale_key_from_path(StrView path) {
    StrView stem = path;
    if (const usize slash = stem.rfind('/'); slash != StrView::npos) {
        stem = stem.substr(slash + 1u);
    }
    if (stem.ends_with(".toml")) {
        stem = stem.substr(0, stem.size() - 5u);
    }
    return Str(stem);
}

} // namespace

Expected<ModPackage, ModLoadError> load_package_from_mount(const foundation::io::mount& source) {
    // All reads finish before returning. The caller retains ownership of the source.
    ModPackage pkg{};
    const std::shared_ptr<const foundation::io::mount> borrowed(std::shared_ptr<const foundation::io::mount>{},
                                                                &source);
    auto wrapped = wrap_pack_mount(borrowed, &pkg.cook_manifest_json);
    if (!wrapped)
        return std::unexpected(ModLoadError{ModLoaderStage::Idle, {}, std::move(wrapped.error().message), {}});
    const auto& mount = **wrapped;
    Opt<Str> manifest_text = try_read_mount_text(mount, "pack.toml");
    if (!manifest_text) {
        manifest_text = try_read_mount_text(mount, "mod.toml");
    }
    if (!manifest_text) {
        return std::unexpected(
            ModLoadError{ModLoaderStage::Idle, {}, "mod archive/folder missing pack.toml (or mod.toml)", {}});
    }

    auto parsed = parse_pack_manifest(*manifest_text);
    if (!parsed) {
        return std::unexpected(
            ModLoadError{ModLoaderStage::Idle, {}, "invalid pack manifest: " + parsed.error().message, {}});
    }

    pkg.manifest = std::move(*parsed);

    Str read_err;
    collect_toml_files(mount, "data", pkg.data_toml_files, read_err);
    if (!read_err.empty()) {
        return std::unexpected(ModLoadError{ModLoaderStage::Idle, pkg.manifest.id, std::move(read_err), {}});
    }

    std::vector<std::pair<Str, Str>> raw_locales;
    collect_toml_files(mount, "locales", raw_locales, read_err);
    if (!read_err.empty()) {
        return std::unexpected(ModLoadError{ModLoaderStage::Idle, pkg.manifest.id, std::move(read_err), {}});
    }
    for (auto& [path, text] : raw_locales) {
        pkg.locale_toml_files.emplace_back(locale_key_from_path(path), std::move(text));
    }

    if (auto s = try_read_mount_text(mount, "scripts/data.luau")) pkg.data_luau = std::move(*s);
    if (auto s = try_read_mount_text(mount, "scripts/data-updates.luau")) pkg.data_updates_luau = std::move(*s);
    if (auto s = try_read_mount_text(mount, "scripts/data-final-fixes.luau")) pkg.data_final_fixes_luau = std::move(*s);
    if (auto s = try_read_mount_text(mount, "scripts/control.luau")) pkg.control_luau = std::move(*s);

    return pkg;
}

Expected<ModPackage, ModLoadError> load_package_from_directory(const std::filesystem::path& dir) {
    auto mounted = foundation::host::make_directory_mount(dir);
    if (!mounted) {
        return std::unexpected(
            ModLoadError{ModLoaderStage::Idle, {}, "failed to mount mod directory: " + dir.string(), {}});
    }
    return load_package_from_mount(**mounted);
}

Expected<ModPackage, ModLoadError> load_package_from_pk4(const std::filesystem::path& pk4_path) {
    auto mounted = foundation::host::make_zip_mount(pk4_path);
    if (!mounted) {
        return std::unexpected(
            ModLoadError{ModLoaderStage::Idle, {}, "failed to mount .pk4 archive: " + pk4_path.string(), {}});
    }
    return load_package_from_mount(**mounted);
}

TwoStageModLoader::TwoStageModLoader(engine::sim::SimWorld& world, engine::sim::LuauQuotas quotas)
    : luau_(world, quotas) {}

Expected<PackPlan, ModLoadError> TwoStageModLoader::plan_mods(std::vector<ModPackage> packages,
                                                              foundation::io::version sdk_version) {
    std::vector<PackManifest> manifests;
    manifests.reserve(packages.size());
    ankerl::unordered_dense::map<Str, usize> by_id;

    for (usize i = 0; i < packages.size(); ++i) {
        manifests.push_back(packages[i].manifest);
        by_id.insert_or_assign(packages[i].manifest.id, i);
    }

    auto resolved = resolve_pack_load_order(manifests, sdk_version);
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

    prototypes_.clear();
    luau_.prototypes().clear();
    merged_locales_.clear();

    Stage1Report report{};

    // 1. Load declarative TOML prototype definitions & overrides in topological mod order.
    ankerl::unordered_dense::map<Str, std::vector<StrView>> locale_layers;
    for (const ModPackage& pkg : ordered_packages_) {
        for (const auto& [path, toml_src] : pkg.data_toml_files) {
            auto loaded = prototypes_.load_toml(toml_src, pkg.manifest.id);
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

    // 2. Deep-merge locales/*.toml key-by-key in topological order.
    for (const auto& [lang, layers] : locale_layers) {
        auto merged = deep_merge_toml_layers(layers);
        if (!merged) {
            return std::unexpected(
                ModLoadError{ModLoaderStage::Planned,
                             {},
                             "locale deep-merge failed for '" + lang + "': " + merged.error().message,
                             {}});
        }
        merged_locales_.insert_or_assign(lang, std::move(*merged));
        ++report.merged_locale_count;
    }

    // 3. Export TOML prototypes into Luau PrototypeDb so Stage 1 scripts can patch/extend them.
    prototypes_.export_to_luau_db(luau_.prototypes());

    // 4. Execute Factorio Stage 1 Luau phases: data.luau -> data-updates.luau -> data-final-fixes.luau.
    std::vector<engine::sim::ModScriptSet> script_sets;
    script_sets.reserve(ordered_packages_.size());
    for (const ModPackage& pkg : ordered_packages_) {
        script_sets.push_back(engine::sim::ModScriptSet{
            pkg.manifest.id,
            pkg.data_luau,
            pkg.data_updates_luau,
            pkg.data_final_fixes_luau,
            pkg.control_luau,
        });
    }

    if (auto s1 = luau_.run_stage1_data(script_sets); !s1) {
        return std::unexpected(
            ModLoadError{ModLoaderStage::Planned, {}, "Stage 1 Luau error: " + s1.error().message, {}});
    }

    // 5. Re-import validated Luau prototypes into PrototypeRegistry.
    auto imported = prototypes_.import_from_luau_db(luau_.prototypes(), "luau_stage1");
    if (!imported) {
        return std::unexpected(ModLoadError{
            ModLoaderStage::Planned, {}, "Stage 1 Luau prototype validation failed", std::move(imported.error())});
    }
    report.luau_prototypes_imported = *imported;

    // 6. Validate cross-category references and freeze prototypes for Stage 2 runtime.
    if (auto frozen = prototypes_.freeze(); !frozen) {
        return std::unexpected(ModLoadError{
            ModLoaderStage::Planned, {}, "Stage 1 prototype reference validation failed", std::move(frozen.error())});
    }

    report.total_prototypes = prototypes_.total_count();
    stage_ = ModLoaderStage::Stage1Frozen;
    return report;
}

Expected<Stage2Report, ModLoadError> TwoStageModLoader::run_stage2_control() {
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

    if (auto s2 = luau_.run_stage2_control(script_sets); !s2) {
        return std::unexpected(
            ModLoadError{ModLoaderStage::Stage1Frozen, {}, "Stage 2 Luau error: " + s2.error().message, {}});
    }

    stage_ = ModLoaderStage::Stage2Active;
    return report;
}

Expected<ModLoadReport, ModLoadError> TwoStageModLoader::load_all(std::vector<ModPackage> packages,
                                                                  foundation::io::version sdk_version) {
    auto planned = plan_mods(std::move(packages), sdk_version);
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
    if (auto syntax = engine::sim::LuauHost::validate_luau_syntax(new_control_source); !syntax) {
        return std::unexpected(
            ModLoadError{stage_, Str(mod_id), "syntax error in control reload: " + syntax.error().message, {}});
    }

    (void)hooks_.unregister_mod(mod_id);
    (void)triggers_.unregister_mod(mod_id);

    if (auto res = luau_.reload_mod(mod_id, new_control_source); !res) {
        return std::unexpected(
            ModLoadError{stage_, Str(mod_id), "control reload runtime error: " + res.error().message, {}});
    }
    return {};
}

void TwoStageModLoader::reset() {
    hooks_.clear();
    triggers_.clear();
    prototypes_.clear();
    luau_.prototypes().clear();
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
