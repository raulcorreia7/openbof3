#include <bof3/systems/core/rule_pipelines.hpp>
#include <engine/core/memory/string_map.hpp>
#include <engine/core/toml/toml.hpp>
#include <engine/core/vfs/packages.hpp>
#include <engine/core/vfs/path.hpp>
#include <engine/modding/message_table.hpp>

#include "host_internal.hpp"
#include "render_scratch.hpp"
#include "story_audio_subhost.hpp"

#include <charconv>
#include <format>

namespace bof3::scene {
namespace {

constexpr usize kMaxReloadFileBytes = usize{4u} << 20u;
constexpr u32 kCurrentSdkMajor = 1u;
constexpr u32 kCurrentSdkMinor = 0u;

enum class ReloadReadStatus : u8 {
    Found = 0,
    Missing,
    Error,
};

[[nodiscard]] ReloadReadStatus ReadReloadVfsText(const sdk::HostServiceTable* services, StrView path, Str& out) {
    out.clear();
    if (!sdk::SupportsVFS(services) || services->vfs->stat_file == nullptr || services->vfs->read_file == nullptr) {
        return ReloadReadStatus::Missing;
    }
    const Str path_str{path};
    sdk::FileStat info{};
    if (!services->vfs->stat_file(services->host, path_str.c_str(), &info)) return ReloadReadStatus::Error;
    if (!info.exists) return ReloadReadStatus::Missing;
    if (info.is_directory || info.size > kMaxReloadFileBytes) return ReloadReadStatus::Error;
    if (info.size == 0u) return ReloadReadStatus::Found;
    out.resize(static_cast<usize>(info.size));
    usize read_size = 0u;
    if (!services->vfs->read_file(services->host, path_str.c_str(), reinterpret_cast<u8*>(out.data()), out.size(),
                                  &read_size)) {
        out.clear();
        return ReloadReadStatus::Error;
    }
    out.resize(read_size);
    return ReloadReadStatus::Found;
}

[[nodiscard]] bool ValidateModPathToken(StrView path) noexcept {
    if (path.empty() || path.find('\0') != StrView::npos) return false;
    usize start = 0u;
    while (start <= path.size()) {
        const usize slash = path.find_first_of("/\\", start);
        const StrView seg = slash == StrView::npos ? path.substr(start) : path.substr(start, slash - start);
        if (seg == "..") return false;
        if (slash == StrView::npos) break;
        start = slash + 1u;
    }
    return true;
}

[[nodiscard]] bool ParseVersionSimple(StrView text, io::Version& out) noexcept {
    const usize d1 = text.find('.');
    if (d1 == StrView::npos) return false;
    const usize d2 = text.find('.', d1 + 1u);
    auto parse_part = [](StrView s, u32& dst) noexcept -> bool {
        if (s.empty()) return false;
        const auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), dst);
        return ec == std::errc{} && ptr == s.data() + s.size();
    };
    if (!parse_part(text.substr(0u, d1), out.major)) return false;
    if (d2 == StrView::npos) {
        out.patch = 0u;
        return parse_part(text.substr(d1 + 1u), out.minor);
    }
    if (text.find('.', d2 + 1u) != StrView::npos) return false;
    return parse_part(text.substr(d1 + 1u, d2 - d1 - 1u), out.minor) && parse_part(text.substr(d2 + 1u), out.patch);
}

[[nodiscard]] bool ReadTomlStringList(const ::core::toml::Table& tbl, StrView key, std::vector<Str>& dst) {
    const auto* val = tbl.find(key);
    if (val == nullptr) return true;
    const auto* arr = val->AsArray();
    if (arr == nullptr) return false;
    for (const auto& elem : *arr) {
        const auto s = elem.AsString();
        if (!s.has_value() || s->empty()) return false;
        dst.emplace_back(*s);
    }
    return true;
}

[[nodiscard]] bool ParseReloadManifestDeps(const ::core::toml::Table& root, const ::core::toml::Table& sec,
                                           io::Package& out_pkg) {
    if (!ReadTomlStringList(sec, "load_after", out_pkg.after) ||
        !ReadTomlStringList(sec, "conflicts", out_pkg.conflicts) ||
        !ReadTomlStringList(sec, "replaces", out_pkg.replaces)) {
        return false;
    }
    if (const auto* deps_tbl = root.GetTable("dependencies")) {
        for (const auto& [dep_id, dep_val] : deps_tbl->entries) {
            const auto ver_str = dep_val.AsString();
            if (!ver_str.has_value()) return false;
            io::Version min_ver{};
            if (!ParseVersionSimple(*ver_str, min_ver)) return false;
            out_pkg.depends.push_back(io::Dependency{dep_id, min_ver});
        }
    }
    return true;
}

