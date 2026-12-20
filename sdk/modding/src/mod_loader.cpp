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

// Only missing entries are optional. Reject unreadable scripts to prevent
// publishing a pack without its updates.
[[nodiscard]] Expected<Opt<Str>, ModLoadError> try_read_mount_text(const foundation::io::mount& mount, StrView path) {
    const auto entry = mount.stat(path);
    if (!entry && entry.error() == foundation::io::vfs_error::not_found) return std::nullopt;
    if (!entry || entry->directory)
        return std::unexpected(
            ModLoadError{ModLoaderStage::Idle, {}, "expected a readable file at '" + Str(path) + "'", {}});
    return read_mount_text(mount, path).transform([](Str text) { return Opt<Str>{std::move(text)}; });
}

void collect_toml_files(const foundation::io::mount& mount, StrView dir, std::vector<std::pair<Str, Str>>& out,
                        Str& err_out) {
    auto listed = mount.list(dir);
    if (!listed) {
        if (listed.error() != foundation::io::vfs_error::not_found) err_out = "failed to list '" + Str(dir) + "'";
        return;
    }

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

Expected<MountedPackage, ModLoadError> mount_package(std::shared_ptr<const foundation::io::mount> source) {
    ModPackage pkg{};
    auto wrapped = wrap_pack_mount(std::move(source), &pkg.cook_manifest_json);
    if (!wrapped)
        return std::unexpected(ModLoadError{ModLoaderStage::Idle, {}, std::move(wrapped.error().message), {}});
    const auto& mount = **wrapped;
    auto manifest = try_read_mount_text(mount, "pack.toml");
    if (manifest && !*manifest) manifest = try_read_mount_text(mount, "mod.toml");
    if (!manifest) return std::unexpected(std::move(manifest.error()));
    if (!*manifest)
        return std::unexpected(
            ModLoadError{ModLoaderStage::Idle, {}, "mod archive/folder missing pack.toml (or mod.toml)", {}});

    auto parsed = parse_pack_manifest(**manifest);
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

    for (const auto& [path, destination] : {std::pair{"scripts/data.luau", &pkg.data_luau},
                                            std::pair{"scripts/data-updates.luau", &pkg.data_updates_luau},
                                            std::pair{"scripts/data-final-fixes.luau", &pkg.data_final_fixes_luau},
                                            std::pair{"scripts/control.luau", &pkg.control_luau}}) {
        auto script = try_read_mount_text(mount, path);
        if (!script) {
            script.error().mod_id = pkg.manifest.id;
            return std::unexpected(std::move(script.error()));
        }
        if (*script) *destination = std::move(**script);
    }
    return MountedPackage{std::move(pkg), std::move(*wrapped)};
}

Expected<MountedPackage, ModLoadError> mount_directory(const std::filesystem::path& dir) {
    auto mounted = foundation::host::make_directory_mount(dir);
    if (!mounted) {
        return std::unexpected(
            ModLoadError{ModLoaderStage::Idle, {}, "failed to mount mod directory: " + dir.string(), {}});
    }
    return mount_package(std::move(*mounted));
}

Expected<MountedPackage, ModLoadError> mount_pk4(const std::filesystem::path& pk4_path) {
    auto mounted = foundation::host::make_zip_mount(pk4_path);
    if (!mounted) {
        return std::unexpected(
            ModLoadError{ModLoaderStage::Idle, {}, "failed to mount .pk4 archive: " + pk4_path.string(), {}});
    }
    return mount_package(std::move(*mounted));
}

ModPackage take_package(MountedPackage&& mounted) {
    return std::move(mounted.package);
}

} // namespace

Expected<MountedPackage, ModLoadError> mount_package_from_path(const std::filesystem::path& path) {
    std::error_code error;
    if (std::filesystem::is_directory(path, error)) return mount_directory(path);
    return mount_pk4(path);
}

Expected<ModPackage, ModLoadError> load_package_from_mount(const foundation::io::mount& source) {
    // All reads finish before returning. The caller retains ownership of the source.
    const std::shared_ptr<const foundation::io::mount> borrowed(std::shared_ptr<const foundation::io::mount>{},
                                                                &source);
    return mount_package(borrowed).transform(take_package);
}

