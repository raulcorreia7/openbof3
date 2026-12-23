#pragma once

#include <bof3/components.hpp>
#include <bof3/events.hpp>
#include <bof3/systems/inventory.hpp>
#include <bof3/systems/party.hpp>
#include <bof3/types.hpp>
#include <openbof/contract.hpp>

#include "menu/window_chrome.hpp"

#include <entt/entity/registry.hpp>
#include <entt/signal/dispatcher.hpp>
#include <vector>

namespace bof3 {

using namespace core;

enum class CampAction : u8 {
    None = 0,
    Rested,
    Talked,
    OpenSkillNotes,
    OpenDiary,
    ExitCamp,
};

enum class CampStationKind : u8 {
    Companion = 0,
    Bed,
    SkillDesk,
    DiaryPedestal,
    ExitDoor,
};

inline constexpr f32 kDefaultStationRadius = 1.1f;
inline constexpr Vec3 kDefaultCampLeaderPos{0.0f, 0.0f, 2.2f};

struct CampStation {
    CampStationKind kind = CampStationKind::Companion;
    Vec3 position{0.0f};
    f32 radius = kDefaultStationRadius;
    entt::entity companion = entt::null;
    u32 slot_index = 0u;
};

struct CampMeshBatch {
    std::vector<openbof::MeshVertex> vertices{};
    std::vector<u32> indices{};
    std::vector<openbof::SpriteDraw> sprites{};
    openbof::CameraView camera{};
    openbof::SceneEnvironment environment{};
};

struct CampOutcome {
    CampAction action = CampAction::None;
    Str dialogue{};
    entt::entity companion = entt::null;
};

// Walkable 3D camp tent staged via openbof::RenderServiceTable with interior weather gating (interior = true).
class CampScene {
public:
    static constexpr f32 kTentHalfWidth = 4.2f;
    static constexpr f32 kTentHalfDepth = 3.8f;
    static constexpr f32 kWalkSpeed = 4.0f;

    void Enter(u32 area_index, const entt::registry& reg, const systems::PartyRoster& roster,
               entt::dispatcher* bus = nullptr);
    void Leave() noexcept { m_active = false; }

    [[nodiscard]] bool IsActive() const noexcept { return m_active; }
    [[nodiscard]] u32 SourceArea() const noexcept { return m_source_area; }
    [[nodiscard]] Vec3 LeaderPosition() const noexcept { return m_leader_pos; }
    [[nodiscard]] const Str& ActiveDialogue() const noexcept { return m_dialogue; }
    [[nodiscard]] u32 CampDay() const noexcept { return m_camp_day; }
    void SetCampDay(u32 day) noexcept { m_camp_day = day; }
    void SetLeaderPosition(Vec3 pos) noexcept;

    [[nodiscard]] static Str CompanionLine(const entt::registry& reg, entt::entity companion, u32 camp_day,
                                           u32 chapter);
    [[nodiscard]] CampOutcome Tick(f64 dt, f32 move_x, f32 move_z, u32 pressed, entt::registry& reg,
                                   const systems::PartyRoster& roster, u32 chapter = 1u);
    void BuildRenderBatch(CampMeshBatch& batch, ChromeDrawBuffer& hud, WindowSkin skin, const ViewportCanvas& canvas,
                          const entt::registry& reg, const systems::PartyRoster& roster, u64 leader_tex = 0u,
                          u64 tent_tex = 0u) const;

    [[nodiscard]] Span<const CampStation> Stations() const noexcept { return m_stations; }

private:
    void RebuildStations(const systems::PartyRoster& roster);
    void BuildTentGeometry(CampMeshBatch& batch) const;
    [[nodiscard]] const CampStation* NearestStation() const noexcept;

    bool m_active = false;
    u32 m_source_area = 0u;
    u32 m_camp_day = 0u;
    f32 m_fire_phase = 0.0f;
    Vec3 m_leader_pos = kDefaultCampLeaderPos;
    std::vector<CampStation> m_stations{};
    Str m_dialogue{};
    u64 m_camera_epoch = 1u;
};

} // namespace bof3