[[nodiscard]] bool ParseReloadManifest(StrView toml_text, io::Package& out_pkg, bool& out_is_tc, bool& out_is_base) {
    auto parsed = ::core::toml::ParseText(toml_text);
    if (!parsed) return false;
    const ::core::toml::Table* sec = parsed->GetTable("pack");
    if (sec == nullptr) sec = parsed->GetTable("mod");
    if (sec == nullptr) sec = &*parsed;

    if (const auto fv = sec->GetI64("format_version"); fv.has_value() && *fv != 1) return false;
    const auto id = sec->GetString("id");
    if (!id.has_value() || id->empty()) return false;
    out_pkg.id = Str{*id};

    if (const auto ver = sec->GetString("version")) {
        if (!ParseVersionSimple(*ver, out_pkg.version)) return false;
    }
    const auto sdk_ver = sec->GetString("sdk_api_version").or_else([&] { return sec->GetString("requires_sdk"); });
    if (sdk_ver.has_value()) {
        io::Version req{};
        if (!ParseVersionSimple(*sdk_ver, req) || req.major != kCurrentSdkMajor || req.minor > kCurrentSdkMinor) {
            return false;
        }
    }
    const auto kind = sec->GetString("kind").or_else([&] { return sec->GetString("type"); });
    out_is_tc = kind.has_value() && *kind == "total_conversion";
    out_is_base = kind.has_value() && *kind == "base";
    if (out_is_tc || out_is_base) {
        out_pkg.tie_break_rank = 0u;
    } else if (kind == "dlc") {
        out_pkg.tie_break_rank = 1u;
    } else {
        out_pkg.tie_break_rank = 2u;
    }
    return ParseReloadManifestDeps(*parsed, *sec, out_pkg);
}

[[nodiscard]] bool MergeLocaleTomlTable(const ::core::toml::Table& tbl, StrView prefix,
                                        ::core::StringMap<Str>& out_entries) {
    if (!prefix.empty()) {
        if (const auto del = tbl.GetBool("_delete"); del.has_value() && *del) {
            const Str dot_prefix = Str{prefix} + ".";
            std::erase_if(out_entries,
                          [&](const auto& kv) { return kv.first == prefix || kv.first.starts_with(dot_prefix); });
            return true;
        }
    }
    for (const auto& [k, val] : tbl.entries) {
        if (k == "_delete") {
            const auto* arr = val.AsArray();
            if (arr == nullptr) return false;
            for (const auto& elem : *arr) {
                const auto s = elem.AsString();
                if (!s.has_value() || s->empty()) return false;
                const Str target = prefix.empty() ? Str{*s} : (Str{prefix} + "." + Str{*s});
                const Str dot_prefix = target + ".";
                std::erase_if(out_entries,
                              [&](const auto& kv) { return kv.first == target || kv.first.starts_with(dot_prefix); });
            }
            continue;
        }
        const Str full = prefix.empty() ? k : (Str{prefix} + "." + k);
        if (const auto* sub = val.AsTable()) {
            if (!MergeLocaleTomlTable(*sub, full, out_entries)) return false;
        } else if (const auto text = val.AsString()) {
            out_entries.insert_or_assign(full, Str{*text});
        } else if (const auto flag = val.AsBool(); flag.has_value() && !*flag) {
            out_entries.erase(full);
        } else {
            return false;
        }
    }
    return true;
}

struct StagedModReload {
    bool has_total_conversion = false;
    bool has_scaling = false;
    bool has_locales = false;
    extras::ScalingRuntimeState scaling{};
    ::core::StringMap<Str> locale_entries{};
    std::vector<sim::ModScriptSet> mod_scripts{};
};

[[nodiscard]] bool StageOptionalScriptFile(const sdk::HostServiceTable* services, StrView path, Str& dst) {
    return ReadReloadVfsText(services, path, dst) != ReloadReadStatus::Error;
}

