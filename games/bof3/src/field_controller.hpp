#pragma once

#include <bof3/content.hpp>
#include <bof3/field_story.hpp>
#include <bof3/field_triggers.hpp>
#include <engine/sim/world.hpp>
#include <openbof/sdk/host_bridge.hpp>

#include "area/area_renderer.hpp"
#include "camera/camera.hpp"
#include "field_party_chain.hpp"
#include "runtime_state.hpp"

#include <vector>

namespace bof3 {

struct FieldTickContext {
    sim::SimWorld& world;
    const GameContent& content;
    const FieldMap* area;
    const RuntimeFeatureFlags& features;
    RuntimeSessionState& session;
    FieldStory& story;
    FieldCamera& camera;
    u32 scene_id;
    u32 scene_step;
};

// Orchestrates field movement, camera rotation, uncapped follower chain, ladders,
// leader switch, opt-in step regen, placements, triggers, and personal actions.
class FieldController {
public:
    void Reset() noexcept;
    [[nodiscard]] FieldAction Tick(FieldTickContext& ctx, const sim::InputSnapshot& input, f64 dt);
    static void Render(sim::RenderFrameOutput& frame, const FieldMap* area, const FieldCamera& camera, f32 ratio,
                       const FieldStory& story, f64 sim_seconds, const RuntimeSessionState& session);

    void SetStepRegenConfig(FieldRegenConfig config) noexcept { m_party_chain.SetRegenConfig(config); }
    [[nodiscard]] bool RequestLeaderSwitch(const systems::PartyRoster& roster, u32 target_slot) {
        return m_party_chain.RequestLeaderSwitch(roster, target_slot);
    }
    void BeginLadderClimb(i32 bottom_height, i32 top_height, i32 start_height, i32 grip, Vec2 anchor_pos) {
        m_party_chain.BeginLadderClimb(bottom_height, top_height, start_height, grip, anchor_pos);
    }

    [[nodiscard]] u32 Facing() const noexcept { return m_facing; }
    [[nodiscard]] u32 EncounterCounter() const noexcept { return m_encounter_counter; }
    [[nodiscard]] u32 PersonalActionCount() const noexcept { return m_personal_action_count; }
    [[nodiscard]] const std::vector<ModelInstance>& ActiveActors() const noexcept { return m_active_actors; }
    [[nodiscard]] const FieldPartyChain& PartyChain() const noexcept { return m_party_chain; }
    [[nodiscard]] FieldPartyChain& PartyChain() noexcept { return m_party_chain; }

private:
    void CollectAreaActors(const FieldMap& area, const FieldStory& story);
    [[nodiscard]] FieldAction CheckStepTriggers(FieldTickContext& ctx, Vec2 prev_pos, Vec2 next_pos) const;
    [[nodiscard]] FieldAction CheckInteract(FieldTickContext& ctx);
    [[nodiscard]] static FieldAction CheckPlacementInteract(const FieldMap& area, const FieldStory& story, Vec2 pos,
                                                            RuntimeSessionState& session);
    [[nodiscard]] static FieldAction TranslateTriggerEffect(const TriggerEffect& effect, const FieldMap& area,
                                                            const FieldStory& story, RuntimeSessionState& session);
    [[nodiscard]] FieldAction UpdateEncounterPacing(const FieldMap& area, const RuntimeSessionState& session,
                                                    Vec2 prev_pos, Vec2 next_pos);

    std::vector<ModelInstance> m_active_actors;
    FieldPartyChain m_party_chain{};
    u32 m_facing = 0u;
    u32 m_encounter_counter = 0u;
    u32 m_personal_action_count = 0u;
};

} // namespace bof3
