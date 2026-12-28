// [bof3:save-game] Abstracted BOF3 SaveGame binary/JSON/ArchiveFormat codecs and magic-sniffing loader.
#include <bof3/assets/schema/content.hpp>
#include <bof3/systems/core/flag_bank.hpp>
#include <bof3/systems/core/scenario_state.hpp>
#include <bof3/systems/field/camp_menu.hpp>
#include <bof3/systems/party/party.hpp>
#include <bof3/systems/save/world_snapshot.hpp>
#include <engine/core/bytes.hpp>
#include <engine/core/hash.hpp>
#include <engine/core/vfs/async_vfs.hpp>

#include <algorithm>
#include <bit>
#include <cctype>
#include <cstring>
#include <format>

namespace bof3::save {
namespace {

using ::core::AppendLe;
using ::core::ByteReader;

constexpr usize kHeaderBytes = sizeof(u32) * 4u; // magic, version, payload_size, payload_crc32
constexpr usize kHeaderVersionOffset = 4u;
constexpr usize kHeaderLengthOffset = 8u;
constexpr usize kHeaderCrcOffset = 12u;
constexpr usize kInitialPayloadReserve = 4096u;
constexpr usize kFieldActorWireBytes = 18u;
constexpr usize kBattleEnemyWireBytes = 44u;
constexpr usize kPartyMemberMinWireBytes = 124u;
constexpr usize kItemStackWireBytes = 7u;
constexpr usize kPs1RawBlockSize = 0x10B0u;
constexpr usize kPs1MemCardSizeBytes = 128u * 1024u;
constexpr usize kPs1SaveFileBytes = 0x12B0u;
constexpr usize kPs1CardBlockBytes = 8192u;
constexpr u64 kMsPerHour = 3600000u;
constexpr u64 kMsPerMinute = 60000u;
constexpr u64 kMsPerSecond = 1000u;

struct DecodeBudget {
    usize used = 0u;
    usize limit = kMaxSaveDecodeBudgetBytes;

    [[nodiscard]] bool Charge(usize bytes) noexcept {
        if (bytes > limit - used) return false;
        used += bytes;
        return true;
    }

