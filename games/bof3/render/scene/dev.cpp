#include <bof3/story/source_catalog.hpp>

#include "host_internal.hpp"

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

bool SceneHost::ReloadMods(const sdk::HostServiceTable* services, const sdk::StrView* /*mod_paths*/, usize mod_count) {
    m_services = services;
    m_rules_registered = false;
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
