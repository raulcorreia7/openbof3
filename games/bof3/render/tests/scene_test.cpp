#include <bof3/render/scene/host_internal.hpp>
#include <bof3/systems/save/memory_card.hpp>

#include <chrono>
#include <doctest/doctest.h>
#include <fixtures/allocation_counter.hpp>
#include <vector>

namespace {

using namespace core;
using namespace bof3;
using namespace bof3::scene;

TEST_CASE("bof3_shell: std::variant scene host transitions across all 7 scenes cleanly") {
    SceneHost host{};
    CHECK(host.ActiveSceneKind() == SceneKind::Title);

    host.EnterField(kDaunaMineAreaId, "area024", Vec3{10.0f, 0.0f, 14.0f});
    CHECK(host.ActiveSceneKind() == SceneKind::Field);

    Enemy gary{};
    gary.id = 1u;
    gary.name = "Gary";
    gary.hp = 85;
    gary.pwr = 14;
    gary.def = 6;
    gary.agl = 11;
    const std::array<Enemy, 1> enemies{gary};
    host.EnterBattle(1u, enemies, true);
    CHECK(host.ActiveSceneKind() == SceneKind::Battle);

    host.EnterCamp(kDaunaMineAreaId);
    CHECK(host.ActiveSceneKind() == SceneKind::Camp);

    host.EnterMenu(menu::CampMenuTab::Equip, true);
    CHECK(host.ActiveSceneKind() == SceneKind::Menu);

    host.EnterInn(menu::InnOffer{.base_cost = 40u});
    CHECK(host.ActiveSceneKind() == SceneKind::Inn);

    GameContent content{};
    Shop store{};
    content.stores.push_back(store);
    host.EnterShop(0u, content);
    CHECK(host.ActiveSceneKind() == SceneKind::Shop);
}

TEST_CASE("bof3_shell: mid-battle F5 hot-reload round-trip completes in <50 ms with full WorldSnapshot fidelity") {
    SceneHost host{};
    host.Flags().Set(42u);
    host.Inventory().currency = 777;

    Enemy gary{};
    gary.id = 101u;
    gary.name = "Gary";
    gary.hp = 90;
    gary.pwr = 14;
    gary.def = 8;
    gary.agl = 12;
    Enemy mogu{};
    mogu.id = 102u;
    mogu.name = "Mogu";
    mogu.hp = 75;
    mogu.pwr = 12;
    mogu.def = 6;
    mogu.agl = 10;
    const std::array<Enemy, 2> foes{gary, mogu};

    host.EnterBattle(1u, foes, true);
    auto* battle = std::get_if<BattleScene>(&host.ActiveScene());
    REQUIRE(battle != nullptr);
    REQUIRE(battle->enemies.size() == 2u);

    // Mutate mid-battle state: Gary damaged to 37 HP, Mogu damaged to 52 HP, Ryu at 28 HP / 6 AP.
    host.Registry().get<party::Vitals>(battle->enemies[0]).hp = 37;
    host.Registry().get<party::Vitals>(battle->enemies[1]).hp = 52;
    const sim::Entity ryu = host.Roster().active_members[0];
    host.Registry().get<party::Vitals>(ryu).hp = 28;
    host.Registry().get<party::Vitals>(ryu).ap = 6;

    const auto t0 = std::chrono::steady_clock::now();
    std::vector<byte> blob{};
    const usize size = host.Serialize(blob);
    REQUIRE(size > 0u);

    SceneHost reloaded{};
    REQUIRE(reloaded.Deserialize(blob));
    const auto t1 = std::chrono::steady_clock::now();
    const auto elapsed_us = std::chrono::duration_cast<std::chrono::microseconds>(t1 - t0).count();

    CHECK(elapsed_us < 50'000); // Strictly <50 ms mid-battle F5 reload budget!
    CHECK(reloaded.ActiveSceneKind() == SceneKind::Battle);
    CHECK(reloaded.Inventory().currency == 777);
    CHECK(reloaded.Flags().Test(42u));
    CHECK(reloaded.Rng().RawSeed() == host.Rng().RawSeed());

    const auto* reloaded_battle = std::get_if<BattleScene>(&reloaded.ActiveScene());
    REQUIRE(reloaded_battle != nullptr);
    REQUIRE(reloaded_battle->enemies.size() == 2u);
    CHECK(reloaded_battle->encounter_id == 1u);
    CHECK(reloaded.Registry().get<party::Vitals>(reloaded_battle->enemies[0]).hp == 37);
    CHECK(reloaded.Registry().get<party::Vitals>(reloaded_battle->enemies[1]).hp == 52);

    const sim::Entity reloaded_ryu = reloaded.Roster().active_members[0];
    CHECK(reloaded.Registry().get<party::Vitals>(reloaded_ryu).hp == 28);
    CHECK(reloaded.Registry().get<party::Vitals>(reloaded_ryu).ap == 6);
}

TEST_CASE("bof3_shell: Act 1 E2E flow (Title -> Dauna Mine -> boss001 -> Camp/Inn -> 0x10B0 .mcr save)") {
    SceneHost host{};
    host.EnterField(kDaunaMineAreaId, "area024");

    // Boss001 Gary/Mogu floor charring trigger
    Enemy gary{};
    gary.id = 1u;
    gary.name = "Gary";
    gary.hp = 100;
    const std::array<Enemy, 1> foes{gary};
    host.EnterBattle(1u, foes, true);
    auto* battle = std::get_if<BattleScene>(&host.ActiveScene());
    REQUIRE(battle != nullptr);
    CHECK(battle->gary_mogu.ryu_dragon_form);
    story::spells::PsxPrimEmitter gary_emitter{};
    story::boss::GaryMoguBoss::StepGaryCollapse(battle->gary_mogu, 10, &gary_emitter);
    REQUIRE(gary_emitter.Size() == 1u);
    CHECK(gary_emitter.Commands()[0].cell_index == 99u);
    CHECK(gary_emitter.Commands()[0].palette_index == 20u);

    // Bidirectional 0x10B0 PS1 .mcr memory card round-trip
    save::RetailSaveData retail{};
    retail.zenny = static_cast<u32>(host.Inventory().currency);
    std::vector<byte> card = save::MakeBlankMemoryCard();
    REQUIRE(save::WriteRetailSaveToCard(card, 1u, retail).has_value());
    const auto loaded = save::ReadRetailSaveFromCard(card, 1u);
    REQUIRE(loaded.has_value());
    CHECK(loaded->data.zenny == static_cast<u32>(host.Inventory().currency));
}

TEST_CASE("bof3_shell: full campaign E2E route across RW-01..50 (20 scenarios, 201 areas, 124 bmagic, 35 boss)") {
    SceneHost host{};

    // Verify all 9 overlay families are natively registered in SceneHost.
    CHECK(host.Scenarios().Count() == 20u);
    CHECK(host.Areas().Count() == 201u);
    CHECK(host.Spells().Count() == story::spells::kSpellCount);
    CHECK(host.Bosses().Count() == story::boss::kBossCount);

    // 1. Childhood + Adult scenario chain (SCENA00..SCENA19)
    story::ScenarioHost shost{};
    story::PsxPrimEmitter emitter{};
    shost.prim_emitter = &emitter;
    for (u32 sid = 0u; sid < 20u; ++sid) {
        const auto* prog = host.Scenarios().Find(sid);
        REQUIRE(prog != nullptr);
        if (prog->on_init != nullptr) prog->on_init(shost);
        if (prog->on_frame != nullptr) prog->on_frame(shost);
    }

    // 2. Key areas across Act 1, Childhood, Adult (area024 Dauna, area030 Fishing, area130 Shisu, area189 Desert,
    // area200 Epilogue)
    for (const u32 aid : {0u, 24u, 30u, 45u, 115u, 130u, 143u, 174u, 189u, 199u, 200u}) {
        const auto* area_prog = host.Areas().Find(aid);
        REQUIRE(area_prog != nullptr);
        story::AreaScriptContext actx{};
        actx.area_id = aid;
        actx.prim_emitter = &emitter;
        if (area_prog->on_enter != nullptr) area_prog->on_enter(actx);
        if (area_prog->on_tick != nullptr) area_prog->on_tick(actx);
    }

    // 3. Boss & BMagic overlays (boss001 Gary/Mogu, boss034 Mikba/Weretiger, boss055 Myria + magic001/Whelp
    // Breath/Holocaust)
    for (const u32 bid : {1u, 13u, 34u, 55u}) {
        const auto* bprog = host.Bosses().Find(bid);
        REQUIRE(bprog != nullptr);
        story::boss::BossState bctx{};
        bctx.boss_id = bid;
        bctx.prim_emitter = &emitter;
        if (bprog->on_init != nullptr) bprog->on_init(*bprog, bctx);
        if (bprog->on_tick != nullptr) bprog->on_tick(*bprog, bctx);
    }

    const auto* first_magic = host.Spells().Find(1u);
    REQUIRE(first_magic != nullptr);
    story::spells::SpellState mctx{};
    story::spells::BeginSpell(mctx, *first_magic, {0.0f, 0.0f, 0.0f}, {2.0f, 0.0f, 0.0f}, &emitter);
    if (first_magic->on_tick != nullptr) {
        (void)first_magic->on_tick(*first_magic, mctx);
    }

    // 4. World Map (world00..04), Fishing (area030), Fairy Village (commu00..05) scene transitions
    FieldMap regional{};
    regional.width = 24u;
    regional.height = 24u;
    regional.corner_heights.assign(24u * 24u, {0.1f, 0.1f, 0.1f, 0.1f});
    regional.cell_flags.assign(24u * 24u, CellFlags::None);
    for (const u16 warea : std::array<u16, 5>{16u, 45u, 104u, 121u, 152u}) {
        REQUIRE(host.EnterWorldMap(warea, &regional, nullptr));
        CHECK(host.ActiveSceneKind() == SceneKind::WorldMap);
    }

    REQUIRE(host.EnterFishing(0u));
    CHECK(host.ActiveSceneKind() == SceneKind::Fishing);

    host.EnterFairyVillage(field::CommuZone::CasinoAndArts);
    CHECK(host.ActiveSceneKind() == SceneKind::FairyVillage);
}

TEST_CASE("bof3_shell: SceneHost defaults to RetailParity and plumbs ModernContinuous into FieldController") {
    SceneHost host{};
    CHECK(host.PrecisionMode() == bof3::core::QuantizationMode::RetailParity);

    host.EnterField(kDaunaMineAreaId, "area024", Vec3{4.0f, 0.0f, 5.0f});
    const auto* retail_field = std::get_if<FieldScene>(&host.ActiveScene());
    REQUIRE(retail_field != nullptr);
    CHECK(retail_field->controller.Precision().IsRetailParity());

    CHECK(host.SetPrecisionFromName("modern"));
    CHECK(host.PrecisionMode() == bof3::core::QuantizationMode::ModernContinuous);
    CHECK(retail_field->controller.Precision().IsModernContinuous());
    CHECK(retail_field->controller.Camera().Precision().IsModernContinuous());

    CHECK_FALSE(host.SetPrecisionFromName("bogus"));
    CHECK(host.PrecisionMode() == bof3::core::QuantizationMode::ModernContinuous);

    host.EnterField(kDaunaMineAreaId, "area024", Vec3{6.0f, 0.0f, 7.0f});
    const auto* modern_field = std::get_if<FieldScene>(&host.ActiveScene());
    REQUIRE(modern_field != nullptr);
    CHECK(modern_field->controller.Precision().IsModernContinuous());
}

TEST_CASE("bof3_shell: GameModuleApi v1.1 ReloadMods, QueryDomainJson, and ExecDevCommand work natively") {
    SceneHost host{};
    char buf[512]{};
    usize out_size = 0u;

    REQUIRE(host.QueryDomainJson("world", buf, sizeof(buf), &out_size));
    CHECK(StrView{buf, out_size}.find(R"("mode":"Title")") != StrView::npos);

    REQUIRE(host.QueryDomainJson("party", buf, sizeof(buf), &out_size));
    CHECK(StrView{buf, out_size}.find(R"("hero":"Ryu")") != StrView::npos);

    REQUIRE(host.QueryDomainJson("entities", buf, sizeof(buf), &out_size));
    CHECK_FALSE(host.QueryDomainJson("nonexistent", buf, sizeof(buf), &out_size));

    REQUIRE(host.ExecDevCommand("help", buf, sizeof(buf), &out_size));
    REQUIRE(host.ExecDevCommand("open_menu", buf, sizeof(buf), &out_size));
    CHECK(host.ActiveSceneKind() == SceneKind::Menu);

    REQUIRE(host.ExecDevCommand("enter_battle 1", buf, sizeof(buf), &out_size));
    CHECK(host.ActiveSceneKind() == SceneKind::Battle);

    REQUIRE(host.ExecDevCommand("enter_fishing 0", buf, sizeof(buf), &out_size));
    CHECK(host.ActiveSceneKind() == SceneKind::Fishing);

    REQUIRE(host.ExecDevCommand("enter_fairy_village 2", buf, sizeof(buf), &out_size));
    CHECK(host.ActiveSceneKind() == SceneKind::FairyVillage);

    REQUIRE(host.ExecDevCommand("warp 24", buf, sizeof(buf), &out_size));
    CHECK(host.ActiveSceneKind() == SceneKind::Field);

    REQUIRE(host.ExecDevCommand("precision modern", buf, sizeof(buf), &out_size));
    CHECK(host.PrecisionMode() == bof3::core::QuantizationMode::ModernContinuous);

    CHECK(host.ReloadMods(nullptr, nullptr, 2u));
    CHECK(host.ReloadCount() == 1u);
}

TEST_CASE("bof3_shell: native Title -> Dauna Mine -> camera rot90 + HUD telemetry without bof3::slice") {
    struct MockHost {
        sdk::GameInput input{};
        Str last_mode{};
        Str last_location{};
        usize ticks = 0u;
        usize title_state = 0u;
        usize scene = 0u;
        usize step = 0u;
        usize camera_yaw = 0u;
        u32 draw_2d_calls = 0u;
        bool synth_attached = false;
    } mock{};

    sdk::AudioServiceTable audio{};
    audio.abi_version = sdk::kContractABIVersion;
    audio.struct_size = static_cast<u32>(sizeof(sdk::AudioServiceTable));
    audio.attach_synth = [](void* h, const char*, sdk::AudioSynthFn, void*) -> bool {
        static_cast<MockHost*>(h)->synth_attached = true;
        return true;
    };

    sdk::HostServiceTable svc{};
    svc.abi_version = sdk::kContractABIVersion;
    svc.struct_size = static_cast<u32>(sizeof(sdk::HostServiceTable));
    svc.capability_flags = sdk::kServiceCapInstanceStorage | sdk::kServiceCapInput | sdk::kServiceCapDraw2D |
                           sdk::kServiceCapFrameHUD | sdk::kServiceCapAudio;
    svc.host = &mock;
    svc.instance_storage = [](void*, usize, usize) -> void* { return nullptr; };
    svc.read_input = [](void* h, sdk::GameInput* out) -> bool {
        *out = static_cast<MockHost*>(h)->input;
        return true;
    };
    svc.draw_2d = [](void* h, const sdk::DrawList2D*) -> bool {
        ++static_cast<MockHost*>(h)->draw_2d_calls;
        return true;
    };
    svc.submit_hud = [](void* h, const sdk::FrameHUD* hud) -> bool {
        auto* m = static_cast<MockHost*>(h);
        m->last_mode = hud->active_mode ? hud->active_mode : "";
        m->last_location = hud->location ? hud->location : "";
        for (usize i = 0u; i < hud->counter_count; ++i) {
            const StrView k = hud->counters[i].name ? StrView{hud->counters[i].name} : StrView{};
            if (k == "ticks") m->ticks = hud->counters[i].value;
            if (k == "title_state") m->title_state = hud->counters[i].value;
            if (k == "scene") m->scene = hud->counters[i].value;
            if (k == "step") m->step = hud->counters[i].value;
            if (k == "camera_yaw") m->camera_yaw = hud->counters[i].value;
        }
        return true;
    };
    svc.audio = &audio;

    SceneHost host{};
    REQUIRE(host.Load(&svc, false));
    CHECK(mock.synth_attached);

    auto step_input = [&](u32 pressed, u32 count = 1u) {
        for (u32 i = 0u; i < count; ++i) {
            mock.input = {};
            mock.input.held_mask = (i == 0u) ? pressed : 0u;
            mock.input.pressed_mask = (i == 0u) ? pressed : 0u;
            mock.input.width = 1280u;
            mock.input.height = 720u;
            host.Tick(&svc, 1.0 / 30.0);
        }
        host.RenderExtract(&svc, 1.0);
    };

    step_input(0u, 1u);
    CHECK(mock.ticks >= 1u);
    CHECK(mock.title_state == 1u);
    CHECK(mock.last_mode == "Title");

    step_input(sdk::kInputMenu, 1u); // Skip mural -> WaitStart
    step_input(sdk::kInputMenu, 1u); // Trigger FadeOut
    step_input(0u, 24u);             // Complete FadeOut -> StartMenu
    CHECK(mock.last_mode == "StartMenu");

    step_input(sdk::kInputConfirm, 1u); // New Game -> NameEntry
    CHECK(mock.last_mode == "NameEntry");

    step_input(sdk::kInputMenu, 1u); // Accept Ryu -> Config
    CHECK(mock.last_mode == "Config");

    step_input(sdk::kInputMenu, 1u); // Confirm Config -> Field (area024, scene=5, step=0)
    CHECK(mock.last_mode == "Field");
    CHECK(mock.last_location == "area024");
    CHECK(mock.scene == 5u);
    CHECK(mock.step == 0u);
    CHECK(mock.draw_2d_calls > 0u);

    const usize yaw_before = mock.camera_yaw;
    step_input(sdk::kInputNext, 1u);
    CHECK(mock.camera_yaw == (yaw_before + 90u) % 360u);
}

TEST_CASE("bof3_shell: 120-frame steady-state Tick + RenderExtract performs zero heap allocations") {
    struct NoAllocMockHost {
        sdk::GameInput input{};
        u64 draw_2d_calls = 0u;
        u64 draw_mesh_calls = 0u;
        u64 draw_sprite_calls = 0u;
        u64 hud_calls = 0u;
    } mock{};
    mock.input.width = 1280u;
    mock.input.height = 720u;

    sdk::RenderServiceTable render{};
    render.abi_version = sdk::kContractABIVersion;
    render.struct_size = static_cast<u32>(sizeof(sdk::RenderServiceTable));
    render.upload_texture = [](void*, const sdk::TextureUpload*) -> bool { return true; };
    render.set_camera = [](void*, const sdk::CameraView*) -> bool { return true; };
    render.set_environment = [](void*, const sdk::SceneEnvironment*) -> bool { return true; };
    render.draw_meshes = [](void* h, const sdk::MeshDraw*, usize) -> bool {
        ++static_cast<NoAllocMockHost*>(h)->draw_mesh_calls;
        return true;
    };
    render.draw_sprites = [](void* h, const sdk::SpriteDraw*, usize) -> bool {
        ++static_cast<NoAllocMockHost*>(h)->draw_sprite_calls;
        return true;
    };

    sdk::HostServiceTable svc{};
    svc.abi_version = sdk::kContractABIVersion;
    svc.struct_size = static_cast<u32>(sizeof(sdk::HostServiceTable));
    svc.capability_flags = sdk::kServiceCapInstanceStorage | sdk::kServiceCapInput | sdk::kServiceCapDraw2D |
                           sdk::kServiceCapFrameHUD | sdk::kServiceCapRender;
    svc.host = &mock;
    svc.instance_storage = [](void*, usize, usize) -> void* { return nullptr; };
    svc.read_input = [](void* h, sdk::GameInput* out) -> bool {
        *out = static_cast<NoAllocMockHost*>(h)->input;
        return true;
    };
    svc.draw_2d = [](void* h, const sdk::DrawList2D*) -> bool {
        ++static_cast<NoAllocMockHost*>(h)->draw_2d_calls;
        return true;
    };
    svc.submit_hud = [](void* h, const sdk::FrameHUD*) -> bool {
        ++static_cast<NoAllocMockHost*>(h)->hud_calls;
        return true;
    };
    svc.render = &render;

    SceneHost host{};
    REQUIRE(host.Load(&svc, false));

    // 1. Title scene: 120 steady-state frames.
    for (int w = 0; w < 4; ++w) {
        host.Tick(&svc, 1.0 / 60.0);
        host.RenderExtract(&svc, 1.0);
    }
    {
        fixtures::AllocationCounter title_counter;
        for (int frame = 0; frame < 120; ++frame) {
            host.Tick(&svc, 1.0 / 30.0);
            host.RenderExtract(&svc, 1.0);
        }
        const u64 title_allocs = title_counter.Finish();
        REQUIRE_MESSAGE(title_allocs == 0u, "Title steady-state Tick+RenderExtract performed heap allocations");
    }

    // 2. Field scene (with active movement): 120 steady-state frames.
    host.EnterField(kDaunaMineAreaId, "area024", Vec3{12.0f, 0.0f, 12.0f});
    mock.input.move_x = 0.5f;
    for (int w = 0; w < 4; ++w) {
        host.Tick(&svc, 1.0 / 60.0);
        host.RenderExtract(&svc, 1.0);
    }
    {
        fixtures::AllocationCounter field_counter;
        for (int frame = 0; frame < 120; ++frame) {
            host.Tick(&svc, 1.0 / 30.0);
            host.RenderExtract(&svc, 1.0);
        }
        const u64 steady_state_allocs = field_counter.Finish();
        REQUIRE_MESSAGE(steady_state_allocs == 0u, "Field steady-state Tick+RenderExtract performed heap allocations");
    }

    // 3. Battle scene: 120 steady-state frames.
    mock.input.move_x = 0.0f;
    Enemy gary{};
    gary.id = 1u;
    gary.name = "Gary";
    gary.hp = 85;
    gary.pwr = 14;
    gary.def = 6;
    gary.agl = 11;
    const std::array<Enemy, 1> foes{gary};
    host.EnterBattle(1u, foes, true);
    for (int w = 0; w < 4; ++w) {
        host.Tick(&svc, 1.0 / 60.0);
        host.RenderExtract(&svc, 1.0);
    }
    {
        fixtures::AllocationCounter battle_counter;
        for (int frame = 0; frame < 120; ++frame) {
            host.Tick(&svc, 1.0 / 30.0);
            host.RenderExtract(&svc, 1.0);
        }
        const u64 battle_allocs = battle_counter.Finish();
        REQUIRE_MESSAGE(battle_allocs == 0u, "Battle steady-state Tick+RenderExtract performed heap allocations");
    }

    CHECK(mock.hud_calls >= 360u);
}

TEST_CASE("bof3_shell: GameClock 30Hz accumulator advances 1 step per two 60Hz or four 120Hz frames without dropping "
          "odd-frame edges") {
    struct StepMockHost {
        sdk::GameInput input{};
    };
    StepMockHost mock{};
    sdk::HostServiceTable svc{};
    svc.host = &mock;
    svc.read_input = [](void* h, sdk::GameInput* out) -> bool {
        *out = static_cast<StepMockHost*>(h)->input;
        return true;
    };

    SceneHost host{};
    host.EnterField(kDaunaMineAreaId, "area024", Vec3{12.0f, 0.0f, 12.0f});
    const u64 start_ticks = host.TickCount();
    const u8 start_thirtieths = host.Clock().play_clock.thirtieths;

    // Odd-frame pressed edge (kInputMenu) on frame 0 at 60 Hz (0 steps yet), released on frame 1 (1 step -> menu
    // opens!).
    mock.input.pressed_mask = sdk::kInputMenu;
    host.Tick(&svc, 1.0 / 60.0);
    CHECK(host.TickCount() == start_ticks);
    CHECK(host.ActiveSceneKind() == SceneKind::Field);

    mock.input.pressed_mask = 0u;
    host.Tick(&svc, 1.0 / 60.0);
    CHECK(host.TickCount() == start_ticks + 1u);
    CHECK(host.Clock().play_clock.thirtieths == static_cast<u8>((start_thirtieths + 1u) % 30u));
    CHECK(host.ActiveSceneKind() == SceneKind::Menu);

    // Return from Menu preserves ReturnLocation (area + position).
    mock.input.pressed_mask = sdk::kInputCancel;
    host.Tick(&svc, 1.0 / 60.0);
    mock.input.pressed_mask = 0u;
    host.Tick(&svc, 1.0 / 60.0);
    CHECK(host.ActiveSceneKind() == SceneKind::Field);

    // Four 120 Hz frames advance gameplay by exact 1 discrete 30 Hz step.
    const u64 before_120 = host.TickCount();
    for (int f = 0; f < 4; ++f) {
        host.Tick(&svc, 1.0 / 120.0);
    }
    CHECK(host.TickCount() == before_120 + 1u);
}

TEST_CASE("bof3_shell: ReturnLocation preserved across Battle, Menu, Camp, Inn, and interactive Battle flow resolves "
          "victory") {
    struct BattleMockHost {
        sdk::GameInput input{};
    };
    BattleMockHost mock{};
    sdk::HostServiceTable svc{};
    svc.host = &mock;
    svc.read_input = [](void* h, sdk::GameInput* out) -> bool {
        *out = static_cast<BattleMockHost*>(h)->input;
        return true;
    };

    SceneHost host{};
    host.EnterField(42u, "area042", Vec3{7.5f, 0.0f, 9.25f});
    Enemy slime{};
    slime.id = 9u;
    slime.name = "Slime";
    slime.hp = 1;
    slime.pwr = 1;
    slime.def = 0;
    slime.agl = 1;
    slime.xp = 15;
    slime.money = 25;
    const std::array<Enemy, 1> foes{slime};
    host.EnterBattle(0u, foes, false);
    REQUIRE(host.ActiveSceneKind() == SceneKind::Battle);
    CHECK(host.SavedReturnLocation().valid);
    CHECK(host.SavedReturnLocation().area_id == 42u);

    // Confirm Attack -> Confirm Target -> Execute -> Victory -> Confirm back to Field!
    for (int i = 0; i < 40 && host.ActiveSceneKind() == SceneKind::Battle; ++i) {
        mock.input.pressed_mask = (i % 2 == 0) ? sdk::kInputConfirm : 0u;
        host.Tick(&svc, 1.0 / 30.0);
    }
    CHECK(host.ActiveSceneKind() == SceneKind::Field);
    const auto* field = std::get_if<FieldScene>(&host.ActiveScene());
    REQUIRE(field != nullptr);
    CHECK(field->area_id == 42u);
}

TEST_CASE("bof3_shell: live trace domain query and dev command hit SourceCatalog") {
    SceneHost host{};
    std::array<char, 512> buf{};
    usize out_size = 0u;
    REQUIRE(host.QueryDomainJson("trace", buf.data(), buf.size(), &out_size));
    CHECK(StrView{buf.data(), out_size}.find("\"count\":") != StrView::npos);

    REQUIRE(host.ExecDevCommand("trace SCENA00", buf.data(), buf.size(), &out_size));
    CHECK(StrView{buf.data(), out_size}.find("SCENA00") != StrView::npos);
}

TEST_CASE("bof3_shell: full 1:1 playable game E2E loop (FMV, SCENA00, chests, save/load, fade, battle VFX/popups/boss, "
          "menu sync, SPU PCM)") {
    GameContent content{};
    // 16 directional party sprites (4x4 solid RGBA) so 8-way camera-relative sprites are sampled first.
    for (u32 i = 0u; i < 16u; ++i) {
        sim::RenderImage img{};
        img.width = 4u;
        img.height = 4u;
        img.rgba.assign(4u * 4u * 4u, byte{0xFF});
        content.sprites.push_back(std::move(img));
    }
    // 10 items to verify real item submenu + scrolling past 8 entries + consumption.
    for (u32 i = 1u; i <= 10u; ++i) {
        Item it{};
        it.id = i;
        it.category = 0u;
        it.name = (i == 1u) ? "Healing Herb" : ("Item" + std::to_string(i));
        it.magnitude = 30u;
        content.items.push_back(std::move(it));
    }
    // 2 abilities: affordable Flare (id=1, cost=2) and unaffordable Supernova (id=2, cost=99).
    Ability flare{};
    flare.id = 1u;
    flare.name = "Flare";
    flare.cost = 2u;
    flare.power = 25u;
    content.abilities.push_back(flare);
    Ability nova{};
    nova.id = 2u;
    nova.name = "Supernova";
    nova.cost = 99u;
    nova.power = 200u;
    content.abilities.push_back(nova);

    // Rich FieldMap for area024 with chests, scripted NPC, Save Statue, and setup stream.
    FieldMap area{};
    area.area_id = "area024";
    area.width = 24u;
    area.height = 24u;
    area.corner_heights.assign(24u * 24u, {0.0f, 0.0f, 0.0f, 0.0f});
    area.cell_flags.assign(24u * 24u, CellFlags::None);
    area.setup_lists.push_back({0x10u, 0x01u, 0x00u}); // 1 setup record + terminator
    area.messages.emplace_back("Would you like to Record your adventure?");
    area.message_choices.push_back({"Yes", "No"});

    Placement item_chest{};
    item_chest.id = 10u;
    item_chest.kind = PlacementKind::Chest;
    item_chest.value = 1u; // Healing Herb
    item_chest.position = Vec2{12.0f, 12.2f};
    area.placements.push_back(item_chest);

    Placement zenny_chest{};
    zenny_chest.id = 11u;
    zenny_chest.kind = PlacementKind::Chest;
    zenny_chest.value = 120u; // Not in items -> 120 Zenny
    zenny_chest.position = Vec2{14.0f, 12.2f};
    area.placements.push_back(zenny_chest);

    Placement statue{};
    statue.id = 12u;
    statue.kind = PlacementKind::Actor;
    statue.value = 1u; // Save slot 1
    statue.message_index = 0u;
    statue.position = Vec2{16.0f, 12.2f};
    area.placements.push_back(statue);

    Placement scripted_npc{};
    scripted_npc.id = 13u;
    scripted_npc.kind = PlacementKind::Actor;
    scripted_npc.position = Vec2{18.0f, 12.2f};
    scripted_npc.script_program = {0x90u, 0x01u, 0xFFu}; // SoundSe + end
    area.placements.push_back(scripted_npc);

    content.areas.resize(25u);
    content.areas[kDaunaMineAreaId] = area;

    struct E2eMockHost {
        const GameContent* content = nullptr;
        sdk::GameInput input{};
        std::vector<u64> uploaded_tex_ids{};
        std::vector<sdk::Quad2D> last_quads{};
        std::vector<sdk::SpriteDraw> last_sprites{};
        usize total_mesh_draws = 0u;
        u64 last_music_track = 0u;
    } mock{&content};
    mock.input.width = 640u;
    mock.input.height = 480u;

    sdk::VFSServiceTable vfs{};
    vfs.abi_version = sdk::kContractABIVersion;
    vfs.struct_size = static_cast<u32>(sizeof(sdk::VFSServiceTable));
    vfs.get_content = [](void* h, u64* schema, const void** raw) -> bool {
        *schema = GameContent::kSchema;
        *raw = static_cast<E2eMockHost*>(h)->content;
        return true;
    };

    sdk::RenderServiceTable render{};
    render.abi_version = sdk::kContractABIVersion;
    render.struct_size = static_cast<u32>(sizeof(sdk::RenderServiceTable));
    render.upload_texture = [](void* h, const sdk::TextureUpload* tex) -> bool {
        static_cast<E2eMockHost*>(h)->uploaded_tex_ids.push_back(tex->id);
        return true;
    };
    render.set_camera = [](void*, const sdk::CameraView*) -> bool { return true; };
    render.set_environment = [](void*, const sdk::SceneEnvironment*) -> bool { return true; };
    render.draw_meshes = [](void* h, const sdk::MeshDraw*, usize count) -> bool {
        static_cast<E2eMockHost*>(h)->total_mesh_draws += count;
        return true;
    };
    render.draw_sprites = [](void* h, const sdk::SpriteDraw* sprites, usize count) -> bool {
        auto* m = static_cast<E2eMockHost*>(h);
        m->last_sprites.assign(sprites, sprites + count);
        return true;
    };

    sdk::AudioServiceTable audio{};
    audio.abi_version = sdk::kContractABIVersion;
    audio.struct_size = static_cast<u32>(sizeof(sdk::AudioServiceTable));
    audio.attach_synth = [](void*, const char*, sdk::AudioSynthFn, void*) -> bool { return true; };
    audio.play_music = [](void* h, u64 track_id, f32, bool) -> bool {
        static_cast<E2eMockHost*>(h)->last_music_track = track_id;
        return true;
    };

    sdk::HostServiceTable svc{};
    svc.abi_version = sdk::kContractABIVersion;
    svc.struct_size = static_cast<u32>(sizeof(sdk::HostServiceTable));
    svc.capability_flags = sdk::kServiceCapInstanceStorage | sdk::kServiceCapInput | sdk::kServiceCapDraw2D |
                           sdk::kServiceCapRender | sdk::kServiceCapVFS | sdk::kServiceCapAudio;
    svc.host = &mock;
    svc.instance_storage = [](void*, usize, usize) -> void* { return nullptr; };
    svc.read_input = [](void* h, sdk::GameInput* out) -> bool {
        *out = static_cast<E2eMockHost*>(h)->input;
        return true;
    };
    svc.draw_2d = [](void* h, const sdk::DrawList2D* draw) -> bool {
        auto* m = static_cast<E2eMockHost*>(h);
        m->last_quads.assign(draw->quads, draw->quads + draw->quad_count);
        return true;
    };
    svc.vfs = &vfs;
    svc.render = &render;
    svc.audio = &audio;

    SceneHost host{};
    REQUIRE(host.Load(&svc, false));

    // 1. Audible non-zero SPUSynth PCM output after PlaySfxCue.
    host.PlaySfxCue(1u);
    std::array<i16, 512> pcm{};
    host.SpuSynth()->RenderStereoI16(pcm.data(), 256u);
    bool has_nonzero_pcm = false;
    for (const i16 s : pcm) {
        if (s != 0) {
            has_nonzero_pcm = true;
            break;
        }
    }
    CHECK(has_nonzero_pcm);

    // 2. Enter Field (area024) -> SetupStreamVM hydrated, 8-way camera-relative sprites & follower interpolation.
    host.EnterField(kDaunaMineAreaId, "area024", Vec3{12.0f, 0.0f, 12.0f});
    auto* field = std::get_if<FieldScene>(&host.ActiveScene());
    REQUIRE(field != nullptr);
    CHECK(field->setup_records_executed > 0u);
    const std::array<CharacterForm, 2> two_party{CharacterForm::RyuChild, CharacterForm::Rei};
    field->controller.SetParty(two_party);
    mock.input.move_x = 1.0f;
    host.Tick(&svc, 1.0 / 30.0);
    mock.input.move_x = 0.0f;
    host.RenderExtract(&svc, 0.5);
    CHECK(mock.last_sprites.size() >= 2u);
    CHECK(mock.last_sprites[0].texture_id >= 0x300000ULL);
    CHECK(mock.last_sprites[0].texture_id < 0x300010ULL);

    // 3. SCENA00 story ScenarioAction execution.
    host.RunScenarioInit(0u);
    CHECK(host.ScenarioState().scenario_id == 0u);

    // 4. Real Chest item pickup + Zenny chest.
    host.EnterField(kDaunaMineAreaId, "area024", Vec3{12.0f, 0.0f, 12.0f});
    mock.input.pressed_mask = sdk::kInputConfirm;
    host.Tick(&svc, 1.0 / 30.0);
    mock.input.pressed_mask = 0u;
    CHECK(party::StackCount(host.Inventory(), ::core::StrID("item.0.1")) == 1);
    field = std::get_if<FieldScene>(&host.ActiveScene());
    REQUIRE(field != nullptr);
    CHECK(field->dialogue_box.Active());

    const i64 zenny_before = host.Inventory().currency;
    host.EnterField(kDaunaMineAreaId, "area024", Vec3{14.0f, 0.0f, 12.0f});
    mock.input.pressed_mask = sdk::kInputConfirm;
    host.Tick(&svc, 1.0 / 30.0);
    mock.input.pressed_mask = 0u;
    CHECK(host.Inventory().currency == zenny_before + 120);

    // 5. Save Statue Yes/No choice -> saves slot 1 & opens "Recorded your adventure.", plus dev save/load.
    host.EnterField(kDaunaMineAreaId, "area024", Vec3{16.0f, 0.0f, 12.0f});
    mock.input.pressed_mask = sdk::kInputConfirm;
    host.Tick(&svc, 1.0 / 30.0); // Opens Save Statue Yes/No prompt
    mock.input.pressed_mask = 0u;
    for (int i = 0; i < 6; ++i) {
        mock.input.pressed_mask = sdk::kInputConfirm;
        host.Tick(&svc, 1.0 / 30.0); // Fast-forward typing & confirm "Yes" (choice 0)
    }
    mock.input.pressed_mask = 0u;
    field = std::get_if<FieldScene>(&host.ActiveScene());
    REQUIRE(field != nullptr);
    CHECK(field->last_dialogue_choice == 0);

    // Mutate state then restore from Slot 1 via LoadFromSlot (same path used by Title LoadSaveSlot).
    const i64 saved_zenny = host.Inventory().currency;
    host.Inventory().currency = 99999;
    host.EnterField(10u, "area010", Vec3{2.0f, 0.0f, 2.0f});
    REQUIRE(host.LoadFromSlot(1u));
    CHECK(host.Inventory().currency == saved_zenny);
    field = std::get_if<FieldScene>(&host.ActiveScene());
    REQUIRE(field != nullptr);
    CHECK(field->area_id == kDaunaMineAreaId);
    CHECK(field->controller.Leader().position.x == doctest::Approx(16.0f).epsilon(0.1));

    // 6. Portal 60 Hz fullscreen fade overlay quad.
    host.BeginFieldWarpFade(kDaunaMineAreaId, "area024", Vec3{12.0f, 0.0f, 12.0f}, false);
    host.Tick(&svc, 1.0 / 60.0);
    host.Tick(&svc, 1.0 / 60.0);
    CHECK(host.FadeState().active);
    CHECK(host.FadeState().alpha > 0.0f);
    host.RenderExtract(&svc, 1.0);
    bool found_fade_quad = false;
    for (const auto& q : mock.last_quads) {
        if (q.w == doctest::Approx(1.0f) && q.h == doctest::Approx(1.0f) && q.color.a > 0.0f) {
            found_fade_quad = true;
            break;
        }
    }
    CHECK(found_fade_quad);
    // Complete fade.
    for (int i = 0; i < 60 && host.FadeState().active; ++i) {
        host.Tick(&svc, 1.0 / 60.0);
    }
    CHECK_FALSE(host.FadeState().active);

    // 7. Battle: real item submenu (>8 items scroll + consumption), ability submenu AP check, spell VFX mesh draw,
    // boss034 tick, party+enemy popups, victory & ReturnLocation.
    for (u32 i = 2u; i <= 10u; ++i) {
        (void)party::AddStack(host.Inventory(), ::core::StrID("item.0." + std::to_string(i)), 1);
    }
    Enemy mikba{};
    mikba.id = 34u;
    mikba.name = "Mikba";
    mikba.hp = 60;
    mikba.pwr = 12;
    mikba.def = 2;
    mikba.agl = 5;
    mikba.xp = 40;
    mikba.money = 80;
    mikba.boss = true;
    const std::array<Enemy, 1> boss_foes{mikba};
    host.EnterBattle(34u, boss_foes, true);
    auto* battle = std::get_if<BattleScene>(&host.ActiveScene());
    REQUIRE(battle != nullptr);
    CHECK(battle->boss_ctx.boss_id == 34u);

    // Cast Flare (id=1) via committed command -> verify BMagic VFX mesh draw + enemy & party popups.
    const sim::Entity ryu = host.Roster().active_members[0];
    host.Registry().get<party::Vitals>(ryu).ap = 10;
    battle->committed.emplace_back(
        ryu, CommandChoice{.kind = ActionKind::Ability, .action_id = 1u, .target = battle->enemies[0]});
    battle->phase = BattlePhase::Execute;
    battle->action_ticks = 16u;
    mock.total_mesh_draws = 0u;
    for (int i = 0; i < 96 && battle->phase == BattlePhase::Execute; ++i) {
        host.Tick(&svc, 1.0 / 30.0);
        host.RenderExtract(&svc, 1.0);
    }
    CHECK(mock.total_mesh_draws > 0u);
    CHECK_FALSE(battle->popups.empty());

    // Use Healing Herb item -> verify stack decremented and party heal popup spawned.
    host.Registry().get<party::Vitals>(ryu).hp = 10;
    const i64 herbs_before = party::StackCount(host.Inventory(), ::core::StrID("item.0.1"));
    battle->popups.clear();
    battle->committed.clear();
    battle->committed.emplace_back(ryu, CommandChoice{.kind = ActionKind::Item, .action_id = 1u, .target = ryu});
    battle->phase = BattlePhase::Execute;
    battle->action_ticks = 12u;
    for (int i = 0; i < 14; ++i) {
        host.Tick(&svc, 1.0 / 30.0);
    }
    CHECK(party::StackCount(host.Inventory(), ::core::StrID("item.0.1")) == herbs_before - 1);
    bool saw_heal_popup = false;
    for (const auto& p : battle->popups) {
        if (p.popup.heal) saw_heal_popup = true;
    }
    CHECK(saw_heal_popup);

    // 8. CampMenu live config + formation sync -> Escape -> WorldMap -> Fishing -> FairyVillage.
    host.EnterMenu(menu::CampMenuTab::Config, true);
    auto* menu_scene = std::get_if<MenuScene>(&host.ActiveScene());
    REQUIRE(menu_scene != nullptr);
    menu_scene->config.window_skin = 2u;
    menu_scene->config.message_speed = 2u;
    menu_scene->config.stereo = false;
    menu_scene->camp_menu.SetFormation(battle::FormationId::Defense);
    host.Tick(&svc, 1.0 / 30.0);
    CHECK(host.WindowStyle() == 2u);
    CHECK(host.MessageSpeed() == 2u);
    CHECK(host.MonoSound());
    CHECK(host.ActiveFormation() == battle::FormationId::Defense);

    REQUIRE(host.EnterFishing(0u));
    CHECK(host.ActiveSceneKind() == SceneKind::Fishing);
    host.EnterFairyVillage(field::CommuZone::VillageHub);
    CHECK(host.ActiveSceneKind() == SceneKind::FairyVillage);
}

TEST_CASE("bof3_shell: 1:1 field walk stride (0->9->0->18), facing mirror, battle bplchar anims, execute spell window, "
          "NPC interpolation, and HUD labels") {
    auto make_solid_image = [](u8 r, u8 g, u8 b) -> sim::RenderImage {
        sim::RenderImage img{};
        img.width = 4u;
        img.height = 4u;
        img.rgba.resize(4u * 4u * 4u);
        for (usize p = 0u; p < 16u; ++p) {
            img.rgba[p * 4u + 0u] = byte{r};
            img.rgba[p * 4u + 1u] = byte{g};
            img.rgba[p * 4u + 2u] = byte{b};
            img.rgba[p * 4u + 3u] = byte{0xFFu};
        }
        return img;
    };

    GameContent content{};
    content.sprites.resize(34u);
    for (usize i = 0u; i < content.sprites.size(); ++i) {
        content.sprites[i] = make_solid_image(static_cast<u8>(i * 7u), 0x40u, 0x80u);
    }
    content.party_animations.resize(34u);
    // Distinct idle vs attack colors at canonical battle slot 27 (Ryu).
    content.party_animations[kBattleSpriteBase + 0u].idle.frames.push_back(make_solid_image(0x11u, 0x22u, 0x33u));
    content.party_animations[kBattleSpriteBase + 0u].idle.steps.push_back({4u, 0u});
    content.party_animations[kBattleSpriteBase + 0u].attack.frames.push_back(make_solid_image(0xEEu, 0x44u, 0x11u));
    content.party_animations[kBattleSpriteBase + 0u].attack.steps.push_back({4u, 0u});

    Ability flare{};
    flare.id = 1u;
    flare.name = "Flare";
    flare.cost = 2u;
    flare.power = 25u;
    content.abilities.push_back(flare);

    FieldMap area{};
    area.area_id = "area024";
    area.width = 24u;
    area.height = 24u;
    area.corner_heights.assign(24u * 24u, {0.0f, 0.0f, 0.0f, 0.0f});
    area.cell_flags.assign(24u * 24u, CellFlags::None);
    area.grid.assign(24u * 24u, 1u);

    Placement patrol_npc{};
    patrol_npc.id = 77u;
    patrol_npc.kind = PlacementKind::Actor;
    patrol_npc.position = Vec2{6.0f, 10.0f};
    patrol_npc.waypoints = {Vec2{6.0f, 10.0f}, Vec2{14.0f, 10.0f}};
    patrol_npc.speed = 6.0f;
    patrol_npc.route_loops = true;
    patrol_npc.image = make_solid_image(0x20u, 0xC0u, 0x20u);
    area.placements.push_back(patrol_npc);

    content.areas.resize(25u);
    content.areas[kDaunaMineAreaId] = area;

    struct AnimMockHost {
        const GameContent* content = nullptr;
        sdk::GameInput input{};
        std::vector<sdk::SpriteDraw> last_sprites{};
        std::vector<u8> last_battle_party_r{};
        usize last_mesh_draw_count = 0u;
        usize last_hud_label_count = 0u;
    } mock{&content};
    mock.input.width = 640u;
    mock.input.height = 480u;

    sdk::VFSServiceTable vfs{};
    vfs.abi_version = sdk::kContractABIVersion;
    vfs.struct_size = static_cast<u32>(sizeof(sdk::VFSServiceTable));
    vfs.get_content = [](void* h, u64* schema, const void** raw) -> bool {
        *schema = GameContent::kSchema;
        *raw = static_cast<AnimMockHost*>(h)->content;
        return true;
    };

    sdk::RenderServiceTable render{};
    render.abi_version = sdk::kContractABIVersion;
    render.struct_size = static_cast<u32>(sizeof(sdk::RenderServiceTable));
    render.upload_texture = [](void* h, const sdk::TextureUpload* tex) -> bool {
        if (tex->id == 0x710000ULL && tex->rgba8 != nullptr && tex->byte_count >= 4u) {
            static_cast<AnimMockHost*>(h)->last_battle_party_r.push_back(tex->rgba8[0]);
        }
        return true;
    };
    render.set_camera = [](void*, const sdk::CameraView*) -> bool { return true; };
    render.set_environment = [](void*, const sdk::SceneEnvironment*) -> bool { return true; };
    render.draw_meshes = [](void* h, const sdk::MeshDraw*, usize count) -> bool {
        static_cast<AnimMockHost*>(h)->last_mesh_draw_count = count;
        return true;
    };
    render.draw_sprites = [](void* h, const sdk::SpriteDraw* sprites, usize count) -> bool {
        auto* m = static_cast<AnimMockHost*>(h);
        m->last_sprites.assign(sprites, sprites + count);
        return true;
    };

    sdk::HostServiceTable svc{};
    svc.abi_version = sdk::kContractABIVersion;
    svc.struct_size = static_cast<u32>(sizeof(sdk::HostServiceTable));
    svc.capability_flags = sdk::kServiceCapInstanceStorage | sdk::kServiceCapInput | sdk::kServiceCapDraw2D |
                           sdk::kServiceCapRender | sdk::kServiceCapVFS | sdk::kServiceCapFrameHUD;
    svc.host = &mock;
    svc.instance_storage = [](void*, usize, usize) -> void* { return nullptr; };
    svc.read_input = [](void* h, sdk::GameInput* out) -> bool {
        *out = static_cast<AnimMockHost*>(h)->input;
        return true;
    };
    svc.draw_2d = [](void*, const sdk::DrawList2D*) -> bool { return true; };
    svc.submit_hud = [](void* h, const sdk::FrameHUD* hud) -> bool {
        static_cast<AnimMockHost*>(h)->last_hud_label_count = hud->label_count;
        return true;
    };
    svc.vfs = &vfs;
    svc.render = &render;

    SceneHost host{};
    REQUIRE(host.Load(&svc, false));

    // (e) Title & Menu expose FrameHUD labels consistently via SubmitUiBatchWithFade.
    host.EnterMenu(menu::CampMenuTab::Item, false);
    host.RenderExtract(&svc, 1.0);
    CHECK(mock.last_hud_label_count > 0u);

    // (a) Walking Ryu cycles 0 -> 9 -> 0 -> 18 (never slot 1 Nina) with correct flip_x.
    host.EnterField(kDaunaMineAreaId, "area024", Vec3{12.0f, 0.0f, 12.0f});
    mock.input.held_mask = sdk::kInputRight;
    bool saw_stand = false;
    bool saw_left_step = false;
    bool saw_right_step = false;
    bool saw_wrong_slot = false;
    for (int i = 0; i < 24; ++i) {
        host.Tick(&svc, 1.0 / 30.0);
        host.RenderExtract(&svc, 1.0);
        REQUIRE_FALSE(mock.last_sprites.empty());
        const u64 rel_slot = mock.last_sprites[0].texture_id - 0x300000ULL;
        if (rel_slot == 0u) {
            saw_stand = true;
        } else if (rel_slot == kFieldSpriteStride) {
            saw_left_step = true;
        } else if (rel_slot == 2u * kFieldSpriteStride) {
            saw_right_step = true;
        } else {
            saw_wrong_slot = true;
        }
    }
    CHECK(saw_stand);
    CHECK(saw_left_step);
    CHECK(saw_right_step);
    CHECK_FALSE(saw_wrong_slot);

    // Facing right (screen-right octant 1..3) mirrors horizontally; facing left keeps native orientation.
    auto* field = std::get_if<FieldScene>(&host.ActiveScene());
    REQUIRE(field != nullptr);
    mock.input.held_mask = 0u;
    const i32 cam_oct = static_cast<i32>(std::lround(field->controller.Camera().YawRadians() / (math::kPi * 0.25f)));
    field->controller.SetLeaderFacing(static_cast<u8>((cam_oct + 2) & 7));
    host.RenderExtract(&svc, 1.0);
    REQUIRE_FALSE(mock.last_sprites.empty());
    CHECK(mock.last_sprites[0].mirror);

    field->controller.SetLeaderFacing(static_cast<u8>((cam_oct + 6) & 7));
    host.RenderExtract(&svc, 1.0);
    REQUIRE_FALSE(mock.last_sprites.empty());
    CHECK_FALSE(mock.last_sprites[0].mirror);

    // (d) NPC patrol sub-tick interpolation smoothly interpolates prev_position -> position at 60 Hz (alpha ~ 0.5).
    host.EnterField(kDaunaMineAreaId, "area024", Vec3{12.0f, 0.0f, 12.0f});
    host.Tick(&svc, 1.0 / 30.0); // Advances NPC by 6.0 * (1/30) = 0.2 tiles: prev=6.0, curr=6.2
    host.Tick(&svc, 1.0 / 60.0); // 0 simulation steps, GameClock alpha = 0.5 -> interpolated x = 6.1
    host.RenderExtract(&svc, 0.5);
    REQUIRE(mock.last_sprites.size() >= 2u);
    CHECK(mock.last_sprites[1].position.x == doctest::Approx(6.1f).epsilon(0.02f));

    // (b) & (c) Battle party samples party_animations[27 + slot] (idle vs attack) and Execute plays full spell VFX.
    Enemy slime{};
    slime.id = 9u;
    slime.name = "Slime";
    slime.hp = 80;
    slime.pwr = 2;
    slime.def = 1;
    slime.agl = 1;
    const std::array<Enemy, 1> foes{slime};
    host.EnterBattle(0u, foes, false);
    auto* battle = std::get_if<BattleScene>(&host.ActiveScene());
    REQUIRE(battle != nullptr);

    // Command phase -> samples idle frame (R=0x11) from party_animations[27].
    mock.last_battle_party_r.clear();
    host.RenderExtract(&svc, 1.0);
    REQUIRE_FALSE(mock.last_battle_party_r.empty());
    CHECK(mock.last_battle_party_r.back() == 0x11u);

    // Trigger Execute phase with Flare -> samples attack frame (R=0xEE) and emits VFX meshes before resolving round.
    const sim::Entity ryu = host.Roster().active_members[0];
    host.Registry().get<party::Vitals>(ryu).ap = 10;
    battle->committed.emplace_back(
        ryu, CommandChoice{.kind = ActionKind::Ability, .action_id = 1u, .target = battle->enemies[0]});
    battle->phase = BattlePhase::Execute;
    battle->action_ticks = 16u;

    host.Tick(&svc, 1.0 / 30.0);
    host.RenderExtract(&svc, 1.0);
    CHECK(battle->phase == BattlePhase::Execute);
    CHECK(mock.last_battle_party_r.back() == 0xEEu);
    CHECK(mock.last_mesh_draw_count > 0u);

    // Advance until spell + execution window finishes -> resolves round and emits damage popups.
    for (int i = 0; i < 96 && battle->phase == BattlePhase::Execute; ++i) {
        host.Tick(&svc, 1.0 / 30.0);
        host.RenderExtract(&svc, 1.0);
    }
    CHECK(battle->phase != BattlePhase::Execute);
    CHECK_FALSE(battle->popups.empty());
}

TEST_CASE("bof3_shell: SCENA00 Dauna Mine wiring, CampScene actions/UI, WorldMap/Fishing/FairyVillage cameras+HUD, "
          "and Boss HP sync + retreat") {
    auto make_solid_image = [](u8 r, u8 g, u8 b) -> sim::RenderImage {
        sim::RenderImage img{};
        img.width = 4u;
        img.height = 4u;
        img.rgba.resize(4u * 4u * 4u);
        for (usize p = 0u; p < 16u; ++p) {
            img.rgba[p * 4u + 0u] = byte{r};
            img.rgba[p * 4u + 1u] = byte{g};
            img.rgba[p * 4u + 2u] = byte{b};
            img.rgba[p * 4u + 3u] = byte{0xFFu};
        }
        return img;
    };

    GameContent content{};
    content.sprites.resize(8u);
    for (usize i = 0u; i < content.sprites.size(); ++i) {
        content.sprites[i] = make_solid_image(static_cast<u8>(0x20u + i * 16u), 0x80u, 0xC0u);
    }

    FieldMap dauna{};
    dauna.area_id = "area024";
    dauna.width = 128u;
    dauna.height = 128u;
    dauna.corner_heights.assign(128u * 128u, {0.0f, 0.0f, 0.0f, 0.0f});
    dauna.cell_flags.assign(128u * 128u, CellFlags::None);
    dauna.grid.assign(128u * 128u, 1u);

    FieldMap world_area{};
    world_area.area_id = "area016";
    world_area.width = 16u;
    world_area.height = 16u;
    world_area.atlas_width = 4u;
    world_area.atlas_height = 4u;
    world_area.atlas.assign(4u * 4u * 4u, byte{0x7Fu});
    world_area.corner_heights.assign(16u * 16u, {0.0f, 0.0f, 0.0f, 0.0f});
    world_area.cell_flags.assign(16u * 16u, CellFlags::None);
    world_area.grid.assign(16u * 16u, 1u);

    content.areas.resize(27u);
    content.areas[16u] = world_area;
    content.areas[kDaunaMineAreaId] = dauna;
    content.areas[26u] = dauna;
    content.areas[26u].area_id = "area026";

    WorldMapContent::Region region{};
    region.area = 16u;
    WorldMapContent::Landmark n0{};
    n0.area = kDaunaMineAreaId;
    n0.position = Vec2{4.0f, 4.0f};
    WorldMapContent::Landmark n1{};
    n1.area = 30u;
    n1.spot = 1u;
    n1.position = Vec2{8.0f, 4.0f};
    region.landmarks.push_back(n0);
    region.landmarks.push_back(n1);
    content.world_map.regions.push_back(region);

    struct FullMockHost {
        const GameContent* content = nullptr;
        sdk::GameInput input{};
        std::vector<u64> uploaded_tex_ids{};
        std::vector<sdk::SpriteDraw> last_sprites{};
        std::vector<sdk::Quad2D> last_quads{};
        usize last_mesh_draw_count = 0u;
        usize last_hud_label_count = 0u;
        bool last_camera_active = false;
        u32 set_camera_calls = 0u;
        u32 set_env_calls = 0u;
    } mock{&content};
    mock.input.width = 640u;
    mock.input.height = 480u;

    sdk::VFSServiceTable vfs{};
    vfs.abi_version = sdk::kContractABIVersion;
    vfs.struct_size = static_cast<u32>(sizeof(sdk::VFSServiceTable));
    vfs.get_content = [](void* h, u64* schema, const void** raw) -> bool {
        *schema = GameContent::kSchema;
        *raw = static_cast<FullMockHost*>(h)->content;
        return true;
    };

    sdk::RenderServiceTable render{};
    render.abi_version = sdk::kContractABIVersion;
    render.struct_size = static_cast<u32>(sizeof(sdk::RenderServiceTable));
    render.upload_texture = [](void* h, const sdk::TextureUpload* tex) -> bool {
        static_cast<FullMockHost*>(h)->uploaded_tex_ids.push_back(tex->id);
        return true;
    };
    render.set_camera = [](void* h, const sdk::CameraView* cam) -> bool {
        auto* m = static_cast<FullMockHost*>(h);
        ++m->set_camera_calls;
        m->last_camera_active = (cam != nullptr && cam->distance > 0.0f && cam->focal_length > 0.0f);
        return true;
    };
    render.set_environment = [](void* h, const sdk::SceneEnvironment*) -> bool {
        ++static_cast<FullMockHost*>(h)->set_env_calls;
        return true;
    };
    render.draw_meshes = [](void* h, const sdk::MeshDraw*, usize count) -> bool {
        static_cast<FullMockHost*>(h)->last_mesh_draw_count = count;
        return true;
    };
    render.draw_sprites = [](void* h, const sdk::SpriteDraw* sprites, usize count) -> bool {
        static_cast<FullMockHost*>(h)->last_sprites.assign(sprites, sprites + count);
        return true;
    };

    sdk::HostServiceTable svc{};
    svc.abi_version = sdk::kContractABIVersion;
    svc.struct_size = static_cast<u32>(sizeof(sdk::HostServiceTable));
    svc.capability_flags = sdk::kServiceCapInstanceStorage | sdk::kServiceCapInput | sdk::kServiceCapDraw2D |
                           sdk::kServiceCapRender | sdk::kServiceCapVFS | sdk::kServiceCapFrameHUD;
    svc.host = &mock;
    svc.instance_storage = [](void*, usize, usize) -> void* { return nullptr; };
    svc.read_input = [](void* h, sdk::GameInput* out) -> bool {
        *out = static_cast<FullMockHost*>(h)->input;
        return true;
    };
    svc.draw_2d = [](void* h, const sdk::DrawList2D* draw) -> bool {
        static_cast<FullMockHost*>(h)->last_quads.assign(draw->quads, draw->quads + draw->quad_count);
        return true;
    };
    svc.submit_hud = [](void* h, const sdk::FrameHUD* hud) -> bool {
        static_cast<FullMockHost*>(h)->last_hud_label_count = hud->label_count;
        return true;
    };
    svc.vfs = &vfs;
    svc.render = &render;

    SceneHost host{};
    REQUIRE(host.Load(&svc, false));

    // (a) Title EnterNewGame -> opening scene==5, step==0, mode=="Field", active_scenario_id==0 (SCENA00).
    for (int i = 0; i < 120 && host.ActiveSceneKind() == SceneKind::Title; ++i) {
        mock.input.pressed_mask = (i % 2 == 0) ? sdk::kInputMenu : 0u;
        host.Tick(&svc, 1.0 / 30.0);
    }
    mock.input.pressed_mask = 0u;
    REQUIRE(host.ActiveSceneKind() == SceneKind::Field);
    CHECK(StrView{host.ActiveModeName()} == "Field");
    CHECK(host.SceneNumber() == 5u);
    CHECK(host.SceneStep() == 0u);
    CHECK(host.ActiveScenarioId() == story::Id(story::Chapter::DaunaMine));
    CHECK(host.ScenarioState().scenario_id == 0u);
    CHECK_FALSE(host.ScenarioState().script_active);
    mock.last_sprites.clear();
    host.RenderExtract(&svc, 1.0);
    bool saw_world_field_sprite = false;
    for (const auto& sp : mock.last_sprites) {
        if (sp.world_space) {
            saw_world_field_sprite = true;
            CHECK(sp.pivot.y == doctest::Approx(1.0f));
        }
    }
    CHECK(saw_world_field_sprite);

    // Step onto Dauna Mine Whelp crystal trigger (99, 20) -> triggers SCENA00 SetCellPalette + Gary & Mogu boss battle.
    host.EnterField(kDaunaMineAreaId, "area024", Vec3{99.2f, 0.0f, 20.2f});
    host.Tick(&svc, 1.0 / 30.0);
    CHECK(host.ActiveSceneKind() == SceneKind::Battle);
    mock.last_sprites.clear();
    host.RenderExtract(&svc, 1.0);
    bool saw_world_battle_sprite = false;
    for (const auto& sp : mock.last_sprites) {
        if (sp.world_space) {
            saw_world_battle_sprite = true;
            CHECK(sp.pivot.y == doctest::Approx(1.0f));
        }
    }
    CHECK(saw_world_battle_sprite);
    CHECK(host.Flags().Test(1u));
    CHECK(host.RenderEmitter().CellGetPalette(99u, 20u).value_or(0u) == 20u);
    if (const auto* b = std::get_if<BattleScene>(&host.ActiveScene())) {
        CHECK(b->encounter_id == 1u);
    }

    // (b) CampScene: real leader texture ID (never 0), Diary save + dialogue window, Skill Desk -> Skill menu, Menu
    // key.
    host.EnterField(kDaunaMineAreaId, "area024", Vec3{12.0f, 0.0f, 12.0f});
    host.EnterCamp(kDaunaMineAreaId);
    auto* camp = std::get_if<CampSceneState>(&host.ActiveScene());
    REQUIRE(camp != nullptr);
    mock.last_sprites.clear();
    host.RenderExtract(&svc, 1.0);
    REQUIRE_FALSE(mock.last_sprites.empty());
    CHECK(mock.last_sprites[0].texture_id == kSpriteTexBaseId);

    // Find DiaryPedestal station and interact -> saves slot 1, plays confirm SFX, opens camp dialogue window.
    Vec3 diary_pos{0.0f};
    Vec3 skill_pos{0.0f};
    for (const auto& st : camp->scene.Stations()) {
        if (st.kind == menu::CampStationKind::DiaryPedestal) diary_pos = st.position;
        if (st.kind == menu::CampStationKind::SkillDesk) skill_pos = st.position;
    }
    const u32 sfx_before_diary = host.SfxCueCount();
    camp->scene.SetLeaderPosition(diary_pos);
    mock.input.pressed_mask = sdk::kInputConfirm;
    host.Tick(&svc, 1.0 / 30.0);
    mock.input.pressed_mask = 0u;
    CHECK(host.SfxCueCount() > sfx_before_diary);
    CHECK_FALSE(camp->scene.ActiveDialogue().empty());
    mock.last_hud_label_count = 0u;
    host.RenderExtract(&svc, 1.0);
    CHECK(mock.last_hud_label_count > 0u);

    // Interact with SkillDesk -> opens CampMenu on Skill tab.
    camp->scene.SetLeaderPosition(skill_pos);
    mock.input.pressed_mask = sdk::kInputConfirm;
    host.Tick(&svc, 1.0 / 30.0);
    mock.input.pressed_mask = 0u;
    REQUIRE(host.ActiveSceneKind() == SceneKind::Menu);
    if (const auto* ms = std::get_if<MenuScene>(&host.ActiveScene())) {
        CHECK(ms->camp_menu.ActiveTab() == menu::CampMenuTab::Skill);
    }

    // Pressing Menu button inside Camp -> opens CampMenu.
    host.EnterCamp(kDaunaMineAreaId);
    mock.input.pressed_mask = sdk::kInputMenu;
    host.Tick(&svc, 1.0 / 30.0);
    mock.input.pressed_mask = 0u;
    CHECK(host.ActiveSceneKind() == SceneKind::Menu);

    // (c) WorldMap: uploads atlas texture, sets active camera + environment, flushes emitter pins/leader meshes.
    REQUIRE(host.EnterWorldMap(16u, nullptr, nullptr));
    mock.uploaded_tex_ids.clear();
    mock.set_camera_calls = 0u;
    mock.set_env_calls = 0u;
    mock.last_camera_active = false;
    mock.last_mesh_draw_count = 0u;
    host.RenderExtract(&svc, 1.0);
    CHECK(mock.set_camera_calls > 0u);
    CHECK(mock.last_camera_active);
    CHECK(mock.set_env_calls > 0u);
    CHECK(mock.last_mesh_draw_count > 0u);
    bool uploaded_wm_atlas = false;
    for (const u64 tid : mock.uploaded_tex_ids) {
        if (tid == kAtlasTexBaseId + 16u) uploaded_wm_atlas = true;
    }
    CHECK(uploaded_wm_atlas);

    // (d) Fishing & FairyVillage: set active 3D camera + environment + draw meshes + 9-slice HUD labels.
    REQUIRE(host.EnterFishing(0u));
    mock.set_camera_calls = 0u;
    mock.set_env_calls = 0u;
    mock.last_camera_active = false;
    mock.last_mesh_draw_count = 0u;
    mock.last_hud_label_count = 0u;
    host.RenderExtract(&svc, 1.0);
    CHECK(mock.set_camera_calls > 0u);
    CHECK(mock.last_camera_active);
    CHECK(mock.set_env_calls > 0u);
    CHECK(mock.last_mesh_draw_count > 0u);
    CHECK(mock.last_hud_label_count > 0u);

    host.EnterFairyVillage(field::CommuZone::VillageHub);
    mock.set_camera_calls = 0u;
    mock.set_env_calls = 0u;
    mock.last_camera_active = false;
    mock.last_mesh_draw_count = 0u;
    mock.last_hud_label_count = 0u;
    host.RenderExtract(&svc, 1.0);
    CHECK(mock.set_camera_calls > 0u);
    CHECK(mock.last_camera_active);
    CHECK(mock.set_env_calls > 0u);
    CHECK(mock.last_mesh_draw_count > 0u);
    CHECK(mock.last_hud_label_count > 0u);

    // (e) Boss HP sync -> phase tier escalation & scripted retreat trigger (boss002 Nue has_retreat_hp=true).
    Enemy nue{};
    nue.id = 2u;
    nue.name = "Nue";
    nue.hp = 100;
    nue.pwr = 8;
    nue.def = 10;
    nue.agl = 5;
    nue.boss = true;
    const std::array<Enemy, 1> nue_foes{nue};
    host.EnterBattle(2u, nue_foes, true);
    auto* battle = std::get_if<BattleScene>(&host.ActiveScene());
    REQUIRE(battle != nullptr);
    REQUIRE(battle->enemies.size() == 1u);
    CHECK(battle->boss_ctx.phase_tier == 1u);
    CHECK_FALSE(battle->boss_ctx.retreat_triggered);

    const sim::Entity ryu = host.Roster().active_members[0];
    host.Registry().get<party::Vitals>(battle->enemies[0]).hp = 45;
    battle->committed.emplace_back(ryu, CommandChoice{.kind = ActionKind::Defend, .target = ryu});
    battle->phase = BattlePhase::Execute;
    battle->action_ticks = 2u;
    for (int i = 0; i < 6 && battle->phase == BattlePhase::Execute; ++i) {
        host.Tick(&svc, 1.0 / 30.0);
    }
    CHECK(battle->boss_ctx.parts[0].hp <= 45);
    CHECK(battle->boss_ctx.phase_tier >= 2u);
    CHECK_FALSE(battle->boss_ctx.retreat_triggered);

    // Drop Nue below 25% HP -> retreat_triggered transitions to Victory with retreat banner.
    host.Registry().get<party::Vitals>(battle->enemies[0]).hp = 20;
    battle->committed.emplace_back(ryu, CommandChoice{.kind = ActionKind::Defend, .target = ryu});
    battle->phase = BattlePhase::Execute;
    battle->action_ticks = 2u;
    for (int i = 0; i < 6 && battle->phase == BattlePhase::Execute; ++i) {
        host.Tick(&svc, 1.0 / 30.0);
    }
    CHECK(battle->boss_ctx.retreat_triggered);
    CHECK(battle->phase == BattlePhase::Victory);
    CHECK(battle->banner.find("retreat") != Str::npos);
}

TEST_CASE("bof3_shell: full-game audio cues, tactical battle, dragon transform, victory level-up, and camp L1/R1") {
    SceneHost host;
    u32 play_sound_calls = 0u;
    u32 set_volume_calls = 0u;
    bool last_mono = false;
    struct AudioProbe {
        u32* sound_calls = nullptr;
        u32* vol_calls = nullptr;
        bool* mono = nullptr;
    } probe{&play_sound_calls, &set_volume_calls, &last_mono};

    sdk::AudioServiceTable audio_tbl{};
    audio_tbl.abi_version = sdk::kContractABIVersion;
    audio_tbl.struct_size = static_cast<u32>(sizeof(audio_tbl));
    audio_tbl.play_sound = [](void* h, const sdk::SoundCue*) noexcept -> bool {
        ++(*static_cast<AudioProbe*>(h)->sound_calls);
        return true;
    };
    audio_tbl.set_volume = [](void* h, f32, f32, f32, bool mono) noexcept -> bool {
        auto* p = static_cast<AudioProbe*>(h);
        ++(*p->vol_calls);
        *p->mono = mono;
        return true;
    };
    sdk::HostServiceTable svc{};
    svc.abi_version = sdk::kContractABIVersion;
    svc.struct_size = static_cast<u32>(sizeof(svc));
    svc.capability_flags = sdk::kServiceCapAudio;
    svc.host = &probe;
    svc.audio = &audio_tbl;

    CHECK(host.Load(&svc, false));
    CHECK(set_volume_calls >= 1u);
    host.PlaySfxCue(2u);
    CHECK(play_sound_calls >= 1u);

    menu::CampMenuConfig cfg{};
    cfg.stereo = false;
    host.ApplyMenuConfig(cfg, battle::FormationId::Attack);
    CHECK(last_mono);

    // Multi-act story party setup + trailing followers on field.
    host.EnterField(24u, "area024");
    host.RunScenarioInit(story::Id(story::Chapter::AdultTimeskip));
    if (auto* field = std::get_if<FieldScene>(&host.ActiveScene())) {
        CHECK(field->controller.Party().size() >= 2u);
    }

    // CampMenu L1/R1 member cycling across tabs.
    host.EnterMenu(menu::CampMenuTab::Status, false);
    if (auto* ms = std::get_if<MenuScene>(&host.ActiveScene())) {
        menu::CampMenuBindings bindings{&host.Registry(), &host.Roster(), &host.Inventory(),
                                        host.Content(),   &ms->config,    ms->in_dungeon};
        CHECK(ms->camp_menu.SelectedMemberIndex() == 0u);
        (void)ms->camp_menu.Tick(0u, sdk::kInputNext, bindings);
        CHECK(ms->camp_menu.SelectedMemberIndex() == 1u);
        CHECK(ms->camp_menu.LastSfx() == menu::CampMenuSfx::Cursor);
    }

    // Full multi-phase battle: Dragon Gene transform/revert, Auto-Battle, Turn-by-Turn Execute, Victory Level-Up.
    Enemy slime{};
    slime.id = 10u;
    slime.name = "GooKing";
    slime.hp = 1;
    slime.pwr = 2;
    slime.def = 1;
    slime.agl = 1;
    slime.xp = 2000;
    slime.money = 120;
    const std::array<Enemy, 1> foes{slime};
    host.EnterBattle(10u, foes, false);
    auto* battle = std::get_if<BattleScene>(&host.ActiveScene());
    REQUIRE(battle != nullptr);

    // Verify Dragon Gene transform + revert on Ryu.
    const sim::Entity ryu = host.Roster().active_members[0];
    const std::array<party::GeneId, 1> genes{party::GeneId::Flame};
    (void)host.Dragons().Transform(host.Registry(), ryu, genes, {}, &host.Rng());
    const auto* dstate = host.Registry().try_get<party::ActiveDragonState>(ryu);
    REQUIRE(dstate != nullptr);
    CHECK(dstate->active);
    CHECK(party::DragonCatalog::Revert(host.Registry(), ryu));

    // Trigger Auto-Battle -> Execute -> Victory with Level-Up synced to BaseAttributes.
    battle->auto_battle = true;
    battle->action_ticks = 2u;
    for (int i = 0; i < 20 && battle->phase != BattlePhase::Victory; ++i) {
        host.Tick(&svc, 1.0 / 30.0);
    }
    CHECK(battle->phase == BattlePhase::Victory);
    CHECK(battle->end_state.rewards.total_xp == 2000);
    CHECK_FALSE(battle->level_ups.empty());
    CHECK(host.Registry().get<party::BaseAttributes>(ryu).level >= 2);
}

TEST_CASE("bof3_shell: placement_index, placement_to_npc_state, patrol/script indices, and duplicate-id parity") {
    GameContent content{};
    FieldMap area{};
    area.area_id = "area024";
    area.width = 24u;
    area.height = 24u;
    area.corner_heights.assign(24u * 24u, {0.0f, 0.0f, 0.0f, 0.0f});
    area.cell_flags.assign(24u * 24u, CellFlags::None);
    area.grid.assign(24u * 24u, 1u);

    auto make_img = [](u8 r) -> sim::RenderImage {
        sim::RenderImage img{};
        img.width = 2u;
        img.height = 2u;
        img.rgba.assign(16u, byte{r});
        return img;
    };

    Placement chest_dup{};
    chest_dup.id = 42u;
    chest_dup.kind = PlacementKind::Chest;
    chest_dup.position = Vec2{4.0f, 4.0f};
    chest_dup.image = make_img(0x80u);
    area.placements.push_back(chest_dup);

    Placement actor_dup{};
    actor_dup.id = 42u;
    actor_dup.kind = PlacementKind::Actor;
    actor_dup.position = Vec2{8.0f, 4.0f};
    actor_dup.waypoints = {Vec2{8.0f, 4.0f}, Vec2{12.0f, 4.0f}};
    actor_dup.speed = 6.0f;
    actor_dup.image = make_img(0x90u);
    area.placements.push_back(actor_dup);

    Placement patrol{};
    patrol.id = 77u;
    patrol.kind = PlacementKind::Actor;
    patrol.position = Vec2{6.0f, 10.0f};
    patrol.waypoints = {Vec2{6.0f, 10.0f}, Vec2{14.0f, 10.0f}};
    patrol.speed = 6.0f;
    patrol.route_loops = true;
    patrol.image = make_img(0xA0u);
    area.placements.push_back(patrol);

    Placement scripted{};
    scripted.id = 88u;
    scripted.kind = PlacementKind::Actor;
    scripted.position = Vec2{10.0f, 10.0f};
    scripted.script_program = {0x90u, 0x01u, 0xFFu};
    area.placements.push_back(scripted);

    content.areas.resize(25u);
    content.areas[kDaunaMineAreaId] = area;

    struct Mock {
        const GameContent* content = nullptr;
        sdk::GameInput input{};
        std::vector<sdk::SpriteDraw> sprites{};
    } mock{&content};
    mock.input.width = 640u;
    mock.input.height = 480u;

    sdk::VFSServiceTable vfs{};
    vfs.abi_version = sdk::kContractABIVersion;
    vfs.struct_size = static_cast<u32>(sizeof(sdk::VFSServiceTable));
    vfs.get_content = [](void* h, u64* schema, const void** raw) -> bool {
        *schema = GameContent::kSchema;
        *raw = static_cast<Mock*>(h)->content;
        return true;
    };
    sdk::RenderServiceTable render{};
    render.abi_version = sdk::kContractABIVersion;
    render.struct_size = static_cast<u32>(sizeof(sdk::RenderServiceTable));
    render.upload_texture = [](void*, const sdk::TextureUpload*) -> bool { return true; };
    render.set_camera = [](void*, const sdk::CameraView*) -> bool { return true; };
    render.set_environment = [](void*, const sdk::SceneEnvironment*) -> bool { return true; };
    render.draw_meshes = [](void*, const sdk::MeshDraw*, usize) -> bool { return true; };
    render.draw_sprites = [](void* h, const sdk::SpriteDraw* s, usize n) -> bool {
        static_cast<Mock*>(h)->sprites.assign(s, s + n);
        return true;
    };
    sdk::HostServiceTable svc{};
    svc.abi_version = sdk::kContractABIVersion;
    svc.struct_size = static_cast<u32>(sizeof(svc));
    svc.capability_flags = sdk::kServiceCapInstanceStorage | sdk::kServiceCapInput | sdk::kServiceCapDraw2D |
                           sdk::kServiceCapRender | sdk::kServiceCapVFS;
    svc.host = &mock;
    svc.instance_storage = [](void*, usize, usize) -> void* { return nullptr; };
    svc.read_input = [](void* h, sdk::GameInput* out) -> bool {
        *out = static_cast<Mock*>(h)->input;
        return true;
    };
    svc.draw_2d = [](void*, const sdk::DrawList2D*) -> bool { return true; };
    svc.vfs = &vfs;
    svc.render = &render;

    SceneHost host{};
    REQUIRE(host.Load(&svc, false));
    host.EnterField(kDaunaMineAreaId, "area024", Vec3{12.0f, 0.0f, 12.0f});
    auto* field = std::get_if<FieldScene>(&host.ActiveScene());
    REQUIRE(field != nullptr);
    REQUIRE(field->npc_states.size() == 3u);
    REQUIRE(field->placement_to_npc_state.size() == 4u);
    CHECK(field->npc_states[0].placement_index == 0u); // First matching placement id (chest_dup).
    CHECK(field->placement_to_npc_state[0] == 0u);     // Duplicate-id fixup resolves chest_dup to actor_dup state.
    CHECK(field->placement_to_npc_state[1] == 0u);
    CHECK(field->placement_to_npc_state[2] == 1u);
    CHECK(field->placement_to_npc_state[3] == 2u);
    CHECK(field->patrol_npc_indices == std::vector<u32>{1u});
    CHECK(field->script_npc_indices == std::vector<u32>{2u});

    host.Tick(&svc, 1.0 / 30.0);
    CHECK(field->npc_states[0].position.x == doctest::Approx(8.0f));
    CHECK(field->npc_states[1].position.x == doctest::Approx(6.2f).epsilon(0.01f));
    CHECK(field->npc_states[2].script_state.ended);

    // Out-of-sync fallback still resolves the patrol placement cleanly.
    field->npc_states[1].placement_index = NpcRuntimeState::kInvalidPlacementIndex;
    field->placement_to_npc_state.clear();
    host.Tick(&svc, 1.0 / 30.0);
    host.Tick(&svc, 1.0 / 60.0); // Advances interpolation alpha to ~0.5 (prev=6.2, curr=6.4).
    host.RenderExtract(&svc, 0.5);
    CHECK(field->npc_states[1].position.x == doctest::Approx(6.4f).epsilon(0.01f));
    REQUIRE(mock.sprites.size() == 4u);
    CHECK(mock.sprites[1].position.x == doctest::Approx(8.0f).epsilon(0.01f));
    CHECK(mock.sprites[2].position.x == doctest::Approx(8.0f).epsilon(0.01f));
    CHECK(mock.sprites[3].position.x == doctest::Approx(6.3f).epsilon(0.02f));
}

TEST_CASE("bof3_shell: MatchInventoryStackItem preserves first-match parity and refreshes on content swap") {
    using namespace ::core::literals;
    CHECK(MatchInventoryStackItem(nullptr, "item.0.1"_id) == nullptr);

    GameContent content_a{};
    Item first{};
    first.id = 1u;
    first.category = 0u;
    first.name = "Healing Herb";
    Item dup{};
    dup.id = 2u;
    dup.category = 0u;
    dup.name = "Healing Herb";
    Item collide_name{};
    collide_name.id = 3u;
    collide_name.category = 0u;
    collide_name.name = "item.0.2";
    content_a.items = {first, dup, collide_name};

    CHECK(MatchInventoryStackItem(&content_a, "item.0.1"_id) == content_a.items.data());
    CHECK(MatchInventoryStackItem(&content_a, "Healing Herb"_id) == content_a.items.data());
    CHECK(MatchInventoryStackItem(&content_a, "item.0.2"_id) == &content_a.items[1]);
    CHECK(MatchInventoryStackItem(&content_a, "missing"_id) == nullptr);

    GameContent content_b{};
    Item b0{};
    b0.id = 1u;
    b0.category = 0u;
    b0.name = "Antidote";
    Item b1{};
    b1.id = 2u;
    b1.category = 0u;
    b1.name = "Eye Drops";
    Item b2{};
    b2.id = 3u;
    b2.category = 0u;
    b2.name = "Panacea";
    content_b.items = {b0, b1, b2};

    CHECK(MatchInventoryStackItem(&content_b, "Antidote"_id) == content_b.items.data());
    CHECK(MatchInventoryStackItem(&content_b, "item.0.3"_id) == &content_b.items[2]);
    CHECK(MatchInventoryStackItem(&content_b, "Healing Herb"_id) == nullptr);
}

TEST_CASE("bof3_shell: 1:1 behavioral parity (Observe-on-cast, Escape roll, Leader sync, Snapshot round-trip)") {
    SceneHost host{};
    sdk::HostServiceTable svc{};
    svc.abi_version = sdk::kContractABIVersion;
    svc.struct_size = static_cast<u32>(sizeof(svc));
    REQUIRE(host.Load(&svc, false));

    // 1. Add a 2nd active member + a reserve member, set master + skills + ailments, and verify lossless snapshot!
    host.EnterField(24u, "area024");
    host.RunScenarioInit(story::Id(story::Chapter::AdultTimeskip));
    REQUIRE(host.Roster().active_members.size() >= 2u);
    const sim::Entity ryu = host.Roster().active_members[0];
    party::MasterRoster::Enroll(host.Registry(), ryu, party::MasterId::Bunyan);
    host.Registry().get_or_emplace<menu::SkillNoteBook>(ryu).AddSkill(42u);
    host.Registry().get_or_emplace<StatusAilments>(ryu).mask = kBattleStatusPoisoned;

    const sim::Entity reserve_ally = host.Registry().create();
    CharacterIdentity rid{.character_id = 5u, .joined = true};
    rid.name = {'P', 'e', 'c', 'o', '\0'};
    host.Registry().emplace<CharacterIdentity>(reserve_ally, rid);
    host.Registry().emplace<party::BaseAttributes>(reserve_ally,
                                                   party::BaseAttributes{.level = 5, .max_hp = 80, .max_ap = 20});
    host.Registry().emplace<party::ResolvedAttributes>(
        reserve_ally, party::ResolvedAttributes{.level = 5, .max_hp = 80, .max_ap = 20});
    host.Registry().emplace<party::Vitals>(reserve_ally, party::Vitals{.hp = 80, .ap = 20});
    (void)party::AddPartyMember(host.Roster(), reserve_ally, false);
    REQUIRE(host.Roster().ReserveCount() == 1u);

    std::vector<byte> snap_bytes{};
    REQUIRE(host.Serialize(snap_bytes) > 0u);

    SceneHost restored{};
    REQUIRE(restored.Load(&svc, false));
    REQUIRE(restored.Deserialize(snap_bytes));
    REQUIRE(restored.Roster().active_members.size() >= 2u);
    REQUIRE(restored.Roster().ReserveCount() == 1u);
    const sim::Entity r0 = restored.Roster().active_members[0];
    CHECK(party::MasterRoster::CurrentMaster(restored.Registry(), r0) == party::MasterId::Bunyan);
    REQUIRE(restored.Registry().try_get<menu::SkillNoteBook>(r0) != nullptr);
    CHECK(restored.Registry().get<menu::SkillNoteBook>(r0).HasSkill(42u));
    CHECK(restored.Registry().get<StatusAilments>(r0).mask == kBattleStatusPoisoned);

    // 2. Scripted battle Escape executes in turn order and fails with "Cannot escape!" instead of instant escape.
    Enemy boss{};
    boss.id = 99u;
    boss.name = "Guard";
    boss.hp = 100;
    boss.pwr = 4;
    boss.def = 4;
    boss.agl = 2;
    const std::array<Enemy, 1> foes{boss};
    host.EnterBattle(99u, foes, true);
    auto* battle = std::get_if<BattleScene>(&host.ActiveScene());
    REQUIRE(battle != nullptr);
    for (const sim::Entity m : host.Roster().active_members) {
        battle->committed.emplace_back(m, CommandChoice{.kind = ActionKind::Escape, .target = m});
    }
    battle->phase = BattlePhase::Execute;
    battle->action_ticks = 2u;
    for (int i = 0; i < 20 && battle->phase == BattlePhase::Execute; ++i) {
        host.Tick(&svc, 1.0 / 30.0);
    }
    CHECK(battle->phase != BattlePhase::Escaped);
    CHECK(battle->escape_attempts >= 1u);

    // 3. SaveToSlot rejects invalid slot numbers cleanly without incrementing save_count.
    const u64 before_saves = host.CaptureSnapshot().save_count;
    CHECK_FALSE(host.SaveToSlot(0u));
    CHECK_FALSE(host.SaveToSlot(99u));
    CHECK(host.CaptureSnapshot().save_count == before_saves);

    // 4. Leader switch rotates SceneHost::Roster().active_members & leader in sync with FieldController.
    host.EnterField(24u, "area024");
    const sim::Entity initial_leader = host.Roster().active_members[0];
    const sim::Entity second_member = host.Roster().active_members[1];
    if (auto* f = std::get_if<FieldScene>(&host.ActiveScene())) {
        f->controller.TriggerLeaderSwitch();
    }
    for (int i = 0; i < 20 && host.Roster().active_members[0] == initial_leader; ++i) {
        host.Tick(&svc, 1.0 / 30.0);
    }
    CHECK(host.Roster().active_members[0] == second_member);
    CHECK(host.Roster().leader == second_member);

    // 5. Observe learns an enemy skill ONLY when the enemy casts it while observing, and DamageDealt drives popups.
    Enemy caster{};
    caster.id = 77u;
    caster.name = "Shaman";
    caster.hp = 100;
    caster.ap = 50u;
    caster.pwr = 8;
    caster.def = 4;
    caster.agl = 1;
    caster.intellect = 1;
    caster.skills = {88u};
    caster.tactics.pattern = 0x00u;
    caster.tactics.skills = {88u, 88u, 88u, 88u};
    const std::array<Enemy, 1> caster_foes{caster};
    host.EnterBattle(77u, caster_foes, false);
    auto* obs_battle = std::get_if<BattleScene>(&host.ActiveScene());
    REQUIRE(obs_battle != nullptr);
    const sim::Entity obs_actor = host.Roster().active_members[0];
    host.Registry().get<party::ResolvedAttributes>(obs_actor).intelligence = 99;
    host.Registry().get<party::ResolvedAttributes>(obs_actor).agility = 99;
    bool learned_88 = false;
    for (int round = 0; round < 8 && !learned_88; ++round) {
        obs_battle->committed.clear();
        for (const sim::Entity m : host.Roster().active_members) {
            obs_battle->committed.emplace_back(
                m, CommandChoice{.kind = ActionKind::Observe, .target = obs_battle->enemies[0]});
        }
        obs_battle->phase = BattlePhase::Execute;
        obs_battle->action_ticks = 2u;
        for (int t = 0; t < 40 && obs_battle->phase == BattlePhase::Execute; ++t) {
            host.Tick(&svc, 1.0 / 30.0);
        }
        if (const auto* book = host.Registry().try_get<menu::SkillNoteBook>(obs_actor);
            book != nullptr && book->HasSkill(88u)) {
            learned_88 = true;
        }
    }
    CHECK(learned_88);
    CHECK_FALSE(obs_battle->popups.empty());

    // 6. WorldMap StartQuestionEncounter enters Battle cleanly.
    REQUIRE(host.EnterWorldMap(16u, nullptr, nullptr));
    sdk::GameInput wm_in{};
    wm_in.held_mask = sdk::kInputRight;
    sdk::HostServiceTable wm_svc = svc;
    wm_svc.capability_flags = sdk::kServiceCapInput;
    wm_svc.host = &wm_in;
    wm_svc.read_input = [](void* h, sdk::GameInput* out) -> bool {
        *out = *static_cast<sdk::GameInput*>(h);
        return true;
    };
    for (int t = 0; t < 180 && host.ActiveSceneKind() == SceneKind::WorldMap; ++t) {
        host.Tick(&wm_svc, 1.0 / 30.0);
    }
    CHECK(host.ActiveSceneKind() == SceneKind::Battle);
}

TEST_CASE("bof3_shell: retained static field meshes reuse handles, destroy on warp/unload, and fall back cleanly") {
    struct RetainedMockHost {
        sdk::GameInput input{};
        u64 next_handle = 1u;
        u64 create_calls = 0u;
        u64 destroy_calls = 0u;
        u64 retained_draw_calls = 0u;
        usize last_retained_draw_count = 0u;
        u64 fallback_draw_calls = 0u;
        usize last_fallback_mesh_count = 0u;
        bool fail_create = false;
        std::vector<u64> live_handles{};
    } mock{};
    mock.input.width = 640u;
    mock.input.height = 480u;

    sdk::RenderServiceTable render{};
    render.abi_version = sdk::kContractABIVersion;
    render.struct_size = static_cast<u32>(sizeof(sdk::RenderServiceTable));
    render.upload_texture = [](void*, const sdk::TextureUpload*) -> bool { return true; };
    render.set_camera = [](void*, const sdk::CameraView*) -> bool { return true; };
    render.set_environment = [](void*, const sdk::SceneEnvironment*) -> bool { return true; };
    render.draw_sprites = [](void*, const sdk::SpriteDraw*, usize) -> bool { return true; };

    GameContent content{};
    auto make_area = [](StrView slug, u16 slot) {
        FieldMap area{};
        area.area_id = slug;
        area.width = 2u;
        area.height = 2u;
        area.atlas_width = 32u;
        area.atlas_height = 32u;
        area.atlas.assign(32u * 32u * 4u, byte{255});
        area.grid = {slot, slot, slot, 0u};
        area.corner_heights.resize(4u, {0.0f, 0.0f, 0.0f, 0.0f});
        area.placements.clear();
        return area;
    };
    const FieldMap area_a = make_area("area001", 1u);
    const FieldMap area_b = make_area("area002", 2u);
    content.areas = {area_a, area_b};

    sdk::VFSServiceTable vfs{};
    vfs.abi_version = sdk::kContractABIVersion;
    vfs.struct_size = static_cast<u32>(sizeof(sdk::VFSServiceTable));
    struct HostCtx {
        RetainedMockHost* mock = nullptr;
        const GameContent* content = nullptr;
    } hctx{&mock, &content};
    render.draw_meshes = [](void* h, const sdk::MeshDraw*, usize count) -> bool {
        auto& m = *static_cast<HostCtx*>(h)->mock;
        ++m.fallback_draw_calls;
        m.last_fallback_mesh_count = count;
        return true;
    };
    render.create_mesh = [](void* h, const sdk::MeshDraw*) -> u64 {
        auto& m = *static_cast<HostCtx*>(h)->mock;
        ++m.create_calls;
        if (m.fail_create) return 0u;
        const u64 id = m.next_handle++;
        m.live_handles.push_back(id);
        return id;
    };
    render.destroy_mesh = [](void* h, u64 handle) {
        auto& m = *static_cast<HostCtx*>(h)->mock;
        ++m.destroy_calls;
        std::erase(m.live_handles, handle);
    };
    render.draw_retained_meshes = [](void* h, const sdk::RetainedMeshDraw*, usize count) -> bool {
        auto& m = *static_cast<HostCtx*>(h)->mock;
        if (count > 0u) ++m.retained_draw_calls;
        m.last_retained_draw_count = count;
        return true;
    };
    vfs.get_content = [](void* h, u64* out_schema, const void** out_data) -> bool {
        *out_schema = GameContent::kSchema;
        *out_data = static_cast<HostCtx*>(h)->content;
        return true;
    };

    sdk::HostServiceTable svc{};
    svc.abi_version = sdk::kContractABIVersion;
    svc.struct_size = static_cast<u32>(sizeof(sdk::HostServiceTable));
    svc.capability_flags = sdk::kServiceCapInstanceStorage | sdk::kServiceCapInput | sdk::kServiceCapDraw2D |
                           sdk::kServiceCapFrameHUD | sdk::kServiceCapRender | sdk::kServiceCapVFS;
    svc.host = &hctx;
    svc.instance_storage = [](void*, usize, usize) -> void* { return nullptr; };
    svc.read_input = [](void* h, sdk::GameInput* out) -> bool {
        *out = static_cast<HostCtx*>(h)->mock->input;
        return true;
    };
    svc.draw_2d = [](void*, const sdk::DrawList2D*) -> bool { return true; };
    svc.submit_hud = [](void*, const sdk::FrameHUD*) -> bool { return true; };
    svc.render = &render;
    svc.vfs = &vfs;

    SceneHost host;
    REQUIRE(host.Load(&svc, false));
    host.EnterField(0u, "area001");
    for (int i = 0; i < 6; ++i) {
        host.RenderExtract(&svc, 1.0);
    }
    CHECK(mock.create_calls == 1u);
    CHECK(mock.live_handles.size() == 1u);
    CHECK(mock.retained_draw_calls == 6u);
    CHECK(mock.last_fallback_mesh_count == 0u);

    // Warping to another area destroys the old handle and creates a new one.
    host.EnterField(1u, "area002");
    host.RenderExtract(&svc, 1.0);
    CHECK(mock.create_calls == 2u);
    CHECK(mock.destroy_calls == 1u);
    CHECK(mock.live_handles.size() == 1u);

    // Unload releases all retained handles.
    host.Unload(&svc, false);
    CHECK(mock.destroy_calls == 2u);
    CHECK(mock.live_handles.empty());

    // Failure in create_mesh falls back cleanly to draw_meshes.
    mock.fail_create = true;
    REQUIRE(host.Load(&svc, false));
    host.EnterField(0u, "area001");
    host.RenderExtract(&svc, 1.0);
    CHECK(mock.live_handles.empty());
    CHECK(mock.last_fallback_mesh_count == 1u);
    host.Unload(&svc, false);
}

TEST_CASE(
    "SceneHost 1:1 parity: finite SPU fallback, zone encounter rate, dialogue portrait, and CampMenu magic rows") {
    SceneHost host{};

    // 1. One-shot SPU fallback produces early PCM and terminates without infinite drone.
    host.PlaySfxCue(sfx::kCursor);
    std::array<i16, 512> early_pcm{};
    host.SpuSynth()->RenderStereoI16(early_pcm.data(), 256u);
    CHECK(std::ranges::any_of(early_pcm, [](i16 s) { return s != 0; }));
    std::array<i16, 4096> tail_pcm{};
    for (int i = 0; i < 4; ++i) host.SpuSynth()->RenderStereoI16(tail_pcm.data(), 2048u);
    CHECK(std::ranges::all_of(tail_pcm, [](i16 s) { return s == 0; }));

    // 2. MusicZone encounter_rate == 0 disables encounters; non-zero rate arms encounter pacing.
    host.EnterField(24u, "area024");
    auto* field = std::get_if<FieldScene>(&host.ActiveScene());
    REQUIRE(field != nullptr);
    FieldMap area{};
    area.width = 16u;
    area.height = 16u;
    Enemy slime{};
    slime.id = 1u;
    slime.name = "Slime";
    slime.hp = 20;
    area.units.push_back(slime);
    MusicZone safe_zone{};
    safe_zone.start = {0.0f, 0.0f};
    safe_zone.end = {8.0f, 16.0f};
    safe_zone.encounter_rate = 0u;
    MusicZone danger_zone{};
    danger_zone.start = {8.0f, 0.0f};
    danger_zone.end = {16.0f, 16.0f};
    danger_zone.encounter_rate = 16u;
    area.music_zones.push_back(safe_zone);
    area.music_zones.push_back(danger_zone);
    SceneHost::ApplyZoneEncounterRate(*field, area, {4.0f, 4.0f});
    CHECK(field->controller.EncounterThreshold() == 0u);
    SceneHost::ApplyZoneEncounterRate(*field, area, {12.0f, 4.0f});
    CHECK(field->controller.EncounterThreshold() > 0u);

    // 3. CampMenu Magic tab rows 3 (Purify) and 4 (Revive) execute cleanly.
    const sim::Entity ryu = host.Roster().active_members.front();
    host.Registry().get_or_emplace<StatusAilments>(ryu).mask = kBattleStatusPoisoned;
    host.Registry().get<party::Vitals>(ryu).ap = 20;
    menu::CampMenu menu{};
    menu.Open(menu::CampMenuTab::Magic);
    menu::CampMenuConfig cfg{};
    menu::CampMenuBindings bindings{&host.Registry(), &host.Roster(), &host.Inventory(), nullptr, &cfg, false};
    for (int i = 0; i < 3; ++i) (void)menu.Tick(sdk::kInputDown, 0u, bindings);
    (void)menu.Tick(0u, sdk::kInputConfirm, bindings);
    CHECK(host.Registry().get<StatusAilments>(ryu).mask == 0u);
    host.Registry().get<party::Vitals>(ryu).hp = 0;
    (void)menu.Tick(sdk::kInputDown, 0u, bindings);
    (void)menu.Tick(0u, sdk::kInputConfirm, bindings);
    CHECK(host.Registry().get<party::Vitals>(ryu).hp > 0);
}

TEST_CASE("SceneHost 1:1 battle parity: Dragon breath abilities, Berserk auto-commit, EX Turn, death dissolve") {
    SceneHost host{};
    Enemy foe{};
    foe.id = 1u;
    foe.name = "Goblin";
    foe.hp = 5;
    foe.pwr = 4;
    foe.def = 2;
    foe.agl = 2;
    foe.xp = 200;
    const std::array<Enemy, 1> foes{foe};
    host.EnterBattle(0u, foes, false);

    auto* battle = std::get_if<BattleScene>(&host.ActiveScene());
    REQUIRE(battle != nullptr);
    const sim::Entity ryu = host.Roster().active_members.front();
    host.Registry().get<party::ResolvedAttributes>(ryu).agility = 30;
    host.Registry().get<party::Vitals>(ryu).ap = 50;

    // Berserk Kaiser auto-commits during Command phase without manual input.
    const std::array<party::GeneId, 1> kaiser_gene{party::GeneId::Infinity};
    (void)host.Dragons().Transform(host.Registry(), ryu, kaiser_gene);
    REQUIRE(host.Registry().all_of<party::ActiveDragonState>(ryu));
    CHECK(host.Registry().get<party::ActiveDragonState>(ryu).berserk);
    sdk::GameInput empty_in{};
    sdk::HostServiceTable svc{};
    svc.abi_version = sdk::kContractABIVersion;
    svc.struct_size = static_cast<u32>(sizeof(sdk::HostServiceTable));
    svc.capability_flags = sdk::kServiceCapInput;
    svc.host = &empty_in;
    svc.read_input = [](void* h, sdk::GameInput* out) -> bool {
        *out = *static_cast<sdk::GameInput*>(h);
        return true;
    };
    host.Tick(&svc, 1.0 / 30.0);
    CHECK(battle->phase == BattlePhase::Execute);

    // Advance until enemy dies and death dissolve ticks accumulate.
    for (int i = 0; i < 40; ++i) {
        host.Tick(&svc, 1.0 / 30.0);
        if (battle->phase == BattlePhase::Victory) break;
    }
    CHECK(battle->phase == BattlePhase::Victory);
    REQUIRE(!battle->enemy_death_ticks.empty());
    CHECK(battle->enemy_death_ticks[0] > 0u);
}

TEST_CASE("SceneHost 1:1 battle details: living target pool, submenu AP/qty labels, Steal loot") {
    SceneHost host{};
    Enemy dead_foe{};
    dead_foe.id = 10u;
    dead_foe.name = "SlimeA";
    dead_foe.hp = 10;
    dead_foe.steal = Loot{.id = 7u, .category = 0u, .rate = 100u};
    Enemy live_foe{};
    live_foe.id = 11u;
    live_foe.name = "SlimeB";
    live_foe.hp = 30;
    live_foe.steal = Loot{.id = 9u, .category = 0u, .rate = 100u};
    const std::array<Enemy, 2> foes{dead_foe, live_foe};
    host.EnterBattle(0u, foes, false);

    auto* battle = std::get_if<BattleScene>(&host.ActiveScene());
    REQUIRE(battle != nullptr);
    REQUIRE(battle->enemies.size() == 2u);

    // Kill enemy 0, then open Ability submenu -> living target pool skips dead enemy 0.
    host.Registry().get<party::Vitals>(battle->enemies[0]).hp = 0;
    sdk::GameInput in{};
    sdk::HostServiceTable svc{};
    svc.abi_version = sdk::kContractABIVersion;
    svc.struct_size = static_cast<u32>(sizeof(sdk::HostServiceTable));
    svc.capability_flags = sdk::kServiceCapInput;
    svc.host = &in;
    svc.read_input = [](void* h, sdk::GameInput* out) -> bool {
        *out = *static_cast<sdk::GameInput*>(h);
        return true;
    };

    // Open Ability submenu and verify formatted AP label.
    in.pressed_mask = sdk::kInputRight;
    in.repeated_mask = sdk::kInputRight;
    host.Tick(&svc, 1.0 / 30.0);
    in.pressed_mask = sdk::kInputConfirm;
    in.repeated_mask = 0u;
    host.Tick(&svc, 1.0 / 30.0);
    REQUIRE(battle->submenu_open);
    bool has_ap_label = false;
    for (const StrView e : battle->submenu_entries) {
        if (e.find("AP)") != StrView::npos) has_ap_label = true;
    }
    CHECK(has_ap_label);

    // Steal / Pilfer deposits Enemy::steal into Inventory once and does not steal twice.
    GameContent synthetic{};
    Ability pilfer{};
    pilfer.id = 55u;
    pilfer.name = "Pilfer";
    pilfer.cost = 0u;
    synthetic.abilities.push_back(pilfer);
    synthetic.enemy_catalog.push_back(live_foe);
    const sim::Entity ryu = host.Roster().active_members.front();
    sim::DeterministicRng rng{1234u, sim::RngMode::Original};
    battle::CombatOptions opts{};
    const CommandChoice steal_cmd{.kind = ActionKind::Ability, .action_id = 55u, .target = battle->enemies[1]};
    const auto first = battle::CombatResolver::ResolveMagic(
        host.Registry(), &synthetic, ryu, steal_cmd, host.Roster().active_members, battle->enemies,
        battle::FormationId::Normal, opts, rng, nullptr, &host.Inventory(), nullptr);
    CHECK(first.item_stolen);
    const auto second = battle::CombatResolver::ResolveMagic(
        host.Registry(), &synthetic, ryu, steal_cmd, host.Roster().active_members, battle->enemies,
        battle::FormationId::Normal, opts, rng, nullptr, &host.Inventory(), nullptr);
    CHECK_FALSE(second.item_stolen);
}

TEST_CASE("bof3_shell: ScenePhase and BuildOverlayFramePlan block gameplay HUD on frontend/movie/credits") {
    for (const ScenePhase blocked :
         {ScenePhase::BootOrFrontend, ScenePhase::AttractDemo, ScenePhase::Credits, ScenePhase::Loading}) {
        const OverlayFramePlan plan = BuildOverlayFramePlan(HudVisibilityContext{
            .phase = blocked,
            .movie_playing = false,
            .battle_active = false,
            .dialogue_open = false,
            .dev_overlay_enabled = true,
        });
        CHECK_FALSE(plan.allow_gameplay_hud);
        CHECK_FALSE(plan.allow_dragon_tier_badge);
        CHECK_FALSE(plan.allow_gameplay_notices);
        CHECK_FALSE(plan.allow_script_hud);
        CHECK(plan.allow_dev_overlay);
    }

    const OverlayFramePlan movie_plan = BuildOverlayFramePlan(HudVisibilityContext{
        .phase = ScenePhase::Gameplay,
        .movie_playing = true,
        .dev_overlay_enabled = true,
    });
    CHECK_FALSE(movie_plan.allow_gameplay_hud);
    CHECK_FALSE(movie_plan.allow_dragon_tier_badge);
    CHECK_FALSE(movie_plan.allow_dev_overlay);

    const OverlayFramePlan play_plan = BuildOverlayFramePlan(HudVisibilityContext{
        .phase = ScenePhase::Gameplay,
        .movie_playing = false,
        .dialogue_open = false,
    });
    CHECK(play_plan.allow_gameplay_hud);
    CHECK(play_plan.allow_dragon_tier_badge);
    CHECK(play_plan.allow_gameplay_notices);
    CHECK(play_plan.allow_script_hud);

    SceneHost host{};
    CHECK(host.CurrentScenePhase() == ScenePhase::BootOrFrontend);
    CHECK_FALSE(host.BuildCurrentOverlayPlan().allow_gameplay_hud);
    host.EnterField(kDaunaMineAreaId, "area024", Vec3{4.0f, 0.0f, 5.0f});
    CHECK(host.CurrentScenePhase() == ScenePhase::Gameplay);
    CHECK(host.BuildCurrentOverlayPlan().allow_gameplay_hud);
}

TEST_CASE("bof3_shell: ExecDevCommand updates difficulty and dragon_tier reflected in QueryDomainJson") {
    SceneHost host{};
    char reply[256]{};
    usize reply_size = 0u;
    REQUIRE(host.ExecDevCommand("difficulty challenge", reply, sizeof(reply), &reply_size));
    CHECK(StrView{reply, reply_size} == "ok: difficulty=challenge");

    REQUIRE(host.ExecDevCommand("dragon_tier 14", reply, sizeof(reply), &reply_size));
    CHECK(StrView{reply, reply_size} == "ok: dragon_tier=14");

    CHECK_FALSE(host.ExecDevCommand("dragon_tier 25", reply, sizeof(reply), &reply_size));
    CHECK_FALSE(host.ExecDevCommand("difficulty invalid", reply, sizeof(reply), &reply_size));

    char json[512]{};
    usize json_size = 0u;
    REQUIRE(host.QueryDomainJson("world", json, sizeof(json), &json_size));
    const StrView world_json{json, json_size};
    CHECK(world_json.contains("\"difficulty\":\"challenge\""));
    CHECK(world_json.contains("\"dragon_tier\":14"));
}

TEST_CASE("bof3_shell: Dev Room enforces blocking-area/cutscene refusal, zero encounters, walk-in rooms, and in-place "
          "fights") {
    SceneHost host{};
    // Refused on Title screen.
    CHECK(host.CanEnterDevRoom() == DevRoomEntryVerdict::BlockedNotInGameplay);
    CHECK(host.TryEnterDevRoom() == DevRoomEntryVerdict::BlockedNotInGameplay);

    // Refused during Dauna Mine prologue blocking lock (scenario 1, step < 4).
    host.RunScenarioInit(story::Id(story::Chapter::DaunaMine));
    host.EnterField(kDaunaMineAreaId, "area024", Vec3{6.0f, 0.0f, 7.0f});
    CHECK(host.CanEnterDevRoom() == DevRoomEntryVerdict::BlockedStoryLockArea);
    CHECK(host.TryEnterDevRoom() == DevRoomEntryVerdict::BlockedStoryLockArea);

    // Allowed in normal non-blocking field area.
    host.EnterField(5u, "area005", Vec3{11.0f, 0.0f, 13.0f});
    CHECK(host.CanEnterDevRoom() == DevRoomEntryVerdict::Allowed);

    // Refused while dialogue/cutscene is active.
    auto* field = std::get_if<FieldScene>(&host.ActiveScene());
    REQUIRE(field != nullptr);
    dialogue::RetailMessageRequest cut_req{};
    cut_req.area_index = field->area_id;
    cut_req.speaker = "NPC";
    cut_req.raw_text = "Cutscene line";
    field->dialogue_box.Open(cut_req, {.hero_name = host.HeroName()});
    CHECK(host.CanEnterDevRoom() == DevRoomEntryVerdict::BlockedActiveCutscene);
    field->dialogue_box.Close();
    CHECK(host.CanEnterDevRoom() == DevRoomEntryVerdict::Allowed);

    // Strictly menu-only entry via CampMenu Config -> Dev Room row.
    host.EnterMenu(menu::CampMenuTab::Config, true);
    CHECK(host.CanEnterDevRoom() == DevRoomEntryVerdict::Allowed);
    auto* menu_scene = std::get_if<MenuScene>(&host.ActiveScene());
    REQUIRE(menu_scene != nullptr);
    menu::CampMenuBindings bindings{&host.Registry(),
                                    &host.Roster(),
                                    &host.Inventory(),
                                    host.Content(),
                                    &menu_scene->config,
                                    menu_scene->in_dungeon,
                                    false,
                                    true};
    // Move from row 0 down 5 times to row 5 ("Dev Room") and confirm.
    for (int i = 0; i < 5; ++i) {
        CHECK(menu_scene->camp_menu.Tick(sdk::kInputDown, 0u, bindings) == menu::CampMenuResult::Active);
    }
    CHECK(menu_scene->camp_menu.Tick(0u, sdk::kInputConfirm, bindings) == menu::CampMenuResult::EnterDevRoom);
    CHECK(host.TryEnterDevRoom() == DevRoomEntryVerdict::Allowed);

    // Verify ScenePhase::DevRoom, zero random encounters, and blocked re-entry while inside.
    CHECK(host.CurrentScenePhase() == ScenePhase::DevRoom);
    CHECK(host.CanEnterDevRoom() == DevRoomEntryVerdict::BlockedAlreadyInside);
    const FieldMap* dev_map = host.CurrentArea();
    REQUIRE(dev_map != nullptr);
    CHECK(dev_map->units.empty());
    CHECK(dev_map->formations.empty());
    CHECK(dev_map->placements.size() == DevRoomEntities().size());

    // Verify walk-in doorways connect Central Hub to all 4 side rooms without warping, and outer walls block.
    auto is_walkable = [&](u32 x, u32 z) -> bool {
        return dev_map->cell_flags[usize{z} * dev_map->width + x] == CellFlags::None;
    };
    CHECK(is_walkable(24u, 20u)); // Central Hub
    CHECK(is_walkable(24u, 14u)); // North Doorway
    CHECK(is_walkable(24u, 6u));  // North Act I Boss Room
    CHECK(is_walkable(31u, 20u)); // East Doorway
    CHECK(is_walkable(39u, 20u)); // East Mid-Game Boss Room
    CHECK(is_walkable(17u, 20u)); // West Doorway
    CHECK(is_walkable(9u, 20u));  // West Endgame Sanctum
    CHECK(is_walkable(24u, 26u)); // South Doorway
    CHECK(is_walkable(24u, 32u)); // South Enemy Arena
    CHECK_FALSE(is_walkable(0u, 0u));
    CHECK_FALSE(is_walkable(47u, 39u));

    // Diegetic character interactions in Central Hub (PartyKeeper, LevelMentor, GeneArchivist, ScalingHerald).
    auto* dev_field = std::get_if<FieldScene>(&host.ActiveScene());
    REQUIRE(dev_field != nullptr);
    auto find_placement = [&](u32 id) -> const Placement& {
        for (const auto& p : dev_map->placements) {
            if (p.id == id) return p;
        }
        FAIL("missing dev room placement");
        return dev_map->placements.front();
    };
    REQUIRE(host.HandleDevRoomInteract(*dev_field, find_placement(9002u))); // Nina PartyKeeper (7-hero unlimited)
    CHECK(host.Roster().ActiveCount() == 7u);
    CHECK(host.Roster().ReserveCount() == 0u);
    dev_field->dialogue_box.Close();
    REQUIRE(host.HandleDevRoomInteract(*dev_field, find_placement(9002u))); // Nina PartyKeeper (3-hero classic toggle)
    CHECK(host.Roster().ActiveCount() == 3u);
    CHECK(host.Roster().ReserveCount() == 4u);
    dev_field->dialogue_box.Close();

    REQUIRE(host.HandleDevRoomInteract(*dev_field, find_placement(9003u))); // Bunyan LevelMentor
    CHECK(host.Inventory().currency >= 50000);
    dev_field->dialogue_box.Close();

    REQUIRE(host.HandleDevRoomInteract(*dev_field, find_placement(9004u))); // Deis GeneArchivist
    CHECK(host.Flags().Test(1024u));
    dev_field->dialogue_box.Close();

    REQUIRE(host.HandleDevRoomInteract(*dev_field, find_placement(9005u))); // Garr ScalingHerald
    dev_field->dialogue_box.Close();

    // Walk into West Endgame Sanctum and engage Myria (BOSS055) in-place without warping.
    dev_field->controller.LoadArea(*dev_map, Vec3{12.0f, 0.0f, 17.0f}, 0u);
    REQUIRE(host.HandleDevRoomInteract(*dev_field, find_placement(9302u))); // Myria
    REQUIRE(std::holds_alternative<BattleScene>(host.ActiveScene()));
    CHECK(std::get<BattleScene>(host.ActiveScene()).encounter_id == 55u);
    // Returning from battle puts the player right back in the Dev Room at (12, 17) while preserving campaign return.
    host.ReturnToField();
    REQUIRE(std::holds_alternative<FieldScene>(host.ActiveScene()));
    CHECK(host.CurrentScenePhase() == ScenePhase::DevRoom);
    CHECK(std::get<FieldScene>(host.ActiveScene()).controller.Leader().position.x == doctest::Approx(12.0f));
    CHECK(std::get<FieldScene>(host.ActiveScene()).controller.Leader().position.z == doctest::Approx(17.0f));
    CHECK(host.DevRoomReturn().valid);
    CHECK(host.DevRoomReturn().area_id == 5u);

    // Exit Dev Room cleanly restores original campaign area and coordinates.
    host.ExitDevRoom();
    REQUIRE(std::holds_alternative<FieldScene>(host.ActiveScene()));
    const auto& restored = std::get<FieldScene>(host.ActiveScene());
    CHECK(restored.area_id == 5u);
    CHECK(restored.controller.Leader().position.x == doctest::Approx(11.0f));
    CHECK(restored.controller.Leader().position.z == doctest::Approx(13.0f));
    CHECK(host.CurrentScenePhase() == ScenePhase::Gameplay);
}

TEST_CASE("bof3_shell: boss013 scripted defeat returns ToArea, ActivePlCharId and area_script work") {
    SceneHost host{};
    sdk::HostServiceTable svc{};
    svc.abi_version = sdk::kContractABIVersion;
    svc.struct_size = static_cast<u32>(sizeof(svc));
    REQUIRE(host.Load(&svc, false));

    // Area 24 script 1 dispatches Area024OnScript cleanly via both API and dev command.
    host.EnterField(24u, "area024", Vec3{10.0f, 0.0f, 10.0f});
    CHECK(host.DispatchAreaScript(1u) == 0xFFu);
    char reply[128]{};
    usize reply_len = 0u;
    CHECK(host.ExecDevCommand("area_script 1", reply, sizeof(reply), &reply_len));
    CHECK(StrView{reply, reply_len}.find("ok: area_script=1") != StrView::npos);

    // ActivePlCharId resolves matching 3-character retail party formation (RyuChild=0 + NinaChild=1 + Garr=6 -> 0x012).
    host.Roster().active_members.clear();
    const std::array<u8, 3> char_ids{0u, 1u, 6u};
    for (const u8 cid : char_ids) {
        const sim::Entity e = host.Registry().create();
        CharacterIdentity id{};
        id.character_id = cid;
        id.joined = true;
        host.Registry().emplace<CharacterIdentity>(e, id);
        host.Registry().emplace<party::BaseAttributes>(e,
                                                       party::BaseAttributes{.level = 5, .max_hp = 50, .max_ap = 10});
        host.Registry().emplace<party::ResolvedAttributes>(
            e, party::ResolvedAttributes{.level = 5, .max_hp = 50, .max_ap = 10});
        host.Registry().emplace<party::Vitals>(e, party::Vitals{.hp = 50, .ap = 10});
        (void)party::AddPartyMember(host.Roster(), e, true);
    }
    CHECK(host.ActivePartyPresetId() == 0x012u);

    // Boss013 (Balio & Sunder) scripted defeat returns cleanly to field (not Title) with revived party HP >= 1.
    Enemy balio{};
    balio.id = 13u;
    balio.name = "Balio";
    balio.hp = 500;
    balio.pwr = 20;
    balio.def = 10;
    balio.agl = 10;
    const std::array<Enemy, 1> foes{balio};
    host.EnterBattle(13u, foes, true);
    auto* battle = std::get_if<BattleScene>(&host.ActiveScene());
    REQUIRE(battle != nullptr);
    for (const sim::Entity m : host.Roster().active_members) {
        host.Registry().get<party::Vitals>(m).hp = 0;
    }
    battle->phase = BattlePhase::Defeat;
    const auto* b013 = host.Bosses().Find(13u);
    REQUIRE(b013 != nullptr);
    battle->ending_decision = b013->on_ending(*b013, battle->boss_ctx, 0u, 0u);
    CHECK(battle->ending_decision.exit == BossEndingExit::ToArea);

    struct MockIn {
        sdk::GameInput in{};
    } mock_in{};
    mock_in.in.pressed_mask = sdk::kInputConfirm;
    svc.host = &mock_in;
    svc.capability_flags = sdk::kServiceCapInput;
    svc.read_input = [](void* h, sdk::GameInput* out) -> bool {
        *out = static_cast<MockIn*>(h)->in;
        return true;
    };
    host.Tick(&svc, 1.0 / 30.0);
    REQUIRE(std::holds_alternative<FieldScene>(host.ActiveScene()));
    for (const sim::Entity m : host.Roster().active_members) {
        CHECK(host.Registry().get<party::Vitals>(m).hp >= 1);
    }
}

TEST_CASE("bof3_shell: steady-state Tick + RenderExtract perform zero heap allocations in Field, Menu, and Battle") {
    SceneHost host{};
    sdk::HostServiceTable svc{};
    svc.abi_version = sdk::kContractABIVersion;
    svc.struct_size = static_cast<u32>(sizeof(svc));
    REQUIRE(host.Load(&svc, false));

    auto verify_zero_alloc_steady_state = [&](const char* label) {
        for (int warm = 0; warm < 4; ++warm) {
            host.Tick(&svc, 1.0 / 60.0);
            host.RenderExtract(&svc, 0.5);
        }
        const fixtures::AllocationCounter counter{};
        for (int frame = 0; frame < 16; ++frame) {
            host.Tick(&svc, 1.0 / 60.0);
            host.RenderExtract(&svc, 0.5);
        }
        const u64 allocs = counter.Finish();
        INFO("scene=", label, " steady_state_allocs=", allocs);
        CHECK(allocs == 0u);
    };

    host.EnterField(kDaunaMineAreaId, "area024", Vec3{10.0f, 0.0f, 14.0f});
    verify_zero_alloc_steady_state("Field");

    host.EnterMenu(menu::CampMenuTab::Status, false);
    verify_zero_alloc_steady_state("Menu");

    Enemy gary{};
    gary.id = 1u;
    gary.name = "Gary";
    gary.hp = 120;
    gary.pwr = 14;
    gary.def = 6;
    gary.agl = 11;
    const std::array<Enemy, 1> foes{gary};
    host.EnterBattle(1u, foes, true);
    verify_zero_alloc_steady_state("Battle");
}

TEST_CASE("bof3_shell: unlimited 7-member active party in Field, Camp Menu, and Battle with uncapped 64-bit damage") {
    SceneHost host{};
    sdk::HostServiceTable svc{};
    svc.abi_version = sdk::kContractABIVersion;
    svc.struct_size = static_cast<u32>(sizeof(svc));
    REQUIRE(host.Load(&svc, false));

    // Add 6 more heroes so all 7 classic heroes are simultaneously active.
    auto& reg = host.Registry();
    for (u16 cid = 1u; cid < 7u; ++cid) {
        const sim::Entity member = reg.create();
        CharacterIdentity ident{};
        ident.character_id = cid;
        reg.emplace<CharacterIdentity>(member, ident);
        Combatant comb{};
        comb.is_ally = true;
        comb.slot = static_cast<u8>(cid);
        reg.emplace<Combatant>(member, comb);
        party::Vitals vit{};
        vit.hp = 50000;
        vit.ap = 5000;
        reg.emplace<party::Vitals>(member, vit);
        party::BaseAttributes base{};
        base.level = 250;
        base.max_hp = 50000;
        base.max_ap = 5000;
        base.power = 120000;
        base.defense = 1000;
        base.agility = 200;
        base.intelligence = 120000;
        reg.emplace<party::BaseAttributes>(member, base);
        party::ResolvedAttributes res{};
        res.max_hp = 50000;
        res.max_ap = 5000;
        res.power = 120000;
        res.defense = 1000;
        res.agility = 200;
        res.intelligence = 120000;
        res.accuracy = 100.0;
        reg.emplace<party::ResolvedAttributes>(member, res);
        host.Roster().active_members.push_back(member);
    }
    REQUIRE(host.Roster().ActiveCount() == 7u);

    host.EnterField(kDaunaMineAreaId, "area024", Vec3{10.0f, 0.0f, 14.0f});
    auto* field = std::get_if<FieldScene>(&host.ActiveScene());
    REQUIRE(field != nullptr);
    CHECK(field->controller.Party().size() == 7u);
    host.Tick(&svc, 1.0 / 60.0);
    host.RenderExtract(&svc, 0.5);

    host.EnterMenu(menu::CampMenuTab::Status, false);
    host.Tick(&svc, 1.0 / 60.0);
    host.RenderExtract(&svc, 0.5);

    Enemy boss{};
    boss.id = 1u;
    boss.name = "Colossus";
    boss.hp = 1000000;
    boss.pwr = 100;
    boss.def = 10;
    boss.agl = 10;
    const std::array<Enemy, 1> foes{boss};
    host.EnterBattle(1u, foes, true);
    auto* battle = std::get_if<BattleScene>(&host.ActiveScene());
    REQUIRE(battle != nullptr);
    CHECK(host.Roster().ActiveCount() == 7u);
    host.Tick(&svc, 1.0 / 60.0);
    host.RenderExtract(&svc, 0.5);

    // Uncapped 64-bit physical and magic damage vs vanilla_caps=true.
    battle::CombatResolver resolver{};
    party::ResolvedAttributes hi_atk{};
    hi_atk.power = 120000;
    hi_atk.intelligence = 120000;
    hi_atk.agility = 200;
    hi_atk.accuracy = 100.0;
    party::ResolvedAttributes low_def{};
    low_def.defense = 10;
    low_def.agility = 10;
    low_def.intelligence = 10;

    battle::CombatOptions unlocked{};
    unlocked.vanilla_caps = false;
    battle::CombatOptions vanilla{};
    vanilla.vanilla_caps = true;
    battle::CombatFlags no_flags{};
    sim::DeterministicRng rng{42u};
    bool crit = false;

    CHECK(resolver.RollPhysicalDamage(hi_atk, low_def, 0u, 0u, false, false, battle::FormationId::Normal, false,
                                      no_flags, no_flags, unlocked, rng, crit) > 50000);
    CHECK(resolver.RollPhysicalDamage(hi_atk, low_def, 0u, 0u, false, false, battle::FormationId::Normal, false,
                                      no_flags, no_flags, vanilla, rng, crit) == 9999);
    CHECK(battle::CombatResolver::RollMagicDamage(100, hi_atk.intelligence, low_def.intelligence, 0u, nullptr,
                                                  battle::FormationId::Normal, false, false, false, unlocked,
                                                  rng) > 50000);
    CHECK(battle::CombatResolver::RollMagicDamage(100, hi_atk.intelligence, low_def.intelligence, 0u, nullptr,
                                                  battle::FormationId::Normal, false, false, false, vanilla,
                                                  rng) == 9999);
}

TEST_CASE("bof3_shell: live battle spawns scale enemy stats and boss part HP across Dragon Tiers") {
    SceneHost host{};
    sdk::HostServiceTable svc{};
    svc.abi_version = sdk::kContractABIVersion;
    svc.struct_size = static_cast<u32>(sizeof(svc));
    REQUIRE(host.Load(&svc, false));

    Enemy boss{};
    boss.id = 1u;
    boss.name = "Gary";
    boss.hp = 400;
    boss.ap = 60u;
    boss.pwr = 25;
    boss.def = 15;
    boss.agl = 12;
    boss.intellect = 14u;
    boss.level = 10u;
    boss.boss = true;
    const std::array<Enemy, 1> foes{boss};

    host.ScalingState().active_curve = sim::scaling::ScaleCurve::Off;
    host.ScalingState().dragon_tier = 0;
    host.EnterBattle(1u, foes, true);
    auto* b_dt0 = std::get_if<BattleScene>(&host.ActiveScene());
    REQUIRE(b_dt0 != nullptr);
    REQUIRE_FALSE(b_dt0->enemies.empty());
    const auto stats_dt0 = host.Registry().get<party::ResolvedAttributes>(b_dt0->enemies[0]);
    const i32 part_hp_dt0 = b_dt0->boss_ctx.parts[0].max_hp;

    host.ScalingState().active_curve = sim::scaling::ScaleCurve::Dynamic;
    host.ScalingState().dragon_tier = 10;
    host.EnterBattle(1u, foes, true);
    auto* b_dt10 = std::get_if<BattleScene>(&host.ActiveScene());
    REQUIRE(b_dt10 != nullptr);
    REQUIRE_FALSE(b_dt10->enemies.empty());
    const auto stats_dt10 = host.Registry().get<party::ResolvedAttributes>(b_dt10->enemies[0]);
    const i32 part_hp_dt10 = b_dt10->boss_ctx.parts[0].max_hp;

    CHECK(stats_dt10.max_hp > stats_dt0.max_hp);
    CHECK(stats_dt10.power > stats_dt0.power);
    CHECK(stats_dt10.defense > stats_dt0.defense);
    CHECK(stats_dt10.agility > stats_dt0.agility);
    CHECK(stats_dt10.intelligence > stats_dt0.intelligence);
    CHECK(part_hp_dt10 > part_hp_dt0);
}

TEST_CASE(
    "bof3_shell: Wave 3 QoL (Quick-Save/Load, SortInventory, PartySwap, Auto-Battle, Achievements, ScenePhase HUD)") {
    SceneHost host{};
    sdk::HostServiceTable svc{};
    svc.abi_version = sdk::kContractABIVersion;
    svc.struct_size = static_cast<u32>(sizeof(svc));
    REQUIRE(host.Load(&svc, false));
    CHECK(host.Achievements().TotalCount() == 12u);

    // TitleScene blocks gameplay HUD/badges via BuildOverlayFramePlan.
    const OverlayFramePlan title_plan = host.BuildCurrentOverlayPlan(false);
    CHECK_FALSE(title_plan.allow_gameplay_hud);
    CHECK_FALSE(title_plan.allow_dragon_tier_badge);
    CHECK_FALSE(title_plan.allow_gameplay_notices);

    // Quick-Save & Quick-Load round-trip via dev commands.
    host.EnterField(kDaunaMineAreaId, "area024", Vec3{10.0f, 0.0f, 14.0f});
    host.Inventory().currency = 777;
    char reply[128]{};
    usize rlen = 0u;
    REQUIRE(host.ExecDevCommand("quick_save", reply, sizeof(reply), &rlen));
    CHECK(StrView(reply, rlen).find("ok:") != StrView::npos);
    host.Inventory().currency = 1;
    REQUIRE(host.ExecDevCommand("quick_load", reply, sizeof(reply), &rlen));
    CHECK(host.Inventory().currency == 777);

    // SortInventory deterministically orders stacks.
    (void)party::AddStack(host.Inventory(), ::core::StrID("item.0.9"), 1);
    (void)party::AddStack(host.Inventory(), ::core::StrID("item.0.1"), 2);
    REQUIRE(host.ExecDevCommand("sort_inventory", reply, sizeof(reply), &rlen));
    CHECK(host.Inventory().stacks.size() >= 2u);

    // PartyLimit moves excess active members into reserve, and party_swap swaps back.
    auto& reg = host.Registry();
    for (u16 cid = 1u; cid < 5u; ++cid) {
        const sim::Entity m = reg.create();
        reg.emplace<CharacterIdentity>(m, CharacterIdentity{.character_id = cid});
        reg.emplace<Combatant>(m, Combatant{.slot = static_cast<u8>(cid), .is_ally = true});
        reg.emplace<party::Vitals>(m, party::Vitals{.hp = 100, .ap = 20});
        reg.emplace<party::BaseAttributes>(m, party::BaseAttributes{.level = 10, .max_hp = 100, .power = 50});
        reg.emplace<party::ResolvedAttributes>(
            m, party::ResolvedAttributes{.max_hp = 100, .power = 50, .agility = 30, .accuracy = 100.0});
        host.Roster().active_members.push_back(m);
    }
    host.SetPartyLimit(3u);
    CHECK(host.Roster().active_members.size() == 3u);
    CHECK(host.Roster().reserve_members.size() == 2u);
    const sim::Entity before_active0 = host.Roster().active_members[0];
    const sim::Entity before_reserve0 = host.Roster().reserve_members[0];
    REQUIRE(host.SwapPartyMember(0u, 0u));
    CHECK(host.Roster().active_members[0] == before_reserve0);
    CHECK(host.Roster().reserve_members[0] == before_active0);

    // Auto-Battle + victory achievement + toast notice + ScenePhase-gated Gameplay HUD.
    REQUIRE(host.ExecDevCommand("auto_battle on", reply, sizeof(reply), &rlen));
    Enemy slime{};
    slime.id = 1u;
    slime.name = "Slime";
    slime.hp = 5;
    slime.pwr = 1;
    slime.def = 0;
    slime.agl = 1;
    slime.xp = 20;
    slime.money = 10;
    const std::array<Enemy, 1> foes{slime};
    host.EnterBattle(1u, foes, true);
    for (int t = 0; t < 120; ++t) {
        host.Tick(&svc, 1.0 / 30.0);
        const auto* b = std::get_if<BattleScene>(&host.ActiveScene());
        if (b != nullptr && b->phase == BattlePhase::Victory) break;
    }
    const auto* b_after = std::get_if<BattleScene>(&host.ActiveScene());
    REQUIRE(b_after != nullptr);
    CHECK(b_after->phase == BattlePhase::Victory);
    CHECK(host.Achievements().IsUnlocked(::core::StrID(bof3::extras::achievement_id::kFirstBattle)));
    host.Tick(&svc, 1.0 / 30.0);
    CHECK(host.Toast().Active());
    host.RenderExtract(&svc, 0.5);
}

TEST_CASE("bof3_shell: Wave 4 Dev Room covers all 35 story bosses, 7-hero Nina toggle, and Bunyan Lv 999 mentoring") {
    SceneHost host{};
    sdk::HostServiceTable svc{};
    svc.abi_version = sdk::kContractABIVersion;
    svc.struct_size = static_cast<u32>(sizeof(svc));
    REQUIRE(host.Load(&svc, false));

    // Verify all 35 registered story boss overlays are present in DevRoomEntities().
    const auto entities = DevRoomEntities();
    constexpr std::array<u16, 35u> kAllStoryBossIds{
        1u,  2u,  4u,  7u,  8u,  12u, 13u, 14u, 15u, 17u, 18u, 21u, 22u, 23u, 24u, 25u, 28u, 29u,
        30u, 31u, 32u, 33u, 34u, 35u, 36u, 37u, 38u, 40u, 42u, 49u, 50u, 51u, 52u, 54u, 55u,
    };
    for (const u16 boss_id : kAllStoryBossIds) {
        bool found = false;
        for (const auto& spec : entities) {
            if (spec.role == DevRoomEntityRole::BossFight && spec.encounter_id == boss_id) {
                found = true;
                break;
            }
        }
        INFO("missing story boss_id=", boss_id);
        CHECK(found);
    }

    // Enter Dev Room from non-blocking area, then verify Nina 7<->3 toggle and Bunyan Lv 250 / Lv 999.
    host.EnterField(10u, "area010", Vec3{6.0f, 0.0f, 6.0f});
    REQUIRE(host.TryEnterDevRoom() == DevRoomEntryVerdict::Allowed);
    auto* field = std::get_if<FieldScene>(&host.ActiveScene());
    REQUIRE(field != nullptr);
    CHECK(IsDevRoomArea(field->area_id));

    Placement nina{};
    nina.id = 9002u;
    REQUIRE(host.HandleDevRoomInteract(*field, nina));
    CHECK(host.Roster().ActiveCount() == 7u);
    REQUIRE(host.HandleDevRoomInteract(*field, nina));
    CHECK(host.Roster().ActiveCount() == 3u);
    REQUIRE(host.HandleDevRoomInteract(*field, nina));
    CHECK(host.Roster().ActiveCount() == 7u);

    Placement bunyan{};
    bunyan.id = 9003u;
    bool reached_250 = false;
    bool reached_1000 = false;
    for (int i = 0; i < 8; ++i) {
        REQUIRE(host.HandleDevRoomInteract(*field, bunyan));
        const i64 lvl = host.Registry().get<party::BaseAttributes>(host.Roster().active_members[0]).level;
        if (lvl == 250) reached_250 = true;
        if (lvl == 1000) reached_1000 = true;
    }
    CHECK(reached_250);
    CHECK(reached_1000);
}

TEST_CASE("bof3_shell: default game runs pure classic with scaling, auto-save, and modern overlays strictly opt-in") {
    SceneHost host{};
    sdk::HostServiceTable svc{};
    svc.abi_version = sdk::kContractABIVersion;
    svc.struct_size = static_cast<u32>(sizeof(svc));
    REQUIRE(host.Load(&svc, false));

    CHECK(host.ScalingState().active_curve == sim::scaling::ScaleCurve::Off);
    CHECK_FALSE(host.ScalingState().IsActive());
    CHECK(host.EnhancedSettings().party_limit == 3u);
    CHECK_FALSE(host.EnhancedSettings().auto_save_enabled);
    CHECK_FALSE(host.EnhancedSettings().show_boss_hp_bar);
    CHECK_FALSE(host.EnhancedSettings().auto_battle);

    // Entering Field does not trigger an Auto-Saved toast or draw a DT badge on default Off/DT0.
    host.Tick(&svc, 1.0 / 30.0);
    host.EnterField(kDaunaMineAreaId, "area024", Vec3{10.0f, 0.0f, 14.0f});
    CHECK_FALSE(host.Toast().Active());
    ui::UiDrawBatch field_overlays{};
    host.AppendScenePhaseHudOverlays(field_overlays);
    CHECK(field_overlays.quads.empty());
    CHECK(field_overlays.labels.empty());

    // Entering a boss battle spawns unmodified raw Enemy stats and draws zero modern boss HP bar until opted in.
    Enemy boss{};
    boss.id = 1u;
    boss.name = "Gary";
    boss.hp = 400;
    boss.ap = 60u;
    boss.pwr = 25;
    boss.def = 15;
    boss.agl = 12;
    boss.intellect = 14u;
    boss.level = 10u;
    boss.boss = true;
    const std::array<Enemy, 1> foes{boss};
    host.EnterBattle(1u, foes, true);
    const auto* battle = std::get_if<BattleScene>(&host.ActiveScene());
    REQUIRE(battle != nullptr);
    REQUIRE_FALSE(battle->enemies.empty());
    const auto stats = host.Registry().get<party::ResolvedAttributes>(battle->enemies[0]);
    CHECK(stats.max_hp == 400);
    CHECK(stats.max_ap == 60);
    CHECK(stats.power == 25);
    CHECK(stats.defense == 15);
    CHECK(stats.agility == 12);
    CHECK(stats.intelligence == 14);
    CHECK(stats.level == 10);

    ui::UiDrawBatch battle_overlays{};
    host.AppendScenePhaseHudOverlays(battle_overlays);
    CHECK(battle_overlays.quads.empty());
    CHECK(battle_overlays.labels.empty());
}

TEST_CASE("bof3_shell: RestoreSnapshot clears transient scenario busy flags and plain attack clears stale spell VFX") {
    SceneHost host{};
    sdk::HostServiceTable svc{};
    svc.abi_version = sdk::kContractABIVersion;
    svc.struct_size = static_cast<u32>(sizeof(svc));
    REQUIRE(host.Load(&svc, false));

    host.EnterField(kDaunaMineAreaId, "area024", Vec3{10.0f, 0.0f, 14.0f});
    const save::WorldSnapshot snap = host.CaptureSnapshot();
    host.ScenarioState().message_busy = true;
    host.ScenarioState().battle_busy = true;
    host.ScenarioState().fade_busy = true;
    REQUIRE(host.RestoreSnapshot(snap));
    CHECK_FALSE(host.ScenarioState().message_busy);
    CHECK_FALSE(host.ScenarioState().battle_busy);
    CHECK_FALSE(host.ScenarioState().fade_busy);

    // Plant stale spell state in BattleScene, then execute a plain attack and confirm VFX is cleared.
    Enemy foe{};
    foe.id = 2u;
    foe.name = "Eye Goo";
    foe.hp = 120;
    foe.pwr = 8;
    foe.def = 4;
    foe.agl = 1;
    const std::array<Enemy, 1> foes{foe};
    host.EnterBattle(2u, foes, false);

    auto* battle = std::get_if<BattleScene>(&host.ActiveScene());
    REQUIRE(battle != nullptr);
    REQUIRE_FALSE(battle->enemies.empty());
    battle->bmagic_ctx.finished = false;
    battle->active_magic.finished = false;

    sdk::GameInput input{};
    svc.host = &input;
    svc.read_input = [](void* h, sdk::GameInput* out) -> bool {
        *out = *static_cast<sdk::GameInput*>(h);
        return true;
    };

    // Confirm Fight -> confirm target -> Execute.
    REQUIRE(battle->phase == BattlePhase::Command);
    const u32 sfx_before = host.SfxCueCount();
    for (int i = 0; i < 12 && battle->phase != BattlePhase::Execute; ++i) {
        input.pressed_mask = sdk::kInputConfirm;
        host.Tick(&svc, 1.0 / 30.0);
        input.pressed_mask = 0u;
        host.Tick(&svc, 1.0 / 30.0);
    }
    REQUIRE(battle->phase == BattlePhase::Execute);
    for (int i = 0; i < 30 && !battle->active_magic.finished; ++i) {
        input.pressed_mask = 0u;
        host.Tick(&svc, 1.0 / 30.0);
    }
    CHECK(host.SfxCueCount() > sfx_before);
    CHECK(battle->active_bmagic_prog == nullptr);
    CHECK(battle->bmagic_ctx.finished);
    CHECK(battle->active_magic.finished);
}

} // namespace