[[nodiscard]] bool StageOptionalModScripts(const sdk::HostServiceTable* services, StrView mod_path, StrView mod_id,
                                           std::vector<sim::ModScriptSet>& out_scripts) {
    const Str prefix = mod_path.empty() ? Str{} : (Str{mod_path} + "/");
    sim::ModScriptSet set{};
    if (!mod_id.empty()) {
        set.mod_id = Str{mod_id};
    } else if (!mod_path.empty()) {
        set.mod_id = Str{mod_path};
    } else {
        set.mod_id = Str{"root_mod"};
    }
    if (!StageOptionalScriptFile(services, prefix + "scripts/data.luau", set.data_luau) ||
        !StageOptionalScriptFile(services, prefix + "scripts/data-updates.luau", set.data_updates_luau) ||
        !StageOptionalScriptFile(services, prefix + "scripts/data-final-fixes.luau", set.data_final_fixes_luau) ||
        !StageOptionalScriptFile(services, prefix + "scripts/control.luau", set.control_luau)) {
        return false;
    }
    if (!set.data_luau.empty() || !set.data_updates_luau.empty() || !set.data_final_fixes_luau.empty() ||
        !set.control_luau.empty()) {
        out_scripts.push_back(std::move(set));
    }
    return true;
}

void OrderScriptsByPlan(const std::vector<io::PlannedPackage>& planned, std::vector<sim::ModScriptSet>& scripts) {
    if (planned.empty() || scripts.size() <= 1u) return;
    std::vector<sim::ModScriptSet> ordered{};
    ordered.reserve(scripts.size());
    std::vector<bool> moved(scripts.size(), false);
    for (const io::PlannedPackage& pkg : planned) {
        for (usize i = 0u; i < scripts.size(); ++i) {
            if (!moved[i] && !scripts[i].mod_id.empty() && scripts[i].mod_id == pkg.id) {
                ordered.push_back(std::move(scripts[i]));
                moved[i] = true;
            }
        }
    }
    for (usize i = 0u; i < scripts.size(); ++i) {
        if (!moved[i] && !scripts[i].mod_id.empty()) ordered.push_back(std::move(scripts[i]));
    }
    scripts = std::move(ordered);
}

[[nodiscard]] bool StageOneManifest(const sdk::HostServiceTable* services, StrView mod_path,
                                    std::vector<io::Package>& packages, Str& active_tc_id, Str& out_pkg_id) {
    out_pkg_id.clear();
    const Str prefix = mod_path.empty() ? Str{} : (Str{mod_path} + "/");
    Str manifest_text{};
    ReloadReadStatus st = ReadReloadVfsText(services, prefix + "pack.toml", manifest_text);
    if (st == ReloadReadStatus::Missing) st = ReadReloadVfsText(services, prefix + "mod.toml", manifest_text);
    if (st == ReloadReadStatus::Error) return false;
    if (st == ReloadReadStatus::Missing) return true;

    io::Package pkg{};
    bool is_tc = false;
    bool is_base = false;
    if (!ParseReloadManifest(manifest_text, pkg, is_tc, is_base)) return false;
    if (is_tc) {
        if (!active_tc_id.empty()) return false;
        active_tc_id = pkg.id;
    }
    out_pkg_id = pkg.id;
    packages.push_back(std::move(pkg));
    return true;
}

[[nodiscard]] bool StageOptionalScaling(const sdk::HostServiceTable* services, StrView path, StagedModReload& out) {
    Str text{};
    const ReloadReadStatus st = ReadReloadVfsText(services, path, text);
    if (st == ReloadReadStatus::Error) return false;
    if (st == ReloadReadStatus::Missing) return true;
    auto loaded = extras::LoadScalingConfigFromText(text, false);
    if (!loaded) return false;
    out.scaling = *loaded;
    out.has_scaling = true;
    return true;
}

[[nodiscard]] bool StageOptionalLocale(const sdk::HostServiceTable* services, StrView path, StagedModReload& out) {
    Str text{};
    const ReloadReadStatus st = ReadReloadVfsText(services, path, text);
    if (st == ReloadReadStatus::Error) return false;
    if (st == ReloadReadStatus::Missing) return true;
    auto parsed = ::core::toml::ParseText(text);
    if (!parsed || !MergeLocaleTomlTable(*parsed, {}, out.locale_entries)) return false;
    out.has_locales = true;
    return true;
}

