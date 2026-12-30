#include <bof3/story/source_catalog.hpp>
#include <engine/core/bytes.hpp>
#include <engine/core/hash.hpp>

#include "builtin_scenes.hpp"
#include "host_internal.hpp"
#include "story_audio_subhost.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstring>
#include <format>
#include <limits>
#include <utility>

namespace bof3::scene {

[[nodiscard]] std::vector<Enemy>
ResolveScenarioEncounterFoes(const FieldMap* current_area, u32 current_area_index, bof3::core::AreaCache& area_cache,
                             const GameContent* content,
                             const story::ProgramRegistry<story::boss::BossEncounter>& bosses,
                             const bof3::core::CatalogView& catalog, u32 encounter_id);

namespace {

constexpr StrView kShisuSceneId = "bof3.shisu";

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

[[nodiscard]] Opt<f32> ParseF32(StrView tok) noexcept {
    if (tok.empty()) return {};
    f32 val = 0.0f;
    const auto [ptr, ec] = std::from_chars(tok.data(), tok.data() + tok.size(), val);
    if (ec != std::errc{} || ptr != tok.data() + tok.size() || !std::isfinite(val)) return {};
    return val;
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

[[nodiscard]] bool IsCellWalkableForWarp(const FieldMap& area, i32 cx, i32 cz) noexcept {
    if (cx < 0 || cz < 0 || !std::cmp_less(cx, area.width) || !std::cmp_less(cz, area.height)) return false;
    const usize idx = static_cast<usize>(cz) * area.width + static_cast<usize>(cx);
    if (idx < area.tiles.size() && area.tiles[idx] != 0u) return false;
    if (idx < area.cell_flags.size()) {
        if (HasFlag(area.cell_flags[idx], CellFlags::Blocked) || HasFlag(area.cell_flags[idx], CellFlags::Hazard)) {
            return false;
        }
    }
    if (idx < area.grid.size() && area.grid[idx] == 0u) return false;
    return true;
}

[[nodiscard]] bool HasWalkableNeighborForWarp(const FieldMap& area, i32 cx, i32 cz) noexcept {
    return IsCellWalkableForWarp(area, cx + 1, cz) || IsCellWalkableForWarp(area, cx - 1, cz) ||
           IsCellWalkableForWarp(area, cx, cz + 1) || IsCellWalkableForWarp(area, cx, cz - 1);
}

[[nodiscard]] Opt<Vec3> FindNearestWalkableWarpSpawn(const FieldMap& area, Vec3 current_pos) noexcept {
    if (area.width == 0u || area.height == 0u) return {};
    const i32 origin_x = static_cast<i32>(std::floor(current_pos.x));
    const i32 origin_z = static_cast<i32>(std::floor(current_pos.z));
    if (IsCellWalkableForWarp(area, origin_x, origin_z) && HasWalkableNeighborForWarp(area, origin_x, origin_z)) {
        return {};
    }

    i32 best_open_x = -1;
    i32 best_open_z = -1;
    i64 best_open_d2 = std::numeric_limits<i64>::max();
    i32 best_any_x = -1;
    i32 best_any_z = -1;
    i64 best_any_d2 = std::numeric_limits<i64>::max();

    for (u32 z = 0u; z < area.height; ++z) {
        const i32 iz = static_cast<i32>(z);
        const i64 dz = static_cast<i64>(iz) - static_cast<i64>(origin_z);
        for (u32 x = 0u; x < area.width; ++x) {
            const i32 ix = static_cast<i32>(x);
            if (!IsCellWalkableForWarp(area, ix, iz)) continue;
            const i64 dx = static_cast<i64>(ix) - static_cast<i64>(origin_x);
            const i64 d2 = dx * dx + dz * dz;
            if (d2 < best_any_d2) {
                best_any_d2 = d2;
                best_any_x = ix;
                best_any_z = iz;
            }
            if (d2 < best_open_d2 && HasWalkableNeighborForWarp(area, ix, iz)) {
                best_open_d2 = d2;
                best_open_x = ix;
                best_open_z = iz;
            }
        }
    }

    const i32 pick_x = best_open_x >= 0 ? best_open_x : best_any_x;
    const i32 pick_z = best_open_z >= 0 ? best_open_z : best_any_z;
    if (pick_x < 0 || pick_z < 0) return {};
    const Vec2 xz{static_cast<f32>(pick_x) + 0.5f, static_cast<f32>(pick_z) + 0.5f};
    const f32 height = SampleTerrainHeight(area.width, area.height, area.corner_heights, xz);
    return Vec3{xz.x, height, xz.y};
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

[[nodiscard]] StrView ClockModeLabel(bof3::core::TickMode mode) noexcept {
    return mode == bof3::core::TickMode::MovieOrFade60Hz ? "60hz" : "30hz";
}

[[nodiscard]] StrView RngPolicyLabel(bof3::core::RngPolicy policy) noexcept {
    return policy == bof3::core::RngPolicy::ModernXoshiro ? "modern_xoshiro" : "retail_classic";
}

[[nodiscard]] u64 HashXoshiroState(const ::core::Xoshiro256PlusPlus::State& state) noexcept {
    u64 hash = ::core::kFnv1a64OffsetBasis;
    for (const u64 word : state) {
        hash = ::core::Fnv1a64MixU64(hash, word);
    }
    return hash;
}

[[nodiscard]] u64 HashBattleRngSnapshot(const sim::RngSnapshot& snap) noexcept {
    constexpr usize kModeBytes = sizeof(u8);
    constexpr usize kLcgBytes = sizeof(u32);
    constexpr usize kXoshiroWords = 4u;
    constexpr usize kTotalBytes = kModeBytes + kLcgBytes + (kXoshiroWords * sizeof(u64));
    std::array<byte, kTotalBytes> buf{};
    buf[0] = static_cast<byte>(snap.mode);
    ::core::StoreLe(buf.data() + kModeBytes, snap.lcg_state);
    usize offset = kModeBytes + kLcgBytes;
    for (const u64 word : snap.xoshiro_state) {
        ::core::StoreLe(buf.data() + offset, word);
        offset += sizeof(u64);
    }
    return ::core::Fnv1a64(ByteSpan{buf.data(), buf.size()});
}

[[nodiscard]] u64 HashMemCards(Span<const std::vector<byte>> memcards) noexcept {
    u64 hash = ::core::kFnv1a64OffsetBasis;
    bool any_card = false;
    for (usize port = 0u; port < memcards.size(); ++port) {
        if (memcards[port].empty()) continue;
        any_card = true;
        hash = ::core::Fnv1a64MixU64(hash, static_cast<u64>(port));
        hash = ::core::Fnv1a64MixU64(hash, static_cast<u64>(memcards[port].size()));
        hash = ::core::Fnv1a64Update(hash, ByteSpan{memcards[port].data(), memcards[port].size()});
    }
    return any_card ? hash : 0u;
}

struct OracleCheckpointData {
    u64 tick = 0u;
    bof3::core::TickMode clock_mode = bof3::core::TickMode::Gameplay30Hz;
    bof3::core::GameRandSnapshot game_rand{};
    sim::RngSnapshot battle_rng{};
    u64 state_crc = 0u;
    u64 pcm_crc = 0u;
    u64 pcm_samples = 0u;
    u64 card_crc = 0u;
};

Str BuildOracleJson(const party::PartyRoster& roster, const party::Inventory& inv, const bof3::core::FlagBank& flags,
                    u32 active_scenario_id, u8 scenario_step, u32 plchar_id, const FieldScene* field,
                    const BattleScene* battle, const OracleCheckpointData& checkpoint) {
    constexpr u64 kFnvOffset = ::core::kFnv1a64OffsetBasis;
    constexpr u64 kFnvPrime = ::core::kFnv1a64Prime;
    u64 flags_crc = kFnvOffset;
    for (const u64 word : flags.Words()) flags_crc = (flags_crc ^ word) * kFnvPrime;
    u64 inv_crc = (kFnvOffset ^ static_cast<u64>(inv.currency)) * kFnvPrime;
    for (const auto& st : inv.stacks) inv_crc = (inv_crc ^ st.item_id.hash ^ static_cast<u64>(st.quantity)) * kFnvPrime;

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

    const u64 rng_xoshiro_crc = HashXoshiroState(checkpoint.game_rand.xoshiro_state);
    const u64 battle_rng_crc = HashBattleRngSnapshot(checkpoint.battle_rng);

    return std::format(
        R"({{"rng":{},"area":"{}","scene":{},"step":{},"flags_crc":{},"party_hp":{},"party_ap":{},"party_xp":{},"inv_crc":{},"x":{:.4f},"y":{:.4f},"z":{:.4f},"camera_yaw":{:.4f},"boss_id":{},"boss_phase":{},"plchar_id":{},"tick":{},"clock_mode":"{}","rng_policy":"{}","rng_lcg":{},"rng_xoshiro_crc":{},"battle_rng_crc":{},"state_crc":{},"pcm_crc":{},"pcm_samples":{},"card_crc":{},"open_domains":["ps1_ram","ps1_scratchpad","ps1_vram16","ps1_spu_ram"]}})",
        checkpoint.game_rand.lcg_seed, area_slug, active_scenario_id, scenario_step, flags_crc, hp_arr, ap_arr, xp_arr,
        inv_crc, px, py, pz, cam_yaw, boss_id, boss_phase, plchar_id, checkpoint.tick,
        ClockModeLabel(checkpoint.clock_mode), RngPolicyLabel(checkpoint.game_rand.policy),
        checkpoint.game_rand.lcg_seed, rng_xoshiro_crc, battle_rng_crc, checkpoint.state_crc, checkpoint.pcm_crc,
        checkpoint.pcm_samples, checkpoint.card_crc);
}

struct CmdContext {
    SceneHost& host;
    bof3::core::AreaCache* area_cache;
    const sdk::HostServiceTable* services;
    StrView verb;
    StrView rest;
    char* out_reply;
    usize capacity;
    usize* out_size;

    bool Reply(StrView text) const noexcept { return WriteBufferReply(text, out_reply, capacity, out_size); }
};

bool CmdHelp(const CmdContext& c) {
    return c.Reply("commands: help status trace save load quick_save quick_load open_menu open_dialogue enter_battle "
                   "spell_sandbox enter_shop enter_inn enter_ending enter_shisu enter_world_map enter_fishing "
                   "enter_fairy_village warp precision difficulty dragon_tier party_limit party_swap sort_inventory "
                   "encounter_rate exp_mult currency_mult auto_battle autosave boss_hp_bar vanilla achievements "
                   "dev_room exit_dev_room devroom area_script");
}

bool CmdTrace(const CmdContext& c) {
    StrView r = c.rest;
    const auto hits = bof3::SearchSourceRefs(NextToken(r));
    if (hits.empty()) return c.Reply("trace: no match");
    constexpr usize kMaxTraceHits = 8u;
    Str reply{};
    for (usize i = 0u; i < hits.size() && i < kMaxTraceHits; ++i) {
        if (i > 0u) reply.push_back('\n');
        reply += std::format("[bof3:{}] {} ({} :: {}) -> {}", hits[i].id, hits[i].old_module, hits[i].disc_path,
                             hits[i].old_symbol, hits[i].source_file);
    }
    return c.Reply(reply);
}

bool CmdStatus(const CmdContext& c) {
    return c.Reply(std::format("mode={} ticks={} area={} precision={}", c.host.ActiveModeName(), c.host.TickCount(),
                               c.host.CurrentAreaIndex(),
                               c.host.Precision().IsModernContinuous() ? "modern" : "retail"));
}

bool CmdWarp(const CmdContext& c) {
    StrView r = c.rest;
    const auto area_opt = ParseU32(NextToken(r));
    if (!area_opt.has_value()) return false;
    Opt<Vec3> explicit_pos{};
    const StrView x_tok = NextToken(r);
    const StrView z_tok = NextToken(r);
    if (!x_tok.empty() && !z_tok.empty()) {
        const auto x_opt = ParseF32(x_tok);
        const auto z_opt = ParseF32(z_tok);
        if (!x_opt.has_value() || !z_opt.has_value()) return false;
        explicit_pos = Vec3{*x_opt, 0.0f, *z_opt};
    }
    const Str slug = std::format("area{:03d}", *area_opt);
    c.host.EnterField(static_cast<u16>(*area_opt), slug, explicit_pos);

    if (!explicit_pos.has_value()) {
        if (auto* field = std::get_if<FieldScene>(&c.host.ActiveScene()); field != nullptr) {
            const FieldMap* area = c.host.CurrentArea();
            if (area != nullptr && !area->geometry.empty() && area->width > 0u && area->height > 0u) {
                const Vec3 pos = field->controller.Leader().position;
                if (const auto safe = FindNearestWalkableWarpSpawn(*area, pos); safe.has_value()) {
                    field->controller.TeleportLeader(*area, *safe);
                    field->controller.Camera().SnapCut(*safe);
                }
            }
        }
    }
    return c.Reply("ok: warped to " + slug);
}

bool CmdPrecision(const CmdContext& c) {
    StrView r = c.rest;
    const StrView mode = NextToken(r);
    if (!c.host.SetPrecisionFromName(mode)) return false;
    return c.Reply("ok: precision=" + Str{mode});
}

bool CmdDevRoom(const CmdContext& c) {
    const DevRoomEntryVerdict v = c.host.TryEnterDevRoom();
    if (v != DevRoomEntryVerdict::Allowed) return c.Reply("refused: " + Str{DevRoomVerdictReason(v)});
    return c.Reply("ok: entered dev_room");
}

bool CmdExitDevRoom(const CmdContext& c) {
    const auto* field = std::get_if<FieldScene>(&c.host.ActiveScene());
    if (field == nullptr || !IsDevRoomArea(field->area_id)) return c.Reply("refused: not in dev_room");
    c.host.ExitDevRoom();
    return c.Reply("ok: exited dev_room");
}

bool EnsureInsideDevRoom(const CmdContext& c, DevRoomEntryVerdict& out_verdict) {
    const auto* field = std::get_if<FieldScene>(&c.host.ActiveScene());
    if (field != nullptr && IsDevRoomArea(field->area_id)) {
        out_verdict = DevRoomEntryVerdict::Allowed;
        return true;
    }
    out_verdict = c.host.TryEnterDevRoom();
    return out_verdict == DevRoomEntryVerdict::Allowed;
}

bool CmdDevRoomAlias(const CmdContext& c) {
    StrView r = c.rest;
    const StrView sub = NextToken(r);
    if (sub.empty()) return CmdDevRoom(c);
    if (sub == "exit") return CmdExitDevRoom(c);
    if (sub == "bank") {
        const extras::LabLampBank bank = extras::CycleActiveDevRoomLampBank();
        return c.Reply(std::format("ok: devroom bank={}", extras::LabLampBankName(bank)));
    }
    if (sub == "hall") {
        constexpr u32 kMaxHallIndex = 4u;
        const StrView idx_tok = NextToken(r);
        u32 hall_idx = 0u;
        if (!idx_tok.empty()) {
            const auto parsed = ParseU32(idx_tok);
            if (!parsed.has_value() || *parsed > kMaxHallIndex) {
                return c.Reply("refused: invalid hall index (0..4)");
            }
            hall_idx = *parsed;
        }
        DevRoomEntryVerdict verdict = DevRoomEntryVerdict::Allowed;
        if (!EnsureInsideDevRoom(c, verdict)) {
            return c.Reply("refused: " + Str{DevRoomVerdictReason(verdict)});
        }
        const auto chamber = static_cast<DevRoomChamber>(hall_idx);
        c.host.EnterField(kDevRoomAreaId, kDevRoomAreaSlug, extras::DevRoomChamberSpawn(chamber));
        return c.Reply(std::format("ok: devroom hall {}", hall_idx));
    }
    if (sub == "room") {
        const auto room_id = ParseU32(NextToken(r));
        const extras::LabSubRoomSpec* room = room_id.has_value() ? extras::FindLabSubRoom(*room_id) : nullptr;
        if (room == nullptr) {
            return c.Reply("refused: invalid subroom id (1..12)");
        }
        DevRoomEntryVerdict verdict = DevRoomEntryVerdict::Allowed;
        if (!EnsureInsideDevRoom(c, verdict)) {
            return c.Reply("refused: " + Str{DevRoomVerdictReason(verdict)});
        }
        c.host.EnterField(kDevRoomAreaId, kDevRoomAreaSlug, Vec3{room->entrance_pos.x, 0.0f, room->entrance_pos.y});
        return c.Reply(std::format("ok: devroom room {} ({})", room->room_id, room->slug));
    }
    return c.Reply("refused: usage devroom [hall [0..4]|room <1..12>|bank|exit]");
}

bool CmdAreaScript(const CmdContext& c) {
    StrView r = c.rest;
    const auto idx_opt = ParseU32(NextToken(r));
    if (!idx_opt.has_value()) return false;
    const u8 rc = c.host.DispatchAreaScript(static_cast<u8>(*idx_opt));
    return c.Reply(std::format("ok: area_script={} rc={}", *idx_opt, rc));
}

bool CmdOpenDialogue(const CmdContext& c) {
    StrView r = c.rest;
    auto* field = std::get_if<FieldScene>(&c.host.ActiveScene());
    if (field == nullptr) {
        c.host.EnterField(kDaunaMineAreaId, "area024");
        field = std::get_if<FieldScene>(&c.host.ActiveScene());
    }
    if (field != nullptr) {
        dialogue::RetailMessageRequest req{};
        req.area_index = field->area_id;
        req.message_index = ParseU32(NextToken(r)).value_or(0u);
        req.speaker = "Ryu";
        req.portrait_id = 0;
        const FieldMap* area = c.host.CurrentArea();
        req.raw_text =
            (area != nullptr && req.message_index < area->messages.size() && !area->messages[req.message_index].empty())
                ? StrView{area->messages[req.message_index]}
                : StrView{"Look at that chrysm ore! Let's check it out!"};
        field->dialogue_box.Open(req, {.hero_name = c.host.HeroName()});
    }
    return c.Reply("ok: Dialogue");
}

bool CmdEnterBattle(const CmdContext& c) {
    StrView r = c.rest;
    const u16 enc = static_cast<u16>(ParseU32(NextToken(r)).value_or(1u));
    std::vector<Enemy> foes{};
    const FieldMap* area = c.host.CurrentArea();
    if (enc == 0u) {
        if (area != nullptr && !area->formations.empty()) {
            for (const u32 idx : area->formations.front()) {
                if (idx < area->units.size()) foes.push_back(area->units[idx]);
            }
        }
        if (foes.empty() && area != nullptr && !area->units.empty()) foes.push_back(area->units.front());
        if (foes.empty() && c.area_cache != nullptr) {
            foes = ResolveScenarioEncounterFoes(area, c.host.CurrentAreaIndex(), *c.area_cache, c.host.Content(),
                                                c.host.Bosses(), c.host.Catalog(), 1u);
        }
        c.host.EnterBattle(0u, foes, false);
    } else {
        if (c.area_cache != nullptr) {
            foes = ResolveScenarioEncounterFoes(area, c.host.CurrentAreaIndex(), *c.area_cache, c.host.Content(),
                                                c.host.Bosses(), c.host.Catalog(), enc);
        }
        c.host.EnterBattle(enc, foes, true);
    }
    return c.Reply("ok: Battle");
}

bool CmdSpellSandbox(const CmdContext& c) {
    StrView r = c.rest;
    const auto spell_opt = ParseU32(NextToken(r));
    if (!spell_opt.has_value() || *spell_opt == 0u) {
        return c.Reply("refused: usage spell_sandbox <spell_id> [encounter_id]");
    }
    constexpr u16 kDefaultSandboxEncounterId = 36u;
    constexpr i32 kSandboxFoeHp = 9999;
    const u16 enc = static_cast<u16>(ParseU32(NextToken(r)).value_or(kDefaultSandboxEncounterId));
    std::vector<Enemy> foes{};
    if (c.area_cache != nullptr) {
        foes = ResolveScenarioEncounterFoes(c.host.CurrentArea(), c.host.CurrentAreaIndex(), *c.area_cache,
                                            c.host.Content(), c.host.Bosses(), c.host.Catalog(), enc);
    }
    for (Enemy& foe : foes) {
        foe.hp = std::max(foe.hp, kSandboxFoeHp);
    }
    c.host.EnterBattle(enc, foes, true);
    if (auto* battle = std::get_if<BattleScene>(&c.host.ActiveScene());
        battle != nullptr && !battle->allies.empty() && !battle->enemies.empty()) {
        constexpr i64 kSandboxAllyHp = 10000;
        constexpr i64 kSandboxAllyAp = 1000;
        constexpr i64 kSandboxAllyAgl = 255;
        for (const BattlerId ally_id : battle->allies) {
            if (auto* ally = battle->roster.Find(ally_id); ally != nullptr) {
                ally->stats.max_hp = std::max(ally->stats.max_hp, kSandboxAllyHp);
                ally->vitals.hp = ally->stats.max_hp;
                ally->stats.max_ap = std::max(ally->stats.max_ap, kSandboxAllyAp);
                ally->vitals.ap = ally->stats.max_ap;
                ally->stats.agility = std::max(ally->stats.agility, kSandboxAllyAgl);
            }
        }
        battle->committed.clear();
        battle->committed.emplace_back(
            battle->allies.front(),
            CommandChoice{.kind = ActionKind::Ability, .action_id = *spell_opt, .target = battle->enemies.front()});
        battle->phase = BattlePhase::Execute;
        battle->round_initialized = false;
        battle->exec_actor = kInvalidBattlerId;
        battle->exec_target = kInvalidBattlerId;
        battle->exec_turn_ticks = 0u;
        battle->execute_elapsed_ticks = 0u;
        battle->execute_effects_triggered = false;
        battle->banner = std::format("Spell Sandbox #{:03d}", *spell_opt);
    }
    return c.Reply(std::format("ok: spell_sandbox spell={} encounter={}", *spell_opt, enc));
}

bool CmdEnterShop(const CmdContext& c) {
    StrView r = c.rest;
    u32 store_idx = 0u;
    menu::ShopConfig cfg{};
    const StrView tok1 = NextToken(r);
    const StrView tok2 = NextToken(r);
    const auto apply_mode = [&](StrView tok) noexcept {
        if (tok == "barter" || tok == "manillo") {
            cfg.manillo_barter = true;
            cfg.manillo_spot_index = store_idx;
        } else if (tok == "inoculation" || tok == "clinic") {
            cfg.inoculation_clinic = true;
        } else if (tok == "antique") {
            cfg.antique_buyer = true;
        }
    };
    if (!tok1.empty()) {
        if (const auto parsed = ParseU32(tok1); parsed.has_value()) {
            store_idx = *parsed;
        } else {
            apply_mode(tok1);
        }
    }
    if (!tok2.empty()) apply_mode(tok2);
    if (cfg.manillo_barter) cfg.manillo_spot_index = store_idx;

    static const GameContent kEmptyShopContent{};
    const GameContent& content = c.host.Content() != nullptr ? *c.host.Content() : kEmptyShopContent;
    c.host.EnterShop(store_idx, content, cfg);
    return c.Reply(std::format("ok: Shop store={}", store_idx));
}

bool CmdEnterInn(const CmdContext& c) {
    StrView r = c.rest;
    const u32 cost = ParseU32(NextToken(r)).value_or(menu::kDefaultInnBaseCost);
    c.host.EnterInn(menu::InnOffer{.base_cost = cost, .offer_save = true});
    return c.Reply(std::format("ok: Inn cost={}", cost));
}

bool CmdEnterEnding(const CmdContext& c) {
    EnterEndingCredits(c.host, c.services);
    return c.Reply("ok: EndingCredits");
}

bool CmdEnterShisu(const CmdContext& c) {
    // Seed Shisu cooking ingredients when absent so live soak and replay routes can cook immediately.
    constexpr std::array<u16, 4u> kShisuItems{
        story::kStoryItem.mackerel,
        story::kStoryItem.shaly_seed,
        story::kStoryItem.vinegar,
        story::kStoryItem.horseradish,
    };
    for (const u16 item_id : kShisuItems) {
        const ::core::StrID key(std::format("item.{}.{}", story::kStoryItem.cat_item, item_id));
        if (party::StackCount(c.host.Inventory(), key) <= 0) {
            (void)party::AddStack(c.host.Inventory(), key, 1);
        }
    }
    return c.Reply(c.host.PushScene(kShisuSceneId) ? "ok: Shisu" : "err: shisu scene unavailable");
}

bool CmdDifficulty(const CmdContext& c) {
    StrView r = c.rest;
    const StrView mode = NextToken(r);
    auto& s = c.host.ScalingState();
    if (mode == "off" || mode == "classic") {
        s.active_curve = sim::scaling::ScaleCurve::Off;
    } else if (mode == "balanced") {
        s.active_curve = sim::scaling::ScaleCurve::Balanced;
    } else if (mode == "dynamic") {
        s.active_curve = sim::scaling::ScaleCurve::Dynamic;
    } else if (mode == "challenge") {
        s.active_curve = sim::scaling::ScaleCurve::Challenge;
    } else if (mode == "overdrive") {
        s.active_curve = sim::scaling::ScaleCurve::Overdrive;
    } else {
        return false;
    }
    return c.Reply("ok: difficulty=" + Str{ScaleCurveLabel(s.active_curve)});
}

bool CmdDragonTier(const CmdContext& c) {
    StrView r = c.rest;
    const auto parsed = ParseU32(NextToken(r));
    if (!parsed.has_value() || *parsed > static_cast<u32>(sim::scaling::kWorldTierMax)) return false;
    c.host.ScalingState().dragon_tier = static_cast<i32>(*parsed);
    return c.Reply("ok: dragon_tier=" + std::to_string(c.host.ScalingState().dragon_tier));
}

bool CmdEnhancedPct(const CmdContext& c) {
    StrView r = c.rest;
    const auto pct = ParseU32(NextToken(r));
    if (!pct.has_value()) return false;
    auto& enh = c.host.EnhancedSettings();
    if (c.verb == "encounter_rate") {
        enh.encounter_rate_pct = static_cast<i32>(*pct);
    } else if (c.verb == "exp_mult") {
        enh.exp_mult_pct = static_cast<i32>(*pct);
    } else {
        enh.currency_mult_pct = static_cast<i32>(*pct);
    }
    enh.Clamp();
    return c.Reply(std::format("ok: {}={}", c.verb, *pct));
}

bool CmdEnhancedFlag(const CmdContext& c) {
    StrView r = c.rest;
    bool flag = false;
    if (!ParseBoolToken(NextToken(r), flag)) return false;
    auto& enh = c.host.EnhancedSettings();
    if (c.verb == "auto_battle") enh.auto_battle = flag;
    if (c.verb == "autosave") enh.auto_save_enabled = flag;
    if (c.verb == "boss_hp_bar") enh.show_boss_hp_bar = flag;
    if (c.verb == "diorama") enh.diorama_details = flag;
    if (c.verb == "reduced_motion") enh.reduced_motion = flag;
    if (c.verb == "flash_reduction") enh.flash_reduction = flag;
    if (c.verb == "vanilla") c.host.ApplyEnhancedVanillaCaps(flag);
    return c.Reply(std::format("ok: {}={}", c.verb, flag ? "on" : "off"));
}

bool CmdSave(const CmdContext& c) {
    StrView r = c.rest;
    const u32 slot = ParseU32(NextToken(r)).value_or(1u);
    return c.Reply(c.host.SaveToSlot(slot) ? "Recorded your adventure." : "err: invalid save slot");
}

bool CmdLoad(const CmdContext& c) {
    StrView r = c.rest;
    const u32 slot = ParseU32(NextToken(r)).value_or(1u);
    return c.Reply(c.host.LoadFromSlot(slot) ? std::format("ok: loaded slot {}", slot) : "err: empty save slot");
}

bool CmdPartyLimit(const CmdContext& c) {
    StrView r = c.rest;
    const auto n = ParseU32(NextToken(r));
    if (!n.has_value()) return false;
    c.host.SetPartyLimit(*n);
    return c.Reply(std::format("ok: party_limit={}", *n));
}

bool CmdPartySwap(const CmdContext& c) {
    StrView r = c.rest;
    const auto a = ParseU32(NextToken(r));
    const auto b = ParseU32(NextToken(r));
    if (!a.has_value() || !b.has_value() || !c.host.SwapPartyMember(*a, *b)) {
        return c.Reply("refused: invalid party_swap indices");
    }
    return c.Reply(std::format("ok: party_swap {} {}", *a, *b));
}

struct DevCommandEntry {
    StrView verb;
    bool (*fn)(const CmdContext&);
};

constexpr std::array<DevCommandEntry, 38> kDevCommands{{
    {"help", &CmdHelp},
    {"trace", &CmdTrace},
    {"status", &CmdStatus},
    {"warp", &CmdWarp},
    {"precision", &CmdPrecision},
    {"dev_room", &CmdDevRoom},
    {"exit_dev_room", &CmdExitDevRoom},
    {"devroom", &CmdDevRoomAlias},
    {"area_script", &CmdAreaScript},
    {"difficulty", &CmdDifficulty},
    {"dragon_tier", &CmdDragonTier},
    {"encounter_rate", &CmdEnhancedPct},
    {"exp_mult", &CmdEnhancedPct},
    {"currency_mult", &CmdEnhancedPct},
    {"zenny_mult", &CmdEnhancedPct},
    {"auto_battle", &CmdEnhancedFlag},
    {"autosave", &CmdEnhancedFlag},
    {"boss_hp_bar", &CmdEnhancedFlag},
    {"vanilla", &CmdEnhancedFlag},
    {"diorama", &CmdEnhancedFlag},
    {"reduced_motion", &CmdEnhancedFlag},
    {"flash_reduction", &CmdEnhancedFlag},
    {"party_limit", &CmdPartyLimit},
    {"party_swap", &CmdPartySwap},
    {"sort_inventory",
     [](const CmdContext& c) {
         extras::SortInventory(c.host.Inventory());
         return c.Reply("ok: inventory sorted");
     }},
    {"quick_save",
     [](const CmdContext& c) { return c.Reply(c.host.QuickSave() ? "ok: quick_saved" : "refused: quick_save"); }},
    {"quick_load",
     [](const CmdContext& c) { return c.Reply(c.host.QuickLoad() ? "ok: quick_loaded" : "refused: quick_load"); }},
    {"achievements",
     [](const CmdContext& c) {
         return c.Reply(std::format("achievements: {}/{}", c.host.Achievements().UnlockedCount(),
                                    c.host.Achievements().TotalCount()));
     }},
    {"save", &CmdSave},
    {"load", &CmdLoad},
    {"open_menu",
     [](const CmdContext& c) {
         c.host.EnterMenu(menu::CampMenuTab::Item, true);
         return c.Reply("ok: Menu");
     }},
    {"open_dialogue", &CmdOpenDialogue},
    {"enter_battle", &CmdEnterBattle},
    {"spell_sandbox", &CmdSpellSandbox},
    {"enter_shop", &CmdEnterShop},
    {"enter_inn", &CmdEnterInn},
    {"enter_ending", &CmdEnterEnding},
    {"enter_shisu", &CmdEnterShisu},
}};

} // namespace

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
        const std::vector<byte> world_bytes = save::SerializeWorldSnapshot(CaptureSnapshot());
        const OracleCheckpointData checkpoint{
            .tick = m_tick_count,
            .clock_mode = m_game_clock.Mode(),
            .game_rand = m_game_rand.SaveState(),
            .battle_rng = m_battle_rng.SaveState(),
            .state_crc = ::core::Fnv1a64(ByteSpan{world_bytes.data(), world_bytes.size()}),
            .pcm_crc = 0u,
            .pcm_samples = 0u,
            .card_crc = HashMemCards(Span<const std::vector<byte>>{m_memcards.data(), m_memcards.size()}),
        };
        json = BuildOracleJson(m_roster, m_inventory, m_flags, m_active_scenario_id, m_scenario_state.step,
                               ActivePartyPresetId(), std::get_if<FieldScene>(&m_scene),
                               std::get_if<BattleScene>(&m_scene), checkpoint);
    } else if (domain_name == "trace") {
        const auto refs = bof3::AllSourceRefs();
        json = std::format(R"({{"count":{},"sample_first":"{}","sample_last":"{}"}})", refs.size(),
                           refs.empty() ? StrView{} : refs.front().id, refs.empty() ? StrView{} : refs.back().id);
    } else {
        return false;
    }
    return WriteBufferReply(json, out_json, capacity, out_size);
}

bool SceneHost::ExecDevCommand(StrView command_line, char* out_reply, usize capacity, usize* out_size) {
    StrView rest = command_line;
    const StrView verb = NextToken(rest);
    if (verb.empty()) return false;

    const CmdContext ctx{*this, &m_area_cache, m_services, verb, rest, out_reply, capacity, out_size};
    for (const auto& cmd : kDevCommands) {
        if (cmd.verb == verb) return cmd.fn(ctx);
    }
    if (verb == "enter_world_map") {
        const u16 warea = static_cast<u16>(ParseU32(NextToken(rest)).value_or(16u));
        return ctx.Reply(EnterWorldMap(warea, nullptr, nullptr) ? "ok: WorldMap" : "err: world map unavailable");
    }
    if (verb == "enter_fishing") {
        const u32 spot = ParseU32(NextToken(rest)).value_or(0u);
        return ctx.Reply(EnterFishing(spot) ? "ok: Fishing" : "err: fishing spot unavailable");
    }
    if (verb == "enter_fairy_village") {
        const u32 zone = ParseU32(NextToken(rest)).value_or(0u);
        EnterFairyVillage(static_cast<field::CommuZone>(zone % field::kCommuOverlayCount));
        return ctx.Reply("ok: FairyVillage");
    }
    if (m_story_audio->luau_host) {
        while (!rest.empty() && ::core::IsAsciiSpace(rest.front())) rest.remove_prefix(1u);
        const auto mod_result = m_story_audio->luau_host->ExecuteCommand(verb, rest);
        if (mod_result) return ctx.Reply(*mod_result);
    }
    return false;
}

} // namespace bof3::scene
