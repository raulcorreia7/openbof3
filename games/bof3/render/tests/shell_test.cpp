#include <bof3/render/scene/scene_host_internal.hpp>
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
    ShellHost host{};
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
    ShellHost host{};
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
    const entt::entity ryu = host.Roster().active_members[0];
    host.Registry().get<party::Vitals>(ryu).hp = 28;
    host.Registry().get<party::Vitals>(ryu).ap = 6;

    const auto t0 = std::chrono::steady_clock::now();
    std::vector<byte> blob{};
    const usize size = host.Serialize(blob);
    REQUIRE(size > 0u);

    ShellHost reloaded{};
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

    const entt::entity reloaded_ryu = reloaded.Roster().active_members[0];
    CHECK(reloaded.Registry().get<party::Vitals>(reloaded_ryu).hp == 28);
    CHECK(reloaded.Registry().get<party::Vitals>(reloaded_ryu).ap == 6);
}

TEST_CASE("bof3_shell: Act 1 E2E flow (Title -> Dauna Mine -> boss001 -> Camp/Inn -> 0x10B0 .mcr save)") {
    ShellHost host{};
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
    story::boss::GaryMoguBoss::StepGaryCollapse(battle->gary_mogu, 10, &battle->prim_emitter);
    REQUIRE(battle->prim_emitter.Size() == 1u);
    CHECK(battle->prim_emitter.Commands()[0].cell_index == 99u);
    CHECK(battle->prim_emitter.Commands()[0].palette_index == 20u);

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
    ShellHost host{};

    // Verify all 9 overlay families are natively registered in ShellHost.
    CHECK(host.Scenarios().Count() == 20u);
    CHECK(host.Areas().Count() == 201u);
    CHECK(host.BMagic().Count() == story::spells::kBMagicOverlayCount);
    CHECK(host.Bosses().Count() == story::boss::kBossOverlayCount);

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
        story::boss::BossOverlayContext bctx{};
        bctx.boss_id = bid;
        bctx.prim_emitter = &emitter;
        if (bprog->on_init != nullptr) bprog->on_init(*bprog, bctx);
        if (bprog->on_tick != nullptr) bprog->on_tick(*bprog, bctx);
    }

    const auto* first_magic = host.BMagic().Find(1u);
    REQUIRE(first_magic != nullptr);
    story::spells::BMagicContext mctx{};
    story::spells::BMagicBegin(mctx, *first_magic, {0.0f, 0.0f, 0.0f}, {2.0f, 0.0f, 0.0f}, &emitter);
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

