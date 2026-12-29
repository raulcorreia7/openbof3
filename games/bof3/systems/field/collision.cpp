#include <bof3/assets/schema/content.hpp>
#include <bof3/systems/field/controller.hpp>
#include <engine/sim/physics.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <utility>

namespace bof3::field {
namespace {

constexpr u8 kFacingMask = 7u;
constexpr f64 kAnalogDeadzone = 1e-4;
constexpr f64 kMaxSubstepLength = 0.125;
constexpr f64 kMoveEpsilon = 1e-9;
constexpr f64 kMinPushDistance = 1e-8;
constexpr u32 kWallResolvePasses = 2u;
constexpr f32 kPhysicsHalfHeight = 0.9f;
constexpr f32 kMinWarpHalfExtent = 0.5f;
constexpr f32 kFallbackWarpTriggerDistSq = 0.64f;
constexpr f32 kMinDynamicBlockerRadius = 0.25f;
constexpr f64 kStaticBlockerMinHalf = 0.35;
constexpr usize kCornerCount = 4u;
constexpr f64 kOctantStepRad = std::numbers::pi_v<f64> / 4.0;
constexpr f64 kTwoPiF64 = 2.0 * std::numbers::pi_v<f64>;

constexpr std::array<Vec2, 8> kFacingDirVec{{
    {-1.0f, -1.0f},
    {0.0f, -1.0f},
    {1.0f, -1.0f},
    {1.0f, 0.0f},
    {1.0f, 1.0f},
    {0.0f, 1.0f},
    {-1.0f, 1.0f},
    {-1.0f, 0.0f},
}};

[[nodiscard]] bool InAreaBounds(const FieldMap& area, i32 cx, i32 cz) noexcept {
    return cx >= 0 && cz >= 0 && std::cmp_less(cx, area.width) && std::cmp_less(cz, area.height);
}

[[nodiscard]] u8 HeadingToFacing8(f64 dx, f64 dz) noexcept {
    constexpr std::array<u8, 8> kOctantToFacing{3u, 4u, 5u, 6u, 7u, 0u, 1u, 2u};
    f64 angle = std::atan2(dz, dx);
    if (angle < 0.0) angle += kTwoPiF64;
    const auto octant = static_cast<usize>(std::llround(angle / kOctantStepRad)) & kFacingMask;
    return kOctantToFacing[octant];
}

[[nodiscard]] CellFlags FlagsAt(const FieldMap& area, i32 x, i32 z) noexcept {
    if (!InAreaBounds(area, x, z)) return CellFlags::Blocked;
    const usize index = static_cast<usize>(z) * area.width + static_cast<usize>(x);
    if (index < area.cell_flags.size()) return area.cell_flags[index];
    return index < area.cell_codes.size() ? DecodeCellCodeFlags(area.cell_codes[index]) : CellFlags::None;
}

} // namespace

// Both movement modes use the same facing, layer and height checks. Ladder
// and bridge cells carry the obstacle bit even on their traversable side.
bool CanEnterCell(const FieldMap& area, const PartyMemberRuntime& actor, i32 x, i32 z, i32 max_step) noexcept {
    const auto flags = FlagsAt(area, x, z);
    const i32 from_x = ::core::math::FloorI32(actor.position.x);
    const i32 from_z = ::core::math::FloorI32(actor.position.z);
    const auto from = FlagsAt(area, from_x, from_z);
    if (HasFlag(flags, CellFlags::Ladder)) {
        return (x == from_x && z == from_z) || !HasFlag(flags, CellFlags::LadderFacingMask) ||
               IsLadderFacingAllowed(flags, actor.facing) || IsLadderClimbUpAllowed(flags, actor.facing);
    }
    if (HasFlag(flags, CellFlags::SplitLayer)) {
        if (!IsSplitLayerPassable(from, flags)) return false;
    } else if (HasFlag(flags, CellFlags::Blocked)) {
        return false;
    }
    if (HasFlag(flags, CellFlags::Ledge) || HasFlag(flags, CellFlags::SplitLayer)) {
        const i32 height = FieldController::SampleCellHeightFixed(area, x, z, actor.height_fixed);
        return static_cast<i64>(height) - actor.height_fixed <= max_step;
    }
    return true;
}

namespace {

void PushCircleOutOfCell(DVec2& pos, f64 radius, f64 min_x, f64 max_x, f64 min_z, f64 max_z) noexcept {
    const f64 closest_x = std::clamp(pos.x, min_x, max_x);
    const f64 closest_z = std::clamp(pos.y, min_z, max_z);
    const f64 diff_x = pos.x - closest_x;
    const f64 diff_z = pos.y - closest_z;
    const f64 dist_sq = diff_x * diff_x + diff_z * diff_z;
    if (dist_sq >= radius * radius) return;
    if (dist_sq > kMinPushDistance * kMinPushDistance) {
        const f64 dist = std::sqrt(dist_sq);
        const f64 push = radius - dist;
        pos.x += (diff_x / dist) * push;
        pos.y += (diff_z / dist) * push;
        return;
    }
    const f64 pen_left = std::abs(pos.x - min_x);
    const f64 pen_right = std::abs(max_x - pos.x);
    const f64 pen_top = std::abs(pos.y - min_z);
    const f64 pen_bottom = std::abs(max_z - pos.y);
    const f64 min_pen = std::min({pen_left, pen_right, pen_top, pen_bottom});
    if (min_pen == pen_left) {
        pos.x = min_x - radius;
    } else if (min_pen == pen_right) {
        pos.x = max_x + radius;
    } else if (min_pen == pen_top) {
        pos.y = min_z - radius;
    } else {
        pos.y = max_z + radius;
    }
}

void ResolveCircleAgainstGrid(const FieldMap& area, DVec2& pos, f64 radius, const PartyMemberRuntime& actor,
                              i32 max_step) noexcept {
    const i32 base_cx = ::core::math::FloorI32(pos.x);
    const i32 base_cz = ::core::math::FloorI32(pos.y);
    for (u32 pass = 0u; pass < kWallResolvePasses; ++pass) {
        for (i32 dz = -1; dz <= 1; ++dz) {
            for (i32 dx = -1; dx <= 1; ++dx) {
                const i32 cx = base_cx + dx;
                const i32 cz = base_cz + dz;
                if (CanEnterCell(area, actor, cx, cz, max_step)) continue;
                const f64 min_x = static_cast<f64>(cx);
                const f64 min_z = static_cast<f64>(cz);
                PushCircleOutOfCell(pos, radius, min_x, min_x + 1.0, min_z, min_z + 1.0);
            }
        }
    }
}

void PushCircleOutOfCircle(DVec2& pos, f64 radius, DVec2 center, f64 other_radius) noexcept {
    const f64 min_dist = radius + other_radius;
    const f64 dx = pos.x - center.x;
    const f64 dz = pos.y - center.y;
    const f64 dist_sq = dx * dx + dz * dz;
    if (dist_sq >= min_dist * min_dist) return;
    if (dist_sq > kMinPushDistance * kMinPushDistance) {
        const f64 dist = std::sqrt(dist_sq);
        const f64 push = min_dist - dist;
        pos.x += (dx / dist) * push;
        pos.y += (dz / dist) * push;
        return;
    }
    pos.x = center.x + min_dist;
}

[[nodiscard]] bool HasDynamicOverride(Span<const DynamicBlocker> dynamic_blockers, u32 placement_id) noexcept {
    if (placement_id == 0u) return false;
    return std::ranges::any_of(
        dynamic_blockers, [placement_id](const DynamicBlocker& b) noexcept { return b.placement_id == placement_id; });
}

void ResolveCircleAgainstBlockers(const FieldMap& area, Span<const DynamicBlocker> dynamic_blockers, DVec2& pos,
                                  f64 radius) noexcept {
    for (u32 pass = 0u; pass < kWallResolvePasses; ++pass) {
        for (const auto& b : dynamic_blockers) {
            if (!b.active) continue;
            const f64 b_rad = static_cast<f64>(std::max(kMinDynamicBlockerRadius, b.radius));
            PushCircleOutOfCircle(pos, radius, DVec2{static_cast<f64>(b.position.x), static_cast<f64>(b.position.y)},
                                  b_rad);
        }
        for (const auto& p : area.placements) {
            if (!p.blocks_walk) continue;
            if (HasDynamicOverride(dynamic_blockers, p.id)) continue;
            const f64 hx = std::max(kStaticBlockerMinHalf, static_cast<f64>(p.half_extent.x));
            const f64 hz = std::max(kStaticBlockerMinHalf, static_cast<f64>(p.half_extent.y));
            const f64 cx = static_cast<f64>(p.position.x);
            const f64 cz = static_cast<f64>(p.position.y);
            PushCircleOutOfCell(pos, radius, cx - hx, cx + hx, cz - hz, cz + hz);
        }
    }
}

[[nodiscard]] bool OverlapsPhysicsBox(const sim::PhysicsWorld& physics, DVec2 pos, f64 y, f64 radius) {
    const f32 r = static_cast<f32>(radius);
    const f32 px = static_cast<f32>(pos.x);
    const f32 py = static_cast<f32>(y);
    const f32 pz = static_cast<f32>(pos.y);
    const sim::Aabb query{
        .min = Vec3{px - r, py, pz - r},
        .max = Vec3{px + r, py + kPhysicsHalfHeight * 2.0f, pz + r},
    };
    return !physics.OverlapAabb(query).empty();
}

[[nodiscard]] DVec2 ComputeContinuousDesiredStep(const WalkStep& walk_step, const FieldInput& input, u32 rate,
                                                 PartyMemberRuntime& leader) noexcept {
    const f64 base_ticks = static_cast<f64>(std::max(1u, walk_step.rules.ticks));
    const bool has_analog = std::abs(static_cast<f64>(input.analog_x)) >= kAnalogDeadzone ||
                            std::abs(static_cast<f64>(input.analog_y)) >= kAnalogDeadzone;
    if (has_analog) {
        DVec2 raw{static_cast<f64>(input.analog_x), static_cast<f64>(input.analog_y)};
        const f64 mag = std::hypot(raw.x, raw.y);
        if (mag > 1.0) {
            raw.x /= mag;
            raw.y /= mag;
        }
        const f64 speed = static_cast<f64>(rate) / base_ticks;
        leader.heading_rad = std::atan2(raw.x, raw.y);
        leader.facing = HeadingToFacing8(raw.x, raw.y);
        return DVec2{raw.x * speed, raw.y * speed};
    }
    if (input.move_x != 0 || input.move_y != 0) {
        const WalkStep::Facing facing = InputToFacing(input.move_x, input.move_y);
        if (facing < WalkStep::Facing::None) {
            const Vec2 dir = kFacingDirVec[static_cast<usize>(facing)];
            const u32 ticks = std::max(1u, walk_step.rules.Duration(facing, rate));
            leader.heading_rad = std::atan2(static_cast<f64>(dir.x), static_cast<f64>(dir.y));
            leader.facing = static_cast<u8>(facing);
            return DVec2{static_cast<f64>(dir.x) / static_cast<f64>(ticks),
                         static_cast<f64>(dir.y) / static_cast<f64>(ticks)};
        }
    }
    return DVec2{0.0, 0.0};
}

[[nodiscard]] DVec2 SlideAgainstPhysics(const sim::PhysicsWorld& physics, DVec2 curr_xz, DVec2 next_xz, f64 sample_y,
                                        f64 radius) {
    if (!OverlapsPhysicsBox(physics, next_xz, sample_y, radius)) return next_xz;
    const DVec2 slide_x{next_xz.x, curr_xz.y};
    if (!OverlapsPhysicsBox(physics, slide_x, sample_y, radius)) return slide_x;
    const DVec2 slide_z{curr_xz.x, next_xz.y};
    if (!OverlapsPhysicsBox(physics, slide_z, sample_y, radius)) return slide_z;
    return curr_xz;
}

struct RockMapContext {
    const FieldMap* area = nullptr;
    i32 height = 0;
};

i32 RockGridHook(void* ctx, i32 cx, i32 cy) {
    const auto* rc = static_cast<const RockMapContext*>(ctx);
    if (rc == nullptr || rc->area == nullptr) return 0;
    return InAreaBounds(*rc->area, cx, cy) ? 1 : 0;
}

i32 RockHeightHook(void* ctx, i32 fx, i32 fy) {
    const auto* rc = static_cast<const RockMapContext*>(ctx);
    if (rc == nullptr || rc->area == nullptr) return 0;
    const i32 cx = fx >> RockCollision::kFixedShift;
    const i32 cy = fy >> RockCollision::kFixedShift;
    if (!InAreaBounds(*rc->area, cx, cy)) return 0;
    const f64 scale = FieldController::kTileHeightScale;
    const f64 y =
        FieldController::SampleWalkmeshHeight(*rc->area, static_cast<f64>(fx) / RockCollision::kFixedOne,
                                              static_cast<f64>(fy) / RockCollision::kFixedOne, rc->height / scale);
    return ::core::math::RoundI32(y * scale);
}

i32 RockCellCodeHook(void* ctx, i32 cx, i32 cy) {
    const auto* rc = static_cast<const RockMapContext*>(ctx);
    if (rc == nullptr || rc->area == nullptr) return RockCollision::kCellCodeWall;
    if (!InAreaBounds(*rc->area, cx, cy)) return RockCollision::kCellCodeWall;
    const usize idx = static_cast<usize>(cy) * rc->area->width + static_cast<usize>(cx);
    if (idx < rc->area->cell_codes.size()) return static_cast<i32>(rc->area->cell_codes[idx]);
    if (idx < rc->area->cell_flags.size() && HasFlag(rc->area->cell_flags[idx], CellFlags::Blocked)) {
        return RockCollision::kCellCodeBlockedExact;
    }
    return 0;
}

i32 RockHeightProbeHook(void* ctx, i32 fx, i32 fy, u32 direction) {
    const auto* rc = static_cast<const RockMapContext*>(ctx);
    if (!rc || !rc->area) return 0;
    const auto step = SampleTerrainStep(
        rc->area->width, rc->area->height, rc->area->corner_heights,
        {static_cast<f32>(fx) / RockCollision::kFixedOne, static_cast<f32>(fy) / RockCollision::kFixedOne},
        static_cast<u8>(direction));
    return step.is_step ? 1 : 0;
}

struct UnstableExitContext {
    const FieldMap* area = nullptr;
    Vec2 probe_pos{0.0f};
};

[[nodiscard]] f64 BarycentricQuadHeight(const std::array<f32, kCornerCount>& corners, f64 u, f64 v) noexcept {
    const f64 h00 = static_cast<f64>(corners[0]);
    const f64 h10 = static_cast<f64>(corners[1]);
    const f64 h01 = static_cast<f64>(corners[2]);
    const f64 h11 = static_cast<f64>(corners[3]);
    if (u + v <= 1.0) return h00 * (1.0 - u - v) + h10 * u + h01 * v;
    return h11 * (u + v - 1.0) + h10 * (1.0 - v) + h01 * (1.0 - u);
}

[[nodiscard]] bool HasBridgeElevation(const FieldMap& area, usize idx) noexcept {
    if (idx >= area.lifted_corner_heights.size() || idx >= area.corner_heights.size()) return false;
    const auto& ground = area.corner_heights[idx];
    const auto& lifted = area.lifted_corner_heights[idx];
    constexpr f32 kBridgeElevationEps = 1e-4f;
    for (usize c = 0u; c < kCornerCount; ++c) {
        if (std::abs(lifted[c] - ground[c]) > kBridgeElevationEps) return true;
    }
    return false;
}

} // namespace

WalkStep::Terrain FieldController::ClassifyCellTerrain(const FieldMap& area, i32 cx, i32 cz) noexcept {
    const auto flags = FlagsAt(area, cx, cz);
    if (HasFlag(flags, CellFlags::Ladder)) return WalkStep::Terrain::Ladder;
    if (HasFlag(flags, CellFlags::SplitLayer)) return WalkStep::Terrain::Step;
    if (HasFlag(flags, CellFlags::Blocked)) return WalkStep::Terrain::Wall;
    if (HasFlag(flags, CellFlags::Threshold)) return WalkStep::Terrain::Exit;
    if (HasFlag(flags, CellFlags::Ledge)) return WalkStep::Terrain::Step;
    return WalkStep::Terrain::Open;
}

i32 FieldController::SampleCellHeightFixed(const FieldMap& area, i32 cx, i32 cz) noexcept {
    if (!InAreaBounds(area, cx, cz)) return 0;
    const usize idx = static_cast<usize>(cz) * area.width + static_cast<usize>(cx);
    if (idx < area.corner_heights.size()) {
        return ::core::math::RoundI32(area.corner_heights[idx][0] * kTileHeightScale);
    }
    return 0;
}

i32 FieldController::SampleCellHeightFixed(const FieldMap& area, i32 cx, i32 cz, i32 actor_height_fixed) noexcept {
    if (!InAreaBounds(area, cx, cz)) return 0;
    const usize idx = static_cast<usize>(cz) * area.width + static_cast<usize>(cx);
    const i32 ground =
        idx < area.corner_heights.size() ? ::core::math::RoundI32(area.corner_heights[idx][0] * kTileHeightScale) : 0;
    if (!HasBridgeElevation(area, idx)) return ground;
    const i32 lifted = ::core::math::RoundI32(area.lifted_corner_heights[idx][0] * kTileHeightScale);
    return std::abs(lifted - actor_height_fixed) < std::abs(ground - actor_height_fixed) ? lifted : ground;
}

f64 FieldController::SampleWalkmeshHeight(const FieldMap& area, f64 x, f64 z) noexcept {
    if (area.width == 0u || area.height == 0u || area.corner_heights.empty()) return 0.0;
    const i32 cx = std::clamp(::core::math::FloorI32(x), 0, static_cast<i32>(area.width) - 1);
    const i32 cz = std::clamp(::core::math::FloorI32(z), 0, static_cast<i32>(area.height) - 1);
    const usize idx = static_cast<usize>(cz) * area.width + static_cast<usize>(cx);
    if (idx >= area.corner_heights.size()) return 0.0;
    const f64 u = std::clamp(x - static_cast<f64>(cx), 0.0, 1.0);
    const f64 v = std::clamp(z - static_cast<f64>(cz), 0.0, 1.0);
    return BarycentricQuadHeight(area.corner_heights[idx], u, v);
}

f64 FieldController::SampleWalkmeshHeight(const FieldMap& area, f64 x, f64 z, f64 actor_y) noexcept {
    if (area.width == 0u || area.height == 0u || area.corner_heights.empty()) return 0.0;
    const i32 cx = std::clamp(::core::math::FloorI32(x), 0, static_cast<i32>(area.width) - 1);
    const i32 cz = std::clamp(::core::math::FloorI32(z), 0, static_cast<i32>(area.height) - 1);
    const usize idx = static_cast<usize>(cz) * area.width + static_cast<usize>(cx);
    if (idx >= area.corner_heights.size()) return 0.0;
    const f64 u = std::clamp(x - static_cast<f64>(cx), 0.0, 1.0);
    const f64 v = std::clamp(z - static_cast<f64>(cz), 0.0, 1.0);
    const f64 ground = BarycentricQuadHeight(area.corner_heights[idx], u, v);
    if (!HasBridgeElevation(area, idx)) return ground;
    const f64 lifted = BarycentricQuadHeight(area.lifted_corner_heights[idx], u, v);
    return std::abs(lifted - actor_y) < std::abs(ground - actor_y) ? lifted : ground;
}

void FieldController::StepContinuousMovement(const FieldMap& area, const FieldInput& input, FieldTickReport& report,
                                             const sim::PhysicsWorld* physics) {
    const u32 rate = input.dash ? kDashRate : kWalkRate;
    const DVec2 desired_step = ComputeContinuousDesiredStep(m_walk_step, input, rate, m_party[0]);
    const f64 step_len = std::hypot(desired_step.x, desired_step.y);
    if (step_len <= kMoveEpsilon) {
        report.walk_action = WalkStep::Action::Blocked;
        return;
    }

    const DVec2 start_xz{m_party[0].position_precise.x, m_party[0].position_precise.z};
    DVec2 curr_xz = start_xz;
    const bool finite_grid = area.width > 0u && area.height > 0u;
    const u32 substeps = std::max(1u, static_cast<u32>(std::ceil(step_len / kMaxSubstepLength)));
    const DVec2 sub_delta{desired_step.x / static_cast<f64>(substeps), desired_step.y / static_cast<f64>(substeps)};

    for (u32 s = 0u; s < substeps; ++s) {
        DVec2 next_xz{curr_xz.x + sub_delta.x, curr_xz.y + sub_delta.y};
        if (finite_grid) {
            ResolveCircleAgainstGrid(area, next_xz, kModernActorRadius, m_party[0], m_walk_step.rules.max_step);
            ResolveCircleAgainstBlockers(area, m_dynamic_blockers, next_xz, kModernActorRadius);
            const f64 min_bound = kModernActorRadius;
            next_xz.x = std::clamp(next_xz.x, min_bound, std::max(min_bound, static_cast<f64>(area.width) - min_bound));
            next_xz.y =
                std::clamp(next_xz.y, min_bound, std::max(min_bound, static_cast<f64>(area.height) - min_bound));
        } else if (!m_dynamic_blockers.empty() || !area.placements.empty()) {
            ResolveCircleAgainstBlockers(area, m_dynamic_blockers, next_xz, kModernActorRadius);
        }
        if (physics != nullptr) {
            const f64 sample_y = finite_grid
                                     ? SampleWalkmeshHeight(area, next_xz.x, next_xz.y, m_party[0].position_precise.y)
                                     : m_party[0].position_precise.y;
            next_xz = SlideAgainstPhysics(*physics, curr_xz, next_xz, sample_y, kModernActorRadius);
        }
        curr_xz = next_xz;
    }

    const f64 moved_dist = std::hypot(curr_xz.x - start_xz.x, curr_xz.y - start_xz.y);
    if (moved_dist <= kMoveEpsilon) {
        report.walk_action = WalkStep::Action::Blocked;
        return;
    }

    m_party[0].position_precise.x = curr_xz.x;
    m_party[0].position_precise.z = curr_xz.y;
    if (finite_grid) {
        const f64 new_y = SampleWalkmeshHeight(area, curr_xz.x, curr_xz.y, m_party[0].position_precise.y);
        m_party[0].position_precise.y = new_y;
        m_party[0].height_fixed = ::core::math::RoundI32(new_y * static_cast<f64>(kTileHeightScale));
    }
    m_party[0].position =
        Vec3{static_cast<f32>(m_party[0].position_precise.x), static_cast<f32>(m_party[0].position_precise.y),
             static_cast<f32>(m_party[0].position_precise.z)};
    report.moved = true;
    const auto terrain =
        ClassifyCellTerrain(area, ::core::math::FloorI32(curr_xz.x), ::core::math::FloorI32(curr_xz.y));
    const bool ladder = terrain == WalkStep::Terrain::Ladder;
    report.walk_action = ladder ? WalkStep::Action::Ladder : WalkStep::Action::Walk;
    if (ladder) report.walk_entry = WalkStep::Entry::Ladder;

    m_continuous_step_accum += moved_dist;
    if (m_continuous_step_accum >= 1.0) {
        m_continuous_step_accum -= 1.0;
        report.stepped_cell = true;
        if (!ladder) ++m_encounter_progress.steps;
    }
}

bool FieldController::IsPointInWarpTrigger(Vec2 pos, const Placement& warp) noexcept {
    if (warp.half_extent.x > 0.0f || warp.half_extent.y > 0.0f) {
        const f32 hx = std::max(kMinWarpHalfExtent, warp.half_extent.x);
        const f32 hz = std::max(kMinWarpHalfExtent, warp.half_extent.y);
        return std::abs(pos.x - warp.position.x) <= hx && std::abs(pos.y - warp.position.y) <= hz;
    }
    const f32 dx = pos.x - warp.position.x;
    const f32 dz = pos.y - warp.position.y;
    return (dx * dx + dz * dz) <= kFallbackWarpTriggerDistSq;
}

bool FieldController::TryPushRock(const FieldMap& area, Vec2 rock_pos, u8 direction, i32 rock_z) const noexcept {
    RockMapContext ctx{.area = &area, .height = rock_z};
    const Vec2 dir = kFacingDirVec[direction & kFacingMask];
    const i32 src_cx = ::core::math::FloorI32(rock_pos.x);
    const i32 src_cz = ::core::math::FloorI32(rock_pos.y);
    const i32 dst_cx = ::core::math::FloorI32(rock_pos.x + dir.x);
    const i32 dst_cz = ::core::math::FloorI32(rock_pos.y + dir.y);
    for (const auto& b : m_dynamic_blockers) {
        if (!b.active) continue;
        const i32 bx = ::core::math::FloorI32(b.position.x);
        const i32 bz = ::core::math::FloorI32(b.position.y);
        if (bx == src_cx && bz == src_cz) continue;
        if (bx == dst_cx && bz == dst_cz) return false;
    }
    const i32 fx = ::core::math::RoundI32(rock_pos.x * static_cast<f32>(RockCollision::kFixedOne));
    const i32 fy = ::core::math::RoundI32(rock_pos.y * static_cast<f32>(RockCollision::kFixedOne));
    const i32 step_x = ::core::math::RoundI32(dir.x * static_cast<f32>(RockCollision::kHalfFixed));
    const i32 step_y = ::core::math::RoundI32(dir.y * static_cast<f32>(RockCollision::kHalfFixed));

    const RockCollision::AheadQuery query{
        .point =
            {
                .x = fx,
                .y = fy,
                .actor_z = rock_z,
                .velocity_x = step_x,
                .velocity_y = step_y,
                .direction = static_cast<u8>(direction & kFacingMask),
                .context = &ctx,
                .height_probe = RockHeightProbeHook,
                .grid = RockGridHook,
                .height_sample = RockHeightHook,
                .cell_code = RockCellCodeHook,
            },
        .step_x = step_x,
        .step_y = step_y,
    };
    return !m_rock_collision.blocked_ahead(nullptr, query, m_rock_collision);
}

WalkStep::Facing FieldController::ResolveUnstableCellExit(const FieldMap& area, Vec2 pos, i32 actor_height,
                                                          WalkStep::Facing start_facing) const noexcept {
    const UnstableExitContext ctx{.area = &area, .probe_pos = pos};

    const CellWalk::Terrain terrain{
        .ctx = &ctx,
        .open = [](const void* raw, WalkStep::Facing f) -> bool {
            const auto* c = static_cast<const UnstableExitContext*>(raw);
            if (c == nullptr || c->area == nullptr || f >= WalkStep::Facing::None) return false;
            const Vec2 d = kFacingDirVec[static_cast<usize>(f)];
            const i32 nx = ::core::math::FloorI32(c->probe_pos.x + d.x);
            const i32 nz = ::core::math::FloorI32(c->probe_pos.y + d.y);
            return FieldController::ClassifyCellTerrain(*c->area, nx, nz) == WalkStep::Terrain::Open;
        },
        .neighbor = [](const void* raw, WalkStep::Facing f) -> CellWalk::Point {
            const auto* c = static_cast<const UnstableExitContext*>(raw);
            const Vec2 base = c != nullptr ? c->probe_pos : Vec2{0.0f};
            const Vec2 d = f < WalkStep::Facing::None ? kFacingDirVec[static_cast<usize>(f)] : Vec2{0.0f};
            return {static_cast<f64>(base.x + d.x), static_cast<f64>(base.y + d.y)};
        },
        .sample = [](const void* raw, CellWalk::Point p, WalkStep::Facing) -> CellWalk::Step {
            const auto* c = static_cast<const UnstableExitContext*>(raw);
            if (c == nullptr || c->area == nullptr) return {};
            const i32 h = FieldController::SampleCellHeightFixed(*c->area, ::core::math::FloorI32(p.x),
                                                                 ::core::math::FloorI32(p.y));
            return CellWalk::Step{.rise = h, .active = h > 0};
        },
        .floor = [](const void* raw, CellWalk::Point p) -> i32 {
            const auto* c = static_cast<const UnstableExitContext*>(raw);
            if (c == nullptr || c->area == nullptr) return 0;
            return FieldController::SampleCellHeightFixed(*c->area, ::core::math::FloorI32(p.x),
                                                          ::core::math::FloorI32(p.y));
        },
    };
    return m_cell_walk.choose(start_facing, actor_height, m_walk_step.rules.max_step, terrain);
}

} // namespace bof3::field
