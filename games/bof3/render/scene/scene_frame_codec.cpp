#include "scene_frame_codec.hpp"

#include <bof3/assets/schema/serde.hpp>

#include "host_internal.hpp"

#include <algorithm>
#include <format>
#include <utility>

namespace bof3::scene {
namespace {

using bof3::serde::BinaryReader;
using bof3::serde::BinaryWriter;

constexpr u32 kMaxFrameStringBytes = 4096u;
constexpr u32 kMaxFrameDynamicListCount = 65536u;
constexpr u8 kFieldFrameVersion = 1u;
constexpr u8 kBattleFrameVersion = 3u;
constexpr u8 kBattleFrameV2Version = 2u;
constexpr u8 kBattleFrameLegacyVersion = 1u;
constexpr u8 kBattleFlagExecEffects = 1u << 0u;
constexpr u8 kBattleFlagRoundInit = 1u << 1u;
constexpr u8 kBattleFlagAutoBattle = 1u << 2u;
constexpr u8 kBattleFlagTargetAllies = 1u << 3u;
constexpr u8 kNpcFlagFacingLeft = 1u << 0u;
constexpr u8 kNpcFlagReverse = 1u << 1u;
constexpr u8 kNpcFlagScriptActive = 1u << 2u;
constexpr u8 kNpcFlagScriptEnded = 1u << 3u;
constexpr u8 kActorFlagGuarding = 1u << 0u;
constexpr u8 kActorFlagObserving = 1u << 1u;
constexpr u8 kActorFlagDragonActive = 1u << 2u;
constexpr u8 kActorFlagDragonBerserk = 1u << 3u;

[[nodiscard]] bool WriteBoundedCount(BinaryWriter& w, usize count) {
    if (count > kMaxFrameDynamicListCount) return false;
    w.Scalar(static_cast<u32>(count));
    return true;
}

[[nodiscard]] bool ReadBoundedCount(BinaryReader& r, usize min_elem_bytes, u32& out_count) noexcept {
    u32 count = 0u;
    if (!r.Scalar(count) || count > kMaxFrameDynamicListCount) return false;
    const usize rem = r.in.size() - r.pos;
    if (min_elem_bytes > 0u && static_cast<u64>(count) * static_cast<u64>(min_elem_bytes) > rem) return false;
    out_count = count;
    return true;
}

template <std::unsigned_integral T> [[nodiscard]] bool WriteIntegralList(BinaryWriter& w, Span<const T> items) {
    if (!WriteBoundedCount(w, items.size())) return false;
    for (const T value : items) w.Scalar(value);
    return true;
}

template <std::unsigned_integral T> [[nodiscard]] bool ReadIntegralList(BinaryReader& r, std::vector<T>& out) {
    u32 count = 0u;
    if (!ReadBoundedCount(r, sizeof(T), count)) return false;
    out.resize(count);
    for (u32 i = 0u; i < count; ++i) {
        if (!r.Scalar(out[i])) return false;
    }
    return true;
}

void WriteLoot(BinaryWriter& w, const Loot& l) {
    w.Scalar(l.id);
    w.Scalar(l.category);
    w.Scalar(l.rate);
    w.Scalar(l.flags);
}

[[nodiscard]] bool ReadLoot(BinaryReader& r, Loot& l) noexcept {
    return r.Scalar(l.id) && r.Scalar(l.category) && r.Scalar(l.rate) && r.Scalar(l.flags);
}

[[nodiscard]] bool WriteEnemyDef(BinaryWriter& w, const Enemy& e) {
    if (e.name.size() > kMaxFrameStringBytes) return false;
    w.String(e.name);
    w.Scalar(e.id);
    w.Scalar(e.hp);
    w.Scalar(e.pwr);
    w.Scalar(e.def);
    w.Scalar(e.agl);
    w.Scalar(e.xp);
    w.Scalar(e.money);
    w.Scalar(e.level);
    w.Scalar(e.ap);
    w.Scalar(e.intellect);
    w.Scalar(static_cast<u8>(e.boss ? 1u : 0u));
    w.Scalar(e.special_id);
    w.Scalar(e.sprite_id);
    w.Scalar(e.action_flags);
    WriteLoot(w, e.drop);
    WriteLoot(w, e.steal);
    return WriteIntegralList<u32>(w, e.skills) && WriteIntegralList<u8>(w, e.resistances);
}

[[nodiscard]] bool ReadEnemyDef(BinaryReader& r, Enemy& e) {
    u8 boss = 0u;
    if (!r.String(e.name, kMaxFrameStringBytes) || !r.Scalar(e.id) || !r.Scalar(e.hp) || !r.Scalar(e.pwr) ||
        !r.Scalar(e.def) || !r.Scalar(e.agl) || !r.Scalar(e.xp) || !r.Scalar(e.money) || !r.Scalar(e.level) ||
        !r.Scalar(e.ap) || !r.Scalar(e.intellect) || !r.Scalar(boss) || !r.Scalar(e.special_id) ||
        !r.Scalar(e.sprite_id) || !r.Scalar(e.action_flags)) {
        return false;
    }
    e.boss = (boss != 0u);
    return ReadLoot(r, e.drop) && ReadLoot(r, e.steal) && ReadIntegralList<u32>(r, e.skills) &&
           ReadIntegralList<u8>(r, e.resistances);
}

struct EnemyRuntimeRecord {
    i64 hp = 0;
    i64 ap = 0;
    i64 max_hp = 1;
    i64 max_ap = 0;
    i64 pwr = 0;
    i64 def = 0;
    i64 agl = 0;
    i64 intel = 0;
    i64 level = 1;
    u32 ailments = 0u;
    std::array<u8, StatusAilments::kSlotCount> ailment_turns{};
    u8 flags = 0u;
    u8 death_ticks = 0u;
};

void WriteBattleEnemyRuntime(BinaryWriter& w, const BattleScene& battle, usize index) {
    const auto* actor = index < battle.enemies.size() ? battle.roster.Find(battle.enemies[index]) : nullptr;
    const std::array<u8, StatusAilments::kSlotCount> zero_turns{};
    u8 flags = 0u;
    if (actor != nullptr && actor->combatant.guarding) flags |= kActorFlagGuarding;
    if (actor != nullptr && actor->combatant.observing) flags |= kActorFlagObserving;
    w.Scalar(actor != nullptr ? actor->vitals.hp : i64{0});
    w.Scalar(actor != nullptr ? actor->vitals.ap : i64{0});
    w.Scalar(actor != nullptr ? actor->stats.max_hp : i64{1});
    w.Scalar(actor != nullptr ? actor->stats.max_ap : i64{0});
    w.Scalar(actor != nullptr ? actor->stats.power : i64{0});
    w.Scalar(actor != nullptr ? actor->stats.defense : i64{0});
    w.Scalar(actor != nullptr ? actor->stats.agility : i64{0});
    w.Scalar(actor != nullptr ? actor->stats.intelligence : i64{0});
    w.Scalar(actor != nullptr ? actor->stats.level : i64{1});
    w.Scalar(actor != nullptr ? actor->ailments.mask : u32{0u});
    for (const u8 t : (actor != nullptr ? actor->ailments.turns : zero_turns)) w.Scalar(t);
    w.Scalar(flags);
    w.Scalar(index < battle.enemy_death_ticks.size() ? battle.enemy_death_ticks[index] : u8{0u});
}

[[nodiscard]] bool ReadBattleEnemyRuntime(BinaryReader& r, u8 frame_version, EnemyRuntimeRecord& rec) noexcept {
    if (!r.Scalar(rec.hp) || !r.Scalar(rec.ap) || !r.Scalar(rec.max_hp) || !r.Scalar(rec.max_ap) ||
        !r.Scalar(rec.pwr) || !r.Scalar(rec.def) || !r.Scalar(rec.agl) || !r.Scalar(rec.intel) ||
        !r.Scalar(rec.level) || !r.Scalar(rec.ailments)) {
        return false;
    }
    rec.ailment_turns.fill(0u);
    if (frame_version >= kBattleFrameV2Version) {
        for (u8& t : rec.ailment_turns) {
            if (!r.Scalar(t)) return false;
        }
    }
    return r.Scalar(rec.flags) && r.Scalar(rec.death_ticks);
}

struct AllyRuntimeRecord {
    i64 hp = 0;
    i64 ap = 0;
    u32 ailments = 0u;
    std::array<u8, StatusAilments::kSlotCount> ailment_turns{};
    u32 cond_mask = 0u;
    u8 flags = 0u;
    u16 dragon_form = 0u;
    u16 dragon_ap_per_turn = 0u;
    sim::scaling::DragonApTurnState dragon_ap_turn{};
};

void WriteBattleAllyRuntime(BinaryWriter& w, const BattleScene& battle, usize index) {
    const auto* actor = index < battle.allies.size() ? battle.roster.Find(battle.allies[index]) : nullptr;
    const std::array<u8, StatusAilments::kSlotCount> zero_turns{};
    u8 flags = 0u;
    if (actor != nullptr && actor->combatant.guarding) flags |= kActorFlagGuarding;
    if (actor != nullptr && actor->combatant.observing) flags |= kActorFlagObserving;
    if (actor != nullptr && actor->active_dragon.active) flags |= kActorFlagDragonActive;
    if (actor != nullptr && actor->active_dragon.berserk) flags |= kActorFlagDragonBerserk;
    w.Scalar(actor != nullptr ? actor->vitals.hp : i64{0});
    w.Scalar(actor != nullptr ? actor->vitals.ap : i64{0});
    w.Scalar(actor != nullptr ? actor->ailments.mask : u32{0u});
    for (const u8 t : (actor != nullptr ? actor->ailments.turns : zero_turns)) w.Scalar(t);
    w.Scalar(actor != nullptr ? actor->condition.status_mask : u32{0u});
    w.Scalar(flags);
    w.Scalar(actor != nullptr ? static_cast<u16>(actor->active_dragon.form) : u16{0u});
    w.Scalar(actor != nullptr ? static_cast<u16>(actor->active_dragon.ap_per_turn) : u16{0u});
    const sim::scaling::DragonApTurnState ts =
        index < battle.dragon_ap_turns.size() ? battle.dragon_ap_turns[index] : sim::scaling::DragonApTurnState{};
    w.Scalar(static_cast<u8>(ts.phase));
    w.Scalar(ts.round);
    w.Scalar(ts.deferred_regen);
    w.Scalar(ts.last_upkeep_cost);
}

[[nodiscard]] bool ReadBattleAllyRuntime(BinaryReader& r, u8 frame_version, AllyRuntimeRecord& rec) noexcept {
    if (!r.Scalar(rec.hp) || !r.Scalar(rec.ap) || !r.Scalar(rec.ailments)) return false;
    rec.ailment_turns.fill(0u);
    if (frame_version >= kBattleFrameV2Version) {
        for (u8& t : rec.ailment_turns) {
            if (!r.Scalar(t)) return false;
        }
    }
    if (!r.Scalar(rec.cond_mask) || !r.Scalar(rec.flags) || !r.Scalar(rec.dragon_form) ||
        !r.Scalar(rec.dragon_ap_per_turn)) {
        return false;
    }
    rec.dragon_ap_turn = {};
    if (frame_version >= kBattleFrameVersion) {
        u8 phase = 0u;
        if (!r.Scalar(phase) || phase > static_cast<u8>(sim::scaling::DragonApTurnPhase::FormReverted)) return false;
        rec.dragon_ap_turn.phase = static_cast<sim::scaling::DragonApTurnPhase>(phase);
        if (!r.Scalar(rec.dragon_ap_turn.round) || !r.Scalar(rec.dragon_ap_turn.deferred_regen) ||
            !r.Scalar(rec.dragon_ap_turn.last_upkeep_cost)) {
            return false;
        }
    }
    return true;
}

struct CommittedCommandRecord {
    u32 ally_idx = 0u;
    u8 kind = 0u;
    u32 action_id = 0u;
    u8 target_is_ally = 0u;
    u32 target_idx = 0u;
    u8 target_all = 0u;
};

[[nodiscard]] bool WriteCommittedCommands(BinaryWriter& w, const BattleScene& battle) {
    if (!WriteBoundedCount(w, battle.committed.size())) return false;
    for (const auto& [actor_id, choice] : battle.committed) {
        u32 ally_idx = 0u;
        for (usize a = 0u; a < battle.allies.size(); ++a) {
            if (battle.allies[a] == actor_id) {
                ally_idx = static_cast<u32>(a);
                break;
            }
        }
        u8 target_is_ally = 0u;
        u32 target_idx = 0u;
        for (usize a = 0u; a < battle.allies.size(); ++a) {
            if (battle.allies[a] == choice.target) {
                target_is_ally = 1u;
                target_idx = static_cast<u32>(a);
                break;
            }
        }
        if (target_is_ally == 0u) {
            for (usize e = 0u; e < battle.enemies.size(); ++e) {
                if (battle.enemies[e] == choice.target) {
                    target_idx = static_cast<u32>(e);
                    break;
                }
            }
        }
        w.Scalar(ally_idx);
        w.Scalar(static_cast<u8>(choice.kind));
        w.Scalar(choice.action_id);
        w.Scalar(target_is_ally);
        w.Scalar(target_idx);
        w.Scalar(static_cast<u8>(choice.target_all ? 1u : 0u));
    }
    return true;
}

[[nodiscard]] bool ReadCommittedCommands(BinaryReader& r, std::vector<CommittedCommandRecord>& out) {
    constexpr usize kMinCommandBytes = sizeof(u32) * 3u + sizeof(u8) * 3u;
    u32 count = 0u;
    if (!ReadBoundedCount(r, kMinCommandBytes, count)) return false;
    out.resize(count);
    for (auto& c : out) {
        if (!r.Scalar(c.ally_idx) || !r.Scalar(c.kind) || !r.Scalar(c.action_id) || !r.Scalar(c.target_is_ally) ||
            !r.Scalar(c.target_idx) || !r.Scalar(c.target_all)) {
            return false;
        }
    }
    return true;
}

struct NpcFrameRecord {
    u32 placement_id = 0u;
    u32 placement_index = NpcRuntimeState::kInvalidPlacementIndex;
    Vec2 pos{0.0f, 0.0f};
    u32 waypoint_index = 0u;
    f32 pause_timer = 0.0f;
    u8 flags = 0u;
    u16 script_pc = 0u;
    u8 script_dir = 0u;
};

struct DecodedFieldFrame {
    u16 area_id = 0u;
    Str area_slug{};
    f64 lx = 0.0;
    f64 ly = 0.0;
    f64 lz = 0.0;
    u8 facing = 0u;
    f64 yaw_rad = 0.0;
    f64 pitch_rad = 0.0;
    u32 music_track = 0u;
    u32 enc_rate = 0u;
    std::vector<NpcFrameRecord> npcs{};
};

[[nodiscard]] bool DecodeFieldStatePayload(ByteSpan payload, DecodedFieldFrame& out) {
    BinaryReader r{payload};
    u8 ver = 0u;
    if (!r.Scalar(ver) || ver != kFieldFrameVersion || !r.Scalar(out.area_id) ||
        !r.String(out.area_slug, kMaxFrameStringBytes) || !r.Scalar(out.lx) || !r.Scalar(out.ly) || !r.Scalar(out.lz) ||
        !r.Scalar(out.facing) || !r.Scalar(out.yaw_rad) || !r.Scalar(out.pitch_rad) || !r.Scalar(out.music_track) ||
        !r.Scalar(out.enc_rate)) {
        return false;
    }
    constexpr usize kMinNpcBytes = sizeof(u32) * 3u + sizeof(f32) * 3u + sizeof(u8) * 2u + sizeof(u16);
    u32 npc_count = 0u;
    if (!ReadBoundedCount(r, kMinNpcBytes, npc_count)) return false;
    out.npcs.resize(npc_count);
    for (auto& n : out.npcs) {
        if (!r.Scalar(n.placement_id) || !r.Scalar(n.placement_index) || !r.Scalar(n.pos.x) || !r.Scalar(n.pos.y) ||
            !r.Scalar(n.waypoint_index) || !r.Scalar(n.pause_timer) || !r.Scalar(n.flags) || !r.Scalar(n.script_pc) ||
            !r.Scalar(n.script_dir)) {
            return false;
        }
    }
    return r.ok && r.pos == r.in.size();
}

void ApplyNpcRecordToState(const NpcFrameRecord& r, NpcRuntimeState& st) noexcept {
    st.position = r.pos;
    st.prev_position = r.pos;
    st.waypoint_index = r.waypoint_index;
    st.pause_timer = r.pause_timer;
    st.facing_left = (r.flags & kNpcFlagFacingLeft) != 0u;
    st.reverse = (r.flags & kNpcFlagReverse) != 0u;
    st.script_state.pc = r.script_pc;
    st.script_state.direction = r.script_dir;
    st.script_state.script_active = (r.flags & kNpcFlagScriptActive) != 0u;
    st.script_state.ended = (r.flags & kNpcFlagScriptEnded) != 0u;
}

struct BattleHeaderRecord {
    u8 frame_version = kBattleFrameVersion;
    u16 encounter_id = 0u;
    bool scripted = false;
    u8 escape_attempts = 0u;
    BattlePhase phase = BattlePhase::Command;
    battle::RoundPhase round_phase = battle::RoundPhase::CommandSelect;
    u32 round_number = 0u;
    u32 anim_tick = 0u;
    u32 action_ticks = 0u;
    u32 execute_elapsed_ticks = 0u;
    u8 flags = 0u;
    u32 active_actor_index = 0u;
    battle::FormationId formation = battle::FormationId::Normal;
    u8 victory_step = 0u;
    i64 victory_xp = 0;
    i64 victory_zenny = 0;
};

struct DecodedBattleFrame {
    BattleHeaderRecord header{};
    std::vector<Enemy> enemy_defs{};
    std::vector<EnemyRuntimeRecord> enemy_recs{};
    std::vector<AllyRuntimeRecord> ally_recs{};
    std::vector<CommittedCommandRecord> committed_recs{};
};

[[nodiscard]] bool DecodeBattleStatePayload(ByteSpan payload, DecodedBattleFrame& out) {
    BinaryReader r{payload};
    auto& h = out.header;
    u8 scr = 0u;
    u8 ph = 0u;
    u8 rph = 0u;
    u8 form = 0u;
    u8 rpri = 0u;
    u8 rtgt = 0u;
    if (!r.Scalar(h.frame_version) ||
        (h.frame_version != kBattleFrameVersion && h.frame_version != kBattleFrameV2Version &&
         h.frame_version != kBattleFrameLegacyVersion) ||
        !r.Scalar(h.encounter_id) || !r.Scalar(scr) || !r.Scalar(h.escape_attempts) || !r.Scalar(ph) ||
        !r.Scalar(rph) || !r.Scalar(h.round_number) || !r.Scalar(h.anim_tick) || !r.Scalar(h.action_ticks) ||
        !r.Scalar(h.execute_elapsed_ticks) || !r.Scalar(h.flags) || !r.Scalar(h.active_actor_index) ||
        !r.Scalar(form) || !r.Scalar(rpri) || !r.Scalar(rtgt) || !r.Scalar(h.victory_step) || !r.Scalar(h.victory_xp) ||
        !r.Scalar(h.victory_zenny)) {
        return false;
    }
    h.scripted = (scr != 0u);
    h.phase = static_cast<BattlePhase>(ph);
    h.round_phase = static_cast<battle::RoundPhase>(rph);
    h.formation = static_cast<battle::FormationId>(form);

    constexpr usize kMinEnemyBytes = sizeof(u32) + sizeof(i64) * 9u + sizeof(u32) + sizeof(u8) * 2u;
    u32 enemy_count = 0u;
    if (!ReadBoundedCount(r, kMinEnemyBytes, enemy_count)) return false;
    out.enemy_defs.resize(enemy_count);
    out.enemy_recs.resize(enemy_count);
    for (u32 i = 0u; i < enemy_count; ++i) {
        if (!ReadEnemyDef(r, out.enemy_defs[i]) || !ReadBattleEnemyRuntime(r, h.frame_version, out.enemy_recs[i])) {
            return false;
        }
    }

    constexpr usize kMinAllyBytes = sizeof(i64) * 2u + sizeof(u32) * 2u + sizeof(u8) + sizeof(u16) * 2u;
    u32 ally_count = 0u;
    if (!ReadBoundedCount(r, kMinAllyBytes, ally_count)) return false;
    out.ally_recs.resize(ally_count);
    for (u32 i = 0u; i < ally_count; ++i) {
        if (!ReadBattleAllyRuntime(r, h.frame_version, out.ally_recs[i])) return false;
    }
    if (!ReadCommittedCommands(r, out.committed_recs)) return false;
    return r.ok && r.pos == r.in.size();
}

void ApplyRestoredBattleActors(BattleScene& battle, Span<const EnemyRuntimeRecord> enemy_recs,
                               Span<const AllyRuntimeRecord> ally_recs,
                               Span<const CommittedCommandRecord> committed_recs) {
    battle.enemy_death_ticks.resize(battle.enemies.size(), 0u);
    for (usize i = 0u; i < battle.enemies.size() && i < enemy_recs.size(); ++i) {
        const auto& rec = enemy_recs[i];
        battle.enemy_death_ticks[i] = rec.death_ticks;
        if (auto* actor = battle.roster.Find(battle.enemies[i])) {
            actor->vitals.hp = rec.hp;
            actor->vitals.ap = rec.ap;
            actor->stats.max_hp = actor->base.max_hp = rec.max_hp;
            actor->stats.max_ap = actor->base.max_ap = rec.max_ap;
            actor->stats.power = actor->base.power = rec.pwr;
            actor->stats.defense = actor->base.defense = rec.def;
            actor->stats.agility = actor->base.agility = rec.agl;
            actor->stats.intelligence = actor->base.intelligence = rec.intel;
            actor->stats.level = actor->base.level = rec.level;
            actor->ailments.mask = rec.ailments;
            actor->ailments.turns = rec.ailment_turns;
            actor->combatant.guarding = (rec.flags & kActorFlagGuarding) != 0u;
            actor->combatant.observing = (rec.flags & kActorFlagObserving) != 0u;
            actor->dirty_stats = false;
        }
    }
    battle.dragon_ap_turns.assign(battle.allies.size(), sim::scaling::DragonApTurnState{});
    for (usize i = 0u; i < battle.allies.size() && i < ally_recs.size(); ++i) {
        const auto& rec = ally_recs[i];
        battle.dragon_ap_turns[i] = rec.dragon_ap_turn;
        if (auto* actor = battle.roster.Find(battle.allies[i])) {
            actor->vitals.hp = rec.hp;
            actor->vitals.ap = rec.ap;
            actor->ailments.mask = rec.ailments;
            actor->ailments.turns = rec.ailment_turns;
            actor->condition.status_mask = rec.cond_mask;
            actor->combatant.guarding = (rec.flags & kActorFlagGuarding) != 0u;
            actor->combatant.observing = (rec.flags & kActorFlagObserving) != 0u;
            actor->active_dragon.active = (rec.flags & kActorFlagDragonActive) != 0u;
            actor->active_dragon.berserk = (rec.flags & kActorFlagDragonBerserk) != 0u;
            actor->active_dragon.form = static_cast<decltype(actor->active_dragon.form)>(rec.dragon_form);
            actor->active_dragon.ap_per_turn = rec.dragon_ap_per_turn;
        }
    }
    battle.committed.clear();
    for (const auto& cmd : committed_recs) {
        if (cmd.ally_idx >= battle.allies.size()) continue;
        BattlerId target = kInvalidBattlerId;
        if (cmd.target_is_ally != 0u && cmd.target_idx < battle.allies.size()) {
            target = battle.allies[cmd.target_idx];
        } else if (cmd.target_is_ally == 0u && cmd.target_idx < battle.enemies.size()) {
            target = battle.enemies[cmd.target_idx];
        }
        battle.committed.emplace_back(battle.allies[cmd.ally_idx], CommandChoice{
                                                                       .kind = static_cast<ActionKind>(cmd.kind),
                                                                       .action_id = cmd.action_id,
                                                                       .target = target,
                                                                       .target_all = (cmd.target_all != 0u),
                                                                   });
    }
    RefreshEnemyTargetPool(battle);
}

} // namespace

bool ValidateExactVersionPayload(ByteSpan payload, usize extra_bytes) noexcept {
    BinaryReader r{payload};
    u8 ver = 0u;
    if (!r.Scalar(ver) || ver != kSimpleFrameVersion) return false;
    return (r.in.size() - r.pos) == extra_bytes;
}

bool SerializeFieldStatePayload(const FieldScene& field, std::vector<byte>& out) {
    if (field.area_slug.size() > kMaxFrameStringBytes) return false;
    BinaryWriter w{out};
    w.Scalar(kFieldFrameVersion);
    w.Scalar(field.area_id);
    w.String(field.area_slug);
    const DVec3 pos = field.controller.Leader().position_precise;
    w.Scalar(pos.x);
    w.Scalar(pos.y);
    w.Scalar(pos.z);
    w.Scalar(field.controller.Leader().facing);
    w.Scalar(field.controller.Camera().YawRadiansF64());
    w.Scalar(field.controller.Camera().PitchRadiansF64());
    w.Scalar(field.active_music_zone_track);
    w.Scalar(field.active_encounter_rate);
    if (!WriteBoundedCount(w, field.npc_states.size())) return false;
    for (const auto& st : field.npc_states) {
        u8 flags = 0u;
        if (st.facing_left) flags |= kNpcFlagFacingLeft;
        if (st.reverse) flags |= kNpcFlagReverse;
        if (st.script_state.script_active) flags |= kNpcFlagScriptActive;
        if (st.script_state.ended) flags |= kNpcFlagScriptEnded;
        w.Scalar(st.placement_id);
        w.Scalar(st.placement_index);
        w.Scalar(st.position.x);
        w.Scalar(st.position.y);
        w.Scalar(static_cast<u32>(st.waypoint_index));
        w.Scalar(st.pause_timer);
        w.Scalar(flags);
        w.Scalar(st.script_state.pc);
        w.Scalar(st.script_state.direction);
    }
    return true;
}

bool DeserializeFieldStatePayload(SceneHost& host, FieldScene& field, ByteSpan payload) {
    DecodedFieldFrame decoded{};
    if (!DecodeFieldStatePayload(payload, decoded)) return false;

    field.area_id = decoded.area_id;
    field.area_slug =
        decoded.area_slug.empty() ? std::format("area{:03d}", decoded.area_id) : std::move(decoded.area_slug);
    const Vec3 spawn_f32{static_cast<f32>(decoded.lx), static_cast<f32>(decoded.ly), static_cast<f32>(decoded.lz)};
    host.PrepareRestoredFieldScene(field, spawn_f32);
    field.controller.SetLeaderFacing(decoded.facing);
    field.controller.Camera().ResetPrecise(DVec3{decoded.lx, decoded.ly, decoded.lz}, decoded.yaw_rad,
                                           decoded.pitch_rad);
    field.active_music_zone_track = decoded.music_track;
    field.active_encounter_rate = decoded.enc_rate;
    for (const auto& r : decoded.npcs) {
        bool matched = false;
        for (auto& st : field.npc_states) {
            if (st.placement_id != r.placement_id) continue;
            ApplyNpcRecordToState(r, st);
            matched = true;
            break;
        }
        if (!matched) {
            NpcRuntimeState st{};
            st.placement_id = r.placement_id;
            st.placement_index = r.placement_index;
            st.script_state.actor_id = r.placement_id;
            ApplyNpcRecordToState(r, st);
            field.npc_states.push_back(st);
        }
    }
    return true;
}

bool SerializeBattleStatePayload(const BattleScene& battle, std::vector<byte>& out) {
    BinaryWriter w{out};
    u8 flags = 0u;
    if (battle.execute_effects_triggered) flags |= kBattleFlagExecEffects;
    if (battle.round_initialized) flags |= kBattleFlagRoundInit;
    if (battle.auto_battle) flags |= kBattleFlagAutoBattle;
    if (battle.targeting_allies) flags |= kBattleFlagTargetAllies;

    w.Scalar(kBattleFrameVersion);
    w.Scalar(battle.encounter_id);
    w.Scalar(static_cast<u8>(battle.scripted ? 1u : 0u));
    w.Scalar(battle.escape_attempts);
    w.Scalar(static_cast<u8>(battle.phase));
    w.Scalar(static_cast<u8>(battle.scheduler.Phase()));
    w.Scalar(battle.scheduler.RoundNumber());
    w.Scalar(battle.anim_tick);
    w.Scalar(battle.action_ticks);
    w.Scalar(battle.execute_elapsed_ticks);
    w.Scalar(flags);
    w.Scalar(static_cast<u32>(battle.active_actor_index));
    w.Scalar(static_cast<u8>(battle.formation));
    w.Scalar(static_cast<u8>(battle.ring.PrimarySlot()));
    w.Scalar(static_cast<u8>(battle.ring.TargetCursor()));
    w.Scalar(static_cast<u8>(battle.end_state.step));
    w.Scalar(battle.end_state.rewards.total_xp);
    w.Scalar(battle.end_state.rewards.total_zenny);

    if (!WriteBoundedCount(w, battle.enemy_defs.size())) return false;
    for (usize i = 0u; i < battle.enemy_defs.size(); ++i) {
        if (!WriteEnemyDef(w, battle.enemy_defs[i])) return false;
        WriteBattleEnemyRuntime(w, battle, i);
    }
    if (!WriteBoundedCount(w, battle.allies.size())) return false;
    for (usize i = 0u; i < battle.allies.size(); ++i) {
        WriteBattleAllyRuntime(w, battle, i);
    }
    return WriteCommittedCommands(w, battle);
}

bool DeserializeBattleStatePayload(SceneHost& host, BattleScene& battle, ByteSpan payload) {
    DecodedBattleFrame decoded{};
    if (!DecodeBattleStatePayload(payload, decoded)) return false;

    const auto& h = decoded.header;
    host.PopulateBattleSceneState(battle, h.encounter_id, decoded.enemy_defs, h.scripted);
    battle.escape_attempts = h.escape_attempts;
    battle.phase = h.phase;
    battle.scheduler.SetPhase(h.round_phase);
    battle.anim_tick = h.anim_tick;
    battle.action_ticks = h.action_ticks;
    battle.execute_elapsed_ticks = h.execute_elapsed_ticks;
    battle.execute_effects_triggered = (h.flags & kBattleFlagExecEffects) != 0u;
    battle.round_initialized = (h.flags & kBattleFlagRoundInit) != 0u;
    battle.auto_battle = (h.flags & kBattleFlagAutoBattle) != 0u;
    battle.targeting_allies = (h.flags & kBattleFlagTargetAllies) != 0u;
    battle.active_actor_index =
        battle.allies.empty() ? 0u : std::min<usize>(h.active_actor_index, battle.allies.size());
    battle.formation = h.formation;
    battle.end_state.step = static_cast<story::battle::VictoryStep>(h.victory_step);
    battle.end_state.rewards.total_xp = h.victory_xp;
    battle.end_state.rewards.total_zenny = h.victory_zenny;
    ApplyRestoredBattleActors(battle, decoded.enemy_recs, decoded.ally_recs, decoded.committed_recs);
    return true;
}

namespace internal {

Opt<bool> ValidateBuiltinSceneFramePayload(StrView scene_id, ByteSpan payload) {
    if (scene_id == kSceneIdField || scene_id == kSceneIdDevRoom) {
        DecodedFieldFrame decoded{};
        return DecodeFieldStatePayload(payload, decoded);
    }
    if (scene_id == kSceneIdBattle) {
        DecodedBattleFrame decoded{};
        return DecodeBattleStatePayload(payload, decoded);
    }
    if (scene_id == kSceneIdTitle || scene_id == kSceneIdInn || scene_id == kSceneIdShop ||
        scene_id == kSceneIdGameOver || scene_id == kSceneIdBattleVictory) {
        return ValidateExactVersionPayload(payload, 0u);
    }
    if (scene_id == kSceneIdCamp || scene_id == kSceneIdWorldMap) {
        return ValidateExactVersionPayload(payload, sizeof(u16));
    }
    if (scene_id == kSceneIdMenu) {
        return ValidateExactVersionPayload(payload, sizeof(u8) * 2u);
    }
    if (scene_id == kSceneIdFishing) {
        return ValidateExactVersionPayload(payload, sizeof(u32));
    }
    if (scene_id == kSceneIdFairyVillage) {
        return ValidateExactVersionPayload(payload, sizeof(u8) + sizeof(u32));
    }
    return std::nullopt;
}

} // namespace internal

} // namespace bof3::scene
