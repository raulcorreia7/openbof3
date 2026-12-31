#include <bof3/sim/world/world_navigation.hpp>

#include <algorithm>

namespace bof3::sim_world {
namespace {

constexpr std::array<i8, 4u> kReturnFacingJitters{{-1, 0, 1, 0}};
constexpr std::array<i32, 16u> kDesertDx{{0, 1, 1, 1, 1, 1, 1, 1, 0, -1, -1, -1, -1, -1, -1, -1}};
constexpr std::array<i32, 16u> kDesertDy{{-1, -1, -1, -1, 0, 1, 1, 1, 1, 1, 1, 1, 0, -1, -1, -1}};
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

void SetBit(std::span<u8> bytes, u32 bit_index) noexcept {
    const u32 masked = bit_index & 0xFFu;
    const usize idx = static_cast<usize>(masked >> 3u);
    if (idx < bytes.size()) bytes[idx] |= static_cast<u8>(1u << (masked & 7u));
}

void ClearBit(std::span<u8> bytes, u32 bit_index) noexcept {
    const u32 masked = bit_index & 0xFFu;
    const usize idx = static_cast<usize>(masked >> 3u);
    if (idx < bytes.size()) bytes[idx] &= static_cast<u8>(~(1u << (masked & 7u)));
}

[[nodiscard]] bool TestBit(Span<const u8> bytes, u32 bit_index) noexcept {
    const u32 masked = bit_index & 0xFFu;
    const usize idx = static_cast<usize>(masked >> 3u);
    if (idx >= bytes.size()) return false;
    return ((static_cast<u32>(bytes[idx]) >> (masked & 7u)) & 1u) != 0u;
}

void ToggleBit(std::span<u8> bytes, u8 bit_index) noexcept {
    const usize idx = static_cast<usize>(bit_index >> 3u);
    if (idx < bytes.size()) bytes[idx] ^= static_cast<u8>(1u << (bit_index & 7u));
}

[[nodiscard]] u8 FacingFromDelta8(i32 dx, i32 dy, u8 fallback) noexcept {
    if (dx == 0 && dy == 0) return fallback;
    if (dx == 0 && dy < 0) return 1u; // UP
    if (dx > 0 && dy < 0) return 2u;  // UP_RIGHT
    if (dx > 0 && dy == 0) return 3u; // RIGHT
    if (dx > 0 && dy > 0) return 4u;  // DOWN_RIGHT
    if (dx == 0 && dy > 0) return 5u; // DOWN
    if (dx < 0 && dy > 0) return 6u;  // DOWN_LEFT
    if (dx < 0 && dy == 0) return 7u; // LEFT
    return 0u;                        // UP_LEFT
}

} // namespace

void WorldFlagStore::SetScenarioFlag(u8 scenario_id, u32 bit_index) noexcept {
    if (scenario_id < scenario_flags.size()) SetBit(scenario_flags[scenario_id], bit_index);
}

void WorldFlagStore::ClearScenarioFlag(u8 scenario_id, u32 bit_index) noexcept {
    if (scenario_id < scenario_flags.size()) ClearBit(scenario_flags[scenario_id], bit_index);
}

bool WorldFlagStore::TestScenarioFlag(u8 scenario_id, u32 bit_index) const noexcept {
    if (scenario_id >= scenario_flags.size()) return false;
    return TestBit(scenario_flags[scenario_id], bit_index);
}

void WorldFlagStore::ToggleScenarioFlag(u8 scenario_id, u8 bit_index) noexcept {
    if (scenario_id < scenario_flags.size()) ToggleBit(scenario_flags[scenario_id], bit_index);
}

void WorldFlagStore::SetEventFlag(u32 bit_index) noexcept {
    SetBit(event_flags, bit_index);
}

void WorldFlagStore::ClearEventFlag(u32 bit_index) noexcept {
    ClearBit(event_flags, bit_index);
}

bool WorldFlagStore::TestEventFlag(u32 bit_index) const noexcept {
    return TestBit(event_flags, bit_index);
}

void WorldFlagStore::ToggleEventFlag(u8 bit_index) noexcept {
    ToggleBit(event_flags, bit_index);
}

void WorldFlagStore::SetChestFlag(u32 bit_index) noexcept {
    SetBit(chest_flags, bit_index);
}

bool WorldFlagStore::TestChestFlag(u32 bit_index) const noexcept {
    return TestBit(chest_flags, bit_index);
}

void WorldFlagStore::SetSearchSpotFlag(u32 bit_index) noexcept {
    SetBit(search_spot_flags, bit_index);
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
    const u32 x = static_cast<u32>(cell_x) & 0xFFu;
    const u32 y = static_cast<u32>(cell_y) & 0xFFu;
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
        const u16 base_u8 = static_cast<u16>(total & 0xFFu);
        return current_threshold < base_u8 ? current_threshold : base_u8;
    }

