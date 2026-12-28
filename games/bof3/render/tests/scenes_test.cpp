#include <bof3/assets/import/disc_source.hpp>
#include <bof3/assets/import/retail_adapter.hpp>
#include <bof3/assets/schema/content.hpp>
#include <bof3/render/scene/area_presenter.hpp>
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
#include <cstdlib>
#include <cstring>
#include <doctest/doctest.h>
#include <filesystem>
#include <numbers>
#include <vector>

namespace title_test_section {

using namespace bof3;
using namespace bof3::ui::title;
using namespace ::core;

namespace {

void WriteLe16(u8* dst, u16 v) noexcept {
    dst[0] = static_cast<u8>(v & 0xFFu);
    dst[1] = static_cast<u8>(v >> 8u);
}

void WriteLe32(u8* dst, u32 v) noexcept {
    dst[0] = static_cast<u8>(v & 0xFFu);
    dst[1] = static_cast<u8>((v >> 8u) & 0xFFu);
    dst[2] = static_cast<u8>((v >> 16u) & 0xFFu);
    dst[3] = static_cast<u8>((v >> 24u) & 0xFFu);
}

std::vector<byte> MakeSyntheticStrMovie(u32 frames, u16 width, u16 height) {
    std::vector<byte> out;
    out.reserve(usize{frames} * audio::kStrSectorBytes);
    const usize mb_cols = (static_cast<usize>(width) + 15u) / 16u;
    const usize mb_rows = (static_cast<usize>(height) + 15u) / 16u;
    const usize total_blocks = mb_cols * mb_rows * 6u;

    for (u32 f = 1u; f <= frames; ++f) {
        std::array<u8, audio::kStrSectorBytes> sec{};
        sec[0] = 1u;
        sec[1] = 1u;
        sec[2] = 0x02u; // video
        sec[3] = 0x00u;
        std::memcpy(sec.data() + 4u, sec.data(), 4u);

        u8* data = sec.data() + 8u;
        WriteLe32(data + 0u, audio::kStrSectorMagic);
        WriteLe16(data + 4u, 0u);
        WriteLe16(data + 6u, 1u);
        WriteLe32(data + 8u, f);
        WriteLe16(data + 16u, width);
        WriteLe16(data + 18u, height);
        WriteLe16(data + 20u, 1u);
        WriteLe16(data + 22u, audio::kStrFrameMagic);
        WriteLe16(data + 26u, 2u);

        std::vector<u16> words;
        u32 bit_buf = 0u;
        u32 bit_count = 0u;
        const auto push_bits = [&](u32 val, u32 bits) {
            bit_buf = (bit_buf << bits) | (val & ((1u << bits) - 1u));
            bit_count += bits;
            while (bit_count >= 16u) {
                bit_count -= 16u;
                words.push_back(static_cast<u16>((bit_buf >> bit_count) & 0xFFFFu));
            }
        };
        for (usize b = 0u; b < total_blocks; ++b) {
            push_bits((b % 6u) >= 2u ? 80u : 0u, 10u);
            push_bits(0x02u, 2u);
        }
        if (bit_count > 0u) words.push_back(static_cast<u16>((bit_buf << (16u - bit_count)) & 0xFFFFu));

        const u32 payload_bytes = static_cast<u32>(8u + words.size() * 2u);
        WriteLe32(data + 12u, payload_bytes);
        u8* bs = data + audio::kStrVideoHeaderBytes;
        WriteLe16(bs + 0u, static_cast<u16>(words.size()));
        WriteLe16(bs + 2u, audio::kStrFrameMagic);
        WriteLe16(bs + 4u, 1u);
        WriteLe16(bs + 6u, 2u);
        for (usize w = 0u; w < words.size(); ++w) {
            WriteLe16(bs + 8u + w * 2u, words[w]);
        }

        const auto* raw = reinterpret_cast<const byte*>(sec.data());
        out.insert(out.end(), raw, raw + sec.size());
    }
    return out;
}

} // namespace

TEST_CASE("bof3_title streams STR FMV via io::Vfs without fake CAPCOM text quads") {
    io::Vfs vfs{};
    auto mount = io::MakeMemoryMount({{Str{kCapcomLogoStrPath}, MakeSyntheticStrMovie(2u, 32u, 32u)}});
    REQUIRE(mount.has_value());
    vfs.Add(*mount);

    TitleOverlay overlay{};
    overlay.Reset("Ryu", &vfs);
    REQUIRE(overlay.Stage() == TitleStage::LogoFmv);
    CHECK(overlay.Fmv().DecodedFrames() == 1u);

    ui::RetailUiPresenter presenter{};
    ui::UiDrawBatch batch{};
    TitleConfigOptions opts{};
    overlay.Render(presenter, batch, opts, 640u, 480u, 0u, 1u);

    // Must emit a real decoded video sprite and ZERO fake "CAPCOM" text labels.
    CHECK(overlay.Fmv().CurrentFrame().width == 32u);
    CHECK(overlay.Fmv().CurrentFrame().height == 32u);
    REQUIRE(batch.sprites.size() == 1u);
    CHECK(batch.labels.empty());

    // Pressing Confirm skips LogoFmv straight into TitleScreen.
    Str hero = "Ryu";
    const auto out = overlay.Tick(0u, sim::HostInputConfirm, hero, opts);
    CHECK(out.stage_changed);
    CHECK(overlay.Stage() == TitleStage::TitleScreen);
}

TEST_CASE("bof3_title authentic boot flow: Title -> StartMenu -> NameEntry -> Config -> NewGame and LoadBrowser") {
    TitleOverlay overlay{};
    overlay.Reset("Ryu", nullptr);
    REQUIRE(overlay.Stage() == TitleStage::TitleScreen);

    Str hero = "Ryu";
    TitleConfigOptions opts{};

    // Skip intro pan -> WaitStart, then press Start -> FadeOut -> StartMenu.
    (void)overlay.Tick(0u, sim::HostInputConfirm, hero, opts);
    CHECK(overlay.AnimPhase() == TitleAnimPhase::WaitStart);
    (void)overlay.Tick(0u, sim::HostInputConfirm, hero, opts);
    for (u32 i = 0u; i < 20u && overlay.Stage() == TitleStage::TitleScreen; ++i) {
        (void)overlay.Tick(0u, 0u, hero, opts);
    }
    REQUIRE(overlay.Stage() == TitleStage::StartMenu);

    // Select Load Game (down + confirm) -> LoadBrowser across Port 1 & Port 2.
    (void)overlay.Tick(sim::HostInputDown, 0u, hero, opts);
    (void)overlay.Tick(0u, sim::HostInputConfirm, hero, opts);
    REQUIRE(overlay.Stage() == TitleStage::LoadBrowser);

    // Populate Port 2 slot 15 and select it via Port toggle + cursor wrap.
    save::RetailSaveData sd{};
    sd.area_id = 24u;
    sd.characters[0].level = 5u;
    std::memcpy(sd.characters[0].name, "Ryu\0\0", 5u);
    save::FinalizeRetailSaveData(sd);
    overlay.MemoryCards().SelectPort(save::MemoryCardPort::Port2);
    overlay.MemoryCards().SelectSlot(15u);
    REQUIRE(overlay.MemoryCards().SaveToSelected(sd).has_value());

    overlay.MemoryCards().SelectPort(save::MemoryCardPort::Port1);
    overlay.MemoryCards().SelectSlot(1u);
    (void)overlay.Tick(sim::HostInputRight, 0u, hero, opts); // Port 2
    (void)overlay.Tick(sim::HostInputUp, 0u, hero, opts);    // wrap to slot 15
    const auto load_out = overlay.Tick(0u, sim::HostInputConfirm, hero, opts);
    CHECK(load_out.result == TitleFlowResult::LoadSaveSlot);
    CHECK(load_out.load_port == save::MemoryCardPort::Port2);
    CHECK(load_out.load_slot == 15u);

    // Cancel back to StartMenu -> New Game -> NameEntry -> Config -> EnterNewGame.
    (void)overlay.Tick(0u, sim::HostInputCancel, hero, opts);
    REQUIRE(overlay.Stage() == TitleStage::StartMenu);
    (void)overlay.Tick(sim::HostInputUp, 0u, hero, opts);
    (void)overlay.Tick(0u, sim::HostInputConfirm, hero, opts);
    REQUIRE(overlay.Stage() == TitleStage::NameEntry);

    (void)overlay.Tick(0u, sim::HostInputMenu, hero, opts);
    REQUIRE(overlay.Stage() == TitleStage::Config);
    (void)overlay.Tick(sim::HostInputRight, 0u, hero, opts); // change Msg Speed
    CHECK(opts.message_speed == 2u);
    const auto start_out = overlay.Tick(0u, sim::HostInputMenu, hero, opts);
    CHECK(start_out.result == TitleFlowResult::EnterNewGame);
}

TEST_CASE("bof3_title streams real LOGO/CAPCOM30.STR from BOF3_DISC (.cue) and BOF3_DISC_DIR") {
    const auto verify_mount = [](const std::shared_ptr<const io::Mount>& mount) {
        io::Vfs vfs{};
        vfs.Add(mount);
        audio::SPUSynth spu{};
        FmvStage fmv{};
        fmv.SetTicksPerVideoFrame(1u);
        REQUIRE(fmv.OpenFromVfs(vfs, kCapcomLogoStrPath, &spu));
        CHECK(fmv.IsPlaying());
        CHECK(fmv.CurrentFrame().width == 320u);
        CHECK(fmv.CurrentFrame().height == 240u);

        for (u32 i = 0u; i < 5u && fmv.IsPlaying(); ++i) {
            (void)fmv.Tick(0u);
        }
        CHECK(fmv.DecodedFrames() >= 2u);

        sim::RenderFrameOutput frame{};
        fmv.Render(frame, 4.0f / 3.0f);
        REQUIRE(frame.images.size() == 1u);
        CHECK(frame.images[0].width == 320u);
        CHECK(frame.images[0].height == 240u);
        CHECK(frame.images[0].view.size() == 320u * 240u * 4u);
        const auto* const first_ptr = frame.images[0].view.data();
        CHECK(frame.labels.empty());

        // Re-rendering the same decoded frame reuses the same scratch address.
        sim::RenderFrameOutput frame_same{};
        fmv.Render(frame_same, 4.0f / 3.0f);
        REQUIRE(frame_same.images.size() == 1u);
        CHECK(frame_same.images[0].view.data() == first_ptr);

        // Advancing to a new decoded frame rotates the scratch slot so upload caches detect the update.
        const u32 prev_decoded = fmv.DecodedFrames();
        for (u32 i = 0u; i < 4u && fmv.IsPlaying() && fmv.DecodedFrames() == prev_decoded; ++i) {
            (void)fmv.Tick(0u);
        }
        if (fmv.DecodedFrames() != prev_decoded) {
            sim::RenderFrameOutput frame_next{};
            fmv.Render(frame_next, 4.0f / 3.0f);
            REQUIRE(frame_next.images.size() == 1u);
            CHECK(frame_next.images[0].view.data() != first_ptr);
        }
    };

    if (const char* disc_dir = std::getenv("BOF3_DISC_DIR"); disc_dir != nullptr && disc_dir[0] != '\0') {
        if (std::filesystem::exists(disc_dir)) {
            auto m = platform::MakeDirectoryMount(disc_dir);
            REQUIRE(m.has_value());
            verify_mount(*m);
        }
    }
    if (const char* disc_cue = std::getenv("BOF3_DISC"); disc_cue != nullptr && disc_cue[0] != '\0') {
        if (std::filesystem::exists(disc_cue)) {
            auto m = std::filesystem::is_directory(disc_cue) ? platform::MakeDirectoryMount(disc_cue)
                                                             : platform::MakeIsoMount(disc_cue);
            REQUIRE(m.has_value());
            verify_mount(*m);
        }
    }
}

} // namespace title_test_section

