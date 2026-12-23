#include "save/save_system.hpp"

#include <bof3/systems/post_battle_recovery.hpp>
#include <engine/base/bytes.hpp>
#include <engine/base/io/async_vfs.hpp>

#include <algorithm>
#include <bit>
#include <cstring>
#include <format>

namespace bof3 {
namespace {

using core::AppendLe;
using core::ByteReader;

constexpr usize kSaveHeaderBytes = sizeof(u32) * 5u; // magic, version, raw_size, raw_crc32c, zstd_crc32c
constexpr usize kMaxDecompressBytes = 64u * 1024u * 1024u;
constexpr usize kPs1DirFilenameOffset = 10u;
constexpr usize kPs1DirFilenameBytes = 20u;
constexpr usize kPs1DirNextBlockOffset = 8u;
constexpr usize kPs1DirSizeOffset = 4u;
constexpr usize kPs1HeaderMirrorFrame = 63u;
constexpr usize kPs1BrokenStartFrame = 16u;
constexpr usize kPs1BrokenCount = 20u;
constexpr u8 kPs1StateFree = 0xA0u;
constexpr u8 kPs1StateDeletedFirst = 0xA1u;
constexpr u8 kPs1StateDeletedMid = 0xA2u;
constexpr u8 kPs1StateDeletedLast = 0xA3u;
constexpr u8 kPs1StateInUseFirst = 0x51u;
constexpr u8 kPs1StateInUseMid = 0x52u;
constexpr u8 kPs1StateInUseLast = 0x53u;
constexpr u16 kPs1NextEnd = 0xFFFFu;
constexpr u32 kCrc32cPoly = 0x82F63B78u;
constexpr usize kCrcTableSize = 256u;
constexpr u32 kBitsPerByte = 8u;
constexpr u32 kShiftByte1 = 8u;
constexpr u32 kShiftByte2 = 16u;
constexpr u32 kShiftByte3 = 24u;
constexpr usize kLe32LastByteOffset = 3u;
constexpr u32 kByteMask = 0xFFu;
constexpr u32 kAbsentOptSentinel = 0xFFFFFFFFu;
constexpr f64 kMillisecondsPerSecond = 1000.0;

[[nodiscard]] consteval std::array<u32, kCrcTableSize> MakeCrc32cTable() noexcept {
    std::array<u32, kCrcTableSize> table{};
    for (usize i = 0u; i < kCrcTableSize; ++i) {
        u32 c = static_cast<u32>(i);
        for (u32 bit = 0u; bit < kBitsPerByte; ++bit) {
            c = (c & 1u) != 0u ? ((c >> 1u) ^ kCrc32cPoly) : (c >> 1u);
        }
        table[i] = c;
    }
    return table;
}

constexpr std::array<u32, kCrcTableSize> kCrc32cTable = MakeCrc32cTable();

void PutBool(std::vector<byte>& out, bool v) {
    out.push_back(byte{static_cast<u8>(v ? 1u : 0u)});
}

void PutI64(std::vector<byte>& out, i64 v) {
    AppendLe<u64>(out, std::bit_cast<u64>(v));
}

void PutF32(std::vector<byte>& out, f32 v) {
    AppendLe<u32>(out, std::bit_cast<u32>(v));
}

void PutF64(std::vector<byte>& out, f64 v) {
    AppendLe<u64>(out, std::bit_cast<u64>(v));
}

void PutStr(std::vector<byte>& out, StrView s) {
    AppendLe<u32>(out, static_cast<u32>(s.size()));
    const auto* raw = reinterpret_cast<const byte*>(s.data());
    out.insert(out.end(), raw, raw + s.size());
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
    out = (b != 0u);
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

[[nodiscard]] bool GetF64(ByteReader& r, f64& out) noexcept {
    u64 bits = 0u;
    if (!GetU64(r, bits)) return false;
    out = std::bit_cast<f64>(bits);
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

void PutStrID(std::vector<byte>& out, core::StrID id) {
    AppendLe<u64>(out, id.hash);
}

[[nodiscard]] bool GetStrID(ByteReader& r, core::StrID& out) noexcept {
    u64 h = 0u;
    if (!GetU64(r, h)) return false;
    out = core::StrID{h};
    return true;
}

void PutStrIDVec(std::vector<byte>& out, const std::vector<core::StrID>& vec) {
    AppendLe<u32>(out, static_cast<u32>(vec.size()));
    for (const auto id : vec) PutStrID(out, id);
}

[[nodiscard]] bool GetStrIDVec(ByteReader& r, std::vector<core::StrID>& vec) {
    u32 count = 0u;
    if (!GetU32(r, count) || count > r.Remaining() / sizeof(u64)) return false;
    vec.clear();
    vec.reserve(count);
    for (u32 i = 0u; i < count; ++i) {
        core::StrID id{};
        if (!GetStrID(r, id)) return false;
        vec.push_back(id);
    }
    return true;
}

void PutU32Vec(std::vector<byte>& out, const std::vector<u32>& vec) {
    AppendLe<u32>(out, static_cast<u32>(vec.size()));
    for (const u32 v : vec) AppendLe<u32>(out, v);
}

[[nodiscard]] bool GetU32Vec(ByteReader& r, std::vector<u32>& vec) {
    u32 count = 0u;
    if (!GetU32(r, count) || count > r.Remaining() / sizeof(u32)) return false;
    vec.clear();
    vec.reserve(count);
    for (u32 i = 0u; i < count; ++i) {
        u32 v = 0u;
        if (!GetU32(r, v)) return false;
        vec.push_back(v);
    }
    return true;
}

void PutSession(std::vector<byte>& out, const SessionState& s) {
    out.push_back(byte{static_cast<u8>(s.mode)});
    out.push_back(byte{static_cast<u8>(s.return_mode)});
    PutStr(out, s.hero_name);
    AppendLe<u64>(out, s.tick_count);
    PutF64(out, s.play_seconds);
    AppendLe<u32>(out, s.current_area_index);
    PutStr(out, s.current_area_id);
    AppendLe<u32>(out, s.chapter);
    AppendLe<u32>(out, s.chapter_step);
    AppendLe<u32>(out, s.chapter_substep);
    AppendLe<u32>(out, s.scene);
    AppendLe<u32>(out, s.step);
    AppendLe<u32>(out, s.title_state);
    PutF32(out, s.camera_yaw_deg);
    PutF32(out, s.player_position.x);
    PutF32(out, s.player_position.y);
    PutF32(out, s.player_position.z);
    AppendLe<u32>(out, s.return_point.area_index);
    PutF32(out, s.return_point.position.x);
    PutF32(out, s.return_point.position.y);
    AppendLe<u32>(out, s.story.chapter.value_or(kAbsentOptSentinel));
    AppendLe<u32>(out, s.story.scene);
    AppendLe<u32>(out, s.story.step);
    AppendLe<u32>(out, s.story.scenario.value_or(kAbsentOptSentinel));
    AppendLe<u32>(out, s.story.room.value_or(kAbsentOptSentinel));
    AppendLe<u32>(out, s.story.leader.value_or(kAbsentOptSentinel));
    AppendLe<u32>(out, static_cast<u32>(s.story.conditions.size()));
    for (const u16 c : s.story.conditions) AppendLe<u16>(out, c);
    for (const i32 sv : s.story.script_vars) AppendLe<u32>(out, std::bit_cast<u32>(sv));
    const auto& cfg = s.config;
    out.push_back(byte{cfg.message_speed});
    out.push_back(byte{cfg.window_style});
    out.push_back(byte{cfg.window_clut});
    PutBool(out, cfg.mono_sound);
    PutBool(out, cfg.autorun);
    out.push_back(byte{cfg.controller_preset});
    PutBool(out, cfg.vanilla_caps);
    PutBool(out, cfg.widescreen);
    out.push_back(byte{cfg.audio_profile});
    out.push_back(byte{cfg.ui_theme});
    out.push_back(byte{cfg.rng_mode});
    PutBool(out, cfg.dragon_trials);
    PutF32(out, cfg.enemy_hp_scale);
    PutF32(out, cfg.xp_scale);
    PutF32(out, cfg.encounter_rate_scale);
    out.push_back(byte{static_cast<u8>(cfg.party_change)});
    AppendLe<u64>(out, s.save_count);
}

template <typename Obj, typename Field, usize N>
[[nodiscard]] bool ReadFields(ByteReader& r, Obj& obj, const std::array<Field Obj::*, N>& fields,
                              bool (*reader)(ByteReader&, Field&)) noexcept {
    return std::ranges::all_of(fields, [&r, &obj, reader](auto ptr) noexcept { return reader(r, obj.*ptr); });
}

[[nodiscard]] bool GetOptU32(ByteReader& r, Opt<u32>& out) noexcept {
    u32 raw = 0u;
    if (!GetU32(r, raw)) return false;
    out = raw == kAbsentOptSentinel ? Opt<u32>{} : Opt<u32>{raw};
    return true;
}

[[nodiscard]] bool GetSessionHeader(ByteReader& r, SessionState& s) {
    u8 mode = 0u;
    u8 ret_mode = 0u;
    if (!GetU8(r, mode)) return false;
    if (!GetU8(r, ret_mode)) return false;
    if (!GetStr(r, s.hero_name)) return false;
    if (!GetU64(r, s.tick_count)) return false;
    if (!GetF64(r, s.play_seconds)) return false;
    if (!GetU32(r, s.current_area_index)) return false;
    if (!GetStr(r, s.current_area_id)) return false;
    static constexpr auto kSessionU32Fields = std::to_array<u32 SessionState::*>({
        &SessionState::chapter,
        &SessionState::chapter_step,
        &SessionState::chapter_substep,
        &SessionState::scene,
        &SessionState::step,
        &SessionState::title_state,
    });
    if (!ReadFields(r, s, kSessionU32Fields, GetU32)) return false;
    if (!GetF32(r, s.camera_yaw_deg)) return false;
    static constexpr auto kVec3Fields = std::to_array<f32 Vec3::*>({&Vec3::x, &Vec3::y, &Vec3::z});
    if (!ReadFields(r, s.player_position, kVec3Fields, GetF32)) return false;
    if (!GetU32(r, s.return_point.area_index)) return false;
    if (!GetF32(r, s.return_point.position.x)) return false;
    if (!GetF32(r, s.return_point.position.y)) return false;
    s.mode = static_cast<GameMode>(std::min<u8>(mode, static_cast<u8>(GameMode::Ending)));
    s.return_mode = static_cast<GameMode>(std::min<u8>(ret_mode, static_cast<u8>(GameMode::Ending)));
    return true;
}

[[nodiscard]] bool GetSessionStory(ByteReader& r, FieldStory& story) {
    if (!GetOptU32(r, story.chapter)) return false;
    if (!GetU32(r, story.scene)) return false;
    if (!GetU32(r, story.step)) return false;
    if (!GetOptU32(r, story.scenario)) return false;
    if (!GetOptU32(r, story.room)) return false;
    if (!GetOptU32(r, story.leader)) return false;
    u32 cond_count = 0u;
    if (!GetU32(r, cond_count)) return false;
    if (cond_count > r.Remaining() / 2u) return false;
    story.conditions.resize(cond_count);
    for (u16& cond : story.conditions) {
        if (!GetU16(r, cond)) return false;
    }
    for (i32& sv : story.script_vars) {
        if (!GetI32(r, sv)) return false;
    }
    return true;
}

[[nodiscard]] bool GetSessionConfig(ByteReader& r, SessionConfig& cfg) noexcept {
    static constexpr auto kHeadBytes = std::to_array<u8 SessionConfig::*>({
        &SessionConfig::message_speed,
        &SessionConfig::window_style,
        &SessionConfig::window_clut,
    });
    static constexpr auto kMidBytes = std::to_array<u8 SessionConfig::*>({
        &SessionConfig::audio_profile,
        &SessionConfig::ui_theme,
        &SessionConfig::rng_mode,
    });
    static constexpr auto kScaleFields = std::to_array<f32 SessionConfig::*>({
        &SessionConfig::enemy_hp_scale,
        &SessionConfig::xp_scale,
        &SessionConfig::encounter_rate_scale,
    });
    if (!ReadFields(r, cfg, kHeadBytes, GetU8)) return false;
    if (!GetBool(r, cfg.mono_sound)) return false;
    if (!GetBool(r, cfg.autorun)) return false;
    if (!GetU8(r, cfg.controller_preset)) return false;
    if (!GetBool(r, cfg.vanilla_caps)) return false;
    if (!GetBool(r, cfg.widescreen)) return false;
    if (!ReadFields(r, cfg, kMidBytes, GetU8)) return false;
    if (!GetBool(r, cfg.dragon_trials)) return false;
    if (!ReadFields(r, cfg, kScaleFields, GetF32)) return false;
    u8 pchange = 0u;
    if (!GetU8(r, pchange)) return false;
    cfg.party_change = static_cast<systems::PartyChangeMode>(std::min<u8>(pchange, 2u));
    return true;
}

[[nodiscard]] bool GetSession(ByteReader& r, SessionState& s) {
    if (!GetSessionHeader(r, s)) return false;
    if (!GetSessionStory(r, s.story)) return false;
    if (!GetSessionConfig(r, s.config)) return false;
    return GetU64(r, s.save_count);
}

void PutMember(std::vector<byte>& out, const SavedMemberRecord& m) {
    AppendLe<u32>(out, m.character_id);
    PutStrID(out, m.slug);
    PutStr(out, m.name);
    out.push_back(byte{m.age_stage});
    PutBool(out, m.joined);
    PutBool(out, m.active);
    PutBool(out, m.is_leader);
    PutI64(out, m.base.level);
    PutI64(out, m.base.max_hp);
    PutI64(out, m.base.max_ap);
    PutI64(out, m.base.power);
    PutI64(out, m.base.defense);
    PutI64(out, m.base.agility);
    PutI64(out, m.base.intelligence);
    PutI64(out, m.base.luck);
    PutF64(out, m.base.crit_rate);
    PutF64(out, m.base.evasion);
    PutF64(out, m.base.accuracy);
    PutI64(out, m.hp);
    PutI64(out, m.ap);
    PutI64(out, m.exp);
    PutI64(out, m.exp_to_next);
    AppendLe<u32>(out, m.class_bit);
    AppendLe<u32>(out, m.status_mask);
    AppendLe<u32>(out, std::bit_cast<u32>(m.fatigue));
    PutI64(out, m.willpower);
    PutI64(out, m.max_willpower);
    for (const u8 res : m.affinity.resistance) out.push_back(byte{res});
    PutStrID(out, m.current_master);
    PutI64(out, m.levels_under_master);
    PutStrIDVec(out, m.master_skills);
    PutU32Vec(out, m.learned_abilities);
    PutU32Vec(out, m.learned_enemy_skills);
    PutStrIDVec(out, m.unlocked_genes);
    PutStrIDVec(out, m.spliced_genes);
    PutBool(out, m.dragon_transformed);
    PutStrID(out, m.dragon_form);
    AppendLe<u32>(out, static_cast<u32>(m.gear.size()));
    for (const auto& g : m.gear) {
        PutStrID(out, g.slot_id);
        PutStrID(out, g.prototype_id);
        PutStr(out, g.display_name);
        PutI64(out, g.item_level);
    }
}

[[nodiscard]] bool GetMemberBase(ByteReader& r, systems::BaseAttributes& base) noexcept {
    static constexpr auto kIntFields = std::to_array<i64 systems::BaseAttributes::*>({
        &systems::BaseAttributes::level,
        &systems::BaseAttributes::max_hp,
        &systems::BaseAttributes::max_ap,
        &systems::BaseAttributes::power,
        &systems::BaseAttributes::defense,
        &systems::BaseAttributes::agility,
        &systems::BaseAttributes::intelligence,
        &systems::BaseAttributes::luck,
    });
    static constexpr auto kFloatFields = std::to_array<f64 systems::BaseAttributes::*>({
        &systems::BaseAttributes::crit_rate,
        &systems::BaseAttributes::evasion,
        &systems::BaseAttributes::accuracy,
    });
    if (!ReadFields(r, base, kIntFields, GetI64)) return false;
    return ReadFields(r, base, kFloatFields, GetF64);
}

[[nodiscard]] bool GetMemberStats(ByteReader& r, SavedMemberRecord& m) noexcept {
    static constexpr auto kVitalFields = std::to_array<i64 SavedMemberRecord::*>({
        &SavedMemberRecord::hp,
        &SavedMemberRecord::ap,
        &SavedMemberRecord::exp,
        &SavedMemberRecord::exp_to_next,
    });
    if (!ReadFields(r, m, kVitalFields, GetI64)) return false;
    if (!GetU32(r, m.class_bit)) return false;
    if (!GetU32(r, m.status_mask)) return false;
    if (!GetI32(r, m.fatigue)) return false;
    if (!GetI64(r, m.willpower)) return false;
    if (!GetI64(r, m.max_willpower)) return false;
    for (u8& res : m.affinity.resistance) {
        if (!GetU8(r, res)) return false;
    }
    return true;
}

[[nodiscard]] bool GetMemberProgression(ByteReader& r, SavedMemberRecord& m) {
    if (!GetStrID(r, m.current_master)) return false;
    if (!GetI64(r, m.levels_under_master)) return false;
    if (!GetStrIDVec(r, m.master_skills)) return false;
    if (!GetU32Vec(r, m.learned_abilities)) return false;
    if (!GetU32Vec(r, m.learned_enemy_skills)) return false;
    if (!GetStrIDVec(r, m.unlocked_genes)) return false;
    if (!GetStrIDVec(r, m.spliced_genes)) return false;
    if (!GetBool(r, m.dragon_transformed)) return false;
    return GetStrID(r, m.dragon_form);
}

[[nodiscard]] bool GetMemberGear(ByteReader& r, std::vector<SavedGearRecord>& gear) {
    u32 gear_count = 0u;
    if (!GetU32(r, gear_count)) return false;
    if (gear_count > r.Remaining()) return false;
    gear.resize(gear_count);
    for (auto& g : gear) {
        if (!GetStrID(r, g.slot_id)) return false;
        if (!GetStrID(r, g.prototype_id)) return false;
        if (!GetStr(r, g.display_name)) return false;
        if (!GetI64(r, g.item_level)) return false;
    }
    return true;
}

[[nodiscard]] bool GetMember(ByteReader& r, SavedMemberRecord& m) {
    if (!GetU32(r, m.character_id)) return false;
    if (!GetStrID(r, m.slug)) return false;
    if (!GetStr(r, m.name)) return false;
    if (!GetU8(r, m.age_stage)) return false;
    static constexpr auto kFlags = std::to_array<bool SavedMemberRecord::*>({
        &SavedMemberRecord::joined,
        &SavedMemberRecord::active,
        &SavedMemberRecord::is_leader,
    });
    if (!ReadFields(r, m, kFlags, GetBool)) return false;
    if (!GetMemberBase(r, m.base)) return false;
    if (!GetMemberStats(r, m)) return false;
    if (!GetMemberProgression(r, m)) return false;
    return GetMemberGear(r, m.gear);
}

[[nodiscard]] std::vector<byte> SerializeSnapshotRaw(const SaveSnapshot& snap) {
    std::vector<byte> out;
    PutSession(out, snap.session);
    AppendLe<u32>(out, static_cast<u32>(snap.members.size()));
    for (const auto& m : snap.members) PutMember(out, m);
    PutI64(out, snap.currency);
    AppendLe<u32>(out, static_cast<u32>(snap.stacks.size()));
    for (const auto& st : snap.stacks) {
        PutStrID(out, st.item_id);
        PutI64(out, st.quantity);
        PutI64(out, st.max_stack);
    }
    AppendLe<u32>(out, static_cast<u32>(snap.unique_items.size()));
    for (const auto& u : snap.unique_items) {
        PutStrID(out, u.prototype_id);
        PutStr(out, u.display_name);
        PutI64(out, u.item_level);
    }
    AppendLe<u32>(out, static_cast<u32>(snap.flags.size()));
    for (const u64 f : snap.flags) AppendLe<u64>(out, f);
    AppendLe<u64>(out, snap.rng_state);
    return out;
}

[[nodiscard]] bool ReadMembers(ByteReader& r, std::vector<SavedMemberRecord>& members) {
    u32 count = 0u;
    if (!GetU32(r, count) || count > r.Remaining()) return false;
    members.resize(count);
    for (auto& m : members) {
        if (!GetMember(r, m)) return false;
    }
    return true;
}

[[nodiscard]] bool ReadStacks(ByteReader& r, std::vector<SavedStackRecord>& stacks) {
    u32 count = 0u;
    if (!GetU32(r, count) || count > r.Remaining()) return false;
    stacks.resize(count);
    for (auto& st : stacks) {
        if (!GetStrID(r, st.item_id) || !GetI64(r, st.quantity) || !GetI64(r, st.max_stack)) return false;
    }
    return true;
}

[[nodiscard]] bool ReadUniqueItems(ByteReader& r, std::vector<SavedUniqueItemRecord>& items) {
    u32 count = 0u;
    if (!GetU32(r, count) || count > r.Remaining()) return false;
    items.resize(count);
    for (auto& u : items) {
        if (!GetStrID(r, u.prototype_id) || !GetStr(r, u.display_name) || !GetI64(r, u.item_level)) return false;
    }
    return true;
}

[[nodiscard]] bool ReadFlags(ByteReader& r, std::vector<u64>& flags) {
    u32 count = 0u;
    if (!GetU32(r, count) || count > r.Remaining() / sizeof(u64)) return false;
    flags.resize(count);
    for (u64& f : flags) {
        if (!GetU64(r, f)) return false;
    }
    return true;
}

[[nodiscard]] Expected<SaveSnapshot, SaveError> DeserializeSnapshotRaw(ByteSpan raw) {
    ByteReader r{raw};
    SaveSnapshot snap{};
    if (!GetSession(r, snap.session)) return std::unexpected(SaveError::Malformed);
    if (!ReadMembers(r, snap.members)) return std::unexpected(SaveError::Malformed);
    if (!GetI64(r, snap.currency)) return std::unexpected(SaveError::Malformed);
    if (!ReadStacks(r, snap.stacks)) return std::unexpected(SaveError::Malformed);
    if (!ReadUniqueItems(r, snap.unique_items)) return std::unexpected(SaveError::Malformed);
    if (!ReadFlags(r, snap.flags)) return std::unexpected(SaveError::Malformed);
    if (!GetU64(r, snap.rng_state) || r.Remaining() != 0u) return std::unexpected(SaveError::Malformed);
    return snap;
}

[[nodiscard]] u8 Ps1FrameXor(ByteSpan frame) noexcept {
    u8 x = 0u;
    for (usize i = 0u; i + 1u < kPs1MemCardFrameSize; ++i) {
        x ^= static_cast<u8>(frame[i]);
    }
    return x;
}

void UpdatePs1FrameChecksum(MutByteSpan frame) noexcept {
    frame[kPs1MemCardFrameSize - 1u] = byte{Ps1FrameXor(frame)};
}

[[nodiscard]] u32 ReadLe32(ByteSpan bytes, usize off) noexcept {
    return u32{static_cast<u8>(bytes[off])} | (u32{static_cast<u8>(bytes[off + 1u])} << kShiftByte1) |
           (u32{static_cast<u8>(bytes[off + 2u])} << kShiftByte2) |
           (u32{static_cast<u8>(bytes[off + kLe32LastByteOffset])} << kShiftByte3);
}

[[nodiscard]] u16 ReadLe16(ByteSpan bytes, usize off) noexcept {
    return static_cast<u16>(u16{static_cast<u8>(bytes[off])} | (u16{static_cast<u8>(bytes[off + 1u])} << kShiftByte1));
}

void WriteLe32(MutByteSpan bytes, usize off, u32 val) noexcept {
    bytes[off + 0u] = byte{static_cast<u8>(val & kByteMask)};
    bytes[off + 1u] = byte{static_cast<u8>((val >> kShiftByte1) & kByteMask)};
    bytes[off + 2u] = byte{static_cast<u8>((val >> kShiftByte2) & kByteMask)};
    bytes[off + kLe32LastByteOffset] = byte{static_cast<u8>((val >> kShiftByte3) & kByteMask)};
}

void WriteLe16(MutByteSpan bytes, usize off, u16 val) noexcept {
    bytes[off + 0u] = byte{static_cast<u8>(val & kByteMask)};
    bytes[off + 1u] = byte{static_cast<u8>((val >> kShiftByte1) & kByteMask)};
}

[[nodiscard]] bool IsFreeState(u8 state) noexcept {
    return state == kPs1StateFree || state == kPs1StateDeletedFirst || state == kPs1StateDeletedMid ||
           state == kPs1StateDeletedLast;
}

[[nodiscard]] constexpr u8 BlockStateForIndex(usize index, usize count) noexcept {
    if (index == 0u) return kPs1StateInUseFirst;
    if (index + 1u == count) return kPs1StateInUseLast;
    return kPs1StateInUseMid;
}

[[nodiscard]] std::vector<u32> ChooseFreeSlots(ByteSpan card, usize blocks_needed, u32 preferred_slot) {
    std::vector<u32> chosen;
    if (preferred_slot >= 1u && preferred_slot <= kPs1MemCardSlotCount) {
        const auto st = static_cast<u8>(card[usize{preferred_slot} * kPs1MemCardFrameSize]);
        if (IsFreeState(st)) chosen.push_back(preferred_slot);
    }
    for (u32 slot = 1u; slot <= kPs1MemCardSlotCount && chosen.size() < blocks_needed; ++slot) {
        if (std::ranges::contains(chosen, slot)) continue;
        const auto st = static_cast<u8>(card[usize{slot} * kPs1MemCardFrameSize]);
        if (IsFreeState(st)) chosen.push_back(slot);
    }
    return chosen;
}

void WriteSaveBlock(MutByteSpan card, u32 slot, usize block_index, const std::vector<u32>& chosen, StrView filename,
                    ByteSpan payload) {
    MutByteSpan dir{card.data() + usize{slot} * kPs1MemCardFrameSize, kPs1MemCardFrameSize};
    std::ranges::fill(dir, byte{0u});
    WriteLe32(dir, 0u, BlockStateForIndex(block_index, chosen.size()));
    WriteLe32(dir, kPs1DirSizeOffset, static_cast<u32>(payload.size()));
    WriteLe16(dir, kPs1DirNextBlockOffset,
              block_index + 1u < chosen.size() ? static_cast<u16>(chosen[block_index + 1u] - 1u) : kPs1NextEnd);
    if (block_index == 0u) {
        const usize copy_len = std::min(kPs1DirFilenameBytes, filename.size());
        std::memcpy(dir.data() + kPs1DirFilenameOffset, filename.data(), copy_len);
    }
    UpdatePs1FrameChecksum(dir);

    MutByteSpan blk{card.data() + usize{slot} * kPs1MemCardBlockSize, kPs1MemCardBlockSize};
    std::ranges::fill(blk, byte{0u});
    const usize src_off = block_index * kPs1MemCardBlockSize;
    if (src_off < payload.size()) {
        const usize n = std::min(kPs1MemCardBlockSize, payload.size() - src_off);
        std::memcpy(blk.data(), payload.data() + src_off, n);
    }
}

[[nodiscard]] Str ReadSlotFilename(ByteSpan frame) {
    Str name;
    for (usize i = 0u; i < kPs1DirFilenameBytes; ++i) {
        const char ch = static_cast<char>(frame[kPs1DirFilenameOffset + i]);
        if (ch == '\0') break;
        name.push_back(ch);
    }
    return name;
}

void CaptureMemberIdentity(const entt::registry& reg, entt::entity e, SavedMemberRecord& rec) {
    if (const auto* id = reg.try_get<CharacterIdentity>(e)) {
        rec.character_id = id->character_id;
        rec.slug = id->slug;
        const usize len = std::min<usize>(CharacterIdentity::kNameCapacity, strnlen(id->name.data(), id->name.size()));
        rec.name.assign(id->name.data(), len);
        rec.age_stage = id->age_stage;
        rec.joined = id->joined;
    }
    if (const auto* base = reg.try_get<systems::BaseAttributes>(e)) rec.base = *base;
    if (const auto* vit = reg.try_get<systems::Vitals>(e)) {
        rec.hp = vit->hp;
        rec.ap = vit->ap;
    }
}

void CaptureMemberMasterAndGenes(const entt::registry& reg, entt::entity e, SavedMemberRecord& rec) {
    if (const auto* master = reg.try_get<systems::MasterApprenticeship>(e)) {
        rec.current_master = master->current_master;
        rec.levels_under_master = master->levels_under_master;
        for (const auto sid : master->learned_skills) rec.master_skills.push_back(sid);
    }
    if (const auto* genes = reg.try_get<systems::DragonGenes>(e)) {
        for (const auto gid : genes->unlocked_genes) rec.unlocked_genes.push_back(gid);
        for (const auto gid : genes->spliced_genes) rec.spliced_genes.push_back(gid);
        rec.dragon_transformed = genes->transformed;
        rec.dragon_form = genes->active_form;
    }
}

void CaptureMemberGear(const entt::registry& reg, entt::entity e, SavedMemberRecord& rec) {
    const auto* gear = reg.try_get<systems::EquippedGear>(e);
    if (gear == nullptr) return;
    for (const auto& entry : gear->slots) {
        if (entry.item_entity == entt::null || !reg.valid(entry.item_entity)) continue;
        if (const auto* uniq = reg.try_get<systems::UniqueItem>(entry.item_entity)) {
            SavedGearRecord gr{};
            gr.slot_id = entry.slot_id;
            gr.prototype_id = uniq->prototype_id;
            gr.display_name = uniq->display_name;
            gr.item_level = uniq->item_level;
            rec.gear.push_back(std::move(gr));
        }
    }
}

[[nodiscard]] SavedMemberRecord CaptureOneMember(const entt::registry& reg, entt::entity e, bool active, bool leader) {
    SavedMemberRecord rec{};
    rec.active = active;
    rec.is_leader = leader;
    CaptureMemberIdentity(reg, e, rec);
    if (const auto* prog = reg.try_get<MemberProgression>(e)) {
        rec.exp = prog->exp;
        rec.exp_to_next = prog->exp_to_next;
        rec.class_bit = prog->class_bit;
        rec.learned_abilities = prog->learned_abilities;
        rec.learned_enemy_skills = prog->learned_enemy_skills;
    }
    if (const auto* cond = reg.try_get<systems::PartyCondition>(e)) {
        rec.status_mask = cond->status_mask;
        rec.fatigue = cond->fatigue;
        rec.willpower = cond->willpower;
        rec.max_willpower = cond->max_willpower;
        rec.joined = cond->joined;
    }
    if (const auto* aff = reg.try_get<ElementalAffinity>(e)) rec.affinity = *aff;
    CaptureMemberMasterAndGenes(reg, e, rec);
    CaptureMemberGear(reg, e, rec);
    return rec;
}

} // namespace

u32 Crc32c(ByteSpan bytes) noexcept {
    u32 crc = ~0u;
    for (const byte b : bytes) {
        crc = kCrc32cTable[(crc ^ static_cast<u8>(b)) & kByteMask] ^ (crc >> kShiftByte1);
    }
    return ~crc;
}

SaveSnapshot CaptureSnapshot(const GameContext& ctx, const entt::registry& reg) {
    SaveSnapshot snap{};
    snap.session = ctx.session;
    snap.currency = ctx.inventory.currency;
    snap.flags = ctx.flags;
    snap.rng_state = ctx.rng_state;

    for (const entt::entity e : ctx.party.active_members) {
        if (reg.valid(e)) snap.members.push_back(CaptureOneMember(reg, e, true, e == ctx.party.leader));
    }
    for (const entt::entity e : ctx.party.reserve_members) {
        if (reg.valid(e)) snap.members.push_back(CaptureOneMember(reg, e, false, false));
    }
    for (const auto& st : ctx.inventory.stacks) {
        snap.stacks.push_back({st.item_id, st.quantity, st.max_stack});
    }
    for (const entt::entity ue : ctx.inventory.unique_items) {
        if (ue == entt::null || !reg.valid(ue)) continue;
        if (const auto* u = reg.try_get<systems::UniqueItem>(ue)) {
            SavedUniqueItemRecord ur{};
            ur.prototype_id = u->prototype_id;
            ur.display_name = u->display_name;
            ur.item_level = u->item_level;
            snap.unique_items.push_back(std::move(ur));
        }
    }
    return snap;
}

void RestoreSnapshot(const SaveSnapshot& snap, GameContext& ctx, entt::registry& reg) {
    reg.clear();
    systems::RegisterStatReactors(reg);
    ctx.session = snap.session;
    ctx.flags = snap.flags;
    ctx.rng_state = snap.rng_state;
    ctx.party = {};
    ctx.inventory = {};
    ctx.inventory.currency = snap.currency;
    ctx.leader = entt::null;

    for (const auto& st : snap.stacks) {
        (void)systems::AddStack(ctx.inventory, st.item_id, st.quantity, st.max_stack);
    }
    for (const auto& u : snap.unique_items) {
        systems::UniqueItem spec{};
        spec.prototype_id = u.prototype_id;
        spec.display_name = u.display_name;
        spec.item_level = u.item_level;
        (void)systems::CreateUniqueItem(reg, ctx.inventory, spec);
    }
    for (const auto& m : snap.members) {
        const entt::entity e = reg.create();
        CharacterIdentity id{};
        id.character_id = m.character_id;
        id.slug = m.slug;
        const usize copy_len = std::min<usize>(CharacterIdentity::kNameCapacity - 1u, m.name.size());
        std::memcpy(id.name.data(), m.name.data(), copy_len);
        id.age_stage = m.age_stage;
        id.joined = m.joined;
        reg.emplace<CharacterIdentity>(e, id);
        reg.emplace<systems::BaseAttributes>(e, m.base);
        reg.emplace<systems::Vitals>(e, systems::Vitals{.hp = m.hp, .ap = m.ap});
        reg.emplace<systems::PartyCondition>(
            e, systems::PartyCondition{m.status_mask, m.fatigue, m.willpower, m.max_willpower, m.joined});
        reg.emplace<ElementalAffinity>(e, m.affinity);
        reg.emplace<MemberProgression>(
            e, MemberProgression{m.exp, m.exp_to_next, m.class_bit, m.learned_abilities, m.learned_enemy_skills});
        systems::MasterApprenticeship ma{};
        ma.current_master = m.current_master;
        ma.levels_under_master = m.levels_under_master;
        for (const auto s : m.master_skills) ma.learned_skills.push_back(s);
        reg.emplace<systems::MasterApprenticeship>(e, ma);
        systems::DragonGenes dg{};
        for (const auto g : m.unlocked_genes) dg.unlocked_genes.push_back(g);
        for (const auto g : m.spliced_genes) dg.spliced_genes.push_back(g);
        dg.transformed = m.dragon_transformed;
        dg.active_form = m.dragon_form;
        reg.emplace<systems::DragonGenes>(e, dg);
        for (const auto& g : m.gear) {
            systems::UniqueItem spec{};
            spec.prototype_id = g.prototype_id;
            spec.display_name = g.display_name;
            spec.item_level = g.item_level;
            const entt::entity ge = systems::CreateUniqueItem(reg, ctx.inventory, spec);
            (void)systems::EquipUniqueItem(reg, e, ctx.inventory, g.slot_id, ge);
        }
        (void)systems::AddPartyMember(ctx.party, e, m.active);
        if (m.is_leader) {
            (void)systems::SetPartyLeader(ctx.party, e);
            ctx.leader = e;
            reg.emplace_or_replace<LeaderTag>(e);
            reg.emplace_or_replace<Transform3D>(e, Transform3D{snap.session.player_position});
        }
    }
    (void)systems::ResolveDirtyStats(reg);
}

Expected<std::vector<byte>, SaveError> EncodeSavePayload(const SaveSnapshot& snap, i32 zstd_level) {
    const std::vector<byte> raw = SerializeSnapshotRaw(snap);
    const u32 raw_crc = Crc32c(raw);
    const auto compressed = io::ZstdCompress(raw, zstd_level);
    if (!compressed) return std::unexpected(SaveError::CompressionFailed);
    const u32 comp_crc = Crc32c(*compressed);
    std::vector<byte> out;
    out.reserve(kSaveHeaderBytes + compressed->size());
    AppendLe<u32>(out, kSavePayloadMagic);
    AppendLe<u32>(out, kSavePayloadVersion);
    AppendLe<u32>(out, static_cast<u32>(raw.size()));
    AppendLe<u32>(out, raw_crc);
    AppendLe<u32>(out, comp_crc);
    out.insert(out.end(), compressed->begin(), compressed->end());
    return out;
}

Expected<SaveSnapshot, SaveError> DecodeSavePayload(ByteSpan encoded) {
    if (encoded.size() < kSaveHeaderBytes) return std::unexpected(SaveError::Truncated);
    ByteReader hr{encoded};
    const u32 magic = *hr.Le<u32>();
    if (magic != kSavePayloadMagic) return std::unexpected(SaveError::InvalidMagic);
    const u32 version = *hr.Le<u32>();
    if (version != kSavePayloadVersion) return std::unexpected(SaveError::UnsupportedVersion);
    const u32 raw_size = *hr.Le<u32>();
    const u32 raw_crc = *hr.Le<u32>();
    const u32 comp_crc = *hr.Le<u32>();
    const ByteSpan comp = encoded.subspan(kSaveHeaderBytes);
    if (Crc32c(comp) != comp_crc) return std::unexpected(SaveError::ChecksumMismatch);
    const usize cap = std::min<usize>(kMaxDecompressBytes, static_cast<usize>(raw_size));
    const auto raw = io::ZstdDecompress(comp, cap);
    if (!raw || raw->size() != raw_size) return std::unexpected(SaveError::DecompressionFailed);
    if (Crc32c(*raw) != raw_crc) return std::unexpected(SaveError::ChecksumMismatch);
    return DeserializeSnapshotRaw(*raw);
}

Expected<void, SaveError> SaveToArchive(io::SaveArchive& archive, u32 slot, const SaveSnapshot& snap,
                                        entt::dispatcher* bus) {
    const auto payload = EncodeSavePayload(snap);
    if (!payload) return std::unexpected(payload.error());
    io::SaveSlotRecord rec{};
    rec.id = std::format("slot_{:02d}", slot);
    rec.title = std::format("{} - {}", snap.session.hero_name, snap.session.current_area_id);
    rec.format_version = kSavePayloadVersion;
    rec.playtime_ms = static_cast<u64>(std::max(0.0, snap.session.play_seconds) * kMillisecondsPerSecond);
    rec.payload = *payload;
    std::vector<byte> meta;
    PutStr(meta, snap.session.hero_name);
    PutStr(meta, snap.session.current_area_id);
    const i64 level = snap.members.empty() ? 1 : snap.members.front().base.level;
    PutI64(meta, level);
    rec.UpsertSection({io::SectionKind::CoreMetadata, kSavePayloadVersion, "bof3.meta", std::move(meta)});
    archive.UpsertSlot(std::move(rec));
    if (bus != nullptr) {
        bus->trigger(GameSaved{slot});
    }
    return {};
}

Expected<SaveSnapshot, SaveError> LoadFromArchive(const io::SaveArchive& archive, u32 slot, entt::dispatcher* bus) {
    const Str id = std::format("slot_{:02d}", slot);
    const auto* rec = archive.FindSlot(id);
    if (rec == nullptr) return std::unexpected(SaveError::SlotEmpty);
    auto snap = DecodeSavePayload(rec->payload);
    if (!snap) return std::unexpected(snap.error());
    if (bus != nullptr) {
        bus->trigger(GameLoaded{slot});
    }
    return snap;
}

std::vector<SaveSlotPreview> ListArchivePreviews(const io::SaveArchive& archive, u32 slot_count) {
    std::vector<SaveSlotPreview> out;
    out.reserve(slot_count);
    for (u32 i = 0u; i < slot_count; ++i) {
        SaveSlotPreview p{.slot = i};
        const Str id = std::format("slot_{:02d}", i);
        if (const auto* rec = archive.FindSlot(id)) {
            p.occupied = true;
            p.play_seconds = static_cast<f64>(rec->playtime_ms) / kMillisecondsPerSecond;
            if (const auto* meta = rec->FindSection("bof3.meta", io::SectionKind::CoreMetadata)) {
                ByteReader mr{ByteSpan{meta->data}};
                if (!GetStr(mr, p.hero_name) || !GetStr(mr, p.area_id) || !GetI64(mr, p.level)) {
                    p.corrupt = true;
                }
            }
        }
        out.push_back(std::move(p));
    }
    return out;
}

std::vector<byte> MakeBlankMemoryCard() {
    std::vector<byte> card(kPs1MemCardSize, byte{0u});
    card[0u] = byte{'M'};
    card[1u] = byte{'C'};
    UpdatePs1FrameChecksum(MutByteSpan{card.data(), kPs1MemCardFrameSize});
    for (usize s = 1u; s <= kPs1MemCardSlotCount; ++s) {
        MutByteSpan frame{card.data() + s * kPs1MemCardFrameSize, kPs1MemCardFrameSize};
        WriteLe32(frame, 0u, kPs1StateFree);
        WriteLe16(frame, kPs1DirNextBlockOffset, kPs1NextEnd);
        UpdatePs1FrameChecksum(frame);
    }
    for (usize b = 0u; b < kPs1BrokenCount; ++b) {
        MutByteSpan frame{card.data() + (kPs1BrokenStartFrame + b) * kPs1MemCardFrameSize, kPs1MemCardFrameSize};
        WriteLe32(frame, 0u, kAbsentOptSentinel);
        UpdatePs1FrameChecksum(frame);
    }
    std::memcpy(card.data() + kPs1HeaderMirrorFrame * kPs1MemCardFrameSize, card.data(), kPs1MemCardFrameSize);
    return card;
}

bool ValidateMemoryCard(ByteSpan card) noexcept {
    if (card.size() != kPs1MemCardSize) return false;
    if (card[0u] != byte{'M'} || card[1u] != byte{'C'}) return false;
    for (usize f = 0u; f <= kPs1HeaderMirrorFrame; ++f) {
        const ByteSpan frame = card.subspan(f * kPs1MemCardFrameSize, kPs1MemCardFrameSize);
        if (Ps1FrameXor(frame) != static_cast<u8>(frame[kPs1MemCardFrameSize - 1u])) return false;
    }
    const ByteSpan head = card.subspan(0u, kPs1MemCardFrameSize);
    const ByteSpan mirror = card.subspan(kPs1HeaderMirrorFrame * kPs1MemCardFrameSize, kPs1MemCardFrameSize);
    return std::memcmp(head.data(), mirror.data(), kPs1MemCardFrameSize) == 0;
}

Expected<std::vector<MemoryCardSlotSummary>, SaveError> ListMemoryCardSlots(ByteSpan card) {
    if (card.size() != kPs1MemCardSize) return std::unexpected(SaveError::InvalidCardSize);
    if (!ValidateMemoryCard(card)) return std::unexpected(SaveError::ChecksumMismatch);
    std::vector<MemoryCardSlotSummary> out;
    for (u32 slot = 1u; slot <= kPs1MemCardSlotCount; ++slot) {
        const ByteSpan frame = card.subspan(usize{slot} * kPs1MemCardFrameSize, kPs1MemCardFrameSize);
        if (static_cast<u8>(frame[0u]) != kPs1StateInUseFirst) continue;
        MemoryCardSlotSummary summary{};
        summary.first_slot = slot;
        summary.size_bytes = ReadLe32(frame, kPs1DirSizeOffset);
        summary.filename = ReadSlotFilename(frame);
        u32 cur = slot;
        usize guard = 0u;
        while (cur >= 1u && cur <= kPs1MemCardSlotCount && guard < kPs1MemCardSlotCount) {
            summary.blocks.push_back(cur);
            const ByteSpan df = card.subspan(usize{cur} * kPs1MemCardFrameSize, kPs1MemCardFrameSize);
            const u16 next = ReadLe16(df, kPs1DirNextBlockOffset);
            if (next == kPs1NextEnd) break;
            cur = static_cast<u32>(next) + 1u;
            ++guard;
        }
        out.push_back(std::move(summary));
    }
    return out;
}

Expected<u32, SaveError> WriteMemoryCardSave(MutByteSpan card, StrView filename, ByteSpan payload, u32 preferred_slot) {
    if (card.size() != kPs1MemCardSize) return std::unexpected(SaveError::InvalidCardSize);
    if (!ValidateMemoryCard(card)) return std::unexpected(SaveError::ChecksumMismatch);
    if (payload.size() > kPs1MemCardMaxSaveBytes) return std::unexpected(SaveError::NoSpace);
    const usize blocks_needed =
        std::max<usize>(1u, (payload.size() + kPs1MemCardBlockSize - 1u) / kPs1MemCardBlockSize);
    const std::vector<u32> chosen = ChooseFreeSlots(card, blocks_needed, preferred_slot);
    if (chosen.size() < blocks_needed) return std::unexpected(SaveError::NoSpace);

    for (usize i = 0u; i < chosen.size(); ++i) {
        WriteSaveBlock(card, chosen[i], i, chosen, filename, payload);
    }
    return chosen.front();
}

Expected<std::vector<byte>, SaveError> ReadMemoryCardSave(ByteSpan card, u32 first_slot) {
    if (card.size() != kPs1MemCardSize) return std::unexpected(SaveError::InvalidCardSize);
    if (!ValidateMemoryCard(card)) return std::unexpected(SaveError::ChecksumMismatch);
    if (first_slot < 1u || first_slot > kPs1MemCardSlotCount) return std::unexpected(SaveError::InvalidSlot);
    const ByteSpan head = card.subspan(usize{first_slot} * kPs1MemCardFrameSize, kPs1MemCardFrameSize);
    if (static_cast<u8>(head[0u]) != kPs1StateInUseFirst) return std::unexpected(SaveError::SlotEmpty);
    const u32 declared_size = ReadLe32(head, kPs1DirSizeOffset);
    if (declared_size > kPs1MemCardMaxSaveBytes) return std::unexpected(SaveError::CorruptChain);

    std::vector<byte> out;
    out.reserve(declared_size);
    std::array<bool, kPs1MemCardSlotCount + 1u> seen{};
    u32 cur = first_slot;
    while (out.size() < declared_size || declared_size == 0u) {
        if (cur < 1u || cur > kPs1MemCardSlotCount || seen[cur]) return std::unexpected(SaveError::CorruptChain);
        seen[cur] = true;
        const ByteSpan blk = card.subspan(usize{cur} * kPs1MemCardBlockSize, kPs1MemCardBlockSize);
        const usize take = std::min<usize>(kPs1MemCardBlockSize, declared_size - out.size());
        out.insert(out.end(), blk.data(), blk.data() + take);
        const ByteSpan df = card.subspan(usize{cur} * kPs1MemCardFrameSize, kPs1MemCardFrameSize);
        const u16 next = ReadLe16(df, kPs1DirNextBlockOffset);
        if (next == kPs1NextEnd) break;
        if (static_cast<u32>(next) >= kPs1MemCardSlotCount) return std::unexpected(SaveError::CorruptChain);
        cur = static_cast<u32>(next) + 1u;
    }
    if (out.size() != declared_size) return std::unexpected(SaveError::CorruptChain);
    return out;
}

Expected<void, SaveError> DeleteMemoryCardSave(MutByteSpan card, u32 first_slot) {
    if (card.size() != kPs1MemCardSize) return std::unexpected(SaveError::InvalidCardSize);
    if (!ValidateMemoryCard(card)) return std::unexpected(SaveError::ChecksumMismatch);
    if (first_slot < 1u || first_slot > kPs1MemCardSlotCount) return std::unexpected(SaveError::InvalidSlot);
    std::array<bool, kPs1MemCardSlotCount + 1u> seen{};
    u32 cur = first_slot;
    while (cur >= 1u && cur <= kPs1MemCardSlotCount && !seen[cur]) {
        seen[cur] = true;
        MutByteSpan df{card.data() + usize{cur} * kPs1MemCardFrameSize, kPs1MemCardFrameSize};
        const u16 next = ReadLe16(df, kPs1DirNextBlockOffset);
        std::ranges::fill(df, byte{0u});
        WriteLe32(df, 0u, kPs1StateFree);
        WriteLe16(df, kPs1DirNextBlockOffset, kPs1NextEnd);
        UpdatePs1FrameChecksum(df);
        if (next == kPs1NextEnd || static_cast<u32>(next) >= kPs1MemCardSlotCount) break;
        cur = static_cast<u32>(next) + 1u;
    }
    return {};
}

} // namespace bof3