    const usize cap_idx = (static_cast<usize>(zone_rate) * 2u + 1u < kEncounterThresholdTableSize)
                              ? (static_cast<usize>(zone_rate) * 2u + 1u)
                              : 0u;
    const u32 cap = kEncounterStepThresholds[cap_idx];
    u32 roll = static_cast<u32>(rng.NextRand()) & 0x1Fu;
    if (cap < roll) roll = cap;
    total += roll;

    if (has_holy_mantle) {
        total = (total >= 128u) ? 255u : (total * 2u);
    }
    if (has_bell_collar) {
        total = (total & 0xFFu) >> 1u;
    }
    return static_cast<u16>(total & 0xFFu);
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
    m_state.compass_heading = (next_dir * (kCompassCircle / 16)) & kCompassMask;
}

void WorldNavigator::CycleWorldBanner() noexcept {
    m_state.world_banner_state = static_cast<u8>((m_state.world_banner_state + 1u) % kWorldBannerCount);
}

WorldStepResult WorldNavigator::StepWorld(i32 dx_cells, i32 dy_cells, u8 field_counter, bool confirm_trigger,
                                          bool has_holy_mantle, bool has_bell_collar, sim_rules::DeterministicRng& rng,
                                          PhaseStack* phases) {
    WorldStepResult out{};
    if (dx_cells != 0 || dy_cells != 0) {
        m_state.SetCell(m_state.CellX() + dx_cells, m_state.CellY() + dy_cells);
        m_state.facing = FacingFromDelta8(dx_cells, dy_cells, m_state.facing);
        m_state.compass_heading = (static_cast<i32>(m_state.facing) * (kCompassCircle / 8)) & kCompassMask;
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
        if (EvaluateEncounterTrigger(m_state.encounter_steps, m_state.encounter_threshold, 4u,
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
    m_state.compass_heading = (static_cast<i32>(dir16) * (kCompassCircle / 16)) & kCompassMask;
    ++m_state.encounter_steps;
    out.moved = true;

    const u32 prev_clock = m_state.desert.clock;
    const u32 next_clock = prev_clock + clock_advance;
    if (prev_clock < kDesertDayTick && next_clock >= kDesertDayTick) {
        if (m_state.desert.water_reserve != 0u) {
            m_state.desert.water_reserve =
                static_cast<u8>(std::min<u32>(255u, m_state.desert.water_reserve + kDesertWaterBonus));
        }
        m_state.desert.is_night = false;
    }
    if (next_clock >= kDesertDayLength) {
        if (m_state.desert.water_reserve != 0u) {
            m_state.desert.water_reserve =
                static_cast<u8>(std::min<u32>(255u, m_state.desert.water_reserve + kDesertWaterBonus));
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
        m_state.return_point.facing = static_cast<u8>((static_cast<i32>(m_state.facing) + jitter) & 0x0F);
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
    m_state.return_point.facing = static_cast<u8>((static_cast<i32>(m_state.facing) + jitter) & 0x0F);

    if (is_desert) {
        res.destination_area_id = m_state.desert.is_night ? kDesertCampNightAreaId : kDesertCampDayAreaId;
        res.spawn_x = 0x13;
        res.spawn_y = 0x16;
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
