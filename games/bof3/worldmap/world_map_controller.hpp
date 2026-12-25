#pragma once

// Disc-backed BOF3 World Map controller (world00..world04).
// Operates strictly on real FieldMap geometry/walkability/corner_heights and WorldMapContent
// regional overlays loaded from disc (zero synthetic sin*cos terrain slab).

#include <bof3/field/area_presenter.hpp>
#include <bof3/field/field_camera.hpp>
#include <bof3/overlays/shared/psx_prim_emitter.hpp>
#include <bof3/rules/events.hpp>
#include <bof3/rules/types.hpp>
#include <bof3/rules/world_map_controls.hpp>
#include <bof3/schema/content.hpp>
#include <bof3/schema/world_map_content.hpp>
#include <bof3/worldmap/region_registry.hpp>
#include <engine/sim/event_bus.hpp>
#include <openbof/contract.hpp>

#include <vector>

namespace bof3::core {
class GameRand;
}

namespace bof3::worldmap {

using namespace ::core;

enum class WorldMapAction : u8 {
    None = 0,
    EnterLocation = 1,
    EnterFishingSpot = 2,
    EnterFairyVillage = 3,
    EnterCamp = 4,
    EnterDesertCamp = 5,
    StartQuestionEncounter = 6,
    CrossOuterSea = 7,
    ToggleGuide = 8,
    CycleBanner = 9,
};

struct WorldLocationNode {
    u16 area_id = 0u;
    u8 region_index = 0u;
    Vec2 position{0.0f, 0.0f};
    Str label{};
    std::vector<u32> guide_messages{};
    u32 fishing_spot = 0u; // 0 = regular location, 1..17 = fishing spot index
    bool is_fairy_village = false;
    bool is_sea_port = false;
};

struct QuestionMarkEncounter {
    bool active = false;
    bool forced = false;
    Vec2 position{0.0f, 0.0f};
    u32 encounter_slot = 0u;
    f32 remaining_seconds = 0.0f;
};

struct WorldMapStepResult {
    WorldMapAction action = WorldMapAction::None;
    u16 target_area = 0u;
    u32 fishing_spot = 0u;
    u32 encounter_slot = 0u;
    bool desert_event_camp = false;
};

struct WorldMapInput {
    f32 move_x = 0.0f;
    f32 move_z = 0.0f;
    u32 pressed_mask = 0u;
    f32 encounter_rate_scale = 1.0f;
    bool camp_locked = false;
    bool desert_event_active = false;
};

struct WorldMapRenderStats {
    field::AreaPresentStats terrain_stats{};
    usize route_dot_sprites = 0u;
    usize pin_sprites = 0u;
    bool question_mark_drawn = false;
};

class WorldMapController {
public:
    static constexpr f32 kNodeEntryRadius = 1.75f;
    static constexpr f32 kQuestionWarnDistance = 12.0f;
    static constexpr f32 kQuestionTriggerDistance = 18.0f;
    static constexpr f32 kQuestionWindowSeconds = 4.0f;
    static constexpr u32 kMaxChapterIndex = 14u;

    WorldMapController() = default;

    // Enters a regional world map backed by its disc-loaded FieldMap and WorldMapContent.
    bool EnterRegion(u16 world_area_id, const FieldMap* field_map, const WorldMapContent* content,
                     u16 return_from_area = 0u, sim::EventBus* events = nullptr);
    void Leave() noexcept { m_active = false; }

    void RegisterFairyNode(u16 area_id, Vec2 position, Str label = "Fairy Village");
    void RegisterSeaPortNode(u16 destination_world_area, Vec2 position, Str label = "Outer Sea Crossing");

    [[nodiscard]] WorldMapStepResult Step(const WorldMapInput& input, f64 dt, bof3::core::GameRand* rng = nullptr,
                                          sim::EventBus* events = nullptr);

    // Renders the loaded disc FieldMap via AreaPresenter + PsxPrimEmitter plus nodes, paths,
    // leader/ship sprite, and pulsing "?" encounter icon. Zero synthetic sin*cos terrain.
    WorldMapRenderStats Render(field::AreaPresenter& presenter, overlays::PsxPrimEmitter& emitter,
                               const field::AreaPresentOptions& options = {}) const;

    void SetPosition(Vec2 pos) noexcept;
    void SetVehicle(WorldVehicle vehicle) noexcept { m_vehicle = vehicle; }
    void SetChapter(u32 chapter) noexcept { m_chapter = chapter; }

    // Samples height directly from the loaded FieldMap corner_heights (never sin*cos).
    [[nodiscard]] f32 SampleFieldHeight(Vec2 pos) const noexcept;
    [[nodiscard]] bool IsTilePassable(Vec2 pos, WorldVehicle vehicle) const noexcept;

    [[nodiscard]] bool IsActive() const noexcept { return m_active; }
    [[nodiscard]] u16 ActiveWorldArea() const noexcept { return m_world_area_id; }
    [[nodiscard]] u8 ActiveWorldFolder() const noexcept { return m_world_folder; }
    [[nodiscard]] u8 ActiveRegionIndex() const noexcept { return m_region_index; }
    [[nodiscard]] const FieldMap* ActiveFieldMap() const noexcept { return m_field_map; }
    [[nodiscard]] Vec3 LeaderPosition() const noexcept { return m_position; }
    [[nodiscard]] WorldVehicle Vehicle() const noexcept { return m_vehicle; }
    [[nodiscard]] bool GuideOpen() const noexcept { return m_guide_open; }
    [[nodiscard]] u32 BannerIndex() const noexcept { return m_banner_index; }
    [[nodiscard]] const QuestionMarkEncounter& ActiveQuestionMark() const noexcept { return m_question_mark; }
    [[nodiscard]] Span<const WorldLocationNode> Nodes() const noexcept { return m_nodes; }
    [[nodiscard]] const WorldLocationNode* NearestNode() const noexcept;
    [[nodiscard]] Opt<u32> ActiveGuideMessageFor(const WorldLocationNode& node) const noexcept;

    [[nodiscard]] static f32 VehicleSpeed(WorldVehicle vehicle) noexcept;

private:
    void PopulateNodesFromContent(const WorldMapContent* content);
    void PopulateNodesFromFieldPlacements();
    [[nodiscard]] Opt<WorldMapStepResult> AdvanceMovement(const WorldMapInput& input, f32 dt_f,
                                                          bof3::core::GameRand* rng);
    [[nodiscard]] WorldMapStepResult DispatchControl(WorldMapControls::Action action, const WorldLocationNode* nearest,
                                                     const WorldMapInput& input, sim::EventBus* events);

    const FieldMap* m_field_map = nullptr;
    const RegionalWorldSpec* m_spec = nullptr;
    WorldMapControls m_controls{};
    std::vector<WorldLocationNode> m_nodes{};

    bool m_active = false;
    bool m_guide_open = false;
    u16 m_world_area_id = 16u;
    u16 m_return_from_area = 0u;
    u8 m_world_folder = 0u;
    u8 m_region_index = 0u;
    u32 m_banner_index = 0u;
    u32 m_chapter = 0u;
    f32 m_step_accum = 0.0f;
    f32 m_pulse_phase = 0.0f;
    Vec3 m_position{8.0f, 0.0f, 8.0f};
    WorldVehicle m_vehicle = WorldVehicle::Walk;
    QuestionMarkEncounter m_question_mark{};
};

} // namespace bof3::worldmap
