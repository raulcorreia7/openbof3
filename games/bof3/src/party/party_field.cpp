#include "party/party_field.hpp"

#include <bof3/schema/map_geometry.hpp>
#include <bof3/systems/post_battle_recovery.hpp>
#include <bof3/systems/stats.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace bof3 {
using namespace core::literals;
namespace {

constexpr f32 kPi = math::kPi;
constexpr f32 kOctantAngle = kPi * 0.25f;
constexpr f32 kWalkAnimRate = 8.0f;
constexpr f32 kRunAnimRate = 12.0f;
constexpr u32 kWalkFrameCount = 4u;
constexpr f32 kFollowerMoveEpsilonSq = 0.0004f;
constexpr f32 kFollowerCatchupRate = 10.0f;
constexpr f32 kInteractRange = 1.65f;
constexpr f32 kInteractConeDot = 0.1f;
constexpr u64 kSpriteTextureBaseId = 0x300000ULL;
constexpr u64 kSplitMixIncrement = 0x9E3779B97F4A7C15ULL;
constexpr u64 kSplitMixMul1 = 0xBF58476D1CE4E5B9ULL;
constexpr u64 kSplitMixMul2 = 0x94D049BB133111EBULL;
constexpr u32 kKickRollMod = 16u;
constexpr f32 kInvSqrt2 = 0.70710678f;
constexpr u32 kSplitMixShift1 = 30u;
constexpr u32 kSplitMixShift2 = 27u;
constexpr u32 kSplitMixShift3 = 31u;
constexpr i32 kDefaultConditionMax = 10;
constexpr f64 kMaxResistanceVal = 255.0;
constexpr f32 kDefaultColliderRadius = 0.35f;
constexpr f32 kDefaultColliderHeight = 1.2f;
constexpr f32 kDefaultSpriteHeight = 1.6f;
constexpr f32 kFacingLeftThreshold = 0.05f;
constexpr u32 kCharIdGarr = 2u;
constexpr u32 kCharIdTeepo = 3u;
constexpr u32 kCharIdRei = 4u;
constexpr u32 kCharIdMomo = 5u;
constexpr u32 kCharIdPeco = 6u;
constexpr u32 kActionAnimClip = 3u;
constexpr u8 kFacingOctantMask = 7u;

[[nodiscard]] u64 NextRngU64(u64& state) noexcept {
    state += kSplitMixIncrement;
    u64 z = state;
    z = (z ^ (z >> kSplitMixShift1)) * kSplitMixMul1;
    z = (z ^ (z >> kSplitMixShift2)) * kSplitMixMul2;
    return z ^ (z >> kSplitMixShift3);
}

[[nodiscard]] f64 LookupNumber(const sim::PrototypeRecord* rec, StrView key, f64 fallback) noexcept {
    if (rec == nullptr) return fallback;
    const auto it = rec->numbers.find(Str{key});
    return it != rec->numbers.end() ? it->second : fallback;
}

[[nodiscard]] StrView LookupString(const sim::PrototypeRecord* rec, StrView key, StrView fallback) noexcept {
    if (rec == nullptr) return fallback;
    const auto it = rec->strings.find(Str{key});
    return (it != rec->strings.end() && !it->second.empty()) ? StrView{it->second} : fallback;
}

void CopyFixedName(std::array<c8, CharacterIdentity::kNameCapacity>& dst, StrView src) noexcept {
    dst.fill('\0');
    const usize len = std::min(src.size(), dst.size() - 1u);
    if (len > 0u) std::memcpy(dst.data(), src.data(), len);
}

[[nodiscard]] bool SlugInList(Span<const StrView> slugs, StrView target) noexcept {
    return std::ranges::any_of(slugs, [target](StrView item) { return item == target; });
}

void PopulateMemberComponents(entt::registry& reg, entt::entity entity, const PartyMemberSpec& spec,
                              const sim::PrototypeRecord* rec, Vec3 origin, bool is_active, bool is_leader,
                              u32 sprite_count, StrView hero_override) {
    CharacterIdentity id{};
    id.character_id = static_cast<u32>(LookupNumber(rec, "index", static_cast<f64>(spec.character_id)));
    id.slug = core::StrID{spec.slug};
    const StrView display =
        (spec.slug == "ryu" && !hero_override.empty()) ? hero_override : LookupString(rec, "name", spec.slug);
    CopyFixedName(id.name, display);
    id.age_stage = spec.age_stage;
    id.joined = is_active || spec.default_active;
    reg.emplace<CharacterIdentity>(entity, id);

    systems::BaseAttributes base{};
    base.level = std::max<i64>(1, static_cast<i64>(LookupNumber(rec, "level", 1.0)));
    base.max_hp = std::max<i64>(1, static_cast<i64>(LookupNumber(rec, "hp", 1.0)));
    base.max_ap = std::max<i64>(0, static_cast<i64>(LookupNumber(rec, "ap", 0.0)));
    base.power = static_cast<i64>(LookupNumber(rec, "pwr", 0.0));
    base.defense = static_cast<i64>(LookupNumber(rec, "def", 0.0));
    base.agility = static_cast<i64>(LookupNumber(rec, "agl", 0.0));
    base.intelligence = static_cast<i64>(LookupNumber(rec, "intel", 0.0));
    reg.emplace<systems::BaseAttributes>(entity, base);
    reg.emplace<systems::Vitals>(entity, systems::Vitals{.hp = base.max_hp, .ap = base.max_ap});
    reg.emplace<systems::PartyCondition>(
        entity, systems::PartyCondition{0u, 0, kDefaultConditionMax, kDefaultConditionMax, id.joined});

    ElementalAffinity aff{};
    for (usize r = 0u; r < aff.resistance.size(); ++r) {
        const Str key = "resistance_" + std::to_string(r);
        aff.resistance[r] = static_cast<u8>(std::clamp(LookupNumber(rec, key, 2.0), 0.0, kMaxResistanceVal));
    }
    reg.emplace<ElementalAffinity>(entity, aff);

    reg.emplace<Transform3D>(entity, Transform3D{origin, Vec3{1.0f}, 0.0f});
    reg.emplace<Facing>(entity, Facing{PersonalActionRules::kFacingDown, true});
    reg.emplace<Collider>(entity, Collider{kDefaultColliderRadius, kDefaultColliderHeight, true});
    reg.emplace<FieldMotion>(entity);
    reg.emplace<SpriteAnimator>(entity);

    const u64 tex_id = sprite_count > 0u ? (kSpriteTextureBaseId + (spec.sprite_index % sprite_count)) : 0u;
    BillboardSprite sprite{};
    sprite.texture_id = tex_id;
    sprite.size = {1.0f, kDefaultSpriteHeight};
    sprite.pivot = {0.5f, 1.0f};
    sprite.layer = 2u;
    sprite.depth_test = true;
    sprite.depth_write = false;
    sprite.visible = is_active;
    reg.emplace<BillboardSprite>(entity, sprite);

    if (is_leader) {
        reg.emplace<LeaderTag>(entity);
        PartyTrail trail{};
        trail.Reset(origin);
        reg.emplace<PartyTrail>(entity, trail);
    } else if (is_active) {
        reg.emplace<FollowerTag>(entity);
    }
}

void ClearExistingParty(entt::registry& reg, systems::PartyRoster& roster) {
    for (const entt::entity e : roster.active_members) {
        if (reg.valid(e)) reg.destroy(e);
    }
    for (const entt::entity e : roster.reserve_members) {
        if (reg.valid(e)) reg.destroy(e);
    }
    roster.active_members.clear();
    roster.reserve_members.clear();
    roster.leader = entt::null;
}

[[nodiscard]] entt::entity FindActionTarget(const entt::registry& reg, Vec3 origin, u8 facing_dir,
                                            u32& out_placement_id) noexcept {
    const Vec2 fwd = OctantUnitVector(facing_dir);
    f32 best_dist_sq = kInteractRange * kInteractRange;
    entt::entity best = entt::null;
    out_placement_id = 0u;

    const auto check_entity = [&](entt::entity e, const Transform3D& tr, u32 placement_id) {
        const Vec2 delta{tr.position.x - origin.x, tr.position.z - origin.z};
        const f32 dist_sq = delta.x * delta.x + delta.y * delta.y;
        if (dist_sq > best_dist_sq) return;
        if (dist_sq > kFollowerMoveEpsilonSq) {
            const f32 inv = 1.0f / std::sqrt(dist_sq);
            const f32 dot = (delta.x * inv) * fwd.x + (delta.y * inv) * fwd.y;
            if (dot < kInteractConeDot) return;
        }
        best_dist_sq = dist_sq;
        best = e;
        out_placement_id = placement_id;
    };

    for (const auto [e, tr, chest] : reg.view<const Transform3D, const ChestState>().each()) {
        check_entity(e, tr, chest.chest_id);
    }
    for (const auto [e, tr] : reg.view<const Transform3D, const NpcTag>().each()) {
        check_entity(e, tr, static_cast<u32>(entt::to_integral(e)));
    }
    for (const auto [e, tr] : reg.view<const Transform3D, const PropTag>().each()) {
        check_entity(e, tr, static_cast<u32>(entt::to_integral(e)));
    }
    return best;
}

[[nodiscard]] core::StrID ActionIdForForm(CharacterForm form) noexcept {
    switch (form) {
    case CharacterForm::RyuChild:
    case CharacterForm::RyuAdult:
        return "slash"_id;
    case CharacterForm::Rei:
        return "lockpick"_id;
    case CharacterForm::Teepo:
        return "kick"_id;
    case CharacterForm::NinaChild:
    case CharacterForm::NinaAdult:
        return "wings"_id;
    case CharacterForm::Momo:
        return "cannon"_id;
    case CharacterForm::Peco:
        return "headbutt"_id;
    case CharacterForm::Garr:
        return "push"_id;
    case CharacterForm::Whelp:
        return "roar"_id;
    case CharacterForm::None:
        break;
    }
    return {};
}

void ApplyFormActionEffects(PersonalActionOutcome& out, const entt::registry& reg, u32 front_cell_code,
                            u64& rng_state) noexcept {
    const auto profile = PersonalActionRules::ActionProfile(out.form);
    out.action_kind = profile.kind;
    out.action_id = ActionIdForForm(out.form);
    out.triggered = (out.form != CharacterForm::None);

    switch (out.form) {
    case CharacterForm::Rei:
        out.unlocked_lock = (out.target != entt::null);
        break;
    case CharacterForm::Garr:
        out.pushed_block = (out.target != entt::null && reg.all_of<PropTag>(out.target));
        break;
    case CharacterForm::Momo:
        out.projectile_fired = true;
        break;
    case CharacterForm::NinaChild:
    case CharacterForm::NinaAdult:
        out.airborne = true;
        break;
    case CharacterForm::Teepo:
    case CharacterForm::Peco: {
        out.kick_kind = PersonalActionRules::ClassifyKickCell(static_cast<i32>(front_cell_code));
        const u32 roll = static_cast<u32>(NextRngU64(rng_state) % kKickRollMod);
        if (out.kick_kind == PersonalActionRules::KickCellKind::Debris) {
            out.debris_bonus = PersonalActionRules::KickDebrisBonus(roll);
        } else if (out.kick_kind == PersonalActionRules::KickCellKind::BerryTree) {
            out.berry_outcome = PersonalActionRules::KickBerryOutcome(roll);
        }
        break;
    }
    case CharacterForm::RyuChild:
    case CharacterForm::RyuAdult:
    case CharacterForm::Whelp:
    case CharacterForm::None:
        break;
    }
}

} // namespace

