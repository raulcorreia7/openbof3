#pragma once

// Pure headless C++23 World Map, Ocean/Boat, Compass Heading, Area Entry/Exit
// Trigger, Camp Transition, Random Encounter Step Counter, and Scenario/Event
// Flag state machine matching bof3-decomp (e95391534d) with zero GPU/IO headers.

#include <bof3/data/prototype_schema.hpp>
#include <bof3/sim/rules/combat_rules.hpp>
#include <bof3/sim/world/phase_stack.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <array>
#include <vector>

namespace bof3::sim_world {

inline constexpr usize kWorldMapRegionCount = 11u;
inline constexpr usize kWorldMapDestinationCount = 10u;
inline constexpr usize kEncounterThresholdTableSize = 16u;
inline constexpr usize kScenarioCount = 20u;
inline constexpr usize kScenarioFlagRowBytes = 8u;
inline constexpr usize kEventFlagBytes = 40u;
inline constexpr usize kChestFlagBytes = 32u;
inline constexpr usize kSearchSpotFlagBytes = 32u;
inline constexpr i32 kCompassCircle = 4096;
inline constexpr i32 kCompassMask = 0x0FFF;
inline constexpr u32 kCampRestEventFlag = 119u;
inline constexpr u32 kDesertAreaId = 189u;
inline constexpr u32 kDesertBattlefieldAreaId = 125u;
inline constexpr u32 kDesertCampDayAreaId = 191u;
inline constexpr u32 kDesertCampNightAreaId = 192u;
inline constexpr u8 kWorldBannerCount = 3u;

// Exact 11 world-map region area IDs matching g_WorldMapRegions[11] in bof3-decomp.
inline constexpr std::array<u16, kWorldMapRegionCount> kWorldMapRegionAreaIds{{
    16u,
    33u,
    45u,
    65u,
    87u,
    88u,
    104u,
    115u,
    121u,
    151u,
    152u,
}};

// Exact encounter step threshold table matching s_EncounterStepThresholds[16] in bof3-decomp.
inline constexpr std::array<u8, kEncounterThresholdTableSize> kEncounterStepThresholds{{
    0x00u,
    0x00u,
    0x78u,
    0x3Cu,
    0x60u,
    0x30u,
    0x48u,
    0x24u,
    0x18u,
    0x0Cu,
    0x10u,
    0x08u,
    0x08u,
    0x04u,
    0x00u,
    0x00u,
}};

struct WorldMapCampDest {
    u16 world_area_id = 0u;
    u16 camp_area_id = 0u;
    u8 spawn_x = 0u;
    u8 spawn_y = 0u;
};

struct WorldMapBattlefieldLink {
    u16 world_area_id = 0u;
    u16 battlefield_area_id = 0u;
};

inline constexpr std::array<WorldMapCampDest, kWorldMapDestinationCount> kWorldMapCampDestinations{{
    {16u, 90u, 0x13u, 0x16u},
    {33u, 90u, 0x13u, 0x16u},
    {45u, 90u, 0x13u, 0x16u},
    {65u, 90u, 0x13u, 0x16u},
    {87u, 90u, 0x13u, 0x16u},
    {88u, 90u, 0x13u, 0x16u},
    {115u, 90u, 0x13u, 0x16u},
    {121u, 187u, 0x24u, 0x2Cu},
    {151u, 153u, 0x13u, 0x16u},
    {152u, 154u, 0x13u, 0x16u},
}};

inline constexpr std::array<WorldMapBattlefieldLink, kWorldMapDestinationCount> kWorldMapBattlefields{{
    {16u, 20u},
    {33u, 29u},
    {45u, 63u},
    {65u, 64u},
    {87u, 72u},
    {88u, 73u},
    {115u, 110u},
    {121u, 20u},
    {151u, 124u},
    {152u, 125u},
}};

enum class TravelMode : u8 {
    OnFoot = 0u,
    Boat,
    BlackShip,
    DesertCrossing,
};

struct EncounterZoneSpec {
    i32 min_x = 0u;
    i32 min_y = 0u;
    i32 max_x = 0u;
    i32 max_y = 0u;
    u8 rate = 0u;
    u8 zone_type = 0u;
    u8 seed = 0u;
    u8 pick = 0u;
};

struct AreaExitTrigger {
    i32 min_x = 0;
    i32 min_y = 0;
    i32 max_x = 0;
    i32 max_y = 0;
    u32 target_area_id = 0u;
    i32 dest_x = 0;
    i32 dest_y = 0;
    u8 dest_facing = 0u;
    bool requires_confirm = true;
};

struct WorldMapLandmark {
    i32 x = 0;
    i32 y = 0;
    u32 target_area_id = 0u;
    u8 point_type = 0u;
    bool is_fishing_spot = false;
    bool is_dock = false;
};

struct BoatRouteSpec {
    u32 route_id = 0u;
    u32 destination_area_id = 0u;
    i32 dock_x = 0;
    i32 dock_y = 0;
    u8 arrival_facing = 0u;
    u32 voyage_steps = 8u;
    u8 ocean_encounter_rate = 0u;
    bool requires_sea_charts = false;
};

struct ReturnPointState {
    i32 x_fixed = 0;
    i32 y_fixed = 0;
    u32 area_id = 0u;
    u8 facing = 0u;
    bool pending = false;

