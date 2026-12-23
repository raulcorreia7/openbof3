#pragma once

#include <bof3/cage_escape.hpp>
#include <bof3/domain/scene/cedar_scene.hpp>
#include <bof3/domain/scene/whelp_scene.hpp>
#include <bof3/types.hpp>
#include <bof3/world.hpp>

#include "camera/orbit_camera.hpp"

#include <vector>

namespace bof3 {

using namespace core;

inline constexpr u32 kNoSceneNode = 0xffffffffu;

enum class SceneNodeKind : u8 {
    Dialogue = 0,
    Fade,
    MoveActor,
    Wait,
    CameraCut,
    ScriptedBattle,
    SetFlag,
    SetMode,
    AreaWarp,
    Music,
    SetupParty,
    BranchFlag,
    CageSequence,
    Complete,
};

enum class SceneWaitKind : u8 {
    None = 0,
    Timer,
    Dialogue,
    Battle,
    AreaLoad,
    CageEscape,
};

struct SceneNode {
    u32 id = 0u;
    SceneNodeKind kind = SceneNodeKind::Complete;
    u32 next = kNoSceneNode;
    u32 branch_true = kNoSceneNode;
    u32 branch_false = kNoSceneNode;

    u32 area_index = 0u;
    Vec2 position{0.0f};
    u8 facing = 0u;

    u32 flag_bank = 0u;
    u32 flag_bit = 0u;
    i32 required_leader_id = -1;

    usize message_index = 0u;
    u32 encounter_slot = 0u;
    u32 music_track = 0u;
    u32 party_preset = 0u;

    f32 duration_sec = 0.0f;
    i32 camera_yaw_deg = OrbitCamera::kDefaultYawDeg;
    CameraPreset camera_preset = CameraPreset::Standard;
    bool fade_out = false;
    GameMode target_mode = GameMode::Cutscene;

    core::StrID label{};
    core::StrID speaker_id{};
    core::StrID actor_slug{};
};

struct SceneGraph {
    core::StrID id{};
    u32 chapter = 0u;
    u32 entry_node = 0u;
    std::vector<SceneNode> nodes{};

    [[nodiscard]] const SceneNode* FindNode(u32 id_value) const noexcept;
    [[nodiscard]] bool Validate() const noexcept;
};

struct SceneStepReport {
    bool active = false;
    bool finished = false;
    bool entered_node = false;
    u32 current_node = kNoSceneNode;
    SceneNodeKind current_kind = SceneNodeKind::Complete;
    SceneWaitKind waiting_for = SceneWaitKind::None;
    bool fade_active = false;
    bool fade_out = false;
    f32 fade_alpha = 0.0f;
    u32 active_music_track = 0u;
    usize active_message_index = 0u;
    core::StrID active_speaker_id{};
    StrView resolved_text{};
    core::StrID active_label{};
};

// Executes structured SceneGraph beats against SimWorld, GameContext, and OrbitCamera
// without leaking raw PS1 bytecode opcodes. Dialogue text resolves from GameContent.
class SceneRunner {
public:
    bool Start(const SceneGraph* graph, sim::SimWorld& world, GameContext& ctx, OrbitCamera* camera = nullptr);
    void Stop() noexcept;

    SceneStepReport Tick(f64 dt, sim::SimWorld& world, GameContext& ctx, OrbitCamera* camera = nullptr);
    void AdvanceDialogue() noexcept;
    void NotifyBattleWon() noexcept;
    void NotifyAreaLoaded(u32 area_index) noexcept;
    void FeedCageInput(const CageEscape::Input& input) noexcept;
    [[nodiscard]] WhelpScene::Effects AdvanceWhelpBeat(const WhelpScene::Input& input, bool rolled) noexcept;
    [[nodiscard]] CedarScene::Cue AdvanceCedarBeat(const CedarScene::Input& input) noexcept;

    [[nodiscard]] bool Active() const noexcept { return m_active; }
    [[nodiscard]] bool Finished() const noexcept { return m_finished; }
    [[nodiscard]] u32 CurrentNodeId() const noexcept { return m_current_id; }
    [[nodiscard]] SceneWaitKind WaitingFor() const noexcept { return m_wait_kind; }
    [[nodiscard]] core::StrID ActiveSceneId() const noexcept {
        if (m_graph != nullptr) return m_graph->id;
        return {};
    }
    [[nodiscard]] const std::vector<u32>& VisitedNodes() const noexcept { return m_visited; }
    [[nodiscard]] CageEscape& CageState() noexcept { return m_cage; }

private:
    static void SetStoryFlag(GameContext& ctx, u32 bank, u32 bit);
    [[nodiscard]] bool TestBranch(const SceneNode& node, const GameContext& ctx) const noexcept;
    [[nodiscard]] static StrView ResolveMessage(const GameContext& ctx, u32 area_index, usize message_index) noexcept;
    void EnterActionNode(const SceneNode& node, sim::SimWorld& world, GameContext& ctx, OrbitCamera* camera);
    void EnterWorldNode(const SceneNode& node, sim::SimWorld& world, GameContext& ctx, OrbitCamera* camera);
    void EnterNode(const SceneNode& node, sim::SimWorld& world, GameContext& ctx, OrbitCamera* camera);
    void AdvanceTo(u32 next_id, sim::SimWorld& world, GameContext& ctx, OrbitCamera* camera);
    void FillReport(SceneStepReport& report, bool entered) const noexcept;

    const SceneGraph* m_graph = nullptr;
    u32 m_current_id = kNoSceneNode;
    SceneWaitKind m_wait_kind = SceneWaitKind::None;
    f32 m_wait_timer = 0.0f;
    f32 m_fade_alpha = 0.0f;
    f32 m_fade_duration = 0.0f;
    bool m_fade_out = false;
    bool m_active = false;
    bool m_finished = false;
    u32 m_pending_area_index = 0u;
    u32 m_active_music_track = 0u;
    usize m_active_message_index = 0u;
    core::StrID m_active_speaker_id{};
    StrView m_resolved_text{};
    core::StrID m_active_label{};
    std::vector<u32> m_visited{};
    WhelpScene m_whelp{};
    CedarScene m_cedar{};
    CageEscape m_cage{};
};

} // namespace bof3