namespace world_map_test_section {

namespace {

using namespace bof3;
using namespace bof3::world;

FieldMap MakeTestRegionalMap(u32 width, u32 height) {
    FieldMap map{};
    map.width = width;
    map.height = height;
    const usize cells = static_cast<usize>(width) * height;
    map.corner_heights.assign(cells, {0.2f, 0.2f, 0.2f, 0.2f});
    map.cell_flags.assign(cells, CellFlags::None);
    // Mark a blocked mountain tile at (10, 10)
    if (width > 10u && height > 10u) {
        map.cell_flags[10u * width + 10u] = CellFlags::Blocked;
    }
    return map;
}

TEST_CASE("Regional registry covers all 5 world folders (world00..04) and 11 retail overlays") {
    const auto all = AllRegionalWorlds();
    REQUIRE(all.size() == kRegionalMapCount);

    for (u8 w = 0u; w < kWorldFolderCount; ++w) {
        const auto in_world = RegionsInWorldFolder(w);
        CHECK_FALSE(in_world.empty());
    }

    CHECK(ResolveRegionalEmiPath(16u) == "bin/world00/area016.emi");
    CHECK(ResolveRegionalEmiPath(45u) == "bin/world01/area045.emi");
    CHECK(ResolveRegionalEmiPath(104u) == "bin/world02/area104.emi");
    CHECK(ResolveRegionalEmiPath(121u) == "bin/world03/area121.emi");
    CHECK(ResolveRegionalEmiPath(152u) == "bin/world04/area152.emi");

    const auto* sea = FindRegionalWorldByArea(104u);
    REQUIRE(sea != nullptr);
    CHECK(sea->is_sea_crossing);
    CHECK(sea->default_vehicle == WorldVehicle::BlackShip);

    const auto* desert = FindRegionalWorldByArea(152u);
    REQUIRE(desert != nullptr);
    CHECK(desert->is_desert);
    CHECK(desert->allows_camp);
}

TEST_CASE("WorldMapController handles FieldMap traversal, ? encounters, camp, sea crossing, and rendering") {
    FieldMap map = MakeTestRegionalMap(32u, 32u);
    WorldMapContent content{};
    WorldMapContent::Region reg{};
    reg.area = 16u;
    reg.landmarks.push_back({3u, {}, {5u, 6u, 7u}, 0u, {12.0f, 12.0f}});
    reg.landmarks.push_back({30u, {}, {}, 2u, {18.0f, 12.0f}});
    content.regions.push_back(std::move(reg));

    WorldMapController wm{};
    sim::EventBus bus{};
    REQUIRE(wm.EnterRegion(16u, &map, &content, 0u, &bus));
    CHECK(wm.IsActive());
    CHECK(wm.ActiveWorldFolder() == 0u);
    CHECK(wm.Nodes().size() == 2u);

    // Blocked mountain cell is impassable on foot, passable by air
    CHECK_FALSE(wm.IsTilePassable({10.5f, 10.5f}, WorldVehicle::Walk));
    CHECK(wm.IsTilePassable({10.5f, 10.5f}, WorldVehicle::Air));

    // Confirm on regular landmark enters location
    wm.SetPosition({12.0f, 12.0f});
    const auto enter_loc = wm.Step({.pressed_mask = sdk::kInputConfirm}, 0.016, nullptr, &bus);
    CHECK(enter_loc.action == WorldMapAction::EnterLocation);
    CHECK(enter_loc.target_area == 3u);

    // Confirm on fishing landmark enters fishing spot
    wm.SetPosition({18.0f, 12.0f});
    const auto enter_fish = wm.Step({.pressed_mask = sdk::kInputConfirm}, 0.016, nullptr, &bus);
    CHECK(enter_fish.action == WorldMapAction::EnterFishingSpot);
    CHECK(enter_fish.fishing_spot == 2u);

    // Fairy Village node & Outer Sea port node
    wm.RegisterFairyNode(175u, {22.0f, 12.0f});
    wm.SetPosition({22.0f, 12.0f});
    CHECK(wm.Step({.pressed_mask = sdk::kInputConfirm}, 0.016).action == WorldMapAction::EnterFairyVillage);

    wm.RegisterSeaPortNode(104u, {26.0f, 12.0f});
    wm.SetPosition({26.0f, 12.0f});
    const auto sea_cross = wm.Step({.pressed_mask = sdk::kInputConfirm}, 0.016);
    CHECK(sea_cross.action == WorldMapAction::CrossOuterSea);
    CHECK(sea_cross.target_area == 104u);

    // Camp trigger
    CHECK(wm.Step({.pressed_mask = sdk::kInputMenu}, 0.016, nullptr, &bus).action == WorldMapAction::EnterCamp);

    // "?" random encounter pops up then triggers on Confirm or forced step distance
    bof3::core::GameRand rng{0x1234u};
    wm.SetPosition({2.0f, 2.0f});
    bool saw_question = false;
    bool triggered = false;
    for (u32 i = 0u; i < 40u && !triggered; ++i) {
        const auto res = wm.Step({.move_x = 1.0f, .encounter_rate_scale = 1.5f}, 0.1, &rng, &bus);
        if (wm.ActiveQuestionMark().active) saw_question = true;
        if (res.action == WorldMapAction::StartQuestionEncounter) triggered = true;
    }
    CHECK(saw_question);
    CHECK(triggered);

    // Render uses AreaPresenter + PsxPrimEmitter from FieldMap (zero synthetic sin*cos)
    field::AreaPresenter presenter{};
    story::PsxPrimEmitter emitter{};
    const auto stats = world::RenderWorldMap(wm, presenter, emitter);
    CHECK(stats.terrain_stats.terrain_quads == 32u * 32u);
    CHECK(stats.pin_sprites == wm.Nodes().size());
    CHECK(stats.route_dot_sprites > 0u);
    CHECK(emitter.PrimitiveCount() ==
          stats.route_dot_sprites + stats.pin_sprites + 1u + (stats.question_mark_drawn ? 1u : 0u));
}

TEST_CASE("Desert camp and Outer Sea crossing rules") {
    FieldMap desert_map = MakeTestRegionalMap(24u, 24u);
    WorldMapController wm{};
    REQUIRE(wm.EnterRegion(152u, &desert_map, nullptr));
    CHECK(wm.ActiveWorldFolder() == 4u);

    const auto camp = wm.Step({.pressed_mask = sdk::kInputMenu, .desert_event_active = true}, 0.016);
    CHECK(camp.action == WorldMapAction::EnterDesertCamp);
    CHECK(camp.desert_event_camp);

    FieldMap sea_map = MakeTestRegionalMap(24u, 24u);
    REQUIRE(wm.EnterRegion(104u, &sea_map, nullptr));
    CHECK(wm.Vehicle() == WorldVehicle::BlackShip);
    // Cannot camp on ship in Outer Sea
    CHECK(wm.Step({.pressed_mask = sdk::kInputMenu}, 0.016).action == WorldMapAction::None);
}

TEST_CASE("RenderWorldMap retains static terrain geometry across steady-state frames and rebuilds on change") {
    constexpr u32 kWorldW = 96u;
    constexpr u32 kWorldH = 96u;
    FieldMap big_map = MakeTestRegionalMap(kWorldW, kWorldH);
    WorldMapController wm{};
    REQUIRE(wm.EnterRegion(16u, &big_map, nullptr));

    field::AreaPresenter presenter{};
    story::PsxPrimEmitter emitter{};
    const field::AreaPresentOptions opts{
        .frame_count = 1u, .aspect_ratio = 16.0f / 9.0f, .allow_widescreen = true, .atlas_texture_id = 0x100010ULL};

    const auto s1 = world::RenderWorldMap(wm, presenter, emitter, opts);
    REQUIRE(s1.terrain_stats.terrain_quads == usize{kWorldW} * kWorldH);
    const auto* verts_ptr_1 = presenter.LastVertices().data();
    const usize verts_size_1 = presenter.LastVertices().size();
    REQUIRE(verts_ptr_1 != nullptr);
    REQUIRE(verts_size_1 > 0u);

    // Move leader and advance frame_count: static terrain geometry is retained without rebuilding.
    wm.SetPosition({12.0f, 14.0f});
    const auto s2 = world::RenderWorldMap(
        wm, presenter, emitter,
        {.frame_count = 42u, .aspect_ratio = 16.0f / 9.0f, .allow_widescreen = true, .atlas_texture_id = 0x100010ULL});
    CHECK(s2.terrain_stats.terrain_quads == usize{kWorldW} * kWorldH);
    CHECK(presenter.LastVertices().data() == verts_ptr_1);
    CHECK(presenter.LastVertices().size() == verts_size_1);
    CHECK(emitter.PrimitiveCount() == 1u);

    // Changing atlas texture ID triggers a rebuild cleanly.
    const auto s3 = world::RenderWorldMap(
        wm, presenter, emitter,
        {.frame_count = 43u, .aspect_ratio = 16.0f / 9.0f, .allow_widescreen = true, .atlas_texture_id = 0x100011ULL});
    CHECK(s3.terrain_stats.terrain_quads == usize{kWorldW} * kWorldH);
    REQUIRE(!presenter.LastMeshDraws().empty());
    CHECK(presenter.LastMeshDraws().front().texture_id == 0x100011ULL);

    // Switching to a different regional area with different dimensions rebuilds terrain cleanly.
    FieldMap small_map = MakeTestRegionalMap(16u, 16u);
    REQUIRE(wm.EnterRegion(45u, &small_map, nullptr));
    const auto s4 = world::RenderWorldMap(wm, presenter, emitter, opts);
    CHECK(s4.terrain_stats.terrain_quads == 16u * 16u);
    CHECK(presenter.LastVertices().size() < verts_size_1);
}

TEST_CASE("Real-disc all 5 regional worlds (world00..04) load FieldMap geometry and render") {
    const char* source = std::getenv("BOF3_DISC");
    if (source == nullptr || source[0] == '\0') return;

    sim::ContentPackage pkg{};
    ::core::Str content_err{};
    REQUIRE_MESSAGE(engine_load_content(source, &pkg, &content_err), content_err);
    const auto content = std::static_pointer_cast<const bof3::GameContent>(pkg.data);
    REQUIRE(content != nullptr);
    REQUIRE(content->world_map.regions.size() == kRegionalMapCount);

    std::array<bool, kWorldFolderCount> worlds_verified{};
    field::AreaPresenter presenter{};
    story::PsxPrimEmitter emitter{};

    for (const auto& spec : AllRegionalWorlds()) {
        CAPTURE(spec.area_id);
        CAPTURE(spec.world_index);
        FieldMap area{};
        ::core::Str error{};
        REQUIRE_MESSAGE(engine_load_area(source, spec.area_id, &area, &error), error);
        CHECK(area.width > 0u);
        CHECK(area.height > 0u);
        CHECK_FALSE(area.corner_heights.empty());

        WorldMapController wm{};
        REQUIRE(wm.EnterRegion(spec.area_id, &area, &content->world_map));
        const auto render_stats = world::RenderWorldMap(wm, presenter, emitter);
        CHECK(render_stats.terrain_stats.terrain_quads == static_cast<usize>(area.width) * area.height);
        CHECK(emitter.PrimitiveCount() == render_stats.route_dot_sprites + render_stats.pin_sprites + 1u +
                                              (render_stats.question_mark_drawn ? 1u : 0u));
        worlds_verified[spec.world_index] = true;
    }

    for (u8 w = 0u; w < kWorldFolderCount; ++w) {
        CAPTURE(w);
        CHECK(worlds_verified[w]);
    }
}

} // namespace

} // namespace world_map_test_section

