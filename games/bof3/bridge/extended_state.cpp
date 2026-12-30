#include "games/bof3/bridge/extended_state.hpp"

#include <engine/core/bytes.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>
#include <utility>

namespace bof3::bridge {
namespace {

constexpr u32 kMaxCodecItems = 1048576u;
constexpr u32 kMaxCodecStringBytes = 65536u;
constexpr usize kCountEntryBytes = sizeof(u32) + sizeof(i64);

void AppendU16(std::vector<u8>& out, core::u16 v) {
    core::AppendLe(out, v);
}

void AppendU32(std::vector<u8>& out, u32 v) {
    core::AppendLe(out, v);
}

void AppendI64(std::vector<u8>& out, i64 v) {
    core::AppendLe(out, std::bit_cast<core::u64>(v));
}

void AppendF64(std::vector<u8>& out, f64 v) {
    core::AppendLe(out, std::bit_cast<core::u64>(v));
}

void AppendString(std::vector<u8>& out, StrView s) {
    const auto len = static_cast<u32>(s.size());
    AppendU32(out, len);
    const usize start = out.size();
    out.resize(start + len);
    if (len > 0u) std::memcpy(out.data() + start, s.data(), len);
}

class Reader {
public:
    explicit Reader(std::span<const u8> bytes) noexcept : m_reader(bytes) {}

    [[nodiscard]] bool ReadU8(u8& out) noexcept {
        const auto v = m_reader.Le<u8>();
        if (!v) return false;
        out = *v;
        return true;
    }

    [[nodiscard]] bool ReadU16(core::u16& out) noexcept {
        const auto v = m_reader.Le<core::u16>();
        if (!v) return false;
        out = *v;
        return true;
    }

    [[nodiscard]] bool ReadI16(i16& out) noexcept {
        core::u16 v = 0u;
        if (!ReadU16(v)) return false;
        out = std::bit_cast<i16>(v);
        return true;
    }

    [[nodiscard]] bool ReadU32(u32& out) noexcept {
        const auto v = m_reader.Le<u32>();
        if (!v) return false;
        out = *v;
        return true;
    }

    [[nodiscard]] bool ReadI32(i32& out) noexcept {
        u32 v = 0u;
        if (!ReadU32(v)) return false;
        out = std::bit_cast<i32>(v);
        return true;
    }

    [[nodiscard]] bool ReadI64(i64& out) noexcept {
        const auto v = m_reader.Le<core::u64>();
        if (!v) return false;
        out = std::bit_cast<i64>(*v);
        return true;
    }

    [[nodiscard]] bool ReadF64(f64& out) noexcept {
        const auto v = m_reader.Le<core::u64>();
        if (!v) return false;
        const f64 decoded = std::bit_cast<f64>(*v);
        if (!std::isfinite(decoded)) return false;
        out = decoded;
        return true;
    }

    [[nodiscard]] bool ReadString(Str& out) {
        u32 len = 0u;
        if (!ReadU32(len) || len > kMaxCodecStringBytes) return false;
        const auto bytes = m_reader.Take(len);
        if (!bytes) return false;
        out.assign(reinterpret_cast<const char*>(bytes->data()), bytes->size());
        return true;
    }

