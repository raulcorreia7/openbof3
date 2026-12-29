#pragma once

#include <bof3/assets/schema/types.hpp>

#include <array>
#include <cstdint>
#include <vector>

namespace bof3 {

// The world owns the active scene, including progress across field and battle transitions.
// An adapter may address a prefix of the script variables. Extra slots survive that handoff.
struct ScenarioState {
    i32 scenario_id{};
    u32 flags{};
    u32 mode{};
    u32 staged_actor_slot{};
    i32 step{};
    u32 sub_step{};
    u32 timer{};
    u32 last_encounter_steps{};
    std::vector<i32> variables;

    [[nodiscard]] bool operator==(const ScenarioState&) const = default;
};

} // namespace bof3

namespace bof3::story {

struct DesertCell {
    u16 x = 0u;
    u16 y = 0u;
};

// Desert of Death (AREA189) clock, water, grid bounds, and 12-bit star compass config.
struct DesertConfig {
    u16 dawn_tick = 0x1B0u;
    u16 day_tick = 0x1E0u;
    u16 dusk_tick = 0x390u;
    u16 day_length = 0x3C0u;
    u16 initial_water = 0xF0u;
    u16 transition_water_bonus = 8u;
    u16 day_water_drain = 3u;
    u16 night_water_drain = 1u;
    u8 hp_drains_per_fatigue = 4u;
    u8 facing_count = 16u;
    u8 facing_mask = 0x0Fu;

    i32 min_x = 10;
    i32 max_x = 30;
    i32 min_y = 14;
    i32 max_y = 24;
    DesertCell start{24u, 23u};
    i32 manmo_min_x = 22;
    i32 manmo_max_x = 23;
    i32 manmo_max_y = 16;

    static constexpr usize kTreasureCount = 6u;

    i32 compass_circle = 4096;
    i32 compass_mask = 0xFFFu;
    i32 north_star_angle = 0x200;
    i32 evening_star_angle = 0x400;
    i32 fake_star_angle = -0x200;
};

inline constexpr DesertConfig kDesert{};

struct DesertNavState {
    i32 cell_x = static_cast<i32>(kDesert.start.x);
    i32 cell_y = static_cast<i32>(kDesert.start.y);
    i32 pos_x_fixed = static_cast<i32>(kDesert.start.x) << 8;
    i32 pos_y_fixed = static_cast<i32>(kDesert.start.y) << 8;
    i32 camera_yaw = 0;
    u16 clock = 0u;
    u16 water = kDesert.initial_water;
    u16 days_elapsed = 0u;
    u32 fatigue_hits = 0u;
    u32 hp_drain_ticks = 0u;
    u8 facing = 2u;
    u8 return_facing = 2u;
    u8 drain_counter = 0u;
    u8 treasure_flags_mask = 0u;
    bool manmo_triggered = false;
    bool oasis_returned = false;
    bool initialized = false;
};

inline void StepDesertFacingCore(DesertNavState& nav, u8 facing16, u16 clock_advance) noexcept {
    static constexpr std::array<i32, 16> kDx{0, 1, 1, 1, 1, 1, 1, 1, 0, -1, -1, -1, -1, -1, -1, -1};
    static constexpr std::array<i32, 16> kDy{-1, -1, -1, -1, 0, 1, 1, 1, 1, 1, 1, 1, 0, -1, -1, -1};
    nav.initialized = true;
    const u8 dir = facing16 & kDesert.facing_mask;
    nav.facing = dir;
    nav.cell_x += kDx[dir];
    nav.cell_y += kDy[dir];
    if (nav.cell_x < kDesert.min_x) nav.cell_x = kDesert.max_x;
    if (nav.cell_x > kDesert.max_x) nav.cell_x = kDesert.min_x;
    if (nav.cell_y < kDesert.min_y) nav.cell_y = kDesert.max_y;
    if (nav.cell_y > kDesert.max_y) nav.cell_y = kDesert.min_y;
    nav.pos_x_fixed = nav.cell_x << 8;
    nav.pos_y_fixed = nav.cell_y << 8;

    const u32 next_clock = static_cast<u32>(nav.clock) + clock_advance;
    if (next_clock >= kDesert.day_length) {
        nav.clock = static_cast<u16>(next_clock % kDesert.day_length);
        ++nav.days_elapsed;
    } else {
        nav.clock = static_cast<u16>(next_clock);
    }
    const bool is_day = nav.clock >= kDesert.day_tick && nav.clock < kDesert.dusk_tick;
    const u16 drain = is_day ? kDesert.day_water_drain : kDesert.night_water_drain;
    if (nav.water > drain) {
        nav.water = static_cast<u16>(nav.water - drain);
    } else {
        nav.water = 0u;
        ++nav.hp_drain_ticks;
        if (++nav.drain_counter >= kDesert.hp_drains_per_fatigue) {
            nav.drain_counter = 0u;
            ++nav.fatigue_hits;
        }
    }
    if (nav.cell_x >= kDesert.manmo_min_x && nav.cell_x <= kDesert.manmo_max_x && nav.cell_y <= kDesert.manmo_max_y) {
        nav.manmo_triggered = true;
    }
}

} // namespace bof3::story
