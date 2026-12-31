#pragma once

// Host-side extended gameplay state sidecar persisted alongside enhanced saves.
// Lifts PS1 party, damage, HP, AP, stack, zenny, gear, and stat limits when !vanilla;
// strict --vanilla bypass keeps the retail 0x10B0-byte SaveData untouched (0-LSB parity).

#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include <array>
#include <span>
#include <vector>

namespace bof3::bridge {

using ::core::f64;
using ::core::i16;
using ::core::i32;
using ::core::i64;
using ::core::Str;
using ::core::StrView;
using ::core::u32;
using ::core::u8;
using ::core::usize;

inline constexpr usize kResistanceElementCount = 8u;

struct StatScale {
    f64 mult = 1.0;
    i64 flat = 0;
    i64 cap = 0; // 0 = uncapped (i64 range)
};

struct EnemyScaleSpec {
    StatScale level{};
    StatScale hp{};
    StatScale ap{};
    StatScale power{};
    StatScale defense{};
    StatScale agility{};
    StatScale intelligence{};
    f64 phys_out_mult = 1.0;
    f64 phys_in_mult = 1.0;
    f64 mag_out_mult = 1.0;
    f64 mag_in_mult = 1.0;
    f64 ability_power_mult = 1.0;
    f64 ap_cost_mult = 1.0;
    std::array<i16, kResistanceElementCount> resistance_overrides{
        -1, -1, -1, -1, -1, -1, -1, -1,
    };
    i16 hit_rate_delta = 0;
    i16 evasion_rate_delta = 0;
    i16 crit_rate_delta = 0;
    i16 counter_rate_delta = 0;
    i32 phase_override = -1;
    f64 exp_mult = 1.0;
    f64 zenny_mult = 1.0;
    i64 exp_flat = 0;
    i64 zenny_flat = 0;
    i32 drop_item_id = -1;
    i32 drop_rate = -1;
    i32 steal_item_id = -1;
    i32 steal_rate = -1;
};

struct EnemyScaleEntry {
    u32 enemy_id = 0u;
    EnemyScaleSpec spec{};
};

struct EnemySpawnRequest {
    u32 enemy_id = 0u;
    i32 slot = -1; // -1 = auto-append
    i32 x = 0;
    i32 y = 0;
    bool has_scale = false;
    EnemyScaleSpec scale{};
};

struct ExtendedAttr {
    Str key;
    f64 value = 0.0;
};

struct ExtendedStats {
    i64 hp = 0;
    i64 max_hp = 0;
    i64 ap = 0;
    i64 max_ap = 0;
    i64 exp = 0;
    i64 zenny = 0;
    i64 level = 0;
    std::vector<ExtendedAttr> attrs;

    [[nodiscard]] f64 GetAttr(StrView key, f64 fallback = 0.0) const noexcept;
    void SetAttr(StrView key, f64 value);
    bool RemoveAttr(StrView key) noexcept;
};

struct ExtendedEntity {
    Str id;
    Str kind;
    ExtendedStats stats;
    bool active = true;
};

struct ExtendedCountEntry {
    u32 id = 0u;
    i64 count = 0;
};

// Lifted enhanced limit defaults (applied strictly when !vanilla).
struct ExtendedLimits {
    i64 max_party = 6;
    i64 max_damage = 99999;
    i64 max_hp = 99999;
    i64 max_ap = 9999;
    i64 max_stat = 9999;
    i64 max_level = 99;
    i64 max_stack = 9999;
    i64 max_zenny = 999999999;
    i64 max_exp = 999999999;
    i64 max_gear_slots = 8;
};

[[nodiscard]] i64 ApplyStatScale(i64 base, const StatScale& scale) noexcept;

class ExtendedState {
public:
    static constexpr u32 kFormatMagic = 0x42334558u; // "B3EX"
    static constexpr u32 kFormatVersion = 1u;

