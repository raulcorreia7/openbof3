#include <bof3/field_worldmap.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <numbers>

namespace bof3 {

using engine::sim::LuauRuleContext;
using engine::sim::PrototypeDb;
using engine::sim::RuleStage;
using engine::sim::SimWorld;
using engine::sim::Teleported;
using engine::sim::Transform;

void register_field_pipelines(SimWorld& world) {
    register_rpg_pipelines(world);

    auto& action_pipe = world.rules().get_or_create<FieldActionContext>(kPipeFieldAction);
    action_pipe.add_rule("bof3.base_field_actions"_id, RuleStage::Resolve, 10, [](FieldActionContext& ctx, bool&) {
        if (!ctx.target) return;
        const TargetKind tk = ctx.target->kind;
        switch (ctx.action) {
        case FieldActionKind::Slash:
            if (tk == TargetKind::Bush || tk == TargetKind::Switch) {
                ctx.target->activated = true;
                ctx.target->destroyed = (tk == TargetKind::Bush);
                ctx.succeeded = true;
            }
            break;
        case FieldActionKind::Bash:
            if (tk == TargetKind::Tree || tk == TargetKind::Crate) {
                ctx.target->activated = true;
                ctx.succeeded = true;
            }
            break;
        case FieldActionKind::Push:
            if (tk == TargetKind::HeavyRock || tk == TargetKind::Crate) {
                if (std::abs(ctx.direction.x) >= std::abs(ctx.direction.z)) {
                    ctx.target->position.x += std::copysign(1.0f, ctx.direction.x);
                } else {
                    ctx.target->position.z += std::copysign(1.0f, ctx.direction.z);
                }
                ctx.target->activated = true;
                ctx.succeeded = true;
            }
            break;
        case FieldActionKind::Picklock:
            if (tk == TargetKind::LockedDoor) {
                ctx.target->activated = true;
                ctx.succeeded = true;
            }
            break;
        case FieldActionKind::Cannon:
            if (tk == TargetKind::CrackedWall || tk == TargetKind::Crate) {
                ctx.target->activated = true;
                ctx.target->destroyed = true;
                ctx.succeeded = true;
            }
            break;
        case FieldActionKind::Glide:
        case FieldActionKind::Roll:
        case FieldActionKind::Dash:
            ctx.target->activated = true;
            ctx.succeeded = true;
            break;
        }
    });

    (void)world.rules().get_or_create<LuauRuleContext>(kPipeCameraFov);
    (void)world.rules().get_or_create<LuauRuleContext>(kPipeEncounterRoll);
}

// --- RW-11: Area Registry & Portals ---

void AreaRegistry::register_area(AreaDef def) {
    const Str key = def.area_id;
    areas.insert_or_assign(key, std::move(def));
}

void AreaRegistry::sync_custom_areas_from_prototypes(const PrototypeDb& prototypes) {
    if (const auto* proto = prototypes.find("area", "mod_sky_sanctuary")) {
        AreaDef def{};
        def.area_id = proto->id;
        auto num = [&](StrView k, u32 fallback) -> u32 {
            const auto it = proto->numbers.find(Str(k));
            return it == proto->numbers.end() ? fallback : static_cast<u32>(std::llround(it->second));
        };
        def.width = num("width", 48u);
        def.height = num("height", 48u);
        def.walkmesh_cells.assign(static_cast<usize>(def.width) * def.height, 0u);
        register_area(std::move(def));
    }
}

const AreaDef* AreaRegistry::find(StrView area_id) const noexcept {
    const auto it = areas.find(Str(area_id));
    return it == areas.end() ? nullptr : &it->second;
}

bool warp_to_area(SimWorld& world, const AreaRegistry& registry, FieldArea& state, const PartyRoster& roster,
                  StrView dest_area_id, Vec3 spawn_pos) {
    const AreaDef* dest = registry.find(dest_area_id);
    if (!dest) return false;

    state.area_id = dest->area_id;
    state.width = dest->width;
    state.height = dest->height;
    state.player_pos = spawn_pos;

    for (const entt::entity e : roster.active) {
        world.registry().emplace_or_replace<Transform>(e, Transform{spawn_pos});
        world.registry().emplace_or_replace<engine::sim::PrevTransform>(e, engine::sim::PrevTransform{spawn_pos});
        world.registry().emplace_or_replace<Teleported>(e);
    }
    return true;
}

// --- RW-12: Walkmesh, Ladders & Climbing ---

bool is_cell_walkable(const AreaDef& area, u32 cx, u32 cz) noexcept {
    if (cx >= area.width || cz >= area.height) return false;
    if (area.walkmesh_cells.empty()) return true;
    const usize idx = static_cast<usize>(cz) * area.width + cx;
    return idx < area.walkmesh_cells.size() && area.walkmesh_cells[idx] == 0u;
}

void step_ladder_climb(Vec3& actor_pos, LadderClimbState& state, Span<const LadderVolume> ladders, f32 vertical_input,
                       f32 dt) noexcept {
    constexpr f32 kClimbSpeed = 3.0f;
    if (!state.climbing) {
        if (std::abs(vertical_input) < 0.05f) return;
        for (usize i = 0; i < ladders.size(); ++i) {
            const LadderVolume& l = ladders[i];
            const f32 dx = actor_pos.x - l.base_pos.x;
            const f32 dz = actor_pos.z - l.base_pos.z;
            if ((dx * dx + dz * dz) <= (l.radius * l.radius)) {
                state.climbing = true;
                state.ladder_index = i;
                state.progress_y = std::clamp(actor_pos.y - l.base_pos.y, 0.0f, l.height);
                break;
            }
        }
        return;
    }

    if (state.ladder_index >= ladders.size()) {
        state.climbing = false;
        return;
    }
    const LadderVolume& ladder = ladders[state.ladder_index];
    state.progress_y += vertical_input * kClimbSpeed * dt;
    if (state.progress_y >= ladder.height) {
        state.progress_y = ladder.height;
        actor_pos = Vec3{ladder.base_pos.x, ladder.base_pos.y + ladder.height, ladder.base_pos.z};
        state.climbing = false;
    } else if (state.progress_y <= 0.0f) {
        state.progress_y = 0.0f;
        actor_pos = ladder.base_pos;
        state.climbing = false;
    } else {
        actor_pos = Vec3{ladder.base_pos.x, ladder.base_pos.y + state.progress_y, ladder.base_pos.z};
    }
}

// --- RW-13: Party Follower Chain ---

void record_leader_breadcrumb(PartyFollowerChain& chain, Vec3 leader_pos) {
    chain.breadcrumbs.push_front(leader_pos);
    while (chain.breadcrumbs.size() > chain.max_breadcrumbs) {
        chain.breadcrumbs.pop_back();
    }
}

void update_follower_chain(SimWorld& world, const PartyRoster& roster, const PartyFollowerChain& chain) {
    if (chain.breadcrumbs.empty()) return;
    for (usize i = 1; i < roster.active.size(); ++i) {
        const usize sample_idx = std::min(i * chain.spacing_steps, chain.breadcrumbs.size() - 1u);
        world.registry().emplace_or_replace<Transform>(roster.active[i], Transform{chain.breadcrumbs[sample_idx]});
    }
}

bool party_can_switch_leader(const PartyRoster& roster, bool climbing, bool jumping,
                             bool dialogue_or_scene_locked) noexcept {
    return roster.active.size() > 1u && !climbing && !jumping && !dialogue_or_scene_locked;
}

bool switch_party_leader(PartyRoster& roster, usize new_leader_index) {
    if (new_leader_index >= roster.active.size()) return false;
    if (new_leader_index == 0u) return true;
    std::ranges::rotate(roster.active, roster.active.begin() + static_cast<isize>(new_leader_index));
    return true;
}

// --- RW-14: Personal Field Actions ---

bool execute_field_action(SimWorld& world, FieldActionKind action, FieldActionTarget& target, Vec3 direction) {
    FieldActionContext ctx{action, &target, false, direction};
    (void)world.rules().get_or_create<FieldActionContext>(kPipeFieldAction).execute(ctx);
    return ctx.succeeded;
}

// --- RW-15: 120+ fps Widescreen Camera ---

void step_camera_rig(CameraRig& rig, Vec3 follow_target, f32 yaw_delta, f32 zoom_delta, bool cut_snap,
                     f32 dt) noexcept {
    rig.prev_position = rig.position;
    rig.teleported = cut_snap;
    rig.yaw_rad += yaw_delta * dt;
    rig.distance = std::clamp(rig.distance + zoom_delta * dt, 4.0f, 30.0f);

    if (cut_snap) {
        rig.visual_yaw_rad = rig.yaw_rad;
        rig.encounter_zoom_t = rig.encounter_zoom ? 1.0f : 0.0f;
        rig.shake_intensity = 0.0f;
        rig.shake_timer = 0.0f;
        rig.shake_offset = {0.0f, 0.0f};
    } else if (dt > 0.0f) {
        constexpr f32 kTwoPi = 2.0f * std::numbers::pi_v<f32>;
        f32 diff = std::remainder(rig.yaw_rad - rig.visual_yaw_rad, kTwoPi);
        if (std::abs(diff) < 1e-4f) {
            rig.visual_yaw_rad = rig.yaw_rad;
        } else {
            const f32 blend = 1.0f - std::exp(-14.0f * dt);
            rig.visual_yaw_rad += diff * blend;
        }

        const f32 zoom_target = rig.encounter_zoom ? 1.0f : 0.0f;
        const f32 zoom_step = std::min(1.0f, 6.0f * dt);
        rig.encounter_zoom_t += (zoom_target - rig.encounter_zoom_t) * zoom_step;

        if (rig.shake_timer > 0.0f) {
            rig.shake_timer = std::max(0.0f, rig.shake_timer - dt);
            rig.shake_phase += dt * 48.0f;
            const f32 amp = rig.shake_intensity * std::clamp(rig.shake_timer * 5.0f, 0.0f, 1.0f);
            rig.shake_offset = {std::sin(rig.shake_phase) * amp, std::cos(rig.shake_phase * 1.37f) * amp * 0.65f};
        } else {
            rig.shake_intensity = 0.0f;
            rig.shake_offset = {0.0f, 0.0f};
        }
    }

    const f32 eff_dist = rig.distance * (1.0f - 0.35f * rig.encounter_zoom_t);
    rig.target = follow_target;
    const f32 horiz = eff_dist * std::cos(rig.pitch_rad);
    const f32 vert = eff_dist * std::sin(rig.pitch_rad);
    rig.position = Vec3{follow_target.x - std::sin(rig.yaw_rad) * horiz, follow_target.y + vert,
                        follow_target.z - std::cos(rig.yaw_rad) * horiz};
    if (cut_snap) {
        rig.prev_position = rig.position;
    }
}

CameraFrameResult compute_camera_framing(SimWorld& world, const CameraRig& rig, ViewportRect viewport, f32 alpha,
                                         f32 min_world_span) {
    CameraFrameResult out{};
    const f32 w = static_cast<f32>(std::max<u32>(viewport.width, 1u));
    const f32 h = static_cast<f32>(std::max<u32>(viewport.height, 1u));
    out.aspect = w / h;

    // Allow Luau custom camera mods to adjust vertical FOV via RulePipeline!
    LuauRuleContext fov_ctx{};
    fov_ctx.value = static_cast<f64>(rig.base_vfov_deg);
    (void)world.rules().get_or_create<LuauRuleContext>(kPipeCameraFov).execute(fov_ctx);
    f32 vfov_deg = std::clamp(static_cast<f32>(fov_ctx.value), 25.0f, 110.0f);

    // Responsive Hor+ for widescreen and Vert+ for narrow/portrait viewports so neither axis ever clips!
    const f32 min_half_tan = (min_world_span * 0.5f) / std::max(rig.distance, 1.0f);
    f32 half_vtan = std::max(std::tan(glm::radians(vfov_deg * 0.5f)), min_half_tan);
    f32 half_htan = half_vtan * out.aspect;
    if (half_htan < min_half_tan) {
        half_htan = min_half_tan;
        half_vtan = half_htan / out.aspect;
    }

    out.vfov_deg = glm::degrees(2.0f * std::atan(half_vtan));
    out.hfov_deg = glm::degrees(2.0f * std::atan(half_htan));
    out.visible_world_height = 2.0f * rig.distance * half_vtan;
    out.visible_world_width = 2.0f * rig.distance * half_htan;

    const f32 t = rig.teleported ? 1.0f : std::clamp(alpha, 0.0f, 1.0f);
    out.interpolated_pos = glm::mix(rig.prev_position, rig.position, t);
    return out;
}

// --- RW-16: Encounter Zones ---

namespace {

[[nodiscard]] bool name_contains_ci(StrView haystack, StrView needle) noexcept {
    if (needle.empty() || haystack.size() < needle.size()) return false;
    for (usize i = 0; i + needle.size() <= haystack.size(); ++i) {
        bool match = true;
        for (usize j = 0; j < needle.size(); ++j) {
            const auto a = static_cast<unsigned char>(haystack[i + j]);
            const auto b = static_cast<unsigned char>(needle[j]);
            if (std::tolower(a) != std::tolower(b)) {
                match = false;
                break;
            }
        }
        if (match) return true;
    }
    return false;
}

} // namespace

f32 encounter_equipment_multiplier(const SimWorld& world, const PartyRoster& roster,
                                   const ItemCatalog* items) noexcept {
    if (!items) return 1.0f;
    f32 mult = 1.0f;
    bool has_holy_mantle = false;
    bool has_bell_collar = false;
    for (const entt::entity member : roster.active) {
        const auto* stats = world.registry().try_get<ActorStats>(member);
        if (!stats) continue;
        for (const auto& slot : stats->equipment) {
            const ItemDef* def = items->find(slot.item_proto_id);
            if (!def) continue;
            if (!has_holy_mantle &&
                (name_contains_ci(def->id, "holy mantle") || name_contains_ci(def->id, "holy_mantle"))) {
                has_holy_mantle = true;
                mult *= 0.5f;
            }
            if (!has_bell_collar &&
                (name_contains_ci(def->id, "bell collar") || name_contains_ci(def->id, "bell_collar"))) {
                has_bell_collar = true;
                mult *= 2.0f;
            }
        }
    }
    return mult;
}

EncounterRollResult step_encounter_danger(SimWorld& world, EncounterZone& zone, engine::core::RngHub& rng,
                                          f32 distance_walked) {
    if (zone.formations.empty() || distance_walked <= 0.0f) return {};
    zone.danger_accum += distance_walked * zone.danger_per_step;

    LuauRuleContext rctx{};
    rctx.value = static_cast<f64>(zone.danger_accum);
    (void)world.rules().get_or_create<LuauRuleContext>(kPipeEncounterRoll).execute(rctx);
    zone.danger_accum = static_cast<f32>(std::max(0.0, rctx.value));

    if (zone.danger_accum < 1.0f) return {};
    zone.danger_accum = 0.0f;
    const u64 roll = rng.encounter().next_u64();
    const auto idx = static_cast<usize>(roll % zone.formations.size());
    return EncounterRollResult{true, zone.formations[idx]};
}

// --- RW-17..19: Actors ---

entt::entity spawn_field_actor(SimWorld& world, StrView prefab_name, Vec3 pos, ActorLocomotion locomotion,
                               Opt<Interactable> interactable) {
    const entt::entity e = world.registry().create();
    world.registry().emplace<Transform>(e, Transform{pos});
    world.registry().emplace<engine::sim::PrevTransform>(e, engine::sim::PrevTransform{pos});
    world.registry().emplace<engine::sim::Name>(e, engine::sim::Name{StrId{prefab_name}});
    if (!locomotion.has_anchor) {
        locomotion.anchor_pos = pos;
        locomotion.has_anchor = true;
    }
    world.registry().emplace<ActorLocomotion>(e, std::move(locomotion));
    if (interactable.has_value()) {
        world.registry().emplace<Interactable>(e, *interactable);
    }
    return e;
}

void step_actor_locomotion(SimWorld& world, f32 dt, const AreaDef* walkmesh) {
    auto view = world.registry().view<Transform, ActorLocomotion>();
    for (const entt::entity e : view) {
        auto& tf = view.get<Transform>(e);
        auto& loc = view.get<ActorLocomotion>(e);
        if (loc.mode == LocomotionMode::Idle) continue;

        if (loc.pause_remaining > 0.0f) {
            loc.pause_remaining = std::max(0.0f, loc.pause_remaining - dt);
            continue;
        }

        if (loc.mode == LocomotionMode::Wander) {
            if (!loc.has_anchor) {
                loc.anchor_pos = tf.position;
                loc.has_anchor = true;
            }
            loc.timer += dt;
            loc.yaw_rad += 0.5f * dt;
            const Vec3 next{tf.position.x + std::sin(loc.yaw_rad) * loc.speed * dt, tf.position.y,
                            tf.position.z + std::cos(loc.yaw_rad) * loc.speed * dt};
            const f32 dx = next.x - loc.anchor_pos.x;
            const f32 dz = next.z - loc.anchor_pos.z;
            const bool within_radius = (dx * dx + dz * dz) <= (loc.wander_radius * loc.wander_radius);
            const bool cell_ok = walkmesh == nullptr ||
                                 (next.x >= 0.0f && next.z >= 0.0f &&
                                  is_cell_walkable(*walkmesh, static_cast<u32>(next.x), static_cast<u32>(next.z)));
            if (within_radius && cell_ok) {
                tf.position = next;
                loc.facing_override = false;
            } else {
                loc.yaw_rad += std::numbers::pi_v<f32> * 0.75f;
            }
            continue;
        }

        if (loc.waypoints.empty()) continue;
        loc.timer += dt;
        const Vec3 target = loc.waypoints[loc.current_waypoint % loc.waypoints.size()];
        const Vec3 delta = target - tf.position;
        const f32 dist = glm::length(delta);
        const f32 step = loc.speed * dt;
        if (dist <= step || dist < 1e-4f) {
            tf.position = target;
            loc.current_waypoint = (loc.current_waypoint + 1u) % loc.waypoints.size();
            if (loc.current_waypoint == 0 && loc.mode == LocomotionMode::Walk) {
                loc.mode = LocomotionMode::Idle;
            } else if (loc.pause_seconds > 0.0f) {
                loc.pause_remaining = loc.pause_seconds;
            }
        } else {
            tf.position += (delta / dist) * step;
            loc.yaw_rad = std::atan2(delta.x, delta.z);
            loc.facing_override = false;
        }
    }
}

entt::entity probe_interactable(const SimWorld& world, Vec3 actor_pos, Vec3 actor_forward, f32 max_distance) {
    entt::entity best = entt::null;
    f32 best_dist_sq = max_distance * max_distance;
    const f32 fwd_len = std::max(glm::length(actor_forward), 1e-5f);
    const Vec3 fwd = actor_forward / fwd_len;

    auto view = world.registry().view<const Transform, const Interactable>();
    for (const entt::entity e : view) {
        const auto& tf = view.get<const Transform>(e);
        const auto& inter = view.get<const Interactable>(e);
        const Vec3 delta = tf.position - actor_pos;
        const f32 dist_sq = glm::dot(delta, delta);
        const f32 limit = std::min(max_distance, inter.radius);
        if (dist_sq > limit * limit || dist_sq >= best_dist_sq) continue;
        const f32 dist = std::max(std::sqrt(dist_sq), 1e-5f);
        const f32 dot = (fwd.x * delta.x + fwd.z * delta.z) / dist;
        if (dot >= 0.45f) {
            best = e;
            best_dist_sq = dist_sq;
        }
    }
    return best;
}

InteractionResult trigger_interaction(SimWorld& world, entt::entity target, Vec3 push_direction) {
    auto* inter = world.registry().try_get<Interactable>(target);
    auto* tf = world.registry().try_get<Transform>(target);
    if (!inter || !tf) return {};

    inter->triggered = true;
    InteractionResult res{true, inter->proximity_se_id, inter->popup_value, Vec3{0.0f}};
    if (inter->kind == InteractionKind::PushBlock || inter->kind == InteractionKind::Toss) {
        tf->position.x += push_direction.x;
        tf->position.y += push_direction.y;
        tf->position.z += push_direction.z;
        res.pushed_delta = push_direction;
    }
    return res;
}

// --- RW-34: Camp System ---

void enter_camp(CampSession& camp, const FieldArea& area) {
    camp.active = true;
    camp.return_area_id = area.area_id;
    camp.return_pos = area.player_pos;
}

void camp_rest_and_talk(SimWorld& world, CampSession& camp, PartyRoster& roster, StrId talk_id) {
    if (!camp.active) return;
    auto restore = [&](const std::vector<entt::entity>& list) {
        for (const entt::entity e : list) {
            if (auto* st = world.registry().try_get<ActorStats>(e)) {
                full_restore_actor(*st, world.registry().try_get<CharacterProgression>(e));
            }
        }
    };
    restore(roster.active);
    restore(roster.reserve);
    camp.talk_triggers_fired.push_back(talk_id);
}

void camp_save(const SimWorld& world, CampSession& camp, const FieldArea& area, const PartyRoster& roster,
               const Inventory& inv, const SkillInkBank& notes, const DragonGeneBank& genes) {
    if (!camp.active) return;
    camp.last_save = capture_save_diary(world, area, roster, inv, notes, genes);
}

void exit_camp(CampSession& camp, FieldArea& area) {
    if (!camp.active) return;
    area.area_id = camp.return_area_id;
    area.player_pos = camp.return_pos;
    camp.active = false;
}

// --- RW-44: World Map Graph ---

void WorldMapGraph::add_node(WorldMapNode node) {
    const Str key = node.id;
    nodes.insert_or_assign(key, std::move(node));
}

void WorldMapGraph::add_edge(StrView a, StrView b) {
    edges[Str(a)].emplace_back(b);
    edges[Str(b)].emplace_back(a);
}

void WorldMapGraph::unlock_node(StrView id) {
    if (const auto it = nodes.find(Str(id)); it != nodes.end()) {
        it->second.unlocked = true;
        it->second.discovered = true;
    }
}

bool WorldMapGraph::can_travel(StrView dest_id) const noexcept {
    const auto nit = nodes.find(Str(dest_id));
    if (nit == nodes.end() || !nit->second.unlocked) return false;
    const auto eit = edges.find(current_node_id);
    if (eit == edges.end()) return false;
    return std::ranges::any_of(eit->second, [dest_id](const Str& n) { return n == dest_id; });
}

bool WorldMapGraph::travel_to(StrView dest_id) {
    if (!can_travel(dest_id)) return false;
    current_node_id = Str(dest_id);
    return true;
}

std::vector<Str> WorldMapGraph::list_location_guide() const {
    std::vector<Str> out;
    for (const auto& [id, node] : nodes) {
        if (node.discovered) out.push_back(id);
    }
    std::ranges::sort(out);
    return out;
}

} // namespace bof3