    [[nodiscard]] bool operator==(const ReturnPointState&) const noexcept = default;
};

struct DesertCrossingState {
    u16 clock = 0u;
    u8 days = 0u;
    u8 water_reserve = 0xF0u;
    u8 drain_counter = 0u;
    u32 fatigue_hits = 0u;
    u32 hp_drain_ticks = 0u;
    bool is_night = false;
    bool manmo_triggered = false;

    [[nodiscard]] bool operator==(const DesertCrossingState&) const noexcept = default;
};

// Scenario, event, chest, and search-spot flag bitsets with exact SYS_*Flag bit math.
struct WorldFlagStore {
    std::array<std::array<u8, kScenarioFlagRowBytes>, kScenarioCount> scenario_flags{};
    std::array<u8, kEventFlagBytes> event_flags{};
    std::array<u8, kChestFlagBytes> chest_flags{};
    std::array<u8, kSearchSpotFlagBytes> search_spot_flags{};
    std::array<u8, 4u> script_vars{};
    u8 active_scenario = 0u;

    void SetScenarioFlag(u8 scenario_id, u32 bit_index) noexcept;
    void ClearScenarioFlag(u8 scenario_id, u32 bit_index) noexcept;
    [[nodiscard]] bool TestScenarioFlag(u8 scenario_id, u32 bit_index) const noexcept;
    void ToggleScenarioFlag(u8 scenario_id, u8 bit_index) noexcept;

    void SetEventFlag(u32 bit_index) noexcept;
    void ClearEventFlag(u32 bit_index) noexcept;
    [[nodiscard]] bool TestEventFlag(u32 bit_index) const noexcept;
    void ToggleEventFlag(u8 bit_index) noexcept;

    void SetChestFlag(u32 bit_index) noexcept;
    [[nodiscard]] bool TestChestFlag(u32 bit_index) const noexcept;

    void SetSearchSpotFlag(u32 bit_index) noexcept;
    [[nodiscard]] bool TestSearchSpotFlag(u32 bit_index) const noexcept;
};

struct WorldNavState {
    u32 current_area_id = 16u;
    i32 x_fixed = 0;
    i32 y_fixed = 0;
    u8 facing = 0u;          // 0..7 on field/world map, 0..15 in compass/boat/desert
    i32 compass_heading = 0; // 0..4095 (12-bit angle circle)
    TravelMode travel_mode = TravelMode::OnFoot;
    bool boat_unlocked = false;
    bool has_sea_charts = false;
    u32 active_boat_route_id = 0u;
    u32 voyage_steps_remaining = 0u;
    u16 encounter_steps = 0u;
    u16 encounter_threshold = 0u;
    bool encounters_disabled = false;
    u8 world_banner_state = 0u;
    ReturnPointState return_point{};
    DesertCrossingState desert{};
    WorldFlagStore flags{};

