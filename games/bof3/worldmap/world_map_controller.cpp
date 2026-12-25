#include <bof3/worldmap/world_map_controller.hpp>

// clang-format off
#include <bof3/core/game_rand.hpp>
// clang-format on

#include <algorithm>
#include <cmath>
#include <format>

namespace bof3::worldmap {
namespace {

constexpr f32 kWalkSpeed = 6.5f;
constexpr f32 kShipSpeed = 10.0f;
constexpr f32 kBlackShipSpeed = 13.0f;
constexpr f32 kAirSpeed = 17.0f;
constexpr f32 kMoveEpsilonSq = 0.0001f;
constexpr f32 kPulseSpeed = 6.0f;
constexpr f32 kDefaultMapBound = 32.0f;
constexpr f32 kQuadAverageScale = 0.25f;
constexpr usize kCornerLastIndex = 3u;
constexpr f32 kShipWaterHeightMax = 0.05f;
constexpr f32 kClampInset = 0.01f;
constexpr usize kRouteDotsPerEdge = 4u;
constexpr i32 kRouteDotOtZ = 140;
constexpr i32 kPinOtZ = 120;
constexpr i32 kLeaderOtZ = 110;
constexpr i32 kQuestionOtZ = 95;
constexpr u32 kSpriteLayerPins = 3u;
constexpr u32 kSpriteLayerLeader = 4u;
constexpr u32 kSpriteLayerQuestion = 5u;
constexpr f32 kRouteDotSize = 0.25f;
constexpr f32 kRouteDotLift = 0.15f;
constexpr f32 kPinLift = 0.5f;
constexpr f32 kPinWidth = 0.65f;
constexpr f32 kPinHeight = 0.95f;
constexpr f32 kLeaderWidth = 0.90f;
constexpr f32 kLeaderHeight = 1.40f;
constexpr f32 kQuestionSize = 0.85f;
constexpr f32 kQuestionLift = 1.85f;
constexpr f32 kPulseBase = 0.85f;
constexpr f32 kPulseAmp = 0.15f;
constexpr f32 kAirLift = 1.40f;
constexpr u32 kDefaultEncounterModulo = 4u;

constexpr u8 kRouteDotR = 0xF0u;
constexpr u8 kRouteDotG = 0xE0u;
constexpr u8 kRouteDotB = 0x88u;
constexpr u8 kLocPinR = 0xFFu;
constexpr u8 kLocPinG = 0xD8u;
constexpr u8 kLocPinB = 0x40u;
constexpr u8 kFairyPinR = 0xF0u;
constexpr u8 kFairyPinG = 0x88u;
constexpr u8 kFairyPinB = 0xFAu;
constexpr u8 kFishPinR = 0x40u;
constexpr u8 kFishPinG = 0xD8u;
constexpr u8 kFishPinB = 0xFFu;
constexpr u8 kSeaPinR = 0x60u;
constexpr u8 kSeaPinG = 0x98u;
constexpr u8 kSeaPinB = 0xFFu;
constexpr u8 kQuestionR = 0xFFu;
constexpr u8 kQuestionG = 0x40u;
constexpr u8 kQuestionB = 0x35u;

[[nodiscard]] f32 Dist2D(Vec2 a, Vec2 b) noexcept {
    const f32 dx = a.x - b.x;
    const f32 dy = a.y - b.y;
    return std::sqrt(dx * dx + dy * dy);
}

} // namespace

f32 WorldMapController::VehicleSpeed(WorldVehicle vehicle) noexcept {
    switch (vehicle) {
    case WorldVehicle::Walk:
        return kWalkSpeed;
    case WorldVehicle::Ship:
        return kShipSpeed;
    case WorldVehicle::BlackShip:
        return kBlackShipSpeed;
    case WorldVehicle::Air:
        return kAirSpeed;
    }
    return kWalkSpeed;
}

f32 WorldMapController::SampleFieldHeight(Vec2 pos) const noexcept {
    if (m_field_map == nullptr || m_field_map->width == 0u || m_field_map->height == 0u ||
        m_field_map->corner_heights.empty()) {
        return 0.0f;
    }
    const u32 tx = std::min(m_field_map->width - 1u, static_cast<u32>(std::max(0.0f, std::floor(pos.x))));
    const u32 tz = std::min(m_field_map->height - 1u, static_cast<u32>(std::max(0.0f, std::floor(pos.y))));
    const usize idx = static_cast<usize>(tz) * m_field_map->width + tx;
    if (idx >= m_field_map->corner_heights.size()) return 0.0f;
    const auto& c = m_field_map->corner_heights[idx];
    return kQuadAverageScale * (c[0] + c[1] + c[2] + c[kCornerLastIndex]);
}

namespace {

[[nodiscard]] bool WithinWorldBounds(const FieldMap* map, Vec2 pos) noexcept {
    const f32 max_x = (map != nullptr && map->width > 0u) ? static_cast<f32>(map->width) : kDefaultMapBound;
    const f32 max_z = (map != nullptr && map->height > 0u) ? static_cast<f32>(map->height) : kDefaultMapBound;
    return pos.x >= 0.0f && pos.y >= 0.0f && pos.x < max_x && pos.y < max_z;
}

[[nodiscard]] WorldMapStepResult DispatchEnterNode(const WorldLocationNode* nearest, sim::EventBus* events) {
    if (nearest == nullptr) return {};
    if (nearest->is_fairy_village) return {WorldMapAction::EnterFairyVillage, nearest->area_id, 0u, 0u, false};
    if (nearest->fishing_spot > 0u) {
        return {WorldMapAction::EnterFishingSpot, nearest->area_id, nearest->fishing_spot, 0u, false};
    }
    if (nearest->is_sea_port) return {WorldMapAction::CrossOuterSea, nearest->area_id, 0u, 0u, false};
    if (events != nullptr) events->Emit<PortalEntered>(nearest->area_id, Vec2{0.0f, 0.0f}, false);
    return {WorldMapAction::EnterLocation, nearest->area_id, 0u, 0u, false};
}

} // namespace

bool WorldMapController::IsTilePassable(Vec2 pos, WorldVehicle vehicle) const noexcept {
    if (!WithinWorldBounds(m_field_map, pos)) return false;
    if (vehicle == WorldVehicle::Air) return true;
    if (m_field_map == nullptr || m_field_map->width == 0u || m_field_map->height == 0u ||
        m_field_map->cell_flags.empty()) {
        return true;
    }
    const u32 tx = std::min(m_field_map->width - 1u, static_cast<u32>(std::floor(pos.x)));
    const u32 tz = std::min(m_field_map->height - 1u, static_cast<u32>(std::floor(pos.y)));
    const usize idx = static_cast<usize>(tz) * m_field_map->width + tx;
    if (idx >= m_field_map->cell_flags.size()) return true;
    const bool blocked = HasFlag(m_field_map->cell_flags[idx], CellFlags::Blocked);
    if (vehicle == WorldVehicle::Ship || vehicle == WorldVehicle::BlackShip) {
        return (m_spec != nullptr && m_spec->is_sea_crossing) || !blocked ||
               SampleFieldHeight(pos) <= kShipWaterHeightMax;
    }
    return !blocked;
}

void WorldMapController::SetPosition(Vec2 pos) noexcept {
    const f32 max_x = (m_field_map != nullptr && m_field_map->width > 0u)
                          ? static_cast<f32>(m_field_map->width) - kClampInset
                          : kDefaultMapBound;
    const f32 max_z = (m_field_map != nullptr && m_field_map->height > 0u)
                          ? static_cast<f32>(m_field_map->height) - kClampInset
                          : kDefaultMapBound;
    m_position.x = std::clamp(pos.x, 0.0f, std::max(0.0f, max_x));
    m_position.z = std::clamp(pos.y, 0.0f, std::max(0.0f, max_z));
    m_position.y = SampleFieldHeight({m_position.x, m_position.z});
}

void WorldMapController::PopulateNodesFromContent(const WorldMapContent* content) {
    if (content == nullptr) return;
    for (usize r = 0u; r < content->regions.size(); ++r) {
        const auto& region = content->regions[r];
        if (static_cast<u16>(region.area) != m_world_area_id) continue;
        m_region_index = static_cast<u8>(r);
        for (const auto& lm : region.landmarks) {
            WorldLocationNode node{};
            node.area_id = static_cast<u16>(lm.area);
            node.region_index = static_cast<u8>(r);
            node.position = lm.position;
            node.guide_messages = lm.guide;
            node.fishing_spot = static_cast<u32>(lm.spot);
            node.label = lm.spot > 0u ? std::format("Fishing Spot {}", lm.spot) : std::format("Area {:03}", lm.area);
            m_nodes.push_back(std::move(node));
        }
        break;
    }
}

void WorldMapController::PopulateNodesFromFieldPlacements() {
    if (m_field_map == nullptr) return;
    for (const auto& placement : m_field_map->placements) {
        if (placement.kind != PlacementKind::Warp && placement.kind != PlacementKind::Entrance) continue;
        const u16 dest_area = static_cast<u16>(placement.value);
        bool updated = false;
        for (auto& node : m_nodes) {
            if (node.area_id == dest_area && node.position.x == 0.0f && node.position.y == 0.0f) {
                node.position = placement.position;
                updated = true;
                break;
            }
        }
        if (!updated && dest_area != 0u) {
            WorldLocationNode node{};
            node.area_id = dest_area;
            node.region_index = m_region_index;
            node.position = placement.position;
            node.is_sea_port = (m_spec != nullptr && m_spec->is_sea_crossing);
            node.label = std::format("Area {:03}", dest_area);
            m_nodes.push_back(std::move(node));
        }
    }
}

bool WorldMapController::EnterRegion(u16 world_area_id, const FieldMap* field_map, const WorldMapContent* content,
                                     u16 return_from_area, sim::EventBus* events) {
    m_spec = FindRegionalWorldByArea(world_area_id);
    if (m_spec == nullptr) return false;

    m_field_map = field_map;
    m_world_area_id = world_area_id;
    m_world_folder = m_spec->world_index;
    m_region_index = m_spec->region_index;
    m_return_from_area = return_from_area;
    m_vehicle = m_spec->default_vehicle;
    m_active = true;
    m_guide_open = false;
    m_step_accum = 0.0f;
    m_pulse_phase = 0.0f;
    m_question_mark = {};
    m_nodes.clear();

    PopulateNodesFromContent(content);
    PopulateNodesFromFieldPlacements();

    Vec2 spawn = m_spec->default_spawn;
    if (return_from_area != 0u) {
        for (const auto& node : m_nodes) {
            if (node.area_id == return_from_area && (node.position.x > 0.0f || node.position.y > 0.0f)) {
                spawn = node.position;
                break;
            }
        }
    } else if (!m_nodes.empty() && (m_nodes.front().position.x > 0.0f || m_nodes.front().position.y > 0.0f)) {
        spawn = m_nodes.front().position;
    }
    SetPosition(spawn);

    if (events != nullptr) {
        events->Emit<WorldMapEntered>(world_area_id);
    }
    return true;
}

void WorldMapController::RegisterFairyNode(u16 area_id, Vec2 position, Str label) {
    WorldLocationNode node{};
    node.area_id = area_id;
    node.region_index = m_region_index;
    node.position = position;
    node.label = std::move(label);
    node.is_fairy_village = true;
    m_nodes.push_back(std::move(node));
}

void WorldMapController::RegisterSeaPortNode(u16 destination_world_area, Vec2 position, Str label) {
    WorldLocationNode node{};
    node.area_id = destination_world_area;
    node.region_index = m_region_index;
    node.position = position;
    node.label = std::move(label);
    node.is_sea_port = true;
    m_nodes.push_back(std::move(node));
}

const WorldLocationNode* WorldMapController::NearestNode() const noexcept {
    const WorldLocationNode* best = nullptr;
    f32 best_dist = kNodeEntryRadius;
    const Vec2 leader{m_position.x, m_position.z};
    for (const auto& node : m_nodes) {
        const f32 d = Dist2D(leader, node.position);
        if (d <= best_dist) {
            best = &node;
            best_dist = d;
        }
    }
    return best;
}

Opt<u32> WorldMapController::ActiveGuideMessageFor(const WorldLocationNode& node) const noexcept {
    if (node.guide_messages.empty()) return std::nullopt;
    const usize idx = std::min<usize>(m_chapter, node.guide_messages.size() - 1u);
    return node.guide_messages[idx];
}

Opt<WorldMapStepResult> WorldMapController::AdvanceMovement(const WorldMapInput& input, f32 dt_f,
                                                            bof3::core::GameRand* rng) {
    if (m_question_mark.active) {
        m_question_mark.remaining_seconds -= dt_f;
        if (m_question_mark.remaining_seconds <= 0.0f) {
            m_question_mark.active = false;
        }
    }

    const f32 len_sq = input.move_x * input.move_x + input.move_z * input.move_z;
    if (len_sq <= kMoveEpsilonSq) return std::nullopt;

    const f32 inv_len = 1.0f / std::sqrt(len_sq);
    const f32 dist = VehicleSpeed(m_vehicle) * dt_f;
    const Vec2 next{m_position.x + input.move_x * inv_len * dist, m_position.z + input.move_z * inv_len * dist};
    if (!IsTilePassable(next, m_vehicle)) return std::nullopt;

    SetPosition(next);

    const f32 rate = std::max(0.0f, input.encounter_rate_scale);
    if (rate <= 0.0f || m_vehicle == WorldVehicle::Air) return std::nullopt;

    m_step_accum += dist * rate;
    if (m_step_accum >= kQuestionWarnDistance && !m_question_mark.active) {
        u32 slot = m_region_index;
        if (m_field_map != nullptr) {
            if (const auto* zone = m_field_map->Zone({m_position.x, m_position.z}); zone != nullptr) {
                slot = zone->room;
            }
        }
        if (rng != nullptr) {
            slot = (slot + rng->Range(0u, kDefaultEncounterModulo - 1u)) % kDefaultEncounterModulo;
        }
        m_question_mark = QuestionMarkEncounter{
            .active = true,
            .forced = false,
            .position = {m_position.x, m_position.z},
            .encounter_slot = slot,
            .remaining_seconds = kQuestionWindowSeconds,
        };
    }

    if (m_step_accum >= kQuestionTriggerDistance) {
        m_step_accum = 0.0f;
        const u32 slot = m_question_mark.active ? m_question_mark.encounter_slot : m_region_index;
        m_question_mark.active = false;
        m_question_mark.forced = true;
        return WorldMapStepResult{
            .action = WorldMapAction::StartQuestionEncounter,
            .target_area = m_world_area_id,
            .fishing_spot = 0u,
            .encounter_slot = slot,
            .desert_event_camp = false,
        };
    }
    return std::nullopt;
}

namespace {

[[nodiscard]] WorldMapStepResult DispatchCampControl(const WorldMapControls& controls, const RegionalWorldSpec* spec,
                                                     WorldVehicle vehicle, u16 world_area_id,
                                                     const WorldMapInput& input, sim::EventBus* events) {
    const bool is_desert = (spec != nullptr && spec->is_desert);
    const bool locked = input.camp_locked || (spec != nullptr && !spec->allows_camp);
    const auto camp_kind = controls.camp(WorldMapControls::Camping{
        .locked = locked,
        .unavailable_form = (vehicle == WorldVehicle::Ship || vehicle == WorldVehicle::BlackShip),
        .desert = is_desert,
        .event = input.desert_event_active,
    });
    if (camp_kind == WorldMapControls::Camp::Blocked) return {};
    if (events != nullptr) events->Emit<CampEntered>(world_area_id);
    const bool desert_camp =
        camp_kind == WorldMapControls::Camp::Desert || camp_kind == WorldMapControls::Camp::DesertEvent;
    return {desert_camp ? WorldMapAction::EnterDesertCamp : WorldMapAction::EnterCamp, world_area_id, 0u, 0u,
            camp_kind == WorldMapControls::Camp::DesertEvent};
}

} // namespace

WorldMapStepResult WorldMapController::DispatchControl(WorldMapControls::Action action,
                                                       const WorldLocationNode* nearest, const WorldMapInput& input,
                                                       sim::EventBus* events) {
    switch (action) {
    case WorldMapControls::Action::Spot:
    case WorldMapControls::Action::Enter:
        if (m_question_mark.active && (input.pressed_mask & openbof::kInputConfirm) != 0u) {
            const u32 slot = m_question_mark.encounter_slot;
            m_question_mark.active = false;
            m_step_accum = 0.0f;
            if (events != nullptr) events->Emit<BattleStarted>(m_world_area_id, slot, false, false, false);
            return {WorldMapAction::StartQuestionEncounter, m_world_area_id, 0u, slot, false};
        }
        return DispatchEnterNode(nearest, events);
    case WorldMapControls::Action::Camp:
        return DispatchCampControl(m_controls, m_spec, m_vehicle, m_world_area_id, input, events);
    case WorldMapControls::Action::Guide:
        m_guide_open = !m_guide_open;
        return {WorldMapAction::ToggleGuide, m_world_area_id, 0u, 0u, false};
    case WorldMapControls::Action::Banner:
        m_banner_index = m_controls.NextBanner(m_banner_index);
        return {WorldMapAction::CycleBanner, static_cast<u16>(m_banner_index), 0u, 0u, false};
    case WorldMapControls::Action::None:
        break;
    }
    return {};
}

WorldMapStepResult WorldMapController::Step(const WorldMapInput& input, f64 dt, bof3::core::GameRand* rng,
                                            sim::EventBus* events) {
    if (!m_active) return {};
    const auto dt_f = static_cast<f32>(dt);
    m_pulse_phase += dt_f * kPulseSpeed;

    if (const auto enc = AdvanceMovement(input, dt_f, rng); enc.has_value()) {
        if (events != nullptr) {
            events->Emit<BattleStarted>(m_world_area_id, enc->encounter_slot, false, false, false);
        }
        return *enc;
    }

    const WorldLocationNode* nearest = NearestNode();
    const bool at_spot = nearest != nullptr || m_question_mark.active;
    const auto action = m_controls.choose(WorldMapControls::Input{
        .on_map = true,
        .enter = (input.pressed_mask & openbof::kInputConfirm) != 0u,
        .banner = (input.pressed_mask & openbof::kInputNext) != 0u,
        .camp = (input.pressed_mask & openbof::kInputMenu) != 0u,
        .guide = (input.pressed_mask & openbof::kInputAuxNorth) != 0u,
        .at_spot = at_spot,
        .at_exit = nearest != nullptr,
        .crossing = (nearest != nullptr && nearest->is_sea_port),
        .has_guide = !m_nodes.empty(),
    });
    return DispatchControl(action, nearest, input, events);
}

WorldMapRenderStats WorldMapController::Render(field::AreaPresenter& presenter, overlays::PsxPrimEmitter& emitter,
                                               const field::AreaPresentOptions& options) const {
    WorldMapRenderStats stats{};
    field::FieldCamera camera{};
    camera.SnapCut(m_position);

    if (m_field_map != nullptr) {
        stats.terrain_stats = presenter.Present(*m_field_map, camera, emitter, options);
    } else {
        emitter.BeginFrame();
    }

    // Route dots connecting sequential regional nodes along real FieldMap elevation.
    for (usize i = 0u; i + 1u < m_nodes.size(); ++i) {
        const Vec2 a = m_nodes[i].position;
        const Vec2 b = m_nodes[i + 1u].position;
        for (usize step = 1u; step <= kRouteDotsPerEdge; ++step) {
            const f32 t = static_cast<f32>(step) / static_cast<f32>(kRouteDotsPerEdge + 1u);
            const Vec2 p{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t};
            const f32 y = SampleFieldHeight(p) + kRouteDotLift;
            emitter.EmitSprt({p.x, y, p.y}, {kRouteDotSize, kRouteDotSize}, {0.0f, 0.0f}, {1.0f, 1.0f},
                             options.atlas_texture_id, kRouteDotOtZ, kSpriteLayerPins, kRouteDotR, kRouteDotG,
                             kRouteDotB);
            ++stats.route_dot_sprites;
        }
    }

    // Location, fishing spot, sea port, and Fairy Village pins.
    for (const auto& node : m_nodes) {
        const f32 y = SampleFieldHeight(node.position) + kPinLift;
        u8 r = kLocPinR;
        u8 g = kLocPinG;
        u8 b = kLocPinB;
        if (node.is_fairy_village) {
            r = kFairyPinR;
            g = kFairyPinG;
            b = kFairyPinB;
        } else if (node.fishing_spot > 0u) {
            r = kFishPinR;
            g = kFishPinG;
            b = kFishPinB;
        } else if (node.is_sea_port) {
            r = kSeaPinR;
            g = kSeaPinG;
            b = kSeaPinB;
        }
        emitter.EmitSprt({node.position.x, y, node.position.y}, {kPinWidth, kPinHeight}, {0.0f, 0.0f}, {1.0f, 1.0f},
                         options.atlas_texture_id, kPinOtZ, kSpriteLayerPins, r, g, b);
        ++stats.pin_sprites;
    }

    // Leader / Ship / Black Ship / Air sprite.
    const f32 lift = (m_vehicle == WorldVehicle::Air) ? kAirLift : 0.0f;
    emitter.EmitSprt({m_position.x, m_position.y + lift, m_position.z}, {kLeaderWidth, kLeaderHeight}, {0.0f, 0.0f},
                     {1.0f, 1.0f}, options.atlas_texture_id, kLeaderOtZ, kSpriteLayerLeader);

    // Pulsing "?" random encounter indicator.
    if (m_question_mark.active) {
        const f32 pulse = kPulseBase + kPulseAmp * std::sin(m_pulse_phase);
        emitter.EmitSprt({m_position.x, m_position.y + kQuestionLift, m_position.z},
                         {kQuestionSize * pulse, kQuestionSize * pulse}, {0.0f, 0.0f}, {1.0f, 1.0f},
                         options.atlas_texture_id, kQuestionOtZ, kSpriteLayerQuestion, kQuestionR, kQuestionG,
                         kQuestionB);
        stats.question_mark_drawn = true;
    }

    return stats;
}

} // namespace bof3::worldmap