Expected<ModPackage, ModLoadError> load_package_from_directory(const std::filesystem::path& dir) {
    return mount_directory(dir).transform(take_package);
}

Expected<ModPackage, ModLoadError> load_package_from_pk4(const std::filesystem::path& pk4_path) {
    return mount_pk4(pk4_path).transform(take_package);
}

Expected<ModPackage, ModLoadError> load_package_from_path(const std::filesystem::path& path) {
    return mount_package_from_path(path).transform(take_package);
}

TwoStageModLoader::TwoStageModLoader(engine::sim::SimWorld& world, engine::sim::LuauQuotas quotas)
    : world_(world), quotas_(quotas), luau_(world, quotas) {}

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
    decltype(merged_locales_) locales;

    Stage1Report report{};

    // 1. Load declarative TOML prototype definitions & overrides in topological mod order.
    ankerl::unordered_dense::map<Str, std::vector<StrView>> locale_layers;
    for (const ModPackage& pkg : ordered_packages_) {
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
        locales.insert_or_assign(lang, std::move(*merged));
        ++report.merged_locale_count;
    }

    // 3. Export TOML prototypes into Luau PrototypeDb so Stage 1 scripts can patch/extend them.
    staged.export_to_luau_db(data.prototypes());

    // 4. Each phase sees the preceding phase's mutations across all packs.
    auto run_phase = [&](const Str ModPackage::* field, StrView phase_name) -> Expected<void, ModLoadError> {
        for (const ModPackage& pkg : ordered_packages_) {
            const Str& source = pkg.*field;
            if (source.empty()) continue;
            const Str chunk = pkg.manifest.id + "/" + Str(phase_name);
            if (auto r = data.eval_mod_chunk(pkg.manifest.id, chunk, source); !r) {
                return std::unexpected(ModLoadError{
                    ModLoaderStage::Planned, pkg.manifest.id, "Stage 1 Luau error: " + r.error().message, {}});
            }
        }
        return {};
    };
    if (auto r = run_phase(&ModPackage::data_luau, "data.luau"); !r) return std::unexpected(std::move(r.error()));
    if (auto r = run_phase(&ModPackage::data_updates_luau, "data-updates.luau"); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = run_phase(&ModPackage::data_final_fixes_luau, "data-final-fixes.luau"); !r)
        return std::unexpected(std::move(r.error()));

    auto failure = [&](Str message, std::vector<ValidationIssue> issues) {
        Str culprit;
        if (!issues.empty()) {
            const auto& first = issues.front();
            if (const auto* record = data.prototypes().find(first.category, first.id))
                culprit = record->writer(first.field);
        }
        return std::unexpected(
            ModLoadError{ModLoaderStage::Planned, std::move(culprit), std::move(message), std::move(issues)});
    };
    auto imported = staged.import_from_luau_db(data.prototypes(), "luau_stage1", true);
    if (!imported) return failure("Stage 1 Luau prototype validation failed", std::move(imported.error()));
    report.luau_prototypes_imported = *imported;
    if (auto frozen = staged.freeze(); !frozen)
        return failure("Stage 1 prototype reference validation failed", std::move(frozen.error()));
    report.total_prototypes = staged.total_count();

    prototypes_ = std::move(staged);
    data.prototypes().freeze();
    luau_.prototypes() = std::move(data.prototypes());
    merged_locales_ = std::move(locales);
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

    auto saves = world_.mod_saves();
    if (auto s2 = luau_.run_stage2_control(script_sets); !s2) {
        // Undo registrations and save writes from earlier packs in this attempt.
        // Scripts can still change entities, so this is not a world snapshot.
        auto frozen = std::move(luau_.prototypes());
        luau_.reset();
        luau_.prototypes() = std::move(frozen);
        world_.mod_saves() = std::move(saves);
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
    if (auto syntax = engine::sim::LuauHost::validate_luau_syntax(new_control_source); !syntax) {
        return std::unexpected(
            ModLoadError{stage_, Str(mod_id), "syntax error in control reload: " + syntax.error().message, {}});
    }

    if (auto res = luau_.reload_mod(mod_id, new_control_source); !res) {
        return std::unexpected(
            ModLoadError{stage_, Str(mod_id), "control reload runtime error: " + res.error().message, {}});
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