Vec2 OctantUnitVector(u8 direction) noexcept {
    // Octant 0 = North-West (-x, -z) stepping clockwise by 45 deg.
    static constexpr std::array<Vec2, 8> kDirs{{
        {-kInvSqrt2, -kInvSqrt2},
        {0.0f, -1.0f},
        {kInvSqrt2, -kInvSqrt2},
        {1.0f, 0.0f},
        {kInvSqrt2, kInvSqrt2},
        {0.0f, 1.0f},
        {-kInvSqrt2, kInvSqrt2},
        {-1.0f, 0.0f},
    }};
    return kDirs[direction & kFacingOctantMask];
}

Facing FacingFromDirection(Vec2 dir_xz, Facing fallback) noexcept {
    const f32 len_sq = dir_xz.x * dir_xz.x + dir_xz.y * dir_xz.y;
    if (len_sq <= kFollowerMoveEpsilonSq) return fallback;
    // Map (-x, -z) -> 0 stepping clockwise by 45 degrees.
    const f32 angle = std::atan2(dir_xz.x, -dir_xz.y);
    const f32 shifted = angle + kPi * 0.25f;
    f32 normalized = std::fmod(shifted, math::kTwoPi);
    if (normalized < 0.0f) normalized += math::kTwoPi;
    const u8 octant = static_cast<u8>(static_cast<u32>(std::lround(normalized / kOctantAngle)) & kFacingOctantMask);
    bool facing_left = fallback.left;
    if (dir_xz.x < -kFacingLeftThreshold) {
        facing_left = true;
    } else if (dir_xz.x > kFacingLeftThreshold) {
        facing_left = false;
    }
    return {octant, facing_left};
}