    [[nodiscard]] bool ChargeArray(usize count, usize elem_size) noexcept {
        if (elem_size == 0u) return true;
        if (count > (limit - used) / elem_size) return false;
        used += count * elem_size;
        return true;
    }
};

void PutCount(std::vector<byte>& out, usize count) {
    AppendLe<u32>(out, static_cast<u32>(count));
}

void PutBool(std::vector<byte>& out, bool v) {
    out.push_back(byte{u8{v}});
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

[[nodiscard]] bool GetStr(ByteReader& r, Str& out, DecodeBudget& budget) {
    u32 len = 0u;
    if (!GetU32(r, len) || len > r.Remaining() || !budget.Charge(len)) return false;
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

template <typename T> [[nodiscard]] bool GetVec(ByteReader& r, std::vector<T>& v, DecodeBudget& budget) {
    u32 count = 0u;
    if (!GetU32(r, count) || static_cast<usize>(count) > r.Remaining() / sizeof(T)) return false;
    if (!budget.ChargeArray(count, sizeof(T))) return false;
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
        PutCount(out, bit);
    }
}

[[nodiscard]] bool GetBitset(ByteReader& r, DynamicBitset& bs, DecodeBudget& budget) {
    u32 bit_count = 0u;
    u32 set_count = 0u;
    if (!GetU32(r, bit_count) || !GetU32(r, set_count)) return false;
    if (bit_count > kMaxExtendedFlagBits || static_cast<usize>(set_count) > r.Remaining() / sizeof(u32)) return false;
    const usize bitmap_bytes = (static_cast<usize>(bit_count) + 7u) / 8u;
    if (!budget.Charge(bitmap_bytes) || !budget.ChargeArray(set_count, sizeof(u32))) return false;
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

[[nodiscard]] bool GetFlagBank(ByteReader& r, FlagBank& f, DecodeBudget& budget) {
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
    if (!GetVec(r, f.masters_met, budget) || !GetVec(r, f.masters_apprenticed, budget)) return false;
    return GetBitset(r, f.extended_flags, budget);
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
    PutBool(out, m.master_special_reward_claimed);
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
    return GetU32(r, m.status_mask) && GetI32(r, m.fatigue) && GetU8(r, m.master_id) && GetU8(r, m.master_level) &&
           GetBool(r, m.master_special_reward_claimed);
}

[[nodiscard]] bool GetMember(ByteReader& r, PartyMember& m, DecodeBudget& budget) {
    if (!GetU32(r, m.character_id) || !GetStr(r, m.name, budget) || !GetU8(r, m.age_stage)) return false;
    if (!GetBool(r, m.joined) || !GetBool(r, m.active) || !GetBool(r, m.is_leader)) return false;
    if (!GetU32(r, m.level) || !GetU64(r, m.exp)) return false;
    if (!GetMemberStats(r, m) || !GetVec(r, m.equip_slots, budget)) return false;
    if (!GetVec(r, m.learned_abilities, budget) || !GetVec(r, m.learned_enemy_skills, budget) ||
        !GetVec(r, m.spliced_genes, budget)) {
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

[[nodiscard]] bool GetFieldActors(ByteReader& r, std::vector<FieldActor>& actors, DecodeBudget& budget) {
    u32 count = 0u;
    if (!GetU32(r, count) || static_cast<usize>(count) > r.Remaining() / kFieldActorWireBytes) return false;
    if (!budget.ChargeArray(count, sizeof(FieldActor))) return false;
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

[[nodiscard]] bool GetField(ByteReader& r, FieldState& f, DecodeBudget& budget) {
    if (!GetU16(r, f.area_id) || !GetStr(r, f.area_slug, budget)) return false;
    if (!GetI32(r, f.player_x_fixed) || !GetI32(r, f.player_y_fixed) || !GetI32(r, f.player_z_fixed)) return false;
    if (!GetU8(r, f.player_facing) || !GetF32(r, f.camera_yaw_deg) || !GetU16(r, f.camera_angle_12bit)) return false;
    if (!GetU32(r, f.encounter_gauge) || !GetU32(r, f.step_counter)) return false;
    if (!GetU16(r, f.return_area_id) || !GetI32(r, f.return_x_fixed) || !GetI32(r, f.return_y_fixed) ||
        !GetU8(r, f.return_pending)) {
        return false;
    }
    return GetFieldActors(r, f.actors, budget);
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

[[nodiscard]] bool GetBattleEnemy(ByteReader& r, BattleEnemy& e, DecodeBudget& budget) {
    return GetU16(r, e.enemy_id) && GetStr(r, e.name, budget) && GetI64(r, e.hp) && GetI64(r, e.max_hp) &&
           GetI64(r, e.ap) && GetI64(r, e.max_ap) && GetU32(r, e.status_mask) && GetU8(r, e.ai_phase) &&
           GetBool(r, e.alive);
}

[[nodiscard]] bool GetBattleHeader(ByteReader& r, BattleState& b) {
    return GetBool(r, b.in_battle) && GetU16(r, b.encounter_id) && GetU32(r, b.turn_number) && GetU8(r, b.phase) &&
           GetU8(r, b.active_actor_index) && GetU8(r, b.command_cursor) && GetU8(r, b.target_cursor);
}

[[nodiscard]] bool GetBattle(ByteReader& r, BattleState& b, DecodeBudget& budget) {
    if (!GetBattleHeader(r, b)) return false;
    if (!GetU64(r, b.pending_exp) || !GetU64(r, b.pending_zenny)) return false;
    if (!GetVec(r, b.pending_drops, budget) || !GetVec(r, b.turn_queue, budget)) return false;
    u32 count = 0u;
    if (!GetU32(r, count) || static_cast<usize>(count) > r.Remaining() / kBattleEnemyWireBytes) return false;
    if (!budget.ChargeArray(count, sizeof(BattleEnemy))) return false;
    b.enemies.resize(count);
    for (auto& e : b.enemies) {
        if (!GetBattleEnemy(r, e, budget)) return false;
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

[[nodiscard]] bool GetVm(ByteReader& r, ScriptVmState& vm, DecodeBudget& budget) {
    if (!GetU16(r, vm.scenario_id) || !GetU8(r, vm.scene_step) || !GetU8(r, vm.scene_substep) ||
        !GetU16(r, vm.scene_event_timer)) {
        return false;
    }
    for (i32& v : vm.script_vars) {
        if (!GetI32(r, v)) return false;
    }
    if (!GetU32(r, vm.vm_pc) || !GetU32(r, vm.vm_wait_ticks)) return false;
    if (!GetVec(r, vm.vm_call_stack, budget)) return false;
    return GetU32(r, vm.active_dialogue_id) && GetU32(r, vm.active_dialogue_cursor);
}

[[nodiscard]] bool GetConfigAndFlags(ByteReader& r, SaveGame& game, DecodeBudget& budget) {
    u8 msg_spd = 0u;
    if (!GetU8(r, msg_spd) || !GetU8(r, game.config.window_style) || !GetU8(r, game.config.window_clut) ||
        !GetBool(r, game.config.mono_sound) || !GetBool(r, game.config.autorun) ||
        !GetU8(r, game.config.controller_preset) || !GetBool(r, game.config.widescreen) ||
        !GetU8(r, game.config.ui_backend)) {
        return false;
    }
    game.config.message_speed = static_cast<i8>(msg_spd);
    return GetFlagBank(r, game.flags, budget);
}

[[nodiscard]] bool GetMetaAndConfig(ByteReader& r, SaveGame& game, DecodeBudget& budget) {
    if (!GetU8(r, game.game_mode) || !GetU8(r, game.return_mode) || !GetStr(r, game.hero_name, budget) ||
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
    return GetConfigAndFlags(r, game, budget);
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

[[nodiscard]] bool GetPartyAndInventory(ByteReader& r, SaveGame& game, DecodeBudget& budget) {
    u32 party_count = 0u;
    if (!GetU32(r, party_count) || static_cast<usize>(party_count) > r.Remaining() / kPartyMemberMinWireBytes) {
        return false;
    }
    if (!budget.ChargeArray(party_count, sizeof(PartyMember))) return false;
    game.party.resize(party_count);
    for (auto& m : game.party) {
        if (!GetMember(r, m, budget)) return false;
    }
    u32 stack_count = 0u;
    if (!GetI64(r, game.inventory.zenny) || !GetU32(r, stack_count) ||
        static_cast<usize>(stack_count) > r.Remaining() / kItemStackWireBytes) {
        return false;
    }
    if (!budget.ChargeArray(stack_count, sizeof(ItemStack))) return false;
    game.inventory.stacks.resize(stack_count);
    for (auto& st : game.inventory.stacks) {
        if (!GetU16(r, st.item_id) || !GetU8(r, st.category) || !GetI32(r, st.quantity)) {
            return false;
        }
    }
    return GetVec(r, game.inventory.vital_items, budget) && GetVec(r, game.inventory.ability_stock, budget);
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
        const u8 ch = static_cast<u8>(b);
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
    AppendLe<u32>(out, ::core::Crc32(ByteSpan{payload}));
    out.insert(out.end(), payload.begin(), payload.end());
    return out;
}

Expected<SaveGame, SaveError> DeserializeSaveGame(ByteSpan bytes) {
    if (bytes.size() > kMaxWorldSnapshotBytes) return std::unexpected(SaveError::Malformed);
    if (bytes.size() < kHeaderBytes) return std::unexpected(SaveError::Truncated);
    const u32 magic = ::core::LoadLe<u32>(bytes.data() + 0u);
    const u32 version = ::core::LoadLe<u32>(bytes.data() + kHeaderVersionOffset);
    const u32 payload_len = ::core::LoadLe<u32>(bytes.data() + kHeaderLengthOffset);
    const u32 expected_crc = ::core::LoadLe<u32>(bytes.data() + kHeaderCrcOffset);

    if (magic != kWorldSnapshotMagic) return std::unexpected(SaveError::InvalidMagic);
    if (version != kWorldSnapshotVersion) return std::unexpected(SaveError::UnsupportedVersion);
    if (static_cast<usize>(payload_len) != bytes.size() - kHeaderBytes) {
        return std::unexpected(SaveError::Truncated);
    }

    const ByteSpan payload = bytes.subspan(kHeaderBytes, payload_len);
    if (::core::Crc32(payload) != expected_crc) return std::unexpected(SaveError::ChecksumMismatch);

    ByteReader r{payload};
    DecodeBudget budget{};
    SaveGame game{};
    if (!GetMetaAndConfig(r, game, budget) || !GetProgression(r, game.progression) ||
        !GetPartyAndInventory(r, game, budget) || !GetField(r, game.field, budget) ||
        !GetBattle(r, game.battle, budget) || !GetVm(r, game.vm, budget) || r.Remaining() != 0u) {
        return std::unexpected(SaveError::Malformed);
    }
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
    if (decompressed->size() > kMaxWorldSnapshotBytes) return std::unexpected(SaveError::Malformed);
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
    if (decompressed->size() > kMaxWorldSnapshotBytes) return std::unexpected(SaveError::Malformed);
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

namespace {

constexpr u8 kNoMasterSentinel = 0xFFu;
constexpr u32 kMaxMasterLevelByte = 0xFFu;
constexpr u64 kMaxSnapshotHours = 99u;
constexpr f64 kDefaultRestoreAccuracyPct = 100.0;

[[nodiscard]] Str ReadCharacterName(const CharacterIdentity& id) {
    const void* nul = std::memchr(id.name.data(), '\0', id.name.size());
    const usize raw_len =
        nul != nullptr ? static_cast<usize>(static_cast<const char*>(nul) - id.name.data()) : id.name.size();
    const usize len = std::min<usize>(CharacterIdentity::kNameCapacity, raw_len);
    return len > 0u ? Str{id.name.data(), len} : Str{"Ryu"};
}

void WriteCharacterName(CharacterIdentity& id, StrView name) noexcept {
    id.name.fill('\0');
    const usize n = std::min<usize>(name.size(), CharacterIdentity::kNameCapacity - 1u);
    if (n > 0u) std::memcpy(id.name.data(), name.data(), n);
}

[[nodiscard]] const Item* FindEquipCatalogItem(const GameContent* content, u32 item_id) noexcept {
    if (content == nullptr || item_id == 0u) return nullptr;
    for (const auto& it : content->items) {
        if (it.id == item_id && it.category != 0u) return &it;
    }
    return nullptr;
}

} // namespace

PartyMember CapturePartyMember(const party::Character& ch, bool is_leader, bool is_active) {
    PartyMember pm{};
    pm.character_id = ch.identity.character_id;
    pm.name = ReadCharacterName(ch.identity);
    pm.age_stage = ch.identity.age_stage;
    pm.joined = ch.identity.joined;
    pm.active = is_active;
    pm.is_leader = is_leader;
    pm.level = static_cast<u32>(std::max<i64>(1, ch.base.level));
    pm.exp = static_cast<u64>(std::max<i64>(0, ch.progression.total_exp));
    pm.hp = ch.vitals.hp;
    pm.max_hp = ch.base.max_hp;
    pm.ap = ch.vitals.ap;
    pm.max_ap = ch.base.max_ap;
    pm.power = ch.base.power;
    pm.defense = ch.base.defense;
    pm.agility = ch.base.agility;
    pm.intelligence = ch.base.intelligence;
    pm.willpower = ch.condition.willpower;
    pm.status_mask = ch.ailments.mask | ch.condition.status_mask;
    pm.fatigue = ch.condition.fatigue;
    pm.master_id = kNoMasterSentinel;
    pm.master_special_reward_claimed = ch.apprenticeship.special_reward_claimed;
    if (ch.apprenticeship.current_master.has_value()) {
        pm.master_id = static_cast<u8>(*ch.apprenticeship.current_master);
        pm.master_level = static_cast<u8>(std::min<u32>(ch.apprenticeship.levels_under_master, kMaxMasterLevelByte));
    }
    pm.equip_slots.reserve(party::kRetailEquipSlotCount);
    for (const u32 eq_id : ch.equipment.slots) pm.equip_slots.push_back(static_cast<u16>(eq_id));
    for (const u32 sid : ch.progression.learned_abilities) pm.learned_abilities.push_back(static_cast<u16>(sid));
    for (const u32 sid : ch.progression.learned_enemy_skills) pm.learned_enemy_skills.push_back(static_cast<u16>(sid));
    for (const u32 gid : ch.dragon_form.genes) pm.spliced_genes.push_back(static_cast<u16>(gid));
    pm.dragon_transformed = ch.active_dragon.active || ch.dragon_form.active;
    pm.dragon_form_id =
        ch.active_dragon.active ? static_cast<u16>(ch.active_dragon.form) : static_cast<u16>(ch.dragon_form.form_id);
    return pm;
}

CharacterId RestorePartyMember(const PartyMember& pm, party::PartyRoster& roster, party::Inventory& inventory,
                               const GameContent* content, usize slot) {
    party::Character ch{};
    ch.identity.character_id = pm.character_id;
    ch.identity.age_stage = pm.age_stage;
    ch.identity.joined = pm.joined;
    WriteCharacterName(ch.identity, pm.name);
    ch.combatant.is_ally = true;
    ch.combatant.slot = static_cast<u32>(slot);
    ch.vitals = party::Vitals{.hp = pm.hp, .ap = pm.ap};

    ch.base.level = static_cast<i64>(pm.level);
    ch.base.max_hp = pm.max_hp;
    ch.base.max_ap = pm.max_ap;
    ch.base.power = pm.power;
    ch.base.defense = pm.defense;
    ch.base.agility = pm.agility;
    ch.base.intelligence = pm.intelligence;
    ch.stats.level = ch.base.level;
    ch.stats.max_hp = ch.base.max_hp;
    ch.stats.max_ap = ch.base.max_ap;
    ch.stats.power = ch.base.power;
    ch.stats.defense = ch.base.defense;
    ch.stats.agility = ch.base.agility;
    ch.stats.intelligence = ch.base.intelligence;
    ch.stats.accuracy = kDefaultRestoreAccuracyPct;

    ch.progression.level = static_cast<i64>(pm.level);
    ch.progression.total_exp = static_cast<i64>(pm.exp);
    for (const u16 sid : pm.learned_abilities) ch.progression.learned_abilities.push_back(sid);
    for (const u16 sid : pm.learned_enemy_skills) ch.progression.learned_enemy_skills.push_back(sid);

    ch.ailments.mask = pm.status_mask;
    ch.condition.status_mask = pm.status_mask;
    ch.condition.fatigue = pm.fatigue;
    ch.condition.willpower = pm.willpower;
    ch.condition.joined = pm.joined;
    ch.apprenticeship.special_reward_claimed = pm.master_special_reward_claimed;
    if (pm.master_id < party::kMasterCount) {
        ch.apprenticeship.current_master = static_cast<party::MasterId>(pm.master_id);
        ch.apprenticeship.levels_under_master = pm.master_level;
    }
    for (const u16 gid : pm.spliced_genes) ch.dragon_form.genes.push_back(gid);
    if (pm.dragon_transformed) {
        ch.active_dragon.active = true;
        ch.active_dragon.form = static_cast<party::DragonSpliceId>(pm.dragon_form_id);
        ch.dragon_form.active = true;
        ch.dragon_form.form_id = pm.dragon_form_id;
    }
    ch.dirty_stats = true;

    const CharacterId id = roster.CreateCharacter(std::move(ch));
    if (auto* stored = roster.Find(id)) {
        for (usize s = 0u; s < pm.equip_slots.size() && s < party::kRetailEquipSlotCount; ++s) {
            const u32 eq_id = pm.equip_slots[s];
            stored->equipment.slots[s] = eq_id;
            if (const Item* item = FindEquipCatalogItem(content, eq_id); item != nullptr) {
                (void)menu::CampMenu::EquipItem(roster, id, inventory, *item, static_cast<menu::EquipSlot>(s), 0u,
                                                content);
            }
        }
    }
    (void)roster.AddMember(id, pm.active);
    if (pm.is_leader) (void)roster.SetLeader(id);
    return id;
}

void CapturePartyRoster(const party::PartyRoster& roster, SaveGame& out_game) {
    out_game.party.clear();
    out_game.party.reserve(roster.TotalCount());
    for (const CharacterId id : roster.active_members) {
        if (const auto* ch = roster.Find(id)) {
            out_game.party.push_back(CapturePartyMember(*ch, id == roster.leader, true));
        }
    }
    for (const CharacterId id : roster.reserve_members) {
        if (const auto* ch = roster.Find(id)) {
            out_game.party.push_back(CapturePartyMember(*ch, false, false));
        }
    }
}

void RestorePartyRoster(const SaveGame& game, party::PartyRoster& out_roster, party::Inventory& out_inventory,
                        const GameContent* content) {
    party::PartyRoster tmp_roster{};
    party::Inventory tmp_inventory = out_inventory;
    for (usize i = 0u; i < game.party.size(); ++i) {
        (void)RestorePartyMember(game.party[i], tmp_roster, tmp_inventory, content, i);
    }
    (void)tmp_roster.ResolveAllDirtyStats();
    out_roster = std::move(tmp_roster);
    out_inventory = std::move(tmp_inventory);
}

void CaptureInventory(const party::Inventory& inventory, const GameContent* content, SaveGame& out_game) {
    out_game.inventory.zenny = inventory.currency;
    out_game.inventory.stacks.clear();
    if (content == nullptr) return;
    for (const auto& st : inventory.stacks) {
        if (st.quantity <= 0) continue;
        for (const auto& it : content->items) {
            const ::core::StrID drop_id(std::format("item.{}.{}", it.category, it.id));
            if (st.item_id == drop_id || st.item_id == ::core::StrID(it.name)) {
                out_game.inventory.stacks.push_back(ItemStack{
                    .item_id = static_cast<u16>(it.id),
                    .category = static_cast<u8>(it.category),
                    .quantity = static_cast<i32>(st.quantity),
                });
                break;
            }
        }
    }
}

void RestoreInventory(const SaveGame& game, party::Inventory& out_inventory) {
    party::Inventory tmp_inventory = out_inventory;
    tmp_inventory.currency = game.inventory.zenny;
    tmp_inventory.stacks.clear();
    for (const auto& st : game.inventory.stacks) {
        if (st.quantity <= 0) continue;
        const ::core::StrID key(std::format("item.{}.{}", st.category, st.item_id));
        (void)party::AddStack(tmp_inventory, key, st.quantity);
    }
    out_inventory = std::move(tmp_inventory);
}

void CaptureFlagsAndClock(const bof3::core::Flags& flags, const bof3::core::PlayClock::State& clock,
                          const ScenarioState* scenario, SaveGame& out_game) {
    out_game.flags.extended_flags = flags.Bits();
    out_game.play_clock = PlayClock{
        .hours = static_cast<u8>(std::min<u64>(clock.play_clock.hours, kMaxSnapshotHours)),
        .minutes = clock.play_clock.minutes,
        .seconds = clock.play_clock.seconds,
        .thirtieths = clock.play_clock.thirtieths,
    };
    if (scenario != nullptr) {
        constexpr u32 kByteMask = 0xFFu;
        out_game.vm.scenario_id = static_cast<u16>(std::max(0, scenario->scenario_id));
        out_game.vm.scene_step = static_cast<u8>(static_cast<u32>(std::max(0, scenario->step)) & kByteMask);
        out_game.vm.scene_substep = static_cast<u8>(scenario->sub_step & kByteMask);
        out_game.vm.scene_event_timer = static_cast<u16>(scenario->timer);
        for (usize i = 0u; i < out_game.vm.script_vars.size() && i < scenario->variables.size(); ++i) {
            out_game.vm.script_vars[i] = scenario->variables[i];
        }
    }
}

void RestoreFlagsAndClock(const SaveGame& game, bof3::core::Flags& out_flags, bof3::core::PlayClock::State& out_clock,
                          ScenarioState* out_scenario) {
    bof3::core::Flags tmp_flags = out_flags;
    tmp_flags.ClearAll();
    for (const usize bit : game.flags.extended_flags) {
        tmp_flags.Set(static_cast<u32>(bit));
    }
    bof3::core::PlayClock::State tmp_clock = out_clock;
    tmp_clock.play_clock = bof3::core::PlayClock::Time{
        .hours = game.play_clock.hours,
        .minutes = game.play_clock.minutes,
        .seconds = game.play_clock.seconds,
        .thirtieths = game.play_clock.thirtieths,
    };
    if (out_scenario != nullptr) {
        ScenarioState tmp_scenario = *out_scenario;
        tmp_scenario.scenario_id = static_cast<i32>(game.vm.scenario_id);
        tmp_scenario.step = static_cast<i32>(game.vm.scene_step);
        tmp_scenario.sub_step = game.vm.scene_substep;
        tmp_scenario.timer = game.vm.scene_event_timer;
        if (tmp_scenario.variables.size() < game.vm.script_vars.size()) {
            tmp_scenario.variables.resize(game.vm.script_vars.size(), 0);
        }
        for (usize i = 0u; i < game.vm.script_vars.size(); ++i) {
            tmp_scenario.variables[i] = game.vm.script_vars[i];
        }
        *out_scenario = std::move(tmp_scenario);
    }
    out_flags = std::move(tmp_flags);
    out_clock = tmp_clock;
}

} // namespace bof3::save
