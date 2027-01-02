#include <bof3/sim/world/world_navigation.hpp>

#include <algorithm>
#include <limits>

namespace bof3::sim_world {
namespace {

constexpr std::array<i8, 4u> kReturnFacingJitters{{-1, 0, 1, 0}};
constexpr std::array<i32, 16u> kDesertDx{{0, 1, 1, 1, 1, 1, 1, 1, 0, -1, -1, -1, -1, -1, -1, -1}};
constexpr std::array<i32, 16u> kDesertDy{{-1, -1, -1, -1, 0, 1, 1, 1, 1, 1, 1, 1, 0, -1, -1, -1}};
constexpr u32 kFlagBits = std::numeric_limits<u8>::digits;
constexpr u32 kEncounterRollMask = 0x1fu;
constexpr u32 kByteMax = std::numeric_limits<u8>::max();
constexpr u8 kVoyageFieldCounter = 4u;
constexpr i32 kCompassDirections = 16;
constexpr i32 kWalkingDirections = 8;
constexpr i32 kCampEntranceX = 0x13;
constexpr i32 kCampEntranceY = 0x16;
constexpr u16 kDesertDayTick = 0x1E0u;
constexpr u16 kDesertDayLength = 0x3C0u;
constexpr u8 kDesertWaterBonus = 8u;
constexpr u8 kDesertDayDrain = 3u;
constexpr u8 kDesertNightDrain = 1u;
constexpr u8 kDesertDrainPerFatigue = 4u;
constexpr i32 kDesertMinX = 10;
constexpr i32 kDesertMaxX = 30;
constexpr i32 kDesertMinY = 14;
constexpr i32 kDesertMaxY = 24;
constexpr i32 kDesertManmoMinX = 22;
constexpr i32 kDesertManmoMaxX = 23;
constexpr i32 kDesertManmoMaxY = 16;

enum class FlagOp : u8 { Set, Clear, Toggle };
void UpdateBit(std::span<u8> bytes, u32 index, FlagOp op) noexcept {
    const auto offset = index / kFlagBits;
    if (offset >= bytes.size()) return;
    auto& value = bytes[offset];
    const auto mask = static_cast<u8>(1u << (index % kFlagBits));
    switch (op) {
    case FlagOp::Set:
        value |= mask;
        break;
    case FlagOp::Clear:
        value &= static_cast<u8>(~mask);
        break;
    case FlagOp::Toggle:
        value ^= mask;
        break;
    }
}
[[nodiscard]] bool TestBit(Span<const u8> bytes, u32 index) noexcept {
    const auto offset = index / kFlagBits;
    return offset < bytes.size() && (bytes[offset] & (1u << (index % kFlagBits))) != 0;
}

[[nodiscard]] u8 FacingFromDelta8(i32 dx, i32 dy, u8 fallback) noexcept {
    if (dx == 0 && dy == 0) return fallback;
    enum : u8 { UpLeft, Up, UpRight, Right, DownRight, Down, DownLeft, Left };
    constexpr u8 kHeading[3][3] = {{UpLeft, Up, UpRight}, {Left, Up, Right}, {DownLeft, Down, DownRight}};
    return kHeading[1 + std::clamp(dy, -1, 1)][1 + std::clamp(dx, -1, 1)];
}

} // namespace

void WorldFlagStore::SetScenarioFlag(u8 scenario_id, u32 bit_index) noexcept {
    if (scenario_id < scenario_flags.size()) UpdateBit(scenario_flags[scenario_id], bit_index, FlagOp::Set);
}

void WorldFlagStore::ClearScenarioFlag(u8 scenario_id, u32 bit_index) noexcept {
    if (scenario_id < scenario_flags.size()) UpdateBit(scenario_flags[scenario_id], bit_index, FlagOp::Clear);
}

bool WorldFlagStore::TestScenarioFlag(u8 scenario_id, u32 bit_index) const noexcept {
    if (scenario_id >= scenario_flags.size()) return false;
    return TestBit(scenario_flags[scenario_id], bit_index);
}

void WorldFlagStore::ToggleScenarioFlag(u8 scenario_id, u8 bit_index) noexcept {
    if (scenario_id < scenario_flags.size()) UpdateBit(scenario_flags[scenario_id], bit_index, FlagOp::Toggle);
}

void WorldFlagStore::SetEventFlag(u32 bit_index) noexcept {
    UpdateBit(event_flags, bit_index, FlagOp::Set);
}

void WorldFlagStore::ClearEventFlag(u32 bit_index) noexcept {
    UpdateBit(event_flags, bit_index, FlagOp::Clear);
}

bool WorldFlagStore::TestEventFlag(u32 bit_index) const noexcept {
    return TestBit(event_flags, bit_index);
}

void WorldFlagStore::ToggleEventFlag(u8 bit_index) noexcept {
    UpdateBit(event_flags, bit_index, FlagOp::Toggle);
}

void WorldFlagStore::SetChestFlag(u32 bit_index) noexcept {
    UpdateBit(chest_flags, bit_index, FlagOp::Set);
}

bool WorldFlagStore::TestChestFlag(u32 bit_index) const noexcept {
    return TestBit(chest_flags, bit_index);
}

void WorldFlagStore::SetSearchSpotFlag(u32 bit_index) noexcept {
    UpdateBit(search_spot_flags, bit_index, FlagOp::Set);
}

bool WorldFlagStore::TestSearchSpotFlag(u32 bit_index) const noexcept {
    return TestBit(search_spot_flags, bit_index);
}

u8 FindWorldMapRegion(u32 area_id) noexcept {
    for (u8 i = 0u; i < kWorldMapRegionCount; ++i) {
        if (kWorldMapRegionAreaIds[i] == area_id) return i;
    }
    return static_cast<u8>(kWorldMapRegionCount);
}

Opt<WorldMapCampDest> FindWorldMapCampDestination(u32 area_id) noexcept {
    for (const auto& dest : kWorldMapCampDestinations) {
        if (dest.world_area_id == area_id) return dest;
    }
    return std::nullopt;
}

Opt<u16> FindWorldMapBattlefield(u32 area_id) noexcept {
    for (const auto& link : kWorldMapBattlefields) {
        if (link.world_area_id == area_id) return link.battlefield_area_id;
    }
    return std::nullopt;
}

const EncounterZoneSpec* FindEncounterZone(Span<const EncounterZoneSpec> zones, i32 cell_x, i32 cell_y) noexcept {
    const auto x = cell_x;
    const auto y = cell_y;
    for (const auto& zone : zones) {
        if (x >= zone.min_x && y >= zone.min_y && x <= zone.max_x && y <= zone.max_y) return &zone;
    }
    return nullptr;
}

u16 RollEncounterThreshold(u8 zone_rate, bool keep_armed, u16 current_threshold, bool encounters_disabled,
                           bool has_holy_mantle, bool has_bell_collar, sim_rules::DeterministicRng& rng) noexcept {
    // Exact 1:1 parity with Area_EncounterRollThreshold in area_encounter_check.c.
    if (encounters_disabled) return 0u;
    const usize base_idx =
        (static_cast<usize>(zone_rate) * 2u < kEncounterThresholdTableSize) ? (static_cast<usize>(zone_rate) * 2u) : 0u;
    u32 total = kEncounterStepThresholds[base_idx];
    if (total == 0u) return 0u;

    if (keep_armed && current_threshold != 0u) {
        const u16 base_u8 = static_cast<u16>(total & kByteMax);
        return current_threshold < base_u8 ? current_threshold : base_u8;
    }

    const usize cap_idx = (static_cast<usize>(zone_rate) * 2u + 1u < kEncounterThresholdTableSize)
                              ? (static_cast<usize>(zone_rate) * 2u + 1u)
                              : 0u;
    const u32 cap = kEncounterStepThresholds[cap_idx];
    u32 roll = static_cast<u32>(rng.NextRand()) & kEncounterRollMask;
    roll = std::min<u32>(cap, roll);
    total += roll;

    if (has_holy_mantle) {
        total = std::min(kByteMax, total * 2u);
    }
    if (has_bell_collar) {
        total = (total & kByteMax) >> 1u;
    }
    return static_cast<u16>(total & kByteMax);
}

bool EvaluateEncounterTrigger(u16 steps, u16 threshold, u8 field_counter, bool encounters_disabled,
                              u8 zone_rate) noexcept {
    if (encounters_disabled || zone_rate == 0u || threshold == 0u) return false;
    const u32 effective_steps = (field_counter < 4u) ? ((static_cast<u32>(steps) * 7u) / 10u) : static_cast<u32>(steps);
    return effective_steps >= static_cast<u32>(threshold);
}

void WorldNavigator::RearmEncounterThreshold(bool keep_armed, bool has_holy_mantle, bool has_bell_collar,
                                             sim_rules::DeterministicRng& rng) noexcept {
    const auto* zone = FindEncounterZone(m_zones, m_state.CellX(), m_state.CellY());
    const u8 rate = zone != nullptr ? zone->rate : 0u;
    m_state.encounter_threshold =
        RollEncounterThreshold(rate, keep_armed, m_state.encounter_threshold, m_state.encounters_disabled,
                               has_holy_mantle, has_bell_collar, rng);
}

void WorldNavigator::TurnCompass(i32 delta_steps_16) noexcept {
    const i32 next_dir = (static_cast<i32>(m_state.facing) + delta_steps_16) & 0x0F;
    m_state.facing = static_cast<u8>(next_dir);
    m_state.compass_heading = (next_dir * (kCompassCircle / kCompassDirections)) & kCompassMask;
}

void WorldNavigator::CycleWorldBanner() noexcept {
    m_state.world_banner_state = static_cast<u8>((m_state.world_banner_state + 1u) % kWorldBannerCount);
}

WorldStepResult WorldNavigator::StepWorld(i32 dx_cells, i32 dy_cells, u8 field_counter, bool confirm_trigger,
                                          bool has_holy_mantle, bool has_bell_collar, sim_rules::DeterministicRng& rng,
                                          PhaseStack* phases, bool defer_entry) {
    WorldStepResult out{};
    if (dx_cells != 0 || dy_cells != 0) {
        m_state.SetCell(m_state.CellX() + dx_cells, m_state.CellY() + dy_cells);
        m_state.facing = FacingFromDelta8(dx_cells, dy_cells, m_state.facing);
        m_state.compass_heading =
            (static_cast<i32>(m_state.facing) * (kCompassCircle / kWalkingDirections)) & kCompassMask;
        ++m_state.encounter_steps;
        out.moved = true;
    }

    const i32 cx = m_state.CellX();
    const i32 cy = m_state.CellY();

    for (const auto& lm : m_landmarks) {
        if (lm.x == cx && lm.y == cy) {
            out.standing_landmark = lm;
            break;
        }
    }

    for (const auto& trig : m_triggers) {
        if (cx >= trig.min_x && cx <= trig.max_x && cy >= trig.min_y && cy <= trig.max_y) {
            if (!trig.requires_confirm || confirm_trigger) {
                out.entered_trigger = trig;
                if (!defer_entry)
                    (void)EnterArea(trig.target_area_id, trig.dest_x, trig.dest_y, trig.dest_facing, nullptr, phases);
                return out;
            }
            break;
        }
    }

    const auto* zone = FindEncounterZone(m_zones, cx, cy);
    const u8 rate = zone != nullptr ? zone->rate : 0u;
    if (out.moved && m_state.encounter_threshold == 0u && rate > 0u) {
        m_state.encounter_threshold =
            RollEncounterThreshold(rate, false, 0u, m_state.encounters_disabled, has_holy_mantle, has_bell_collar, rng);
    }

    if (out.moved && EvaluateEncounterTrigger(m_state.encounter_steps, m_state.encounter_threshold, field_counter,
                                              m_state.encounters_disabled, rate)) {
        out.encounter_triggered = true;
        m_state.encounter_steps = 0u;
        m_state.encounter_threshold =
            RollEncounterThreshold(rate, false, 0u, m_state.encounters_disabled, has_holy_mantle, has_bell_collar, rng);
        if (const auto bf = FindWorldMapBattlefield(m_state.current_area_id)) {
            out.battlefield_area_id = *bf;
        } else {
            out.battlefield_area_id = m_state.current_area_id;
        }
        if (phases != nullptr) {
            (void)phases->Execute(PhaseTransitionRequest{
                .op = PhaseTransitionOp::Push,
                .target_phase = GamePhase::Battle,
                .context_id = out.battlefield_area_id,
            });
        }
    }
    return out;
}

bool WorldNavigator::BoardBoat(u32 route_id, bool black_ship) noexcept {
    if (!m_state.boat_unlocked) return false;
    for (const auto& route : m_boat_routes) {
        if (route.route_id != route_id) continue;
        if (route.requires_sea_charts && !m_state.has_sea_charts) return false;
        m_state.travel_mode = black_ship ? TravelMode::BlackShip : TravelMode::Boat;
        m_state.active_boat_route_id = route_id;
        m_state.voyage_steps_remaining = route.voyage_steps;
        m_state.facing = 0u;
        m_state.compass_heading = 0;
        m_state.encounter_steps = 0u;
        return true;
    }
    return false;
}

WorldStepResult WorldNavigator::StepBoatVoyage(bool has_holy_mantle, bool has_bell_collar,
                                               sim_rules::DeterministicRng& rng, PhaseStack* phases) {
    WorldStepResult out{};
    if (m_state.travel_mode != TravelMode::Boat && m_state.travel_mode != TravelMode::BlackShip) return out;

    const BoatRouteSpec* active = nullptr;
    for (const auto& route : m_boat_routes) {
        if (route.route_id == m_state.active_boat_route_id) {
            active = &route;
            break;
        }
    }
    if (active == nullptr) return out;

    // Advance along current compass heading on the ocean grid.
    const u8 dir16 = m_state.facing & 0x0Fu;
    m_state.SetCell(m_state.CellX() + kDesertDx[dir16], m_state.CellY() + kDesertDy[dir16]);
    ++m_state.encounter_steps;
    out.moved = true;

    if (active->ocean_encounter_rate > 0u) {
        if (m_state.encounter_threshold == 0u) {
            m_state.encounter_threshold =
                RollEncounterThreshold(active->ocean_encounter_rate, false, 0u, m_state.encounters_disabled,
                                       has_holy_mantle, has_bell_collar, rng);
        }
        if (EvaluateEncounterTrigger(m_state.encounter_steps, m_state.encounter_threshold, kVoyageFieldCounter,
                                     m_state.encounters_disabled, active->ocean_encounter_rate)) {
            out.encounter_triggered = true;
            m_state.encounter_steps = 0u;
            m_state.encounter_threshold =
                RollEncounterThreshold(active->ocean_encounter_rate, false, 0u, m_state.encounters_disabled,
                                       has_holy_mantle, has_bell_collar, rng);
            out.battlefield_area_id = m_state.current_area_id;
            if (phases != nullptr) {
                (void)phases->Execute(PhaseTransitionRequest{
                    .op = PhaseTransitionOp::Push,
                    .target_phase = GamePhase::Battle,
                    .context_id = out.battlefield_area_id,
                });
            }
            return out;
        }
    }

    if (m_state.voyage_steps_remaining > 0u) --m_state.voyage_steps_remaining;
    if (m_state.voyage_steps_remaining == 0u) {
        out.boat_arrived = true;
        (void)DisembarkBoat(phases);
    }
    return out;
}

bool WorldNavigator::DisembarkBoat(PhaseStack* phases) {
    if (m_state.travel_mode != TravelMode::Boat && m_state.travel_mode != TravelMode::BlackShip) return false;
    const BoatRouteSpec* active = nullptr;
    for (const auto& route : m_boat_routes) {
        if (route.route_id == m_state.active_boat_route_id) {
            active = &route;
            break;
        }
    }
    m_state.travel_mode = TravelMode::OnFoot;
    m_state.voyage_steps_remaining = 0u;
    if (active != nullptr) {
        return EnterArea(active->destination_area_id, active->dock_x, active->dock_y, active->arrival_facing, nullptr,
                         phases);
    }
    return true;
}

WorldStepResult WorldNavigator::StepDesert(u16 clock_advance, sim_rules::DeterministicRng& rng, PhaseStack* phases) {
    WorldStepResult out{};
    m_state.travel_mode = TravelMode::DesertCrossing;
    const u8 dir16 = m_state.facing & 0x0Fu;
    i32 nx = m_state.CellX() + kDesertDx[dir16];
    i32 ny = m_state.CellY() + kDesertDy[dir16];
    if (nx < kDesertMinX) nx = kDesertMaxX;
    if (nx > kDesertMaxX) nx = kDesertMinX;
    if (ny < kDesertMinY) ny = kDesertMaxY;
    if (ny > kDesertMaxY) ny = kDesertMinY;
    m_state.SetCell(nx, ny);
    m_state.compass_heading = (static_cast<i32>(dir16) * (kCompassCircle / kCompassDirections)) & kCompassMask;
    ++m_state.encounter_steps;
    out.moved = true;

    const u32 prev_clock = m_state.desert.clock;
    const u32 next_clock = prev_clock + clock_advance;
    if (prev_clock < kDesertDayTick && next_clock >= kDesertDayTick) {
        if (m_state.desert.water_reserve != 0u) {
            m_state.desert.water_reserve =
                static_cast<u8>(std::min<u32>(kByteMax, m_state.desert.water_reserve + kDesertWaterBonus));
        }
        m_state.desert.is_night = false;
    }
    if (next_clock >= kDesertDayLength) {
        if (m_state.desert.water_reserve != 0u) {
            m_state.desert.water_reserve =
                static_cast<u8>(std::min<u32>(kByteMax, m_state.desert.water_reserve + kDesertWaterBonus));
        }
        m_state.desert.clock = static_cast<u16>(next_clock % kDesertDayLength);
        ++m_state.desert.days;
        m_state.desert.is_night = true;
    } else {
        m_state.desert.clock = static_cast<u16>(next_clock);
        m_state.desert.is_night = m_state.desert.clock < kDesertDayTick;
    }

    const u8 drain = m_state.desert.is_night ? kDesertNightDrain : kDesertDayDrain;
    if (m_state.desert.water_reserve > drain) {
        m_state.desert.water_reserve = static_cast<u8>(m_state.desert.water_reserve - drain);
    } else {
        m_state.desert.water_reserve = 0u;
        ++m_state.desert.hp_drain_ticks;
        if (++m_state.desert.drain_counter >= kDesertDrainPerFatigue) {
            m_state.desert.drain_counter = 0u;
            ++m_state.desert.fatigue_hits;
        }
    }

    if (nx >= kDesertManmoMinX && nx <= kDesertManmoMaxX && ny <= kDesertManmoMaxY) {
        m_state.desert.manmo_triggered = true;
    }

    if (!m_state.encounters_disabled && m_state.encounter_threshold > 0u &&
        m_state.encounter_steps >= m_state.encounter_threshold) {
        out.encounter_triggered = true;
        out.battlefield_area_id = kDesertBattlefieldAreaId;
        m_state.encounter_steps = 0u;
        const i8 jitter = kReturnFacingJitters[static_cast<usize>(rng.Mask(3))];
        m_state.return_point.facing =
            static_cast<u8>((static_cast<i32>(m_state.facing) + jitter) & (kCompassDirections - 1));
        if (phases != nullptr) {
            (void)phases->Execute(PhaseTransitionRequest{
                .op = PhaseTransitionOp::Push,
                .target_phase = GamePhase::Battle,
                .context_id = kDesertBattlefieldAreaId,
            });
        }
    }
    return out;
}

CampTransitionResult WorldNavigator::EnterCamp(bool camp_locked, sim_rules::DeterministicRng& rng, PhaseStack* phases) {
    CampTransitionResult res{};
    if (camp_locked || m_state.return_point.pending) return res;

    const bool is_desert = m_state.current_area_id == kDesertAreaId;
    const auto map_dest = FindWorldMapCampDestination(m_state.current_area_id);
    if (!is_desert && !map_dest.has_value()) return res;

    m_state.return_point.pending = true;
    m_state.return_point.area_id = m_state.current_area_id;
    m_state.return_point.x_fixed = m_state.x_fixed;
    m_state.return_point.y_fixed = m_state.y_fixed;
    const i8 jitter = kReturnFacingJitters[static_cast<usize>(rng.Mask(3))];
    m_state.return_point.facing =
        static_cast<u8>((static_cast<i32>(m_state.facing) + jitter) & (kCompassDirections - 1));

    if (is_desert) {
        res.destination_area_id = m_state.desert.is_night ? kDesertCampNightAreaId : kDesertCampDayAreaId;
        res.spawn_x = kCampEntranceX;
        res.spawn_y = kCampEntranceY;
    } else {
        res.destination_area_id = map_dest->camp_area_id;
        res.spawn_x = map_dest->spawn_x;
        res.spawn_y = map_dest->spawn_y;
    }
    res.allowed = true;

    m_state.current_area_id = res.destination_area_id;
    m_state.SetCell(res.spawn_x, res.spawn_y);
    if (phases != nullptr) {
        (void)phases->Execute(PhaseTransitionRequest{
            .op = PhaseTransitionOp::Push,
            .target_phase = GamePhase::Camp,
            .context_id = res.destination_area_id,
        });
    }
    return res;
}

CampTransitionResult WorldNavigator::LeaveCamp(PhaseStack* phases) {
    CampTransitionResult res{};
    if (!m_state.return_point.pending) return res;

    m_state.return_point.pending = false;
    m_state.flags.ClearEventFlag(kCampRestEventFlag);
    m_state.current_area_id = m_state.return_point.area_id;
    m_state.x_fixed = m_state.return_point.x_fixed;
    m_state.y_fixed = m_state.return_point.y_fixed;
    m_state.facing = m_state.return_point.facing;

    res.allowed = true;
    res.destination_area_id = m_state.current_area_id;
    res.spawn_x = m_state.CellX();
    res.spawn_y = m_state.CellY();

    if (phases != nullptr && phases->Current() == GamePhase::Camp) {
        (void)phases->Execute(PhaseTransitionRequest{.op = PhaseTransitionOp::Pop});
    }
    return res;
}

bool WorldNavigator::EnterArea(u32 area_id, i32 dest_x, i32 dest_y, u8 dest_facing,
                               const data::PrototypeCatalog* catalog, PhaseStack* phases) {
    if (catalog != nullptr && !catalog->Areas().All().empty()) {
        const bool exists = std::ranges::any_of(catalog->Areas().All(), [area_id](const data::AreaPrototype& a) {
            return a.active && a.area_index == area_id;
        });
        if (!exists) return false;
    }
    m_state.current_area_id = area_id;
    m_state.SetCell(dest_x, dest_y);
    m_state.facing = dest_facing;
    m_state.encounter_steps = 0u;

    if (phases != nullptr) {
        const GamePhase target_phase =
            (FindWorldMapRegion(area_id) < kWorldMapRegionCount) ? GamePhase::WorldMap : GamePhase::Field;
        (void)phases->Execute(PhaseTransitionRequest{
            .op = PhaseTransitionOp::Replace,
            .target_phase = target_phase,
            .context_id = area_id,
        });
    }
    return true;
}

} // namespace bof3::sim_world