CharacterForm ResolveCharacterForm(const CharacterIdentity& identity) noexcept {
    switch (identity.character_id) {
    case 0u:
        return identity.age_stage > 0u ? CharacterForm::RyuAdult : CharacterForm::RyuChild;
    case 1u:
        return identity.age_stage > 0u ? CharacterForm::NinaAdult : CharacterForm::NinaChild;
    case kCharIdGarr:
        return CharacterForm::Garr;
    case kCharIdTeepo:
        return CharacterForm::Teepo;
    case kCharIdRei:
        return CharacterForm::Rei;
    case kCharIdMomo:
        return CharacterForm::Momo;
    case kCharIdPeco:
        return CharacterForm::Peco;
    case kWhelpCharacterId:
        return CharacterForm::Whelp;
    default:
        break;
    }
    return CharacterForm::None;
}

usize SpawnPartyFromCatalog(sim::SimWorld& world, GameContext& ctx, Vec3 origin, Span<const StrView> active_slugs) {
    auto& reg = world.Registry();
    ClearExistingParty(reg, ctx.party);

    // Destroy any placeholder leader created before catalog spawn.
    if (ctx.leader != entt::null && reg.valid(ctx.leader)) {
        reg.destroy(ctx.leader);
        ctx.leader = entt::null;
    }

    const u32 sprite_count = ctx.content != nullptr ? static_cast<u32>(ctx.content->sprites.size()) : 0u;
    usize spawned = 0u;
    bool leader_assigned = false;

    for (const auto& spec : kCanonicalPartySpecs) {
        const sim::PrototypeRecord* rec =
            ctx.content != nullptr ? ctx.content->catalog.find(spec.catalog_category, spec.slug) : nullptr;
        const bool is_active = active_slugs.empty() ? spec.default_active : SlugInList(active_slugs, spec.slug);
        const bool is_leader = is_active && !leader_assigned;
        if (is_leader) leader_assigned = true;

        const entt::entity e = reg.create();
        PopulateMemberComponents(reg, e, spec, rec, origin, is_active, is_leader, sprite_count, ctx.session.hero_name);
        (void)systems::AddPartyMember(ctx.party, e, is_active);
        if (is_leader) {
            ctx.leader = e;
            ctx.party.leader = e;
            ctx.session.story.leader = spec.character_id;
        }
        ++spawned;
    }

    ctx.session.player_position = origin;
    return spawned;
}