[[nodiscard]] bool StageReloadCandidate(const sdk::HostServiceTable* services, const sdk::StrView* mod_paths,
                                        usize mod_count, StagedModReload& out) {
    if (mod_count > 0u && mod_paths == nullptr) return false;
    ::core::StringSet seen_paths;
    std::vector<io::Package> packages;
    Str active_tc_id;

    for (usize i = 0u; i < mod_count; ++i) {
        if (mod_paths[i].utf8 == nullptr) return false;
        const StrView mod_path{mod_paths[i].utf8, mod_paths[i].size};
        if (!ValidateModPathToken(mod_path) || !seen_paths.emplace(mod_path).second) return false;
        Str pkg_id{};
        if (!StageOneManifest(services, mod_path, packages, active_tc_id, pkg_id) ||
            !StageOptionalScaling(services, Str{mod_path} + "/data/scaling.toml", out) ||
            !StageOptionalLocale(services, Str{mod_path} + "/locales/en.toml", out) ||
            !StageOptionalModScripts(services, mod_path, pkg_id, out.mod_scripts)) {
            return false;
        }
    }

    if (packages.empty()) {
        Str root_pkg_id{};
        if (!StageOneManifest(services, {}, packages, active_tc_id, root_pkg_id)) return false;
        if (mod_count == 0u && !StageOptionalModScripts(services, {}, root_pkg_id, out.mod_scripts)) return false;
    }
    if (!packages.empty()) {
        auto plan = io::PlanPackages(packages);
        if (!plan.has_value()) return false;
        OrderScriptsByPlan(*plan, out.mod_scripts);
    }
    if (!StageOptionalScaling(services, "data/scaling.toml", out) ||
        !StageOptionalLocale(services, "locales/en.toml", out)) {
        return false;
    }
    out.has_total_conversion = !active_tc_id.empty();
    return true;
}

} // namespace

bool SceneHost::ReloadMods(const sdk::HostServiceTable* services, const sdk::StrView* mod_paths, usize mod_count) {
    StagedModReload staged{};
    if (!StageReloadCandidate(services, mod_paths, mod_count, staged)) return false;

    if (!m_rules_registered) {
        bof3::core::RegisterLuauRulePipelines(m_runtime.Rules());
        m_rules_registered = true;
    }

    if (m_story_audio->luau_host && !m_story_audio->luau_host->TryPersistModSaves()) return false;
    std::unique_ptr<sim::LuauHost> candidate_luau{};
    bof3::core::StableIdRegistry staged_ids{};
    if (!staged.mod_scripts.empty()) {
        sim::PrototypeDb baseline{};
        BuildRetailBaselineCatalog(baseline, staged_ids);
        candidate_luau = std::make_unique<sim::LuauHost>(m_runtime);
        if (!bof3::core::RunStage1WithRetailSeed(*candidate_luau, baseline, staged.mod_scripts, &staged_ids)) {
            return false;
        }
        candidate_luau->RegisterHostFunction("game", "tick", [this](StrView, Span<const sim::LuauScalar>) {
            return std::vector<sim::LuauScalar>{static_cast<f64>(TickCount())};
        });
        candidate_luau->RegisterHostFunction("game", "area_index", [this](StrView, Span<const sim::LuauScalar>) {
            return std::vector<sim::LuauScalar>{static_cast<f64>(CurrentAreaIndex())};
        });
        candidate_luau->RegisterHostFunction("game", "mode", [this](StrView, Span<const sim::LuauScalar>) {
            return std::vector<sim::LuauScalar>{Str{ActiveModeName()}};
        });
        sim::ControlActivation activation{};
        activation.previous = m_story_audio->luau_host.get();
        if (!candidate_luau->RunStage2Control(staged.mod_scripts, activation)) return false;
    }

    m_services = services;
    m_area_cache.Clear();
    m_current_area = nullptr;
    m_cooked_content.reset();
    m_render_subhost->scratch.ClearTextureCache();
    m_render_subhost->scratch.ReleaseRetainedMeshes(services);
    m_render_subhost->ui_presenter.Unload(services);
    m_scaling_state = staged.has_scaling ? staged.scaling : extras::ScalingRuntimeState{};

    if (staged.has_total_conversion) {
        m_content = nullptr;
        m_catalog_view = {};
        (void)AttachCookedContentFromVfs(services);
    } else {
        AttachContentFromServices(services);
        if (staged.has_scaling) m_scaling_state = staged.scaling;
    }

    if (candidate_luau) {
        m_story_audio->luau_host = std::move(candidate_luau);
        CommitLiveCatalog(m_story_audio->luau_host->Prototypes(), std::move(staged_ids));
    } else {
        m_story_audio->luau_host.reset();
        HydrateCatalogSubsystems();
    }

    if (auto* field = std::get_if<FieldScene>(&m_scene)) {
        if (staged.has_locales && field->dialogue_box.Active()) {
            modding::MessageTable reloaded_messages{};
            (void)reloaded_messages.PublishEntries(std::move(staged.locale_entries), "en");
            (void)field->dialogue_box.RefreshLiveText(reloaded_messages);
        }
    }

    InitializeModdingAndAudio(services);
    ++m_reload_count;
    m_status_banner = std::format("Reloaded {} mod(s)", mod_count);
    return true;
}

} // namespace bof3::scene
