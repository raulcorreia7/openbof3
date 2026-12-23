#include "world_map/world_map.hpp"

#include <algorithm>
#include <cmath>
#include <format>

namespace bof3 {
namespace {

constexpr f32 kCoastBorder = 4.0f;
constexpr usize kRouteDotsPerEdge = 5u;

[[nodiscard]] f32 SampleTerrainHeight(f32 x, f32 z) noexcept {
    const f32 edge_dist = std::min({x, z, WorldMap::kDefaultMapExtent - x, WorldMap::kDefaultMapExtent - z});
    if (edge_dist < kCoastBorder) return -0.6f;
    return 0.25f + 0.35f * std::sin(x * 0.14f) * std::cos(z * 0.12f);
}

void PushQuad(std::vector<EngineVertex>& verts, std::vector<u32>& indices, EngineVec3 p0, EngineVec3 p1, EngineVec3 p2,
              EngineVec3 p3, EngineColor color) {
    const u32 base = static_cast<u32>(verts.size());
    constexpr EngineVec3 kUp{0.0f, 1.0f, 0.0f};
    verts.push_back({p0, {0.0f, 0.0f}, color, kUp});
    verts.push_back({p1, {1.0f, 0.0f}, color, kUp});
    verts.push_back({p2, {1.0f, 1.0f}, color, kUp});
    verts.push_back({p3, {0.0f, 1.0f}, color, kUp});
    indices.push_back(base + 0u);
    indices.push_back(base + 1u);
    indices.push_back(base + 2u);
    indices.push_back(base + 0u);
    indices.push_back(base + 2u);
    indices.push_back(base + 3u);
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
        return 6.5f;
    case TravelVehicle::Ship:
        return 10.0f;
    case TravelVehicle::BlackShip:
        return 13.0f;
    case TravelVehicle::Air:
        return 17.0f;
    }
    return 6.5f;
}

bool WorldMap::IsPassable(Vec2 pos, TravelVehicle vehicle) noexcept {
    if (pos.x < 0.0f || pos.y < 0.0f || pos.x > kDefaultMapExtent || pos.y > kDefaultMapExtent) return false;
    if (vehicle == TravelVehicle::Air || vehicle == TravelVehicle::BlackShip) return true;
    const f32 h = SampleTerrainHeight(pos.x, pos.y);
    if (vehicle == TravelVehicle::Ship) return h <= 0.15f;
    return h >= 0.0f;
}

void WorldMap::SyncFromContent(const WorldMapContent& content) {
    m_nodes.clear();
    m_region_areas.clear();
    for (usize r = 0u; r < content.regions.size(); ++r) {
        const auto& region = content.regions[r];
        m_region_areas.push_back(static_cast<u32>(region.area));
        for (usize l = 0u; l < region.landmarks.size(); ++l) {
            const auto& lm = region.landmarks[l];
            m_nodes.push_back({static_cast<u32>(lm.area), r, lm.position, std::format("Area {}", lm.area), false, false});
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
        m_pos = {m_nodes.front().position.x, SampleTerrainHeight(m_nodes.front().position.x, m_nodes.front().position.y),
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
    f32 best_d = 1.0e9f;
    for (const auto& node : m_nodes) {
        const f32 d = Dist2D({m_pos.x, m_pos.z}, node.position);
        if (d <= kPinEntryRadius && d < best_d) {
            best = &node;
            best_d = d;
        }
    }
    return best;
}

WorldMapStepResult WorldMap::Tick(f64 dt, f32 move_x, f32 move_z, u32 pressed, f32 encounter_rate_scale,
                                  entt::dispatcher* bus) {
    if (!m_active) return {};
    m_pulse_phase += static_cast<f32>(dt) * 6.0f;

    const f32 len_sq = move_x * move_x + move_z * move_z;
    if (len_sq > 0.0001f) {
        const f32 inv = 1.0f / std::sqrt(len_sq);
        const f32 dist = VehicleSpeed(m_vehicle) * static_cast<f32>(dt);
        const Vec2 next{m_pos.x + move_x * inv * dist, m_pos.z + move_z * inv * dist};
        if (IsPassable(next, m_vehicle)) {
            SetPosition(next);
            const f32 rate = std::max(0.0f, encounter_rate_scale);
            if (rate > 0.0f && m_vehicle != TravelVehicle::Air) {
                m_step_accum += dist * rate;
                m_encounter_warn = (m_step_accum >= kEncounterWarnDistance);
                if (m_step_accum >= kEncounterTriggerDistance) {
                    m_step_accum = 0.0f;
                    m_encounter_warn = false;
                    const u32 slot = m_region_index;
                    if (bus != nullptr) {
                        bus->trigger(BattleStarted{m_from_area, slot, false, false, false});
                    }
                    return {WorldMapAction::StartEncounter, m_from_area, slot};
                }
            }
        }
    }

    const WorldMapNode* near_node = NearestNode();
    const bool camp_btn = (pressed & ENGINE_INPUT_MENU) != 0u;
    const bool guide_btn = (pressed & ENGINE_INPUT_AUX_NORTH) != 0u;
    const bool banner_btn = (pressed & ENGINE_INPUT_NEXT) != 0u;
    const bool enter_btn = (pressed & ENGINE_INPUT_CONFIRM) != 0u;

    const auto act = m_controls.choose({true, enter_btn, banner_btn, camp_btn, guide_btn, near_node != nullptr,
                                        false, false, !m_nodes.empty()});
    switch (act) {
    case WorldMapControls::Action::Spot:
        if (near_node != nullptr) {
            if (near_node->fairy_village) {
                return {WorldMapAction::EnterFairyVillage, near_node->area_index, 0u};
            }
            if (bus != nullptr) {
                bus->trigger(PortalEntered{near_node->area_index, {0.0f, 0.0f}, false});
            }
            return {WorldMapAction::EnterLocation, near_node->area_index, 0u};
        }
        break;
    case WorldMapControls::Action::Camp:
        if (m_controls.camp({false, false, false, false}) != WorldMapControls::Camp::Blocked) {
            if (bus != nullptr) {
                bus->trigger(CampEntered{m_from_area});
            }
            return {WorldMapAction::EnterCamp, m_from_area, 0u};
        }
        break;
    case WorldMapControls::Action::Guide:
        m_guide_open = !m_guide_open;
        return {WorldMapAction::ToggleGuide, 0u, 0u};
    case WorldMapControls::Action::Banner:
        m_banner_index = m_controls.NextBanner(m_banner_index);
        return {WorldMapAction::CycleBanner, m_banner_index, 0u};
    default:
        break;
    }
    return {};
}

void WorldMap::BuildTerrainMesh(WorldMapRenderBatch& batch) const {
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
            const EngineColor col = h00 < 0.0f ? EngineColor{0.68f, 0.62f, 0.42f, 1.0f}
                                               : EngineColor{0.24f, 0.56f, 0.24f, 1.0f};
            PushQuad(batch.terrain_vertices, batch.terrain_indices, {x0, h00, z0}, {x1, h10, z0}, {x1, h11, z1},
                     {x0, h01, z1}, col);
        }
    }
}

void WorldMap::BuildWaterMesh(WorldMapRenderBatch& batch) const {
    batch.water_vertices.clear();
    batch.water_indices.clear();
    const f32 wave = 0.04f * std::sin(m_pulse_phase * 0.5f);
    PushQuad(batch.water_vertices, batch.water_indices, {-8.0f, wave, -8.0f}, {kDefaultMapExtent + 8.0f, wave, -8.0f},
             {kDefaultMapExtent + 8.0f, wave, kDefaultMapExtent + 8.0f}, {-8.0f, wave, kDefaultMapExtent + 8.0f},
             {0.12f, 0.34f, 0.68f, 0.88f});
}

void WorldMap::BuildRenderBatch(WorldMapRenderBatch& batch, ChromeDrawBuffer& hud, WindowSkin skin,
                                const ViewportCanvas& canvas, u64 leader_tex, u64 pin_tex) const {
    BuildTerrainMesh(batch);
    BuildWaterMesh(batch);
    batch.sprites.clear();

    batch.environment = {
        {0.42f, 0.62f, 0.88f, 1.0f},
        {0.62f, 0.68f, 0.78f, 1.0f},
        {-0.4f, -0.8f, 0.35f},
        {1.0f, 0.96f, 0.88f, 1.0f},
        0u,
        0.0f,
        0.5f,
        ENGINE_TONEMAP_ORIGINAL,
        false, // outdoors
        0u,
        false,
    };
    batch.camera = {
        {m_pos.x, m_pos.y, m_pos.z},
        {-0.58f, 0.0f, 0.785f},
        {0.0f, 0.0f, 0.0f, 1.0f},
        m_vehicle == TravelVehicle::Air ? 18.0f : 13.0f,
        1.5f,
        0.1f,
        240.0f,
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
            batch.sprites.push_back({{x, SampleTerrainHeight(x, z) + 0.15f, z},
                                     {0.25f, 0.25f},
                                     {0.5f, 0.5f},
                                     {0.0f, 0.0f},
                                     {1.0f, 1.0f},
                                     {0.96f, 0.90f, 0.55f, 0.9f},
                                     pin_tex,
                                     0u,
                                     2u,
                                     ENGINE_BLEND_ALPHA,
                                     true,
                                     false,
                                     true,
                                     false,
                                     false});
        }
    }

    // Location pins
    for (const auto& node : m_nodes) {
        const EngineColor tint = node.fairy_village ? EngineColor{0.95f, 0.55f, 0.98f, 1.0f}
                                                    : EngineColor{1.0f, 0.85f, 0.25f, 1.0f};
        batch.sprites.push_back({{node.position.x, SampleTerrainHeight(node.position.x, node.position.y) + 0.6f,
                                  node.position.y},
                                 {0.7f, 1.0f},
                                 {0.5f, 1.0f},
                                 {0.0f, 0.0f},
                                 {1.0f, 1.0f},
                                 tint,
                                 pin_tex,
                                 0u,
                                 3u,
                                 ENGINE_BLEND_ALPHA,
                                 true,
                                 false,
                                 true,
                                 false,
                                 false});
    }

    // Leader billboard
    const f32 lift = m_vehicle == TravelVehicle::Air ? 1.4f : 0.0f;
    batch.sprites.push_back({{m_pos.x, m_pos.y + lift, m_pos.z},
                             {0.95f, 1.45f},
                             {0.5f, 1.0f},
                             {0.0f, 0.0f},
                             {1.0f, 1.0f},
                             {1.0f, 1.0f, 1.0f, 1.0f},
                             leader_tex,
                             0u,
                             4u,
                             ENGINE_BLEND_ALPHA,
                             true,
                             false,
                             true,
                             false,
                             false});

    // Pulsing `!` encounter warning above leader
    if (m_encounter_warn) {
        const f32 pulse = 0.7f + 0.3f * std::sin(m_pulse_phase * 2.0f);
        batch.sprites.push_back({{m_pos.x, m_pos.y + lift + 1.9f, m_pos.z},
                                 {0.5f * pulse, 0.7f * pulse},
                                 {0.5f, 0.5f},
                                 {0.0f, 0.0f},
                                 {1.0f, 1.0f},
                                 {1.0f, 0.25f, 0.20f, 1.0f},
                                 pin_tex,
                                 0u,
                                 5u,
                                 ENGINE_BLEND_ALPHA,
                                 true,
                                 false,
                                 false,
                                 false,
                                 true});
    }

    const SkinPalette pal = LookupSkinPalette(skin);
    if (const WorldMapNode* near_node = NearestNode()) {
        DrawChromeWindow(hud, skin, canvas, {76.0f, 10.0f, 168.0f, 20.0f}, 24u);
        DrawChromeText(hud, canvas, 86.0f, 15.0f, 9.0f, near_node->label, pal.accent, 26u);
    }
    if (m_guide_open) {
        DrawChromeWindow(hud, skin, canvas, {24.0f, 38.0f, 150.0f, 148.0f}, 25u);
        DrawChromeText(hud, canvas, 34.0f, 44.0f, 9.0f, "Location Guide", pal.accent, 26u);
        for (usize i = 0u; i < m_nodes.size() && i < 8u; ++i) {
            DrawChromeText(hud, canvas, 34.0f, 60.0f + static_cast<f32>(i) * 14.0f, 9.0f, m_nodes[i].label, pal.text,
                           26u);
        }
    }
}

} // namespace bof3
