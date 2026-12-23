#include "story/scene_runner.hpp"

#include <algorithm>
#include <utility>

namespace bof3 {
namespace {

constexpr u32 kMaxInstantTransitionsPerTick = 32u;
constexpr u32 kFlagWordShift = 6u;
constexpr u32 kFlagWordMask = 63u;
constexpr f32 kMinFadeDurationSec = 0.001f;

void MarkContextBit(std::vector<u64>& flags, u32 bit) {
    const usize word = bit >> kFlagWordShift;
    if (word >= flags.size()) flags.resize(word + 1u, 0u);
    flags[word] |= (u64{1} << (bit & kFlagWordMask));
}

[[nodiscard]] bool TestContextBit(const std::vector<u64>& flags, u32 bit) noexcept {
    const usize word = bit >> kFlagWordShift;
    if (word >= flags.size()) return false;
    return (flags[word] & (u64{1} << (bit & kFlagWordMask))) != 0u;
}

[[nodiscard]] entt::entity FindActorBySlug(entt::registry& reg, const GameContext& ctx, core::StrID slug) noexcept {
    if (slug.empty()) return ctx.leader;
    for (const auto [e, id] : reg.view<const CharacterIdentity>().each()) {
        if (id.slug == slug) return e;
    }
    return ctx.leader;
}

void ApplyMoveActor(const SceneNode& node, sim::SimWorld& world, GameContext& ctx) {
    const entt::entity actor = FindActorBySlug(world.Registry(), ctx, node.actor_slug);
    if (actor == entt::null || !world.Registry().valid(actor)) return;
    if (auto* tr = world.Registry().try_get<Transform3D>(actor)) {
        tr->position.x = node.position.x;
        tr->position.z = node.position.y;
        if (actor == ctx.leader) ctx.session.player_position = tr->position;
    }
    if (auto* facing = world.Registry().try_get<Facing>(actor)) {
        facing->direction = node.facing;
    }
    if (auto* trail = world.Registry().try_get<PartyTrail>(actor)) {
        trail->Reset({node.position.x, ctx.session.player_position.y, node.position.y});
    }
}

void ApplyCameraCut(const SceneNode& node, GameContext& ctx, OrbitCamera* camera) {
    if (camera != nullptr) {
        camera->SetPreset(node.camera_preset, true);
        camera->SetYawDegrees(node.camera_yaw_deg, true);
        camera->SnapCut(ctx.session.player_position);
        ctx.session.camera_yaw_deg = camera->CurrentYawDegrees();
        ctx.session.camera_cut_epoch = camera->CutEpoch();
    } else {
        ctx.session.camera_yaw_deg = static_cast<f32>(node.camera_yaw_deg);
        ++ctx.session.camera_cut_epoch;
    }
}

} // namespace

const SceneNode* SceneGraph::FindNode(u32 id_value) const noexcept {
    for (const auto& node : nodes) {
        if (node.id == id_value) return &node;
    }
    return nullptr;
}

bool SceneGraph::Validate() const noexcept {
    if (nodes.empty() || FindNode(entry_node) == nullptr) return false;
    return std::ranges::all_of(nodes, [this](const SceneNode& node) {
        const bool next_ok = node.next == kNoSceneNode || FindNode(node.next) != nullptr;
        const bool true_ok = node.branch_true == kNoSceneNode || FindNode(node.branch_true) != nullptr;
        const bool false_ok = node.branch_false == kNoSceneNode || FindNode(node.branch_false) != nullptr;
        return next_ok && true_ok && false_ok;
    });
}

bool SceneRunner::Start(const SceneGraph* graph, sim::SimWorld& world, GameContext& ctx, OrbitCamera* camera) {
    Stop();
    if (graph == nullptr || !graph->Validate()) return false;
    m_graph = graph;
    m_active = true;
    m_finished = false;
    m_visited.clear();
    m_whelp = {};
    m_cedar = {};
    m_cage = {};
    ctx.session.chapter = graph->chapter;
    ctx.session.story.chapter = graph->chapter;
    AdvanceTo(graph->entry_node, world, ctx, camera);
    return true;
}

void SceneRunner::Stop() noexcept {
    m_graph = nullptr;
    m_current_id = kNoSceneNode;
    m_wait_kind = SceneWaitKind::None;
    m_wait_timer = 0.0f;
    m_fade_alpha = 0.0f;
    m_fade_duration = 0.0f;
    m_fade_out = false;
    m_active = false;
    m_finished = false;
    m_active_message_index = 0u;
    m_active_speaker_id = {};
    m_resolved_text = {};
    m_active_label = {};
}

void SceneRunner::SetStoryFlag(GameContext& ctx, u32 bank, u32 bit) {
    const u16 key = FieldStory::LocalFlag(bank, bit & kFlagWordMask);
    if (!std::ranges::contains(ctx.session.story.conditions, key)) {
        ctx.session.story.conditions.push_back(key);
    }
    MarkContextBit(ctx.flags, bit);
}

bool SceneRunner::TestBranch(const SceneNode& node, const GameContext& ctx) const noexcept {
    if (node.required_leader_id >= 0) {
        if (!ctx.session.story.leader.has_value()) return false;
        return std::cmp_equal(*ctx.session.story.leader, node.required_leader_id);
    }
    const u16 key = FieldStory::LocalFlag(node.flag_bank, node.flag_bit & kFlagWordMask);
    return ctx.session.story.Test(key, m_graph != nullptr ? m_graph->chapter : 0u,
                                  ctx.session.story.room.value_or(0u)) ||
           TestContextBit(ctx.flags, node.flag_bit);
}

StrView SceneRunner::ResolveMessage(const GameContext& ctx, u32 area_index, usize message_index) noexcept {
    if (const FieldMap* cached = ctx.areas.Find(area_index);
        cached != nullptr && message_index < cached->messages.size()) {
        return cached->messages[message_index];
    }
    if (ctx.content != nullptr) {
        if (area_index < ctx.content->areas.size() && message_index < ctx.content->areas[area_index].messages.size()) {
            return ctx.content->areas[area_index].messages[message_index];
        }
        if (message_index < ctx.content->system_messages.size()) {
            return ctx.content->system_messages[message_index];
        }
    }
    return {};
}

void SceneRunner::EnterActionNode(const SceneNode& node, sim::SimWorld& world, GameContext& ctx, OrbitCamera* camera) {
    switch (node.kind) {
    case SceneNodeKind::Dialogue: {
        const u32 area_idx = node.area_index > 0u ? node.area_index : ctx.session.current_area_index;
        m_wait_kind = SceneWaitKind::Dialogue;
        m_active_message_index = node.message_index;
        m_active_speaker_id = node.speaker_id;
        m_resolved_text = ResolveMessage(ctx, area_idx, node.message_index);
        world.EventsBus().Emit<DialogueStarted>(area_idx, node.message_index);
        break;
    }
    case SceneNodeKind::Fade:
        m_wait_kind = SceneWaitKind::Timer;
        m_fade_out = node.fade_out;
        m_fade_duration = std::max(kMinFadeDurationSec, node.duration_sec);
        m_wait_timer = m_fade_duration;
        m_fade_alpha = node.fade_out ? 0.0f : 1.0f;
        break;
    case SceneNodeKind::MoveActor:
        ApplyMoveActor(node, world, ctx);
        break;
    case SceneNodeKind::Wait:
        m_wait_kind = SceneWaitKind::Timer;
        m_wait_timer = std::max(0.0f, node.duration_sec);
        break;
    case SceneNodeKind::CameraCut:
        ApplyCameraCut(node, ctx, camera);
        break;
    case SceneNodeKind::ScriptedBattle:
        m_wait_kind = SceneWaitKind::Battle;
        world.EventsBus().Emit<BattleStarted>(node.area_index > 0u ? node.area_index : ctx.session.current_area_index,
                                              node.encounter_slot, true, false, false);
        break;
    default:
        break;
    }
}

void SceneRunner::EnterWorldNode(const SceneNode& node, sim::SimWorld& world, GameContext& ctx, OrbitCamera*) {
    switch (node.kind) {
    case SceneNodeKind::SetFlag:
        SetStoryFlag(ctx, node.flag_bank, node.flag_bit);
        break;
    case SceneNodeKind::SetMode: {
        const GameMode prev = ctx.session.mode;
        if (prev != node.target_mode) {
            ctx.session.mode = node.target_mode;
            ++ctx.session.camera_cut_epoch;
            world.EventsBus().Emit<ModeChanged>(prev, node.target_mode);
        }
        break;
    }
    case SceneNodeKind::AreaWarp:
        m_wait_kind = SceneWaitKind::AreaLoad;
        m_pending_area_index = node.area_index;
        world.EventsBus().Emit<AreaRequested>(node.area_index, node.position, false);
        break;
    case SceneNodeKind::Music:
        m_active_music_track = node.music_track;
        break;
    case SceneNodeKind::SetupParty:
        ctx.session.chapter_substep = node.party_preset;
        break;
    case SceneNodeKind::BranchFlag:
        break;
    case SceneNodeKind::CageSequence:
        m_wait_kind = SceneWaitKind::CageEscape;
        m_cage = {};
        m_cage.state.phase = CageEscape::Prompt;
        m_cage.state.timer = m_cage.rules.timeout;
        break;
    case SceneNodeKind::Complete:
        m_active = false;
        m_finished = true;
        break;
    default:
        break;
    }
}

void SceneRunner::EnterNode(const SceneNode& node, sim::SimWorld& world, GameContext& ctx, OrbitCamera* camera) {
    m_current_id = node.id;
    m_active_label = node.label;
    m_visited.push_back(node.id);
    m_wait_kind = SceneWaitKind::None;
    m_wait_timer = 0.0f;
    ctx.session.step = node.id;
    ctx.session.story.step = node.id;

    if (node.kind <= SceneNodeKind::ScriptedBattle) {
        EnterActionNode(node, world, ctx, camera);
    } else {
        EnterWorldNode(node, world, ctx, camera);
    }
}

void SceneRunner::AdvanceTo(u32 next_id, sim::SimWorld& world, GameContext& ctx, OrbitCamera* camera) {
    if (m_graph == nullptr || next_id == kNoSceneNode) {
        m_active = false;
        m_finished = true;
        m_wait_kind = SceneWaitKind::None;
        return;
    }
    u32 cursor = next_id;
    for (u32 hop = 0u; hop < kMaxInstantTransitionsPerTick; ++hop) {
        const SceneNode* node = m_graph->FindNode(cursor);
        if (node == nullptr) {
            m_active = false;
            m_finished = true;
            return;
        }
        EnterNode(*node, world, ctx, camera);
        if (!m_active || m_wait_kind != SceneWaitKind::None) return;
        if (node->kind == SceneNodeKind::BranchFlag) {
            cursor = TestBranch(*node, ctx) ? node->branch_true : node->branch_false;
        } else {
            cursor = node->next;
        }
        if (cursor == kNoSceneNode) {
            m_active = false;
            m_finished = true;
            return;
        }
    }
}

void SceneRunner::FillReport(SceneStepReport& report, bool entered) const noexcept {
    report.active = m_active;
    report.finished = m_finished;
    report.entered_node = entered;
    report.current_node = m_current_id;
    report.waiting_for = m_wait_kind;
    report.fade_active = (m_wait_kind == SceneWaitKind::Timer && m_fade_duration > 0.0f);
    report.fade_out = m_fade_out;
    report.fade_alpha = m_fade_alpha;
    report.active_music_track = m_active_music_track;
    report.active_message_index = m_active_message_index;
    report.active_speaker_id = m_active_speaker_id;
    report.resolved_text = m_resolved_text;
    report.active_label = m_active_label;
    if (m_graph != nullptr) {
        if (const SceneNode* node = m_graph->FindNode(m_current_id)) {
            report.current_kind = node->kind;
        }
    }
}

SceneStepReport SceneRunner::Tick(f64 dt, sim::SimWorld& world, GameContext& ctx, OrbitCamera* camera) {
    SceneStepReport report{};
    if (!m_active || m_graph == nullptr) {
        FillReport(report, false);
        return report;
    }

    const u32 before_id = m_current_id;
    if (m_wait_kind == SceneWaitKind::Timer) {
        const f32 step = dt > 0.0 ? static_cast<f32>(dt) : 0.0f;
        m_wait_timer = std::max(0.0f, m_wait_timer - step);
        if (m_fade_duration > 0.0f) {
            const f32 progress = 1.0f - (m_wait_timer / m_fade_duration);
            m_fade_alpha = m_fade_out ? progress : (1.0f - progress);
        }
        if (m_wait_timer <= 0.0f) {
            m_fade_duration = 0.0f;
            if (const SceneNode* node = m_graph->FindNode(m_current_id)) {
                AdvanceTo(node->next, world, ctx, camera);
            }
        }
    } else if (m_wait_kind == SceneWaitKind::None) {
        if (const SceneNode* node = m_graph->FindNode(m_current_id)) {
            AdvanceTo(node->next, world, ctx, camera);
        }
    }

    FillReport(report, m_current_id != before_id);
    return report;
}

void SceneRunner::AdvanceDialogue() noexcept {
    if (m_wait_kind == SceneWaitKind::Dialogue) {
        m_wait_kind = SceneWaitKind::None;
        m_active_speaker_id = {};
        m_resolved_text = {};
    }
}

void SceneRunner::NotifyBattleWon() noexcept {
    if (m_wait_kind == SceneWaitKind::Battle) {
        m_wait_kind = SceneWaitKind::None;
    }
}

void SceneRunner::NotifyAreaLoaded(u32 area_index) noexcept {
    if (m_wait_kind == SceneWaitKind::AreaLoad && area_index == m_pending_area_index) {
        m_wait_kind = SceneWaitKind::None;
    }
}

void SceneRunner::FeedCageInput(const CageEscape::Input& input) noexcept {
    if (m_wait_kind != SceneWaitKind::CageEscape) return;
    const auto cue = m_cage.Advance(input);
    if (cue.won || m_cage.state.phase == CageEscape::Shake) {
        m_wait_kind = SceneWaitKind::None;
    }
}

WhelpScene::Effects SceneRunner::AdvanceWhelpBeat(const WhelpScene::Input& input, bool rolled) noexcept {
    return m_whelp.Advance(input, rolled);
}

CedarScene::Cue SceneRunner::AdvanceCedarBeat(const CedarScene::Input& input) noexcept {
    return m_cedar.Advance(input);
}

} // namespace bof3
