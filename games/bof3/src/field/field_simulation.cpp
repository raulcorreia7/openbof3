#include "field/field_simulation.hpp"

#include <bof3/schema/map_geometry.hpp>

#include "scripting/formula_bridge.hpp"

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
constexpr f32 kBlockPushRadiusScale = 0.9f;
constexpr f32 kEncounterBaseRollChance = 0.35f;
constexpr f32 kEncounterRateQuarter = 0.25f;
constexpr f32 kEncounterMinChance = 0.05f;
constexpr u32 kEncounterRollMod = 1000u;
constexpr u32 kEncounterCooldownTicks = 6u;
constexpr u32 kPortalSpawnCooldownTicks = 4u;
constexpr u32 kDefaultChestFlagBank = 1u;
constexpr u32 kFlagBitMask = 63u;
constexpr u32 kFlagWordShift = 6u;
constexpr u32 kByteShift = 8u;
constexpr u32 kByteMask = 0xFFu;
constexpr usize kRgbaBytesPerPixel = 4u;
constexpr u32 kAreaTexShift = 16u;
constexpr u64 kPlacementTexBaseId = 0x500000ULL;
constexpr u64 kPlacementOpenTexOffset = 0x100000ULL;
constexpr u64 kSpriteTextureBaseId = 0x300000ULL;
constexpr u64 kSplitMixIncrement = 0x9E3779B97F4A7C15ULL;
constexpr u64 kSplitMixMul1 = 0xBF58476D1CE4E5B9ULL;
constexpr u64 kSplitMixMul2 = 0x94D049BB133111EBULL;
constexpr u32 kSplitMixShift1 = 30u;
constexpr u32 kSplitMixShift2 = 27u;
constexpr u32 kSplitMixShift3 = 31u;
constexpr f32 kChestHalfRadius = 0.4f;
constexpr f32 kChestHeight = 0.9f;
constexpr f32 kNpcRadius = 0.35f;
constexpr f32 kNpcColliderHeight = 1.2f;
constexpr f32 kNpcBillboardHeight = 1.55f;
constexpr f32 kPropRadius = 0.45f;
constexpr f32 kWalkAnimRate = 8.0f;
constexpr f32 kDashAnimRate = 12.0f;
constexpr u32 kAnimFrameCount = 4u;
constexpr f32 kQuarterSum = 0.25f;
constexpr f32 kNpcReachEpsilon = 0.05f;
constexpr u16 kTalkRefSetupFlag = 0x8000u;
constexpr u16 kTalkRefSystemFlag = 0x2000u;
constexpr u16 kTalkRefIndexMask = 0x0FFFu;
constexpr u16 kGateAlwaysOn = 0x4001u;
constexpr u16 kGateAlwaysOff = 0x4000u;
constexpr u16 kGateLocalNegMin = 0x2000u;
constexpr u16 kGateLocalNegMax = 0x4000u;
constexpr u32 kGateLocalBankMask = 31u;
constexpr u32 kGateLocalHighShift = 6u;
constexpr u8 kScriptEndOp = 0x00u;
constexpr u8 kScriptWalkStart = 0x10u;
constexpr u8 kScriptWalkEnd = 0x4Fu;
constexpr u8 kScriptWaitStart = 0x50u;
constexpr u8 kScriptWaitEnd = 0x5Fu;
constexpr u8 kScriptLoopOp = 0x03u;
constexpr u8 kScriptDirMask = 0x07u;
constexpr u8 kScriptWaitBaseTicks = 8u;
constexpr f32 kScriptStepDist = 0.08f;

[[nodiscard]] u64 NextRngU64(u64& state) noexcept {
    state += kSplitMixIncrement;
    u64 z = state;
    z = (z ^ (z >> kSplitMixShift1)) * kSplitMixMul1;
    z = (z ^ (z >> kSplitMixShift2)) * kSplitMixMul2;
    return z ^ (z >> kSplitMixShift3);
}

[[nodiscard]] bool HasImage(const sim::RenderImage& img) noexcept {
    const usize bytes = img.view.empty() ? img.rgba.size() : img.view.size();
    return img.width > 0u && img.height > 0u && bytes == usize{img.width} * usize{img.height} * kRgbaBytesPerPixel;
}

void MarkFlagBit(std::vector<u64>& flags, u32 bit) {
    const usize word = bit >> kFlagWordShift;
    if (word >= flags.size()) flags.resize(word + 1u, 0u);
    flags[word] |= (u64{1} << (bit & kFlagBitMask));
}

