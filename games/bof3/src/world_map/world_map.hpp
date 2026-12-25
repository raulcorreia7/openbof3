#pragma once

#include <bof3/events.hpp>
#include <bof3/schema/content.hpp>
#include <bof3/schema/world_map_content.hpp>
#include <bof3/types.hpp>
#include <bof3/world_map_controls.hpp>
#include <openbof/contract.hpp>

#include "menu/window_chrome.hpp"

#include <entt/signal/dispatcher.hpp>
#include <vector>

namespace bof3 {

using namespace core;

enum class TravelVehicle : u8 {
    Walk = 0,
    Ship,
    BlackShip,
    Air,
};

enum class WorldMapAction : u8 {
    None = 0,
    EnterLocation,
    EnterCamp,
    EnterFairyVillage,
    StartEncounter,
    ToggleGuide,
    CycleBanner,
};

struct WorldMapNode {
    u32 area_index = 0u;
    usize region_index = 0u;
    Vec2 position{0.0f};
    Str label{};
    bool fairy_village = false;
    bool water_port = false;
};

struct WorldMapRenderBatch {
    std::vector<openbof::MeshVertex> terrain_vertices{};
    std::vector<u32> terrain_indices{};
    std::vector<openbof::MeshVertex> water_vertices{};
    std::vector<u32> water_indices{};
    std::vector<openbof::SpriteDraw> sprites{};
    openbof::CameraView camera{};
    openbof::SceneEnvironment environment{};
};

struct WorldMapStepResult {
    WorldMapAction action = WorldMapAction::None;
    u32 target_area = 0u;
    u32 encounter_slot = 0u;
};

// 3D World Map with terrain/water meshes, route dots, location pins, Location Guide,
// Camp entry, Fairy Village entry, vehicle modes, and pulsing `!` encounter warnings.
class WorldMap {
public:
    static constexpr f32 kDefaultMapExtent = 48.0f;
    static constexpr f32 kGridStep = 2.0f;
    static constexpr f32 kPinEntryRadius = 1.6f;
    static constexpr f32 kEncounterWarnDistance = 14.0f;
    static constexpr f32 kEncounterTriggerDistance = 20.0f;

    void Enter(u32 from_area, const WorldMapContent& content, entt::dispatcher* bus = nullptr);
    void Leave() noexcept { m_active = false; }

    [[nodiscard]] bool IsActive() const noexcept { return m_active; }
    [[nodiscard]] Vec3 LeaderPosition() const noexcept { return m_pos; }
    [[nodiscard]] TravelVehicle Vehicle() const noexcept { return m_vehicle; }
    [[nodiscard]] bool EncounterWarning() const noexcept { return m_encounter_warn; }
    [[nodiscard]] bool GuideOpen() const noexcept { return m_guide_open; }
    [[nodiscard]] u32 BannerIndex() const noexcept { return m_banner_index; }
    [[nodiscard]] u32 ActiveRegion() const noexcept { return m_region_index; }
    [[nodiscard]] Span<const WorldMapNode> Nodes() const noexcept { return m_nodes; }

    void SetPosition(Vec2 pos) noexcept;
    void SetVehicle(TravelVehicle vehicle) noexcept { m_vehicle = vehicle; }
    void SetRegionAreas(std::vector<u32> areas) { m_region_areas = std::move(areas); }
    void RegisterFairyNode(u32 area_index, Vec2 pos, Str label = "Fairy Village");

    [[nodiscard]] WorldMapStepResult Tick(f64 dt, f32 move_x, f32 move_z, u32 pressed, f32 encounter_rate_scale,
                                          entt::dispatcher* bus = nullptr);
    void BuildRenderBatch(WorldMapRenderBatch& batch, ChromeDrawBuffer& hud, WindowSkin skin,
                          const ViewportCanvas& canvas, u64 leader_tex = 0u, u64 pin_tex = 0u) const;

    [[nodiscard]] static f32 VehicleSpeed(TravelVehicle vehicle) noexcept;
    [[nodiscard]] static bool IsPassable(Vec2 pos, TravelVehicle vehicle) noexcept;

private:
    void SyncFromContent(const WorldMapContent& content);
    static void BuildTerrainMesh(WorldMapRenderBatch& batch);
    void BuildWaterMesh(WorldMapRenderBatch& batch) const;
    [[nodiscard]] const WorldMapNode* NearestNode() const noexcept;
    [[nodiscard]] Opt<WorldMapStepResult> StepMovement(f32 dt_f, f32 move_x, f32 move_z, f32 encounter_rate_scale,
                                                       entt::dispatcher* bus);
    [[nodiscard]] WorldMapStepResult HandleAction(WorldMapControls::Action act, const WorldMapNode* near_node,
                                                  entt::dispatcher* bus);

    static constexpr Vec3 kDefaultWorldMapPos{16.0f, 0.25f, 16.0f};

    bool m_active = false;
    bool m_guide_open = false;
    bool m_encounter_warn = false;
    u32 m_from_area = 0u;
    u32 m_region_index = 0u;
    u32 m_banner_index = 0u;
    f32 m_pulse_phase = 0.0f;
    f32 m_step_accum = 0.0f;
    Vec3 m_pos = kDefaultWorldMapPos;
    TravelVehicle m_vehicle = TravelVehicle::Walk;
    WorldMapControls m_controls{};
    std::vector<u32> m_region_areas{};
    std::vector<WorldMapNode> m_nodes{};
    u64 m_camera_epoch = 1u;
};

} // namespace bof3