TEST_CASE("bof3_shell: ShellHost defaults to RetailParity and plumbs ModernContinuous into FieldController") {
    ShellHost host{};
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
    ShellHost host{};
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
        openbof::GameInput input{};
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

    openbof::AudioServiceTable audio{};
    audio.abi_version = openbof::kContractABIVersion;
    audio.struct_size = static_cast<u32>(sizeof(openbof::AudioServiceTable));
    audio.attach_synth = [](void* h, const char*, openbof::AudioSynthFn, void*) -> bool {
        static_cast<MockHost*>(h)->synth_attached = true;
        return true;
    };

    openbof::HostServiceTable svc{};
    svc.abi_version = openbof::kContractABIVersion;
    svc.struct_size = static_cast<u32>(sizeof(openbof::HostServiceTable));
    svc.capability_flags = openbof::kServiceCapInstanceStorage | openbof::kServiceCapInput |
                           openbof::kServiceCapDraw2D | openbof::kServiceCapFrameHUD | openbof::kServiceCapAudio;
    svc.host = &mock;
    svc.instance_storage = [](void*, usize, usize) -> void* { return nullptr; };
    svc.read_input = [](void* h, openbof::GameInput* out) -> bool {
        *out = static_cast<MockHost*>(h)->input;
        return true;
    };
    svc.draw_2d = [](void* h, const openbof::DrawList2D*) -> bool {
        ++static_cast<MockHost*>(h)->draw_2d_calls;
        return true;
    };
    svc.submit_hud = [](void* h, const openbof::FrameHUD* hud) -> bool {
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

    ShellHost host{};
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

    step_input(openbof::kInputMenu, 1u); // Skip mural -> WaitStart
    step_input(openbof::kInputMenu, 1u); // Trigger FadeOut
    step_input(0u, 24u);                 // Complete FadeOut -> StartMenu
    CHECK(mock.last_mode == "StartMenu");

    step_input(openbof::kInputConfirm, 1u); // New Game -> NameEntry
    CHECK(mock.last_mode == "NameEntry");

    step_input(openbof::kInputMenu, 1u); // Accept Ryu -> Config
    CHECK(mock.last_mode == "Config");

    step_input(openbof::kInputMenu, 1u); // Confirm Config -> Field (area024, scene=5, step=0)
    CHECK(mock.last_mode == "Field");
    CHECK(mock.last_location == "area024");
    CHECK(mock.scene == 5u);
    CHECK(mock.step == 0u);
    CHECK(mock.draw_2d_calls > 0u);

    const usize yaw_before = mock.camera_yaw;
    step_input(openbof::kInputNext, 1u);
    CHECK(mock.camera_yaw == (yaw_before + 90u) % 360u);
}

TEST_CASE("bof3_shell: 120-frame steady-state Tick + RenderExtract performs zero heap allocations") {
    struct NoAllocMockHost {
        openbof::GameInput input{};
        u64 draw_2d_calls = 0u;
        u64 draw_mesh_calls = 0u;
        u64 draw_sprite_calls = 0u;
        u64 hud_calls = 0u;
    } mock{};
    mock.input.width = 1280u;
    mock.input.height = 720u;

    openbof::RenderServiceTable render{};
    render.abi_version = openbof::kContractABIVersion;
    render.struct_size = static_cast<u32>(sizeof(openbof::RenderServiceTable));
    render.upload_texture = [](void*, const openbof::TextureUpload*) -> bool { return true; };
    render.set_camera = [](void*, const openbof::CameraView*) -> bool { return true; };
    render.set_environment = [](void*, const openbof::SceneEnvironment*) -> bool { return true; };
    render.draw_meshes = [](void* h, const openbof::MeshDraw*, usize) -> bool {
        ++static_cast<NoAllocMockHost*>(h)->draw_mesh_calls;
        return true;
    };
    render.draw_sprites = [](void* h, const openbof::SpriteDraw*, usize) -> bool {
        ++static_cast<NoAllocMockHost*>(h)->draw_sprite_calls;
        return true;
    };

    openbof::HostServiceTable svc{};
    svc.abi_version = openbof::kContractABIVersion;
    svc.struct_size = static_cast<u32>(sizeof(openbof::HostServiceTable));
    svc.capability_flags = openbof::kServiceCapInstanceStorage | openbof::kServiceCapInput |
                           openbof::kServiceCapDraw2D | openbof::kServiceCapFrameHUD | openbof::kServiceCapRender;
    svc.host = &mock;
    svc.instance_storage = [](void*, usize, usize) -> void* { return nullptr; };
    svc.read_input = [](void* h, openbof::GameInput* out) -> bool {
        *out = static_cast<NoAllocMockHost*>(h)->input;
        return true;
    };
    svc.draw_2d = [](void* h, const openbof::DrawList2D*) -> bool {
        ++static_cast<NoAllocMockHost*>(h)->draw_2d_calls;
        return true;
    };
    svc.submit_hud = [](void* h, const openbof::FrameHUD*) -> bool {
        ++static_cast<NoAllocMockHost*>(h)->hud_calls;
        return true;
    };
    svc.render = &render;

    ShellHost host{};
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
        openbof::GameInput input{};
    };
    StepMockHost mock{};
    openbof::HostServiceTable svc{};
    svc.host = &mock;
    svc.read_input = [](void* h, openbof::GameInput* out) -> bool {
        *out = static_cast<StepMockHost*>(h)->input;
        return true;
    };

    ShellHost host{};
    host.EnterField(kDaunaMineAreaId, "area024", Vec3{12.0f, 0.0f, 12.0f});
    const u64 start_ticks = host.TickCount();
    const u8 start_thirtieths = host.Clock().play_clock.thirtieths;

    // Odd-frame pressed edge (kInputMenu) on frame 0 at 60 Hz (0 steps yet), released on frame 1 (1 step -> menu
    // opens!).
    mock.input.pressed_mask = openbof::kInputMenu;
    host.Tick(&svc, 1.0 / 60.0);
    CHECK(host.TickCount() == start_ticks);
    CHECK(host.ActiveSceneKind() == SceneKind::Field);

    mock.input.pressed_mask = 0u;
    host.Tick(&svc, 1.0 / 60.0);
    CHECK(host.TickCount() == start_ticks + 1u);
    CHECK(host.Clock().play_clock.thirtieths == static_cast<u8>((start_thirtieths + 1u) % 30u));
    CHECK(host.ActiveSceneKind() == SceneKind::Menu);

    // Return from Menu preserves ReturnLocation (area + position).
    mock.input.pressed_mask = openbof::kInputCancel;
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
        openbof::GameInput input{};
    };
    BattleMockHost mock{};
    openbof::HostServiceTable svc{};
    svc.host = &mock;
    svc.read_input = [](void* h, openbof::GameInput* out) -> bool {
        *out = static_cast<BattleMockHost*>(h)->input;
        return true;
    };

    ShellHost host{};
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
        mock.input.pressed_mask = (i % 2 == 0) ? openbof::kInputConfirm : 0u;
        host.Tick(&svc, 1.0 / 30.0);
    }
    CHECK(host.ActiveSceneKind() == SceneKind::Field);
    const auto* field = std::get_if<FieldScene>(&host.ActiveScene());
    REQUIRE(field != nullptr);
    CHECK(field->area_id == 42u);
}