    ExtendedState() = default;
    void Clear() noexcept;
    void Reserve(usize entities, usize abilities = 0u, usize inventory = 0u, usize enemy_scales = 0u,
                 usize spawns = 0u);

    [[nodiscard]] const ExtendedEntity* FindEntity(StrView id) const noexcept;
    [[nodiscard]] ExtendedEntity* FindEntity(StrView id) noexcept;
    ExtendedEntity& UpsertEntity(StrView id, StrView kind = {});
    bool RemoveEntity(StrView id) noexcept;
    [[nodiscard]] std::span<const ExtendedEntity> Entities() const noexcept { return m_entities; }
    void ClearEntities() noexcept { m_entities.clear(); }

    [[nodiscard]] i64 GetAbilityCount(u32 ability_id) const noexcept;
    void SetAbilityCount(u32 ability_id, i64 count);
    [[nodiscard]] i64 GetInventoryCount(u32 item_id) const noexcept;
    void SetInventoryCount(u32 item_id, i64 count);
    [[nodiscard]] std::span<const ExtendedCountEntry> AbilityCounts() const noexcept { return m_ability_counts; }
    [[nodiscard]] std::span<const ExtendedCountEntry> InventoryCounts() const noexcept { return m_inventory_counts; }

    void SetGlobalEnemyScale(const EnemyScaleSpec& spec) noexcept;
    void ClearGlobalEnemyScale() noexcept;
    void SetEnemyScale(u32 enemy_id, const EnemyScaleSpec& spec);
    bool ClearEnemyScale(u32 enemy_id) noexcept;
    void ClearAllEnemyScales() noexcept;
    [[nodiscard]] const EnemyScaleSpec* FindEnemyScale(u32 enemy_id) const noexcept;
    [[nodiscard]] const EnemyScaleSpec* GlobalEnemyScale() const noexcept {
        return m_has_global_enemy_scale ? &m_global_enemy_scale : nullptr;
    }
    [[nodiscard]] std::span<const EnemyScaleEntry> EnemyScales() const noexcept { return m_enemy_scales; }

    [[nodiscard]] i64 ScaleEnemyDamage(u32 enemy_id, i64 damage, bool outgoing, bool magical) const noexcept;
    [[nodiscard]] i64 ScaleEnemyExp(u32 enemy_id, i64 exp) const noexcept;
    [[nodiscard]] i64 ScaleEnemyZenny(u32 enemy_id, i64 zenny) const noexcept;
    void ApplyEnemyScaleToStats(u32 enemy_id, ExtendedStats& stats) const noexcept;

    void QueueEnemySpawn(const EnemySpawnRequest& request);
    [[nodiscard]] bool PopEnemySpawn(EnemySpawnRequest& out) noexcept;
    [[nodiscard]] std::span<const EnemySpawnRequest> PendingSpawns() const noexcept { return m_pending_spawns; }
    void ClearPendingSpawns() noexcept { m_pending_spawns.clear(); }

    [[nodiscard]] const ExtendedLimits& Limits() const noexcept { return m_limits; }
    [[nodiscard]] ExtendedLimits& Limits() noexcept { return m_limits; }
    [[nodiscard]] i64 ResolveLimit(StrView key, i64 vanilla_default, bool vanilla) const noexcept;

    void Serialize(std::vector<u8>& out) const;
    [[nodiscard]] bool Deserialize(std::span<const u8> bytes);

private:
    std::vector<ExtendedEntity> m_entities;
    std::vector<ExtendedCountEntry> m_ability_counts;
    std::vector<ExtendedCountEntry> m_inventory_counts;
    bool m_has_global_enemy_scale = false;
    EnemyScaleSpec m_global_enemy_scale{};
    std::vector<EnemyScaleEntry> m_enemy_scales;
    std::vector<EnemySpawnRequest> m_pending_spawns;
    ExtendedLimits m_limits{};
};

[[nodiscard]] ExtendedState& ActiveExtendedState() noexcept;
void ResetExtendedState() noexcept;

} // namespace bof3::bridge
