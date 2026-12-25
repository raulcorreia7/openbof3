#include <bof3/systems/save/world_snapshot.hpp>
#include <engine/core/bytes.hpp>

#include <bit>
#include <cstring>

namespace bof3::save {
namespace {

using core::AppendLe;
using core::ByteReader;

constexpr usize kHeaderBytes = sizeof(u32) * 4u; // magic, version, payload_size, payload_crc32c
constexpr usize kHeaderVersionOffset = 4u;
constexpr usize kHeaderLengthOffset = 8u;
constexpr usize kHeaderCrcOffset = 12u;
constexpr usize kInitialPayloadReserve = 4096u;

void PutBool(std::vector<byte>& out, bool v) {
    out.push_back(byte{static_cast<u8>(v ? 1u : 0u)});
}

void PutI32(std::vector<byte>& out, i32 v) {
    AppendLe<u32>(out, std::bit_cast<u32>(v));
}

void PutI64(std::vector<byte>& out, i64 v) {
    AppendLe<u64>(out, std::bit_cast<u64>(v));
}

void PutF32(std::vector<byte>& out, f32 v) {
    AppendLe<u32>(out, std::bit_cast<u32>(v));
}

void PutStr(std::vector<byte>& out, StrView s) {
    AppendLe<u32>(out, static_cast<u32>(s.size()));
    const auto* raw = reinterpret_cast<const byte*>(s.data());
    out.insert(out.end(), raw, raw + s.size());
}

void PutBytes(std::vector<byte>& out, const void* src, usize len) {
    const auto* p = static_cast<const byte*>(src);
    out.insert(out.end(), p, p + len);
}

[[nodiscard]] bool GetU8(ByteReader& r, u8& out) noexcept {
    const auto v = r.Le<u8>();
    if (!v) return false;
    out = *v;
    return true;
}

[[nodiscard]] bool GetBool(ByteReader& r, bool& out) noexcept {
    u8 b = 0u;
    if (!GetU8(r, b)) return false;
    out = b != 0u;
    return true;
}

[[nodiscard]] bool GetU16(ByteReader& r, u16& out) noexcept {
    const auto v = r.Le<u16>();
    if (!v) return false;
    out = *v;
    return true;
}

[[nodiscard]] bool GetU32(ByteReader& r, u32& out) noexcept {
    const auto v = r.Le<u32>();
    if (!v) return false;
    out = *v;
    return true;
}

[[nodiscard]] bool GetU64(ByteReader& r, u64& out) noexcept {
    const auto v = r.Le<u64>();
    if (!v) return false;
    out = *v;
    return true;
}

[[nodiscard]] bool GetI32(ByteReader& r, i32& out) noexcept {
    u32 bits = 0u;
    if (!GetU32(r, bits)) return false;
    out = std::bit_cast<i32>(bits);
    return true;
}

[[nodiscard]] bool GetI64(ByteReader& r, i64& out) noexcept {
    u64 bits = 0u;
    if (!GetU64(r, bits)) return false;
    out = std::bit_cast<i64>(bits);
    return true;
}

[[nodiscard]] bool GetF32(ByteReader& r, f32& out) noexcept {
    u32 bits = 0u;
    if (!GetU32(r, bits)) return false;
    out = std::bit_cast<f32>(bits);
    return true;
}

[[nodiscard]] bool GetStr(ByteReader& r, Str& out) {
    u32 len = 0u;
    if (!GetU32(r, len) || len > r.Remaining()) return false;
    out.resize(len);
    for (u32 i = 0u; i < len; ++i) {
        u8 ch = 0u;
        if (!GetU8(r, ch)) return false;
        out[i] = static_cast<char>(ch);
    }
    return true;
}

[[nodiscard]] bool GetBytes(ByteReader& r, void* dst, usize len) noexcept {
    if (len > r.Remaining()) return false;
    auto* p = static_cast<u8*>(dst);
    for (usize i = 0u; i < len; ++i) {
        if (!GetU8(r, p[i])) return false;
    }
    return true;
}

template <typename T> void PutVec(std::vector<byte>& out, const std::vector<T>& v) {
    AppendLe<u32>(out, static_cast<u32>(v.size()));
    for (const T x : v) AppendLe<T>(out, x);
}

template <typename T> [[nodiscard]] bool GetVec(ByteReader& r, std::vector<T>& v) {
    u32 count = 0u;
    if (!GetU32(r, count) || count > r.Remaining() / sizeof(T)) return false;
    v.resize(count);
    for (u32 i = 0u; i < count; ++i) {
        const auto val = r.Le<T>();
        if (!val) return false;
        v[i] = *val;
    }
    return true;
}

void PutFlagBank(std::vector<byte>& out, const SnapshotFlagBank& f) {
    for (const auto& row : f.scenario_rows) PutBytes(out, row.data(), row.size());
    PutBytes(out, f.event_flags.data(), f.event_flags.size());
    PutBytes(out, f.chest_flags.data(), f.chest_flags.size());
    PutBytes(out, f.search_spot_flags.data(), f.search_spot_flags.size());
    for (const u32 w : f.encountered_enemies) AppendLe<u32>(out, w);
    for (const u32 w : f.identified_enemies) AppendLe<u32>(out, w);
    for (const u32 w : f.learned_abilities) AppendLe<u32>(out, w);
    AppendLe<u32>(out, f.found_genes);
    PutVec(out, f.masters_met);
    PutVec(out, f.masters_apprenticed);
    PutVec(out, f.extended_flags);
}

[[nodiscard]] bool GetFlagBank(ByteReader& r, SnapshotFlagBank& f) {
    for (auto& row : f.scenario_rows) {
        if (!GetBytes(r, row.data(), row.size())) return false;
    }
    if (!GetBytes(r, f.event_flags.data(), f.event_flags.size())) return false;
    if (!GetBytes(r, f.chest_flags.data(), f.chest_flags.size())) return false;
    if (!GetBytes(r, f.search_spot_flags.data(), f.search_spot_flags.size())) return false;
    for (u32& w : f.encountered_enemies) {
        if (!GetU32(r, w)) return false;
    }
    for (u32& w : f.identified_enemies) {
        if (!GetU32(r, w)) return false;
    }
    for (u32& w : f.learned_abilities) {
        if (!GetU32(r, w)) return false;
    }
    if (!GetU32(r, f.found_genes)) return false;
    if (!GetVec(r, f.masters_met)) return false;
    if (!GetVec(r, f.masters_apprenticed)) return false;
    return GetVec(r, f.extended_flags);
}

void PutMember(std::vector<byte>& out, const SnapshotPartyMember& m) {
    AppendLe<u32>(out, m.character_id);
    PutStr(out, m.name);
    out.push_back(byte{m.age_stage});
    PutBool(out, m.joined);
    PutBool(out, m.active);
    PutBool(out, m.is_leader);
    AppendLe<u32>(out, m.level);
    AppendLe<u64>(out, m.exp);
    PutI64(out, m.hp);
    PutI64(out, m.max_hp);
    PutI64(out, m.ap);
    PutI64(out, m.max_ap);
    PutI64(out, m.power);
    PutI64(out, m.defense);
    PutI64(out, m.agility);
    PutI64(out, m.intelligence);
    PutI64(out, m.willpower);
    AppendLe<u32>(out, m.status_mask);
    PutI32(out, m.fatigue);
    out.push_back(byte{m.master_id});
    out.push_back(byte{m.master_level});
    PutVec(out, m.equip_slots);
    PutVec(out, m.learned_abilities);
    PutVec(out, m.learned_enemy_skills);
    PutVec(out, m.spliced_genes);
    PutBool(out, m.dragon_transformed);
    AppendLe<u16>(out, m.dragon_form_id);
}

[[nodiscard]] bool GetMemberStats(ByteReader& r, SnapshotPartyMember& m) {
    if (!GetI64(r, m.hp) || !GetI64(r, m.max_hp) || !GetI64(r, m.ap) || !GetI64(r, m.max_ap)) return false;
    if (!GetI64(r, m.power) || !GetI64(r, m.defense) || !GetI64(r, m.agility) || !GetI64(r, m.intelligence) ||
        !GetI64(r, m.willpower)) {
        return false;
    }
    return GetU32(r, m.status_mask) && GetI32(r, m.fatigue) && GetU8(r, m.master_id) && GetU8(r, m.master_level);
}

[[nodiscard]] bool GetMember(ByteReader& r, SnapshotPartyMember& m) {
    if (!GetU32(r, m.character_id) || !GetStr(r, m.name) || !GetU8(r, m.age_stage)) return false;
    if (!GetBool(r, m.joined) || !GetBool(r, m.active) || !GetBool(r, m.is_leader)) return false;
    if (!GetU32(r, m.level) || !GetU64(r, m.exp)) return false;
    if (!GetMemberStats(r, m)) return false;
    if (!GetVec(r, m.equip_slots)) return false;
    if (!GetVec(r, m.learned_abilities) || !GetVec(r, m.learned_enemy_skills) || !GetVec(r, m.spliced_genes)) {
        return false;
    }
    return GetBool(r, m.dragon_transformed) && GetU16(r, m.dragon_form_id);
}

void PutField(std::vector<byte>& out, const SnapshotFieldState& f) {
    AppendLe<u16>(out, f.area_id);
    PutStr(out, f.area_slug);
    PutI32(out, f.player_x_fixed);
    PutI32(out, f.player_y_fixed);
    PutI32(out, f.player_z_fixed);
    out.push_back(byte{f.player_facing});
    PutF32(out, f.camera_yaw_deg);
    AppendLe<u16>(out, f.camera_angle_12bit);
    AppendLe<u32>(out, f.encounter_gauge);
    AppendLe<u32>(out, f.step_counter);
    AppendLe<u16>(out, f.return_area_id);
    PutI32(out, f.return_x_fixed);
    PutI32(out, f.return_y_fixed);
    out.push_back(byte{f.return_pending});
    AppendLe<u32>(out, static_cast<u32>(f.actors.size()));
    for (const auto& a : f.actors) {
        AppendLe<u16>(out, a.actor_id);
        PutI32(out, a.x_fixed);
        PutI32(out, a.y_fixed);
        PutI32(out, a.z_fixed);
        out.push_back(byte{a.facing});
        out.push_back(byte{a.anim_id});
        out.push_back(byte{a.state});
        PutBool(out, a.visible);
    }
}

[[nodiscard]] bool GetFieldActors(ByteReader& r, std::vector<SnapshotFieldActor>& actors) {
    u32 count = 0u;
    if (!GetU32(r, count) || count > r.Remaining()) return false;
    actors.resize(count);
    for (auto& a : actors) {
        if (!GetU16(r, a.actor_id) || !GetI32(r, a.x_fixed) || !GetI32(r, a.y_fixed) || !GetI32(r, a.z_fixed)) {
            return false;
        }
        if (!GetU8(r, a.facing) || !GetU8(r, a.anim_id) || !GetU8(r, a.state) || !GetBool(r, a.visible)) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] bool GetField(ByteReader& r, SnapshotFieldState& f) {
    if (!GetU16(r, f.area_id) || !GetStr(r, f.area_slug)) return false;
    if (!GetI32(r, f.player_x_fixed) || !GetI32(r, f.player_y_fixed) || !GetI32(r, f.player_z_fixed)) return false;
    if (!GetU8(r, f.player_facing) || !GetF32(r, f.camera_yaw_deg) || !GetU16(r, f.camera_angle_12bit)) return false;
    if (!GetU32(r, f.encounter_gauge) || !GetU32(r, f.step_counter)) return false;
    if (!GetU16(r, f.return_area_id) || !GetI32(r, f.return_x_fixed) || !GetI32(r, f.return_y_fixed) ||
        !GetU8(r, f.return_pending)) {
        return false;
    }
    return GetFieldActors(r, f.actors);
}

void PutBattle(std::vector<byte>& out, const SnapshotBattleState& b) {
    PutBool(out, b.in_battle);
    AppendLe<u16>(out, b.encounter_id);
    AppendLe<u32>(out, b.turn_number);
    out.push_back(byte{b.phase});
    out.push_back(byte{b.active_actor_index});
    out.push_back(byte{b.command_cursor});
    out.push_back(byte{b.target_cursor});
    AppendLe<u64>(out, b.pending_exp);
    AppendLe<u64>(out, b.pending_zenny);
    PutVec(out, b.pending_drops);
    PutVec(out, b.turn_queue);
    AppendLe<u32>(out, static_cast<u32>(b.enemies.size()));
    for (const auto& e : b.enemies) {
        AppendLe<u16>(out, e.enemy_id);
        PutStr(out, e.name);
        PutI64(out, e.hp);
        PutI64(out, e.max_hp);
        PutI64(out, e.ap);
        PutI64(out, e.max_ap);
        AppendLe<u32>(out, e.status_mask);
        out.push_back(byte{e.ai_phase});
        PutBool(out, e.alive);
    }
}

[[nodiscard]] bool GetBattleEnemy(ByteReader& r, SnapshotBattleEnemy& e) {
    return GetU16(r, e.enemy_id) && GetStr(r, e.name) && GetI64(r, e.hp) && GetI64(r, e.max_hp) && GetI64(r, e.ap) &&
           GetI64(r, e.max_ap) && GetU32(r, e.status_mask) && GetU8(r, e.ai_phase) && GetBool(r, e.alive);
}

[[nodiscard]] bool GetBattleHeader(ByteReader& r, SnapshotBattleState& b) {
    return GetBool(r, b.in_battle) && GetU16(r, b.encounter_id) && GetU32(r, b.turn_number) && GetU8(r, b.phase) &&
           GetU8(r, b.active_actor_index) && GetU8(r, b.command_cursor) && GetU8(r, b.target_cursor);
}

[[nodiscard]] bool GetBattle(ByteReader& r, SnapshotBattleState& b) {
    if (!GetBattleHeader(r, b)) return false;
    if (!GetU64(r, b.pending_exp) || !GetU64(r, b.pending_zenny)) return false;
    if (!GetVec(r, b.pending_drops) || !GetVec(r, b.turn_queue)) return false;
    u32 count = 0u;
    if (!GetU32(r, count) || count > r.Remaining()) return false;
    b.enemies.resize(count);
    for (auto& e : b.enemies) {
        if (!GetBattleEnemy(r, e)) return false;
    }
    return true;
}

void PutVm(std::vector<byte>& out, const SnapshotScriptVmState& vm) {
    AppendLe<u16>(out, vm.scenario_id);
    out.push_back(byte{vm.scene_step});
    out.push_back(byte{vm.scene_substep});
    AppendLe<u16>(out, vm.scene_event_timer);
    for (const i32 v : vm.script_vars) PutI32(out, v);
    AppendLe<u32>(out, vm.vm_pc);
    AppendLe<u32>(out, vm.vm_wait_ticks);
    PutVec(out, vm.vm_call_stack);
    AppendLe<u32>(out, vm.active_dialogue_id);
    AppendLe<u32>(out, vm.active_dialogue_cursor);
}

[[nodiscard]] bool GetVm(ByteReader& r, SnapshotScriptVmState& vm) {
    if (!GetU16(r, vm.scenario_id) || !GetU8(r, vm.scene_step) || !GetU8(r, vm.scene_substep) ||
        !GetU16(r, vm.scene_event_timer)) {
        return false;
    }
    for (i32& v : vm.script_vars) {
        if (!GetI32(r, v)) return false;
    }
    if (!GetU32(r, vm.vm_pc) || !GetU32(r, vm.vm_wait_ticks)) return false;
    if (!GetVec(r, vm.vm_call_stack)) return false;
    return GetU32(r, vm.active_dialogue_id) && GetU32(r, vm.active_dialogue_cursor);
}

} // namespace

std::vector<byte> SerializeWorldSnapshot(const WorldSnapshot& snap) {
    std::vector<byte> payload;
    payload.reserve(kInitialPayloadReserve);

    payload.push_back(byte{snap.game_mode});
    payload.push_back(byte{snap.return_mode});
    PutStr(payload, snap.hero_name);
    AppendLe<u64>(payload, snap.tick_count);
    AppendLe<u64>(payload, snap.save_count);

    payload.push_back(byte{snap.play_clock.hours});
    payload.push_back(byte{snap.play_clock.minutes});
    payload.push_back(byte{snap.play_clock.seconds});
    payload.push_back(byte{snap.play_clock.thirtieths});

    AppendLe<u32>(payload, snap.rng.retail_seed);
    AppendLe<u64>(payload, snap.rng.sideband_seed);
    payload.push_back(byte{snap.rng.rng_mode});

    payload.push_back(byte{static_cast<u8>(snap.config.message_speed)});
    payload.push_back(byte{snap.config.window_style});
    payload.push_back(byte{snap.config.window_clut});
    PutBool(payload, snap.config.mono_sound);
    PutBool(payload, snap.config.autorun);
    payload.push_back(byte{snap.config.controller_preset});
    PutBool(payload, snap.config.widescreen);
    payload.push_back(byte{snap.config.ui_backend});

    PutFlagBank(payload, snap.flags);

    AppendLe<u32>(payload, snap.progression.chapter);
    AppendLe<u32>(payload, snap.progression.battle_count);
    AppendLe<u32>(payload, snap.progression.total_zenny_earned);
    AppendLe<u32>(payload, snap.progression.chests_opened);
    AppendLe<u32>(payload, snap.progression.search_spots_found);
    AppendLe<u32>(payload, snap.progression.fishing_sessions);
    payload.push_back(byte{snap.progression.fishing_rank});
    payload.push_back(byte{snap.progression.master_battle_streak});
    payload.push_back(byte{static_cast<u8>(snap.progression.fairy_count)});
    payload.push_back(byte{snap.progression.fairy_culture});
    payload.push_back(byte{snap.progression.fairy_job_progress});
    AppendLe<u16>(payload, snap.progression.desert.clock);
    payload.push_back(byte{snap.progression.desert.days});
    payload.push_back(byte{snap.progression.desert.reserve});

    AppendLe<u32>(payload, static_cast<u32>(snap.party.size()));
    for (const auto& m : snap.party) PutMember(payload, m);

    PutI64(payload, snap.inventory.zenny);
    AppendLe<u32>(payload, static_cast<u32>(snap.inventory.stacks.size()));
    for (const auto& st : snap.inventory.stacks) {
        AppendLe<u16>(payload, st.item_id);
        payload.push_back(byte{st.category});
        PutI32(payload, st.quantity);
    }
    PutVec(payload, snap.inventory.vital_items);
    PutVec(payload, snap.inventory.ability_stock);

    PutField(payload, snap.field);
    PutBattle(payload, snap.battle);
    PutVm(payload, snap.vm);

    std::vector<byte> out;
    out.reserve(kHeaderBytes + payload.size());
    AppendLe<u32>(out, kWorldSnapshotMagic);
    AppendLe<u32>(out, kWorldSnapshotVersion);
    AppendLe<u32>(out, static_cast<u32>(payload.size()));
    AppendLe<u32>(out, Crc32c(payload));
    out.insert(out.end(), payload.begin(), payload.end());
    return out;
}

namespace {

[[nodiscard]] bool GetConfigAndFlags(ByteReader& r, WorldSnapshot& snap) {
    u8 msg_spd = 0u;
    if (!GetU8(r, msg_spd) || !GetU8(r, snap.config.window_style) || !GetU8(r, snap.config.window_clut) ||
        !GetBool(r, snap.config.mono_sound) || !GetBool(r, snap.config.autorun) ||
        !GetU8(r, snap.config.controller_preset) || !GetBool(r, snap.config.widescreen) ||
        !GetU8(r, snap.config.ui_backend)) {
        return false;
    }
    snap.config.message_speed = static_cast<i8>(msg_spd);
    return GetFlagBank(r, snap.flags);
}

[[nodiscard]] bool GetMetaAndConfig(ByteReader& r, WorldSnapshot& snap) {
    if (!GetU8(r, snap.game_mode) || !GetU8(r, snap.return_mode) || !GetStr(r, snap.hero_name) ||
        !GetU64(r, snap.tick_count) || !GetU64(r, snap.save_count)) {
        return false;
    }
    if (!GetU8(r, snap.play_clock.hours) || !GetU8(r, snap.play_clock.minutes) || !GetU8(r, snap.play_clock.seconds) ||
        !GetU8(r, snap.play_clock.thirtieths)) {
        return false;
    }
    if (!GetU32(r, snap.rng.retail_seed) || !GetU64(r, snap.rng.sideband_seed) || !GetU8(r, snap.rng.rng_mode)) {
        return false;
    }
    return GetConfigAndFlags(r, snap);
}

[[nodiscard]] bool GetProgression(ByteReader& r, SnapshotProgression& prog) {
    u8 fairy_cnt = 0u;
    u16 desert_clock = 0u;
    if (!GetU32(r, prog.chapter) || !GetU32(r, prog.battle_count) || !GetU32(r, prog.total_zenny_earned) ||
        !GetU32(r, prog.chests_opened) || !GetU32(r, prog.search_spots_found) || !GetU32(r, prog.fishing_sessions) ||
        !GetU8(r, prog.fishing_rank) || !GetU8(r, prog.master_battle_streak) || !GetU8(r, fairy_cnt) ||
        !GetU8(r, prog.fairy_culture) || !GetU8(r, prog.fairy_job_progress) || !GetU16(r, desert_clock) ||
        !GetU8(r, prog.desert.days) || !GetU8(r, prog.desert.reserve)) {
        return false;
    }
    prog.desert.clock = desert_clock;
    prog.fairy_count = static_cast<i8>(fairy_cnt);
    return true;
}

[[nodiscard]] bool GetPartyAndInventory(ByteReader& r, WorldSnapshot& snap) {
    u32 party_count = 0u;
    if (!GetU32(r, party_count) || party_count > r.Remaining()) return false;
    snap.party.resize(party_count);
    for (auto& m : snap.party) {
        if (!GetMember(r, m)) return false;
    }
    u32 stack_count = 0u;
    if (!GetI64(r, snap.inventory.zenny) || !GetU32(r, stack_count) || stack_count > r.Remaining()) {
        return false;
    }
    snap.inventory.stacks.resize(stack_count);
    for (auto& st : snap.inventory.stacks) {
        if (!GetU16(r, st.item_id) || !GetU8(r, st.category) || !GetI32(r, st.quantity)) {
            return false;
        }
    }
    return GetVec(r, snap.inventory.vital_items) && GetVec(r, snap.inventory.ability_stock);
}

} // namespace

Expected<WorldSnapshot, SnapshotError> DeserializeWorldSnapshot(ByteSpan bytes) {
    if (bytes.size() < kHeaderBytes) return std::unexpected(SnapshotError::Truncated);
    const u32 magic = core::LoadLe<u32>(bytes.data() + 0u);
    const u32 version = core::LoadLe<u32>(bytes.data() + kHeaderVersionOffset);
    const u32 payload_len = core::LoadLe<u32>(bytes.data() + kHeaderLengthOffset);
    const u32 expected_crc = core::LoadLe<u32>(bytes.data() + kHeaderCrcOffset);

    if (magic != kWorldSnapshotMagic) return std::unexpected(SnapshotError::InvalidMagic);
    if (version != kWorldSnapshotVersion) return std::unexpected(SnapshotError::UnsupportedVersion);
    if (kHeaderBytes + payload_len != bytes.size()) return std::unexpected(SnapshotError::Truncated);

    const ByteSpan payload = bytes.subspan(kHeaderBytes, payload_len);
    if (Crc32c(payload) != expected_crc) return std::unexpected(SnapshotError::ChecksumMismatch);

    ByteReader r{payload};
    WorldSnapshot snap{};
    if (!GetMetaAndConfig(r, snap) || !GetProgression(r, snap.progression) || !GetPartyAndInventory(r, snap) ||
        !GetField(r, snap.field) || !GetBattle(r, snap.battle) || !GetVm(r, snap.vm) || r.Remaining() != 0u) {
        return std::unexpected(SnapshotError::Malformed);
    }
    return snap;
}

} // namespace bof3::save
