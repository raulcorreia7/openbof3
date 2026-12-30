#include <bof3/extras/gameplay_fixes.hpp>
#include <bof3/systems/core/rule_pipelines.hpp>
#include <engine/core/memory/string_map.hpp>
#include <engine/core/toml/toml.hpp>
#include <engine/core/vfs/packages.hpp>
#include <engine/core/vfs/path.hpp>
#include <engine/modding/message_table.hpp>

#include "host_internal.hpp"
#include "render_scratch.hpp"
#include "story_audio_subhost.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>
#include <limits>

namespace bof3::scene {
namespace {

constexpr usize kMaxReloadFileBytes = usize{4u} << 20u;
constexpr u32 kCurrentSdkMajor = 1u;
constexpr u32 kCurrentSdkMinor = 0u;
constexpr StrView kPackOrderIndexPath = "mods/.pack_order";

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
    std::vector<Str> loaded_mod_names{};
};

[[nodiscard]] bool StageOptionalScriptFile(const sdk::HostServiceTable* services, StrView path, Str& dst) {
    return ReadReloadVfsText(services, path, dst) != ReloadReadStatus::Error;
}

[[nodiscard]] bool HasAnyStage0Script(Span<const sim::ModScriptSet> scripts) noexcept {
    return std::ranges::any_of(scripts, [](const sim::ModScriptSet& s) noexcept {
        return !s.settings_luau.empty() || !s.settings_updates_luau.empty() || !s.settings_final_fixes_luau.empty();
    });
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
    if (!StageOptionalScriptFile(services, prefix + "scripts/settings.luau", set.settings_luau) ||
        !StageOptionalScriptFile(services, prefix + "scripts/settings-updates.luau", set.settings_updates_luau) ||
        !StageOptionalScriptFile(services, prefix + "scripts/settings-final-fixes.luau",
                                 set.settings_final_fixes_luau) ||
        !StageOptionalScriptFile(services, prefix + "scripts/data.luau", set.data_luau) ||
        !StageOptionalScriptFile(services, prefix + "scripts/data-updates.luau", set.data_updates_luau) ||
        !StageOptionalScriptFile(services, prefix + "scripts/data-final-fixes.luau", set.data_final_fixes_luau) ||
        !StageOptionalScriptFile(services, prefix + "scripts/control.luau", set.control_luau)) {
        return false;
    }
    if (!set.settings_luau.empty() || !set.settings_updates_luau.empty() || !set.settings_final_fixes_luau.empty() ||
        !set.data_luau.empty() || !set.data_updates_luau.empty() || !set.data_final_fixes_luau.empty() ||
        !set.control_luau.empty()) {
        const bool already_staged = std::ranges::any_of(
            out_scripts, [&](const sim::ModScriptSet& existing) { return existing.mod_id == set.mod_id; });
        if (!already_staged) {
            out_scripts.push_back(std::move(set));
        }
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
        if (!active_tc_id.empty() && active_tc_id != pkg.id) return false;
        active_tc_id = pkg.id;
    }
    out_pkg_id = pkg.id;
    const bool duplicate =
        std::ranges::any_of(packages, [&](const io::Package& existing) { return existing.id == pkg.id; });
    if (!duplicate) {
        packages.push_back(std::move(pkg));
    }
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

[[nodiscard]] bool StageOptionalLocaleForPrefix(const sdk::HostServiceTable* services, StrView prefix,
                                                StrView active_locale, StagedModReload& out) {
    const Str base = prefix.empty() ? Str{} : (Str{prefix} + "/");
    if (!StageOptionalLocale(services, base + "locales/en.toml", out)) return false;
    if (!active_locale.empty() && active_locale != "en" && ValidateModPathToken(active_locale)) {
        if (!StageOptionalLocale(services, base + "locales/" + Str{active_locale} + ".toml", out)) return false;
    }
    return true;
}

[[nodiscard]] std::vector<Str> ReadMountedPackOrder(const sdk::HostServiceTable* services) {
    std::vector<Str> prefixes{};
    Str text{};
    if (ReadReloadVfsText(services, kPackOrderIndexPath, text) != ReloadReadStatus::Found) return prefixes;
    usize pos = 0u;
    while (pos < text.size()) {
        const usize nl = text.find('\n', pos);
        StrView line = nl == StrView::npos ? StrView{text}.substr(pos) : StrView{text}.substr(pos, nl - pos);
        line = ::core::TrimAscii(line);
        if (!line.empty() && ValidateModPathToken(line)) {
            prefixes.emplace_back(line);
        }
        if (nl == StrView::npos) break;
        pos = nl + 1u;
    }
    return prefixes;
}

[[nodiscard]] bool StageReloadCandidate(const sdk::HostServiceTable* services, const sdk::StrView* mod_paths,
                                        usize mod_count, StrView active_locale, StagedModReload& out) {
    if (mod_count > 0u && mod_paths == nullptr) return false;
    ::core::StringSet seen_paths;
    std::vector<io::Package> packages;
    Str active_tc_id;

    // 1. Stage any host-mounted pack order prefixes (e.g. mods/<pack_id>) first so multi-pack stacks
    // execute every pack's settings/data/control scripts without root VFS shadowing.
    const std::vector<Str> mounted_order = ReadMountedPackOrder(services);
    for (const Str& prefix : mounted_order) {
        if (!seen_paths.emplace(prefix).second) continue;
        Str pkg_id{};
        if (!StageOneManifest(services, prefix, packages, active_tc_id, pkg_id) ||
            !StageOptionalScaling(services, prefix + "/data/scaling.toml", out) ||
            !StageOptionalLocaleForPrefix(services, prefix, active_locale, out) ||
            !StageOptionalModScripts(services, prefix, pkg_id, out.mod_scripts)) {
            return false;
        }
    }

    // 2. Stage explicitly requested per-mod paths (validating path safety and duplicates).
    ::core::StringSet explicit_seen;
    for (usize i = 0u; i < mod_count; ++i) {
        if (mod_paths[i].utf8 == nullptr) return false;
        const StrView mod_path{mod_paths[i].utf8, mod_paths[i].size};
        if (!ValidateModPathToken(mod_path) || !explicit_seen.emplace(mod_path).second) return false;
        if (!seen_paths.emplace(mod_path).second) continue;
        Str pkg_id{};
        if (!StageOneManifest(services, mod_path, packages, active_tc_id, pkg_id) ||
            !StageOptionalScaling(services, Str{mod_path} + "/data/scaling.toml", out) ||
            !StageOptionalLocaleForPrefix(services, mod_path, active_locale, out) ||
            !StageOptionalModScripts(services, mod_path, pkg_id, out.mod_scripts)) {
            return false;
        }
    }

    // 3. Always inspect root-mounted pack manifest and scripts (scripts/{settings,data,control}.luau)
    // alongside per-mod paths so root-mounted packs always load even when mod_count > 0.
    Str root_pkg_id{};
    if (!StageOneManifest(services, {}, packages, active_tc_id, root_pkg_id)) return false;
    if (!StageOptionalModScripts(services, {}, root_pkg_id, out.mod_scripts)) return false;

    if (!packages.empty()) {
        auto plan = io::PlanPackages(packages);
        if (!plan.has_value()) return false;
        OrderScriptsByPlan(*plan, out.mod_scripts);
        for (const io::PlannedPackage& pkg : *plan) {
            out.loaded_mod_names.push_back(pkg.id);
        }
    } else {
        for (const sim::ModScriptSet& s : out.mod_scripts) {
            if (!s.mod_id.empty()) out.loaded_mod_names.push_back(s.mod_id);
        }
    }

    if (!StageOptionalScaling(services, "data/scaling.toml", out) ||
        !StageOptionalLocaleForPrefix(services, {}, active_locale, out)) {
        return false;
    }
    out.has_total_conversion = !active_tc_id.empty();
    return true;
}

[[nodiscard]] CharacterId ResolveScriptTargetMember(const party::PartyRoster& roster, Span<const sim::LuauScalar> args,
                                                    usize arg_idx) noexcept {
    if (arg_idx < args.size()) {
        if (const auto* num = std::get_if<f64>(&args[arg_idx]); num != nullptr && std::isfinite(*num) && *num >= 0.0) {
            const auto slot_or_id = static_cast<u32>(std::llround(*num));
            for (const CharacterId cid : roster.active_members) {
                if (const auto* ch = roster.Find(cid); ch != nullptr && ch->identity.character_id == slot_or_id) {
                    return cid;
                }
            }
            if (slot_or_id < roster.active_members.size()) {
                return roster.active_members[slot_or_id];
            }
        }
    }
    if (roster.leader.Valid() && roster.Contains(roster.leader)) return roster.leader;
    return !roster.active_members.empty() ? roster.active_members.front() : kInvalidCharacterId;
}

[[nodiscard]] Opt<party::MasterId> ResolveScriptMasterId(const party::MasterRoster& masters, StrView token) noexcept {
    if (token.empty()) return std::nullopt;
    if (const auto* rec = masters.FindBySlug(token)) return rec->id;
    for (const auto& rec : masters.All()) {
        if (::core::EqualsIgnoreCaseAscii(rec.slug, token) || ::core::EqualsIgnoreCaseAscii(rec.name, token)) {
            return rec.id;
        }
    }
    u32 idx = 0u;
    const auto [ptr, ec] = std::from_chars(token.data(), token.data() + token.size(), idx);
    if (ec == std::errc{} && ptr == token.data() + token.size() && idx < party::kMasterCount) {
        return static_cast<party::MasterId>(idx);
    }
    return std::nullopt;
}

} // namespace

void SceneHost::RegisterLuauHostExtensions(sim::LuauHost& luau) {
    luau.SetPrototypesChangedHook([this](const sim::PrototypeDb& db, u64) { SyncLivePrototypesFromLuau(db); });

    luau.RegisterHostFunction("game", "tick", [this](StrView, Span<const sim::LuauScalar>) {
        return std::vector<sim::LuauScalar>{static_cast<f64>(TickCount())};
    });
    luau.RegisterHostFunction("game", "area_index", [this](StrView, Span<const sim::LuauScalar>) {
        return std::vector<sim::LuauScalar>{static_cast<f64>(CurrentAreaIndex())};
    });
    luau.RegisterHostFunction("game", "mode", [this](StrView, Span<const sim::LuauScalar>) {
        return std::vector<sim::LuauScalar>{Str{ActiveModeName()}};
    });

    // BOF3 ambient extensions declared in games/bof3/luau/bof3.d.luau.
    luau.RegisterHostFunction("bof3_game", "zenny", [this](StrView, Span<const sim::LuauScalar>) {
        return std::vector<sim::LuauScalar>{static_cast<f64>(m_inventory.currency)};
    });
    luau.RegisterHostFunction("bof3_game", "add_zenny", [this](StrView, Span<const sim::LuauScalar> args) {
        if (args.empty()) return std::vector<sim::LuauScalar>{static_cast<f64>(m_inventory.currency)};
        const auto* delta = std::get_if<f64>(&args[0]);
        if (delta == nullptr || !std::isfinite(*delta)) {
            return std::vector<sim::LuauScalar>{static_cast<f64>(m_inventory.currency)};
        }
        const i64 add = static_cast<i64>(std::llround(*delta));
        i64 next = std::max<i64>(0, bof3::SaturatingAdd(m_inventory.currency, add));
        next = extras::VanillaCaps{.enabled = m_enhanced.vanilla_caps || m_scaling_state.vanilla_caps}.ClampZenny(next);
        const auto cap_res = bof3::core::EvaluateLuauRule(&m_runtime.Rules(), ::core::StrID{"bof3.zenny_limit"},
                                                          static_cast<f64>(next), "script");
        if (!cap_res.cancelled) {
            next = std::max<i64>(0, static_cast<i64>(std::llround(cap_res.value)));
        }
        m_inventory.currency = next;
        return std::vector<sim::LuauScalar>{static_cast<f64>(m_inventory.currency)};
    });
    luau.RegisterHostFunction("bof3_game", "unlock_gene", [this](StrView, Span<const sim::LuauScalar> args) {
        if (args.empty()) return std::vector<sim::LuauScalar>{false};
        const auto* gene_str = std::get_if<Str>(&args[0]);
        if (gene_str == nullptr || gene_str->empty()) return std::vector<sim::LuauScalar>{false};
        const CharacterId target = ResolveScriptTargetMember(m_roster, args, 1u);
        auto* ch = m_roster.Find(target);
        if (ch == nullptr) return std::vector<sim::LuauScalar>{false};
        bool changed = party::UnlockGene(*ch, ::core::StrID{*gene_str});
        for (const auto& def : m_story_audio->dragons.Genes()) {
            if (::core::EqualsIgnoreCaseAscii(def.slug, *gene_str) ||
                ::core::EqualsIgnoreCaseAscii(def.name, *gene_str)) {
                const auto bit = static_cast<usize>(def.id);
                if (ch->dragon_genes.gene_flags.size() <= bit) ch->dragon_genes.gene_flags.resize(bit + 1u);
                ch->dragon_genes.gene_flags.Set(bit, true);
                changed = true;
                break;
            }
        }
        return std::vector<sim::LuauScalar>{changed};
    });
    luau.RegisterHostFunction("bof3_game", "enroll_master", [this](StrView, Span<const sim::LuauScalar> args) {
        if (args.empty()) return std::vector<sim::LuauScalar>{false};
        const auto* master_str = std::get_if<Str>(&args[0]);
        if (master_str == nullptr || master_str->empty()) return std::vector<sim::LuauScalar>{false};
        const auto resolved = ResolveScriptMasterId(m_story_audio->masters, *master_str);
        if (!resolved.has_value()) return std::vector<sim::LuauScalar>{false};
        const CharacterId target = ResolveScriptTargetMember(m_roster, args, 1u);
        auto* ch = m_roster.Find(target);
        if (ch == nullptr) return std::vector<sim::LuauScalar>{false};
        party::MasterRoster::RemoveSecondaryMods(*ch);
        party::MasterRoster::Enroll(*ch, *resolved);
        const auto& rec = m_story_audio->masters.Get(*resolved);
        party::EnrollMaster(*ch, ::core::StrID{rec.slug});
        m_story_audio->masters.ApplySecondaryMods(*ch);
        (void)m_roster.RecomputeStats(target);
        return std::vector<sim::LuauScalar>{true};
    });
}

void SceneHost::BootstrapLuauModsFromVfs(const sdk::HostServiceTable* services) {
    if (m_startup_luau_bootstrapped || m_story_audio->luau_host || !sdk::SupportsVFS(services)) return;
    m_startup_luau_bootstrapped = true;

    StagedModReload staged{};
    if (!StageReloadCandidate(services, nullptr, 0u, m_active_locale, staged)) return;
    if (staged.has_scaling) m_scaling_state = staged.scaling;
    if (!staged.loaded_mod_names.empty()) m_loaded_mod_names = staged.loaded_mod_names;
    if (staged.mod_scripts.empty()) return;

    sim::PrototypeDb baseline{};
    bof3::core::StableIdRegistry staged_ids{};
    BuildRetailBaselineCatalog(baseline, staged_ids);
    auto candidate_luau = std::make_unique<sim::LuauHost>(m_runtime);
    if (HasAnyStage0Script(staged.mod_scripts) && !candidate_luau->RunStage0Settings(staged.mod_scripts)) {
        return;
    }
    if (!bof3::core::RunStage1WithRetailSeed(*candidate_luau, baseline, staged.mod_scripts, &staged_ids)) {
        return;
    }
    RegisterLuauHostExtensions(*candidate_luau);
    sim::ControlActivation activation{};
    if (!candidate_luau->RunStage2Control(staged.mod_scripts, activation)) {
        return;
    }
    m_story_audio->luau_host = std::move(candidate_luau);
    CommitLiveCatalog(m_story_audio->luau_host->Prototypes(), std::move(staged_ids));
    EnforceRuntimeRuleLimits();
}

bool SceneHost::ReloadMods(const sdk::HostServiceTable* services, const sdk::StrView* mod_paths, usize mod_count) {
    StagedModReload staged{};
    if (!StageReloadCandidate(services, mod_paths, mod_count, m_active_locale, staged)) return false;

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
        if (HasAnyStage0Script(staged.mod_scripts) && !candidate_luau->RunStage0Settings(staged.mod_scripts)) {
            return false;
        }
        if (!bof3::core::RunStage1WithRetailSeed(*candidate_luau, baseline, staged.mod_scripts, &staged_ids)) {
            return false;
        }
        RegisterLuauHostExtensions(*candidate_luau);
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
    m_loaded_mod_names = std::move(staged.loaded_mod_names);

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
    m_startup_luau_bootstrapped = true;

    if (auto* field = std::get_if<FieldScene>(&m_scene)) {
        if (staged.has_locales && field->dialogue_box.Active()) {
            modding::MessageTable reloaded_messages{};
            (void)reloaded_messages.PublishEntries(std::move(staged.locale_entries), m_active_locale);
            (void)field->dialogue_box.RefreshLiveText(reloaded_messages);
        }
    }

    InitializeModdingAndAudio(services);
    EnforceRuntimeRuleLimits();
    ++m_reload_count;
    m_status_banner = std::format("Reloaded {} mod(s)", mod_count);
    return true;
}

} // namespace bof3::scene