namespace {

void AdvanceFollowerAnimator(entt::registry& reg, entt::entity member, bool moving, bool leader_running, f64 dt) {
    auto* anim = reg.try_get<SpriteAnimator>(member);
    if (anim == nullptr) return;
    if (!moving) {
        anim->clip_index = 0u;
        anim->frame_index = 0u;
        anim->elapsed = 0.0f;
        return;
    }
    anim->clip_index = leader_running ? 2u : 1u;
    if (anim->playing && dt > 0.0) {
        anim->elapsed += static_cast<f32>(dt) * (leader_running ? kRunAnimRate : kWalkAnimRate);
        anim->frame_index = static_cast<u32>(anim->elapsed) % kWalkFrameCount;
    }
}

void StepFollowerMember(entt::registry& reg, entt::entity member, const PartyTrail& trail, const FieldMap* area,
                        u32 slot, f32 alpha, bool leader_running, f64 dt) {
    Vec3 goal = trail.SampleBehind(slot * kDefaultFollowerTrailSteps);
    if (area != nullptr) {
        goal.y = SampleTerrainHeight(area->width, area->height, area->corner_heights, {goal.x, goal.z});
    }
    auto* tr = reg.try_get<Transform3D>(member);
    if (tr == nullptr) return;
    const Vec2 delta{goal.x - tr->position.x, goal.z - tr->position.z};
    const bool moving = (delta.x * delta.x + delta.y * delta.y) > kFollowerMoveEpsilonSq;

    tr->position.x += delta.x * alpha;
    tr->position.z += delta.y * alpha;
    tr->position.y += (goal.y - tr->position.y) * alpha;

    if (auto* facing = reg.try_get<Facing>(member)) {
        *facing = FacingFromDirection(delta, *facing);
        if (auto* sprite = reg.try_get<BillboardSprite>(member)) sprite->mirror = !facing->left;
    }
    if (auto* motion = reg.try_get<FieldMotion>(member)) {
        motion->velocity = moving ? Vec3{delta.x, 0.0f, delta.y} : Vec3{0.0f};
        motion->running = moving && leader_running;
    }
    AdvanceFollowerAnimator(reg, member, moving, leader_running, dt);
}

[[nodiscard]] u32 SampleFrontCellCode(const FieldMap* area, Vec3 pos, u8 dir, u32 explicit_code) noexcept {
    if (explicit_code != 0u || area == nullptr || area->width == 0u || area->height == 0u) return explicit_code;
    const Vec2 fwd = OctantUnitVector(dir);
    const f32 fx = pos.x + fwd.x;
    const f32 fz = pos.z + fwd.y;
    if (fx < 0.0f || fz < 0.0f || fx >= static_cast<f32>(area->width) || fz >= static_cast<f32>(area->height)) {
        return 0u;
    }
    const usize fidx = usize{static_cast<u32>(std::floor(fz))} * area->width + static_cast<u32>(std::floor(fx));
    if (fidx < area->cell_codes.size()) return area->cell_codes[fidx];
    return fidx < area->tiles.size() ? area->tiles[fidx] : 0u;
}

} // namespace