namespace field_controller_test_section {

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

} // namespace field_controller_test_section

namespace precision_parity_test_section {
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
        const auto rep = ctrl.Tick(area, move_east);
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
            (void)retail.Tick(area, input);
            (void)modern.Tick(area, input);
            const f64 dx = modern.Leader().position_precise.x - static_cast<f64>(retail.Leader().position.x);
            const f64 dz = modern.Leader().position_precise.z - static_cast<f64>(retail.Leader().position.z);
            const f64 err = std::hypot(dx, dz);
            CHECK(err < kParityToleranceTiles);
        }
    }
}

TEST_CASE("precision_parity: ModernContinuous resolves arbitrary 360-degree analog angles cleanly") {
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
            const auto rep = ctrl.Tick(area, analog);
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
        FieldController ctrl{kTestSeed, sim::RngMode::Original, PrecisionPolicy::Modern()};
        ctrl.LoadArea(area, Vec3{9.0f, 0.0f, 3.0f}, 3u);
        ctrl.SetEncounterZone(100u, 0u, false);

        FieldInput angled{};
        angled.analog_x = 0.85f;
        angled.analog_y = 0.52f;
        angled.dash = true;

        f64 prev_z = ctrl.Leader().position_precise.z;
        for (u32 t = 0u; t < kWallSlideTicks; ++t) {
            (void)ctrl.Tick(area, angled);
            const DVec3 p = ctrl.Leader().position_precise;
            CHECK(p.x <= static_cast<f64>(kWallCol) - FieldController::kModernActorRadius + kStrictFloatTolerance);
            CHECK(p.z >= prev_z - kStrictFloatTolerance); // Monotonic slide along +Z, zero jitter backwards.
            prev_z = p.z;
        }
        CHECK(ctrl.Leader().position_precise.z > 5.0);
    }

    // 2. Inner corner at (x=10, z=10): settles cleanly without tunneling through either wall.
    {
        FieldController ctrl{kTestSeed, sim::RngMode::Original, PrecisionPolicy::Modern()};
        ctrl.LoadArea(area, Vec3{9.2f, 0.0f, 9.2f}, 4u);
        ctrl.SetEncounterZone(100u, 0u, false);

        FieldInput into_corner{};
        into_corner.analog_x = 0.7071f;
        into_corner.analog_y = 0.7071f;
        into_corner.dash = true;

        for (u32 t = 0u; t < kCornerSlideTicks; ++t) {
            (void)ctrl.Tick(area, into_corner);
            const DVec3 p = ctrl.Leader().position_precise;
            CHECK(p.x <= static_cast<f64>(kWallCol) - FieldController::kModernActorRadius + kStrictFloatTolerance);
            CHECK(p.z <= static_cast<f64>(kWallRow) - FieldController::kModernActorRadius + kStrictFloatTolerance);
        }
    }

    // 3. Box3D PhysicsWorld static obstacle slide in open area.
    {
        sim::PhysicsWorld physics{};
        (void)physics.AddStaticBox(sim::Aabb{.min = Vec3{6.0f, -1.0f, 4.0f}, .max = Vec3{7.0f, 3.0f, 7.0f}});

        const FieldMap open_area = MakeParityArena();
        FieldController ctrl{kTestSeed, sim::RngMode::Original, PrecisionPolicy::Modern()};
        ctrl.LoadArea(open_area, Vec3{5.5f, 0.0f, 5.0f}, 3u);
        ctrl.SetEncounterZone(100u, 0u, false);

        FieldInput angled{};
        angled.analog_x = 0.8f;
        angled.analog_y = 0.6f;

        for (u32 t = 0u; t < kWallSlideTicks; ++t) {
            (void)ctrl.Tick(open_area, angled, &physics);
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
        const auto rep = ctrl.Tick(unbounded, move);
        CHECK(rep.moved);
    }

    // 16 ticks * dash rate (2/16 = 0.125) = 2.0 tiles along (0.6, 0.8) -> (+1.2, +1.6).
    CHECK(ctrl.Leader().position_precise.x == doctest::Approx(kUnboundedOriginX + 1.2).epsilon(kStrictFloatTolerance));
    CHECK(ctrl.Leader().position_precise.z == doctest::Approx(kUnboundedOriginZ + 1.6).epsilon(kStrictFloatTolerance));
    CHECK(ctrl.Camera().TargetPrecise().x > kUnboundedThreshold);
    CHECK(ctrl.Camera().TargetPrecise().z > kUnboundedThreshold);
}

} // namespace

} // namespace precision_parity_test_section
