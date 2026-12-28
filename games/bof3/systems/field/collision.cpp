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

[[nodiscard]] WalkStep::Facing InputToFacing(i32 mx, i32 my) noexcept {
    constexpr usize kGridStride = 3u;
    constexpr std::array<WalkStep::Facing, kGridStride * kGridStride> kTable{
        WalkStep::Facing::NorthWest, WalkStep::Facing::North, WalkStep::Facing::NorthEast,
        WalkStep::Facing::West,      WalkStep::Facing::None,  WalkStep::Facing::East,
        WalkStep::Facing::SouthWest, WalkStep::Facing::South, WalkStep::Facing::SouthEast,
    };
    usize col = 1u;
    if (mx < 0) {
        col = 0u;
    } else if (mx > 0) {
        col = 2u;
    }
    usize row = 1u;
    if (my < 0) {
        row = 0u;
    } else if (my > 0) {
        row = 2u;
    }
    return kTable[row * kGridStride + col];
}

[[nodiscard]] u8 HeadingToFacing8(f64 dx, f64 dz) noexcept {
    constexpr std::array<u8, 8> kOctantToFacing{3u, 4u, 5u, 6u, 7u, 0u, 1u, 2u};
    f64 angle = std::atan2(dz, dx);
    if (angle < 0.0) angle += kTwoPiF64;
    const auto octant = static_cast<usize>(std::llround(angle / kOctantStepRad)) & kFacingMask;
    return kOctantToFacing[octant];
}

[[nodiscard]] bool IsCellSolidForWalkmesh(const FieldMap& area, i32 cx, i32 cz, i32 actor_height_fixed,
                                          i32 max_step) noexcept {
    if (!InAreaBounds(area, cx, cz)) return true;
    const usize idx = static_cast<usize>(cz) * area.width + static_cast<usize>(cx);
    if (idx < area.cell_flags.size()) {
        const CellFlags flags = area.cell_flags[idx];
        if (HasFlag(flags, CellFlags::Blocked)) return true;
        if (HasFlag(flags, CellFlags::Ledge) && idx < area.corner_heights.size()) {
            const i32 cell_h = static_cast<i32>(
                std::lround(area.corner_heights[idx][0] * static_cast<f32>(FieldController::kTileHeightScale)));
            if (cell_h - actor_height_fixed > max_step) return true;
        }
    }
    return false;
}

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

void ResolveCircleAgainstGrid(const FieldMap& area, DVec2& pos, f64 radius, i32 actor_height_fixed,
                              i32 max_step) noexcept {
    const i32 base_cx = ::core::math::FloorI32(pos.x);
    const i32 base_cz = ::core::math::FloorI32(pos.y);
    for (u32 pass = 0u; pass < kWallResolvePasses; ++pass) {
        for (i32 dz = -1; dz <= 1; ++dz) {
            for (i32 dx = -1; dx <= 1; ++dx) {
                const i32 cx = base_cx + dx;
                const i32 cz = base_cz + dz;
                if (!IsCellSolidForWalkmesh(area, cx, cz, actor_height_fixed, max_step)) continue;
                const f64 min_x = static_cast<f64>(cx);
                const f64 min_z = static_cast<f64>(cz);
                PushCircleOutOfCell(pos, radius, min_x, min_x + 1.0, min_z, min_z + 1.0);
            }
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
    const usize idx = static_cast<usize>(cy) * rc->area->width + static_cast<usize>(cx);
    if (idx < rc->area->corner_heights.size()) {
        return ::core::math::RoundI32(rc->area->corner_heights[idx][0] * FieldController::kTileHeightScale);
    }
    return 0;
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

i32 RockHeightProbeHook(void*, i32, i32, u32) {
    return 0;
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
    if (!InAreaBounds(area, cx, cz)) return WalkStep::Terrain::Wall;
    const usize idx = static_cast<usize>(cz) * area.width + static_cast<usize>(cx);
    if (idx < area.cell_flags.size()) {
        const CellFlags f = area.cell_flags[idx];
        if (HasFlag(f, CellFlags::Blocked)) return WalkStep::Terrain::Wall;
        if (HasFlag(f, CellFlags::Ladder)) return WalkStep::Terrain::Ladder;
        if (HasFlag(f, CellFlags::Threshold)) return WalkStep::Terrain::Exit;
        if (HasFlag(f, CellFlags::Ledge)) return WalkStep::Terrain::Step;
    }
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
            ResolveCircleAgainstGrid(area, next_xz, kModernActorRadius, m_party[0].height_fixed,
                                     m_walk_step.rules.max_step);
            const f64 min_bound = kModernActorRadius;
            next_xz.x = std::clamp(next_xz.x, min_bound, std::max(min_bound, static_cast<f64>(area.width) - min_bound));
            next_xz.y =
                std::clamp(next_xz.y, min_bound, std::max(min_bound, static_cast<f64>(area.height) - min_bound));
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
    report.walk_action = WalkStep::Action::Walk;

    m_continuous_step_accum += moved_dist;
    if (m_continuous_step_accum >= 1.0) {
        m_continuous_step_accum -= 1.0;
        report.stepped_cell = true;
        ++m_encounter_progress.steps;
    }
}

bool FieldController::TryPushRock(const FieldMap& area, Vec2 rock_pos, u8 direction, i32 rock_z) const noexcept {
    RockMapContext ctx{.area = &area};
    const Vec2 dir = kFacingDirVec[direction & kFacingMask];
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
