#pragma once

// Zero-ECS, zero-alloc QoL state structures and pure helpers (bof3-enhanced Wave 2 parity).

#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include <algorithm>
#include <array>

namespace bof3::extras {

using ::core::f32;
using ::core::i32;
using ::core::i64;
using ::core::SmallStr;
using ::core::StrView;
using ::core::u32;
using ::core::u8;
using ::core::usize;

inline constexpr usize kQolNameCapacity = 24u;
inline constexpr usize kQolMaxInspectEnemies = 8u;
inline constexpr usize kDesertCompassDirections = 16u;
inline constexpr i32 kDesertCompassMask = 0x0F;
inline constexpr i32 kDesertWaterMaxDefault = 0xF0;
inline constexpr i32 kDesertOasisTargetX = 22;
inline constexpr i32 kDesertOasisTargetY = 16;
inline constexpr i32 kDesertReturnOasisX = 23;
inline constexpr i32 kDesertReturnOasisY = 14;
inline constexpr u32 kMaxFortifyPercent = 100u;

enum class PartyChangeMode : u8 {
    Off = 0,
    Joined = 1,
    All = 2,
};

[[nodiscard]] constexpr bool CanChangeParty(PartyChangeMode mode, bool retail_allowed, bool blocked_area) noexcept {
    if (retail_allowed) return true;
    if (mode == PartyChangeMode::Off) return false;
    return !blocked_area;
}

struct AutoBattleState {
    bool active = false;
    bool at_battle_entrance = false;
    u32 command_round = 0u;
    u32 fortify_percent = 0u;
    bool fortified_this_battle = false;

    constexpr void Reset() noexcept {
        active = false;
        at_battle_entrance = false;
        command_round = 0u;
        fortified_this_battle = false;
    }

    [[nodiscard]] constexpr bool CanStart(bool in_battle, bool input_locked) const noexcept {
        return in_battle && !input_locked && !active;
    }

    [[nodiscard]] constexpr bool TryStart(bool in_battle, bool input_locked) noexcept {
        if (!CanStart(in_battle, input_locked)) return false;
        active = true;
        return true;
    }

    constexpr void Stop() noexcept { active = false; }

    [[nodiscard]] constexpr i64 ApplyFortifyBonus(i64 base_hp) const noexcept {
        if (base_hp <= 0) return base_hp;
        const u32 pct = std::min(fortify_percent, kMaxFortifyPercent);
        if (pct == 0u) return base_hp;
        return base_hp + (base_hp * static_cast<i64>(pct)) / 100;
    }
};

[[nodiscard]] constexpr StrView DesertCompassName(i32 heading_idx) noexcept {
    constexpr std::array<StrView, kDesertCompassDirections> kNames = {
        "NW", "NNW", "N", "NNE", "NE", "ENE", "E", "ESE", "SE", "SSE", "S", "SSW", "SW", "WSW", "W", "WNW",
    };
    return kNames[static_cast<usize>(heading_idx & kDesertCompassMask)];
}

[[nodiscard]] constexpr StrView DesertTargetHint(i32 tile_x, i32 tile_y, bool oasis_cleared) noexcept {
    constexpr std::array<std::array<StrView, 3u>, 3u> kDirectionGrid = {{
        {{"NW", "N", "NE"}},
        {{"W", "HERE (Oasis)", "E"}},
        {{"SW", "S", "SE"}},
    }};

    const i32 target_x = oasis_cleared ? kDesertReturnOasisX : kDesertOasisTargetX;
    const i32 target_y = oasis_cleared ? kDesertReturnOasisY : kDesertOasisTargetY;
    const i32 dx = target_x - tile_x;
    const i32 dy = target_y - tile_y;
    if (dx == 0 && dy == 0) return "HERE (Oasis)";

    const usize row = dy < 0 ? 0u : (dy > 0 ? 2u : 1u);
    usize col = 1u;
    if (row == 1u) {
        col = dx > 0 ? 2u : 0u;
    } else if (dx < -1) {
        col = 0u;
    } else if (dx > 1) {
        col = 2u;
    }
    return kDirectionGrid[row][col];
}

struct DesertDirectionsState {
    bool compass_enabled = false;
    bool notes_fixed = false;
    bool in_desert = false;
    bool oasis_cleared = false;
    i32 heading_idx = 0;
    i32 tile_x = 0;
    i32 tile_y = 0;