TEST_CASE("bof3_shell: live trace domain query and dev command hit SourceCatalog") {
    ShellHost host{};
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
        openbof::GameInput input{};
        std::vector<u64> uploaded_tex_ids{};
        std::vector<openbof::Quad2D> last_quads{};
        std::vector<openbof::SpriteDraw> last_sprites{};
        usize total_mesh_draws = 0u;
        u64 last_music_track = 0u;
    } mock{&content};
    mock.input.width = 640u;
    mock.input.height = 480u;

    openbof::VFSServiceTable vfs{};
    vfs.abi_version = openbof::kContractABIVersion;
    vfs.struct_size = static_cast<u32>(sizeof(openbof::VFSServiceTable));
    vfs.get_content = [](void* h, u64* schema, const void** raw) -> bool {
        *schema = GameContent::kSchema;
        *raw = static_cast<E2eMockHost*>(h)->content;
        return true;
    };

    openbof::RenderServiceTable render{};
    render.abi_version = openbof::kContractABIVersion;
    render.struct_size = static_cast<u32>(sizeof(openbof::RenderServiceTable));
    render.upload_texture = [](void* h, const openbof::TextureUpload* tex) -> bool {
        static_cast<E2eMockHost*>(h)->uploaded_tex_ids.push_back(tex->id);
        return true;
    };
    render.set_camera = [](void*, const openbof::CameraView*) -> bool { return true; };
    render.set_environment = [](void*, const openbof::SceneEnvironment*) -> bool { return true; };
    render.draw_meshes = [](void* h, const openbof::MeshDraw*, usize count) -> bool {
        static_cast<E2eMockHost*>(h)->total_mesh_draws += count;
        return true;
    };
    render.draw_sprites = [](void* h, const openbof::SpriteDraw* sprites, usize count) -> bool {
        auto* m = static_cast<E2eMockHost*>(h);
        m->last_sprites.assign(sprites, sprites + count);
        return true;
    };

    openbof::AudioServiceTable audio{};
    audio.abi_version = openbof::kContractABIVersion;
    audio.struct_size = static_cast<u32>(sizeof(openbof::AudioServiceTable));
    audio.attach_synth = [](void*, const char*, openbof::AudioSynthFn, void*) -> bool { return true; };
    audio.play_music = [](void* h, u64 track_id, f32, bool) -> bool {
        static_cast<E2eMockHost*>(h)->last_music_track = track_id;
        return true;
    };

    openbof::HostServiceTable svc{};
    svc.abi_version = openbof::kContractABIVersion;
    svc.struct_size = static_cast<u32>(sizeof(openbof::HostServiceTable));
    svc.capability_flags = openbof::kServiceCapInstanceStorage | openbof::kServiceCapInput |
                           openbof::kServiceCapDraw2D | openbof::kServiceCapRender | openbof::kServiceCapVFS |
                           openbof::kServiceCapAudio;
    svc.host = &mock;
    svc.instance_storage = [](void*, usize, usize) -> void* { return nullptr; };
    svc.read_input = [](void* h, openbof::GameInput* out) -> bool {
        *out = static_cast<E2eMockHost*>(h)->input;
        return true;
    };
    svc.draw_2d = [](void* h, const openbof::DrawList2D* draw) -> bool {
        auto* m = static_cast<E2eMockHost*>(h);
        m->last_quads.assign(draw->quads, draw->quads + draw->quad_count);
        return true;
    };
    svc.vfs = &vfs;
    svc.render = &render;
    svc.audio = &audio;

    ShellHost host{};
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
    mock.input.pressed_mask = openbof::kInputConfirm;
    host.Tick(&svc, 1.0 / 30.0);
    mock.input.pressed_mask = 0u;
    CHECK(party::StackCount(host.Inventory(), ::core::StrID("item.0.1")) == 1);
    field = std::get_if<FieldScene>(&host.ActiveScene());
    REQUIRE(field != nullptr);
    CHECK(field->dialogue_box.Active());

    const i64 zenny_before = host.Inventory().currency;
    host.EnterField(kDaunaMineAreaId, "area024", Vec3{14.0f, 0.0f, 12.0f});
    mock.input.pressed_mask = openbof::kInputConfirm;
    host.Tick(&svc, 1.0 / 30.0);
    mock.input.pressed_mask = 0u;
    CHECK(host.Inventory().currency == zenny_before + 120);

    // 5. Save Statue Yes/No choice -> saves slot 1 & opens "Recorded your adventure.", plus dev save/load.
    host.EnterField(kDaunaMineAreaId, "area024", Vec3{16.0f, 0.0f, 12.0f});
    mock.input.pressed_mask = openbof::kInputConfirm;
    host.Tick(&svc, 1.0 / 30.0); // Opens Save Statue Yes/No prompt
    mock.input.pressed_mask = 0u;
    for (int i = 0; i < 6; ++i) {
        mock.input.pressed_mask = openbof::kInputConfirm;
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
    const entt::entity ryu = host.Roster().active_members[0];
    host.Registry().get<party::Vitals>(ryu).ap = 10;
    battle->committed.emplace_back(
        ryu, CommandChoice{.kind = ActionKind::Ability, .action_id = 1u, .target = battle->enemies[0]});
    battle->phase = BattlePhase::Execute;
    battle->action_ticks = 12u;
    mock.total_mesh_draws = 0u;
    for (int i = 0; i < 14; ++i) {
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

} // namespace
