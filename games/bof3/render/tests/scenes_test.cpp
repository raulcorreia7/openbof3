#include <bof3/assets/import/disc_source.hpp>
#include <bof3/assets/import/retail_adapter.hpp>
#include <bof3/assets/schema/content.hpp>
#include <bof3/render/scene/area_presenter.hpp>
#include <bof3/render/scene/host_internal.hpp>
#include <bof3/render/scene/world_map_render.hpp>
#include <bof3/render/ui/fmv_stage.hpp>
#include <bof3/render/ui/title_overlay.hpp>
#include <bof3/systems/core/game_rand.hpp>
#include <bof3/systems/core/precision.hpp>
#include <bof3/systems/field/camera.hpp>
#include <bof3/systems/field/controller.hpp>
#include <bof3/systems/field/personal_action_entity.hpp>
#include <bof3/systems/world/map_controller.hpp>
#include <bof3/systems/world/region_registry.hpp>
#include <engine/core/vfs/vfs.hpp>
#include <engine/platform/fs/directory_mount.hpp>
#include <engine/platform/iso/mount.hpp>
#include <engine/sim/physics.hpp>

#include <array>
#include <cmath>
#include <cstring>
#include <doctest/doctest.h>
#include <filesystem>
#include <fixtures/test_helpers.hpp>
#include <numbers>
#include <vector>