void UpdatePartyFollowers(sim::SimWorld& world, const GameContext& ctx, const FieldMap* area, f64 dt) {
    auto& reg = world.Registry();
    if (ctx.leader == entt::null || !reg.valid(ctx.leader)) return;
    const auto* trail = reg.try_get<PartyTrail>(ctx.leader);
    const auto* leader_motion = reg.try_get<FieldMotion>(ctx.leader);
    if (trail == nullptr) return;
    const bool leader_running = leader_motion != nullptr && leader_motion->running;
    const f32 alpha = dt > 0.0 ? (1.0f - std::exp(-kFollowerCatchupRate * static_cast<f32>(dt))) : 1.0f;
    u32 slot = 1u;
    for (const entt::entity member : ctx.party.active_members) {
        if (member == ctx.leader || !reg.valid(member)) continue;
        StepFollowerMember(reg, member, *trail, area, slot++, alpha, leader_running, dt);
    }
}

entt::entity CyclePartyLeader(sim::SimWorld& world, GameContext& ctx, i32 step) {
    auto& reg = world.Registry();
    const usize count = ctx.party.active_members.size();
    if (count < 2u || ctx.leader == entt::null || !reg.valid(ctx.leader)) return ctx.leader;

    usize current_idx = 0u;
    for (usize i = 0u; i < count; ++i) {
        if (ctx.party.active_members[i] == ctx.leader) {
            current_idx = i;
            break;
        }
    }
    const i64 n = static_cast<i64>(count);
    const i64 next_raw = (static_cast<i64>(current_idx) + static_cast<i64>(step)) % n;
    const auto next_idx = static_cast<usize>(next_raw < 0 ? next_raw + n : next_raw);
    const entt::entity next_leader = ctx.party.active_members[next_idx];
    if (next_leader == ctx.leader || !reg.valid(next_leader)) return ctx.leader;

    Vec3 origin = ctx.session.player_position;
    if (const auto* old_tr = reg.try_get<Transform3D>(ctx.leader)) origin = old_tr->position;
    PartyTrail preserved{};
    if (const auto* old_trail = reg.try_get<PartyTrail>(ctx.leader)) {
        preserved = *old_trail;
    } else {
        preserved.Reset(origin);
    }

    reg.remove<LeaderTag>(ctx.leader);
    reg.remove<PartyTrail>(ctx.leader);
    reg.emplace_or_replace<FollowerTag>(ctx.leader);

    reg.remove<FollowerTag>(next_leader);
    reg.emplace_or_replace<LeaderTag>(next_leader);
    reg.emplace_or_replace<PartyTrail>(next_leader, preserved);
    if (auto* next_tr = reg.try_get<Transform3D>(next_leader)) next_tr->position = origin;

    (void)systems::SetPartyLeader(ctx.party, next_leader);
    ctx.leader = next_leader;
    ctx.session.player_position = origin;
    if (const auto* id = reg.try_get<CharacterIdentity>(next_leader)) {
        ctx.session.story.leader = id->character_id;
    }
    return next_leader;
}