[[nodiscard]] bool PatchGateMatches(const FieldStory& story, u16 gate, u32 initial_chapter, u32 room) noexcept {
    if (gate == kGateAlwaysOn) return true;
    if (gate == kGateAlwaysOff) return false;
    if (gate >= kGateLocalNegMin && gate < kGateLocalNegMax) {
        const u32 bank = ((gate >> kByteShift) & kGateLocalBankMask) + ((gate & kByteMask) >> kGateLocalHighShift);
        return !story.Test(FieldStory::LocalFlag(bank, gate & kFlagBitMask), initial_chapter, room);
    }
    return story.Test(gate, initial_chapter, room);
}

void ApplyFieldCellPatch(const CellPatch& patch, const FieldMap& area, const FieldStory& story, u32 room,
                         FieldState& state) noexcept {
    if (patch.x >= area.width || patch.y >= area.height) return;
    const bool active = PatchGateMatches(story, patch.gate, area.initial_chapter, room);
    if (!active && !patch.has_false_branch) return;
    const usize idx = usize{patch.y} * area.width + patch.x;
    state.patched_flags[idx] = active ? patch.flags : patch.false_flags;
    const bool has_corners = active ? patch.has_corners : patch.false_has_corners;
    if (has_corners && idx < state.patched_heights.size()) {
        state.patched_heights[idx] = active ? patch.corners : patch.false_corners;
    }
}

void SyncFieldCellPatches(const FieldMap& area, const FieldStory& story, FieldState& state) {
    if (area.cell_patches.empty() || area.width == 0u || area.height == 0u) {
        state.has_cell_patches = false;
        return;
    }
    const usize count = usize{area.width} * usize{area.height};
    state.patched_flags.assign(count, CellFlags::None);
    for (usize i = 0u; i < count; ++i) {
        if (i < area.cell_flags.size())
            state.patched_flags[i] = area.cell_flags[i];
        else if (i < area.tiles.size())
            state.patched_flags[i] = DecodeCellCodeFlags(area.tiles[i]);
    }
    state.patched_heights.assign(area.corner_heights.begin(),
                                 area.corner_heights.begin() +
                                     static_cast<isize>(std::min(count, area.corner_heights.size())));
    const u32 room = story.room.value_or(0u);
    for (const auto& patch : area.cell_patches) {
        ApplyFieldCellPatch(patch, area, story, room, state);
    }
    state.has_cell_patches = true;
}

[[nodiscard]] f32 SampleFieldHeight(const FieldMap& area, const FieldState* state, Vec2 pos_xz,
                                    CellFlags flags) noexcept {
    if (HasFlag(flags, CellFlags::SplitLayer) && !area.lifted_corner_heights.empty()) {
        return SampleTerrainHeight(area.width, area.height, area.lifted_corner_heights, pos_xz);
    }
    if (state != nullptr && state->has_cell_patches && !state->patched_heights.empty()) {
        return SampleTerrainHeight(area.width, area.height, state->patched_heights, pos_xz);
    }
    return SampleTerrainHeight(area.width, area.height, area.corner_heights, pos_xz);
}

[[nodiscard]] CellFlags SamplePatchedFlags(const FieldMap& area, const FieldState* state, i32 cx, i32 cz) noexcept {
    if (state == nullptr || !state->has_cell_patches) return SampleCellFlags(area, cx, cz);
    if (cx < 0 || cz < 0) return CellFlags::Blocked;
    const u32 ux = static_cast<u32>(cx);
    const u32 uz = static_cast<u32>(cz);
    if (ux >= area.width || uz >= area.height) return CellFlags::Blocked;
    const usize idx = usize{uz} * area.width + ux;
    return idx < state->patched_flags.size() ? state->patched_flags[idx] : CellFlags::None;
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

    f32 step_x = 0.0f;
    f32 step_z = 0.0f;
    if (std::abs(push_dir.x) >= std::abs(push_dir.y)) {
        step_x = push_dir.x >= 0.0f ? 1.0f : -1.0f;
    } else {
        step_z = push_dir.y >= 0.0f ? 1.0f : -1.0f;
    }
    const Vec2 from_xz{tr->position.x, tr->position.z};
    const Vec2 dest_xz{from_xz.x + step_x * kBlockPushDistance, from_xz.y + step_z * kBlockPushDistance};
    bool ladder = false;
    if (!CanStepWalkmesh(area, from_xz, dest_xz, facing_direction, ladder)) return false;

    entt::entity out_blocker = entt::null;
    if (EntityBlockedBySolid(reg, blocker, dest_xz, col->radius * kBlockPushRadiusScale, out_blocker)) return false;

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
    const CameraBasis basis = camera.Basis();
    const Vec2 world{basis.right.x * sx - basis.forward.x * sy, basis.right.y * sx - basis.forward.y * sy};
    const f32 wlen_sq = world.x * world.x + world.y * world.y;
    if (wlen_sq <= kMoveEpsilonSq) return {0.0f, 0.0f};
    const f32 winv = 1.0f / std::sqrt(wlen_sq);
    return {world.x * winv, world.y * winv};
}

