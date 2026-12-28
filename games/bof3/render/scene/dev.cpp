#include <bof3/story/source_catalog.hpp>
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
#include <cstring>
#include <format>

namespace bof3::scene {
namespace {

[[nodiscard]] bool WriteBufferReply(StrView text, char* out_buf, usize capacity, usize* out_size) noexcept {
    if (out_size != nullptr) *out_size = text.size();
    if (out_buf == nullptr || capacity == 0u) return false;
    const usize n = std::min(text.size(), capacity - 1u);
    if (n > 0u) std::memcpy(out_buf, text.data(), n);
    out_buf[n] = '\0';
    return text.size() < capacity;
}

[[nodiscard]] StrView NextToken(StrView& rest) noexcept {
    while (!rest.empty() && (rest.front() == ' ' || rest.front() == '\t')) rest.remove_prefix(1u);
    const usize sp = rest.find_first_of(" \t");
    const StrView tok = sp == StrView::npos ? rest : rest.substr(0u, sp);
    rest = sp == StrView::npos ? StrView{} : rest.substr(sp);
    return tok;
}

[[nodiscard]] Opt<u32> ParseU32(StrView tok) noexcept {
    if (tok.empty()) return {};
    u32 val = 0u;
    const auto [ptr, ec] = std::from_chars(tok.data(), tok.data() + tok.size(), val);
    if (ec != std::errc{} || ptr != tok.data() + tok.size()) return {};
    return val;
}

bool ExecOpenDialogue(SceneHost& host, StrView rest, char* out_reply, usize capacity, usize* out_size) {
    auto* field = std::get_if<FieldScene>(&host.ActiveScene());
    if (field == nullptr) {
        host.EnterField(kDaunaMineAreaId, "area024");
        field = std::get_if<FieldScene>(&host.ActiveScene());
    }
    if (field != nullptr) {
        dialogue::RetailMessageRequest req{};
        req.area_index = field->area_id;
        req.message_index = ParseU32(NextToken(rest)).value_or(0u);
        req.speaker = "Ryu";
        req.portrait_id = 0;
        const FieldMap* area = host.CurrentArea();
        if (area != nullptr && req.message_index < area->messages.size() &&
            !area->messages[req.message_index].empty()) {
            req.raw_text = area->messages[req.message_index];
        } else {
            req.raw_text = "Look at that chrysm ore! Let's check it out!";
        }
        field->dialogue_box.Open(req, {.hero_name = host.HeroName()});
    }
    return WriteBufferReply("ok: Dialogue", out_reply, capacity, out_size);
}

bool ExecEnterBattle(SceneHost& host, StrView rest, char* out_reply, usize capacity, usize* out_size) {
    const u16 enc = static_cast<u16>(ParseU32(NextToken(rest)).value_or(1u));
    std::vector<Enemy> foes{};
    const FieldMap* area = host.CurrentArea();
    if (area != nullptr && !area->units.empty()) {
        foes.push_back(area->units.front());
    } else {
        constexpr i32 kFallbackEnemyHp = 85;
        constexpr i32 kFallbackEnemyPwr = 14;
        constexpr i32 kFallbackEnemyDef = 6;
        constexpr i32 kFallbackEnemyAgl = 11;
        Enemy e{};
        e.id = 1u;
        e.name = "Gary";
        e.hp = kFallbackEnemyHp;
        e.pwr = kFallbackEnemyPwr;
        e.def = kFallbackEnemyDef;
        e.agl = kFallbackEnemyAgl;
        foes.push_back(std::move(e));
    }
    host.EnterBattle(enc, foes, enc == 1u);
    return WriteBufferReply("ok: Battle", out_reply, capacity, out_size);
}

bool ExecSceneTransitionCmd(SceneHost& host, StrView verb, StrView rest, char* out_reply, usize capacity,
                            usize* out_size) {
    if (verb == "save") {
        const u32 slot = ParseU32(NextToken(rest)).value_or(1u);
        if (!host.SaveToSlot(slot)) return WriteBufferReply("err: invalid save slot", out_reply, capacity, out_size);
        return WriteBufferReply("Recorded your adventure.", out_reply, capacity, out_size);
    }
    if (verb == "load") {
        const u32 slot = ParseU32(NextToken(rest)).value_or(1u);
        if (!host.LoadFromSlot(slot)) return WriteBufferReply("err: empty save slot", out_reply, capacity, out_size);
        return WriteBufferReply(std::format("ok: loaded slot {}", slot), out_reply, capacity, out_size);
    }
    if (verb == "open_menu") {
        host.EnterMenu(menu::CampMenuTab::Item, true);
        return WriteBufferReply("ok: Menu", out_reply, capacity, out_size);
    }
    if (verb == "open_dialogue") return ExecOpenDialogue(host, rest, out_reply, capacity, out_size);
    if (verb == "enter_battle") return ExecEnterBattle(host, rest, out_reply, capacity, out_size);
    if (verb == "enter_world_map") {
        const u16 warea = static_cast<u16>(ParseU32(NextToken(rest)).value_or(16u));
        return WriteBufferReply(host.EnterWorldMap(warea, nullptr, nullptr) ? "ok: WorldMap"
                                                                            : "err: world map unavailable",
                                out_reply, capacity, out_size);
    }
    if (verb == "enter_fishing") {
        const u32 spot = ParseU32(NextToken(rest)).value_or(0u);
        return WriteBufferReply(host.EnterFishing(spot) ? "ok: Fishing" : "err: fishing spot unavailable", out_reply,
                                capacity, out_size);
    }
    if (verb == "enter_fairy_village") {
        const u32 zone = ParseU32(NextToken(rest)).value_or(0u);
        host.EnterFairyVillage(static_cast<field::CommuZone>(zone % field::kCommuOverlayCount));
        return WriteBufferReply("ok: FairyVillage", out_reply, capacity, out_size);
    }
    return false;
}

Str BuildOracleJson(const party::PartyRoster& roster, const party::Inventory& inv, const bof3::core::FlagBank& flags,
                    u64 rng_seed, u32 active_scenario_id, u8 scenario_step, u32 plchar_id, const FieldScene* field,
                    const BattleScene* battle) {
    constexpr u64 kFnvOffset = 14695981039346656037ULL;
    constexpr u64 kFnvPrime = 1099511628211ULL;
    u64 flags_crc = kFnvOffset;
    for (const u64 word : flags.Words()) {
        flags_crc = (flags_crc ^ word) * kFnvPrime;
    }
    u64 inv_crc = (kFnvOffset ^ static_cast<u64>(inv.currency)) * kFnvPrime;
    for (const auto& st : inv.stacks) {
        inv_crc = (inv_crc ^ st.item_id.hash ^ static_cast<u64>(st.quantity)) * kFnvPrime;
    }

    Str hp_arr = "[";
    Str ap_arr = "[";
    Str xp_arr = "[";
    for (usize i = 0u; i < roster.active_members.size(); ++i) {
        if (i > 0u) {
            hp_arr.push_back(',');
            ap_arr.push_back(',');
            xp_arr.push_back(',');
        }
        const auto* ch = roster.Find(roster.active_members[i]);
        i64 hp = ch != nullptr ? ch->vitals.hp : 0;
        i64 ap = ch != nullptr ? ch->vitals.ap : 0;
        const i64 xp = ch != nullptr ? ch->progression.total_exp : 0;
        if (battle != nullptr && i < battle->allies.size()) {
            if (const auto* actor = battle->roster.Find(battle->allies[i])) {
                hp = actor->vitals.hp;
                ap = actor->vitals.ap;
            }
        }
        hp_arr += std::to_string(hp);
        ap_arr += std::to_string(ap);
        xp_arr += std::to_string(xp);
    }
    hp_arr.push_back(']');
    ap_arr.push_back(']');
    xp_arr.push_back(']');

    Str area_slug = "-";
    f32 px = 0.0f;
    f32 py = 0.0f;
    f32 pz = 0.0f;
    f32 cam_yaw = 0.0f;
    u32 boss_id = 0u;
    u32 boss_phase = 0u;
    if (field != nullptr) {
        area_slug = field->area_slug;
        const Vec3 pos = field->controller.Leader().position;
        px = pos.x;
        py = pos.y;
        pz = pos.z;
        cam_yaw = field->controller.Camera().YawRadians();
    } else if (battle != nullptr) {
        area_slug = "battle";
        boss_id = battle->boss_ctx.boss_id;
        boss_phase = battle->boss_ctx.phase_tier;
    }
    return std::format(
        R"({{"rng":{},"area":"{}","scene":{},"step":{},"flags_crc":{},"party_hp":{},"party_ap":{},"party_xp":{},"inv_crc":{},"x":{:.4f},"y":{:.4f},"z":{:.4f},"camera_yaw":{:.4f},"boss_id":{},"boss_phase":{},"plchar_id":{}}})",
        rng_seed, area_slug, active_scenario_id, scenario_step, flags_crc, hp_arr, ap_arr, xp_arr, inv_crc, px, py, pz,
        cam_yaw, boss_id, boss_phase, plchar_id);
}

} // namespace

namespace internal {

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
    if (path.empty()) return false;
    if (path.find('\0') != StrView::npos) return false;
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
    if (!ReadTomlStringList(sec, "load_after", out_pkg.after)) return false;
    if (!ReadTomlStringList(sec, "conflicts", out_pkg.conflicts)) return false;
    if (!ReadTomlStringList(sec, "replaces", out_pkg.replaces)) return false;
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
        if (!ParseVersionSimple(*sdk_ver, req)) return false;
        if (req.major != kCurrentSdkMajor || req.minor > kCurrentSdkMinor) return false;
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
    const ReloadReadStatus st = ReadReloadVfsText(services, path, dst);
    return st != ReloadReadStatus::Error;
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
    if (st == ReloadReadStatus::Missing) {
        st = ReadReloadVfsText(services, prefix + "mod.toml", manifest_text);
    }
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
        if (!StageOneManifest(services, mod_path, packages, active_tc_id, pkg_id)) return false;
        if (!StageOptionalScaling(services, Str{mod_path} + "/data/scaling.toml", out)) return false;
        if (!StageOptionalLocale(services, Str{mod_path} + "/locales/en.toml", out)) return false;
        if (!StageOptionalModScripts(services, mod_path, pkg_id, out.mod_scripts)) return false;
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
    if (!StageOptionalScaling(services, "data/scaling.toml", out)) return false;
    if (!StageOptionalLocale(services, "locales/en.toml", out)) return false;
    out.has_total_conversion = !active_tc_id.empty();
    return true;
}

} // namespace internal