PersonalActionOutcome PerformPersonalAction(sim::SimWorld& world, GameContext& ctx, const FieldMap* area,
                                            u32 front_cell_code) {
    PersonalActionOutcome out{};
    auto& reg = world.Registry();
    if (ctx.leader == entt::null || !reg.valid(ctx.leader)) return out;
    out.actor = ctx.leader;

    const auto* id = reg.try_get<CharacterIdentity>(ctx.leader);
    const auto* tr = reg.try_get<Transform3D>(ctx.leader);
    const auto* facing = reg.try_get<Facing>(ctx.leader);
    if (id == nullptr || tr == nullptr) return out;

    out.form = ResolveCharacterForm(*id);
    const u8 dir = facing != nullptr ? facing->direction : PersonalActionRules::kFacingDown;
    const u32 cell_code = SampleFrontCellCode(area, tr->position, dir, front_cell_code);
    out.target = FindActionTarget(reg, tr->position, dir, out.placement_id);
    ApplyFormActionEffects(out, reg, cell_code, ctx.rng_state);

    if (auto* anim = reg.try_get<SpriteAnimator>(ctx.leader)) {
        anim->clip_index = kActionAnimClip;
        anim->frame_index = 0u;
        anim->elapsed = 0.0f;
        anim->loop = false;
        anim->playing = true;
    }
    if (out.triggered) {
        world.EventsBus().Emit<InteractionTriggered>(out.actor, out.target, out.placement_id);
    }
    return out;
}

} // namespace bof3
