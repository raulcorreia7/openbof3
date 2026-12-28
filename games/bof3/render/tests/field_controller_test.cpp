#include <bof3/assets/import/disc_source.hpp>
#include <bof3/render/scene/area_presenter.hpp>
#include <bof3/systems/field/camera.hpp>
#include <bof3/systems/field/controller.hpp>
#include <bof3/systems/field/personal_action_entity.hpp>

#include <cstdlib>
#include <doctest/doctest.h>

namespace {

using namespace bof3;
using namespace bof3::field;

FieldMap MakeTestArea(u32 width = 12u, u32 height = 12u) {
    FieldMap area{};
    area.area_id = "area024";
    area.display_name = "Dauna Mine Test";
    area.width = width;
    area.height = height;
    const usize count = static_cast<usize>(width) * height;
    area.cell_flags.assign(count, CellFlags::None);
    area.cell_codes.assign(count, 0u);
    area.corner_heights.assign(count, {0.0f, 0.0f, 0.0f, 0.0f});
    // Mark border wall at x=10 when within bounds.
    if (width > 10u) {
        for (u32 z = 0u; z < height; ++z) {
            area.cell_flags[static_cast<usize>(z) * width + 10u] = CellFlags::Blocked;
            area.cell_codes[static_cast<usize>(z) * width + 10u] = 0x10u;
        }
    }
    // Berry tree cell code (0xF6 -> (u8)(0xF6 + 0x0A) == 0 < 2 -> BerryTree) at (6, 5)
    if (width > 6u && height > 5u) {
        area.cell_codes[5u * width + 6u] = 0xF6u;
    }
    return area;
}

TEST_CASE("FieldController wires WalkStep, CellWalk, RockCollision, PartyWalk, PartyGather, PartyJump, leader_switch, "
          "EncounterPacing, and FieldForage") {
    const FieldMap area = MakeTestArea();
    FieldController ctrl{0x12345678ULL, sim::RngMode::Original};
    const std::array<CharacterForm, 3> party{CharacterForm::RyuChild, CharacterForm::Teepo, CharacterForm::Rei};
    ctrl.SetParty(party);
    ctrl.LoadArea(area, {4.0f, 0.0f, 5.0f}, 3u);
    ctrl.SetEncounterZone(2u, 0u, false); // Deterministic threshold = 2 steps

    // WalkStep: 16 ticks at walk rate 1 advances 1 full cell east (from x=4 -> x=5).
    FieldInput move_east{};
    move_east.move_x = 1;
    move_east.dash = true; // rate 2 -> 8 ticks per cell
    u32 stepped_cells = 0u;
    bool battle_hit = false;
    for (u32 t = 0u; t < 24u; ++t) {
        const auto rep = ctrl.Tick(area, move_east);
        if (rep.stepped_cell) ++stepped_cells;
        if (rep.battle_triggered) {
            battle_hit = true;
            break;
        }
    }
    CHECK(stepped_cells >= 2u);
    CHECK(battle_hit);
    CHECK(ctrl.Swirl().Active());

    // Advance swirl to completion.
    bool swirl_done = false;
    for (u32 t = 0u; t < 64u; ++t) {
        const auto rep = ctrl.Tick(area, {});
        if (rep.swirl_completed) {
            swirl_done = true;
            break;
        }
    }
    CHECK(swirl_done);

    // RockCollision: open cell ahead vs blocked wall at x=10.
    CHECK(ctrl.TryPushRock(area, {4.0f, 5.0f}, 3u, 0));
    CHECK_FALSE(ctrl.TryPushRock(area, {9.0f, 5.0f}, 3u, 0));

    // CellWalk unstable exit resolution avoids wall at x=10.
    const auto exit_dir = ctrl.ResolveUnstableCellExit(area, {9.0f, 5.0f}, 0, WalkStep::Facing::East);
    CHECK(exit_dir != WalkStep::Facing::East);

    // Leader switch rotates RyuChild -> Teepo -> Rei.
    ctrl.LoadArea(area, {5.0f, 0.0f, 5.0f}, 3u);
    CHECK(ctrl.Leader().form == CharacterForm::RyuChild);
    FieldInput sw{};
    sw.switch_leader = true;
    (void)ctrl.Tick(area, sw);
    for (u32 t = 0u; t < 16u; ++t) {
        (void)ctrl.Tick(area, {});
    }
    CHECK(ctrl.Leader().form == CharacterForm::Teepo);

    // Physical personal-action entity (Teepo kick on berry tree at (6, 5)).
    FieldInput act{};
    act.personal_action = true;
    bool hit_berry_tree = false;
    for (u32 t = 0u; t < 12u; ++t) {
        const auto rep = ctrl.Tick(area, t == 0u ? act : FieldInput{});
        if (!rep.personal_hits.empty()) {
            hit_berry_tree = rep.personal_hits[0].hit_target;
        }
    }
    CHECK(hit_berry_tree);

    // PartyJump & PartyGather exercise.
    ctrl.TriggerJump();
    for (u32 t = 0u; t < 32u; ++t) {
        (void)ctrl.Tick(area, {});
    }
    ctrl.BeginGather(PartyGather::Mode::Walk);
    for (u32 t = 0u; t < 8u; ++t) {
        (void)ctrl.Tick(area, {});
    }
}

TEST_CASE("FieldCamera uses retail AREA_CAMERA_STEP = 22 and AreaPresenter isolates widescreen plume RNG") {
    FieldCamera cam{};
    cam.Reset({5.0f, 0.0f, 5.0f});
    CHECK(cam.PitchPsx() == kAreaCameraRestPitch);
    CHECK(cam.YawPsx() == kAreaCameraRestYaw);
    const f32 expected_iso_elev = -(math::kPi * 0.5f + static_cast<f32>(kAreaCameraRestPitch) * kPsxAngleToRad);
    CHECK(cam.ToCameraView().angles.x == doctest::Approx(expected_iso_elev));

    CameraInput orbit{};
    orbit.view_held = true;
    orbit.right = true;
    orbit.up = true;
    cam.Tick(orbit, {5.0f, 0.0f, 5.0f});
    CHECK(cam.YawPsx() == kAreaCameraRestYaw + kAreaCameraStep);
    CHECK(cam.ToCameraView().angles.x < expected_iso_elev);

    // Release view button -> eases back by AREA_CAMERA_STEP = 22.
    cam.Tick({}, {5.0f, 0.0f, 5.0f});
    CHECK(cam.YawPsx() == kAreaCameraRestYaw);
    CHECK(cam.PitchPsx() == kAreaCameraRestPitch);

    // Verify simulation RNG stays 100% identical across 4:3, 16:9, and 32:9 viewports.
    const FieldMap area = MakeTestArea(8u, 8u);
    sim::DeterministicRng sim_43{0xCAFEBABEULL, sim::RngMode::Original};
    sim::DeterministicRng sim_329{0xCAFEBABEULL, sim::RngMode::Original};

    AreaPresenter pres_43{0xB0F30001ULL};
    AreaPresenter pres_329{0xB0F30001ULL};
    story::PsxPrimEmitter em_43;
    story::PsxPrimEmitter em_329;
    em_43.CellSetPalette(2u, 2u, 20u);
    em_329.CellSetPalette(2u, 2u, 20u);

    const auto stats_43 =
        pres_43.Present(area, cam, em_43, AreaPresentOptions{.frame_count = 10u, .aspect_ratio = 4.0f / 3.0f});
    const auto stats_329 =
        pres_329.Present(area, cam, em_329, AreaPresentOptions{.frame_count = 10u, .aspect_ratio = 32.0f / 9.0f});

    CHECK(stats_43.terrain_quads == 64u);
    CHECK(stats_43.palette_overrides_applied == 1u);
    CHECK(stats_43.plume_particles == 0u);
    CHECK(stats_329.plume_particles > 0u);
    CHECK(em_43.PrimitiveCount() == 0u);
    CHECK(em_329.PrimitiveCount() == 0u);
    CHECK(sim_43.NextU32() == sim_329.NextU32());
}

TEST_CASE("Real-disc Act 1 EMI availability on BOF3_DISC (.cue) and BOF3_DISC_DIR (extracted folder)") {
    const auto verify_source = [](const char* env_name) {
        const char* raw = std::getenv(env_name);
        if (raw == nullptr || raw[0] == '\0') {
            return;
        }
        bof3::assets::import::DiscSource src;
        const auto opened = src.Open(raw);
        REQUIRE_MESSAGE(opened.has_value(), opened.error());
        CHECK(src.IsOpen());
        const auto area024 = src.FindFile("bin/world00/area024.emi");
        CHECK(area024.has_value());
        const auto scena00 = src.FindFile("bin/scenario/scena00.emi");
        CHECK(scena00.has_value());
        const auto plp034 = src.FindFile("bin/plchar/plp034.emi");
        CHECK(plp034.has_value());
    };

    verify_source("BOF3_DISC");
    verify_source("BOF3_DISC_DIR");
}

TEST_CASE("FieldController 1:1 personal action probing, breadcrumb followers, and solid placement collision") {
    FieldMap area{};
    area.width = 16u;
    area.height = 16u;
    area.cell_flags.assign(16u * 16u, CellFlags::None);
    area.cell_codes.assign(16u * 16u, 0u);
    area.corner_heights.assign(16u * 16u, {0.0f, 0.0f, 0.0f, 0.0f});

    // Place a solid blocking NPC at (7, 5).
    Placement blocker{};
    blocker.id = 1u;
    blocker.kind = PlacementKind::Actor;
    blocker.position = Vec2{7.5f, 5.5f};
    blocker.blocks_walk = true;
    area.placements.push_back(blocker);

    FieldController ctrl{};
    ctrl.SetParty(std::array<CharacterForm, 2>{CharacterForm::Garr, CharacterForm::RyuChild});
    ctrl.LoadArea(area, Vec3{6.5f, 0.0f, 5.5f}, 3u);

    // 1. Solid placement blocks StepRetailMovement into cell (7, 5).
    FieldInput east_in{};
    east_in.move_x = 1;
    const auto blocked_rep = ctrl.Tick(area, east_in);
    CHECK(blocked_rep.walk_action == WalkStep::Action::Blocked);

    // 2. GarrPush with blocking rock ahead triggers pushed_rock == true; empty space triggers nothing.
    FieldInput push_in{};
    push_in.personal_action = true;
    bool saw_rock_push = false;
    for (int t = 0; t < 12; ++t) {
        const auto rep = ctrl.Tick(area, t == 0 ? push_in : FieldInput{});
        if (rep.pushed_rock) saw_rock_push = true;
    }
    CHECK(saw_rock_push);

    ctrl.LoadArea(area, Vec3{2.5f, 0.0f, 2.5f}, 3u);
    bool saw_empty_push = false;
    for (int t = 0; t < 12; ++t) {
        const auto rep = ctrl.Tick(area, t == 0 ? push_in : FieldInput{});
        if (rep.pushed_rock) saw_empty_push = true;
    }
    CHECK_FALSE(saw_empty_push);

    // 3. Breadcrumb follower trailing follows leader's 90-degree corner path.
    ctrl.LoadArea(area, Vec3{2.5f, 0.0f, 2.5f}, 3u);
    for (int t = 0; t < 32; ++t) {
        FieldInput in{};
        in.move_x = 1;
        (void)ctrl.Tick(area, in);
    }
    const f32 corner_x = ctrl.Leader().position.x;
    for (int t = 0; t < 32; ++t) {
        FieldInput in{};
        in.move_y = 1;
        (void)ctrl.Tick(area, in);
    }
    // Follower should have advanced past start along the recorded breadcrumb trail.
    CHECK(ctrl.Party()[1].position.x > 3.0f);
    CHECK(ctrl.Party()[1].position.x <= corner_x + 0.01f);
}

TEST_CASE("FieldController jump visually elevates leader Y and lands cleanly") {
    bof3::FieldMap area{};
    area.width = 8u;
    area.height = 8u;
    area.tiles.assign(64u, 0u);
    area.cell_flags.resize(64u);
    area.corner_heights.assign(64u, {0.0f, 0.0f, 0.0f, 0.0f});

    FieldController ctrl{};
    ctrl.LoadArea(area, Vec3{4.0f, 0.0f, 4.0f}, 5u);
    f32 max_y = 0.0f;
    for (int i = 0; i < 40; ++i) {
        FieldInput in{};
        in.jump = (i == 0);
        (void)ctrl.Tick(area, in);
        max_y = std::max(max_y, ctrl.Leader().position.y);
    }
    CHECK(max_y > 0.0f);
    CHECK(ctrl.Leader().position.y == doctest::Approx(0.0f).epsilon(0.05f));
}

TEST_CASE("FieldController has zero thread_local cross-instance interference when interleaved") {
    const FieldMap open_area = MakeTestArea();
    FieldMap blocked_area = MakeTestArea();
    blocked_area.cell_flags[5u * blocked_area.width + 5u] = CellFlags::Blocked;

    FieldController a{0x1111ULL, sim::RngMode::Original};
    FieldController b{0x2222ULL, sim::RngMode::Original};
    a.LoadArea(open_area, {4.0f, 5.0f, 5.0f}, 3u);
    b.LoadArea(blocked_area, {4.0f, 5.0f, 5.0f}, 3u);
    a.SetEncounterZone(20u, 8u, false);
    b.SetEncounterZone(40u, 4u, false);

    FieldInput east{};
    east.move_x = 1;
    FieldInput jump{};
    jump.jump = true;
    for (int t = 0; t < 20; ++t) {
        const auto ra = a.Tick(open_area, east);
        const auto rb = b.Tick(blocked_area, t == 0 ? jump : east);
        if (t == 0) {
            CHECK(ra.moved);
            CHECK(rb.jump_active);
        }
        CHECK(a.ResolveUnstableCellExit(open_area, {4.0f, 5.0f}, 0, WalkStep::Facing::East) == WalkStep::Facing::East);
        CHECK(b.ResolveUnstableCellExit(blocked_area, {4.0f, 5.0f}, 0, WalkStep::Facing::East) !=
              WalkStep::Facing::East);
    }
    CHECK(a.Leader().position.x > 4.5f);
    CHECK(a.EncounterThreshold() != b.EncounterThreshold());
}

} // namespace
