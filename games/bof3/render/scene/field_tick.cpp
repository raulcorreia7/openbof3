#include <bof3/extras/scaling_runtime.hpp>

#include "host_internal.hpp"
#include "render_scratch.hpp"
#include "story_audio_subhost.hpp"

#include <algorithm>
#include <cmath>
#include <format>

namespace bof3::scene {

[[nodiscard]] f32 ResolveMoveAxis(u32 held, u32 neg_mask, u32 pos_mask, f32 analog) noexcept {
    constexpr f32 kAxisThreshold = 0.25f;
    f32 digital = 0.0f;
    if ((held & neg_mask) != 0u) digital -= 1.0f;
    if ((held & pos_mask) != 0u) digital += 1.0f;
    if (digital != 0.0f) return digital;
    return std::abs(analog) > kAxisThreshold ? std::clamp(analog, -1.0f, 1.0f) : 0.0f;
}

namespace {

constexpr f32 kAxisThreshold = 0.25f;
constexpr u32 kByteMask = 0xFFu;
constexpr u8 kFacingLeftDirMin = 5u;
constexpr f32 kPatrolArrivalEpsilon = 1e-4f;

[[nodiscard]] i32 QuantizeAxis(f32 value) noexcept {
    if (value > kAxisThreshold) return 1;
    if (value < -kAxisThreshold) return -1;
    return 0;
}

[[nodiscard]] field::FieldInput BuildFieldInput(u32 held, u32 pressed, f32 move_x, f32 move_y, f32 look_x, f32 look_y,
                                                const field::FieldCamera& camera, bof3::core::PrecisionPolicy precision,
                                                bool autorun) noexcept {
    field::FieldInput fi{};
    fi.camera.view_held = (held & sdk::kInputAuxNorth) != 0u;
    if (fi.camera.view_held) {
        fi.camera.up = (held & sdk::kInputUp) != 0u;
        fi.camera.down = (held & sdk::kInputDown) != 0u;
        fi.camera.left = (held & sdk::kInputLeft) != 0u;
        fi.camera.right = (held & sdk::kInputRight) != 0u;
    } else {
        const f32 ax = ResolveMoveAxis(held, sdk::kInputLeft, sdk::kInputRight, move_x);
        const f32 ay = ResolveMoveAxis(held, sdk::kInputUp, sdk::kInputDown, move_y);
        if (ax != 0.0f || ay != 0.0f) {
            const f32 yaw = camera.YawRadians();
            const f32 c = std::cos(yaw);
            const f32 s = std::sin(yaw);
            const f32 rx = ax * c + ay * s;
            const f32 rz = -ax * s + ay * c;
            fi.move_x = QuantizeAxis(rx);
            fi.move_y = QuantizeAxis(rz);
            if (precision.IsModernContinuous()) {
                fi.analog_x = rx;
                fi.analog_y = rz;
            }
        }
    }
    const bool cancel_held = (held & sdk::kInputCancel) != 0u;
    fi.dash = autorun ? !cancel_held : cancel_held;
    fi.interact = (pressed & sdk::kInputConfirm) != 0u;
    fi.personal_action = (pressed & sdk::kInputAction) != 0u;
    fi.switch_leader = (pressed & sdk::kInputLeader) != 0u;
    fi.camera.snap_right_90 = (pressed & sdk::kInputNext) != 0u;
    fi.camera.snap_left_90 = (pressed & sdk::kInputPrevious) != 0u;
    fi.camera.analog_yaw = look_x;
    fi.camera.analog_pitch = look_y;
    return fi;
}

[[nodiscard]] usize PickWeightedFormation(const FieldMap& area, bof3::core::GameRand& rng) noexcept {
    if (area.formations.size() <= 1u) return 0u;
    u32 total_weight = 0u;
    for (usize i = 0u; i < area.formations.size(); ++i) {
        total_weight +=
            (i < area.formation_weights.size() && area.formation_weights[i] > 0u) ? area.formation_weights[i] : 1u;
    }
    if (total_weight == 0u) return 0u;
    u32 roll = rng.NextU32() % total_weight;
    for (usize i = 0u; i < area.formations.size(); ++i) {
        const u32 w =
            (i < area.formation_weights.size() && area.formation_weights[i] > 0u) ? area.formation_weights[i] : 1u;
        if (roll < w) return i;
        roll -= w;
    }
    return 0u;
}

[[nodiscard]] const Placement* FindPlacement(const FieldMap& area, u32 placement_id) noexcept {
    for (const auto& cand : area.placements) {
        if (cand.id == placement_id) return &cand;
    }
    return nullptr;
}

void AdvanceWaypointIndex(NpcRuntimeState& st, const Placement& p) noexcept {
    if (p.route_loops) {
        st.waypoint_index = (st.waypoint_index + 1u) % p.waypoints.size();
        return;
    }
    if (!st.reverse) {
        if (st.waypoint_index + 1u >= p.waypoints.size()) {
            st.reverse = true;
            if (st.waypoint_index > 0u) --st.waypoint_index;
        } else {
            ++st.waypoint_index;
        }
        return;
    }
    if (st.waypoint_index == 0u) {
        st.reverse = false;
        ++st.waypoint_index;
    } else {
        --st.waypoint_index;
    }
}

void SyncPartyPosArray(FieldScene& field, bool update_prev, bool dashing = false) {
    constexpr f32 kMoveEpsSq = 1e-6f;
    const auto party = field.controller.Party();
    const usize count = party.size();
    if (field.prev_party_pos.size() != count) field.prev_party_pos.resize(count, Vec3{0.0f});
    if (field.curr_party_pos.size() != count) field.curr_party_pos.resize(count, Vec3{0.0f});
    if (field.party_move_mode.size() != count) field.party_move_mode.resize(count, 0u);
    for (usize i = 0u; i < count; ++i) {
        if (update_prev) {
            field.prev_party_pos[i] = field.curr_party_pos[i];
            field.party_move_mode[i] = 0u;
        }
        field.curr_party_pos[i] = party[i].position;
        if (!update_prev) {
            const f32 dx = field.curr_party_pos[i].x - field.prev_party_pos[i].x;
            const f32 dz = field.curr_party_pos[i].z - field.prev_party_pos[i].z;
            const u8 move_mode = dashing ? 2u : 1u;
            field.party_move_mode[i] = ((dx * dx + dz * dz) > kMoveEpsSq) ? move_mode : 0u;
        }
    }
}

void SnapshotNpcPrevPositions(FieldScene& field) noexcept {
    for (auto& st : field.npc_states) st.prev_position = st.position;
}

void SyncRosterOnLeaderSwitch(SceneHost& host) noexcept {
    auto& roster = host.Roster();
    auto& active = roster.active_members;
    if (active.size() < 2u) return;
    std::ranges::rotate(active, active.begin() + 1);
    roster.leader = active.front();
    for (usize i = 0u; i < active.size(); ++i) {
        if (auto* ch = roster.Find(active[i])) ch->combatant.slot = static_cast<u32>(i);
    }
    host.PlaySfxCue(sfx::kLeaderAction);
}

} // namespace

void TriggerAreaEncounter(SceneHost& host, const FieldMap& area, Opt<u32> formation = {}) {
    std::vector<Enemy> foes{};
    if (!area.formations.empty()) {
        const usize pick =
            formation && *formation < area.formations.size() ? *formation : PickWeightedFormation(area, host.Rng());
        for (const u32 idx : area.formations[pick]) {
            if (idx < area.units.size()) foes.push_back(area.units[idx]);
        }
    }
    if (foes.empty() && !area.units.empty()) foes.push_back(area.units.front());
    if (!foes.empty()) {
        const i32 avg_lvl = extras::ComputePartyAverageLevel(host.Roster());
        const u64 seed = static_cast<u64>(host.Rng().RawSeed()) ^ (host.TickCount() << 16u);
        foes = extras::RollDynamicEncounterPack(host.ScalingState(), area, foes, avg_lvl, seed);
        host.EnterBattle(0u, foes, false);
    }
}

const Placement* ResolvePlacement(const FieldMap& area, const NpcRuntimeState& st) noexcept {
    if (st.placement_index < area.placements.size()) {
        const auto& cand = area.placements[st.placement_index];
        if (cand.id == st.placement_id) return &cand;
    }
    return FindPlacement(area, st.placement_id);
}

// NOLINTNEXTLINE(readability-convert-member-functions-to-static)
void SceneHost::StepNpcPatrols(FieldScene& field, const FieldMap& area, f64 fixed_dt) {
    if (field.patrol_npc_indices.empty()) return;
    const f32 dt_f = static_cast<f32>(fixed_dt);
    for (const u32 npc_idx : field.patrol_npc_indices) {
        if (npc_idx >= field.npc_states.size()) continue;
        auto& st = field.npc_states[npc_idx];
        const Placement* p = ResolvePlacement(area, st);
        if (p == nullptr || (!p->script_program.empty() && !st.script_state.ended) || p->waypoints.size() < 2u ||
            p->speed <= 0.0f)
            continue;
        if (st.pause_timer > 0.0f) {
            st.pause_timer = std::max(0.0f, st.pause_timer - dt_f);
            continue;
        }
        const Vec2 target = p->waypoints[st.waypoint_index % p->waypoints.size()];
        const f32 dx = target.x - st.position.x;
        const f32 dz = target.y - st.position.y;
        const f32 dist = std::sqrt(dx * dx + dz * dz);
        const f32 step = p->speed * dt_f;
        if (dist <= step || dist < kPatrolArrivalEpsilon) {
            st.position = target;
            st.pause_timer = p->pause_seconds;
            AdvanceWaypointIndex(st, *p);
        } else {
            st.position.x += (dx / dist) * step;
            st.position.y += (dz / dist) * step;
            st.facing_left = (dx < 0.0f);
        }
    }
}

void SceneHost::StepFieldActorScripts(FieldScene& field, const FieldMap& area) {
    if (field.script_npc_indices.empty()) return;
    auto& actor_host = m_story_audio->actor_script_host;
    actor_host.party_position = field.controller.Leader().position;
    actor_host.leader_facing = field.controller.Leader().facing;
    actor_host.vars = m_scenario_state.script_vars;
    actor_host.message_busy = field.dialogue_box.Active();
    actor_host.window_busy = m_fade.active;
    actor_host.xa_idle = m_scenario_state.xa_idle;
    actor_host.party_slot_moving = std::ranges::any_of(field.party_move_mode, [](u8 mode) { return mode != 0u; });
    actor_host.prim_emitter = &m_render_subhost->scratch.emitter;
    for (const u32 npc_idx : field.script_npc_indices) {
        if (npc_idx >= field.npc_states.size()) continue;
        auto& st = field.npc_states[npc_idx];
        if (st.script_state.ended) continue;
        const Placement* p = ResolvePlacement(area, st);
        if (p == nullptr || p->script_program.empty()) continue;
        actor_host.events.clear();
        auto& actor = st.script_state;
        actor.position.x = st.position.x;
        actor.position.z = st.position.y;
        actor.scenario_state = m_scenario_state.step;
        (void)script::ActorScriptVM::Step(p->script_program, actor, actor_host);
        m_scenario_state.script_vars = actor_host.vars;
        if (actor.scenario_state != m_scenario_state.step) {
            m_scenario_state.step = actor.scenario_state;
            m_scene_step = m_story.step = actor.scenario_state;
        }
        st.position = Vec2{actor.position.x, actor.position.z};
        for (const auto& ev : actor_host.events) {
            using Event = script::ActorScriptEvent::Kind;
            using Action = story::ScenarioAction::Kind;
            switch (ev.kind) {
            case Event::CallAreaScript: {
                const u8 facing = DispatchAreaScript(static_cast<u8>(ev.param_a));
                actor_host.vars = m_scenario_state.script_vars;
                if (facing < kFacingCount) actor.direction = facing;
                break;
            }
            case Event::RunTalkScript:
                if (!field.dialogue_box.Active() && ev.param_a < area.messages.size())
                    OpenSimpleDialogue(field, m_hero_name, area.messages[ev.param_a]);
                break;
            case Event::PlaySe:
                PlaySfxCue(static_cast<u8>(ev.param_a & kByteMask));
                break;
            case Event::PlayBgm:
            case Event::StartXa:
                (void)ExecuteSingleScenarioAction(
                    {.kind = ev.kind == Event::PlayBgm ? Action::PlayBgm : Action::StartXa, .param_a = ev.param_a},
                    &field);
                break;
            case Event::FadeOutBgm:
                if (sdk::SupportsAudio(m_services) && m_services->audio->stop_music != nullptr &&
                    m_services->audio->stop_music(m_services->host, ev.param_a))
                    m_active_music_track = 0u;
                break;
            case Event::CameraScroll:
                field.controller.Camera().SnapCut(ev.target_pos);
                break;
            case Event::WarpArea: {
                const u16 dst = static_cast<u16>(ev.param_a);
                BeginFieldWarpFade(dst, std::format("area{:03d}", dst), ev.target_pos, false);
                return;
            }
            default:
                break;
            }
        }
        st.facing_left = actor.direction >= kFacingLeftDirMin;
        if (field.dialogue_box.Active() || m_fade.active) return;
    }
}

void SceneHost::StepFieldTick(FieldScene& field, u32 held, u32 pressed, u32 repeated, f32 move_x, f32 move_y,
                              f32 look_x, f32 look_y, f64 fixed_dt) {
    SyncPartyPosArray(field, true);
    SnapshotNpcPrevPositions(field);
    if (field.dialogue_box.Active()) {
        StepFieldDialogue(field, repeated, pressed, fixed_dt);
        return;
    }
    if ((pressed & sdk::kInputMenu) != 0u) {
        EnterMenu(menu::CampMenuTab::Item, true);
        return;
    }
    const FieldMap& area = m_current_area != nullptr ? *m_current_area : m_fallback_area;
    if ((pressed & sdk::kInputConfirm) != 0u && TryFieldInteract(field, area)) return;

    const field::FieldInput fi = BuildFieldInput(held, pressed, move_x, move_y, look_x, look_y,
                                                 field.controller.Camera(), m_precision, m_autorun);
    if (fi.personal_action) PlaySfxCue(sfx::kLeaderAction);
    const field::FieldTickReport report = field.controller.Tick(area, fi, m_runtime.Physics());
    if (report.leader_switched) SyncRosterOnLeaderSwitch(*this);
    if (!report.personal_hits.empty()) ApplyPersonalActionHits(*this, field, area, report.personal_hits);
    if (field.dialogue_box.Active()) return;
    SyncPartyPosArray(field, false, fi.dash);
    StepNpcPatrols(field, area, fixed_dt);

    m_render_subhost->scratch.emitter.BeginFrame();
    StepFieldActorScripts(field, area);
    if (!std::holds_alternative<FieldScene>(m_scene) || m_fade.active || field.dialogue_box.Active()) return;
    if (!IsDevRoomArea(field.area_id)) {
        StepFieldScenarioAndArea(field, pressed);
        if (!std::holds_alternative<FieldScene>(m_scene) || m_fade.active || field.dialogue_box.Active()) return;
    }

    CheckFieldPortalsAndMusic(field, area);
    if (m_fade.active || !std::holds_alternative<FieldScene>(m_scene)) return;
    if (!IsDevRoomArea(field.area_id) && report.swirl_completed && !area.units.empty() &&
        m_enhanced.encounter_rate_pct > 0) {
        constexpr u32 kFullEncounterRate = 100u;
        const auto rate_u32 = static_cast<u32>(m_enhanced.encounter_rate_pct);
        const bool trigger =
            rate_u32 >= kFullEncounterRate || m_game_rand.Range(0u, kFullEncounterRate - 1u) < rate_u32;
        if (trigger) TriggerAreaEncounter(*this, area);
    }
}

} // namespace bof3::scene