namespace {

using namespace bof3;
using namespace ::core;

std::vector<byte> MakeSyntheticStrMovie(u32 frames, u16 w, u16 h) {
    std::vector<byte> out;
    out.reserve(usize{frames} * audio::kStrSectorBytes);
    const usize total_blocks = ((usize{w} + 15u) / 16u) * ((usize{h} + 15u) / 16u) * 6u;
    for (u32 f = 1u; f <= frames; ++f) {
        std::vector<byte> sec(audio::kStrSectorBytes, byte{0});
        sec[0] = sec[1] = byte{1};
        sec[2] = byte{2};
        std::memcpy(sec.data() + 4u, sec.data(), 4u);
        std::vector<u16> words;
        u32 bb = 0u;
        u32 bc = 0u;
        auto push = [&](u32 v, u32 n) {
            bb = (bb << n) | (v & ((1u << n) - 1u));
            bc += n;
            while (bc >= 16u) {
                bc -= 16u;
                words.push_back(static_cast<u16>((bb >> bc) & 0xFFFFu));
            }
        };
        for (usize b = 0u; b < total_blocks; ++b) {
            push((b % 6u) >= 2u ? 80u : 0u, 10u);
            push(2u, 2u);
        }
        if (bc > 0u) words.push_back(static_cast<u16>((bb << (16u - bc)) & 0xFFFFu));
        fixtures::PutLe32(sec, 8u, audio::kStrSectorMagic);
        fixtures::PutLe16(sec, 14u, 1u);
        fixtures::PutLe32(sec, 16u, f);
        fixtures::PutLe32(sec, 20u, static_cast<u32>(8u + words.size() * 2u));
        fixtures::PutLe16(sec, 24u, w);
        fixtures::PutLe16(sec, 26u, h);
        fixtures::PutLe16(sec, 28u, 1u);
        fixtures::PutLe16(sec, 30u, audio::kStrFrameMagic);
        fixtures::PutLe16(sec, 34u, 2u);
        const usize bs = 8u + audio::kStrVideoHeaderBytes;
        fixtures::PutLe16(sec, bs, static_cast<u16>(words.size()));
        fixtures::PutLe16(sec, bs + 2u, audio::kStrFrameMagic);
        fixtures::PutLe16(sec, bs + 4u, 1u);
        fixtures::PutLe16(sec, bs + 6u, 2u);
        for (usize i = 0u; i < words.size(); ++i) fixtures::PutLe16(sec, bs + 8u + i * 2u, words[i]);
        out.insert(out.end(), sec.begin(), sec.end());
    }
    return out;
}

FieldMap MakeFlatMap(u32 w, u32 h, f32 y = 0.0f) {
    FieldMap m{};
    m.area_id = "test_area";
    m.width = w;
    m.height = h;
    const usize n = usize{w} * h;
    m.cell_flags.assign(n, CellFlags::None);
    m.cell_codes.assign(n, 0u);
    m.corner_heights.assign(n, {y, y, y, y});
    return m;
}

TEST_CASE("bof3_title: STR FMV streaming, authentic boot/name/config/load flow, and real-disc CAPCOM30.STR") {
    using namespace bof3::ui::title;
    io::Vfs vfs{};
    auto mnt = io::MakeMemoryMount({{Str{kCapcomLogoStrPath}, MakeSyntheticStrMovie(2u, 32u, 32u)}});
    REQUIRE(mnt.has_value());
    vfs.Add(*mnt);

    TitleOverlay ov{};
    ov.Reset("Ryu", &vfs);
    REQUIRE((ov.Stage() == TitleStage::LogoFmv && ov.Fmv().DecodedFrames() == 1u));
    ui::RetailUiPresenter pres{};
    ui::UiDrawBatch batch{};
    TitleConfigOptions opts{};
    Str hero = "Ryu";
    ov.Render(pres, batch, opts, 640u, 480u, 0u, 1u);
    CHECK((ov.Fmv().CurrentFrame().width == 32u && batch.sprites.size() == 1u && batch.labels.empty()));
    CHECK((ov.Tick(0u, sim::HostInputConfirm, hero, opts).stage_changed && ov.Stage() == TitleStage::TitleScreen));

    (void)ov.Tick(0u, sim::HostInputConfirm, hero, opts);
    CHECK(ov.AnimPhase() == TitleAnimPhase::WaitStart);
    (void)ov.Tick(0u, sim::HostInputConfirm, hero, opts);
    for (u32 i = 0u; i < 20u && ov.Stage() == TitleStage::TitleScreen; ++i) (void)ov.Tick(0u, 0u, hero, opts);
    REQUIRE(ov.Stage() == TitleStage::StartMenu);

    (void)ov.Tick(sim::HostInputDown, 0u, hero, opts);
    (void)ov.Tick(0u, sim::HostInputConfirm, hero, opts);
    REQUIRE(ov.Stage() == TitleStage::LoadBrowser);
    save::RetailSaveData sd{};
    sd.area_id = 24u;
    sd.characters[0].level = 5u;
    std::memcpy(sd.characters[0].name, "Ryu\0\0", 5u);
    save::FinalizeRetailSaveData(sd);
    ov.MemoryCards().SelectPort(save::MemoryCardPort::Port2);
    ov.MemoryCards().SelectSlot(15u);
    REQUIRE(ov.MemoryCards().SaveToSelected(sd).has_value());
    ov.MemoryCards().SelectPort(save::MemoryCardPort::Port1);
    ov.MemoryCards().SelectSlot(1u);
    (void)ov.Tick(sim::HostInputRight, 0u, hero, opts);
    (void)ov.Tick(sim::HostInputUp, 0u, hero, opts);
    const auto lo = ov.Tick(0u, sim::HostInputConfirm, hero, opts);
    CHECK((lo.result == TitleFlowResult::LoadSaveSlot && lo.load_port == save::MemoryCardPort::Port2 &&
           lo.load_slot == 15u));

    (void)ov.Tick(0u, sim::HostInputCancel, hero, opts);
    (void)ov.Tick(sim::HostInputUp, 0u, hero, opts);
    (void)ov.Tick(0u, sim::HostInputConfirm, hero, opts);
    REQUIRE(ov.Stage() == TitleStage::NameEntry);
    (void)ov.Tick(0u, sim::HostInputMenu, hero, opts);
    REQUIRE(ov.Stage() == TitleStage::Config);
    (void)ov.Tick(sim::HostInputRight, 0u, hero, opts);
    CHECK((opts.message_speed == 2u &&
           ov.Tick(0u, sim::HostInputMenu, hero, opts).result == TitleFlowResult::EnterNewGame));

    for (const char* env : {"BOF3_DISC_DIR", "BOF3_DISC"}) {
        if (const auto p = fixtures::GetEnvOpt(env); p && std::filesystem::exists(*p)) {
            auto m = std::filesystem::is_directory(*p) ? platform::MakeDirectoryMount(*p) : platform::MakeIsoMount(*p);
            REQUIRE(m.has_value());
            io::Vfs dvfs{};
            dvfs.Add(*m);
            audio::SPUSynth spu{};
            FmvStage fmv{};
            fmv.SetTicksPerVideoFrame(1u);
            REQUIRE(fmv.OpenFromVfs(dvfs, kCapcomLogoStrPath, &spu));
            for (u32 i = 0u; i < 5u && fmv.IsPlaying(); ++i) (void)fmv.Tick(0u);
            sim::RenderFrameOutput f1{};
            sim::RenderFrameOutput f2{};
            fmv.Render(f1, 4.0f / 3.0f);
            fmv.Render(f2, 4.0f / 3.0f);
            CHECK((fmv.DecodedFrames() >= 2u && f1.images[0].width == 320u &&
                   f1.images[0].view.data() == f2.images[0].view.data()));
        }
    }
}

TEST_CASE("WorldMap: regional registry, traversal, encounters, desert/sea rules, terrain caching, and disc parity") {
    using namespace bof3::world;
    REQUIRE(AllRegionalWorlds().size() == kRegionalMapCount);
    for (u8 w = 0u; w < kWorldFolderCount; ++w) CHECK_FALSE(RegionsInWorldFolder(w).empty());
    CHECK((ResolveRegionalEmiPath(16u) == "bin/world00/area016.emi" &&
           ResolveRegionalEmiPath(45u) == "bin/world01/area045.emi" &&
           ResolveRegionalEmiPath(104u) == "bin/world02/area104.emi" &&
           ResolveRegionalEmiPath(121u) == "bin/world03/area121.emi" &&
           ResolveRegionalEmiPath(152u) == "bin/world04/area152.emi" &&
           FindRegionalWorldByArea(104u)->is_sea_crossing && FindRegionalWorldByArea(152u)->is_desert));

    FieldMap map = MakeFlatMap(32u, 32u, 0.2f);
    map.cell_flags[10u * 32u + 10u] = CellFlags::Blocked;
    WorldMapContent content{};
    WorldMapContent::Region reg{};
    reg.area = 16u;
    reg.landmarks = {{3u, {}, {5u, 6u, 7u}, 0u, {12, 12}}, {30u, {}, {}, 2u, {18, 12}}};
    content.regions.push_back(std::move(reg));
    WorldMapController wm{};
    sim::EventBus bus{};
    REQUIRE(wm.EnterRegion(16u, &map, &content, 0u, &bus));
    CHECK((!wm.IsTilePassable({10.5f, 10.5f}, WorldVehicle::Walk) &&
           wm.IsTilePassable({10.5f, 10.5f}, WorldVehicle::Air)));
    wm.SetPosition({12, 12});
    CHECK(wm.Step({.pressed_mask = sdk::kInputConfirm}, 0.016, nullptr, &bus).target_area == 3u);
    wm.SetPosition({18, 12});
    CHECK(wm.Step({.pressed_mask = sdk::kInputConfirm}, 0.016, nullptr, &bus).fishing_spot == 2u);
    wm.RegisterFairyNode(175u, {22, 12});
    wm.SetPosition({22, 12});
    CHECK(wm.Step({.pressed_mask = sdk::kInputConfirm}, 0.016).action == WorldMapAction::EnterFairyVillage);
    wm.RegisterSeaPortNode(104u, {26, 12});
    wm.SetPosition({26, 12});
    CHECK(wm.Step({.pressed_mask = sdk::kInputConfirm}, 0.016).action == WorldMapAction::CrossOuterSea);
    CHECK(wm.Step({.pressed_mask = sdk::kInputMenu}, 0.016, nullptr, &bus).action == WorldMapAction::EnterCamp);

    bof3::core::GameRand rng{0x1234u};
    wm.SetPosition({2, 2});
    bool saw_q = false;
    bool trig = false;
    for (u32 i = 0u; i < 40u && !trig; ++i) {
        const auto r = wm.Step({.move_x = 1.0f, .encounter_rate_scale = 1.5f}, 0.1, &rng, &bus);
        saw_q |= wm.ActiveQuestionMark().active;
        trig |= (r.action == WorldMapAction::StartQuestionEncounter);
    }
    CHECK((saw_q && trig));

    field::AreaPresenter pres{};
    story::PsxPrimEmitter em{};
    const auto rs = world::RenderWorldMap(wm, pres, em);
    CHECK(
        (rs.terrain_stats.terrain_quads == 1024u && rs.pin_sprites == wm.Nodes().size() && rs.route_dot_sprites > 0u));

    // Desert camp + Outer Sea no-camp + static terrain cache retention/rebuild.
    FieldMap dm = MakeFlatMap(24u, 24u, 0.2f);
    FieldMap big = MakeFlatMap(96u, 96u, 0.2f);
    FieldMap sm = MakeFlatMap(16u, 16u, 0.2f);
    REQUIRE(wm.EnterRegion(152u, &dm, nullptr));
    CHECK(wm.Step({.pressed_mask = sdk::kInputMenu, .desert_event_active = true}, 0.016).action ==
          WorldMapAction::EnterDesertCamp);
    REQUIRE(wm.EnterRegion(104u, &dm, nullptr));
    CHECK((wm.Vehicle() == WorldVehicle::BlackShip &&
           wm.Step({.pressed_mask = sdk::kInputMenu}, 0.016).action == WorldMapAction::None));

    REQUIRE(wm.EnterRegion(16u, &big, nullptr));
    const field::AreaPresentOptions o1{
        .frame_count = 1u, .aspect_ratio = 16.0f / 9.0f, .allow_widescreen = true, .atlas_texture_id = 0x100010ULL};
    (void)world::RenderWorldMap(wm, pres, em, o1);
    const auto* ptr1 = pres.LastVertices().data();
    const usize sz1 = pres.LastVertices().size();
    wm.SetPosition({12, 14});
    (void)world::RenderWorldMap(
        wm, pres, em,
        {.frame_count = 42u, .aspect_ratio = 16.0f / 9.0f, .allow_widescreen = true, .atlas_texture_id = 0x100010ULL});
    CHECK((pres.LastVertices().data() == ptr1 && pres.LastVertices().size() == sz1));
    (void)world::RenderWorldMap(
        wm, pres, em,
        {.frame_count = 43u, .aspect_ratio = 16.0f / 9.0f, .allow_widescreen = true, .atlas_texture_id = 0x100011ULL});
    CHECK(pres.LastMeshDraws().front().texture_id == 0x100011ULL);
    REQUIRE(wm.EnterRegion(45u, &sm, nullptr));
    CHECK((world::RenderWorldMap(wm, pres, em, o1).terrain_stats.terrain_quads == 256u &&
           pres.LastVertices().size() < sz1));

    if (const auto src = fixtures::GetEnvOpt("BOF3_DISC")) {
        sim::ContentPackage pkg{};
        Str err{};
        REQUIRE_MESSAGE(engine_load_content(src->c_str(), &pkg, &err), err);
        const auto gc = std::static_pointer_cast<const GameContent>(pkg.data);
        for (const auto& spec : AllRegionalWorlds()) {
            FieldMap a{};
            REQUIRE_MESSAGE(engine_load_area(src->c_str(), spec.area_id, &a, &err), err);
            WorldMapController dwm{};
            REQUIRE(dwm.EnterRegion(spec.area_id, &a, &gc->world_map));
            CHECK(world::RenderWorldMap(dwm, pres, em).terrain_stats.terrain_quads == usize{a.width} * a.height);
        }
    }
}

TEST_CASE("FieldController: walk, encounters, rock push, leader switch, personal actions, followers, jump, camera, "
          "isolation") {
    using namespace bof3::field;
    FieldMap area = MakeFlatMap(16u, 16u);
    for (u32 z = 0u; z < 16u; ++z) {
        area.cell_flags[z * 16u + 10u] = CellFlags::Blocked;
        area.cell_codes[z * 16u + 10u] = 0x10u;
    }
    area.cell_codes[5u * 16u + 6u] = 0xF6u;

    FieldController ctrl{0x12345678ULL, sim::RngMode::Original};
    ctrl.SetParty(std::array{CharacterForm::RyuChild, CharacterForm::Teepo, CharacterForm::Rei});
    ctrl.LoadArea(area, {4, 0, 5}, 3u);
    ctrl.SetEncounterZone(2u, 0u, false);
    u32 steps = 0u;
    bool bhit = false;
    bool sdone = false;
    for (u32 t = 0u; t < 24u && !bhit; ++t) {
        const auto r = ctrl.Tick(area, {.move_x = 1, .dash = true});
        steps += r.stepped_cell;
        bhit |= r.battle_triggered;
    }
    for (u32 t = 0u; t < 64u && !sdone; ++t) sdone |= ctrl.Tick(area, {}).swirl_completed;
    CHECK((steps >= 2u && bhit && sdone && ctrl.TryPushRock(area, {4, 5}, 3u, 0) &&
           !ctrl.TryPushRock(area, {9, 5}, 3u, 0) &&
           ctrl.ResolveUnstableCellExit(area, {9, 5}, 0, WalkStep::Facing::East) != WalkStep::Facing::East));

    ctrl.LoadArea(area, {5, 0, 5}, 3u);
    (void)ctrl.Tick(area, {.switch_leader = true});
    for (u32 t = 0u; t < 16u; ++t) (void)ctrl.Tick(area, {});
    CHECK(ctrl.Leader().form == CharacterForm::Teepo);
    bool berry = false;
    for (u32 t = 0u; t < 12u; ++t) {
        const auto r = ctrl.Tick(area, t == 0u ? FieldInput{.personal_action = true} : FieldInput{});
        if (!r.personal_hits.empty()) berry |= r.personal_hits[0].hit_target;
    }
    CHECK(berry);

    // Jump elevation + solid placement + GarrPush + breadcrumb follower + cross-instance isolation.
    FieldMap open = MakeFlatMap(16u, 16u);
    Placement blk{};
    blk.id = 1u;
    blk.kind = PlacementKind::Actor;
    blk.position = {7.5f, 5.5f};
    blk.blocks_walk = true;
    open.placements.push_back(blk);
    FieldController c2{};
    c2.SetParty(std::array{CharacterForm::Garr, CharacterForm::RyuChild});
    c2.LoadArea(open, {6.5f, 0, 5.5f}, 3u);
    CHECK(c2.Tick(open, {.move_x = 1}).walk_action == WalkStep::Action::Blocked);
    bool pushed = false;
    for (i32 t = 0; t < 12; ++t)
        pushed |= c2.Tick(open, t == 0 ? FieldInput{.personal_action = true} : FieldInput{}).pushed_rock;
    CHECK(pushed);
    c2.LoadArea(open, {2.5f, 0, 2.5f}, 3u);
    for (i32 t = 0; t < 32; ++t) (void)c2.Tick(open, {.move_x = 1});
    const f32 cx = c2.Leader().position.x;
    for (i32 t = 0; t < 32; ++t) (void)c2.Tick(open, {.move_y = 1});
    CHECK((c2.Party()[1].position.x > 3.0f && c2.Party()[1].position.x <= cx + 0.01f));
    f32 max_y = 0.0f;
    for (i32 i = 0; i < 40; ++i) {
        (void)c2.Tick(open, {.jump = (i == 0)});
        max_y = std::max(max_y, c2.Leader().position.y);
    }
    CHECK((max_y > 0.0f && c2.Leader().position.y == doctest::Approx(0.0f).epsilon(0.05f)));

    // Camera orbit + AreaPresenter widescreen RNG isolation.
    FieldCamera cam{};
    cam.Reset({5, 0, 5});
    cam.Tick({.view_held = true, .up = true, .right = true}, {5, 0, 5});
    CHECK(cam.YawPsx() == kAreaCameraRestYaw + kAreaCameraStep);
    cam.Tick({}, {5, 0, 5});
    CHECK(cam.YawPsx() == kAreaCameraRestYaw);
    AreaPresenter p43{0xB0F30001ULL};
    AreaPresenter p329{0xB0F30001ULL};
    story::PsxPrimEmitter e43;
    story::PsxPrimEmitter e329;
    e43.CellSetPalette(2u, 2u, 20u);
    e329.CellSetPalette(2u, 2u, 20u);
    const FieldMap m8 = MakeFlatMap(8u, 8u);
    const auto s43 = p43.Present(m8, cam, e43, {.frame_count = 10u, .aspect_ratio = 4.0f / 3.0f});
    const auto s329 = p329.Present(m8, cam, e329, {.frame_count = 10u, .aspect_ratio = 32.0f / 9.0f});
    CHECK((s43.terrain_quads == 64u && s43.palette_overrides_applied == 1u && s43.plume_particles == 0u &&
           s329.plume_particles > 0u));

    // Interleaved instances have zero thread_local interference.
    FieldMap blk_a = MakeFlatMap(12u, 12u);
    blk_a.cell_flags[5u * 12u + 5u] = CellFlags::Blocked;
    FieldController fa{0x1111ULL, sim::RngMode::Original};
    FieldController fb{0x2222ULL, sim::RngMode::Original};
    fa.LoadArea(open, {4, 5, 5}, 3u);
    fb.LoadArea(blk_a, {4, 5, 5}, 3u);
    fa.SetEncounterZone(20u, 8u, false);
    fb.SetEncounterZone(40u, 4u, false);
    for (i32 t = 0; t < 20; ++t) {
        (void)fa.Tick(open, {.move_x = 1});
        (void)fb.Tick(blk_a, t == 0 ? FieldInput{.jump = true} : FieldInput{.move_x = 1});
    }
    CHECK((fa.Leader().position.x > 4.5f && fa.EncounterThreshold() != fb.EncounterThreshold() &&
           fa.ResolveUnstableCellExit(open, {4, 5}, 0, WalkStep::Facing::East) == WalkStep::Facing::East &&
           fb.ResolveUnstableCellExit(blk_a, {4, 5}, 0, WalkStep::Facing::East) != WalkStep::Facing::East));
}

TEST_CASE(
    "precision_parity: RetailParity vs ModernContinuous paths, 360 analog, wall/corner/Box3D slide, slopes, >65536") {
    using namespace bof3::core;
    using namespace bof3::field;
    constexpr u64 kSeed = 0x51A7E202ULL;
    const FieldMap arena = MakeFlatMap(20u, 20u);

    // 1. RetailParity exact 16.16 Coord + 12-bit camera.
    FieldController ret{kSeed, sim::RngMode::Original};
    ret.LoadArea(arena, {4, 0, 5}, 3u);
    ret.SetEncounterZone(100u, 0u, false);
    for (u32 t = 0u; t < 16u; ++t)
        CHECK(ret.Tick(arena, {.move_x = 1, .camera = {.view_held = true, .right = true}}).moved);
    CHECK((ret.Leader().position.x == 5.0f && ret.StepCount() == 1u &&
           ret.Camera().YawRadians() == doctest::Approx(static_cast<f32>(ret.Camera().YawPsx()) * kPsxAngleToRad)));

    // 2. ModernContinuous <1e-3 parity across cardinal, dash, and diagonal paths.
    constexpr std::array<std::tuple<i32, i32, u32, bool>, 6> kDirs{{{1, 0, 16, false},
                                                                    {-1, 0, 16, false},
                                                                    {0, 1, 16, true},
                                                                    {-1, -1, 16, false},
                                                                    {1, 1, 16, false},
                                                                    {1, -1, 32, false}}};
    for (const auto& [mx, my, ticks, dash] : kDirs) {
        FieldController r{kSeed, sim::RngMode::Original, PrecisionPolicy::Retail()};
        FieldController m{kSeed, sim::RngMode::Original, PrecisionPolicy::Modern()};
        r.LoadArea(arena, {8, 0, 8}, 3u);
        m.LoadArea(arena, {8, 0, 8}, 3u);
        r.SetEncounterZone(100u, 0u, false);
        m.SetEncounterZone(100u, 0u, false);
        for (u32 t = 0u; t < ticks; ++t) {
            (void)r.Tick(arena, {.move_x = mx, .move_y = my, .dash = dash});
            (void)m.Tick(arena, {.move_x = mx, .move_y = my, .dash = dash});
            CHECK(std::hypot(m.Leader().position_precise.x - r.Leader().position.x,
                             m.Leader().position_precise.z - r.Leader().position.z) < 1e-3);
        }
    }

    // 3. 360-degree analog movement.
    for (f64 deg : {23.0, 137.5, 281.3}) {
        FieldController m{kSeed, sim::RngMode::Original, PrecisionPolicy::Modern()};
        m.LoadArea(arena, {10, 0, 10}, 5u);
        m.SetEncounterZone(100u, 0u, false);
        const f64 rad = deg * (std::numbers::pi_v<f64> / 180.0);
        for (u32 t = 0u; t < 32u; ++t)
            CHECK(m.Tick(arena, {.analog_x = static_cast<f32>(std::sin(rad)) * 0.5f,
                                 .analog_y = static_cast<f32>(std::cos(rad)) * 0.5f})
                      .moved);
        const f64 dx = m.Leader().position_precise.x - 10.0;
        const f64 dz = m.Leader().position_precise.z - 10.0;
        CHECK((std::hypot(dx, dz) == doctest::Approx(1.0).epsilon(1e-3) &&
               std::abs(std::atan2(dx, dz) - std::atan2(std::sin(rad), std::cos(rad))) < 1e-3));
    }

    // 4. Wall/corner/Box3D sliding without jitter or tunneling.
    FieldMap walled = MakeFlatMap(20u, 20u);
    for (u32 i = 0u; i < 20u; ++i) walled.cell_flags[i * 20u + 10u] = CellFlags::Blocked;
    for (u32 i = 0u; i <= 10u; ++i) walled.cell_flags[10u * 20u + i] = CellFlags::Blocked;
    {
        FieldController m{kSeed, sim::RngMode::Original, PrecisionPolicy::Modern()};
        m.LoadArea(walled, {9, 0, 3}, 3u);
        m.SetEncounterZone(100u, 0u, false);
        f64 pz = 3.0;
        for (u32 t = 0u; t < 48u; ++t) {
            (void)m.Tick(walled, {.analog_x = 0.85f, .analog_y = 0.52f, .dash = true});
            CHECK((m.Leader().position_precise.x <= 10.0 - FieldController::kModernActorRadius + 1e-6 &&
                   m.Leader().position_precise.z >= pz - 1e-6));
            pz = m.Leader().position_precise.z;
        }
        CHECK(m.Leader().position_precise.z > 5.0);
    }
    {
        sim::PhysicsWorld phys{};
        (void)phys.AddStaticBox({.min = {6, -1, 4}, .max = {7, 3, 7}});
        FieldController m{kSeed, sim::RngMode::Original, PrecisionPolicy::Modern()};
        m.LoadArea(arena, {5.5f, 0, 5}, 3u);
        m.SetEncounterZone(100u, 0u, false);
        for (u32 t = 0u; t < 48u; ++t) {
            (void)m.Tick(arena, {.analog_x = 0.8f, .analog_y = 0.6f}, &phys);
            const auto p = m.Leader().position_precise;
            CHECK_FALSE((p.x > 6.0 && p.x < 7.0 && p.z > 4.0 && p.z < 7.0));
        }
        CHECK(m.Leader().position_precise.z > 6.5);
    }

    // 5. Barycentric slope height, smooth camera orbit, and >65536 unbounded coords.
    FieldMap sloped = MakeFlatMap(4u, 4u);
    sloped.corner_heights[5u] = {0.0f, 1.0f, 0.5f, 1.5f};
    CHECK((FieldController::SampleWalkmeshHeight(sloped, 1.25, 1.25) == doctest::Approx(0.375) &&
           FieldController::SampleWalkmeshHeight(sloped, 1.75, 1.75) == doctest::Approx(1.125)));
    FieldCamera cam{};
    cam.SetPrecisionPolicy(PrecisionPolicy::Modern());
    cam.ResetPrecise({2, 0, 2}, 0.0, static_cast<f64>(kAreaCameraRestPitch) * kPsxAngleToRadF64);
    for (u32 t = 0u; t < 20u; ++t) cam.TickPrecise({.analog_yaw = 0.25f}, {2, 0, 2});
    CHECK(cam.YawRadiansF64() ==
          doctest::Approx(20.0 * 0.25 * static_cast<f64>(kAreaCameraStep) * kPsxAngleToRadF64).epsilon(1e-6));

    FieldMap unb{};
    unb.area_id = "unbounded";
    FieldController uc{kSeed, sim::RngMode::Original, PrecisionPolicy::Modern()};
    uc.LoadAreaPrecise(unb, {100000.25, 0.0, 250000.75}, 3u);
    uc.SetEncounterZone(1000u, 0u, false);
    for (u32 t = 0u; t < 16u; ++t) (void)uc.Tick(unb, {.analog_x = 0.6f, .analog_y = 0.8f, .dash = true});
    CHECK((uc.Leader().position_precise.x == doctest::Approx(100001.45).epsilon(1e-6) &&
           uc.Leader().position_precise.z == doctest::Approx(250002.35).epsilon(1e-6)));
}

TEST_CASE("scene_host: single-phase RenderExtract interpolation, DrawMeta emission, and wide boss framing") {
    using namespace bof3::scene;

    // 1. Wide boss framing helper: clamp(extra - 16, 0, 22) when eligible, 0 when ineligible.
    CHECK(ComputeWideBossFramingShiftPx(0u, true) == doctest::Approx(0.0f));
    CHECK(ComputeWideBossFramingShiftPx(16u, true) == doctest::Approx(0.0f));
    CHECK(ComputeWideBossFramingShiftPx(24u, true) == doctest::Approx(8.0f));
    CHECK(ComputeWideBossFramingShiftPx(38u, true) == doctest::Approx(22.0f));
    CHECK(ComputeWideBossFramingShiftPx(267u, true) == doctest::Approx(22.0f));
    CHECK(ComputeWideBossFramingShiftPx(267u, false) == doctest::Approx(0.0f));
    CHECK(ComputeWideBossFramingShiftPx(30u, false) == doctest::Approx(0.0f));

    // 2. Single-phase RenderExtract(0.0 / 0.5 / 1.0) interpolation + DrawMeta + interior env.
    struct CaptureHost {
        sdk::GameInput input{};
        sdk::RenderServiceTable render{};
        sdk::HostServiceTable services{};
        std::vector<sdk::SpriteDraw> last_sprites{};
        std::vector<sdk::DrawMeta> last_draw_meta{};
        sdk::CameraView last_camera{};
        sdk::SceneEnvironment last_env{};
        u64 draw_meta_calls = 0u;

        CaptureHost() {
            render.abi_version = sdk::kContractABIVersion;
            render.struct_size = static_cast<u32>(sizeof(sdk::RenderServiceTable));
            render.upload_texture = [](void*, const sdk::TextureUpload*) -> bool { return true; };
            render.set_camera = [](void* h, const sdk::CameraView* cam) -> bool {
                if (cam != nullptr) static_cast<CaptureHost*>(h)->last_camera = *cam;
                return true;
            };
            render.set_environment = [](void* h, const sdk::SceneEnvironment* env) -> bool {
                if (env != nullptr) static_cast<CaptureHost*>(h)->last_env = *env;
                return true;
            };
            render.draw_meshes = [](void*, const sdk::MeshDraw*, usize) -> bool { return true; };
            render.draw_sprites = [](void* h, const sdk::SpriteDraw* items, usize count) -> bool {
                auto* self = static_cast<CaptureHost*>(h);
                self->last_sprites.assign(items, items + count);
                return true;
            };
            render.submit_draw_meta = [](void* h, const sdk::DrawMeta* items, usize count) -> bool {
                auto* self = static_cast<CaptureHost*>(h);
                ++self->draw_meta_calls;
                self->last_draw_meta.assign(items, items + count);
                return true;
            };

            services.abi_version = sdk::kContractABIVersion;
            services.struct_size = static_cast<u32>(sizeof(sdk::HostServiceTable));
            services.capability_flags = sdk::kServiceCapInstanceStorage | sdk::kServiceCapInput |
                                        sdk::kServiceCapDraw2D | sdk::kServiceCapFrameHUD | sdk::kServiceCapRender;
            services.host = this;
            services.instance_storage = [](void*, usize, usize) -> void* { return nullptr; };
            services.read_input = [](void* h, sdk::GameInput* out) -> bool {
                *out = static_cast<CaptureHost*>(h)->input;
                return true;
            };
            services.draw_2d = [](void*, const sdk::DrawList2D*) -> bool { return true; };
            services.submit_hud = [](void*, const sdk::FrameHUD*) -> bool { return true; };
            services.render = &render;
        }
    };

    CaptureHost cap{};
    SceneHost host{};
    REQUIRE(host.Load(&cap.services, false));

    // Verify interior environment classification and DrawMeta emission in Dauna Mine.
    host.EnterField(kDaunaMineAreaId, "area024", Vec3{6.0f, 0.0f, 6.0f});
    host.RenderExtract(&cap.services, 1.0);
    CHECK(cap.last_env.interior);
    REQUIRE(cap.draw_meta_calls > 0u);
    REQUIRE_FALSE(cap.last_draw_meta.empty());
    bool saw_terrain = false;
    bool saw_actor = false;
    for (const auto& meta : cap.last_draw_meta) {
        CHECK(meta.struct_size == sizeof(sdk::DrawMeta));
        CHECK(std::isfinite(meta.support_y));
        if (meta.render_class == ENGINE_RENDER_CLASS_TERRAIN) {
            saw_terrain = true;
        }
        if (meta.render_class == ENGINE_RENDER_CLASS_ACTOR &&
            meta.flags == static_cast<u8>(ENGINE_DRAW_META_FLAG_NO_BLOOM | ENGINE_DRAW_META_FLAG_GROUNDED)) {
            saw_actor = true;
        }
    }
    CHECK(saw_terrain);
    CHECK(saw_actor);

    // Verify single-phase RenderExtract(0.0 / 0.5 / 1.0) interpolation without mutating ticks or RNG.
    host.EnterField(5u, "area005", Vec3{6.0f, 0.0f, 6.0f});
    cap.input.held_mask = sdk::kInputRight;
    host.Tick(&cap.services, 1.0 / 30.0);
    host.Tick(&cap.services, 1.0 / 30.0);

    const u64 ticks_before = host.TickCount();
    const u32 rng_before = host.Rng().RawSeed();

    host.RenderExtract(&cap.services, 0.0);
    REQUIRE_FALSE(cap.last_sprites.empty());
    const f32 x0 = cap.last_sprites.front().position.x;
    const f32 z0 = cap.last_sprites.front().position.z;
    const f32 cam_x0 = cap.last_camera.target.x;
    const f32 cam_z0 = cap.last_camera.target.z;

    host.RenderExtract(&cap.services, 0.5);
    REQUIRE_FALSE(cap.last_sprites.empty());
    const f32 x5 = cap.last_sprites.front().position.x;
    const f32 z5 = cap.last_sprites.front().position.z;
    const f32 cam_x5 = cap.last_camera.target.x;
    const f32 cam_z5 = cap.last_camera.target.z;

    host.RenderExtract(&cap.services, 1.0);
    REQUIRE_FALSE(cap.last_sprites.empty());
    const f32 x1 = cap.last_sprites.front().position.x;
    const f32 z1 = cap.last_sprites.front().position.z;
    const f32 cam_x1 = cap.last_camera.target.x;
    const f32 cam_z1 = cap.last_camera.target.z;

    CHECK(host.TickCount() == ticks_before);
    CHECK(host.Rng().RawSeed() == rng_before);
    CHECK(std::hypot(x1 - x0, z1 - z0) > 1e-4f);
    CHECK(x5 == doctest::Approx(0.5f * (x0 + x1)).epsilon(1e-4f));
    CHECK(z5 == doctest::Approx(0.5f * (z0 + z1)).epsilon(1e-4f));
    CHECK(cam_x5 == doctest::Approx(0.5f * (cam_x0 + cam_x1)).epsilon(1e-4f));
    CHECK(cam_z5 == doctest::Approx(0.5f * (cam_z0 + cam_z1)).epsilon(1e-4f));
    CHECK_FALSE(cap.last_env.interior);
}

} // namespace
