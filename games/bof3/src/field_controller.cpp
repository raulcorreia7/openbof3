#include "field_controller.hpp"

#include <bof3/field_triggers.hpp>
#include <bof3/map_geometry.hpp>
#include <bof3/personal_actions.hpp>

#include "area_transition.hpp"
#include "ui/canvas.hpp"

#include <algorithm>
#include <cmath>
#include <format>

namespace bof3 {
namespace {

constexpr f32 kCameraQuarterTurnRad = math::kHalfPi;
constexpr f32 kFieldMoveTilesPerSec = 4.0f;
constexpr f32 kDigitalAxisStep = 1.0f;
constexpr f32 kMoveInputDeadzone = 1e-4f;
constexpr f32 kAreaEdgeMarginTiles = 0.5f;
constexpr f32 kPlacementInteractRadius = 1.5f;
constexpr u32 kEncounterStepThreshold = 1000u;
constexpr u32 kEncounterRateBase = 16u;
constexpr f32 kEncounterDistanceScale = 10.0f;
constexpr u32 kDefaultBattleEnemyCount = 2u;
constexpr f32 kHudPaddingX = 8.0f;
constexpr f32 kHudPaddingY = 8.0f;
constexpr f32 kHudTextOffsetX = 4.0f;
constexpr f32 kHudTextOffsetY = 3.0f;
constexpr f32 kHudLineHeight = 9.0f;
constexpr Vec4 kHudTextColor{0.96f, 0.94f, 0.84f, 1.0f};
constexpr Vec4 kHudShadowColor{0.05f, 0.06f, 0.12f, 0.65f};
constexpr f32 kHudStripW = 148.0f;
constexpr f32 kHudStripH = 16.0f;
constexpr u32 kHudBgLayer = 18u;
constexpr u32 kHudTextLayer = 22u;
constexpr u32 kFacingDirections = 8u;
constexpr f32 kFacingSectorScale = 4.0f / math::kPi;
constexpr f32 kHeightUnitsToTiles = 1.0f / 16.0f;
constexpr core::StrID kChestItemId{"item.herb"};

[[nodiscard]] u32 FacingFromDelta(f32 dx, f32 dz, u32 fallback) noexcept {
    if (std::abs(dx) <= kMoveInputDeadzone && std::abs(dz) <= kMoveInputDeadzone) return fallback;
    const f32 angle = std::atan2(dz, dx);
    const i32 sector = static_cast<i32>(std::lround(angle * kFacingSectorScale));
    return static_cast<u32>((sector % static_cast<i32>(kFacingDirections) + static_cast<i32>(kFacingDirections)) %
                            static_cast<i32>(kFacingDirections));
}

[[nodiscard]] party_ladder::ClimbInput LadderInputFromSnapshot(const sim::InputSnapshot& input) noexcept {
    if ((input.pressed_mask & sim::HostInputCancel) != 0u) return party_ladder::ClimbInput::JumpOff;
    if ((input.held_mask & sim::HostInputUp) != 0u || input.move_y < -kMoveInputDeadzone) {
        return party_ladder::ClimbInput::Up;
    }
    if ((input.held_mask & sim::HostInputDown) != 0u || input.move_y > kMoveInputDeadzone) {
        return party_ladder::ClimbInput::Down;
    }
    return party_ladder::ClimbInput::None;
}

[[nodiscard]] TriggerContext BuildTriggerContext(const FieldTickContext& ctx, u32 facing) noexcept {
    TriggerContext tctx{};
    tctx.room = ctx.story.room.value_or(0u);
    tctx.facing = facing;
    tctx.party_size = static_cast<u32>(ctx.session.roster.ActiveCount());
    tctx.current_step = ctx.scene_step;
    tctx.flags = ChapterFlagMask(ctx.story, ctx.story.chapter.value_or(0u));
    tctx.z = ctx.camera.target.y;
    return tctx;
}

[[nodiscard]] bool MoveFieldCamera(FieldCamera& camera, const sim::InputSnapshot& input, const FieldMap* area, f64 dt,
                                   u32& facing) {
    if ((input.pressed_mask & sim::HostInputPrevious) != 0u) camera.TurnYaw(-kCameraQuarterTurnRad);
    if ((input.pressed_mask & sim::HostInputNext) != 0u) camera.TurnYaw(kCameraQuarterTurnRad);

    const f32 move_speed = kFieldMoveTilesPerSec * static_cast<f32>(dt);
    f32 dx = input.move_x;
    f32 dz = input.move_y;
    if ((input.held_mask & sim::HostInputLeft) != 0u) dx -= kDigitalAxisStep;
    if ((input.held_mask & sim::HostInputRight) != 0u) dx += kDigitalAxisStep;
    if ((input.held_mask & sim::HostInputUp) != 0u) dz -= kDigitalAxisStep;
    if ((input.held_mask & sim::HostInputDown) != 0u) dz += kDigitalAxisStep;

    if (std::abs(dx) <= kMoveInputDeadzone && std::abs(dz) <= kMoveInputDeadzone) return false;
    facing = FacingFromDelta(dx, dz, facing);
    const f32 yaw_rad = camera.angles_rad.z;
    const f32 cy = std::cos(yaw_rad);
    const f32 sy = std::sin(yaw_rad);
    const f32 world_dx = (dx * cy + dz * sy) * move_speed;
    const f32 world_dz = (-dx * sy + dz * cy) * move_speed;
    if (area == nullptr) return false;

    const f32 max_x = std::max(kAreaEdgeMarginTiles, static_cast<f32>(area->width) - kAreaEdgeMarginTiles);
    const f32 max_z = std::max(kAreaEdgeMarginTiles, static_cast<f32>(area->height) - kAreaEdgeMarginTiles);
    camera.target.x = std::clamp(camera.target.x + world_dx, kAreaEdgeMarginTiles, max_x);
    camera.target.z = std::clamp(camera.target.z + world_dz, kAreaEdgeMarginTiles, max_z);
    camera.target.y =
        SampleTerrainHeight(area->width, area->height, area->corner_heights, {camera.target.x, camera.target.z});
    return true;
}

} // namespace

void FieldController::Reset() noexcept {
    m_active_actors.clear();
    m_party_chain.Reset();
    m_facing = 0u;
    m_encounter_counter = 0u;
    m_personal_action_count = 0u;
}

void FieldController::CollectAreaActors(const FieldMap& area, const FieldStory& story) {
    m_active_actors.clear();
    for (const Placement& placement : area.placements) {
        if (!placement.model_index.has_value() || !placement.Active(story, area)) continue;
        const f32 y = SampleTerrainHeight(area.width, area.height, area.corner_heights, placement.position);
        m_active_actors.push_back(
            {*placement.model_index, Vec3{placement.position.x, y, placement.position.y}, placement.direction});
    }
}

FieldAction FieldController::TranslateTriggerEffect(const TriggerEffect& effect, const FieldMap& area,
                                                    const FieldStory& story, RuntimeSessionState& session) {
    (void)story;
    FieldAction action{};
    if (effect.warp_area != 0u) {
        action.kind = FieldActionKind::StartWarp;
        action.area.area_id = AreaTransitionController::FormatNumericAreaId(effect.warp_area);
        action.area.spawn_pos = effect.warp_pos;
        action.area.scene_id = effect.scene;
        action.area.scene_step = effect.sub_step;
        action.area.facing = effect.warp_facing;
        action.area.loading_ticks = 1u;
        return action;
    }
    if (effect.message_id != kNoMessage) {
        action.kind = FieldActionKind::OpenDialogue;
        action.dialogue.speaker = area.display_name.empty() ? area.area_id : area.display_name;
        action.dialogue.text = effect.message_id < area.messages.size() ? area.messages[effect.message_id] : "...";
        return action;
    }
    if (effect.script_active && effect.scene != 0u && !session.area_is_safe_zone) {
        action.kind = FieldActionKind::StartBattle;
        action.battle = {.encounter_id = effect.scene, .enemy_count = kDefaultBattleEnemyCount};
    }
    return action;
}

FieldAction FieldController::CheckStepTriggers(FieldTickContext& ctx, Vec2 prev_pos, Vec2 next_pos) const {
    if (!ctx.features.enable_triggers || ctx.area == nullptr) return {};
    const auto hit = ProbeFieldTriggers(ctx.world, prev_pos, next_pos, BuildTriggerContext(ctx, m_facing));
    if (!hit) return {};
    if (hit->effect.set_flag != 0u) ctx.story.conditions.push_back(static_cast<u16>(hit->effect.set_flag));
    if (hit->effect.blocks_step) {
        ctx.camera.target.x = prev_pos.x;
        ctx.camera.target.z = prev_pos.y;
    }
    return TranslateTriggerEffect(hit->effect, *ctx.area, ctx.story, ctx.session);
}

FieldAction FieldController::CheckPlacementInteract(const FieldMap& area, const FieldStory& story, Vec2 pos,
                                                    RuntimeSessionState& session) {
    FieldAction action{};
    for (const Placement& p : area.placements) {
        if (!p.Active(story, area)) continue;
        const f32 dx = p.position.x - pos.x;
        const f32 dy = p.position.y - pos.y;
        if ((dx * dx + dy * dy) > (kPlacementInteractRadius * kPlacementInteractRadius)) continue;
        if (p.kind == PlacementKind::Shop) {
            action.kind = FieldActionKind::OpenShop;
            action.shop.title = area.display_name.empty() ? Str("Shop") : (area.display_name + " Shop");
            return action;
        }
        if (p.kind == PlacementKind::Inn) {
            action.kind = FieldActionKind::OpenInn;
            action.inn.title = area.display_name.empty() ? Str("Inn") : (area.display_name + " Inn");
            return action;
        }
        if (p.kind == PlacementKind::Actor && p.message_index && *p.message_index < area.messages.size()) {
            action.kind = FieldActionKind::OpenDialogue;
            action.dialogue.speaker = area.display_name.empty() ? area.area_id : area.display_name;
            action.dialogue.text = area.messages[*p.message_index];
            return action;
        }
        if (p.kind == PlacementKind::Chest) {
            (void)systems::AddStack(session.inventory, kChestItemId, 1);
            action.kind = FieldActionKind::OpenDialogue;
            action.dialogue.speaker = "Chest";
            action.dialogue.text = "Found Herb.";
            return action;
        }
        if (p.kind == PlacementKind::Warp) {
            action.kind = FieldActionKind::StartWarp;
            action.area.area_id = AreaTransitionController::FormatNumericAreaId(p.value);
            action.area.spawn_pos = p.destination;
            action.area.loading_ticks = 1u;
            return action;
        }
    }
    return action;
}

FieldAction FieldController::CheckInteract(FieldTickContext& ctx) {
    if (ctx.area == nullptr) return {};
    const Vec2 pos{ctx.camera.target.x, ctx.camera.target.z};
    if (ctx.features.enable_triggers) {
        const TriggerContext tctx = BuildTriggerContext(ctx, m_facing);
        const u32 cx = static_cast<u32>(std::max(0.0f, std::floor(pos.x)));
        const u32 cy = static_cast<u32>(std::max(0.0f, std::floor(pos.y)));
        if (const auto eff = ProbeCellTriggers(ctx.world, cx, cy, tctx)) {
            return TranslateTriggerEffect(*eff, *ctx.area, ctx.story, ctx.session);
        }
    }
    if (ctx.features.enable_personal_actions) {
        const party_modes::PersonalState pstate{.x = pos.x, .y = pos.y, .target_x = pos.x, .target_y = pos.y};
        if (!FieldPartyChain::ShouldCancelPersonalAction(pstate)) {
            const auto profile = PersonalActionRules::ActionProfile(ctx.session.leader_form);
            if (profile.kind != PersonalActionKind::Clear) ++m_personal_action_count;
        }
    }
    return CheckPlacementInteract(*ctx.area, ctx.story, pos, ctx.session);
}

FieldAction FieldController::UpdateEncounterPacing(const FieldMap& area, const RuntimeSessionState& session,
                                                   Vec2 prev_pos, Vec2 next_pos) {
    if (session.area_is_safe_zone) return {};
    const MusicZone* zone = area.Zone(next_pos);
    if (zone == nullptr || zone->encounter_rate == 0u) return {};
    const f32 dist = std::hypot(next_pos.x - prev_pos.x, next_pos.y - prev_pos.y);
    const u32 step_cost =
        static_cast<u32>(std::max(1.0f, dist * kEncounterDistanceScale)) * (kEncounterRateBase + zone->encounter_rate);
    m_encounter_counter += step_cost;
    if (m_encounter_counter < kEncounterStepThreshold) return {};
    m_encounter_counter = 0u;
    return FieldAction{
        .kind = FieldActionKind::StartBattle,
        .battle = {.encounter_id = zone->room + 1u, .enemy_count = kDefaultBattleEnemyCount},
    };
}

FieldAction FieldController::Tick(FieldTickContext& ctx, const sim::InputSnapshot& input, f64 dt) {
    if (ctx.area != nullptr) CollectAreaActors(*ctx.area, ctx.story);
    const Vec2 start_pos{ctx.camera.target.x, ctx.camera.target.z};
    m_party_chain.SyncPartySize(ctx.session.roster.ActiveCount(), start_pos, ctx.camera.target.y, m_facing);
    if (m_party_chain.Mode() == FieldPartyMode::LeaderSwitch) {
        (void)m_party_chain.TickLeaderSwitch(ctx.session.roster, ctx.camera, ctx.area);
        return {};
    }
    if (m_party_chain.Mode() == FieldPartyMode::LadderClimb || m_party_chain.Mode() == FieldPartyMode::JumpingOff) {
        const auto next_mode = m_party_chain.TickLadderClimb(LadderInputFromSnapshot(input));
        const auto& ladder = m_party_chain.LadderState();
        ctx.camera.target.y =
            static_cast<f32>(next_mode == FieldPartyMode::JumpingOff ? static_cast<i32>(ladder.fall_state.height)
                                                                     : ladder.height) *
            kHeightUnitsToTiles;
        return {};
    }
    if ((input.pressed_mask & sim::HostInputMenu) != 0u) return {.kind = FieldActionKind::OpenFieldMenu};
    if ((input.pressed_mask & sim::HostInputSelect) != 0u) return {.kind = FieldActionKind::OpenWorldMap};

    const bool moved = MoveFieldCamera(ctx.camera, input, ctx.area, dt, m_facing);
    const Vec2 next_pos{ctx.camera.target.x, ctx.camera.target.z};

    if ((input.pressed_mask & sim::HostInputConfirm) != 0u) {
        if (FieldAction interact = CheckInteract(ctx); interact.kind != FieldActionKind::None) return interact;
    }
    if (moved) {
        const f32 dist = std::hypot(next_pos.x - start_pos.x, next_pos.y - start_pos.y);
        m_party_chain.RecordLeaderMove(next_pos, ctx.camera.target.y, m_facing);
        (void)m_party_chain.AccumulateDistanceAndRegen(ctx.world.Registry(), ctx.session.roster, dist);
        if (FieldAction hit = CheckStepTriggers(ctx, start_pos, next_pos); hit.kind != FieldActionKind::None) {
            return hit;
        }
        if (ctx.area != nullptr) return UpdateEncounterPacing(*ctx.area, ctx.session, start_pos, next_pos);
    }
    return {};
}

void FieldController::Render(sim::RenderFrameOutput& frame, const FieldMap* area, const FieldCamera& camera, f32 ratio,
                             const FieldStory& story, f64 sim_seconds, const RuntimeSessionState& session) {
    const ViewportCanvas canvas = MakeViewportCanvas(ratio);
    if (area != nullptr) {
        frame.location = area->area_id;
        frame.position = camera.target;
        AreaRenderer::Render(frame, *area, camera, canvas, story, sim_seconds, {});
    }
    Rect(frame, canvas.X(kHudPaddingX), canvas.Y(kHudPaddingY), canvas.W(kHudStripW), canvas.H(kHudStripH),
         kHudShadowColor, kHudBgLayer);
    const Str label =
        std::format("{}  {}z", area != nullptr ? area->area_id : Str("field"), session.inventory.currency);
    Label(frame, canvas.X(kHudPaddingX + kHudTextOffsetX), canvas.Y(kHudPaddingY + kHudTextOffsetY),
          canvas.H(kHudLineHeight), label, kHudTextColor, kHudTextLayer);
}

} // namespace bof3
