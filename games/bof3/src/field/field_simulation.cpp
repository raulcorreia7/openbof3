#include "field/field_simulation.hpp"

#include <bof3/map_geometry.hpp>

#include <algorithm>
#include <cmath>

namespace bof3 {
namespace {

constexpr f32 kDefaultWalkSpeed = 3.6f;
constexpr f32 kDefaultRunSpeed = 6.2f;
constexpr f32 kMoveEpsilonSq = 0.0001f;
constexpr f32 kInteractRadius = 1.6f;
constexpr f32 kInteractMinDot = 0.1f;
constexpr f32 kBlockPushDistance = 1.0f;
constexpr f32 kEncounterBaseRollChance = 0.35f;
constexpr u32 kEncounterRollMod = 1000u;
constexpr u32 kEncounterCooldownTicks = 6u;
constexpr u32 kPortalSpawnCooldownTicks = 4u;
constexpr u32 kDefaultChestFlagBank = 1u;
constexpr u64 kPlacementTexBaseId = 0x500000ULL;
constexpr u64 kPlacementOpenTexOffset = 0x100000ULL;
constexpr u64 kSpriteTextureBaseId = 0x300000ULL;
constexpr u64 kSplitMixIncrement = 0x9E3779B97F4A7C15ULL;
constexpr u64 kSplitMixMul1 = 0xBF58476D1CE4E5B9ULL;
constexpr u64 kSplitMixMul2 = 0x94D049BB133111EBULL;

[[nodiscard]] u64 NextRngU64(u64& state) noexcept {
    state += kSplitMixIncrement;
    u64 z = state;
    z = (z ^ (z >> 30u)) * kSplitMixMul1;
    z = (z ^ (z >> 27u)) * kSplitMixMul2;
    return z ^ (z >> 31u);
}

[[nodiscard]] bool HasImage(const sim::RenderImage& img) noexcept {
    const usize bytes = img.view.empty() ? img.rgba.size() : img.view.size();
    return img.width > 0u && img.height > 0u && bytes == usize{img.width} * usize{img.height} * 4u;
}

void MarkFlagBit(std::vector<u64>& flags, u32 bit) {
    const usize word = bit >> 6u;
    if (word >= flags.size()) flags.resize(word + 1u, 0u);
    flags[word] |= (u64{1} << (bit & 63u));
}

[[nodiscard]] Vec2 OctantForward(u8 direction) noexcept {
    static constexpr std::array<Vec2, 8> kDirs{{
        {-0.70710678f, -0.70710678f},
        {0.0f, -1.0f},
        {0.70710678f, -0.70710678f},
        {1.0f, 0.0f},
        {0.70710678f, 0.70710678f},
        {0.0f, 1.0f},
        {-0.70710678f, 0.70710678f},
        {-1.0f, 0.0f},
    }};
    return kDirs[direction & 7u];
}

[[nodiscard]] bool CirclesOverlap(Vec2 a, f32 ra, Vec2 b, f32 rb) noexcept {
    const f32 dx = a.x - b.x;
    const f32 dz = a.y - b.y;
    const f32 sum = ra + rb;
    return (dx * dx + dz * dz) < (sum * sum);
}

[[nodiscard]] bool EntityBlockedBySolid(const entt::registry& reg, entt::entity mover, Vec2 next_xz, f32 mover_radius,
                                        entt::entity& out_blocker) noexcept {
    out_blocker = entt::null;
    for (const auto [e, tr, col] : reg.view<const Transform3D, const Collider>().each()) {
        if (e == mover || !col.solid || reg.all_of<FollowerTag>(e) || reg.all_of<LeaderTag>(e)) continue;
        if (CirclesOverlap(next_xz, mover_radius, {tr.position.x, tr.position.z}, col.radius)) {
            out_blocker = e;
            return true;
        }
    }
    return false;
}

[[nodiscard]] bool TryPushBlock(entt::registry& reg, const FieldMap& area, entt::entity blocker, Vec2 push_dir,
                                u8 facing_direction) {
    const auto* ref = reg.try_get<FieldPlacementRef>(blocker);
    auto* tr = reg.try_get<Transform3D>(blocker);
    const auto* col = reg.try_get<Collider>(blocker);
    if (ref == nullptr || !ref->pushable || tr == nullptr || col == nullptr) return false;

    const f32 step_x = std::abs(push_dir.x) >= std::abs(push_dir.y) ? (push_dir.x >= 0.0f ? 1.0f : -1.0f) : 0.0f;
    const f32 step_z = std::abs(push_dir.y) > std::abs(push_dir.x) ? (push_dir.y >= 0.0f ? 1.0f : -1.0f) : 0.0f;
    const Vec2 from_xz{tr->position.x, tr->position.z};
    const Vec2 dest_xz{from_xz.x + step_x * kBlockPushDistance, from_xz.y + step_z * kBlockPushDistance};
    bool ladder = false;
    if (!CanStepWalkmesh(area, from_xz, dest_xz, facing_direction, ladder)) return false;

    entt::entity hit = entt::null;
    if (EntityBlockedBySolid(reg, blocker, dest_xz, col->radius * 0.9f, hit)) return false;

    tr->position.x = dest_xz.x;
    tr->position.z = dest_xz.y;
    tr->position.y = SampleTerrainHeight(area.width, area.height, area.corner_heights, dest_xz);
    return true;
}

[[nodiscard]] Vec2 ReadCameraMoveVector(const FrameInput& input, const OrbitCamera& camera) noexcept {
    f32 sx = input.move_x;
    f32 sy = input.move_y;
    if ((input.held_mask & openbof::kInputLeft) != 0u) sx -= 1.0f;
    if ((input.held_mask & openbof::kInputRight) != 0u) sx += 1.0f;
    if ((input.held_mask & openbof::kInputUp) != 0u) sy -= 1.0f;
    if ((input.held_mask & openbof::kInputDown) != 0u) sy += 1.0f;
    const f32 len_sq = sx * sx + sy * sy;
    if (len_sq <= kMoveEpsilonSq) return {0.0f, 0.0f};
    const f32 inv = 1.0f / std::sqrt(len_sq);
    sx *= inv;
    sy *= inv;
    // Screen-up (sy < 0) moves along camera.forward.
    const CameraBasis basis = camera.Basis();
    const Vec2 world{
        basis.right.x * sx - basis.forward.x * sy,
        basis.right.y * sx - basis.forward.y * sy,
    };
    const f32 wlen_sq = world.x * world.x + world.y * world.y;
    if (wlen_sq <= kMoveEpsilonSq) return {0.0f, 0.0f};
    const f32 winv = 1.0f / std::sqrt(wlen_sq);
    return {world.x * winv, world.y * winv};
}

[[nodiscard]] entt::entity FindBestInteractable(const entt::registry& reg, Vec3 origin, u8 facing_direction) noexcept {
    const Vec2 fwd = OctantForward(facing_direction);
    f32 best_dist_sq = kInteractRadius * kInteractRadius;
    entt::entity best = entt::null;

    for (const auto [e, tr, ref] : reg.view<const Transform3D, const FieldPlacementRef>().each()) {
        if (ref.kind == PlacementKind::Warp || ref.kind == PlacementKind::Entrance ||
            ref.kind == PlacementKind::Decoration) {
            continue;
        }
        const Vec2 delta{tr.position.x - origin.x, tr.position.z - origin.z};
        const f32 dist_sq = delta.x * delta.x + delta.y * delta.y;
        if (dist_sq > best_dist_sq) continue;
        if (dist_sq > kMoveEpsilonSq) {
            const f32 inv = 1.0f / std::sqrt(dist_sq);
            const f32 dot = (delta.x * inv) * fwd.x + (delta.y * inv) * fwd.y;
            if (dot < kInteractMinDot) continue;
        }
        best_dist_sq = dist_sq;
        best = e;
    }
    return best;
}

void HandleChestOpen(sim::SimWorld& world, GameContext& ctx, entt::entity target, FieldStepResult& result) {
    auto& reg = world.Registry();
    auto* chest = reg.try_get<ChestState>(target);
    if (chest == nullptr || chest->opened) return;
    chest->opened = true;
    MarkFlagBit(ctx.flags, chest->flag_id);
    const u16 story_flag = FieldStory::LocalFlag(kDefaultChestFlagBank, chest->flag_id & 63u);
    if (!std::ranges::contains(ctx.session.story.conditions, story_flag)) {
        ctx.session.story.conditions.push_back(story_flag);
    }
    if (chest->money > 0u) {
        ctx.inventory.currency += static_cast<i64>(chest->money);
    }
    if (chest->item_proto_id != 0u && chest->quantity > 0u) {
        const core::StrID item_id{chest->item_proto_id};
        (void)systems::AddStack(ctx.inventory, item_id, static_cast<i64>(chest->quantity));
    }
    if (const auto* ref = reg.try_get<FieldPlacementRef>(target)) {
        if (auto* sprite = reg.try_get<BillboardSprite>(target); sprite != nullptr && ref->opened_texture_id != 0u) {
            sprite->texture_id = ref->opened_texture_id;
        }
    }
    world.EventsBus().Emit<ChestOpened>(chest->chest_id, chest->item_proto_id, chest->quantity, chest->money);
    result.opened_chest = true;
    result.interacted = true;
}

void HandleConfirmInteraction(sim::SimWorld& world, GameContext& ctx, FieldState& state, FieldStepResult& result) {
    if (state.interact_cooldown_ticks > 0u || ctx.leader == entt::null) return;
    auto& reg = world.Registry();
    const auto* tr = reg.try_get<Transform3D>(ctx.leader);
    const auto* facing = reg.try_get<Facing>(ctx.leader);
    if (tr == nullptr) return;
    const u8 dir = facing != nullptr ? facing->direction : PersonalActionRules::kFacingDown;
    const entt::entity target = FindBestInteractable(reg, tr->position, dir);
    if (target == entt::null) return;
    const auto* ref = reg.try_get<FieldPlacementRef>(target);
    if (ref == nullptr) return;

    state.interact_cooldown_ticks = kEncounterCooldownTicks;
    if (ref->kind == PlacementKind::Chest) {
        HandleChestOpen(world, ctx, target, result);
        return;
    }
    world.EventsBus().Emit<InteractionTriggered>(ctx.leader, target, ref->placement_id);
    result.interacted = true;
    if (ref->kind == PlacementKind::Shop) {
        world.EventsBus().Emit<ShopOpened>(ref->store_index);
        result.shop_opened = true;
    } else if (ref->kind == PlacementKind::Inn) {
        world.EventsBus().Emit<InnRested>(ref->inn_cost);
        result.inn_rested = true;
    } else if (ref->message_index.has_value()) {
        world.EventsBus().Emit<DialogueStarted>(state.active_area_index, *ref->message_index);
    }
}

void CheckPortals(sim::SimWorld& world, GameContext& ctx, FieldState& state, Vec2 pos_xz, FieldStepResult& result) {
    if (state.portal_cooldown_ticks > 0u) return;
    const auto& reg = world.Registry();
    for (const auto [e, tr, portal] : reg.view<const Transform3D, const PortalTrigger>().each()) {
        (void)e;
        const f32 dx = std::abs(pos_xz.x - tr.position.x);
        const f32 dz = std::abs(pos_xz.y - tr.position.z);
        if (dx <= portal.half_extent.x && dz <= portal.half_extent.y) {
            state.portal_cooldown_ticks = kPortalSpawnCooldownTicks;
            world.EventsBus().Emit<PortalEntered>(portal.target_area, portal.destination, portal.return_to_previous);
            const u32 target_area =
                portal.return_to_previous ? ctx.session.return_point.area_index : portal.target_area;
            const Vec2 spawn = portal.return_to_previous ? ctx.session.return_point.position : portal.destination;
            world.EventsBus().Emit<AreaRequested>(target_area, spawn, !portal.return_to_previous);
            result.portal_entered = true;
            return;
        }
    }
}

void EvaluateAreaStoryTriggers(GameContext& ctx, const FieldState& state, Vec2 next_xz, FieldStepResult& result) {
    std::array<u8, 8> flag_bytes{};
    for (usize i = 0u; i < flag_bytes.size(); ++i) {
        const u64 word = ctx.flags.empty() ? 0u : ctx.flags[0];
        flag_bytes[i] = static_cast<u8>((word >> (i * 8u)) & 0xffu);
    }
    const u32 room = ctx.session.story.room.value_or(0u);
    const auto mine =
        state.mine_triggers.Test(state.active_area_index, room, static_cast<i32>(std::floor(next_xz.x)), flag_bytes);
    if (mine.script_active || mine.scene != 0u) {
        result.story_trigger_hit = true;
        result.triggered_scene = mine.scene;
        return;
    }
    const u64 flag_word = ctx.flags.empty() ? 0u : ctx.flags[0];
    const auto woods =
        WoodsTriggers::Test(state.woods_triggers.rules, {state.active_area_index, next_xz.x, next_xz.y, -1, flag_word});
    if (woods.script_active || woods.scene != 0u) {
        result.story_trigger_hit = true;
        result.triggered_scene = woods.scene;
    }
}

void UpdateMusicAndEncounters(sim::SimWorld& world, GameContext& ctx, FieldState& state, const FieldMap& area,
                              Vec2 pos_xz, f32 distance_moved, FieldStepResult& result) {
    if (const MusicZone* zone = area.Zone(pos_xz); zone != nullptr) {
        const u32 track = zone->Track(ctx.session.story, ctx.session.chapter);
        if (track != state.active_music_track) {
            state.active_music_track = track;
            result.music_changed = true;
        }
        state.active_encounter_rate = zone->encounter_rate;
    } else {
        state.active_encounter_rate = 0u;
    }

    const f32 rate_scale = std::max(0.0f, ctx.session.config.encounter_rate_scale);
    if (distance_moved <= 0.0f || state.active_encounter_rate == 0u || rate_scale <= 0.0f || state.encounter_pending) {
        return;
    }
    state.encounter_step_accum += distance_moved * rate_scale;
    if (state.encounter_step_accum < state.encounter_threshold) return;
    state.encounter_step_accum -= state.encounter_threshold;

    const u64 roll = NextRngU64(ctx.rng_state) % kEncounterRollMod;
    const f32 normalized = static_cast<f32>(roll) / static_cast<f32>(kEncounterRollMod);
    const f32 chance =
        std::clamp(kEncounterBaseRollChance * static_cast<f32>(state.active_encounter_rate) * 0.25f, 0.05f, 1.0f);
    if (normalized <= chance) {
        const u32 slot =
            area.formations.empty() ? 0u : static_cast<u32>(NextRngU64(ctx.rng_state) % area.formations.size());
        state.encounter_pending = true;
        world.EventsBus().Emit<BattleStarted>(state.active_area_index, slot, false, false, false);
        result.battle_started = true;
    }
}

void UpdateLeaderVisuals(entt::registry& reg, entt::entity leader, bool moving, bool dash, f64 dt) {
    if (auto* motion = reg.try_get<FieldMotion>(leader)) {
        motion->running = moving && dash;
    }
    if (auto* anim = reg.try_get<SpriteAnimator>(leader)) {
        anim->clip_index = moving ? (dash ? 2u : 1u) : 0u;
        if (moving && dt > 0.0) {
            anim->elapsed += static_cast<f32>(dt) * (dash ? 12.0f : 8.0f);
            anim->frame_index = static_cast<u32>(anim->elapsed) % 4u;
            anim->loop = true;
            anim->playing = true;
        } else if (!moving) {
            anim->frame_index = 0u;
            anim->elapsed = 0.0f;
        }
    }
}

} // namespace

void ClearAreaEntities(sim::SimWorld& world, FieldState& state) {
    auto& reg = world.Registry();
    for (const entt::entity e : state.area_entities) {
        if (reg.valid(e)) reg.destroy(e);
    }
    state.area_entities.clear();
}

usize SpawnAreaEntities(sim::SimWorld& world, FieldState& state, const FieldMap& area, const FieldStory& story,
                        u32 area_index) {
    ClearAreaEntities(world, state);
    state.active_area_index = area_index;
    state.ResetArea();

    auto& reg = world.Registry();
    usize count = 0u;
    for (const auto& p : area.placements) {
        if (!p.Active(story, area)) continue;
        const entt::entity e = reg.create();
        const f32 y = SampleTerrainHeight(area.width, area.height, area.corner_heights, p.position);
        reg.emplace<Transform3D>(e, Transform3D{{p.position.x, y, p.position.y}, Vec3{1.0f}, 0.0f});
        reg.emplace<Facing>(e, Facing{p.direction, p.facing_left});

        const u64 closed_tex = HasImage(p.image) ? (kPlacementTexBaseId + (u64{area_index} << 16u) + p.id)
                                                 : (kSpriteTextureBaseId + p.sprite);
        const u64 open_tex =
            HasImage(p.opened) ? (kPlacementTexBaseId + kPlacementOpenTexOffset + (u64{area_index} << 16u) + p.id) : 0u;

        FieldPlacementRef ref{};
        ref.placement_id = p.id;
        ref.kind = p.kind;
        ref.message_index = p.message_index;
        ref.store_index = p.value;
        ref.inn_cost = p.value;
        ref.blocks_walk = p.blocks_walk;
        ref.pushable = (p.kind == PlacementKind::Decoration && p.blocks_walk);
        ref.closed_texture_id = closed_tex;
        ref.opened_texture_id = open_tex;
        reg.emplace<FieldPlacementRef>(e, ref);

        if (p.kind == PlacementKind::Warp) {
            reg.emplace<PortalTag>(e);
            const Vec2 half{p.half_extent.x > 0.0f ? p.half_extent.x : 0.5f,
                            p.half_extent.y > 0.0f ? p.half_extent.y : 0.5f};
            reg.emplace<PortalTrigger>(e, PortalTrigger{p.id, p.value, half, p.destination, p.return_to_previous});
        } else if (p.kind == PlacementKind::Chest) {
            reg.emplace<ChestTag>(e);
            const bool already_opened = story.Test(FieldStory::LocalFlag(kDefaultChestFlagBank, p.id & 63u),
                                                   area.initial_chapter, story.room.value_or(0u));
            reg.emplace<ChestState>(e, ChestState{p.id, p.id, p.item_proto_id, 1u, p.value, already_opened});
            reg.emplace<Collider>(e, Collider{0.4f, 0.9f, true});
            reg.emplace<BillboardSprite>(e, BillboardSprite{(already_opened && open_tex != 0u) ? open_tex : closed_tex,
                                                            {0.9f, 0.9f},
                                                            {0.5f, 1.0f},
                                                            {0.0f, 0.0f},
                                                            {1.0f, 1.0f},
                                                            {1.0f, 1.0f, 1.0f, 1.0f},
                                                            2u,
                                                            0u,
                                                            !p.facing_left,
                                                            true,
                                                            false,
                                                            false,
                                                            true});
        } else if (p.kind == PlacementKind::Actor || p.kind == PlacementKind::Shop || p.kind == PlacementKind::Inn) {
            reg.emplace<NpcTag>(e);
            reg.emplace<Collider>(e, Collider{0.35f, 1.2f, p.blocks_walk});
            reg.emplace<SpriteAnimator>(e);
            reg.emplace<BillboardSprite>(e, BillboardSprite{closed_tex,
                                                            {1.0f, 1.55f},
                                                            {0.5f, 1.0f},
                                                            {0.0f, 0.0f},
                                                            {1.0f, 1.0f},
                                                            {1.0f, 1.0f, 1.0f, 1.0f},
                                                            2u,
                                                            0u,
                                                            !p.facing_left,
                                                            true,
                                                            false,
                                                            false,
                                                            true});
        } else if (p.kind == PlacementKind::Decoration || p.kind == PlacementKind::Gene) {
            reg.emplace<PropTag>(e);
            if (p.blocks_walk) reg.emplace<Collider>(e, Collider{0.45f, 1.0f, true});
            if (HasImage(p.image)) {
                reg.emplace<BillboardSprite>(e, BillboardSprite{closed_tex,
                                                                {1.0f, 1.2f},
                                                                {0.5f, 1.0f},
                                                                {0.0f, 0.0f},
                                                                {1.0f, 1.0f},
                                                                {1.0f, 1.0f, 1.0f, 1.0f},
                                                                2u,
                                                                0u,
                                                                false,
                                                                true,
                                                                false,
                                                                false,
                                                                true});
            }
        }
        state.area_entities.push_back(e);
        ++count;
    }
    return count;
}

CellFlags SampleCellFlags(const FieldMap& area, i32 cell_x, i32 cell_z) noexcept {
    if (cell_x < 0 || cell_z < 0) return CellFlags::Blocked;
    const u32 ux = static_cast<u32>(cell_x);
    const u32 uz = static_cast<u32>(cell_z);
    if (ux >= area.width || uz >= area.height) return CellFlags::Blocked;
    const usize idx = usize{uz} * area.width + ux;
    if (idx < area.cell_flags.size()) return area.cell_flags[idx];
    if (idx < area.tiles.size()) return DecodeCellCodeFlags(area.tiles[idx]);
    return CellFlags::None;
}

bool CanStepWalkmesh(const FieldMap& area, Vec2 from_xz, Vec2 to_xz, u8 facing_direction, bool& out_ladder) noexcept {
    out_ladder = false;
    if (area.width == 0u || area.height == 0u) return true;
    if (to_xz.x < 0.0f || to_xz.y < 0.0f || to_xz.x >= static_cast<f32>(area.width) ||
        to_xz.y >= static_cast<f32>(area.height)) {
        return false;
    }
    const i32 from_x = static_cast<i32>(std::floor(from_xz.x));
    const i32 from_z = static_cast<i32>(std::floor(from_xz.y));
    const i32 to_x = static_cast<i32>(std::floor(to_xz.x));
    const i32 to_z = static_cast<i32>(std::floor(to_xz.y));
    const CellFlags from_flags = SampleCellFlags(area, from_x, from_z);
    const CellFlags to_flags = SampleCellFlags(area, to_x, to_z);

    if (HasFlag(to_flags, CellFlags::Ladder)) {
        if (IsLadderFacingAllowed(to_flags, facing_direction)) {
            out_ladder = true;
            return true;
        }
        return false;
    }
    if (HasFlag(to_flags, CellFlags::Blocked)) return false;
    if (HasFlag(to_flags, CellFlags::SplitLayer) && !IsSplitLayerPassable(from_flags, to_flags)) return false;

    const f32 from_h = SampleTerrainHeight(area.width, area.height, area.corner_heights, from_xz);
    const f32 to_h = SampleTerrainHeight(area.width, area.height, area.corner_heights, to_xz);
    if (HasFlag(to_flags, CellFlags::Ledge)) {
        const auto cell_height = [&](i32 cx, i32 cz) noexcept -> f32 {
            const usize idx = usize{static_cast<u32>(cz)} * area.width + static_cast<u32>(cx);
            if (idx >= area.corner_heights.size()) return 0.0f;
            const auto& c = area.corner_heights[idx];
            return (c[0] + c[1] + c[2] + c[3]) * 0.25f;
        };
        return (cell_height(to_x, to_z) - cell_height(from_x, from_z)) <= kMaxStepRiseTiles;
    }
    const TerrainStepSample step =
        SampleTerrainStep(area.width, area.height, area.corner_heights, to_xz, facing_direction);
    if (step.TooHigh() && (to_h - from_h) > kMaxStepRiseTiles) return false;
    return true;
}

FieldStepResult StepField(sim::SimWorld& world, GameContext& ctx, OrbitCamera& camera, FieldState& state,
                          const FieldMap& area, f64 dt) {
    FieldStepResult result{};
    if (state.push_cooldown_ticks > 0u) --state.push_cooldown_ticks;
    if (state.interact_cooldown_ticks > 0u) --state.interact_cooldown_ticks;
    if (state.portal_cooldown_ticks > 0u) --state.portal_cooldown_ticks;

    auto& reg = world.Registry();
    const u32 pressed = ctx.input.pressed_mask;

    if ((pressed & openbof::kInputLeader) != 0u) {
        const entt::entity prev = ctx.leader;
        const entt::entity next = CyclePartyLeader(world, ctx, 1);
        result.leader_cycled = (next != prev && next != entt::null);
    }

    Vec3 leader_pos = ctx.session.player_position;
    if (ctx.leader != entt::null && reg.valid(ctx.leader)) {
        if (const auto* tr = reg.try_get<Transform3D>(ctx.leader)) leader_pos = tr->position;
    }
    camera.Update(dt, pressed, leader_pos);
    ctx.session.camera_yaw_deg = camera.CurrentYawDegrees();
    ctx.session.camera_cut_epoch = camera.CutEpoch();

    if ((pressed & openbof::kInputAction) != 0u && ctx.leader != entt::null) {
        const auto* facing = reg.try_get<Facing>(ctx.leader);
        const Vec2 fwd = OctantForward(facing != nullptr ? facing->direction : PersonalActionRules::kFacingDown);
        const u32 front_x = static_cast<u32>(std::max(0.0f, std::floor(leader_pos.x + fwd.x)));
        const u32 front_z = static_cast<u32>(std::max(0.0f, std::floor(leader_pos.z + fwd.y)));
        const usize fidx = usize{front_z} * area.width + front_x;
        const u32 cell_code = fidx < area.tiles.size() ? area.tiles[fidx] : 0u;
        result.personal_action = PerformPersonalAction(world, ctx, &area, cell_code);
        if (result.personal_action.unlocked_lock && result.personal_action.target != entt::null) {
            if (auto* ref = reg.try_get<FieldPlacementRef>(result.personal_action.target)) ref->locked = false;
        }
        if (result.personal_action.pushed_block && result.personal_action.target != entt::null) {
            const u8 dir = facing != nullptr ? facing->direction : PersonalActionRules::kFacingDown;
            result.pushed_block = TryPushBlock(reg, area, result.personal_action.target, fwd, dir);
        }
    }

    const Vec2 move_dir = ReadCameraMoveVector(ctx.input, camera);
    const bool wants_move = (move_dir.x * move_dir.x + move_dir.y * move_dir.y) > kMoveEpsilonSq;
    const bool dash = ctx.session.config.autorun ^ ((ctx.input.held_mask & openbof::kInputCancel) != 0u);
    f32 distance_moved = 0.0f;

    if (wants_move && ctx.leader != entt::null && reg.valid(ctx.leader) && dt > 0.0) {
        auto* tr = reg.try_get<Transform3D>(ctx.leader);
        auto* facing = reg.try_get<Facing>(ctx.leader);
        const auto* col = reg.try_get<Collider>(ctx.leader);
        const auto* motion = reg.try_get<FieldMotion>(ctx.leader);
        if (tr != nullptr) {
            const Facing next_facing = FacingFromDirection(move_dir, facing != nullptr ? *facing : Facing{});
            if (facing != nullptr) *facing = next_facing;
            if (auto* sprite = reg.try_get<BillboardSprite>(ctx.leader)) sprite->mirror = !next_facing.left;

            const f32 walk_spd = motion != nullptr ? motion->walk_speed : kDefaultWalkSpeed;
            const f32 run_spd = motion != nullptr ? motion->run_speed : kDefaultRunSpeed;
            const f32 speed = dash ? run_spd : walk_spd;
            const f32 step_len = speed * static_cast<f32>(dt);
            const Vec2 from_xz{tr->position.x, tr->position.z};
            const Vec2 next_xz{from_xz.x + move_dir.x * step_len, from_xz.y + move_dir.y * step_len};
            const f32 radius = col != nullptr ? col->radius : 0.35f;

            bool on_ladder = false;
            const bool walk_ok = CanStepWalkmesh(area, from_xz, next_xz, next_facing.direction, on_ladder);
            entt::entity blocker = entt::null;
            const bool entity_blocked = walk_ok && EntityBlockedBySolid(reg, ctx.leader, next_xz, radius, blocker);

            if (entity_blocked && state.push_cooldown_ticks == 0u &&
                TryPushBlock(reg, area, blocker, move_dir, next_facing.direction)) {
                result.pushed_block = true;
                state.push_cooldown_ticks = kEncounterCooldownTicks;
            }
            if (walk_ok && !entity_blocked) {
                tr->position.x = next_xz.x;
                tr->position.z = next_xz.y;
                tr->position.y = SampleTerrainHeight(area.width, area.height, area.corner_heights, next_xz);
                distance_moved = step_len;
                state.on_ladder = on_ladder;
                result.moved = true;
                result.dashed = dash;
                result.climbed_ladder = on_ladder;
                ++state.step_count;
                if (auto* trail = reg.try_get<PartyTrail>(ctx.leader)) trail->Push(tr->position);
            }
            leader_pos = tr->position;
            ctx.session.player_position = leader_pos;
        }
    }

    if (ctx.leader != entt::null && reg.valid(ctx.leader)) {
        UpdateLeaderVisuals(reg, ctx.leader, result.moved, dash, dt);
    }
    UpdatePartyFollowers(world, ctx, &area, dt);

    if ((pressed & openbof::kInputConfirm) != 0u) {
        HandleConfirmInteraction(world, ctx, state, result);
    }
    CheckPortals(world, ctx, state, {leader_pos.x, leader_pos.z}, result);
    if (result.moved) {
        EvaluateAreaStoryTriggers(ctx, state, {leader_pos.x, leader_pos.z}, result);
    }
    UpdateMusicAndEncounters(world, ctx, state, area, {leader_pos.x, leader_pos.z}, distance_moved, result);
    return result;
}

} // namespace bof3