    [[nodiscard]] usize Remaining() const noexcept { return m_reader.Remaining(); }

private:
    core::ByteReader m_reader;
};

[[nodiscard]] i64 ClampFiniteToI64(f64 value) noexcept {
    if (!std::isfinite(value)) return 0;
    constexpr auto kMax = static_cast<f64>(std::numeric_limits<i64>::max());
    constexpr auto kMin = static_cast<f64>(std::numeric_limits<i64>::min());
    if (value >= kMax) return std::numeric_limits<i64>::max();
    if (value <= kMin) return std::numeric_limits<i64>::min();
    return static_cast<i64>(value);
}

[[nodiscard]] i64 ScaleMultFlat(i64 base, f64 mult, i64 flat) noexcept {
    const f64 scaled = (static_cast<f64>(base) * (std::isfinite(mult) ? mult : 1.0)) + static_cast<f64>(flat);
    return ClampFiniteToI64(scaled);
}

[[nodiscard]] i64 GetSortedCount(const std::vector<ExtendedCountEntry>& list, u32 id) noexcept {
    const auto it = std::ranges::lower_bound(list, id, {}, &ExtendedCountEntry::id);
    return (it != list.end() && it->id == id) ? it->count : 0;
}

void SetSortedCount(std::vector<ExtendedCountEntry>& list, u32 id, i64 count) {
    const auto it = std::ranges::lower_bound(list, id, {}, &ExtendedCountEntry::id);
    if (count == 0) {
        if (it != list.end() && it->id == id) list.erase(it);
        return;
    }
    if (it != list.end() && it->id == id) {
        it->count = count;
    } else {
        list.insert(it, ExtendedCountEntry{id, count});
    }
}

void SerializeStatScale(std::vector<u8>& out, const StatScale& s) {
    AppendF64(out, s.mult);
    AppendI64(out, s.flat);
    AppendI64(out, s.cap);
}

[[nodiscard]] bool DeserializeStatScale(Reader& r, StatScale& s) noexcept {
    return r.ReadF64(s.mult) && r.ReadI64(s.flat) && r.ReadI64(s.cap);
}

void SerializeScaleSpec(std::vector<u8>& out, const EnemyScaleSpec& s) {
    SerializeStatScale(out, s.level);
    SerializeStatScale(out, s.hp);
    SerializeStatScale(out, s.ap);
    SerializeStatScale(out, s.power);
    SerializeStatScale(out, s.defense);
    SerializeStatScale(out, s.agility);
    SerializeStatScale(out, s.intelligence);
    AppendF64(out, s.phys_out_mult);
    AppendF64(out, s.phys_in_mult);
    AppendF64(out, s.mag_out_mult);
    AppendF64(out, s.mag_in_mult);
    AppendF64(out, s.ability_power_mult);
    AppendF64(out, s.ap_cost_mult);
    for (const i16 res : s.resistance_overrides) AppendU16(out, std::bit_cast<core::u16>(res));
    AppendU16(out, std::bit_cast<core::u16>(s.hit_rate_delta));
    AppendU16(out, std::bit_cast<core::u16>(s.evasion_rate_delta));
    AppendU16(out, std::bit_cast<core::u16>(s.crit_rate_delta));
    AppendU16(out, std::bit_cast<core::u16>(s.counter_rate_delta));
    AppendU32(out, std::bit_cast<u32>(s.phase_override));
    AppendF64(out, s.exp_mult);
    AppendF64(out, s.zenny_mult);
    AppendI64(out, s.exp_flat);
    AppendI64(out, s.zenny_flat);
    AppendU32(out, std::bit_cast<u32>(s.drop_item_id));
    AppendU32(out, std::bit_cast<u32>(s.drop_rate));
    AppendU32(out, std::bit_cast<u32>(s.steal_item_id));
    AppendU32(out, std::bit_cast<u32>(s.steal_rate));
}

[[nodiscard]] bool DeserializeScaleSpec(Reader& r, EnemyScaleSpec& s) noexcept {
    if (!DeserializeStatScale(r, s.level) || !DeserializeStatScale(r, s.hp) || !DeserializeStatScale(r, s.ap) ||
        !DeserializeStatScale(r, s.power) || !DeserializeStatScale(r, s.defense) ||
        !DeserializeStatScale(r, s.agility) || !DeserializeStatScale(r, s.intelligence) ||
        !r.ReadF64(s.phys_out_mult) || !r.ReadF64(s.phys_in_mult) || !r.ReadF64(s.mag_out_mult) ||
        !r.ReadF64(s.mag_in_mult) || !r.ReadF64(s.ability_power_mult) || !r.ReadF64(s.ap_cost_mult)) {
        return false;
    }
    for (i16& res : s.resistance_overrides) {
        if (!r.ReadI16(res)) return false;
    }
    return r.ReadI16(s.hit_rate_delta) && r.ReadI16(s.evasion_rate_delta) && r.ReadI16(s.crit_rate_delta) &&
           r.ReadI16(s.counter_rate_delta) && r.ReadI32(s.phase_override) && r.ReadF64(s.exp_mult) &&
           r.ReadF64(s.zenny_mult) && r.ReadI64(s.exp_flat) && r.ReadI64(s.zenny_flat) && r.ReadI32(s.drop_item_id) &&
           r.ReadI32(s.drop_rate) && r.ReadI32(s.steal_item_id) && r.ReadI32(s.steal_rate);
}

void SerializeEntity(std::vector<u8>& out, const ExtendedEntity& e) {
    AppendString(out, e.id);
    AppendString(out, e.kind);
    out.push_back(e.active ? 1u : 0u);
    AppendI64(out, e.stats.hp);
    AppendI64(out, e.stats.max_hp);
    AppendI64(out, e.stats.ap);
    AppendI64(out, e.stats.max_ap);
    AppendI64(out, e.stats.exp);
    AppendI64(out, e.stats.zenny);
    AppendI64(out, e.stats.level);
    AppendU32(out, static_cast<u32>(e.stats.attrs.size()));
    for (const ExtendedAttr& attr : e.stats.attrs) {
        AppendString(out, attr.key);
        AppendF64(out, attr.value);
    }
}

[[nodiscard]] bool DeserializeEntity(Reader& r, ExtendedState& next) {
    Str id;
    Str kind;
    u8 active = 0u;
    if (!r.ReadString(id) || !r.ReadString(kind) || !r.ReadU8(active)) return false;
    ExtendedEntity& e = next.UpsertEntity(id, kind);
    e.active = active != 0u;
    if (!r.ReadI64(e.stats.hp) || !r.ReadI64(e.stats.max_hp) || !r.ReadI64(e.stats.ap) || !r.ReadI64(e.stats.max_ap) ||
        !r.ReadI64(e.stats.exp) || !r.ReadI64(e.stats.zenny) || !r.ReadI64(e.stats.level)) {
        return false;
    }
    u32 attr_count = 0u;
    constexpr usize kMinAttrBytes = sizeof(u32) + sizeof(f64);
    if (!r.ReadU32(attr_count) || attr_count > kMaxCodecItems || attr_count > (r.Remaining() / kMinAttrBytes)) {
        return false;
    }
    e.stats.attrs.reserve(attr_count);
    for (u32 i = 0u; i < attr_count; ++i) {
        Str key;
        f64 value = 0.0;
        if (!r.ReadString(key) || !r.ReadF64(value)) return false;
        e.stats.SetAttr(key, value);
    }
    return true;
}

void SerializeCounts(std::vector<u8>& out, const std::vector<ExtendedCountEntry>& list) {
    AppendU32(out, static_cast<u32>(list.size()));
    for (const ExtendedCountEntry& entry : list) {
        AppendU32(out, entry.id);
        AppendI64(out, entry.count);
    }
}

[[nodiscard]] bool DeserializeCounts(Reader& r, std::vector<ExtendedCountEntry>& list) {
    u32 count = 0u;
    if (!r.ReadU32(count) || count > kMaxCodecItems || count > (r.Remaining() / kCountEntryBytes)) return false;
    list.reserve(count);
    for (u32 i = 0u; i < count; ++i) {
        u32 id = 0u;
        i64 value = 0;
        if (!r.ReadU32(id) || !r.ReadI64(value)) return false;
        SetSortedCount(list, id, value);
    }
    return true;
}

[[nodiscard]] bool DeserializeEnemyScales(Reader& r, ExtendedState& next) {
    u8 has_global = 0u;
    if (!r.ReadU8(has_global)) return false;
    if (has_global != 0u) {
        EnemyScaleSpec global_spec{};
        if (!DeserializeScaleSpec(r, global_spec)) return false;
        next.SetGlobalEnemyScale(global_spec);
    }
    u32 count = 0u;
    if (!r.ReadU32(count) || count > kMaxCodecItems) return false;
    for (u32 i = 0u; i < count; ++i) {
        u32 id = 0u;
        EnemyScaleSpec spec{};
        if (!r.ReadU32(id) || !DeserializeScaleSpec(r, spec)) return false;
        next.SetEnemyScale(id, spec);
    }
    return true;
}

} // namespace

f64 ExtendedStats::GetAttr(StrView key, f64 fallback) const noexcept {
    const auto it = std::ranges::lower_bound(attrs, key, {}, &ExtendedAttr::key);
    return (it != attrs.end() && it->key == key) ? it->value : fallback;
}

void ExtendedStats::SetAttr(StrView key, f64 value) {
    const auto it = std::ranges::lower_bound(attrs, key, {}, &ExtendedAttr::key);
    if (it != attrs.end() && it->key == key) {
        it->value = value;
    } else {
        attrs.insert(it, ExtendedAttr{Str{key}, value});
    }
}

bool ExtendedStats::RemoveAttr(StrView key) noexcept {
    const auto it = std::ranges::lower_bound(attrs, key, {}, &ExtendedAttr::key);
    if (it == attrs.end() || it->key != key) return false;
    attrs.erase(it);
    return true;
}

i64 ApplyStatScale(i64 base, const StatScale& scale) noexcept {
    i64 value = ScaleMultFlat(base, scale.mult, scale.flat);
    if (scale.cap > 0 && value > scale.cap) value = scale.cap;
    return value;
}

void ExtendedState::Clear() noexcept {
    m_entities.clear();
    m_ability_counts.clear();
    m_inventory_counts.clear();
    m_has_global_enemy_scale = false;
    m_global_enemy_scale = {};
    m_enemy_scales.clear();
    m_pending_spawns.clear();
    m_limits = {};
}

void ExtendedState::Reserve(usize entities, usize abilities, usize inventory, usize enemy_scales, usize spawns) {
    m_entities.reserve(entities);
    m_ability_counts.reserve(abilities);
    m_inventory_counts.reserve(inventory);
    m_enemy_scales.reserve(enemy_scales);
    m_pending_spawns.reserve(spawns);
}

const ExtendedEntity* ExtendedState::FindEntity(StrView id) const noexcept {
    const auto it = std::ranges::lower_bound(m_entities, id, {}, &ExtendedEntity::id);
    return (it != m_entities.end() && it->id == id) ? &(*it) : nullptr;
}

ExtendedEntity* ExtendedState::FindEntity(StrView id) noexcept {
    const auto it = std::ranges::lower_bound(m_entities, id, {}, &ExtendedEntity::id);
    return (it != m_entities.end() && it->id == id) ? &(*it) : nullptr;
}

ExtendedEntity& ExtendedState::UpsertEntity(StrView id, StrView kind) {
    const auto it = std::ranges::lower_bound(m_entities, id, {}, &ExtendedEntity::id);
    if (it != m_entities.end() && it->id == id) {
        if (!kind.empty()) it->kind.assign(kind);
        return *it;
    }
    ExtendedEntity created{};
    created.id.assign(id);
    created.kind.assign(kind);
    return *m_entities.insert(it, std::move(created));
}

bool ExtendedState::RemoveEntity(StrView id) noexcept {
    const auto it = std::ranges::lower_bound(m_entities, id, {}, &ExtendedEntity::id);
    if (it == m_entities.end() || it->id != id) return false;
    m_entities.erase(it);
    return true;
}

i64 ExtendedState::GetAbilityCount(u32 ability_id) const noexcept {
    return GetSortedCount(m_ability_counts, ability_id);
}

void ExtendedState::SetAbilityCount(u32 ability_id, i64 count) {
    SetSortedCount(m_ability_counts, ability_id, count);
}

i64 ExtendedState::GetInventoryCount(u32 item_id) const noexcept {
    return GetSortedCount(m_inventory_counts, item_id);
}

void ExtendedState::SetInventoryCount(u32 item_id, i64 count) {
    SetSortedCount(m_inventory_counts, item_id, count);
}

void ExtendedState::SetGlobalEnemyScale(const EnemyScaleSpec& spec) noexcept {
    m_has_global_enemy_scale = true;
    m_global_enemy_scale = spec;
}

void ExtendedState::ClearGlobalEnemyScale() noexcept {
    m_has_global_enemy_scale = false;
    m_global_enemy_scale = {};
}

void ExtendedState::SetEnemyScale(u32 enemy_id, const EnemyScaleSpec& spec) {
    const auto it = std::ranges::lower_bound(m_enemy_scales, enemy_id, {}, &EnemyScaleEntry::enemy_id);
    if (it != m_enemy_scales.end() && it->enemy_id == enemy_id) {
        it->spec = spec;
    } else {
        m_enemy_scales.insert(it, EnemyScaleEntry{enemy_id, spec});
    }
}

bool ExtendedState::ClearEnemyScale(u32 enemy_id) noexcept {
    const auto it = std::ranges::lower_bound(m_enemy_scales, enemy_id, {}, &EnemyScaleEntry::enemy_id);
    if (it == m_enemy_scales.end() || it->enemy_id != enemy_id) return false;
    m_enemy_scales.erase(it);
    return true;
}

void ExtendedState::ClearAllEnemyScales() noexcept {
    ClearGlobalEnemyScale();
    m_enemy_scales.clear();
}

const EnemyScaleSpec* ExtendedState::FindEnemyScale(u32 enemy_id) const noexcept {
    const auto it = std::ranges::lower_bound(m_enemy_scales, enemy_id, {}, &EnemyScaleEntry::enemy_id);
    if (it != m_enemy_scales.end() && it->enemy_id == enemy_id) return &it->spec;
    return m_has_global_enemy_scale ? &m_global_enemy_scale : nullptr;
}

i64 ExtendedState::ScaleEnemyDamage(u32 enemy_id, i64 damage, bool outgoing, bool magical) const noexcept {
    const EnemyScaleSpec* spec = FindEnemyScale(enemy_id);
    if (spec == nullptr || damage <= 0) return damage;
    f64 mult = 1.0;
    if (outgoing) {
        mult = magical ? spec->mag_out_mult : spec->phys_out_mult;
    } else {
        mult = magical ? spec->mag_in_mult : spec->phys_in_mult;
    }
    return ClampFiniteToI64(static_cast<f64>(damage) * (std::isfinite(mult) ? mult : 1.0));
}

i64 ExtendedState::ScaleEnemyExp(u32 enemy_id, i64 exp) const noexcept {
    const EnemyScaleSpec* spec = FindEnemyScale(enemy_id);
    return spec != nullptr ? ScaleMultFlat(exp, spec->exp_mult, spec->exp_flat) : exp;
}

i64 ExtendedState::ScaleEnemyZenny(u32 enemy_id, i64 zenny) const noexcept {
    const EnemyScaleSpec* spec = FindEnemyScale(enemy_id);
    return spec != nullptr ? ScaleMultFlat(zenny, spec->zenny_mult, spec->zenny_flat) : zenny;
}

void ExtendedState::ApplyEnemyScaleToStats(u32 enemy_id, ExtendedStats& stats) const noexcept {
    const EnemyScaleSpec* spec = FindEnemyScale(enemy_id);
    if (spec == nullptr) return;
    stats.level = ApplyStatScale(stats.level, spec->level);
    stats.max_hp = ApplyStatScale(stats.max_hp, spec->hp);
    stats.hp = stats.max_hp;
    stats.max_ap = ApplyStatScale(stats.max_ap, spec->ap);
    stats.ap = stats.max_ap;
}

void ExtendedState::QueueEnemySpawn(const EnemySpawnRequest& request) {
    m_pending_spawns.push_back(request);
}

bool ExtendedState::PopEnemySpawn(EnemySpawnRequest& out) noexcept {
    if (m_pending_spawns.empty()) return false;
    out = m_pending_spawns.front();
    m_pending_spawns.erase(m_pending_spawns.begin());
    return true;
}

i64 ExtendedState::ResolveLimit(StrView key, i64 vanilla_default, bool vanilla) const noexcept {
    if (vanilla) return vanilla_default;
    if (key == "damage") return m_limits.max_damage;
    if (key == "hp") return m_limits.max_hp;
    if (key == "ap") return m_limits.max_ap;
    if (key == "stat") return m_limits.max_stat;
    if (key == "level") return m_limits.max_level;
    if (key == "stack") return m_limits.max_stack;
    if (key == "zenny") return m_limits.max_zenny;
    if (key == "exp") return m_limits.max_exp;
    if (key == "party") return m_limits.max_party;
    if (key == "gear_slots") return m_limits.max_gear_slots;
    return vanilla_default;
}

void ExtendedState::Serialize(std::vector<u8>& out) const {
    out.clear();
    AppendU32(out, kFormatMagic);
    AppendU32(out, kFormatVersion);

    AppendU32(out, static_cast<u32>(m_entities.size()));
    for (const ExtendedEntity& e : m_entities) SerializeEntity(out, e);

    SerializeCounts(out, m_ability_counts);
    SerializeCounts(out, m_inventory_counts);

    out.push_back(m_has_global_enemy_scale ? 1u : 0u);
    if (m_has_global_enemy_scale) SerializeScaleSpec(out, m_global_enemy_scale);
    AppendU32(out, static_cast<u32>(m_enemy_scales.size()));
    for (const EnemyScaleEntry& entry : m_enemy_scales) {
        AppendU32(out, entry.enemy_id);
        SerializeScaleSpec(out, entry.spec);
    }
}

bool ExtendedState::Deserialize(std::span<const u8> bytes) {
    Reader r(bytes);
    u32 magic = 0u;
    u32 version = 0u;
    if (!r.ReadU32(magic) || !r.ReadU32(version) || magic != kFormatMagic || version != kFormatVersion) {
        return false;
    }
    ExtendedState next;
    constexpr usize kMinEntityBytes = (2u * sizeof(u32)) + 1u + (7u * sizeof(i64)) + sizeof(u32);
    u32 entity_count = 0u;
    if (!r.ReadU32(entity_count) || entity_count > kMaxCodecItems || entity_count > (r.Remaining() / kMinEntityBytes)) {
        return false;
    }
    next.m_entities.reserve(entity_count);
    for (u32 i = 0u; i < entity_count; ++i) {
        if (!DeserializeEntity(r, next)) return false;
    }
    if (!DeserializeCounts(r, next.m_ability_counts) || !DeserializeCounts(r, next.m_inventory_counts) ||
        !DeserializeEnemyScales(r, next) || r.Remaining() != 0u) {
        return false;
    }
    *this = std::move(next);
    return true;
}

ExtendedState& ActiveExtendedState() noexcept {
    static ExtendedState s_state;
    return s_state;
}

void ResetExtendedState() noexcept {
    ActiveExtendedState().Clear();
}

} // namespace bof3::bridge