    constexpr void Reset() noexcept {
        in_desert = false;
        oasis_cleared = false;
        heading_idx = 0;
        tile_x = 0;
        tile_y = 0;
    }

    [[nodiscard]] constexpr StrView HeadingName() const noexcept { return DesertCompassName(heading_idx); }

    [[nodiscard]] constexpr StrView TargetHint() const noexcept {
        return DesertTargetHint(tile_x, tile_y, oasis_cleared);
    }
};

struct BattleInspectEnemy {
    bool alive = false;
    SmallStr<kQolNameCapacity> name{};
    i64 hp = 0;
    i64 max_hp = 0;
    i32 level = 0;
    i64 exp = 0;
    i64 zenny = 0;
    i64 agility = 0;
    bool has_steal = false;
    bool has_drop = false;
    SmallStr<kQolNameCapacity> steal_item{};
    SmallStr<kQolNameCapacity> drop_item{};
    SmallStr<kQolNameCapacity> elem_tag{};

    [[nodiscard]] constexpr bool PartyGetsExTurn(i64 party_lead_agility) const noexcept {
        return alive && agility > 0 && party_lead_agility >= agility * 2;
    }
};

struct BattleInspectState {
    bool in_battle = false;
    u32 enemy_count = 0u;
    i32 dragon_trial_baseline = 0;
    i32 dragon_trial_effective = 0;
    i32 director_phase = 0;
    i32 director_stomp_streak = 0;
    i32 director_struggle_streak = 0;
    i32 director_cooldown = 0;
    i64 party_lead_agility = 0;
    bool ex_turn_active = false;
    std::array<BattleInspectEnemy, kQolMaxInspectEnemies> enemies{};

    constexpr void Reset() noexcept { *this = BattleInspectState{}; }

    [[nodiscard]] constexpr bool AddEnemy(const BattleInspectEnemy& enemy) noexcept {
        if (enemy_count >= kQolMaxInspectEnemies) return false;
        enemies[enemy_count++] = enemy;
        return true;
    }

    constexpr void RecomputeExTurn() noexcept {
        i64 slowest_alive_agi = 0;
        for (u32 i = 0u; i < enemy_count && i < kQolMaxInspectEnemies; ++i) {
            const BattleInspectEnemy& e = enemies[i];
            if (!e.alive || e.agility <= 0) continue;
            if (slowest_alive_agi == 0 || e.agility < slowest_alive_agi) {
                slowest_alive_agi = e.agility;
            }
        }
        ex_turn_active = slowest_alive_agi > 0 && party_lead_agility >= slowest_alive_agi * 2;
    }
};

struct FieldTelemetryState {
    bool in_field = false;
    u32 area_id = 0u;
    i32 encounter_steps = 0;
    i32 encounter_threshold = 0;
    bool in_desert = false;
    i32 desert_water = 0;
    i32 desert_water_max = kDesertWaterMaxDefault;
    i32 desert_clock = 0;
    i32 desert_days = 0;
    bool desert_night = false;
    i32 desert_heading_idx = 0;
    i32 desert_tile_x = 0;
    i32 desert_tile_y = 0;
    bool desert_oasis_cleared = false;
    u32 chests_opened = 0u;
    u32 search_spots_found = 0u;

    constexpr void Reset() noexcept { *this = FieldTelemetryState{}; }

    [[nodiscard]] constexpr f32 EncounterProgress() const noexcept {
        if (encounter_threshold <= 0) return 0.0f;
        const f32 ratio = static_cast<f32>(encounter_steps) / static_cast<f32>(encounter_threshold);
        return std::clamp(ratio, 0.0f, 1.0f);
    }

    [[nodiscard]] constexpr f32 DesertWaterRatio() const noexcept {
        if (desert_water_max <= 0) return 0.0f;
        const f32 ratio = static_cast<f32>(desert_water) / static_cast<f32>(desert_water_max);
        return std::clamp(ratio, 0.0f, 1.0f);
    }

    [[nodiscard]] constexpr StrView DesertHeadingName() const noexcept { return DesertCompassName(desert_heading_idx); }

    [[nodiscard]] constexpr StrView DesertTargetHint() const noexcept {
        return bof3::extras::DesertTargetHint(desert_tile_x, desert_tile_y, desert_oasis_cleared);
    }
};

} // namespace bof3::extras
