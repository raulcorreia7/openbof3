#include "builtin_scenes.hpp"

#include <engine/core/bytes.hpp>
#include <engine/core/checked.hpp>

#include "host_internal.hpp"

#include <algorithm>
#include <bit>
#include <cstring>
#include <format>
#include <utility>

namespace bof3::scene {
namespace {

constexpr u32 kMaxFrameStringBytes = 4096u;
constexpr u32 kMaxFrameDynamicListCount = 65536u;
constexpr u8 kFieldFrameVersion = 1u;
constexpr u8 kBattleFrameVersion = 3u;
constexpr u8 kBattleFrameV2Version = 2u;
constexpr u8 kBattleFrameLegacyVersion = 1u;
constexpr u8 kSimpleFrameVersion = 1u;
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

void AppendF32(std::vector<byte>& out, f32 value) {
    ::core::AppendLe(out, std::bit_cast<u32>(value));
}

void AppendF64(std::vector<byte>& out, f64 value) {
    ::core::AppendLe(out, std::bit_cast<u64>(value));
}

void AppendI32(std::vector<byte>& out, i32 value) {
    ::core::AppendLe(out, static_cast<u32>(value));
}

void AppendI64(std::vector<byte>& out, i64 value) {
    ::core::AppendLe(out, static_cast<u64>(value));
}

[[nodiscard]] bool AppendBoundedCount(std::vector<byte>& out, usize count) {
    if (count > kMaxFrameDynamicListCount) return false;
    ::core::AppendLe(out, static_cast<u32>(count));
    return true;
}

[[nodiscard]] bool ReadBoundedCount(::core::ByteReader& reader, usize min_elem_bytes, u32& out_count) noexcept {
    const auto count = reader.Le<u32>();
    if (!count || *count > kMaxFrameDynamicListCount) return false;
    if (min_elem_bytes > 0u && static_cast<u64>(*count) * static_cast<u64>(min_elem_bytes) > reader.Remaining()) {
        return false;
    }
    out_count = *count;
    return true;
}

template <std::unsigned_integral T> [[nodiscard]] bool AppendIntegralList(std::vector<byte>& out, Span<const T> items) {
    if (!AppendBoundedCount(out, items.size())) return false;
    for (const T value : items) ::core::AppendLe(out, value);
    return true;
}

template <std::unsigned_integral T>
[[nodiscard]] bool ReadIntegralList(::core::ByteReader& reader, std::vector<T>& out) {
    u32 count = 0u;
    if (!ReadBoundedCount(reader, sizeof(T), count)) return false;
    out.resize(count);
    for (u32 i = 0u; i < count; ++i) {
        const auto val = reader.Le<T>();
        if (!val) return false;
        out[i] = *val;
    }
    return true;
}

void AppendAilmentTurns(std::vector<byte>& out, const std::array<u8, StatusAilments::kSlotCount>& turns) {
    for (const u8 t : turns) ::core::AppendLe(out, t);
}

[[nodiscard]] bool ReadAilmentTurns(::core::ByteReader& reader,
                                    std::array<u8, StatusAilments::kSlotCount>& out) noexcept {
    for (u8& t : out) {
        const auto val = reader.Le<u8>();
        if (!val) return false;
        t = *val;
    }
    return true;
}

[[nodiscard]] bool AppendStr(std::vector<byte>& out, StrView text) {
    if (text.size() > kMaxFrameStringBytes) return false;
    const u32 len = static_cast<u32>(text.size());
    ::core::AppendLe(out, len);
    const usize offset = out.size();
    out.resize(offset + len);
    if (len > 0u) std::memcpy(out.data() + offset, text.data(), len);
    return true;
}

[[nodiscard]] bool ReadF32(::core::ByteReader& reader, f32& out) noexcept {
    const auto raw = reader.Le<u32>();
    if (!raw.has_value()) return false;
    out = std::bit_cast<f32>(*raw);
    return true;
}

[[nodiscard]] bool ReadF64(::core::ByteReader& reader, f64& out) noexcept {
    const auto raw = reader.Le<u64>();
    if (!raw.has_value()) return false;
    out = std::bit_cast<f64>(*raw);
    return true;
}

[[nodiscard]] bool ReadI32(::core::ByteReader& reader, i32& out) noexcept {
    const auto raw = reader.Le<u32>();
    if (!raw.has_value()) return false;
    out = static_cast<i32>(*raw);
    return true;
}

[[nodiscard]] bool ReadI64(::core::ByteReader& reader, i64& out) noexcept {
    const auto raw = reader.Le<u64>();
    if (!raw.has_value()) return false;
    out = static_cast<i64>(*raw);
    return true;
}

[[nodiscard]] bool ReadStr(::core::ByteReader& reader, Str& out) {
    const auto len = reader.Le<u32>();
    if (!len.has_value() || *len > kMaxFrameStringBytes) return false;
    const auto slice = reader.Take(*len);
    if (!slice.has_value()) return false;
    out.assign(reinterpret_cast<const char*>(slice->data()), slice->size());
    return true;
}

void AppendLoot(std::vector<byte>& out, const Loot& loot) {
    ::core::AppendLe(out, loot.id);
    ::core::AppendLe(out, loot.category);
    ::core::AppendLe(out, loot.rate);
    ::core::AppendLe(out, loot.flags);
}

[[nodiscard]] bool ReadLoot(::core::ByteReader& reader, Loot& out) noexcept {
    const auto id = reader.Le<u32>();
    const auto cat = reader.Le<u32>();
    const auto rate = reader.Le<u32>();
    const auto flags = reader.Le<u32>();
    if (!id || !cat || !rate || !flags) return false;
    out = Loot{.id = *id, .category = *cat, .rate = *rate, .flags = *flags};
    return true;
}

[[nodiscard]] bool AppendEnemyDef(std::vector<byte>& out, const Enemy& e) {
    if (!AppendStr(out, e.name)) return false;
    ::core::AppendLe(out, e.id);
    AppendI32(out, e.hp);
    AppendI32(out, e.pwr);
    AppendI32(out, e.def);
    AppendI32(out, e.agl);
    AppendI32(out, e.xp);
    AppendI32(out, e.money);
    ::core::AppendLe(out, e.level);
    ::core::AppendLe(out, e.ap);
    ::core::AppendLe(out, e.intellect);
    ::core::AppendLe(out, static_cast<u8>(e.boss ? 1u : 0u));
    ::core::AppendLe(out, e.special_id);
    ::core::AppendLe(out, e.sprite_id);
    ::core::AppendLe(out, e.action_flags);
    AppendLoot(out, e.drop);
    AppendLoot(out, e.steal);
    return AppendIntegralList<u32>(out, e.skills) && AppendIntegralList<u8>(out, e.resistances);
}

[[nodiscard]] bool ReadEnemyDef(::core::ByteReader& reader, Enemy& out) {
    if (!ReadStr(reader, out.name)) return false;
    const auto id = reader.Le<u32>();
    if (!id || !ReadI32(reader, out.hp) || !ReadI32(reader, out.pwr) || !ReadI32(reader, out.def) ||
        !ReadI32(reader, out.agl) || !ReadI32(reader, out.xp) || !ReadI32(reader, out.money)) {
        return false;
    }
    const auto level = reader.Le<u32>();
    const auto ap = reader.Le<u32>();
    const auto intel = reader.Le<u32>();
    const auto boss = reader.Le<u8>();
    const auto special_id = reader.Le<u32>();
    const auto sprite_id = reader.Le<u32>();
    const auto action_flags = reader.Le<u32>();
    if (!level || !ap || !intel || !boss || !special_id || !sprite_id || !action_flags) return false;
    out.id = *id;
    out.level = *level;
    out.ap = *ap;
    out.intellect = *intel;
    out.boss = (*boss != 0u);
    out.special_id = *special_id;
    out.sprite_id = *sprite_id;
    out.action_flags = *action_flags;
    return ReadLoot(reader, out.drop) && ReadLoot(reader, out.steal) && ReadIntegralList<u32>(reader, out.skills) &&
           ReadIntegralList<u8>(reader, out.resistances);
}

void AppendBattleEnemyRuntime(std::vector<byte>& out, const BattleScene& battle, usize index) {
    const auto* actor = index < battle.enemies.size() ? battle.roster.Find(battle.enemies[index]) : nullptr;
    const i64 hp = actor != nullptr ? actor->vitals.hp : 0;
    const i64 ap = actor != nullptr ? actor->vitals.ap : 0;
    const i64 max_hp = actor != nullptr ? actor->stats.max_hp : 1;
    const i64 max_ap = actor != nullptr ? actor->stats.max_ap : 0;
    const i64 pwr = actor != nullptr ? actor->stats.power : 0;
    const i64 def = actor != nullptr ? actor->stats.defense : 0;
    const i64 agl = actor != nullptr ? actor->stats.agility : 0;
    const i64 intel = actor != nullptr ? actor->stats.intelligence : 0;
    const i64 level = actor != nullptr ? actor->stats.level : 1;
    const u32 ailments = actor != nullptr ? actor->ailments.mask : 0u;
    const std::array<u8, StatusAilments::kSlotCount> zero_turns{};
    const auto& ailment_turns = actor != nullptr ? actor->ailments.turns : zero_turns;
    u8 flags = 0u;
    if (actor != nullptr && actor->combatant.guarding) flags |= kActorFlagGuarding;
    if (actor != nullptr && actor->combatant.observing) flags |= kActorFlagObserving;
    const u8 death_ticks = index < battle.enemy_death_ticks.size() ? battle.enemy_death_ticks[index] : 0u;
    AppendI64(out, hp);
    AppendI64(out, ap);
    AppendI64(out, max_hp);
    AppendI64(out, max_ap);
    AppendI64(out, pwr);
    AppendI64(out, def);
    AppendI64(out, agl);
    AppendI64(out, intel);
    AppendI64(out, level);
    ::core::AppendLe(out, ailments);
    AppendAilmentTurns(out, ailment_turns);
    ::core::AppendLe(out, flags);
    ::core::AppendLe(out, death_ticks);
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

[[nodiscard]] bool ReadBattleEnemyRuntime(::core::ByteReader& reader, u8 frame_version,
                                          EnemyRuntimeRecord& rec) noexcept {
    if (!ReadI64(reader, rec.hp) || !ReadI64(reader, rec.ap) || !ReadI64(reader, rec.max_hp) ||
        !ReadI64(reader, rec.max_ap) || !ReadI64(reader, rec.pwr) || !ReadI64(reader, rec.def) ||
        !ReadI64(reader, rec.agl) || !ReadI64(reader, rec.intel) || !ReadI64(reader, rec.level)) {
        return false;
    }
    const auto ail = reader.Le<u32>();
    if (!ail) return false;
    rec.ailments = *ail;
    rec.ailment_turns.fill(0u);
    if (frame_version >= kBattleFrameV2Version && !ReadAilmentTurns(reader, rec.ailment_turns)) return false;
    const auto flg = reader.Le<u8>();
    const auto dt = reader.Le<u8>();
    if (!flg || !dt) return false;
    rec.flags = *flg;
    rec.death_ticks = *dt;
    return true;
}

void AppendBattleAllyRuntime(std::vector<byte>& out, const BattleScene& battle, usize index) {
    const auto* actor = index < battle.allies.size() ? battle.roster.Find(battle.allies[index]) : nullptr;
    const std::array<u8, StatusAilments::kSlotCount> zero_turns{};
    AppendI64(out, actor != nullptr ? actor->vitals.hp : 0);
    AppendI64(out, actor != nullptr ? actor->vitals.ap : 0);
    ::core::AppendLe(out, actor != nullptr ? actor->ailments.mask : 0u);
    AppendAilmentTurns(out, actor != nullptr ? actor->ailments.turns : zero_turns);
    ::core::AppendLe(out, actor != nullptr ? actor->condition.status_mask : 0u);
    u8 flags = 0u;
    if (actor != nullptr && actor->combatant.guarding) flags |= kActorFlagGuarding;
    if (actor != nullptr && actor->combatant.observing) flags |= kActorFlagObserving;
    if (actor != nullptr && actor->active_dragon.active) flags |= kActorFlagDragonActive;
    if (actor != nullptr && actor->active_dragon.berserk) flags |= kActorFlagDragonBerserk;
    ::core::AppendLe(out, flags);
    ::core::AppendLe(out, actor != nullptr ? static_cast<u16>(actor->active_dragon.form) : u16{0u});
    ::core::AppendLe(out, actor != nullptr ? static_cast<u16>(actor->active_dragon.ap_per_turn) : u16{0u});
    const sim::scaling::DragonApTurnState turn_state =
        index < battle.dragon_ap_turns.size() ? battle.dragon_ap_turns[index] : sim::scaling::DragonApTurnState{};
    ::core::AppendLe(out, static_cast<u8>(turn_state.phase));
    AppendI32(out, turn_state.round);
    AppendI64(out, turn_state.deferred_regen);
    AppendI64(out, turn_state.last_upkeep_cost);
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

[[nodiscard]] bool ReadBattleAllyRuntime(::core::ByteReader& reader, u8 frame_version,
                                         AllyRuntimeRecord& rec) noexcept {
    if (!ReadI64(reader, rec.hp) || !ReadI64(reader, rec.ap)) return false;
    const auto ail = reader.Le<u32>();
    if (!ail) return false;
    rec.ailments = *ail;
    rec.ailment_turns.fill(0u);
    if (frame_version >= kBattleFrameV2Version && !ReadAilmentTurns(reader, rec.ailment_turns)) return false;
    const auto cm = reader.Le<u32>();
    const auto flg = reader.Le<u8>();
    const auto df = reader.Le<u16>();
    const auto dap = reader.Le<u16>();
    if (!cm || !flg || !df || !dap) return false;
    rec.cond_mask = *cm;
    rec.flags = *flg;
    rec.dragon_form = *df;
    rec.dragon_ap_per_turn = *dap;
    rec.dragon_ap_turn = {};
    if (frame_version >= kBattleFrameVersion) {
        const auto phase = reader.Le<u8>();
        if (!phase || *phase > static_cast<u8>(sim::scaling::DragonApTurnPhase::FormReverted)) return false;
        rec.dragon_ap_turn.phase = static_cast<sim::scaling::DragonApTurnPhase>(*phase);
        if (!ReadI32(reader, rec.dragon_ap_turn.round) || !ReadI64(reader, rec.dragon_ap_turn.deferred_regen) ||
            !ReadI64(reader, rec.dragon_ap_turn.last_upkeep_cost)) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] bool AppendCommittedCommands(std::vector<byte>& out, const BattleScene& battle) {
    if (!AppendBoundedCount(out, battle.committed.size())) return false;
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
        ::core::AppendLe(out, ally_idx);
        ::core::AppendLe(out, static_cast<u8>(choice.kind));
        ::core::AppendLe(out, choice.action_id);
        ::core::AppendLe(out, target_is_ally);
        ::core::AppendLe(out, target_idx);
        ::core::AppendLe(out, static_cast<u8>(choice.target_all ? 1u : 0u));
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

[[nodiscard]] bool ReadCommittedCommands(::core::ByteReader& reader, std::vector<CommittedCommandRecord>& out) {
    constexpr usize kMinCommandBytes = sizeof(u32) * 3u + sizeof(u8) * 3u;
    u32 count = 0u;
    if (!ReadBoundedCount(reader, kMinCommandBytes, count)) return false;
    out.resize(count);
    for (u32 i = 0u; i < count; ++i) {
        const auto aidx = reader.Le<u32>();
        const auto kind = reader.Le<u8>();
        const auto aid = reader.Le<u32>();
        const auto tia = reader.Le<u8>();
        const auto tidx = reader.Le<u32>();
        const auto tall = reader.Le<u8>();
        if (!aidx || !kind || !aid || !tia || !tidx || !tall) return false;
        out[i] = CommittedCommandRecord{*aidx, *kind, *aid, *tia, *tidx, *tall};
    }
    return true;
}

[[nodiscard]] bool SerializeFieldStatePayload(const FieldScene& field, std::vector<byte>& out) {
    ::core::AppendLe(out, kFieldFrameVersion);
    ::core::AppendLe(out, field.area_id);
    if (!AppendStr(out, field.area_slug)) return false;
    const DVec3 pos = field.controller.Leader().position_precise;
    AppendF64(out, pos.x);
    AppendF64(out, pos.y);
    AppendF64(out, pos.z);
    ::core::AppendLe(out, field.controller.Leader().facing);
    AppendF64(out, field.controller.Camera().YawRadiansF64());
    AppendF64(out, field.controller.Camera().PitchRadiansF64());
    ::core::AppendLe(out, field.active_music_zone_track);
    ::core::AppendLe(out, field.active_encounter_rate);
    if (!AppendBoundedCount(out, field.npc_states.size())) return false;
    for (const auto& st : field.npc_states) {
        ::core::AppendLe(out, st.placement_id);
        ::core::AppendLe(out, st.placement_index);
        AppendF32(out, st.position.x);
        AppendF32(out, st.position.y);
        ::core::AppendLe(out, static_cast<u32>(st.waypoint_index));
        AppendF32(out, st.pause_timer);
        u8 flags = 0u;
        if (st.facing_left) flags |= kNpcFlagFacingLeft;
        if (st.reverse) flags |= kNpcFlagReverse;
        if (st.script_state.script_active) flags |= kNpcFlagScriptActive;
        if (st.script_state.ended) flags |= kNpcFlagScriptEnded;
        ::core::AppendLe(out, flags);
        ::core::AppendLe(out, st.script_state.pc);
        ::core::AppendLe(out, st.script_state.direction);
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

[[nodiscard]] bool ReadNpcFrameRecords(::core::ByteReader& reader, std::vector<NpcFrameRecord>& out) {
    constexpr usize kMinNpcBytes = sizeof(u32) * 3u + sizeof(f32) * 3u + sizeof(u8) * 2u + sizeof(u16);
    u32 npc_count = 0u;
    if (!ReadBoundedCount(reader, kMinNpcBytes, npc_count)) return false;
    out.resize(npc_count);
    for (u32 i = 0u; i < npc_count; ++i) {
        auto& r = out[i];
        const auto pid = reader.Le<u32>();
        const auto pidx = reader.Le<u32>();
        if (!pid || !pidx || !ReadF32(reader, r.pos.x) || !ReadF32(reader, r.pos.y)) return false;
        const auto wp = reader.Le<u32>();
        if (!wp || !ReadF32(reader, r.pause_timer)) return false;
        const auto flg = reader.Le<u8>();
        const auto pc = reader.Le<u16>();
        const auto dir = reader.Le<u8>();
        if (!flg || !pc || !dir) return false;
        r.placement_id = *pid;
        r.placement_index = *pidx;
        r.waypoint_index = *wp;
        r.flags = *flg;
        r.script_pc = *pc;
        r.script_dir = *dir;
    }
    return true;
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

void ApplyRestoredNpcRecords(FieldScene& field, Span<const NpcFrameRecord> npcs) {
    for (const auto& r : npcs) {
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
}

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
    ::core::ByteReader reader(payload);
    const auto ver = reader.Le<u8>();
    const auto area_id = reader.Le<u16>();
    if (!ver || *ver != kFieldFrameVersion || !area_id || !ReadStr(reader, out.area_slug) || !ReadF64(reader, out.lx) ||
        !ReadF64(reader, out.ly) || !ReadF64(reader, out.lz)) {
        return false;
    }
    const auto facing = reader.Le<u8>();
    const auto music_track_ok = facing && ReadF64(reader, out.yaw_rad) && ReadF64(reader, out.pitch_rad);
    const auto music_track = music_track_ok ? reader.Le<u32>() : Opt<u32>{};
    const auto enc_rate = music_track ? reader.Le<u32>() : Opt<u32>{};
    if (!enc_rate || !ReadNpcFrameRecords(reader, out.npcs) || reader.Remaining() != 0u) return false;
    out.area_id = *area_id;
    out.facing = *facing;
    out.music_track = *music_track;
    out.enc_rate = *enc_rate;
    return true;
}

[[nodiscard]] bool DeserializeFieldStatePayload(SceneHost& host, FieldScene& field, ByteSpan payload) {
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
    ApplyRestoredNpcRecords(field, decoded.npcs);
    return true;
}

[[nodiscard]] bool SerializeBattleStatePayload(const BattleScene& battle, std::vector<byte>& out) {
    ::core::AppendLe(out, kBattleFrameVersion);
    ::core::AppendLe(out, battle.encounter_id);
    ::core::AppendLe(out, static_cast<u8>(battle.scripted ? 1u : 0u));
    ::core::AppendLe(out, battle.escape_attempts);
    ::core::AppendLe(out, static_cast<u8>(battle.phase));
    ::core::AppendLe(out, static_cast<u8>(battle.scheduler.Phase()));
    ::core::AppendLe(out, battle.scheduler.RoundNumber());
    ::core::AppendLe(out, battle.anim_tick);
    ::core::AppendLe(out, battle.action_ticks);
    ::core::AppendLe(out, battle.execute_elapsed_ticks);
    u8 flags = 0u;
    if (battle.execute_effects_triggered) flags |= kBattleFlagExecEffects;
    if (battle.round_initialized) flags |= kBattleFlagRoundInit;
    if (battle.auto_battle) flags |= kBattleFlagAutoBattle;
    if (battle.targeting_allies) flags |= kBattleFlagTargetAllies;
    ::core::AppendLe(out, flags);
    ::core::AppendLe(out, static_cast<u32>(battle.active_actor_index));
    ::core::AppendLe(out, static_cast<u8>(battle.formation));
    ::core::AppendLe(out, static_cast<u8>(battle.ring.PrimarySlot()));
    ::core::AppendLe(out, static_cast<u8>(battle.ring.TargetCursor()));
    ::core::AppendLe(out, static_cast<u8>(battle.end_state.step));
    AppendI64(out, battle.end_state.rewards.total_xp);
    AppendI64(out, battle.end_state.rewards.total_zenny);

    if (!AppendBoundedCount(out, battle.enemy_defs.size())) return false;
    for (usize i = 0u; i < battle.enemy_defs.size(); ++i) {
        if (!AppendEnemyDef(out, battle.enemy_defs[i])) return false;
        AppendBattleEnemyRuntime(out, battle, i);
    }
    if (!AppendBoundedCount(out, battle.allies.size())) return false;
    for (usize i = 0u; i < battle.allies.size(); ++i) {
        AppendBattleAllyRuntime(out, battle, i);
    }
    return AppendCommittedCommands(out, battle);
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

[[nodiscard]] bool ReadBattleHeader(::core::ByteReader& reader, BattleHeaderRecord& h) noexcept {
    const auto ver = reader.Le<u8>();
    const auto enc = reader.Le<u16>();
    const auto scr = reader.Le<u8>();
    const auto esc = reader.Le<u8>();
    const auto ph = reader.Le<u8>();
    const auto rph = reader.Le<u8>();
    const auto rnum = reader.Le<u32>();
    const auto atick = reader.Le<u32>();
    const auto actt = reader.Le<u32>();
    const auto exect = reader.Le<u32>();
    const auto flg = reader.Le<u8>();
    const auto aidx = reader.Le<u32>();
    const auto form = reader.Le<u8>();
    const auto rpri = reader.Le<u8>();
    const auto rtgt = reader.Le<u8>();
    const auto vstep = reader.Le<u8>();
    if (!ver || (*ver != kBattleFrameVersion && *ver != kBattleFrameV2Version && *ver != kBattleFrameLegacyVersion) ||
        !enc || !scr || !esc || !ph || !rph || !rnum || !atick || !actt || !exect || !flg || !aidx || !form || !rpri ||
        !rtgt || !vstep) {
        return false;
    }
    if (!ReadI64(reader, h.victory_xp) || !ReadI64(reader, h.victory_zenny)) return false;
    h.frame_version = *ver;
    h.encounter_id = *enc;
    h.scripted = (*scr != 0u);
    h.escape_attempts = *esc;
    h.phase = static_cast<BattlePhase>(*ph);
    h.round_phase = static_cast<battle::RoundPhase>(*rph);
    h.round_number = *rnum;
    h.anim_tick = *atick;
    h.action_ticks = *actt;
    h.execute_elapsed_ticks = *exect;
    h.flags = *flg;
    h.active_actor_index = *aidx;
    h.formation = static_cast<battle::FormationId>(*form);
    h.victory_step = *vstep;
    return true;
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
            actor->stats.max_hp = rec.max_hp;
            actor->stats.max_ap = rec.max_ap;
            actor->stats.power = rec.pwr;
            actor->stats.defense = rec.def;
            actor->stats.agility = rec.agl;
            actor->stats.intelligence = rec.intel;
            actor->stats.level = rec.level;
            actor->base.max_hp = rec.max_hp;
            actor->base.max_ap = rec.max_ap;
            actor->base.power = rec.pwr;
            actor->base.defense = rec.def;
            actor->base.agility = rec.agl;
            actor->base.intelligence = rec.intel;
            actor->base.level = rec.level;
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

struct DecodedBattleFrame {
    BattleHeaderRecord header{};
    std::vector<Enemy> enemy_defs{};
    std::vector<EnemyRuntimeRecord> enemy_recs{};
    std::vector<AllyRuntimeRecord> ally_recs{};
    std::vector<CommittedCommandRecord> committed_recs{};
};

[[nodiscard]] bool DecodeBattleStatePayload(ByteSpan payload, DecodedBattleFrame& out) {
    ::core::ByteReader reader(payload);
    if (!ReadBattleHeader(reader, out.header)) return false;

    constexpr usize kMinEnemyBytes = sizeof(u32) + sizeof(i64) * 9u + sizeof(u32) + sizeof(u8) * 2u;
    u32 enemy_count = 0u;
    if (!ReadBoundedCount(reader, kMinEnemyBytes, enemy_count)) return false;
    out.enemy_defs.resize(enemy_count);
    out.enemy_recs.resize(enemy_count);
    for (u32 i = 0u; i < enemy_count; ++i) {
        if (!ReadEnemyDef(reader, out.enemy_defs[i]) ||
            !ReadBattleEnemyRuntime(reader, out.header.frame_version, out.enemy_recs[i])) {
            return false;
        }
    }

    constexpr usize kMinAllyBytes = sizeof(i64) * 2u + sizeof(u32) * 2u + sizeof(u8) + sizeof(u16) * 2u;
    u32 ally_count = 0u;
    if (!ReadBoundedCount(reader, kMinAllyBytes, ally_count)) return false;
    out.ally_recs.resize(ally_count);
    for (u32 i = 0u; i < ally_count; ++i) {
        if (!ReadBattleAllyRuntime(reader, out.header.frame_version, out.ally_recs[i])) return false;
    }
    if (!ReadCommittedCommands(reader, out.committed_recs)) return false;
    return reader.Remaining() == 0u;
}

[[nodiscard]] bool DeserializeBattleStatePayload(SceneHost& host, BattleScene& battle, ByteSpan payload) {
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

[[nodiscard]] bool ValidateExactVersionPayload(ByteSpan payload, usize extra_bytes) noexcept {
    ::core::ByteReader reader(payload);
    const auto ver = reader.Le<u8>();
    if (!ver || *ver != kSimpleFrameVersion) return false;
    return reader.Remaining() == extra_bytes;
}

template <typename StateT, SceneKind KindV> class BuiltinSceneNodeBase : public IScene {
public:
    BuiltinSceneNodeBase() = default;
    explicit BuiltinSceneNodeBase(StateT initial) : m_initial(std::move(initial)), m_has_initial(true) {}

    [[nodiscard]] Opt<SceneKind> BuiltinKind() const noexcept override { return KindV; }

    void OnEnter(SceneHost& host) override {
        m_is_suspended = false;
        if (m_has_initial) {
            host.ActiveScene().template emplace<StateT>(std::move(m_initial));
            m_has_initial = false;
        } else {
            host.ActiveScene().template emplace<StateT>();
        }
    }

    void OnExit(SceneHost& /*host*/) override { m_is_suspended = false; }

    void OnSuspend(SceneHost& host) override {
        if (auto* active = std::get_if<StateT>(&host.ActiveScene())) {
            m_suspended = std::move(*active);
            m_is_suspended = true;
            host.ActiveScene().template emplace<CustomScenePlaceholder>();
        }
    }

    void OnResume(SceneHost& host) override {
        if (m_is_suspended) {
            host.ActiveScene().template emplace<StateT>(std::move(m_suspended));
            m_is_suspended = false;
        }
    }

protected:
    [[nodiscard]] const StateT* ResolveState(const SceneHost& host) const noexcept {
        return m_is_suspended ? &m_suspended : std::get_if<StateT>(&host.ActiveScene());
    }

    [[nodiscard]] StateT* ResolveActiveState(SceneHost& host) noexcept {
        return std::get_if<StateT>(&host.ActiveScene());
    }

    StateT m_initial{};
    StateT m_suspended{};
    bool m_has_initial = false;
    bool m_is_suspended = false;
};

class TitleSceneNode final : public IScene {
public:
    [[nodiscard]] StrView SceneId() const noexcept override { return kSceneIdTitle; }
    [[nodiscard]] Opt<SceneKind> BuiltinKind() const noexcept override { return SceneKind::Title; }

    void OnEnter(SceneHost& host) override { (void)host.ActiveScene().emplace<TitleScene>(); }
    void OnExit(SceneHost& /*host*/) override {}
    void OnSuspend(SceneHost& host) override {
        if (const auto* st = std::get_if<TitleScene>(&host.ActiveScene())) {
            m_saved_config = st->config;
            m_has_saved_config = true;
            host.ActiveScene().emplace<CustomScenePlaceholder>();
        }
    }
    void OnResume(SceneHost& host) override {
        auto& st = host.ActiveScene().emplace<TitleScene>();
        st.overlay.Reset(host.HeroName(), nullptr, host.SpuSynth());
        if (m_has_saved_config) {
            st.config = m_saved_config;
            m_has_saved_config = false;
        }
    }

    void Tick(SceneHost& host, const SceneTickInput& input) override {
        if (auto* st = std::get_if<TitleScene>(&host.ActiveScene())) host.StepTitleScene(*st, input);
    }

    void Render(const SceneHost& host, const sdk::HostServiceTable* services, f64 /*alpha*/) const override {
        if (const auto* st = std::get_if<TitleScene>(&host.ActiveScene())) host.RenderTitleScene(services, *st);
    }

    [[nodiscard]] bool SerializeFrame(const SceneHost& /*host*/, std::vector<byte>& out) const override {
        ::core::AppendLe(out, kSimpleFrameVersion);
        return true;
    }

    [[nodiscard]] bool DeserializeFrame(SceneHost& host, ByteSpan payload) override {
        if (!ValidateExactVersionPayload(payload, 0u)) return false;
        if (auto* st = std::get_if<TitleScene>(&host.ActiveScene())) {
            st->overlay.Reset(host.HeroName(), nullptr, host.SpuSynth());
        }
        return true;
    }

private:
    ui::title::TitleConfigOptions m_saved_config{};
    bool m_has_saved_config = false;
};

class FieldSceneNode final : public BuiltinSceneNodeBase<FieldScene, SceneKind::Field> {
public:
    FieldSceneNode() = default;
    FieldSceneNode(FieldScene initial, const FieldMap* area, u32 area_index)
        : BuiltinSceneNodeBase(std::move(initial)), m_suspended_area(area), m_suspended_area_index(area_index) {}

    [[nodiscard]] StrView SceneId() const noexcept override {
        if (m_is_suspended && IsDevRoomArea(m_suspended.area_id)) return kSceneIdDevRoom;
        if (m_has_initial && IsDevRoomArea(m_initial.area_id)) return kSceneIdDevRoom;
        return m_dev_room_flag ? kSceneIdDevRoom : kSceneIdField;
    }

    void OnEnter(SceneHost& host) override {
        BuiltinSceneNodeBase::OnEnter(host);
        if (const auto* f = ResolveActiveState(host)) {
            m_dev_room_flag = IsDevRoomArea(f->area_id);
        }
    }

    void OnSuspend(SceneHost& host) override {
        if (const auto* f = ResolveActiveState(host)) {
            m_dev_room_flag = IsDevRoomArea(f->area_id);
            m_suspended_area = host.CurrentArea();
            m_suspended_area_index = host.CurrentAreaIndex();
        }
        BuiltinSceneNodeBase::OnSuspend(host);
    }

    void OnResume(SceneHost& host) override {
        BuiltinSceneNodeBase::OnResume(host);
        host.RestoreSuspendedFieldArea(m_suspended_area, m_suspended_area_index);
        if (auto* f = ResolveActiveState(host)) {
            m_dev_room_flag = IsDevRoomArea(f->area_id);
            host.OnFieldResumed(*f);
        }
    }

    void Tick(SceneHost& host, const SceneTickInput& input) override {
        if (auto* st = ResolveActiveState(host)) host.StepFieldScene(*st, input);
    }

    void Render(const SceneHost& host, const sdk::HostServiceTable* services, f64 /*alpha*/) const override {
        if (const auto* st = ResolveState(host)) host.RenderFieldScene(services, *st);
    }

    [[nodiscard]] bool SerializeFrame(const SceneHost& host, std::vector<byte>& out) const override {
        const auto* st = ResolveState(host);
        if (st == nullptr) return false;
        return SerializeFieldStatePayload(*st, out);
    }

    [[nodiscard]] bool DeserializeFrame(SceneHost& host, ByteSpan payload) override {
        auto* st = ResolveActiveState(host);
        if (st == nullptr) return false;
        if (!DeserializeFieldStatePayload(host, *st, payload)) return false;
        m_dev_room_flag = IsDevRoomArea(st->area_id);
        m_suspended_area = host.CurrentArea();
        m_suspended_area_index = host.CurrentAreaIndex();
        return true;
    }

    [[nodiscard]] const FieldScene* SuspendedFieldPtr() const noexcept {
        return m_is_suspended ? &m_suspended : nullptr;
    }

private:
    const FieldMap* m_suspended_area = nullptr;
    u32 m_suspended_area_index = kDaunaMineAreaId;
    bool m_dev_room_flag = false;
};

class BattleSceneNode final : public BuiltinSceneNodeBase<BattleScene, SceneKind::Battle> {
public:
    using BuiltinSceneNodeBase::BuiltinSceneNodeBase;

    [[nodiscard]] StrView SceneId() const noexcept override { return kSceneIdBattle; }

    void Tick(SceneHost& host, const SceneTickInput& input) override {
        if (auto* st = ResolveActiveState(host)) host.StepBattleScene(*st, input);
    }

    void Render(const SceneHost& host, const sdk::HostServiceTable* services, f64 /*alpha*/) const override {
        if (const auto* st = ResolveState(host)) host.RenderBattleScene(services, *st);
    }

    [[nodiscard]] bool SerializeFrame(const SceneHost& host, std::vector<byte>& out) const override {
        const auto* st = ResolveState(host);
        if (st == nullptr) return false;
        return SerializeBattleStatePayload(*st, out);
    }

    [[nodiscard]] bool DeserializeFrame(SceneHost& host, ByteSpan payload) override {
        auto* st = ResolveActiveState(host);
        if (st == nullptr) return false;
        return DeserializeBattleStatePayload(host, *st, payload);
    }
};

class CampSceneNode final : public BuiltinSceneNodeBase<CampSceneState, SceneKind::Camp> {
public:
    using BuiltinSceneNodeBase::BuiltinSceneNodeBase;

    [[nodiscard]] StrView SceneId() const noexcept override { return kSceneIdCamp; }

    void Tick(SceneHost& host, const SceneTickInput& input) override {
        if (auto* st = ResolveActiveState(host)) host.StepCampScene(*st, input);
    }

    void Render(const SceneHost& host, const sdk::HostServiceTable* services, f64 /*alpha*/) const override {
        if (const auto* st = ResolveState(host)) host.RenderCampScene(services, *st);
    }

    [[nodiscard]] bool SerializeFrame(const SceneHost& host, std::vector<byte>& out) const override {
        const auto* st = ResolveState(host);
        if (st == nullptr) return false;
        ::core::AppendLe(out, kSimpleFrameVersion);
        ::core::AppendLe(out, st->return_area_id);
        return true;
    }

    [[nodiscard]] bool DeserializeFrame(SceneHost& host, ByteSpan payload) override {
        ::core::ByteReader reader(payload);
        const auto ver = reader.Le<u8>();
        const auto ret_area = reader.Le<u16>();
        if (!ver || *ver != kSimpleFrameVersion || !ret_area || reader.Remaining() != 0u) return false;
        if (auto* st = ResolveActiveState(host)) {
            st->return_area_id = *ret_area;
            st->scene.Enter(*ret_area, host.CurrentArea(), host.Roster(), {});
        }
        return true;
    }
};

class MenuSceneNode final : public BuiltinSceneNodeBase<MenuScene, SceneKind::Menu> {
public:
    using BuiltinSceneNodeBase::BuiltinSceneNodeBase;

    [[nodiscard]] StrView SceneId() const noexcept override { return kSceneIdMenu; }

    void Tick(SceneHost& host, const SceneTickInput& input) override {
        if (auto* st = ResolveActiveState(host)) host.StepMenuScene(*st, input);
    }

    void Render(const SceneHost& host, const sdk::HostServiceTable* services, f64 /*alpha*/) const override {
        if (const auto* st = ResolveState(host)) host.RenderMenuScene(services, *st);
    }

    [[nodiscard]] bool SerializeFrame(const SceneHost& host, std::vector<byte>& out) const override {
        const auto* st = ResolveState(host);
        if (st == nullptr) return false;
        ::core::AppendLe(out, kSimpleFrameVersion);
        ::core::AppendLe(out, static_cast<u8>(st->in_dungeon ? 1u : 0u));
        ::core::AppendLe(out, static_cast<u8>(st->camp_menu.ActiveTab()));
        return true;
    }

    [[nodiscard]] bool DeserializeFrame(SceneHost& host, ByteSpan payload) override {
        ::core::ByteReader reader(payload);
        const auto ver = reader.Le<u8>();
        const auto in_dung = reader.Le<u8>();
        const auto tab = reader.Le<u8>();
        if (!ver || *ver != kSimpleFrameVersion || !in_dung || !tab || reader.Remaining() != 0u) return false;
        if (auto* st = ResolveActiveState(host)) {
            st->in_dungeon = (*in_dung != 0u);
            st->config.window_skin = host.WindowStyle();
            st->config.message_speed = host.MessageSpeed();
            st->config.stereo = !host.MonoSound();
            st->camp_menu.SetFormation(host.ActiveFormation());
            st->camp_menu.Open(static_cast<menu::CampMenuTab>(*tab));
        }
        return true;
    }
};

class InnSceneNode final : public BuiltinSceneNodeBase<InnScene, SceneKind::Inn> {
public:
    using BuiltinSceneNodeBase::BuiltinSceneNodeBase;

    [[nodiscard]] StrView SceneId() const noexcept override { return kSceneIdInn; }

    void Tick(SceneHost& host, const SceneTickInput& input) override {
        if (auto* st = ResolveActiveState(host)) host.StepInnScene(*st, input);
    }

    void Render(const SceneHost& host, const sdk::HostServiceTable* services, f64 /*alpha*/) const override {
        if (const auto* st = ResolveState(host)) host.RenderInnScene(services, *st);
    }

    [[nodiscard]] bool SerializeFrame(const SceneHost& /*host*/, std::vector<byte>& out) const override {
        ::core::AppendLe(out, kSimpleFrameVersion);
        return true;
    }

    [[nodiscard]] bool DeserializeFrame(SceneHost& host, ByteSpan payload) override {
        if (!ValidateExactVersionPayload(payload, 0u)) return false;
        if (auto* st = ResolveActiveState(host)) st->controller.Open(menu::InnOffer{});
        return true;
    }
};

class ShopSceneNode final : public BuiltinSceneNodeBase<ShopScene, SceneKind::Shop> {
public:
    using BuiltinSceneNodeBase::BuiltinSceneNodeBase;

    [[nodiscard]] StrView SceneId() const noexcept override { return kSceneIdShop; }

    void Tick(SceneHost& host, const SceneTickInput& input) override {
        if (auto* st = ResolveActiveState(host)) host.StepShopScene(*st, input);
    }

    void Render(const SceneHost& host, const sdk::HostServiceTable* services, f64 /*alpha*/) const override {
        if (const auto* st = ResolveState(host)) host.RenderShopScene(services, *st);
    }

    [[nodiscard]] bool SerializeFrame(const SceneHost& /*host*/, std::vector<byte>& out) const override {
        ::core::AppendLe(out, kSimpleFrameVersion);
        return true;
    }

    [[nodiscard]] bool DeserializeFrame(SceneHost& /*host*/, ByteSpan payload) override {
        return ValidateExactVersionPayload(payload, 0u);
    }
};

class WorldMapSceneNode final : public BuiltinSceneNodeBase<WorldMapScene, SceneKind::WorldMap> {
public:
    using BuiltinSceneNodeBase::BuiltinSceneNodeBase;

    [[nodiscard]] StrView SceneId() const noexcept override { return kSceneIdWorldMap; }

    void Tick(SceneHost& host, const SceneTickInput& input) override {
        if (auto* st = ResolveActiveState(host)) host.StepWorldMapScene(*st, input);
    }

    void Render(const SceneHost& host, const sdk::HostServiceTable* services, f64 /*alpha*/) const override {
        if (const auto* st = ResolveState(host)) host.RenderWorldMapScene(services, *st);
    }

    [[nodiscard]] bool SerializeFrame(const SceneHost& host, std::vector<byte>& out) const override {
        const auto* st = ResolveState(host);
        if (st == nullptr) return false;
        ::core::AppendLe(out, kSimpleFrameVersion);
        ::core::AppendLe(out, st->world_area_id);
        return true;
    }

    [[nodiscard]] bool DeserializeFrame(SceneHost& host, ByteSpan payload) override {
        ::core::ByteReader reader(payload);
        const auto ver = reader.Le<u8>();
        const auto area_id = reader.Le<u16>();
        if (!ver || *ver != kSimpleFrameVersion || !area_id || reader.Remaining() != 0u) return false;
        if (auto* st = ResolveActiveState(host)) {
            st->world_area_id = *area_id;
            const WorldMapContent* wm_content = host.Content() != nullptr ? &host.Content()->world_map : nullptr;
            (void)st->controller.EnterRegion(*area_id, host.CurrentArea(), wm_content, 0u, &host.Bus());
        }
        return true;
    }
};

class FishingSceneNode final : public BuiltinSceneNodeBase<FishingScene, SceneKind::Fishing> {
public:
    using BuiltinSceneNodeBase::BuiltinSceneNodeBase;

    [[nodiscard]] StrView SceneId() const noexcept override { return kSceneIdFishing; }

    void Tick(SceneHost& host, const SceneTickInput& input) override {
        if (auto* st = ResolveActiveState(host)) host.StepFishingScene(*st, input);
    }

    void Render(const SceneHost& host, const sdk::HostServiceTable* services, f64 /*alpha*/) const override {
        if (const auto* st = ResolveState(host)) host.RenderFishingScene(services, *st);
    }

    [[nodiscard]] bool SerializeFrame(const SceneHost& host, std::vector<byte>& out) const override {
        const auto* st = ResolveState(host);
        if (st == nullptr) return false;
        ::core::AppendLe(out, kSimpleFrameVersion);
        ::core::AppendLe(out, st->spot_index);
        return true;
    }

    [[nodiscard]] bool DeserializeFrame(SceneHost& host, ByteSpan payload) override {
        ::core::ByteReader reader(payload);
        const auto ver = reader.Le<u8>();
        const auto spot = reader.Le<u32>();
        if (!ver || *ver != kSimpleFrameVersion || !spot || reader.Remaining() != 0u) return false;
        if (auto* st = ResolveActiveState(host)) {
            st->spot_index = *spot;
            if (host.Catalog().HasCatalog()) st->controller.HydrateFromCatalog(host.Catalog());
            (void)st->controller.EnterSpot(*spot);
        }
        return true;
    }
};

class FairyVillageSceneNode final : public BuiltinSceneNodeBase<FairyVillageScene, SceneKind::FairyVillage> {
public:
    using BuiltinSceneNodeBase::BuiltinSceneNodeBase;

    [[nodiscard]] StrView SceneId() const noexcept override { return kSceneIdFairyVillage; }

    void Tick(SceneHost& host, const SceneTickInput& input) override {
        if (auto* st = ResolveActiveState(host)) host.StepFairyVillageScene(*st, input);
    }

    void Render(const SceneHost& host, const sdk::HostServiceTable* services, f64 /*alpha*/) const override {
        if (const auto* st = ResolveState(host)) host.RenderFairyVillageScene(services, *st);
    }

    [[nodiscard]] bool SerializeFrame(const SceneHost& host, std::vector<byte>& out) const override {
        const auto* st = ResolveState(host);
        if (st == nullptr) return false;
        ::core::AppendLe(out, kSimpleFrameVersion);
        ::core::AppendLe(out, static_cast<u8>(st->zone));
        ::core::AppendLe(out, static_cast<u32>(st->fairy_cursor));
        return true;
    }

    [[nodiscard]] bool DeserializeFrame(SceneHost& host, ByteSpan payload) override {
        ::core::ByteReader reader(payload);
        const auto ver = reader.Le<u8>();
        const auto zone = reader.Le<u8>();
        const auto cursor = reader.Le<u32>();
        if (!ver || *ver != kSimpleFrameVersion || !zone || !cursor || reader.Remaining() != 0u) return false;
        if (auto* st = ResolveActiveState(host)) {
            st->zone = static_cast<field::CommuZone>(*zone % field::kCommuOverlayCount);
            st->fairy_cursor = *cursor;
            if (host.Catalog().HasCatalog()) st->controller.HydrateFromCatalog(host.Catalog());
            st->controller.SetActiveZone(st->zone);
        }
        return true;
    }
};

class GameOverSceneNode final : public IScene {
public:
    [[nodiscard]] StrView SceneId() const noexcept override { return kSceneIdGameOver; }
    [[nodiscard]] const char* ModeName(const SceneHost& /*host*/) const noexcept override { return "GameOver"; }

    void OnEnter(SceneHost& host) override { host.ActiveScene().emplace<CustomScenePlaceholder>(); }
    void OnExit(SceneHost& /*host*/) override {}
    void OnSuspend(SceneHost& /*host*/) override {}
    void OnResume(SceneHost& host) override { host.ActiveScene().emplace<CustomScenePlaceholder>(); }

    void Tick(SceneHost& host, const SceneTickInput& input) override {
        if ((input.pressed & (sdk::kInputConfirm | sdk::kInputCancel)) != 0u) {
            host.EnterTitle(nullptr);
        }
    }

    void Render(const SceneHost& /*host*/, const sdk::HostServiceTable* /*services*/, f64 /*alpha*/) const override {}

    [[nodiscard]] bool SerializeFrame(const SceneHost& /*host*/, std::vector<byte>& out) const override {
        ::core::AppendLe(out, kSimpleFrameVersion);
        return true;
    }

    [[nodiscard]] bool DeserializeFrame(SceneHost& /*host*/, ByteSpan payload) override {
        return ValidateExactVersionPayload(payload, 0u);
    }
};

class BattleVictorySceneNode final : public IScene {
public:
    [[nodiscard]] StrView SceneId() const noexcept override { return kSceneIdBattleVictory; }
    [[nodiscard]] const char* ModeName(const SceneHost& /*host*/) const noexcept override { return "BattleVictory"; }
    [[nodiscard]] bool RendersLowerScene() const noexcept override { return true; }

    void OnEnter(SceneHost& /*host*/) override {}
    void OnExit(SceneHost& /*host*/) override {}
    void OnSuspend(SceneHost& /*host*/) override {}
    void OnResume(SceneHost& /*host*/) override {}

    void Tick(SceneHost& host, const SceneTickInput& input) override {
        if ((input.pressed & (sdk::kInputConfirm | sdk::kInputCancel)) != 0u) {
            (void)host.PopScene();
        }
    }

    void Render(const SceneHost& /*host*/, const sdk::HostServiceTable* /*services*/, f64 /*alpha*/) const override {}

    [[nodiscard]] bool SerializeFrame(const SceneHost& /*host*/, std::vector<byte>& out) const override {
        ::core::AppendLe(out, kSimpleFrameVersion);
        return true;
    }

    [[nodiscard]] bool DeserializeFrame(SceneHost& /*host*/, ByteSpan payload) override {
        return ValidateExactVersionPayload(payload, 0u);
    }
};

} // namespace

namespace internal {

[[nodiscard]] Opt<bool> ValidateBuiltinSceneFramePayload(StrView scene_id, ByteSpan payload) {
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

void RegisterBuiltinScenes(SceneFactory& factory) {
    (void)factory.Upsert(kSceneIdTitle, kBuiltinPackId, 0u, [] { return std::make_unique<TitleSceneNode>(); });
    (void)factory.Upsert(kSceneIdField, kBuiltinPackId, 0u, [] { return std::make_unique<FieldSceneNode>(); });
    (void)factory.Upsert(kSceneIdDevRoom, kBuiltinPackId, 0u, [] { return std::make_unique<FieldSceneNode>(); });
    (void)factory.Upsert(kSceneIdBattle, kBuiltinPackId, 0u, [] { return std::make_unique<BattleSceneNode>(); });
    (void)factory.Upsert(kSceneIdBattleVictory, kBuiltinPackId, 0u,
                         [] { return std::make_unique<BattleVictorySceneNode>(); });
    (void)factory.Upsert(kSceneIdGameOver, kBuiltinPackId, 0u, [] { return std::make_unique<GameOverSceneNode>(); });
    (void)factory.Upsert(kSceneIdCamp, kBuiltinPackId, 0u, [] { return std::make_unique<CampSceneNode>(); });
    (void)factory.Upsert(kSceneIdMenu, kBuiltinPackId, 0u, [] { return std::make_unique<MenuSceneNode>(); });
    (void)factory.Upsert(kSceneIdInn, kBuiltinPackId, 0u, [] { return std::make_unique<InnSceneNode>(); });
    (void)factory.Upsert(kSceneIdShop, kBuiltinPackId, 0u, [] { return std::make_unique<ShopSceneNode>(); });
    (void)factory.Upsert(kSceneIdWorldMap, kBuiltinPackId, 0u, [] { return std::make_unique<WorldMapSceneNode>(); });
    (void)factory.Upsert(kSceneIdFishing, kBuiltinPackId, 0u, [] { return std::make_unique<FishingSceneNode>(); });
    (void)factory.Upsert(kSceneIdFairyVillage, kBuiltinPackId, 0u,
                         [] { return std::make_unique<FairyVillageSceneNode>(); });
}

std::unique_ptr<IScene> MakeTitleSceneNode() {
    return std::make_unique<TitleSceneNode>();
}

std::unique_ptr<IScene> MakeFieldSceneNode(FieldScene initial, const FieldMap* area, u32 area_index) {
    return std::make_unique<FieldSceneNode>(std::move(initial), area, area_index);
}

std::unique_ptr<IScene> MakeBattleSceneNode(BattleScene initial) {
    return std::make_unique<BattleSceneNode>(std::move(initial));
}

std::unique_ptr<IScene> MakeCampSceneNode(CampSceneState initial) {
    return std::make_unique<CampSceneNode>(std::move(initial));
}

std::unique_ptr<IScene> MakeMenuSceneNode(MenuScene initial) {
    return std::make_unique<MenuSceneNode>(std::move(initial));
}

std::unique_ptr<IScene> MakeInnSceneNode(InnScene initial) {
    return std::make_unique<InnSceneNode>(std::move(initial));
}

std::unique_ptr<IScene> MakeShopSceneNode(ShopScene initial) {
    return std::make_unique<ShopSceneNode>(std::move(initial));
}

std::unique_ptr<IScene> MakeWorldMapSceneNode(WorldMapScene initial) {
    return std::make_unique<WorldMapSceneNode>(std::move(initial));
}

std::unique_ptr<IScene> MakeFishingSceneNode(FishingScene initial) {
    return std::make_unique<FishingSceneNode>(std::move(initial));
}

std::unique_ptr<IScene> MakeFairyVillageSceneNode(FairyVillageScene initial) {
    return std::make_unique<FairyVillageSceneNode>(std::move(initial));
}

const FieldScene* TryGetSuspendedField(const IScene* scene) noexcept {
    if (scene == nullptr || scene->BuiltinKind() != SceneKind::Field) return nullptr;
    return static_cast<const FieldSceneNode*>(scene)->SuspendedFieldPtr();
}

} // namespace bof3::scene
