#pragma once

// EMI 3D CampScene + Master dolls (namespace bof3::menu), replacing the 13-triangle procedural camp tent.
// Builds 3D geometry from decoded retail EMI FieldMap quads & AreaModels, places interactive Master dolls
// for all unlocked/apprenticed Masters, and enforces interior weather gating.

#include <bof3/assets/schema/content.hpp>
#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/core/components.hpp>
#include <bof3/systems/core/events.hpp>
#include <bof3/systems/party/party.hpp>
#include <engine/sim/entity_store.hpp>
#include <engine/sim/event_bus.hpp>
#include <openbof/contract.hpp>

#include <vector>

namespace bof3::menu {

using ::core::f32;
using ::core::f64;
using ::core::Span;
using ::core::Str;
using ::core::u32;
using ::core::u64;
using ::core::u8;
using ::core::usize;
using ::core::Vec3;
inline constexpr usize kMaxMasterDolls = 17u;
inline constexpr u64 kDefaultMasterDollTexBaseId = 0xB0F3'0002'0000ULL;

enum class CampAction : u8 {
    None = 0,
    Rested = 1,
    Talked = 2,
    InspectedMasterDoll = 3,
    OpenSkillNotes = 4,
    OpenDiary = 5,
    ExitCamp = 6,
    SaveDiarySlot = 7,
};

enum class CampStationKind : u8 {
    Companion = 0,
    MasterDoll = 1,
    Bed = 2,
    SkillDesk = 3,
    DiaryPedestal = 4,
    ExitDoor = 5,
};

struct MasterDollEntry {
    u32 master_id = 0u;
    Str name{};
    u64 texture_id = kDefaultMasterDollTexBaseId;
    bool apprenticed = false;
};

struct CampStation {
    CampStationKind kind = CampStationKind::Companion;
    Vec3 position{0.0f};
    f32 radius = 1.15f;
    sim::Entity companion = sim::kNullEntity;
    u32 slot_index = 0u;
    u32 master_id = 0u;
};

struct CampRenderBatch {
    std::vector<openbof::MeshVertex> vertices{};
    std::vector<u32> indices{};
    std::vector<openbof::SpriteDraw> sprites{};
    openbof::CameraView camera{};
    openbof::SceneEnvironment environment{};
    bool used_emi_geometry = false;
    usize master_doll_count = 0u;
};

struct CampOutcome {
    CampAction action = CampAction::None;
    Str dialogue{};
    sim::Entity companion = sim::kNullEntity;
    u32 master_id = 0u;
    u32 diary_slot = 1u;
    u8 diary_port_index = 0u;
};

class CampScene {
public:
    static constexpr f32 kWalkSpeed = 4.0f;
    static constexpr f32 kDefaultHalfWidth = 4.2f;
    static constexpr f32 kDefaultHalfDepth = 3.8f;

    void Enter(u32 source_area, const FieldMap* camp_emi_map, const sim::EntityStore& reg,
               const party::PartyRoster& roster, Span<const MasterDollEntry> unlocked_masters = {},
               sim::EventBus* bus = nullptr);
    void Leave() noexcept { m_active = false; }

    [[nodiscard]] bool IsActive() const noexcept { return m_active; }
    [[nodiscard]] u32 SourceArea() const noexcept { return m_source_area; }
    [[nodiscard]] Vec3 LeaderPosition() const noexcept { return m_leader_pos; }
    [[nodiscard]] const Str& ActiveDialogue() const noexcept { return m_dialogue; }
    void SetDialogue(Str text) { m_dialogue = std::move(text); }
    [[nodiscard]] bool IsDiaryOpen() const noexcept { return m_diary_open; }
    [[nodiscard]] u32 DiarySlot() const noexcept { return m_diary_slot; }
    [[nodiscard]] u8 DiaryPortIndex() const noexcept { return m_diary_port_index; }
    [[nodiscard]] Span<const CampStation> Stations() const noexcept { return m_stations; }
    [[nodiscard]] Span<const MasterDollEntry> MasterDolls() const noexcept { return m_master_dolls; }
    [[nodiscard]] bool HasEmiGeometry() const noexcept;

    void SetLeaderPosition(Vec3 pos) noexcept;

    [[nodiscard]] CampOutcome Tick(f64 dt, f32 move_x, f32 move_z, u32 pressed, sim::EntityStore& reg,
                                   const party::PartyRoster& roster);

    void BuildRenderBatch(CampRenderBatch& batch, u64 leader_tex = 1u) const;

private:
    void RebuildStations(const party::PartyRoster& roster);
    void BuildEmiCampGeometry(CampRenderBatch& batch) const;
    [[nodiscard]] const CampStation* NearestStation() const noexcept;

    bool m_active = false;
    bool m_diary_open = false;
    u32 m_diary_slot = 1u;
    u8 m_diary_port_index = 0u;
    u32 m_source_area = 0u;
    f32 m_fire_phase = 0.0f;
    const FieldMap* m_camp_map = nullptr;
    Vec3 m_leader_pos{0.0f, 0.0f, 2.2f};
    std::vector<CampStation> m_stations{};
    std::vector<MasterDollEntry> m_master_dolls{};
    Str m_dialogue{};
    u64 m_camera_epoch = 1u;
};

} // namespace bof3::menu