bool SceneHost::ReloadMods(const sdk::HostServiceTable* services, const sdk::StrView* mod_paths, usize mod_count) {
    internal::StagedModReload staged{};
    if (!internal::StageReloadCandidate(services, mod_paths, mod_count, staged)) {
        return false;
    }

    if (!m_rules_registered) {
        bof3::core::RegisterLuauRulePipelines(m_runtime.Rules());
        m_rules_registered = true;
    }

    std::unique_ptr<sim::LuauHost> candidate_luau{};
    bof3::core::StableIdRegistry staged_ids{};
    if (!staged.mod_scripts.empty()) {
        sim::PrototypeDb baseline{};
        BuildRetailBaselineCatalog(baseline, staged_ids);
        candidate_luau = std::make_unique<sim::LuauHost>(m_runtime);
        if (!bof3::core::RunStage1WithRetailSeed(*candidate_luau, baseline, staged.mod_scripts, &staged_ids)) {
            return false;
        }
        sim::ControlActivation activation{};
        activation.previous = m_story_audio->luau_host.get();
        if (!candidate_luau->RunStage2Control(staged.mod_scripts, activation)) {
            return false;
        }
    }

    // Commit atomically: invalidate changed AND removed assets (including negative caches) after validation succeeds.
    m_services = services;
    m_area_cache.Clear();
    m_current_area = nullptr;
    m_cooked_content.reset();
    m_render_subhost->scratch.ClearTextureCache();
    m_render_subhost->scratch.ReleaseRetainedMeshes(services);
    m_render_subhost->ui_presenter.Unload(services);
    m_scaling_state = staged.has_scaling ? staged.scaling : extras::ScalingRuntimeState{};

    if (staged.has_total_conversion) {
        // Exclusive Layer 0 TotalConversion reset: clear catalogs/caches and block silent fallback to retail content.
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

[[nodiscard]] StrView ScaleCurveLabel(sim::scaling::ScaleCurve curve) noexcept {
    switch (curve) {
    case sim::scaling::ScaleCurve::Off:
        return "off";
    case sim::scaling::ScaleCurve::Balanced:
        return "balanced";
    case sim::scaling::ScaleCurve::Dynamic:
        return "dynamic";
    case sim::scaling::ScaleCurve::Challenge:
        return "challenge";
    case sim::scaling::ScaleCurve::Overdrive:
        return "overdrive";
    }
    return "balanced";
}

[[nodiscard]] bool TryExecScalingCommand(extras::ScalingRuntimeState& scaling, StrView verb, StrView rest,
                                         char* out_reply, usize capacity, usize* out_size) {
    if (verb == "difficulty") {
        const StrView mode = NextToken(rest);
        if (mode == "off" || mode == "classic") {
            scaling.active_curve = sim::scaling::ScaleCurve::Off;
        } else if (mode == "balanced") {
            scaling.active_curve = sim::scaling::ScaleCurve::Balanced;
        } else if (mode == "dynamic") {
            scaling.active_curve = sim::scaling::ScaleCurve::Dynamic;
        } else if (mode == "challenge") {
            scaling.active_curve = sim::scaling::ScaleCurve::Challenge;
        } else if (mode == "overdrive") {
            scaling.active_curve = sim::scaling::ScaleCurve::Overdrive;
        } else {
            return false;
        }
        return WriteBufferReply("ok: difficulty=" + Str{ScaleCurveLabel(scaling.active_curve)}, out_reply, capacity,
                                out_size);
    }
    if (verb == "dragon_tier") {
        const auto parsed = ParseU32(NextToken(rest));
        if (!parsed.has_value() || *parsed > static_cast<u32>(sim::scaling::kWorldTierMax)) return false;
        scaling.dragon_tier = static_cast<i32>(*parsed);
        return WriteBufferReply("ok: dragon_tier=" + std::to_string(scaling.dragon_tier), out_reply, capacity,
                                out_size);
    }
    return false;
}

bool SceneHost::QueryDomainJson(StrView domain_name, char* out_json, usize capacity, usize* out_size) const {
    Str json{};
    if (domain_name == "world" || domain_name == "stats") {
        json = std::format(
            R"({{"mode":"{}","ticks":{},"reloads":{},"chapter":{},"zenny":{},"loaded_areas":{},"precision":"{}","difficulty":"{}","dragon_tier":{},"plchar_id":{}}})",
            ActiveModeName(), m_tick_count, m_reload_count, m_chapter, m_inventory.currency, m_area_cache.LoadedCount(),
            m_precision.IsModernContinuous() ? "modern" : "retail", ScaleCurveLabel(m_scaling_state.active_curve),
            m_scaling_state.dragon_tier, ActivePartyPresetId());
    } else if (domain_name == "party") {
        json = std::format(R"({{"hero":"{}","active_count":{},"zenny":{}}})", m_hero_name, m_roster.ActiveCount(),
                           m_inventory.currency);
    } else if (domain_name == "field") {
        if (const auto* field = std::get_if<FieldScene>(&m_scene)) {
            const Vec3 pos = field->controller.Leader().position;
            json = std::format(R"({{"area_id":{},"area":"{}","x":{:.3f},"y":{:.3f},"z":{:.3f},"steps":{}}})",
                               field->area_id, field->area_slug, pos.x, pos.y, pos.z, field->controller.StepCount());
        } else {
            json = R"({"active":false})";
        }
    } else if (domain_name == "battle") {
        if (const auto* battle = std::get_if<BattleScene>(&m_scene)) {
            json = std::format(R"({{"active":true,"encounter_id":{},"enemies":{},"round":{}}})", battle->encounter_id,
                               battle->enemies.size(), battle->scheduler.RoundNumber());
        } else {
            json = R"({"active":false})";
        }
    } else if (domain_name == "inventory") {
        json = std::format(R"({{"zenny":{}}})", m_inventory.currency);
    } else if (domain_name == "entities") {
        const auto* battle = std::get_if<BattleScene>(&m_scene);
        const usize count = m_roster.characters.Size() + (battle != nullptr ? battle->roster.Size() : 0u);
        json = std::format(R"({{"count":{}}})", count);
    } else if (domain_name == "oracle") {
        json = BuildOracleJson(m_roster, m_inventory, m_flags, m_game_rand.RawSeed(), m_active_scenario_id,
                               m_scenario_state.step, ActivePartyPresetId(), std::get_if<FieldScene>(&m_scene),
                               std::get_if<BattleScene>(&m_scene));
    } else if (domain_name == "trace") {
        const auto refs = bof3::AllSourceRefs();
        json = std::format(R"({{"count":{},"sample_first":"{}","sample_last":"{}"}})", refs.size(),
                           refs.empty() ? StrView{} : refs.front().id, refs.empty() ? StrView{} : refs.back().id);
    } else {
        return false;
    }
    return WriteBufferReply(json, out_json, capacity, out_size);
}

[[nodiscard]] bool ParseBoolToken(StrView s, bool& out) noexcept {
    if (s == "on" || s == "1" || s == "true") {
        out = true;
        return true;
    }
    if (s == "off" || s == "0" || s == "false") {
        out = false;
        return true;
    }
    return false;
}

[[nodiscard]] bool TryExecEnhancedSettingCmd(SceneHost& host, StrView verb, StrView rest, char* out_reply,
                                             usize capacity, usize* out_size) {
    if (verb == "encounter_rate" || verb == "exp_mult" || verb == "currency_mult" || verb == "zenny_mult") {
        const auto pct = ParseU32(NextToken(rest));
        if (!pct.has_value()) return false;
        auto& enh = host.EnhancedSettings();
        if (verb == "encounter_rate") {
            enh.encounter_rate_pct = static_cast<i32>(*pct);
        } else if (verb == "exp_mult") {
            enh.exp_mult_pct = static_cast<i32>(*pct);
        } else {
            enh.currency_mult_pct = static_cast<i32>(*pct);
        }
        enh.Clamp();
        return WriteBufferReply(std::format("ok: {}={}", verb, *pct), out_reply, capacity, out_size);
    }
    if (verb == "auto_battle" || verb == "autosave" || verb == "boss_hp_bar" || verb == "vanilla" ||
        verb == "diorama" || verb == "reduced_motion" || verb == "flash_reduction") {
        bool flag = false;
        if (!ParseBoolToken(NextToken(rest), flag)) return false;
        if (verb == "auto_battle") host.EnhancedSettings().auto_battle = flag;
        if (verb == "autosave") host.EnhancedSettings().auto_save_enabled = flag;
        if (verb == "boss_hp_bar") host.EnhancedSettings().show_boss_hp_bar = flag;
        if (verb == "diorama") host.EnhancedSettings().diorama_details = flag;
        if (verb == "reduced_motion") host.EnhancedSettings().reduced_motion = flag;
        if (verb == "flash_reduction") host.EnhancedSettings().flash_reduction = flag;
        if (verb == "vanilla") host.ApplyEnhancedVanillaCaps(flag);
        return WriteBufferReply(std::format("ok: {}={}", verb, flag ? "on" : "off"), out_reply, capacity, out_size);
    }
    return false;
}

[[nodiscard]] bool TryExecEnhancedCommand(SceneHost& host, StrView verb, StrView rest, char* out_reply, usize capacity,
                                          usize* out_size) {
    if (TryExecEnhancedSettingCmd(host, verb, rest, out_reply, capacity, out_size)) return true;
    if (verb == "party_limit") {
        const auto n = ParseU32(NextToken(rest));
        if (!n.has_value()) return false;
        host.SetPartyLimit(*n);
        return WriteBufferReply(std::format("ok: party_limit={}", *n), out_reply, capacity, out_size);
    }
    if (verb == "party_swap") {
        const auto a = ParseU32(NextToken(rest));
        const auto b = ParseU32(NextToken(rest));
        if (!a.has_value() || !b.has_value() || !host.SwapPartyMember(*a, *b)) {
            return WriteBufferReply("refused: invalid party_swap indices", out_reply, capacity, out_size);
        }
        return WriteBufferReply(std::format("ok: party_swap {} {}", *a, *b), out_reply, capacity, out_size);
    }
    if (verb == "sort_inventory") {
        extras::SortInventory(host.Inventory());
        return WriteBufferReply("ok: inventory sorted", out_reply, capacity, out_size);
    }
    if (verb == "quick_save") {
        return WriteBufferReply(host.QuickSave() ? "ok: quick_saved" : "refused: quick_save", out_reply, capacity,
                                out_size);
    }
    if (verb == "quick_load") {
        return WriteBufferReply(host.QuickLoad() ? "ok: quick_loaded" : "refused: quick_load", out_reply, capacity,
                                out_size);
    }
    if (verb == "achievements") {
        return WriteBufferReply(
            std::format("achievements: {}/{}", host.Achievements().UnlockedCount(), host.Achievements().TotalCount()),
            out_reply, capacity, out_size);
    }
    return false;
}

bool SceneHost::ExecDevCommand(StrView command_line, char* out_reply, usize capacity, usize* out_size) {
    StrView rest = command_line;
    const StrView verb = NextToken(rest);
    if (verb.empty()) return false;

    if (verb == "help") {
        return WriteBufferReply(
            "commands: help status trace save load quick_save quick_load open_menu enter_battle enter_world_map "
            "enter_fishing enter_fairy_village warp precision difficulty dragon_tier party_limit party_swap "
            "sort_inventory encounter_rate exp_mult currency_mult auto_battle autosave boss_hp_bar vanilla "
            "achievements dev_room exit_dev_room area_script",
            out_reply, capacity, out_size);
    }
    if (verb == "trace") {
        const StrView query = NextToken(rest);
        const auto hits = bof3::SearchSourceRefs(query);
        if (hits.empty()) return WriteBufferReply("trace: no match", out_reply, capacity, out_size);
        constexpr usize kMaxTraceHits = 8u;
        Str reply{};
        for (usize i = 0u; i < hits.size() && i < kMaxTraceHits; ++i) {
            if (i > 0u) reply.push_back('\n');
            reply += std::format("[bof3:{}] {} ({} :: {}) -> {}", hits[i].id, hits[i].old_module, hits[i].disc_path,
                                 hits[i].old_symbol, hits[i].source_file);
        }
        return WriteBufferReply(reply, out_reply, capacity, out_size);
    }
    if (verb == "status") {
        const Str msg = std::format("mode={} ticks={} area={} precision={}", ActiveModeName(), m_tick_count,
                                    m_current_area_index, m_precision.IsModernContinuous() ? "modern" : "retail");
        return WriteBufferReply(msg, out_reply, capacity, out_size);
    }
    if (verb == "warp") {
        const auto area_opt = ParseU32(NextToken(rest));
        if (!area_opt.has_value()) return false;
        const Str slug = std::format("area{:03d}", *area_opt);
        EnterField(static_cast<u16>(*area_opt), slug);
        return WriteBufferReply("ok: warped to " + slug, out_reply, capacity, out_size);
    }
    if (verb == "precision") {
        const StrView mode = NextToken(rest);
        if (!SetPrecisionFromName(mode)) return false;
        return WriteBufferReply("ok: precision=" + Str{mode}, out_reply, capacity, out_size);
    }
    if (verb == "dev_room") {
        const DevRoomEntryVerdict verdict = TryEnterDevRoom();
        if (verdict != DevRoomEntryVerdict::Allowed) {
            return WriteBufferReply("refused: " + Str{DevRoomVerdictReason(verdict)}, out_reply, capacity, out_size);
        }
        return WriteBufferReply("ok: entered dev_room", out_reply, capacity, out_size);
    }
    if (verb == "exit_dev_room") {
        const auto* field = std::get_if<FieldScene>(&m_scene);
        if (field == nullptr || !IsDevRoomArea(field->area_id)) {
            return WriteBufferReply("refused: not in dev_room", out_reply, capacity, out_size);
        }
        ExitDevRoom();
        return WriteBufferReply("ok: exited dev_room", out_reply, capacity, out_size);
    }
    if (verb == "area_script") {
        const auto idx_opt = ParseU32(NextToken(rest));
        if (!idx_opt.has_value()) return false;
        const u8 rc = DispatchAreaScript(static_cast<u8>(*idx_opt));
        return WriteBufferReply(std::format("ok: area_script={} rc={}", *idx_opt, rc), out_reply, capacity, out_size);
    }
    if (TryExecEnhancedCommand(*this, verb, rest, out_reply, capacity, out_size)) {
        return true;
    }
    if (TryExecScalingCommand(m_scaling_state, verb, rest, out_reply, capacity, out_size)) {
        return true;
    }
    return ExecSceneTransitionCmd(*this, verb, rest, out_reply, capacity, out_size);
}

namespace {

constexpr u32 kBlockingStepLimit = 4u;
constexpr usize kFullHeroRosterCount = 7u;
constexpr usize kClassicActivePartyCount = 3u;
constexpr u32 kClassicActivePartyLimit = 3u;
constexpr i64 kDevRoomZennyGrant = 50000;

void OpenDevRoomDialogue(FieldScene& field, const Str& hero_name, StrView speaker, StrView text,
                         FieldDialogueAction action = FieldDialogueAction::None, Span<const StrView> choices = {}) {
    dialogue::RetailMessageRequest req{};
    req.area_index = field.area_id;
    req.speaker = speaker;
    req.portrait_id = -1;
    req.raw_text = text;
    req.choices.assign(choices.begin(), choices.end());
    field.dialogue_box.Open(req, {.hero_name = hero_name});
    field.pending_dialogue_action = action;
}

StrView ToggleDevRoomPartyKeeper(SceneHost& host, extras::DevRoomActionContext& ctx) {
    auto& roster = host.Roster();
    const usize before_total = roster.active_members.size() + roster.reserve_members.size();
    const usize before_active = roster.active_members.size();
    extras::RecruitAllDevRoomHeroes(ctx);
    if (before_total >= kFullHeroRosterCount && before_active > kClassicActivePartyCount) {
        host.SetPartyLimit(kClassicActivePartyLimit);
    } else {
        host.EnhancedSettings().party_limit = 0u;
        while (!roster.reserve_members.empty()) {
            roster.active_members.push_back(roster.reserve_members.front());
            roster.reserve_members.erase(roster.reserve_members.begin());
        }
        extras::OnPartyStateAchievements(host.Achievements(), roster.active_members.size(), 1, host.TickCount());
    }
    extras::HealPartyFull(roster);
    return roster.active_members.size() > kClassicActivePartyCount ? StrView{"All 7 heroes active and healed!"}
                                                                   : StrView{"Classic 3-hero party active and healed!"};
}

} // namespace

bool SceneHost::IsBlockingStoryArea(u16 area_id) const noexcept {
    if (area_id == kDaunaMineAreaId && m_active_scenario_id == story::Id(story::Chapter::DaunaMine) &&
        m_scene_step < kBlockingStepLimit) {
        return true;
    }
    if (m_active_scenario_id == story::Id(story::Chapter::MyriaStation) && m_scene_step < kBlockingStepLimit) {
        return true;
    }
    return false;
}

DevRoomEntryVerdict SceneHost::CanEnterDevRoom() const noexcept {
    if (m_ending_credits_active || m_fade.active || m_video_stream != 0u) {
        return DevRoomEntryVerdict::BlockedActiveCutscene;
    }
    if (const auto* field = std::get_if<FieldScene>(&m_scene)) {
        if (IsDevRoomArea(field->area_id)) return DevRoomEntryVerdict::BlockedAlreadyInside;
        if (field->dialogue_box.Active()) return DevRoomEntryVerdict::BlockedActiveCutscene;
        for (const auto& st : field->npc_states) {
            if (st.script_state.script_active && !st.script_state.ended) {
                return DevRoomEntryVerdict::BlockedActiveCutscene;
            }
        }
        return IsBlockingStoryArea(field->area_id) ? DevRoomEntryVerdict::BlockedStoryLockArea
                                                   : DevRoomEntryVerdict::Allowed;
    }
    if (std::holds_alternative<MenuScene>(m_scene)) {
        if (!m_return_location.valid) return DevRoomEntryVerdict::BlockedNotInGameplay;
        if (IsDevRoomArea(m_return_location.area_id)) return DevRoomEntryVerdict::BlockedAlreadyInside;
        return IsBlockingStoryArea(m_return_location.area_id) ? DevRoomEntryVerdict::BlockedStoryLockArea
                                                              : DevRoomEntryVerdict::Allowed;
    }
    return DevRoomEntryVerdict::BlockedNotInGameplay;
}

DevRoomEntryVerdict SceneHost::TryEnterDevRoom() {
    const DevRoomEntryVerdict verdict = CanEnterDevRoom();
    if (verdict != DevRoomEntryVerdict::Allowed) return verdict;
    if (const auto* field = std::get_if<FieldScene>(&m_scene)) {
        m_dev_room_return = DevRoomReturnSnapshot{
            .valid = true,
            .area_id = field->area_id,
            .area_slug = field->area_slug,
            .position = field->controller.Leader().position,
            .facing = field->controller.Leader().facing,
        };
    } else if (m_return_location.valid) {
        m_dev_room_return = DevRoomReturnSnapshot{
            .valid = true,
            .area_id = m_return_location.area_id,
            .area_slug = m_return_location.area_slug,
            .position = m_return_location.position,
            .facing = m_return_location.facing,
        };
    }
    if (m_dev_room_map.width == 0u) BuildDevRoomFieldMap(m_dev_room_map);
    PlaySfxCue(sfx::kConfirm);
    EnterField(kDevRoomAreaId, kDevRoomAreaSlug, kDevRoomHubSpawn);
    return DevRoomEntryVerdict::Allowed;
}

void SceneHost::ExitDevRoom() {
    const DevRoomReturnSnapshot ret = m_dev_room_return;
    m_dev_room_return.valid = false;
    PlaySfxCue(sfx::kCancel);
    if (ret.valid) {
        EnterField(ret.area_id, ret.area_slug, ret.position);
        if (auto* field = std::get_if<FieldScene>(&m_scene)) {
            field->controller.SetLeaderFacing(ret.facing);
        }
    } else {
        EnterField(kDaunaMineAreaId, "area024");
    }
}

bool SceneHost::HandleDevRoomInteract(FieldScene& field, const Placement& target) {
    const DevRoomEntitySpec* spec = FindDevRoomEntity(target.id);
    if (spec == nullptr) return false;
    extras::DevRoomActionContext ctx{
        .roster = &m_roster,
        .inventory = &m_inventory,
        .flags = &m_flags,
        .catalog = &m_catalog_view,
        .bosses = &Bosses(),
        .enhanced = &m_enhanced,
        .scaling = &m_scaling_state,
        .achievements = &m_achievements,
        .tick_count = m_tick_count,
        .level_tier = &m_dev_room_level_tier,
        .scaling_tier = &m_dev_room_scaling_tier,
    };
    switch (spec->role) {
    case DevRoomEntityRole::ReturnKeeper: {
        constexpr std::array<StrView, 2u> kExitChoices{"Yes, return", "Stay in Dev Hall"};
        OpenDevRoomDialogue(field, m_hero_name, spec->name, spec->dialogue, FieldDialogueAction::DevRoomExitConfirm,
                            kExitChoices);
        return true;
    }
    case DevRoomEntityRole::PartyKeeper: {
        const StrView msg = ToggleDevRoomPartyKeeper(*this, ctx);
        SyncFieldPartyForms(field);
        PlaySfxCue(sfx::kSpell);
        OpenDevRoomDialogue(field, m_hero_name, spec->name, msg);
        return true;
    }
    case DevRoomEntityRole::LevelMentor: {
        const i64 lvl = extras::AdvanceDevRoomLevelTier(ctx);
        PlaySfxCue(sfx::kConfirm);
        OpenDevRoomDialogue(field, m_hero_name, spec->name,
                            std::format("Party set to Lv {} (+{} Zenny)!", lvl, kDevRoomZennyGrant));
        return true;
    }
    case DevRoomEntityRole::GeneArchivist:
        extras::UnlockAllDevRoomDragonGenes(m_flags);
        PlaySfxCue(sfx::kChest);
        OpenDevRoomDialogue(field, m_hero_name, spec->name, spec->dialogue);
        return true;
    case DevRoomEntityRole::ScalingHerald: {
        i32 dt = 0;
        const StrView curve_name = extras::AdvanceDevRoomScalingTier(ctx, dt);
        PlaySfxCue(sfx::kConfirm);
        OpenDevRoomDialogue(field, m_hero_name, spec->name,
                            std::format("Trial updated: {} / Dragon Tier {}.", curve_name, dt));
        return true;
    }
    case DevRoomEntityRole::HealShrine:
        extras::HealPartyFull(m_roster);
        PlaySfxCue(sfx::kSpell);
        OpenDevRoomDialogue(field, m_hero_name, spec->name, spec->dialogue);
        return true;
    case DevRoomEntityRole::BossFight:
    case DevRoomEntityRole::EnemyFight: {
        const auto foes = extras::BuildDevRoomEncounterFoes(Bosses(), *spec);
        PlaySfxCue(sfx::kConfirm);
        EnterBattle(spec->encounter_id, foes, spec->role == DevRoomEntityRole::BossFight);
        return true;
    }
    }
    return false;
}

} // namespace bof3::scene
