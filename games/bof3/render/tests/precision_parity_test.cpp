#include <bof3/assets/schema/content.hpp>
#include <bof3/systems/core/precision.hpp>
#include <bof3/systems/field/field_camera.hpp>
#include <bof3/systems/field/field_controller.hpp>
#include <engine/sim/physics.hpp>

#include <array>
#include <cmath>
#include <doctest/doctest.h>
#include <numbers>

namespace {

using namespace bof3;
using namespace bof3::core;
using namespace bof3::field;

constexpr u32 kGridSize = 20u;
constexpr u32 kWallCol = 10u;
constexpr u32 kWallRow = 10u;
constexpr f64 kParityToleranceTiles = 1e-3;
constexpr f64 kStrictFloatTolerance = 1e-6;
constexpr u32 kWalkTicksPerCell = 16u;
constexpr u32 kDashTicksPerCell = 8u;
constexpr u32 kLongDiagWalkTicks = 32u;
constexpr f64 kUnboundedOriginX = 100000.25;
constexpr f64 kUnboundedOriginZ = 250000.75;
constexpr f64 kUnboundedThreshold = 65536.0;
constexpr f64 kDegToRad = std::numbers::pi_v<f64> / 180.0;
constexpr f64 kTestAngleDegA = 23.0;
constexpr f64 kTestAngleDegB = 137.5;
constexpr f64 kTestAngleDegC = 281.3;
constexpr f32 kHalfStickScale = 0.5f;
constexpr u32 kAnalogSteps = 32u;
constexpr u32 kWallSlideTicks = 48u;
constexpr u32 kCornerSlideTicks = 64u;
constexpr u32 kCameraOrbitTicks = 20u;
constexpr f32 kCameraAnalogSlow = 0.25f;
constexpr f32 kSlopeHeightA = 0.0f;
constexpr f32 kSlopeHeightB = 1.0f;
constexpr f32 kSlopeHeightC = 0.5f;
constexpr f32 kSlopeHeightD = 1.5f;
constexpr u64 kTestSeed = 0x51A7E202ULL;

FieldMap MakeParityArena(u32 width = kGridSize, u32 height = kGridSize) {
    FieldMap area{};
    area.area_id = "test_parity_arena";
    area.width = width;
    area.height = height;
    const usize count = static_cast<usize>(width) * height;
    area.cell_flags.assign(count, CellFlags::None);
    area.cell_codes.assign(count, 0u);
    area.corner_heights.assign(count, {0.0f, 0.0f, 0.0f, 0.0f});
    return area;
}

FieldMap MakeWalledArena() {
    FieldMap area = MakeParityArena();
    // Vertical wall at x = 10 (cells [10, 11) x [0, 20)) and horizontal wall at z = 10 for x >= 10.
    for (u32 z = 0u; z < kGridSize; ++z) {
        area.cell_flags[static_cast<usize>(z) * kGridSize + kWallCol] = CellFlags::Blocked;
    }
    for (u32 x = 0u; x <= kWallCol; ++x) {
        area.cell_flags[static_cast<usize>(kWallRow) * kGridSize + x] = CellFlags::Blocked;
    }
    return area;
}

TEST_CASE("precision_parity: RetailParity remains bit-exact with Track 1 16.16 Coord and 12-bit 4096 angles") {
    sim::SimWorld world{};
    const FieldMap area = MakeParityArena();
    FieldController ctrl{kTestSeed, sim::RngMode::Original};
    REQUIRE(ctrl.Precision().IsRetailParity());
    REQUIRE(ctrl.Camera().Precision().IsRetailParity());

    const Vec3 spawn{4.0f, 0.0f, 5.0f};
    ctrl.LoadArea(area, spawn, 3u);
    ctrl.SetEncounterZone(100u, 0u, false);

    FieldInput move_east{};
    move_east.move_x = 1;
    move_east.camera.view_held = true;
    move_east.camera.right = true;

    for (u32 t = 0u; t < kWalkTicksPerCell; ++t) {
        const auto rep = ctrl.Tick(world, area, move_east);
        CHECK(rep.moved);
    }

    // Exact Track 1 position: 16 ticks * (1/16) = 1.0 tile east -> x == 5.0, z == 5.0.
    CHECK(ctrl.Leader().position.x == 5.0f);
    CHECK(ctrl.Leader().position.z == 5.0f);
    CHECK(Coord::FromFloat(ctrl.Leader().position.x) == Coord::FromInt(5));
    CHECK(ctrl.StepCount() == 1u);

    // Exact Track 1 12-bit 4096-turn camera step (clamped at kAreaCameraMaxYaw).
    CHECK(ctrl.Camera().YawPsx() <= kAreaCameraMaxYaw + kAreaCameraStep);
    CHECK(ctrl.Camera().YawRadians() == doctest::Approx(static_cast<f32>(ctrl.Camera().YawPsx()) * kPsxAngleToRad));
}

TEST_CASE("precision_parity: ModernContinuous stays within <1e-3 tile of RetailParity on cardinal and 8-way paths") {
    struct DirCase {
        i32 mx;
        i32 my;
        u32 ticks;
        bool dash;
    };
    const std::array<DirCase, 10> cases{{
        {.mx = 1, .my = 0, .ticks = kWalkTicksPerCell, .dash = false},
        {.mx = -1, .my = 0, .ticks = kWalkTicksPerCell, .dash = false},
        {.mx = 0, .my = 1, .ticks = kWalkTicksPerCell, .dash = false},
        {.mx = 0, .my = -1, .ticks = kWalkTicksPerCell, .dash = false},
        {.mx = 1, .my = 0, .ticks = kDashTicksPerCell * 2u, .dash = true},
        {.mx = 0, .my = 1, .ticks = kDashTicksPerCell * 2u, .dash = true},
        {.mx = -1, .my = -1, .ticks = kWalkTicksPerCell, .dash = false},
        {.mx = 1, .my = 1, .ticks = kWalkTicksPerCell, .dash = false},
        {.mx = 1, .my = -1, .ticks = kLongDiagWalkTicks, .dash = false},
        {.mx = -1, .my = 1, .ticks = kLongDiagWalkTicks, .dash = false},
    }};

    const FieldMap area = MakeParityArena();
    const Vec3 spawn{8.0f, 0.0f, 8.0f};

    for (const auto& tc : cases) {
        sim::SimWorld world_retail{};
        sim::SimWorld world_modern{};
        FieldController retail{kTestSeed, sim::RngMode::Original, PrecisionPolicy::Retail()};
        FieldController modern{kTestSeed, sim::RngMode::Original, PrecisionPolicy::Modern()};
        retail.LoadArea(area, spawn, 3u);
        modern.LoadArea(area, spawn, 3u);
        retail.SetEncounterZone(100u, 0u, false);
        modern.SetEncounterZone(100u, 0u, false);

        FieldInput input{};
        input.move_x = tc.mx;
        input.move_y = tc.my;
        input.dash = tc.dash;

        for (u32 t = 0u; t < tc.ticks; ++t) {
            (void)retail.Tick(world_retail, area, input);
            (void)modern.Tick(world_modern, area, input);
            const f64 dx = modern.Leader().position_precise.x - static_cast<f64>(retail.Leader().position.x);
            const f64 dz = modern.Leader().position_precise.z - static_cast<f64>(retail.Leader().position.z);
            const f64 err = std::hypot(dx, dz);
            CHECK(err < kParityToleranceTiles);
        }
    }
}

TEST_CASE("precision_parity: ModernContinuous resolves arbitrary 360-degree analog angles cleanly") {
    sim::SimWorld world{};
    const FieldMap area = MakeParityArena();
    const std::array<f64, 3> angles_deg{kTestAngleDegA, kTestAngleDegB, kTestAngleDegC};

    for (const f64 deg : angles_deg) {
        FieldController ctrl{kTestSeed, sim::RngMode::Original, PrecisionPolicy::Modern()};
        ctrl.LoadArea(area, Vec3{10.0f, 0.0f, 10.0f}, 5u);
        ctrl.SetEncounterZone(100u, 0u, false);

        const f64 rad = deg * kDegToRad;
        const f64 dir_x = std::sin(rad);
        const f64 dir_z = std::cos(rad);

        FieldInput analog{};
        analog.analog_x = static_cast<f32>(dir_x) * kHalfStickScale;
        analog.analog_y = static_cast<f32>(dir_z) * kHalfStickScale;

        for (u32 t = 0u; t < kAnalogSteps; ++t) {
            const auto rep = ctrl.Tick(world, area, analog);
            CHECK(rep.moved);
        }

        const f64 expected_dist =
            static_cast<f64>(kAnalogSteps) * static_cast<f64>(kHalfStickScale) / static_cast<f64>(kWalkTicksPerCell);
        const f64 moved_x = ctrl.Leader().position_precise.x - 10.0;
        const f64 moved_z = ctrl.Leader().position_precise.z - 10.0;
        CHECK(std::hypot(moved_x, moved_z) == doctest::Approx(expected_dist).epsilon(kParityToleranceTiles));

        const f64 actual_heading = std::atan2(moved_x, moved_z);
        const f64 expected_heading = std::atan2(dir_x, dir_z);
        CHECK(std::abs(actual_heading - expected_heading) < kParityToleranceTiles);
    }
}

TEST_CASE("precision_parity: ModernContinuous wall-slides without jitter or tunneling on walls, corners, and Box3D") {
    const FieldMap area = MakeWalledArena();

    // 1. Angled approach into vertical wall at x = 10: slides smoothly along +Z without penetrating x >= 10 - radius.
    {
        sim::SimWorld world{};
        FieldController ctrl{kTestSeed, sim::RngMode::Original, PrecisionPolicy::Modern()};
        ctrl.LoadArea(area, Vec3{9.0f, 0.0f, 3.0f}, 3u);
        ctrl.SetEncounterZone(100u, 0u, false);

        FieldInput angled{};
        angled.analog_x = 0.85f;
        angled.analog_y = 0.52f;
        angled.dash = true;

        f64 prev_z = ctrl.Leader().position_precise.z;
        for (u32 t = 0u; t < kWallSlideTicks; ++t) {
            (void)ctrl.Tick(world, area, angled);
            const DVec3 p = ctrl.Leader().position_precise;
            CHECK(p.x <= static_cast<f64>(kWallCol) - FieldController::kModernActorRadius + kStrictFloatTolerance);
            CHECK(p.z >= prev_z - kStrictFloatTolerance); // Monotonic slide along +Z, zero jitter backwards.
            prev_z = p.z;
        }
        CHECK(ctrl.Leader().position_precise.z > 5.0);
    }

    // 2. Inner corner at (x=10, z=10): settles cleanly without tunneling through either wall.
    {
        sim::SimWorld world{};
        FieldController ctrl{kTestSeed, sim::RngMode::Original, PrecisionPolicy::Modern()};
        ctrl.LoadArea(area, Vec3{9.2f, 0.0f, 9.2f}, 4u);
        ctrl.SetEncounterZone(100u, 0u, false);

        FieldInput into_corner{};
        into_corner.analog_x = 0.7071f;
        into_corner.analog_y = 0.7071f;
        into_corner.dash = true;

        for (u32 t = 0u; t < kCornerSlideTicks; ++t) {
            (void)ctrl.Tick(world, area, into_corner);
            const DVec3 p = ctrl.Leader().position_precise;
            CHECK(p.x <= static_cast<f64>(kWallCol) - FieldController::kModernActorRadius + kStrictFloatTolerance);
            CHECK(p.z <= static_cast<f64>(kWallRow) - FieldController::kModernActorRadius + kStrictFloatTolerance);
        }
    }

    // 3. Box3D PhysicsWorld static obstacle slide in open area.
    {
        sim::SimWorld world{};
        auto& physics = world.Registry().ctx().emplace<sim::PhysicsWorld>();
        (void)physics.AddStaticBox(sim::Aabb{.min = Vec3{6.0f, -1.0f, 4.0f}, .max = Vec3{7.0f, 3.0f, 7.0f}});

        const FieldMap open_area = MakeParityArena();
        FieldController ctrl{kTestSeed, sim::RngMode::Original, PrecisionPolicy::Modern()};
        ctrl.LoadArea(open_area, Vec3{5.5f, 0.0f, 5.0f}, 3u);
        ctrl.SetEncounterZone(100u, 0u, false);

        FieldInput angled{};
        angled.analog_x = 0.8f;
        angled.analog_y = 0.6f;

        for (u32 t = 0u; t < kWallSlideTicks; ++t) {
            (void)ctrl.Tick(world, open_area, angled);
            const DVec3 p = ctrl.Leader().position_precise;
            const bool inside_box = p.x > 6.0 && p.x < 7.0 && p.z > 4.0 && p.z < 7.0;
            CHECK_FALSE(inside_box);
        }
        CHECK(ctrl.Leader().position_precise.z > 6.5);
    }
}

TEST_CASE("precision_parity: ModernContinuous samples barycentric walkmesh triangle heights and orbits smoothly") {
    FieldMap sloped = MakeParityArena(4u, 4u);
    sloped.corner_heights[5u] = {kSlopeHeightA, kSlopeHeightB, kSlopeHeightC, kSlopeHeightD};

    // Triangle 0 (u + v <= 1): (0.25, 0.25) -> 0.0*0.5 + 1.0*0.25 + 0.5*0.25 = 0.375
    CHECK(FieldController::SampleWalkmeshHeight(sloped, 1.25, 1.25) == doctest::Approx(0.375));
    // Triangle 1 (u + v > 1): (0.75, 0.75) -> 1.5*0.5 + 1.0*0.25 + 0.5*0.25 = 1.125
    CHECK(FieldController::SampleWalkmeshHeight(sloped, 1.75, 1.75) == doctest::Approx(1.125));

    // Smooth continuous camera orbit without 12-bit 4096-turn stair-stepping.
    FieldCamera cam{};
    cam.SetPrecisionPolicy(PrecisionPolicy::Modern());
    cam.ResetPrecise(DVec3{2.0, 0.0, 2.0}, 0.0, static_cast<f64>(kAreaCameraRestPitch) * kPsxAngleToRadF64);

    CameraInput orbit{};
    orbit.analog_yaw = kCameraAnalogSlow;
    f64 prev_yaw = cam.YawRadiansF64();
    const f64 expected_step =
        static_cast<f64>(kCameraAnalogSlow) * static_cast<f64>(kAreaCameraStep) * kPsxAngleToRadF64;
    for (u32 t = 0u; t < kCameraOrbitTicks; ++t) {
        cam.TickPrecise(orbit, DVec3{2.0, 0.0, 2.0});
        const f64 curr_yaw = cam.YawRadiansF64();
        CHECK(curr_yaw - prev_yaw == doctest::Approx(expected_step).epsilon(kStrictFloatTolerance));
        prev_yaw = curr_yaw;
    }
}

TEST_CASE("precision_parity: ModernContinuous supports large unbounded coordinates > 65536 without overflow") {
    sim::SimWorld world{};
    FieldMap unbounded{}; // width == 0, height == 0 -> unbounded continuous space
    unbounded.area_id = "unbounded_overworld";

    FieldController ctrl{kTestSeed, sim::RngMode::Original, PrecisionPolicy::Modern()};
    ctrl.LoadAreaPrecise(unbounded, DVec3{kUnboundedOriginX, 0.0, kUnboundedOriginZ}, 3u);
    ctrl.SetEncounterZone(1000u, 0u, false);

    REQUIRE(ctrl.Leader().position_precise.x > kUnboundedThreshold);
    REQUIRE(ctrl.Leader().position_precise.z > kUnboundedThreshold);

    FieldInput move{};
    move.analog_x = 0.6f;
    move.analog_y = 0.8f;
    move.dash = true;

    for (u32 t = 0u; t < kWalkTicksPerCell; ++t) {
        const auto rep = ctrl.Tick(world, unbounded, move);
        CHECK(rep.moved);
    }

    // 16 ticks * dash rate (2/16 = 0.125) = 2.0 tiles along (0.6, 0.8) -> (+1.2, +1.6).
    CHECK(ctrl.Leader().position_precise.x == doctest::Approx(kUnboundedOriginX + 1.2).epsilon(kStrictFloatTolerance));
    CHECK(ctrl.Leader().position_precise.z == doctest::Approx(kUnboundedOriginZ + 1.6).epsilon(kStrictFloatTolerance));
    CHECK(ctrl.Camera().TargetPrecise().x > kUnboundedThreshold);
    CHECK(ctrl.Camera().TargetPrecise().z > kUnboundedThreshold);
}

} // namespace
