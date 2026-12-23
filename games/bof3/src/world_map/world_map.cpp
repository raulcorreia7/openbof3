#include "world_map/world_map.hpp"

#include <algorithm>
#include <cmath>
#include <format>

namespace bof3 {
namespace {

constexpr f32 kCoastBorder = 4.0f;
constexpr usize kRouteDotsPerEdge = 5u;
constexpr f32 kCoastFloorY = -0.6f;
constexpr f32 kLandBaseY = 0.25f;
constexpr f32 kLandAmpY = 0.35f;
constexpr f32 kLandFreqX = 0.14f;
constexpr f32 kLandFreqZ = 0.12f;
constexpr u32 kQuadLastVertexOffset = 3u;
constexpr f32 kWalkSpeed = 6.5f;
constexpr f32 kShipSpeed = 10.0f;
constexpr f32 kBlackShipSpeed = 13.0f;
constexpr f32 kAirSpeed = 17.0f;
constexpr f32 kShipMaxHeight = 0.15f;
constexpr f32 kNoNearestDistance = 1.0e9f;
constexpr f32 kPulseSpeed = 6.0f;
constexpr f32 kMoveEpsilonSq = 0.0001f;
constexpr openbof::ColorRGBA kCoastColor{0.68f, 0.62f, 0.42f, 1.0f};
constexpr openbof::ColorRGBA kLandColor{0.24f, 0.56f, 0.24f, 1.0f};
constexpr f32 kWaterWaveAmp = 0.04f;
constexpr f32 kWaterMargin = 8.0f;
constexpr openbof::ColorRGBA kWaterColor{0.12f, 0.34f, 0.68f, 0.88f};
constexpr openbof::ColorRGBA kEnvSky{0.42f, 0.62f, 0.88f, 1.0f};
constexpr openbof::ColorRGBA kEnvAmbient{0.62f, 0.68f, 0.78f, 1.0f};
constexpr openbof::Float3 kEnvSunDir{-0.4f, -0.8f, 0.35f};
constexpr openbof::ColorRGBA kEnvSunColor{1.0f, 0.96f, 0.88f, 1.0f};
constexpr openbof::Float3 kCameraEuler{-0.58f, 0.0f, 0.785f};
constexpr f32 kCameraDistAir = 18.0f;
constexpr f32 kCameraDistGround = 13.0f;
constexpr f32 kCameraFovOrOrtho = 1.5f;
constexpr f32 kCameraNear = 0.1f;
constexpr f32 kCameraFar = 240.0f;
constexpr f32 kRouteDotLift = 0.15f;
constexpr openbof::Float2 kRouteDotSize{0.25f, 0.25f};
constexpr openbof::ColorRGBA kRouteDotColor{0.96f, 0.90f, 0.55f, 0.9f};
constexpr openbof::ColorRGBA kFairyPinTint{0.95f, 0.55f, 0.98f, 1.0f};
constexpr openbof::ColorRGBA kLocationPinTint{1.0f, 0.85f, 0.25f, 1.0f};
constexpr f32 kPinLift = 0.6f;
constexpr openbof::Float2 kPinSize{0.7f, 1.0f};
constexpr u32 kPinLayer = 3u;
constexpr f32 kAirLift = 1.4f;
constexpr openbof::Float2 kLeaderSpriteSize{0.95f, 1.45f};
constexpr u32 kLeaderLayer = 4u;
constexpr f32 kWarnPulseBase = 0.7f;
constexpr f32 kWarnPulseAmp = 0.3f;
constexpr f32 kWarnLiftOffset = 1.9f;
constexpr f32 kWarnBaseHeight = 0.7f;
constexpr openbof::ColorRGBA kWarnColor{1.0f, 0.25f, 0.20f, 1.0f};
constexpr u32 kWarnLayer = 5u;
constexpr ChromeRect kNodeWindowRect{76.0f, 10.0f, 168.0f, 20.0f};
constexpr u32 kNodeWindowLayer = 24u;
constexpr f32 kNodeTextX = 86.0f;
constexpr f32 kNodeTextY = 15.0f;
constexpr f32 kHudFontSize = 9.0f;
constexpr u32 kHudTextLayer = 26u;
constexpr ChromeRect kGuideWindowRect{24.0f, 38.0f, 150.0f, 148.0f};
constexpr u32 kGuideWindowLayer = 25u;
constexpr f32 kGuideTextX = 34.0f;
constexpr f32 kGuideTitleY = 44.0f;
constexpr f32 kGuideListStartY = 60.0f;
constexpr f32 kGuideRowStepY = 14.0f;
constexpr usize kMaxGuideRows = 8u;

[[nodiscard]] f32 SampleTerrainHeight(f32 x, f32 z) noexcept {
    const f32 edge_dist = std::min({x, z, WorldMap::kDefaultMapExtent - x, WorldMap::kDefaultMapExtent - z});
    if (edge_dist < kCoastBorder) return kCoastFloorY;
    return kLandBaseY + kLandAmpY * std::sin(x * kLandFreqX) * std::cos(z * kLandFreqZ);
}

void PushQuad(std::vector<openbof::MeshVertex>& verts, std::vector<u32>& indices, openbof::Float3 p0,
              openbof::Float3 p1, openbof::Float3 p2, openbof::Float3 p3, openbof::ColorRGBA color) {
    const u32 base = static_cast<u32>(verts.size());
    constexpr openbof::Float3 kUp{0.0f, 1.0f, 0.0f};
    verts.push_back({p0, {0.0f, 0.0f}, color, kUp});
    verts.push_back({p1, {1.0f, 0.0f}, color, kUp});
    verts.push_back({p2, {1.0f, 1.0f}, color, kUp});
    verts.push_back({p3, {0.0f, 1.0f}, color, kUp});
    indices.push_back(base + 0u);
    indices.push_back(base + 1u);
    indices.push_back(base + 2u);
    indices.push_back(base + 0u);
    indices.push_back(base + 2u);
    indices.push_back(base + kQuadLastVertexOffset);
}

[[nodiscard]] f32 Dist2D(Vec2 a, Vec2 b) noexcept {
    const f32 dx = a.x - b.x;
    const f32 dy = a.y - b.y;
    return std::sqrt(dx * dx + dy * dy);
}

} // namespace

f32 WorldMap::VehicleSpeed(TravelVehicle vehicle) noexcept {
    switch (vehicle) {
    case TravelVehicle::Walk:
        return kWalkSpeed;
    case TravelVehicle::Ship:
        return kShipSpeed;
    case TravelVehicle::BlackShip:
        return kBlackShipSpeed;
    case TravelVehicle::Air:
        return kAirSpeed;
    }
    return kWalkSpeed;
}

bool WorldMap::IsPassable(Vec2 pos, TravelVehicle vehicle) noexcept {
    if (pos.x < 0.0f || pos.y < 0.0f || pos.x > kDefaultMapExtent || pos.y > kDefaultMapExtent) return false;
    if (vehicle == TravelVehicle::Air || vehicle == TravelVehicle::BlackShip) return true;
    const f32 h = SampleTerrainHeight(pos.x, pos.y);
    if (vehicle == TravelVehicle::Ship) return h <= kShipMaxHeight;
    return h >= 0.0f;
}

void WorldMap::SyncFromContent(const WorldMapContent& content) {
    m_nodes.clear();
    m_region_areas.clear();
    for (usize r = 0u; r < content.regions.size(); ++r) {
        const auto& region = content.regions[r];
        m_region_areas.push_back(static_cast<u32>(region.area));
        for (const auto& lm : region.landmarks) {
            m_nodes.push_back(
                {static_cast<u32>(lm.area), r, lm.position, std::format("Area {}", lm.area), false, false});
        }
    }
}

void WorldMap::RegisterFairyNode(u32 area_index, Vec2 pos, Str label) {
    m_nodes.push_back({area_index, m_region_index, pos, std::move(label), true, false});
}

void WorldMap::Enter(u32 from_area, const WorldMapContent& content, entt::dispatcher* bus) {
    m_active = true;
    m_from_area = from_area;
    m_guide_open = false;
    m_encounter_warn = false;
    m_step_accum = 0.0f;
    ++m_camera_epoch;
    SyncFromContent(content);
    if (!m_region_areas.empty()) {
        const usize hit = m_controls.region(m_region_areas, from_area);
        m_region_index = hit < m_region_areas.size() ? static_cast<u32>(hit) : 0u;
    }
    if (!m_nodes.empty()) {
        m_pos = {m_nodes.front().position.x,
                 SampleTerrainHeight(m_nodes.front().position.x, m_nodes.front().position.y),
                 m_nodes.front().position.y};
    }
    if (bus != nullptr) {
        bus->trigger(WorldMapEntered{from_area});
    }
}

void WorldMap::SetPosition(Vec2 pos) noexcept {
    m_pos.x = std::clamp(pos.x, 0.0f, kDefaultMapExtent);
    m_pos.z = std::clamp(pos.y, 0.0f, kDefaultMapExtent);
    m_pos.y = std::max(0.0f, SampleTerrainHeight(m_pos.x, m_pos.z));
}

const WorldMapNode* WorldMap::NearestNode() const noexcept {
    const WorldMapNode* best = nullptr;
    f32 best_d = kNoNearestDistance;
    for (const auto& node : m_nodes) {
        const f32 d = Dist2D({m_pos.x, m_pos.z}, node.position);
        if (d <= kPinEntryRadius && d < best_d) {
            best = &node;
            best_d = d;
        }
    }
    return best;
}

Opt<WorldMapStepResult> WorldMap::StepMovement(f32 dt_f, f32 move_x, f32 move_z, f32 encounter_rate_scale,
                                               entt::dispatcher* bus) {
    const f32 len_sq = move_x * move_x + move_z * move_z;
    if (len_sq <= kMoveEpsilonSq) return std::nullopt;
    const f32 inv = 1.0f / std::sqrt(len_sq);
    const f32 dist = VehicleSpeed(m_vehicle) * dt_f;
    const Vec2 next{m_pos.x + move_x * inv * dist, m_pos.z + move_z * inv * dist};
    if (!IsPassable(next, m_vehicle)) return std::nullopt;
    SetPosition(next);
    const f32 rate = std::max(0.0f, encounter_rate_scale);
    if (rate <= 0.0f || m_vehicle == TravelVehicle::Air) return std::nullopt;
    m_step_accum += dist * rate;
    m_encounter_warn = (m_step_accum >= kEncounterWarnDistance);
    if (m_step_accum < kEncounterTriggerDistance) return std::nullopt;
    m_step_accum = 0.0f;
    m_encounter_warn = false;
    const u32 slot = m_region_index;
    if (bus != nullptr) bus->trigger(BattleStarted{m_from_area, slot, false, false, false});
    return WorldMapStepResult{WorldMapAction::StartEncounter, m_from_area, slot};
}

WorldMapStepResult WorldMap::HandleAction(WorldMapControls::Action act, const WorldMapNode* near_node,
                                          entt::dispatcher* bus) {
    switch (act) {
    case WorldMapControls::Action::Spot:
        if (near_node == nullptr) return {};
        if (near_node->fairy_village) return {WorldMapAction::EnterFairyVillage, near_node->area_index, 0u};
        if (bus != nullptr) bus->trigger(PortalEntered{near_node->area_index, {0.0f, 0.0f}, false});
        return {WorldMapAction::EnterLocation, near_node->area_index, 0u};
    case WorldMapControls::Action::Camp:
        if (m_controls.camp({false, false, false, false}) == WorldMapControls::Camp::Blocked) return {};
        if (bus != nullptr) bus->trigger(CampEntered{m_from_area});
        return {WorldMapAction::EnterCamp, m_from_area, 0u};
    case WorldMapControls::Action::Guide:
        m_guide_open = !m_guide_open;
        return {WorldMapAction::ToggleGuide, 0u, 0u};
    case WorldMapControls::Action::Banner:
        m_banner_index = m_controls.NextBanner(m_banner_index);
        return {WorldMapAction::CycleBanner, m_banner_index, 0u};
    default:
        return {};
    }
}

WorldMapStepResult WorldMap::Tick(f64 dt, f32 move_x, f32 move_z, u32 pressed, f32 encounter_rate_scale,
                                  entt::dispatcher* bus) {
    if (!m_active) return {};
    const auto dt_f = static_cast<f32>(dt);
    m_pulse_phase += dt_f * kPulseSpeed;
    if (const auto enc = StepMovement(dt_f, move_x, move_z, encounter_rate_scale, bus)) return *enc;

    const WorldMapNode* near_node = NearestNode();
    const auto act =
        m_controls.choose({true, (pressed & openbof::kInputConfirm) != 0u, (pressed & openbof::kInputNext) != 0u,
                           (pressed & openbof::kInputMenu) != 0u, (pressed & openbof::kInputAuxNorth) != 0u,
                           near_node != nullptr, false, false, !m_nodes.empty()});
    return HandleAction(act, near_node, bus);
}

void WorldMap::BuildTerrainMesh(WorldMapRenderBatch& batch) {
    batch.terrain_vertices.clear();
    batch.terrain_indices.clear();
    const u32 cells = static_cast<u32>(kDefaultMapExtent / kGridStep);
    for (u32 z = 0u; z < cells; ++z) {
        for (u32 x = 0u; x < cells; ++x) {
            const f32 x0 = static_cast<f32>(x) * kGridStep;
            const f32 z0 = static_cast<f32>(z) * kGridStep;
            const f32 x1 = x0 + kGridStep;
            const f32 z1 = z0 + kGridStep;
            const f32 h00 = SampleTerrainHeight(x0, z0);
            const f32 h10 = SampleTerrainHeight(x1, z0);
            const f32 h11 = SampleTerrainHeight(x1, z1);
            const f32 h01 = SampleTerrainHeight(x0, z1);
            const openbof::ColorRGBA col = h00 < 0.0f ? kCoastColor : kLandColor;
            PushQuad(batch.terrain_vertices, batch.terrain_indices, {x0, h00, z0}, {x1, h10, z0}, {x1, h11, z1},
                     {x0, h01, z1}, col);
        }
    }
}

void WorldMap::BuildWaterMesh(WorldMapRenderBatch& batch) const {
    batch.water_vertices.clear();
    batch.water_indices.clear();
    const f32 wave = kWaterWaveAmp * std::sin(m_pulse_phase * 0.5f);
    PushQuad(batch.water_vertices, batch.water_indices, {-kWaterMargin, wave, -kWaterMargin},
             {kDefaultMapExtent + kWaterMargin, wave, -kWaterMargin},
             {kDefaultMapExtent + kWaterMargin, wave, kDefaultMapExtent + kWaterMargin},
             {-kWaterMargin, wave, kDefaultMapExtent + kWaterMargin}, kWaterColor);
}

void WorldMap::BuildRenderBatch(WorldMapRenderBatch& batch, ChromeDrawBuffer& hud, WindowSkin skin,
                                const ViewportCanvas& canvas, u64 leader_tex, u64 pin_tex) const {
    BuildTerrainMesh(batch);
    BuildWaterMesh(batch);
    batch.sprites.clear();

    batch.environment = {
        kEnvSky, kEnvAmbient, kEnvSunDir, kEnvSunColor, 0u, 0.0f, 0.5f, openbof::kTonemapOriginal, false, 0u, false,
    };
    batch.camera = {
        {m_pos.x, m_pos.y, m_pos.z},
        kCameraEuler,
        {0.0f, 0.0f, 0.0f, 1.0f},
        m_vehicle == TravelVehicle::Air ? kCameraDistAir : kCameraDistGround,
        kCameraFovOrOrtho,
        kCameraNear,
        kCameraFar,
        m_camera_epoch,
        true,
    };

    // Route dots between sequential landmarks
    for (usize i = 0u; i + 1u < m_nodes.size(); ++i) {
        const Vec2 a = m_nodes[i].position;
        const Vec2 b = m_nodes[i + 1u].position;
        for (usize d = 1u; d <= kRouteDotsPerEdge; ++d) {
            const f32 t = static_cast<f32>(d) / static_cast<f32>(kRouteDotsPerEdge + 1u);
            const f32 x = a.x + (b.x - a.x) * t;
            const f32 z = a.y + (b.y - a.y) * t;
            batch.sprites.push_back({{x, SampleTerrainHeight(x, z) + kRouteDotLift, z},
                                     kRouteDotSize,
                                     {0.5f, 0.5f},
                                     {0.0f, 0.0f},
                                     {1.0f, 1.0f},
                                     kRouteDotColor,
                                     pin_tex,
                                     0u,
                                     2u,
                                     openbof::kBlendAlpha,
                                     true,
                                     false,
                                     true,
                                     false,
                                     false});
        }
    }

    // Location pins
    for (const auto& node : m_nodes) {
        const openbof::ColorRGBA tint = node.fairy_village ? kFairyPinTint : kLocationPinTint;
        batch.sprites.push_back(
            {{node.position.x, SampleTerrainHeight(node.position.x, node.position.y) + kPinLift, node.position.y},
             kPinSize,
             {0.5f, 1.0f},
             {0.0f, 0.0f},
             {1.0f, 1.0f},
             tint,
             pin_tex,
             0u,
             kPinLayer,
             openbof::kBlendAlpha,
             true,
             false,
             true,
             false,
             false});
    }

    // Leader billboard
    const f32 lift = m_vehicle == TravelVehicle::Air ? kAirLift : 0.0f;
    batch.sprites.push_back({{m_pos.x, m_pos.y + lift, m_pos.z},
                             kLeaderSpriteSize,
                             {0.5f, 1.0f},
                             {0.0f, 0.0f},
                             {1.0f, 1.0f},
                             {1.0f, 1.0f, 1.0f, 1.0f},
                             leader_tex,
                             0u,
                             kLeaderLayer,
                             openbof::kBlendAlpha,
                             true,
                             false,
                             true,
                             false,
                             false});

    // Pulsing `!` encounter warning above leader
    if (m_encounter_warn) {
        const f32 pulse = kWarnPulseBase + kWarnPulseAmp * std::sin(m_pulse_phase * 2.0f);
        batch.sprites.push_back({{m_pos.x, m_pos.y + lift + kWarnLiftOffset, m_pos.z},
                                 {0.5f * pulse, kWarnBaseHeight * pulse},
                                 {0.5f, 0.5f},
                                 {0.0f, 0.0f},
                                 {1.0f, 1.0f},
                                 kWarnColor,
                                 pin_tex,
                                 0u,
                                 kWarnLayer,
                                 openbof::kBlendAlpha,
                                 true,
                                 false,
                                 false,
                                 false,
                                 true});
    }

    const SkinPalette pal = LookupSkinPalette(skin);
    if (const WorldMapNode* near_node = NearestNode()) {
        DrawChromeWindow(hud, skin, canvas, kNodeWindowRect, kNodeWindowLayer);
        DrawChromeText(hud, canvas, kNodeTextX, kNodeTextY, kHudFontSize, near_node->label, pal.accent, kHudTextLayer);
    }
    if (m_guide_open) {
        DrawChromeWindow(hud, skin, canvas, kGuideWindowRect, kGuideWindowLayer);
        DrawChromeText(hud, canvas, kGuideTextX, kGuideTitleY, kHudFontSize, "Location Guide", pal.accent,
                       kHudTextLayer);
        for (usize i = 0u; i < m_nodes.size() && i < kMaxGuideRows; ++i) {
            DrawChromeText(hud, canvas, kGuideTextX, kGuideListStartY + static_cast<f32>(i) * kGuideRowStepY,
                           kHudFontSize, m_nodes[i].label, pal.text, kHudTextLayer);
        }
    }
}

} // namespace bof3
