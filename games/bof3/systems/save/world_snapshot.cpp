// [bof3:save-game] Source: Abstracted BOF3 SaveGame binary/JSON/ArchiveFormat codecs and magic-sniffing loader.
#include <bof3/systems/save/world_snapshot.hpp>
#include <engine/core/bytes.hpp>
#include <engine/core/hash.hpp>
#include <engine/core/io/async_vfs.hpp>
#include <engine/core/io/json.hpp>

#include <algorithm>
#include <bit>
#include <cctype>
#include <cstring>

namespace bof3::save {
namespace {

using core::AppendLe;
using core::ByteReader;
using core::json::Value;
using core::json::Writer;

constexpr usize kHeaderBytes = sizeof(u32) * 4u; // magic, version, payload_size, payload_crc32
constexpr usize kHeaderVersionOffset = 4u;
constexpr usize kHeaderLengthOffset = 8u;
constexpr usize kHeaderCrcOffset = 12u;
constexpr usize kInitialPayloadReserve = 4096u;
constexpr usize kPs1RawBlockSize = 0x10B0u;
constexpr usize kPs1MemCardSizeBytes = 128u * 1024u;
constexpr usize kPs1SaveFileBytes = 0x12B0u;
constexpr usize kPs1CardBlockBytes = 8192u;
constexpr u64 kMsPerHour = 3600000u;
constexpr u64 kMsPerMinute = 60000u;
constexpr u64 kMsPerSecond = 1000u;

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
    if (!GetU32(r, count) || static_cast<u64>(count) * sizeof(T) > static_cast<u64>(r.Remaining())) return false;
    v.resize(count);
    for (u32 i = 0u; i < count; ++i) {
        const auto val = r.Le<T>();
        if (!val) return false;
        v[i] = *val;
    }
    return true;
}

void PutBitset(std::vector<byte>& out, const DynamicBitset& bs) {
    AppendLe<u32>(out, static_cast<u32>(bs.size()));
    AppendLe<u32>(out, static_cast<u32>(bs.Count()));
    for (const usize bit : bs) {
        AppendLe<u32>(out, static_cast<u32>(bit));
    }
}

[[nodiscard]] bool GetBitset(ByteReader& r, DynamicBitset& bs) {
    u32 bit_count = 0u;
    u32 set_count = 0u;
    if (!GetU32(r, bit_count) || !GetU32(r, set_count)) return false;
    if (set_count > r.Remaining() / sizeof(u32)) return false;
    bs.clear();
    bs.resize(bit_count, false);
    for (u32 i = 0u; i < set_count; ++i) {
        u32 idx = 0u;
        if (!GetU32(r, idx) || idx >= bit_count) return false;
        bs.Set(idx, true);
    }
    return true;
}

void PutFlagBank(std::vector<byte>& out, const FlagBank& f) {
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
    PutBitset(out, f.extended_flags);
}

[[nodiscard]] bool GetFlagBank(ByteReader& r, FlagBank& f) {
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
    if (!GetVec(r, f.masters_met) || !GetVec(r, f.masters_apprenticed)) return false;
    return GetBitset(r, f.extended_flags);
}

void PutMember(std::vector<byte>& out, const PartyMember& m) {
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

[[nodiscard]] bool GetMemberStats(ByteReader& r, PartyMember& m) {
    if (!GetI64(r, m.hp) || !GetI64(r, m.max_hp) || !GetI64(r, m.ap) || !GetI64(r, m.max_ap)) return false;
    if (!GetI64(r, m.power) || !GetI64(r, m.defense) || !GetI64(r, m.agility) || !GetI64(r, m.intelligence) ||
        !GetI64(r, m.willpower)) {
        return false;
    }
    return GetU32(r, m.status_mask) && GetI32(r, m.fatigue) && GetU8(r, m.master_id) && GetU8(r, m.master_level);
}

[[nodiscard]] bool GetMember(ByteReader& r, PartyMember& m) {
    if (!GetU32(r, m.character_id) || !GetStr(r, m.name) || !GetU8(r, m.age_stage)) return false;
    if (!GetBool(r, m.joined) || !GetBool(r, m.active) || !GetBool(r, m.is_leader)) return false;
    if (!GetU32(r, m.level) || !GetU64(r, m.exp)) return false;
    if (!GetMemberStats(r, m) || !GetVec(r, m.equip_slots)) return false;
    if (!GetVec(r, m.learned_abilities) || !GetVec(r, m.learned_enemy_skills) || !GetVec(r, m.spliced_genes)) {
        return false;
    }
    return GetBool(r, m.dragon_transformed) && GetU16(r, m.dragon_form_id);
}

void PutField(std::vector<byte>& out, const FieldState& f) {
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

[[nodiscard]] bool GetFieldActors(ByteReader& r, std::vector<FieldActor>& actors) {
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

[[nodiscard]] bool GetField(ByteReader& r, FieldState& f) {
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

void PutBattle(std::vector<byte>& out, const BattleState& b) {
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

[[nodiscard]] bool GetBattleEnemy(ByteReader& r, BattleEnemy& e) {
    return GetU16(r, e.enemy_id) && GetStr(r, e.name) && GetI64(r, e.hp) && GetI64(r, e.max_hp) && GetI64(r, e.ap) &&
           GetI64(r, e.max_ap) && GetU32(r, e.status_mask) && GetU8(r, e.ai_phase) && GetBool(r, e.alive);
}

[[nodiscard]] bool GetBattleHeader(ByteReader& r, BattleState& b) {
    return GetBool(r, b.in_battle) && GetU16(r, b.encounter_id) && GetU32(r, b.turn_number) && GetU8(r, b.phase) &&
           GetU8(r, b.active_actor_index) && GetU8(r, b.command_cursor) && GetU8(r, b.target_cursor);
}

[[nodiscard]] bool GetBattle(ByteReader& r, BattleState& b) {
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

void PutVm(std::vector<byte>& out, const ScriptVmState& vm) {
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

[[nodiscard]] bool GetVm(ByteReader& r, ScriptVmState& vm) {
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

[[nodiscard]] bool GetConfigAndFlags(ByteReader& r, SaveGame& game) {
    u8 msg_spd = 0u;
    if (!GetU8(r, msg_spd) || !GetU8(r, game.config.window_style) || !GetU8(r, game.config.window_clut) ||
        !GetBool(r, game.config.mono_sound) || !GetBool(r, game.config.autorun) ||
        !GetU8(r, game.config.controller_preset) || !GetBool(r, game.config.widescreen) ||
        !GetU8(r, game.config.ui_backend)) {
        return false;
    }
    game.config.message_speed = static_cast<i8>(msg_spd);
    return GetFlagBank(r, game.flags);
}

[[nodiscard]] bool GetMetaAndConfig(ByteReader& r, SaveGame& game) {
    if (!GetU8(r, game.game_mode) || !GetU8(r, game.return_mode) || !GetStr(r, game.hero_name) ||
        !GetU64(r, game.tick_count) || !GetU64(r, game.save_count)) {
        return false;
    }
    if (!GetU8(r, game.play_clock.hours) || !GetU8(r, game.play_clock.minutes) || !GetU8(r, game.play_clock.seconds) ||
        !GetU8(r, game.play_clock.thirtieths)) {
        return false;
    }
    if (!GetU32(r, game.rng.retail_seed) || !GetU64(r, game.rng.sideband_seed) || !GetU8(r, game.rng.rng_mode)) {
        return false;
    }
    return GetConfigAndFlags(r, game);
}

[[nodiscard]] bool GetProgression(ByteReader& r, Progression& prog) {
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

[[nodiscard]] bool GetPartyAndInventory(ByteReader& r, SaveGame& game) {
    u32 party_count = 0u;
    if (!GetU32(r, party_count) || party_count > r.Remaining()) return false;
    game.party.resize(party_count);
    for (auto& m : game.party) {
        if (!GetMember(r, m)) return false;
    }
    u32 stack_count = 0u;
    if (!GetI64(r, game.inventory.zenny) || !GetU32(r, stack_count) || stack_count > r.Remaining()) {
        return false;
    }
    game.inventory.stacks.resize(stack_count);
    for (auto& st : game.inventory.stacks) {
        if (!GetU16(r, st.item_id) || !GetU8(r, st.category) || !GetI32(r, st.quantity)) {
            return false;
        }
    }
    return GetVec(r, game.inventory.vital_items) && GetVec(r, game.inventory.ability_stock);
}

// --- JSON serialization helpers ---

template <typename T> void WriteUIntArray(Writer& w, StrView key, const std::vector<T>& vec) {
    w.Key(key).BeginArray();
    for (const T v : vec) w.value(static_cast<u64>(v));
    w.EndArray();
}

template <typename T, usize N> void WriteUIntFixed(Writer& w, StrView key, const std::array<T, N>& arr) {
    w.Key(key).BeginArray();
    for (const T v : arr) w.value(static_cast<u64>(v));
    w.EndArray();
}

void WriteFlagsJson(Writer& w, const FlagBank& f) {
    w.Key("flags").BeginObject();
    w.Key("scenario_rows").BeginArray();
    for (const auto& row : f.scenario_rows) {
        w.BeginArray();
        for (const u8 v : row) w.value(static_cast<u32>(v));
        w.EndArray();
    }
    w.EndArray();
    WriteUIntFixed(w, "event_flags", f.event_flags);
    WriteUIntFixed(w, "chest_flags", f.chest_flags);
    WriteUIntFixed(w, "search_spot_flags", f.search_spot_flags);
    WriteUIntFixed(w, "encountered_enemies", f.encountered_enemies);
    WriteUIntFixed(w, "identified_enemies", f.identified_enemies);
    WriteUIntFixed(w, "learned_abilities", f.learned_abilities);
    w.Key("found_genes").value(f.found_genes);
    WriteUIntArray(w, "masters_met", f.masters_met);
    WriteUIntArray(w, "masters_apprenticed", f.masters_apprenticed);
    w.Key("extended_flags_size").value(static_cast<u64>(f.extended_flags.size()));
    w.Key("extended_flags_set").BeginArray();
    for (const usize bit : f.extended_flags) w.value(static_cast<u64>(bit));
    w.EndArray();
    w.EndObject();
}

void WritePartyJson(Writer& w, const std::vector<PartyMember>& party) {
    w.Key("party").BeginArray();
    for (const auto& m : party) {
        w.BeginObject();
        w.Key("character_id").value(m.character_id);
        w.Key("name").value(m.name);
        w.Key("age_stage").value(static_cast<u32>(m.age_stage));
        w.Key("joined").value(m.joined);
        w.Key("active").value(m.active);
        w.Key("is_leader").value(m.is_leader);
        w.Key("level").value(m.level);
        w.Key("exp").value(m.exp);
        w.Key("hp").value(m.hp);
        w.Key("max_hp").value(m.max_hp);
        w.Key("ap").value(m.ap);
        w.Key("max_ap").value(m.max_ap);
        w.Key("power").value(m.power);
        w.Key("defense").value(m.defense);
        w.Key("agility").value(m.agility);
        w.Key("intelligence").value(m.intelligence);
        w.Key("willpower").value(m.willpower);
        w.Key("status_mask").value(m.status_mask);
        w.Key("fatigue").value(m.fatigue);
        w.Key("master_id").value(static_cast<u32>(m.master_id));
        w.Key("master_level").value(static_cast<u32>(m.master_level));
        WriteUIntArray(w, "equip_slots", m.equip_slots);
        WriteUIntArray(w, "learned_abilities", m.learned_abilities);
        WriteUIntArray(w, "learned_enemy_skills", m.learned_enemy_skills);
        WriteUIntArray(w, "spliced_genes", m.spliced_genes);
        w.Key("dragon_transformed").value(m.dragon_transformed);
        w.Key("dragon_form_id").value(static_cast<u32>(m.dragon_form_id));
        w.EndObject();
    }
    w.EndArray();
}

void WriteFieldAndBattleJson(Writer& w, const FieldState& f, const BattleState& b, const ScriptVmState& vm) {
    w.Key("field").BeginObject();
    w.Key("area_id").value(static_cast<u32>(f.area_id));
    w.Key("area_slug").value(f.area_slug);
    w.Key("player_x_fixed").value(f.player_x_fixed);
    w.Key("player_y_fixed").value(f.player_y_fixed);
    w.Key("player_z_fixed").value(f.player_z_fixed);
    w.Key("player_facing").value(static_cast<u32>(f.player_facing));
    w.Key("camera_yaw_deg").value(f.camera_yaw_deg);
    w.Key("camera_angle_12bit").value(static_cast<u32>(f.camera_angle_12bit));
    w.Key("encounter_gauge").value(f.encounter_gauge);
    w.Key("step_counter").value(f.step_counter);
    w.Key("return_area_id").value(static_cast<u32>(f.return_area_id));
    w.Key("return_x_fixed").value(f.return_x_fixed);
    w.Key("return_y_fixed").value(f.return_y_fixed);
    w.Key("return_pending").value(static_cast<u32>(f.return_pending));
    w.Key("actors").BeginArray();
    for (const auto& a : f.actors) {
        w.BeginObject()
            .Key("actor_id")
            .value(static_cast<u32>(a.actor_id))
            .Key("x_fixed")
            .value(a.x_fixed)
            .Key("y_fixed")
            .value(a.y_fixed)
            .Key("z_fixed")
            .value(a.z_fixed)
            .Key("facing")
            .value(static_cast<u32>(a.facing))
            .Key("anim_id")
            .value(static_cast<u32>(a.anim_id))
            .Key("state")
            .value(static_cast<u32>(a.state))
            .Key("visible")
            .value(a.visible)
            .EndObject();
    }
    w.EndArray().EndObject();

    w.Key("battle").BeginObject();
    w.Key("in_battle").value(b.in_battle);
    w.Key("encounter_id").value(static_cast<u32>(b.encounter_id));
    w.Key("turn_number").value(b.turn_number);
    w.Key("phase").value(static_cast<u32>(b.phase));
    w.Key("active_actor_index").value(static_cast<u32>(b.active_actor_index));
    w.Key("command_cursor").value(static_cast<u32>(b.command_cursor));
    w.Key("target_cursor").value(static_cast<u32>(b.target_cursor));
    w.Key("pending_exp").value(b.pending_exp);
    w.Key("pending_zenny").value(b.pending_zenny);
    WriteUIntArray(w, "pending_drops", b.pending_drops);
    WriteUIntArray(w, "turn_queue", b.turn_queue);
    w.Key("enemies").BeginArray();
    for (const auto& e : b.enemies) {
        w.BeginObject()
            .Key("enemy_id")
            .value(static_cast<u32>(e.enemy_id))
            .Key("name")
            .value(e.name)
            .Key("hp")
            .value(e.hp)
            .Key("max_hp")
            .value(e.max_hp)
            .Key("ap")
            .value(e.ap)
            .Key("max_ap")
            .value(e.max_ap)
            .Key("status_mask")
            .value(e.status_mask)
            .Key("ai_phase")
            .value(static_cast<u32>(e.ai_phase))
            .Key("alive")
            .value(e.alive)
            .EndObject();
    }
    w.EndArray().EndObject();

    w.Key("vm").BeginObject();
    w.Key("scenario_id").value(static_cast<u32>(vm.scenario_id));
    w.Key("scene_step").value(static_cast<u32>(vm.scene_step));
    w.Key("scene_substep").value(static_cast<u32>(vm.scene_substep));
    w.Key("scene_event_timer").value(static_cast<u32>(vm.scene_event_timer));
    w.Key("script_vars").BeginArray();
    for (const i32 sv : vm.script_vars) w.value(sv);
    w.EndArray();
    w.Key("vm_pc").value(vm.vm_pc);
    w.Key("vm_wait_ticks").value(vm.vm_wait_ticks);
    WriteUIntArray(w, "vm_call_stack", vm.vm_call_stack);
    w.Key("active_dialogue_id").value(vm.active_dialogue_id);
    w.Key("active_dialogue_cursor").value(vm.active_dialogue_cursor);
    w.EndObject();
}

// --- JSON deserialization helpers ---

template <typename T> void ReadUInt(const Value& obj, StrView key, T& out) noexcept {
    if (const auto* v = obj.find(key)) {
        if (const auto u = v->AsU64()) out = static_cast<T>(*u);
    }
}

template <typename T> void ReadInt(const Value& obj, StrView key, T& out) noexcept {
    if (const auto* v = obj.find(key)) {
        if (const auto i = v->AsI64()) out = static_cast<T>(*i);
    }
}

void ReadBool(const Value& obj, StrView key, bool& out) noexcept {
    if (const auto* v = obj.find(key)) {
        if (const auto b = v->AsBool()) out = *b;
    }
}

void ReadStr(const Value& obj, StrView key, Str& out) {
    if (const auto* v = obj.find(key)) {
        if (const auto s = v->AsString()) out = Str{*s};
    }
}

template <typename T> void ReadUIntVec(const Value& obj, StrView key, std::vector<T>& out) {
    out.clear();
    const auto* v = obj.find(key);
    const auto* arr = v ? v->AsArray() : nullptr;
    if (!arr) return;
    out.reserve(arr->size());
    for (const auto& elem : *arr) {
        if (const auto u = elem.AsU64()) out.push_back(static_cast<T>(*u));
    }
}

template <typename T, usize N> void ReadUIntFixed(const Value& obj, StrView key, std::array<T, N>& out) noexcept {
    const auto* v = obj.find(key);
    const auto* arr = v ? v->AsArray() : nullptr;
    if (!arr) return;
    const usize count = std::min(N, arr->size());
    for (usize i = 0u; i < count; ++i) {
        if (const auto u = (*arr)[i].AsU64()) out[i] = static_cast<T>(*u);
    }
}

void ReadFlagsJson(const Value& root, FlagBank& f) {
    const auto* obj = root.find("flags");
    if (!obj || !obj->IsObject()) return;
    if (const auto* rows = obj->find("scenario_rows"); rows && rows->AsArray()) {
        const auto& arr = *rows->AsArray();
        const usize rcount = std::min(f.scenario_rows.size(), arr.size());
        for (usize r = 0u; r < rcount; ++r) {
            if (const auto* row_arr = arr[r].AsArray()) {
                const usize ccount = std::min(f.scenario_rows[r].size(), row_arr->size());
                for (usize c = 0u; c < ccount; ++c) {
                    if (const auto u = (*row_arr)[c].AsU64()) f.scenario_rows[r][c] = static_cast<u8>(*u);
                }
            }
        }
    }
    ReadUIntFixed(*obj, "event_flags", f.event_flags);
    ReadUIntFixed(*obj, "chest_flags", f.chest_flags);
    ReadUIntFixed(*obj, "search_spot_flags", f.search_spot_flags);
    ReadUIntFixed(*obj, "encountered_enemies", f.encountered_enemies);
    ReadUIntFixed(*obj, "identified_enemies", f.identified_enemies);
    ReadUIntFixed(*obj, "learned_abilities", f.learned_abilities);
    ReadUInt(*obj, "found_genes", f.found_genes);
    ReadUIntVec(*obj, "masters_met", f.masters_met);
    ReadUIntVec(*obj, "masters_apprenticed", f.masters_apprenticed);
    u64 ext_size = 0u;
    ReadUInt(*obj, "extended_flags_size", ext_size);
    f.extended_flags.clear();
    f.extended_flags.resize(static_cast<usize>(ext_size), false);
    if (const auto* set_v = obj->find("extended_flags_set"); set_v && set_v->AsArray()) {
        for (const auto& elem : *set_v->AsArray()) {
            if (const auto bit = elem.AsU64(); bit && *bit < f.extended_flags.size()) {
                f.extended_flags.Set(static_cast<usize>(*bit), true);
            }
        }
    }
}

void ReadPartyJson(const Value& root, std::vector<PartyMember>& party) {
    party.clear();
    const auto* arr_v = root.find("party");
    const auto* arr = arr_v ? arr_v->AsArray() : nullptr;
    if (!arr) return;
    party.reserve(arr->size());
    for (const auto& mv : *arr) {
        if (!mv.IsObject()) continue;
        PartyMember m{};
        ReadUInt(mv, "character_id", m.character_id);
        ReadStr(mv, "name", m.name);
        ReadUInt(mv, "age_stage", m.age_stage);
        ReadBool(mv, "joined", m.joined);
        ReadBool(mv, "active", m.active);
        ReadBool(mv, "is_leader", m.is_leader);
        ReadUInt(mv, "level", m.level);
        ReadUInt(mv, "exp", m.exp);
        ReadInt(mv, "hp", m.hp);
        ReadInt(mv, "max_hp", m.max_hp);
        ReadInt(mv, "ap", m.ap);
        ReadInt(mv, "max_ap", m.max_ap);
        ReadInt(mv, "power", m.power);
        ReadInt(mv, "defense", m.defense);
        ReadInt(mv, "agility", m.agility);
        ReadInt(mv, "intelligence", m.intelligence);
        ReadInt(mv, "willpower", m.willpower);
        ReadUInt(mv, "status_mask", m.status_mask);
        ReadInt(mv, "fatigue", m.fatigue);
        ReadUInt(mv, "master_id", m.master_id);
        ReadUInt(mv, "master_level", m.master_level);
        ReadUIntVec(mv, "equip_slots", m.equip_slots);
        ReadUIntVec(mv, "learned_abilities", m.learned_abilities);
        ReadUIntVec(mv, "learned_enemy_skills", m.learned_enemy_skills);
        ReadUIntVec(mv, "spliced_genes", m.spliced_genes);
        ReadBool(mv, "dragon_transformed", m.dragon_transformed);
        ReadUInt(mv, "dragon_form_id", m.dragon_form_id);
        party.push_back(std::move(m));
    }
}

void ReadFieldJson(const Value& root, FieldState& f) {
    const auto* obj = root.find("field");
    if (!obj || !obj->IsObject()) return;
    ReadUInt(*obj, "area_id", f.area_id);
    ReadStr(*obj, "area_slug", f.area_slug);
    ReadInt(*obj, "player_x_fixed", f.player_x_fixed);
    ReadInt(*obj, "player_y_fixed", f.player_y_fixed);
    ReadInt(*obj, "player_z_fixed", f.player_z_fixed);
    ReadUInt(*obj, "player_facing", f.player_facing);
    if (const auto* yaw = obj->find("camera_yaw_deg"); yaw && yaw->AsF64()) {
        f.camera_yaw_deg = static_cast<f32>(*yaw->AsF64());
    }
    ReadUInt(*obj, "camera_angle_12bit", f.camera_angle_12bit);
    ReadUInt(*obj, "encounter_gauge", f.encounter_gauge);
    ReadUInt(*obj, "step_counter", f.step_counter);
    ReadUInt(*obj, "return_area_id", f.return_area_id);
    ReadInt(*obj, "return_x_fixed", f.return_x_fixed);
    ReadInt(*obj, "return_y_fixed", f.return_y_fixed);
    ReadUInt(*obj, "return_pending", f.return_pending);
    f.actors.clear();
    if (const auto* actors = obj->find("actors"); actors && actors->AsArray()) {
        for (const auto& av : *actors->AsArray()) {
            if (!av.IsObject()) continue;
            FieldActor a{};
            ReadUInt(av, "actor_id", a.actor_id);
            ReadInt(av, "x_fixed", a.x_fixed);
            ReadInt(av, "y_fixed", a.y_fixed);
            ReadInt(av, "z_fixed", a.z_fixed);
            ReadUInt(av, "facing", a.facing);
            ReadUInt(av, "anim_id", a.anim_id);
            ReadUInt(av, "state", a.state);
            ReadBool(av, "visible", a.visible);
            f.actors.push_back(a);
        }
    }
}

void ReadBattleAndVmJson(const Value& root, BattleState& b, ScriptVmState& vm) {
    if (const auto* obj = root.find("battle"); obj && obj->IsObject()) {
        ReadBool(*obj, "in_battle", b.in_battle);
        ReadUInt(*obj, "encounter_id", b.encounter_id);
        ReadUInt(*obj, "turn_number", b.turn_number);
        ReadUInt(*obj, "phase", b.phase);
        ReadUInt(*obj, "active_actor_index", b.active_actor_index);
        ReadUInt(*obj, "command_cursor", b.command_cursor);
        ReadUInt(*obj, "target_cursor", b.target_cursor);
        ReadUInt(*obj, "pending_exp", b.pending_exp);
        ReadUInt(*obj, "pending_zenny", b.pending_zenny);
        ReadUIntVec(*obj, "pending_drops", b.pending_drops);
        ReadUIntVec(*obj, "turn_queue", b.turn_queue);
        b.enemies.clear();
        if (const auto* enemies = obj->find("enemies"); enemies && enemies->AsArray()) {
            for (const auto& ev : *enemies->AsArray()) {
                if (!ev.IsObject()) continue;
                BattleEnemy e{};
                ReadUInt(ev, "enemy_id", e.enemy_id);
                ReadStr(ev, "name", e.name);
                ReadInt(ev, "hp", e.hp);
                ReadInt(ev, "max_hp", e.max_hp);
                ReadInt(ev, "ap", e.ap);
                ReadInt(ev, "max_ap", e.max_ap);
                ReadUInt(ev, "status_mask", e.status_mask);
                ReadUInt(ev, "ai_phase", e.ai_phase);
                ReadBool(ev, "alive", e.alive);
                b.enemies.push_back(std::move(e));
            }
        }
    }
    if (const auto* vmo = root.find("vm"); vmo && vmo->IsObject()) {
        ReadUInt(*vmo, "scenario_id", vm.scenario_id);
        ReadUInt(*vmo, "scene_step", vm.scene_step);
        ReadUInt(*vmo, "scene_substep", vm.scene_substep);
        ReadUInt(*vmo, "scene_event_timer", vm.scene_event_timer);
        if (const auto* sv = vmo->find("script_vars"); sv && sv->AsArray()) {
            const auto& arr = *sv->AsArray();
            const usize count = std::min(vm.script_vars.size(), arr.size());
            for (usize i = 0u; i < count; ++i) {
                if (const auto val = arr[i].AsI64()) vm.script_vars[i] = static_cast<i32>(*val);
            }
        }
        ReadUInt(*vmo, "vm_pc", vm.vm_pc);
        ReadUInt(*vmo, "vm_wait_ticks", vm.vm_wait_ticks);
        ReadUIntVec(*vmo, "vm_call_stack", vm.vm_call_stack);
        ReadUInt(*vmo, "active_dialogue_id", vm.active_dialogue_id);
        ReadUInt(*vmo, "active_dialogue_cursor", vm.active_dialogue_cursor);
    }
}

void ReadMetaAndInventoryJson(const Value& root, SaveGame& game) {
    ReadUInt(root, "game_mode", game.game_mode);
    ReadUInt(root, "return_mode", game.return_mode);
    ReadStr(root, "hero_name", game.hero_name);
    ReadUInt(root, "tick_count", game.tick_count);
    ReadUInt(root, "save_count", game.save_count);
    if (const auto* clk = root.find("play_clock"); clk && clk->IsObject()) {
        ReadUInt(*clk, "hours", game.play_clock.hours);
        ReadUInt(*clk, "minutes", game.play_clock.minutes);
        ReadUInt(*clk, "seconds", game.play_clock.seconds);
        ReadUInt(*clk, "thirtieths", game.play_clock.thirtieths);
    }
    if (const auto* rng = root.find("rng"); rng && rng->IsObject()) {
        ReadUInt(*rng, "retail_seed", game.rng.retail_seed);
        ReadUInt(*rng, "sideband_seed", game.rng.sideband_seed);
        ReadUInt(*rng, "rng_mode", game.rng.rng_mode);
    }
    if (const auto* cfg = root.find("config"); cfg && cfg->IsObject()) {
        ReadInt(*cfg, "message_speed", game.config.message_speed);
        ReadUInt(*cfg, "window_style", game.config.window_style);
        ReadUInt(*cfg, "window_clut", game.config.window_clut);
        ReadBool(*cfg, "mono_sound", game.config.mono_sound);
        ReadBool(*cfg, "autorun", game.config.autorun);
        ReadUInt(*cfg, "controller_preset", game.config.controller_preset);
        ReadBool(*cfg, "widescreen", game.config.widescreen);
        ReadUInt(*cfg, "ui_backend", game.config.ui_backend);
    }
    if (const auto* prog = root.find("progression"); prog && prog->IsObject()) {
        ReadUInt(*prog, "chapter", game.progression.chapter);
        ReadUInt(*prog, "battle_count", game.progression.battle_count);
        ReadUInt(*prog, "total_zenny_earned", game.progression.total_zenny_earned);
        ReadUInt(*prog, "chests_opened", game.progression.chests_opened);
        ReadUInt(*prog, "search_spots_found", game.progression.search_spots_found);
        ReadUInt(*prog, "fishing_sessions", game.progression.fishing_sessions);
        ReadUInt(*prog, "fishing_rank", game.progression.fishing_rank);
        ReadUInt(*prog, "master_battle_streak", game.progression.master_battle_streak);
        ReadInt(*prog, "fairy_count", game.progression.fairy_count);
        ReadUInt(*prog, "fairy_culture", game.progression.fairy_culture);
        ReadUInt(*prog, "fairy_job_progress", game.progression.fairy_job_progress);
        ReadUInt(*prog, "desert_clock", game.progression.desert.clock);
        ReadUInt(*prog, "desert_days", game.progression.desert.days);
        ReadUInt(*prog, "desert_reserve", game.progression.desert.reserve);
    }
    if (const auto* inv = root.find("inventory"); inv && inv->IsObject()) {
        ReadInt(*inv, "zenny", game.inventory.zenny);
        game.inventory.stacks.clear();
        if (const auto* stacks = inv->find("stacks"); stacks && stacks->AsArray()) {
            for (const auto& sv : *stacks->AsArray()) {
                if (!sv.IsObject()) continue;
                ItemStack st{};
                ReadUInt(sv, "item_id", st.item_id);
                ReadUInt(sv, "category", st.category);
                ReadInt(sv, "quantity", st.quantity);
                game.inventory.stacks.push_back(st);
            }
        }
        ReadUIntVec(*inv, "vital_items", game.inventory.vital_items);
        ReadUIntVec(*inv, "ability_stock", game.inventory.ability_stock);
    }
}

[[nodiscard]] SaveError MapArchiveError(io::SaveArchiveError err) noexcept {
    switch (err) {
    case io::SaveArchiveError::InvalidMagic:
        return SaveError::InvalidMagic;
    case io::SaveArchiveError::UnsupportedSchema:
        return SaveError::UnsupportedVersion;
    case io::SaveArchiveError::Truncated:
        return SaveError::Truncated;
    case io::SaveArchiveError::ChecksumMismatch:
        return SaveError::ChecksumMismatch;
    default:
        return SaveError::Malformed;
    }
}

[[nodiscard]] bool LooksLikeJson(ByteSpan bytes) noexcept {
    for (const byte b : bytes) {
        const unsigned char ch = static_cast<unsigned char>(b);
        if (std::isspace(ch) != 0) continue;
        return ch == '{';
    }
    return false;
}

} // namespace

std::vector<byte> SerializeSaveGame(const SaveGame& game) {
    std::vector<byte> payload;
    payload.reserve(kInitialPayloadReserve);

    payload.push_back(byte{game.game_mode});
    payload.push_back(byte{game.return_mode});
    PutStr(payload, game.hero_name);
    AppendLe<u64>(payload, game.tick_count);
    AppendLe<u64>(payload, game.save_count);

    payload.push_back(byte{game.play_clock.hours});
    payload.push_back(byte{game.play_clock.minutes});
    payload.push_back(byte{game.play_clock.seconds});
    payload.push_back(byte{game.play_clock.thirtieths});

    AppendLe<u32>(payload, game.rng.retail_seed);
    AppendLe<u64>(payload, game.rng.sideband_seed);
    payload.push_back(byte{game.rng.rng_mode});

    payload.push_back(byte{static_cast<u8>(game.config.message_speed)});
    payload.push_back(byte{game.config.window_style});
    payload.push_back(byte{game.config.window_clut});
    PutBool(payload, game.config.mono_sound);
    PutBool(payload, game.config.autorun);
    payload.push_back(byte{game.config.controller_preset});
    PutBool(payload, game.config.widescreen);
    payload.push_back(byte{game.config.ui_backend});

    PutFlagBank(payload, game.flags);

    AppendLe<u32>(payload, game.progression.chapter);
    AppendLe<u32>(payload, game.progression.battle_count);
    AppendLe<u32>(payload, game.progression.total_zenny_earned);
    AppendLe<u32>(payload, game.progression.chests_opened);
    AppendLe<u32>(payload, game.progression.search_spots_found);
    AppendLe<u32>(payload, game.progression.fishing_sessions);
    payload.push_back(byte{game.progression.fishing_rank});
    payload.push_back(byte{game.progression.master_battle_streak});
    payload.push_back(byte{static_cast<u8>(game.progression.fairy_count)});
    payload.push_back(byte{game.progression.fairy_culture});
    payload.push_back(byte{game.progression.fairy_job_progress});
    AppendLe<u16>(payload, game.progression.desert.clock);
    payload.push_back(byte{game.progression.desert.days});
    payload.push_back(byte{game.progression.desert.reserve});

    AppendLe<u32>(payload, static_cast<u32>(game.party.size()));
    for (const auto& m : game.party) PutMember(payload, m);

    PutI64(payload, game.inventory.zenny);
    AppendLe<u32>(payload, static_cast<u32>(game.inventory.stacks.size()));
    for (const auto& st : game.inventory.stacks) {
        AppendLe<u16>(payload, st.item_id);
        payload.push_back(byte{st.category});
        PutI32(payload, st.quantity);
    }
    PutVec(payload, game.inventory.vital_items);
    PutVec(payload, game.inventory.ability_stock);

    PutField(payload, game.field);
    PutBattle(payload, game.battle);
    PutVm(payload, game.vm);

    std::vector<byte> out;
    out.reserve(kHeaderBytes + payload.size());
    AppendLe<u32>(out, kWorldSnapshotMagic);
    AppendLe<u32>(out, kWorldSnapshotVersion);
    AppendLe<u32>(out, static_cast<u32>(payload.size()));
    AppendLe<u32>(out, core::Crc32(ByteSpan{payload}));
    out.insert(out.end(), payload.begin(), payload.end());
    return out;
}

Expected<SaveGame, SaveError> DeserializeSaveGame(ByteSpan bytes) {
    if (bytes.size() < kHeaderBytes) return std::unexpected(SaveError::Truncated);
    const u32 magic = core::LoadLe<u32>(bytes.data() + 0u);
    const u32 version = core::LoadLe<u32>(bytes.data() + kHeaderVersionOffset);
    const u32 payload_len = core::LoadLe<u32>(bytes.data() + kHeaderLengthOffset);
    const u32 expected_crc = core::LoadLe<u32>(bytes.data() + kHeaderCrcOffset);

    if (magic != kWorldSnapshotMagic) return std::unexpected(SaveError::InvalidMagic);
    if (version != kWorldSnapshotVersion) return std::unexpected(SaveError::UnsupportedVersion);
    if (static_cast<u64>(kHeaderBytes) + static_cast<u64>(payload_len) != static_cast<u64>(bytes.size())) {
        return std::unexpected(SaveError::Truncated);
    }

    const ByteSpan payload = bytes.subspan(kHeaderBytes, payload_len);
    if (core::Crc32(payload) != expected_crc) return std::unexpected(SaveError::ChecksumMismatch);

    ByteReader r{payload};
    SaveGame game{};
    if (!GetMetaAndConfig(r, game) || !GetProgression(r, game.progression) || !GetPartyAndInventory(r, game) ||
        !GetField(r, game.field) || !GetBattle(r, game.battle) || !GetVm(r, game.vm) || r.Remaining() != 0u) {
        return std::unexpected(SaveError::Malformed);
    }
    return game;
}

Str ToJSON(const SaveGame& game) {
    Writer w(kInitialPayloadReserve);
    w.BeginObject();
    w.Key("format").value("bof3_save_json");
    w.Key("version").value(kWorldSnapshotVersion);
    w.Key("game_mode").value(static_cast<u32>(game.game_mode));
    w.Key("return_mode").value(static_cast<u32>(game.return_mode));
    w.Key("hero_name").value(game.hero_name);
    w.Key("tick_count").value(game.tick_count);
    w.Key("save_count").value(game.save_count);

    w.Key("play_clock")
        .BeginObject()
        .Key("hours")
        .value(static_cast<u32>(game.play_clock.hours))
        .Key("minutes")
        .value(static_cast<u32>(game.play_clock.minutes))
        .Key("seconds")
        .value(static_cast<u32>(game.play_clock.seconds))
        .Key("thirtieths")
        .value(static_cast<u32>(game.play_clock.thirtieths))
        .EndObject();

    w.Key("rng")
        .BeginObject()
        .Key("retail_seed")
        .value(game.rng.retail_seed)
        .Key("sideband_seed")
        .value(game.rng.sideband_seed)
        .Key("rng_mode")
        .value(static_cast<u32>(game.rng.rng_mode))
        .EndObject();

    w.Key("config")
        .BeginObject()
        .Key("message_speed")
        .value(static_cast<i32>(game.config.message_speed))
        .Key("window_style")
        .value(static_cast<u32>(game.config.window_style))
        .Key("window_clut")
        .value(static_cast<u32>(game.config.window_clut))
        .Key("mono_sound")
        .value(game.config.mono_sound)
        .Key("autorun")
        .value(game.config.autorun)
        .Key("controller_preset")
        .value(static_cast<u32>(game.config.controller_preset))
        .Key("widescreen")
        .value(game.config.widescreen)
        .Key("ui_backend")
        .value(static_cast<u32>(game.config.ui_backend))
        .EndObject();

    WriteFlagsJson(w, game.flags);

    w.Key("progression")
        .BeginObject()
        .Key("chapter")
        .value(game.progression.chapter)
        .Key("battle_count")
        .value(game.progression.battle_count)
        .Key("total_zenny_earned")
        .value(game.progression.total_zenny_earned)
        .Key("chests_opened")
        .value(game.progression.chests_opened)
        .Key("search_spots_found")
        .value(game.progression.search_spots_found)
        .Key("fishing_sessions")
        .value(game.progression.fishing_sessions)
        .Key("fishing_rank")
        .value(static_cast<u32>(game.progression.fishing_rank))
        .Key("master_battle_streak")
        .value(static_cast<u32>(game.progression.master_battle_streak))
        .Key("fairy_count")
        .value(static_cast<i32>(game.progression.fairy_count))
        .Key("fairy_culture")
        .value(static_cast<u32>(game.progression.fairy_culture))
        .Key("fairy_job_progress")
        .value(static_cast<u32>(game.progression.fairy_job_progress))
        .Key("desert_clock")
        .value(static_cast<u32>(game.progression.desert.clock))
        .Key("desert_days")
        .value(static_cast<u32>(game.progression.desert.days))
        .Key("desert_reserve")
        .value(static_cast<u32>(game.progression.desert.reserve))
        .EndObject();

    WritePartyJson(w, game.party);

    w.Key("inventory").BeginObject().Key("zenny").value(game.inventory.zenny).Key("stacks").BeginArray();
    for (const auto& st : game.inventory.stacks) {
        w.BeginObject()
            .Key("item_id")
            .value(static_cast<u32>(st.item_id))
            .Key("category")
            .value(static_cast<u32>(st.category))
            .Key("quantity")
            .value(st.quantity)
            .EndObject();
    }
    w.EndArray();
    WriteUIntArray(w, "vital_items", game.inventory.vital_items);
    WriteUIntArray(w, "ability_stock", game.inventory.ability_stock);
    w.EndObject();

    WriteFieldAndBattleJson(w, game.field, game.battle, game.vm);
    w.EndObject();
    return w.Take();
}

Expected<SaveGame, SaveError> FromJSON(StrView json_text) {
    auto parsed = core::json::ParseText(json_text);
    if (!parsed || !parsed->IsObject()) return std::unexpected(SaveError::Malformed);
    const Value& root = *parsed;
    SaveGame game{};
    ReadMetaAndInventoryJson(root, game);
    ReadFlagsJson(root, game.flags);
    ReadPartyJson(root, game.party);
    ReadFieldJson(root, game.field);
    ReadBattleAndVmJson(root, game.battle, game.vm);
    return game;
}

Expected<void, SaveError> ArchiveFormat::SaveToSlot(io::ISaveSlotStore& store, StrView slot_id, const SaveGame& game,
                                                    StrView title) {
    const auto raw = SerializeSaveGame(game);
    auto compressed = io::ZstdCompress(ByteSpan{raw});
    if (!compressed) return std::unexpected(SaveError::CompressionError);

    io::SaveSlotRecord rec{};
    rec.id = std::string{slot_id};
    rec.title = std::string{title};
    rec.format_version = kWorldSnapshotVersion;
    rec.playtime_ms = static_cast<u64>(game.play_clock.hours) * kMsPerHour +
                      static_cast<u64>(game.play_clock.minutes) * kMsPerMinute +
                      static_cast<u64>(game.play_clock.seconds) * kMsPerSecond;
    rec.payload = std::move(*compressed);
    const auto saved = store.SaveSlot(std::move(rec));
    if (!saved) return std::unexpected(MapArchiveError(saved.error()));
    return {};
}

Expected<SaveGame, SaveError> ArchiveFormat::LoadFromSlot(const io::ISaveSlotStore& store, StrView slot_id) {
    const auto rec = store.LoadSlot(slot_id);
    if (!rec) return std::unexpected(SaveError::SlotNotFound);
    auto decompressed = io::ZstdDecompress(ByteSpan{rec->payload});
    if (!decompressed) return std::unexpected(SaveError::CompressionError);
    return DeserializeSaveGame(ByteSpan{*decompressed});
}

Expected<std::vector<byte>, SaveError> ArchiveFormat::Encode(const SaveGame& game, StrView slot_id, StrView title) {
    io::MemorySaveSlotStore store{"bof3"};
    const auto saved = SaveToSlot(store, slot_id, game, title);
    if (!saved) return std::unexpected(saved.error());
    auto encoded = io::EncodeSaveArchive(store.ExportArchive());
    if (!encoded) return std::unexpected(MapArchiveError(encoded.error()));
    return *encoded;
}

Expected<SaveGame, SaveError> ArchiveFormat::Decode(ByteSpan archive_bytes, StrView slot_id) {
    auto archive = io::DecodeSaveArchive(archive_bytes);
    if (!archive) return std::unexpected(MapArchiveError(archive.error()));
    if (archive->slots.empty()) return std::unexpected(SaveError::SlotNotFound);

    const io::SaveSlotRecord* target = slot_id.empty() ? &archive->slots.front() : archive->FindSlot(slot_id);
    if (target == nullptr) return std::unexpected(SaveError::SlotNotFound);

    auto decompressed = io::ZstdDecompress(ByteSpan{target->payload});
    if (!decompressed) return std::unexpected(SaveError::CompressionError);
    return DeserializeSaveGame(ByteSpan{*decompressed});
}

Expected<std::vector<byte>, SaveError> Save(const SaveGame& game, Format format) {
    switch (format) {
    case Format::Binary:
        return SerializeSaveGame(game);
    case Format::Archive:
        return ArchiveFormat::Encode(game);
    case Format::Json: {
        const Str json = ToJSON(game);
        std::vector<byte> out(json.size());
        if (!json.empty()) std::memcpy(out.data(), json.data(), json.size());
        return out;
    }
    case Format::MemoryCard:
        return MemoryCardFormat::ExportMemoryCard(game);
    case Format::RawPs1Block:
        return MemoryCardFormat::ExportRawPs1Block(game);
    }
    return std::unexpected(SaveError::Malformed);
}

[[nodiscard]] bool HasMagicPrefix(ByteSpan bytes, StrView tag) noexcept {
    return bytes.size() >= tag.size() && std::memcmp(bytes.data(), tag.data(), tag.size()) == 0;
}

Expected<SaveGame, SaveError> Load(ByteSpan bytes) {
    if (HasMagicPrefix(bytes, "OBSV")) return ArchiveFormat::Decode(bytes);
    if (HasMagicPrefix(bytes, "OBWS")) return DeserializeSaveGame(bytes);
    if (LooksLikeJson(bytes)) {
        return FromJSON(StrView{reinterpret_cast<const char*>(bytes.data()), bytes.size()});
    }
    if (bytes.size() == kPs1MemCardSizeBytes && HasMagicPrefix(bytes, "MC")) {
        return MemoryCardFormat::ImportMemoryCard(bytes);
    }
    const bool is_sc_block =
        (bytes.size() == kPs1CardBlockBytes || bytes.size() == kPs1SaveFileBytes) && HasMagicPrefix(bytes, "SC");
    if (is_sc_block || bytes.size() == kPs1RawBlockSize) {
        return MemoryCardFormat::ImportPs1Block(bytes);
    }
    return std::unexpected(SaveError::InvalidMagic);
}

} // namespace bof3::save