[[nodiscard]] entt::entity FindBestInteractable(const entt::registry& reg, Vec3 origin, u8 facing_direction) noexcept {
    const Vec2 fwd = OctantUnitVector(facing_direction);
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
    const u16 story_flag = FieldStory::LocalFlag(kDefaultChestFlagBank, chest->flag_id & kFlagBitMask);
    if (!std::ranges::contains(ctx.session.story.conditions, story_flag)) {
        ctx.session.story.conditions.push_back(story_flag);
    }
    if (chest->money > 0u) ctx.inventory.currency += static_cast<i64>(chest->money);
    if (chest->item_proto_id != 0u && chest->quantity > 0u) {
        (void)systems::AddStack(ctx.inventory, core::StrID{chest->item_proto_id}, static_cast<i64>(chest->quantity));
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

[[nodiscard]] bool ResolveTalkDialogue(const FieldPlacementRef& ref, const FieldMap& area, u32 area_index,
                                       u32& out_area, usize& out_msg) noexcept {
    if (ref.talk_ref != Placement::kNoTalkRef) {
        if ((ref.talk_ref & kTalkRefSetupFlag) != 0u) {
            const usize idx = ref.talk_ref & kTalkRefIndexMask;
            if (idx < area.setup_lists.size() && !area.setup_lists[idx].empty()) {
                out_area = area_index;
                out_msg = area.setup_lists[idx][0];
                return out_msg < area.messages.size();
            }
        } else if ((ref.talk_ref & kTalkRefSystemFlag) != 0u) {
            out_area = kSystemMessageAreaSentinel;
            out_msg = ref.talk_ref & kTalkRefIndexMask;
            return true;
        } else if (ref.talk_ref < area.messages.size()) {
            out_area = area_index;
            out_msg = ref.talk_ref;
            return true;
        }
    }
    if (ref.message_index.has_value()) {
        out_area = area_index;
        out_msg = *ref.message_index;
        return true;
    }
    return false;
}

void HandleConfirmInteraction(sim::SimWorld& world, GameContext& ctx, FieldState& state, const FieldMap& area,
                              FieldStepResult& result) {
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
    if (auto* npc_tr = reg.try_get<Transform3D>(target)) {
        if (auto* npc_face = reg.try_get<Facing>(target)) {
            *npc_face = FacingFromDirection({tr->position.x - npc_tr->position.x, tr->position.z - npc_tr->position.z},
                                            *npc_face);
        }
    }
    world.EventsBus().Emit<InteractionTriggered>(ctx.leader, target, ref->placement_id);
    result.interacted = true;
    if (ref->kind == PlacementKind::Shop) {
        world.EventsBus().Emit<ShopOpened>(ref->store_index);
        result.shop_opened = true;
    } else if (ref->kind == PlacementKind::Inn) {
        world.EventsBus().Emit<InnRested>(ref->inn_cost);
        result.inn_rested = true;
    } else {
        u32 msg_area = state.active_area_index;
        usize msg_idx = 0u;
        if (ResolveTalkDialogue(*ref, area, state.active_area_index, msg_area, msg_idx)) {
            world.EventsBus().Emit<DialogueStarted>(msg_area, msg_idx);
        }
    }
}

void CheckPortals(sim::SimWorld& world, GameContext& ctx, FieldState& state, Vec2 pos_xz, FieldStepResult& result) {
    if (state.portal_cooldown_ticks > 0u) return;
    const auto& reg = world.Registry();
    for (const auto [e, tr, portal] : reg.view<const Transform3D, const PortalTrigger>().each()) {
        (void)e;
        if (std::abs(pos_xz.x - tr.position.x) <= portal.half_extent.x &&
            std::abs(pos_xz.y - tr.position.z) <= portal.half_extent.y) {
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
    constexpr usize kFlagByteCount = 8u;
    std::array<u8, kFlagByteCount> flag_bytes{};
    const u64 flag_word = ctx.flags.empty() ? 0u : ctx.flags[0];
    for (usize i = 0u; i < flag_bytes.size(); ++i) {
        flag_bytes[i] = static_cast<u8>((flag_word >> (i * kByteShift)) & kByteMask);
    }
    const u32 room = ctx.session.story.room.value_or(0u);
    const auto mine =
        state.mine_triggers.Test(state.active_area_index, room, static_cast<i32>(std::floor(next_xz.x)), flag_bytes);
    if (mine.script_active || mine.scene != 0u) {
        result.story_trigger_hit = true;
        result.triggered_scene = mine.scene;
        return;
    }
    const auto woods =
        WoodsTriggers::Test(state.woods_triggers.rules, {state.active_area_index, next_xz.x, next_xz.y, -1, flag_word});
    if (woods.script_active || woods.scene != 0u) {
        result.story_trigger_hit = true;
        result.triggered_scene = woods.scene;
    }
}

[[nodiscard]] u32 PickWeightedFormation(const FieldMap& area, u64& rng_state) noexcept {
    if (area.formations.empty()) return 0u;
    if (area.formation_weights.size() != area.formations.size()) {
        return static_cast<u32>(NextRngU64(rng_state) % area.formations.size());
    }
    u64 total_weight = 0u;
    for (const u32 w : area.formation_weights) total_weight += w;
    if (total_weight == 0u) return static_cast<u32>(NextRngU64(rng_state) % area.formations.size());
    u64 pick = NextRngU64(rng_state) % total_weight;
    for (usize i = 0u; i < area.formation_weights.size(); ++i) {
        if (pick < area.formation_weights[i]) return static_cast<u32>(i);
        pick -= area.formation_weights[i];
    }
    return static_cast<u32>(area.formations.size() - 1u);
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
    state.encounter_progress.steps += static_cast<u32>(std::max(1.0f, distance_moved * kWalkAnimRate));
    state.encounter_step_accum += distance_moved * rate_scale;
    if (state.encounter_step_accum < state.encounter_threshold) return;
    state.encounter_step_accum -= state.encounter_threshold;
    const f32 normalized =
        static_cast<f32>(NextRngU64(ctx.rng_state) % kEncounterRollMod) / static_cast<f32>(kEncounterRollMod);
    const f32 base_chance =
        std::clamp(kEncounterBaseRollChance * static_cast<f32>(state.active_encounter_rate) * kEncounterRateQuarter,
                   kEncounterMinChance, 1.0f);
    const f32 chance = std::clamp(
        static_cast<f32>(scripting::EvaluateFieldEncounterRate(&world.Rules(), base_chance, ctx.leader)), 0.0f, 1.0f);
    if (normalized <= chance) {
        const u32 slot = PickWeightedFormation(area, ctx.rng_state);
        state.last_encounter_slot = slot;
        state.encounter_pending = true;
        world.EventsBus().Emit<BattleStarted>(state.active_area_index, slot, false, false, false);
        result.battle_started = true;
    }
}

void UpdateLeaderVisuals(entt::registry& reg, entt::entity leader, bool moving, bool dash, f64 dt) {
    if (auto* motion = reg.try_get<FieldMotion>(leader)) motion->running = moving && dash;
    if (auto* anim = reg.try_get<SpriteAnimator>(leader)) {
        if (!moving) {
            anim->clip_index = 0u;
            anim->frame_index = 0u;
            anim->elapsed = 0.0f;
        } else {
            anim->clip_index = dash ? 2u : 1u;
            if (dt > 0.0) {
                anim->elapsed += static_cast<f32>(dt) * (dash ? kDashAnimRate : kWalkAnimRate);
                anim->frame_index = static_cast<u32>(anim->elapsed) % kAnimFrameCount;
                anim->loop = true;
                anim->playing = true;
            }
        }
    }
}

void StepNpcScript(entt::registry& reg, FieldNpcRuntime& runner, const FieldMap& area, const FieldState& state) {
    if (runner.wait_ticks > 0u) {
        --runner.wait_ticks;
        return;
    }
    if (runner.pc >= runner.script_program.size()) return;
    const u8 op = runner.script_program[runner.pc++];
    if (op == kScriptEndOp || op == kScriptLoopOp) {
        runner.pc = 0u;
        return;
    }
    if (op >= kScriptWaitStart && op <= kScriptWaitEnd) {
        runner.wait_ticks = static_cast<u16>(kScriptWaitBaseTicks + (op - kScriptWaitStart));
        return;
    }
    if (op >= kScriptWalkStart && op <= kScriptWalkEnd) {
        const u8 dir = op & kScriptDirMask;
        const Vec2 fwd = OctantUnitVector(dir);
        if (auto* face = reg.try_get<Facing>(runner.entity)) *face = Facing{dir, fwd.x < 0.0f};
        if (auto* tr = reg.try_get<Transform3D>(runner.entity)) {
            const Vec2 next{tr->position.x + fwd.x * kScriptStepDist, tr->position.z + fwd.y * kScriptStepDist};
            bool ladder = false;
            if (CanStepWalkmesh(area, {tr->position.x, tr->position.z}, next, dir, ladder)) {
                tr->position.x = next.x;
                tr->position.z = next.y;
                tr->position.y =
                    SampleFieldHeight(area, &state, next,
                                      SamplePatchedFlags(area, &state, static_cast<i32>(std::floor(next.x)),
                                                         static_cast<i32>(std::floor(next.y))));
            }
        }
    }
}

void AdvanceNpcWaypoint(FieldNpcRuntime& runner) noexcept {
    runner.pause_accum = runner.pause_seconds;
    if (runner.route_loops) {
        runner.waypoint_idx = (runner.waypoint_idx + 1u) % runner.waypoints.size();
        return;
    }
    if (!runner.paces || runner.waypoints.size() <= 1u) return;
    if (!runner.reverse && runner.waypoint_idx + 1u >= runner.waypoints.size())
        runner.reverse = true;
    else if (runner.reverse && runner.waypoint_idx == 0u)
        runner.reverse = false;
    runner.waypoint_idx = runner.reverse ? (runner.waypoint_idx - 1u) : (runner.waypoint_idx + 1u);
}

void StepNpcRoute(entt::registry& reg, FieldNpcRuntime& runner, const FieldMap& area, const FieldState& state, f64 dt) {
    if (runner.waypoints.empty() || runner.speed <= 0.0f || dt <= 0.0) return;
    if (runner.pause_accum > 0.0f) {
        runner.pause_accum -= static_cast<f32>(dt);
        return;
    }
    auto* tr = reg.try_get<Transform3D>(runner.entity);
    if (tr == nullptr) return;
    const Vec2 goal = runner.waypoints[runner.waypoint_idx];
    const Vec2 delta{goal.x - tr->position.x, goal.y - tr->position.z};
    const f32 dist = std::sqrt(delta.x * delta.x + delta.y * delta.y);
    if (dist <= kNpcReachEpsilon) {
        AdvanceNpcWaypoint(runner);
        return;
    }
    const f32 move = std::min(dist, runner.speed * static_cast<f32>(dt));
    const Vec2 dir{delta.x / dist, delta.y / dist};
    tr->position.x += dir.x * move;
    tr->position.z += dir.y * move;
    const CellFlags flags = SamplePatchedFlags(area, &state, static_cast<i32>(std::floor(tr->position.x)),
                                               static_cast<i32>(std::floor(tr->position.z)));
    tr->position.y = SampleFieldHeight(area, &state, {tr->position.x, tr->position.z}, flags);
    if (auto* face = reg.try_get<Facing>(runner.entity)) *face = FacingFromDirection(dir, *face);
}

void StepNpcRunners(entt::registry& reg, FieldState& state, const FieldMap& area, f64 dt) {
    for (auto& runner : state.npc_runners) {
        if (!reg.valid(runner.entity)) continue;
        if (!runner.script_program.empty())
            StepNpcScript(reg, runner, area, state);
        else
            StepNpcRoute(reg, runner, area, state, dt);
    }
}

void AttachPlacementVisuals(entt::registry& reg, entt::entity e, const Placement& p, const FieldMap& area,
                            const FieldStory& story, u64 closed_tex, u64 open_tex) {
    constexpr Vec2 kDefaultPortalHalf{0.5f, 0.5f};
    constexpr Vec2 kChestSize{0.9f, 0.9f};
    constexpr Vec2 kNpcSize{1.0f, kNpcBillboardHeight};
    constexpr Vec2 kPropSize{1.0f, kNpcColliderHeight};
    constexpr Vec2 kPivotBottom{0.5f, 1.0f};
    constexpr Vec4 kWhite{1.0f, 1.0f, 1.0f, 1.0f};
    if (p.kind == PlacementKind::Warp) {
        reg.emplace<PortalTag>(e);
        const Vec2 half{p.half_extent.x > 0.0f ? p.half_extent.x : kDefaultPortalHalf.x,
                        p.half_extent.y > 0.0f ? p.half_extent.y : kDefaultPortalHalf.y};
        reg.emplace<PortalTrigger>(e, PortalTrigger{p.id, p.value, half, p.destination, p.return_to_previous});
    } else if (p.kind == PlacementKind::Chest) {
        reg.emplace<ChestTag>(e);
        const bool opened = story.Test(FieldStory::LocalFlag(kDefaultChestFlagBank, p.id & kFlagBitMask),
                                       area.initial_chapter, story.room.value_or(0u));
        reg.emplace<ChestState>(e, ChestState{p.id, p.id, p.item_proto_id, 1u, p.value, opened});
        reg.emplace<Collider>(e, Collider{kChestHalfRadius, kChestHeight, true});
        reg.emplace<BillboardSprite>(e, BillboardSprite{(opened && open_tex != 0u) ? open_tex : closed_tex,
                                                        kChestSize,
                                                        kPivotBottom,
                                                        {0.0f, 0.0f},
                                                        {1.0f, 1.0f},
                                                        kWhite,
                                                        2u,
                                                        0u,
                                                        !p.facing_left,
                                                        true,
                                                        false,
                                                        false,
                                                        true});
    } else if (p.kind == PlacementKind::Actor || p.kind == PlacementKind::Shop || p.kind == PlacementKind::Inn) {
        reg.emplace<NpcTag>(e);
        reg.emplace<Collider>(e, Collider{kNpcRadius, kNpcColliderHeight, p.blocks_walk});
        reg.emplace<SpriteAnimator>(e);
        reg.emplace<BillboardSprite>(e, BillboardSprite{closed_tex,
                                                        kNpcSize,
                                                        kPivotBottom,
                                                        {0.0f, 0.0f},
                                                        {1.0f, 1.0f},
                                                        kWhite,
                                                        2u,
                                                        0u,
                                                        !p.facing_left,
                                                        true,
                                                        false,
                                                        false,
                                                        true});
    } else if (p.kind == PlacementKind::Decoration || p.kind == PlacementKind::Gene) {
        reg.emplace<PropTag>(e);
        if (p.blocks_walk) reg.emplace<Collider>(e, Collider{kPropRadius, 1.0f, true});
        if (HasImage(p.image)) {
            reg.emplace<BillboardSprite>(e, BillboardSprite{closed_tex,
                                                            kPropSize,
                                                            kPivotBottom,
                                                            {0.0f, 0.0f},
                                                            {1.0f, 1.0f},
                                                            kWhite,
                                                            2u,
                                                            0u,
                                                            false,
                                                            true,
                                                            false,
                                                            false,
                                                            true});
        }
    }
}

void HandleFieldActionPress(sim::SimWorld& world, GameContext& ctx, const FieldMap& area, Vec3 leader_pos,
                            FieldStepResult& result) {
    auto& reg = world.Registry();
    const auto* facing = reg.try_get<Facing>(ctx.leader);
    const u8 dir = facing != nullptr ? facing->direction : PersonalActionRules::kFacingDown;
    const Vec2 fwd = OctantUnitVector(dir);
    const u32 front_x = static_cast<u32>(std::max(0.0f, std::floor(leader_pos.x + fwd.x)));
    const u32 front_z = static_cast<u32>(std::max(0.0f, std::floor(leader_pos.z + fwd.y)));
    const usize fidx = usize{front_z} * area.width + front_x;
    u32 cell_code = 0u;
    if (fidx < area.cell_codes.size())
        cell_code = area.cell_codes[fidx];
    else if (fidx < area.tiles.size())
        cell_code = area.tiles[fidx];
    result.personal_action = PerformPersonalAction(world, ctx, &area, cell_code);
    if (result.personal_action.unlocked_lock && result.personal_action.target != entt::null) {
        if (auto* ref = reg.try_get<FieldPlacementRef>(result.personal_action.target)) ref->locked = false;
    }
    if (result.personal_action.pushed_block && result.personal_action.target != entt::null) {
        result.pushed_block = TryPushBlock(reg, area, result.personal_action.target, fwd, dir);
    }
}

void CommitLeaderStep(entt::registry& reg, GameContext& ctx, FieldState& state, const FieldMap& area, Transform3D& tr,
                      Vec2 next_xz, f32 step_len, bool dash, bool on_ladder, f32& out_distance,
                      FieldStepResult& result) {
    tr.position.x = next_xz.x;
    tr.position.z = next_xz.y;
    const CellFlags dest_flags = SamplePatchedFlags(area, &state, static_cast<i32>(std::floor(next_xz.x)),
                                                    static_cast<i32>(std::floor(next_xz.y)));
    tr.position.y = SampleFieldHeight(area, &state, next_xz, dest_flags);
    out_distance = step_len;
    state.on_ladder = on_ladder;
    result.moved = true;
    result.dashed = dash;
    result.climbed_ladder = on_ladder;
    ++state.step_count;
    if (auto* trail = reg.try_get<PartyTrail>(ctx.leader)) trail->Push(tr.position);
}

void StepLeaderMovement(sim::SimWorld& world, GameContext& ctx, FieldState& state, const FieldMap& area, Vec2 move_dir,
                        bool dash, f64 dt, f32& out_distance, Vec3& io_leader_pos, FieldStepResult& result) {
    auto& reg = world.Registry();
    auto* tr = reg.try_get<Transform3D>(ctx.leader);
    auto* facing = reg.try_get<Facing>(ctx.leader);
    const auto* col = reg.try_get<Collider>(ctx.leader);
    const auto* motion = reg.try_get<FieldMotion>(ctx.leader);
    if (tr == nullptr) return;
    const Facing next_facing = FacingFromDirection(move_dir, facing != nullptr ? *facing : Facing{});
    if (facing != nullptr) *facing = next_facing;
    if (auto* sprite = reg.try_get<BillboardSprite>(ctx.leader)) sprite->mirror = !next_facing.left;
    f32 base_speed = dash ? kDefaultRunSpeed : kDefaultWalkSpeed;
    if (motion != nullptr) base_speed = dash ? motion->run_speed : motion->walk_speed;
    const f32 speed = static_cast<f32>(scripting::EvaluateFieldMoveSpeed(&world.Rules(), base_speed, ctx.leader));
    const f32 step_len = speed * static_cast<f32>(dt);
    const Vec2 from_xz{tr->position.x, tr->position.z};
    const Vec2 next_xz{from_xz.x + move_dir.x * step_len, from_xz.y + move_dir.y * step_len};
    bool on_ladder = false;
    const bool walk_ok = CanStepWalkmesh(area, from_xz, next_xz, next_facing.direction, on_ladder);
    entt::entity blocker = entt::null;
    const bool blocked =
        walk_ok && EntityBlockedBySolid(reg, ctx.leader, next_xz, col != nullptr ? col->radius : kNpcRadius, blocker);
    if (blocked && state.push_cooldown_ticks == 0u &&
        TryPushBlock(reg, area, blocker, move_dir, next_facing.direction)) {
        result.pushed_block = true;
        state.push_cooldown_ticks = kEncounterCooldownTicks;
    }
    if (walk_ok && !blocked) {
        CommitLeaderStep(reg, ctx, state, area, *tr, next_xz, step_len, dash, on_ladder, out_distance, result);
    }
    io_leader_pos = tr->position;
    ctx.session.player_position = io_leader_pos;
}

} // namespace

void ClearAreaEntities(sim::SimWorld& world, FieldState& state) {
    auto& reg = world.Registry();
    for (const entt::entity e : state.area_entities) {
        if (reg.valid(e)) reg.destroy(e);
    }
    state.area_entities.clear();
    state.npc_runners.clear();
}

usize SpawnAreaEntities(sim::SimWorld& world, FieldState& state, const FieldMap& area, const FieldStory& story,
                        u32 area_index) {
    ClearAreaEntities(world, state);
    state.active_area_index = area_index;
    state.ResetArea();
    SyncFieldCellPatches(area, story, state);
    auto& reg = world.Registry();
    usize count = 0u;
    for (const auto& p : area.placements) {
        if (!p.Active(story, area)) continue;
        const entt::entity e = reg.create();
        const f32 y = SampleFieldHeight(area, &state, p.position,
                                        SamplePatchedFlags(area, &state, static_cast<i32>(std::floor(p.position.x)),
                                                           static_cast<i32>(std::floor(p.position.y))));
        reg.emplace<Transform3D>(e, Transform3D{{p.position.x, y, p.position.y}, Vec3{1.0f}, 0.0f});
        reg.emplace<Facing>(e, Facing{p.direction, p.facing_left});
        const u64 closed_tex = HasImage(p.image) ? (kPlacementTexBaseId + (u64{area_index} << kAreaTexShift) + p.id)
                                                 : (kSpriteTextureBaseId + p.sprite);
        const u64 open_tex =
            HasImage(p.opened)
                ? (kPlacementTexBaseId + kPlacementOpenTexOffset + (u64{area_index} << kAreaTexShift) + p.id)
                : 0u;
        reg.emplace<FieldPlacementRef>(
            e, FieldPlacementRef{p.id, p.kind, p.message_index, p.talk_ref, p.value, p.value, p.blocks_walk,
                                 p.kind == PlacementKind::Decoration && p.blocks_walk, false, closed_tex, open_tex});
        AttachPlacementVisuals(reg, e, p, area, story, closed_tex, open_tex);
        if (!p.script_program.empty() || !p.waypoints.empty()) {
            state.npc_runners.push_back(FieldNpcRuntime{e, p.id, p.script_program, 0u, 0u, p.waypoints, 0u, p.speed,
                                                        p.pause_seconds, 0.0f, p.route_loops, p.paces, false});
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

[[nodiscard]] static f32 CellAvgHeight(const FieldMap& area, i32 cx, i32 cz) noexcept {
    constexpr usize kCorner3 = 3u;
    const usize idx = usize{static_cast<u32>(cz)} * area.width + static_cast<u32>(cx);
    if (idx >= area.corner_heights.size()) return 0.0f;
    const auto& c = area.corner_heights[idx];
    return (c[0] + c[1] + c[2] + c[kCorner3]) * kQuarterSum;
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
        out_ladder = IsLadderFacingAllowed(to_flags, facing_direction);
        return out_ladder;
    }
    if (HasFlag(to_flags, CellFlags::Blocked)) return false;
    if (HasFlag(to_flags, CellFlags::SplitLayer) && !IsSplitLayerPassable(from_flags, to_flags)) return false;
    if (HasFlag(to_flags, CellFlags::Ledge)) {
        return (CellAvgHeight(area, to_x, to_z) - CellAvgHeight(area, from_x, from_z)) <= kMaxStepRiseTiles;
    }
    const f32 from_h = SampleTerrainHeight(area.width, area.height, area.corner_heights, from_xz);
    const f32 to_h = SampleTerrainHeight(area.width, area.height, area.corner_heights, to_xz);
    const TerrainStepSample step =
        SampleTerrainStep(area.width, area.height, area.corner_heights, to_xz, facing_direction);
    return !step.TooHigh() || (to_h - from_h) <= kMaxStepRiseTiles;
}

namespace {

void DecrementFieldCooldowns(FieldState& state) noexcept {
    if (state.push_cooldown_ticks > 0u) --state.push_cooldown_ticks;
    if (state.interact_cooldown_ticks > 0u) --state.interact_cooldown_ticks;
    if (state.portal_cooldown_ticks > 0u) --state.portal_cooldown_ticks;
}

[[nodiscard]] Vec3 ReadLeaderPos(const entt::registry& reg, const GameContext& ctx) noexcept {
    if (ctx.leader != entt::null && reg.valid(ctx.leader)) {
        if (const auto* tr = reg.try_get<Transform3D>(ctx.leader)) return tr->position;
    }
    return ctx.session.player_position;
}

} // namespace

FieldStepResult StepField(sim::SimWorld& world, GameContext& ctx, OrbitCamera& camera, FieldState& state,
                          const FieldMap& area, f64 dt) {
    FieldStepResult result{};
    DecrementFieldCooldowns(state);
    SyncFieldCellPatches(area, ctx.session.story, state);
    auto& reg = world.Registry();
    const u32 pressed = ctx.input.pressed_mask;
    if ((pressed & openbof::kInputLeader) != 0u) {
        const entt::entity prev = ctx.leader;
        result.leader_cycled = CyclePartyLeader(world, ctx, 1) != prev && ctx.leader != entt::null;
    }
    Vec3 leader_pos = ReadLeaderPos(reg, ctx);
    camera.Update(dt, pressed, leader_pos);
    ctx.session.camera_yaw_deg = camera.CurrentYawDegrees();
    ctx.session.camera_cut_epoch = camera.CutEpoch();
    if ((pressed & openbof::kInputAction) != 0u && ctx.leader != entt::null) {
        HandleFieldActionPress(world, ctx, area, leader_pos, result);
    }
    const Vec2 move_dir = ReadCameraMoveVector(ctx.input, camera);
    const bool wants_move = (move_dir.x * move_dir.x + move_dir.y * move_dir.y) > kMoveEpsilonSq;
    const bool dash = ctx.session.config.autorun ^ ((ctx.input.held_mask & openbof::kInputCancel) != 0u);
    f32 distance_moved = 0.0f;
    if (wants_move && ctx.leader != entt::null && dt > 0.0) {
        StepLeaderMovement(world, ctx, state, area, move_dir, dash, dt, distance_moved, leader_pos, result);
    }
    if (ctx.leader != entt::null) UpdateLeaderVisuals(reg, ctx.leader, result.moved, dash, dt);
    StepNpcRunners(reg, state, area, dt);
    UpdatePartyFollowers(world, ctx, &area, dt);
    if ((pressed & openbof::kInputConfirm) != 0u) HandleConfirmInteraction(world, ctx, state, area, result);
    CheckPortals(world, ctx, state, {leader_pos.x, leader_pos.z}, result);
    if (result.moved) EvaluateAreaStoryTriggers(ctx, state, {leader_pos.x, leader_pos.z}, result);
    UpdateMusicAndEncounters(world, ctx, state, area, {leader_pos.x, leader_pos.z}, distance_moved, result);
    return result;
}

} // namespace bof3