    [[nodiscard]] constexpr i32 CellX() const noexcept { return x_fixed >> 16; }
    [[nodiscard]] constexpr i32 CellY() const noexcept { return y_fixed >> 16; }
    void SetCell(i32 cx, i32 cy) noexcept {
        x_fixed = cx << 16;
        y_fixed = cy << 16;
    }
};

struct WorldStepResult {
    bool moved = false;
    bool encounter_triggered = false;
    u32 battlefield_area_id = 0u;
    Opt<AreaExitTrigger> entered_trigger{};
    Opt<WorldMapLandmark> standing_landmark{};
    bool boat_arrived = false;
};

struct CampTransitionResult {
    bool allowed = false;
    u32 destination_area_id = 0u;
    i32 spawn_x = 0;
    i32 spawn_y = 0;
};

// Pure retail-parity region, zone, and encounter step threshold functions.
[[nodiscard]] u8 FindWorldMapRegion(u32 area_id) noexcept;
[[nodiscard]] Opt<WorldMapCampDest> FindWorldMapCampDestination(u32 area_id) noexcept;
[[nodiscard]] Opt<u16> FindWorldMapBattlefield(u32 area_id) noexcept;
[[nodiscard]] const EncounterZoneSpec* FindEncounterZone(Span<const EncounterZoneSpec> zones, i32 cell_x,
                                                         i32 cell_y) noexcept;
[[nodiscard]] u16 RollEncounterThreshold(u8 zone_rate, bool keep_armed, u16 current_threshold, bool encounters_disabled,
                                         bool has_holy_mantle, bool has_bell_collar,
                                         sim_rules::DeterministicRng& rng) noexcept;
[[nodiscard]] bool EvaluateEncounterTrigger(u16 steps, u16 threshold, u8 field_counter, bool encounters_disabled,
                                            u8 zone_rate) noexcept;

class WorldNavigator {
public:
    explicit WorldNavigator(WorldNavState initial = {}) noexcept : m_state(std::move(initial)) {}

    void SetEncounterZones(std::vector<EncounterZoneSpec> zones) { m_zones = std::move(zones); }
    void SetExitTriggers(std::vector<AreaExitTrigger> triggers) { m_triggers = std::move(triggers); }
    void SetLandmarks(std::vector<WorldMapLandmark> landmarks) { m_landmarks = std::move(landmarks); }
    void SetBoatRoutes(std::vector<BoatRouteSpec> routes) { m_boat_routes = std::move(routes); }

    [[nodiscard]] WorldNavState& State() noexcept { return m_state; }
    [[nodiscard]] const WorldNavState& State() const noexcept { return m_state; }

    void RearmEncounterThreshold(bool keep_armed, bool has_holy_mantle, bool has_bell_collar,
                                 sim_rules::DeterministicRng& rng) noexcept;

    void TurnCompass(i32 delta_steps_16) noexcept;
    void CycleWorldBanner() noexcept;

    [[nodiscard]] WorldStepResult StepWorld(i32 dx_cells, i32 dy_cells, u8 field_counter, bool confirm_trigger,
                                            bool has_holy_mantle, bool has_bell_collar,
                                            sim_rules::DeterministicRng& rng, PhaseStack* phases = nullptr,
                                            bool defer_entry = false);

    [[nodiscard]] bool BoardBoat(u32 route_id, bool black_ship = false) noexcept;
    [[nodiscard]] WorldStepResult StepBoatVoyage(bool has_holy_mantle, bool has_bell_collar,
                                                 sim_rules::DeterministicRng& rng, PhaseStack* phases = nullptr);
    [[nodiscard]] bool DisembarkBoat(PhaseStack* phases = nullptr);

    [[nodiscard]] WorldStepResult StepDesert(u16 clock_advance, sim_rules::DeterministicRng& rng,
                                             PhaseStack* phases = nullptr);

    [[nodiscard]] CampTransitionResult EnterCamp(bool camp_locked, sim_rules::DeterministicRng& rng,
                                                 PhaseStack* phases = nullptr);
    [[nodiscard]] CampTransitionResult LeaveCamp(PhaseStack* phases = nullptr);

    [[nodiscard]] bool EnterArea(u32 area_id, i32 dest_x, i32 dest_y, u8 dest_facing,
                                 const data::PrototypeCatalog* catalog = nullptr, PhaseStack* phases = nullptr);

private:
    WorldNavState m_state{};
    std::vector<EncounterZoneSpec> m_zones{};
    std::vector<AreaExitTrigger> m_triggers{};
    std::vector<WorldMapLandmark> m_landmarks{};
    std::vector<BoatRouteSpec> m_boat_routes{};
};

} // namespace bof3::sim_world
