#include <bof3/render/scene/host_internal.hpp>
#include <bof3/render/scene/session.hpp>
#include <bof3/systems/save/memory_card.hpp>
#include <engine/core/bytes.hpp>
#include <engine/core/hash.hpp>

#include <array>
#include <chrono>
#include <cstring>
#include <doctest/doctest.h>
#include <fixtures/allocation_counter.hpp>
#include <string>
#include <vector>

namespace {

using namespace core;
using namespace bof3;
using namespace bof3::scene;

constexpr f64 kStepDt30Hz = 1.0 / 30.0;
constexpr u32 kSteadyFrames = 120u;
constexpr usize kReplyBuf = 1024u;
constexpr u16 kSafeArea = 5u;

struct MockHost {
    sdk::GameInput input{};
    sdk::RenderServiceTable render{};
    sdk::HostServiceTable services{};
    u64 hud_calls = 0u, draw_2d_calls = 0u, draw_mesh_calls = 0u, draw_sprite_calls = 0u;

    MockHost() {
        render.abi_version = sdk::kContractABIVersion;
        render.struct_size = static_cast<u32>(sizeof(sdk::RenderServiceTable));
        render.upload_texture = [](void*, const sdk::TextureUpload*) -> bool { return true; };
        render.create_mesh = [](void*, const sdk::MeshDraw*) -> u64 { return 1u; };
        render.draw_retained_meshes = [](void* h, const sdk::RetainedMeshDraw*, usize) -> bool {
            ++static_cast<MockHost*>(h)->draw_mesh_calls;
            return true;
        };
        render.draw_meshes = [](void* h, const sdk::MeshDraw*, usize) -> bool {
            ++static_cast<MockHost*>(h)->draw_mesh_calls;
            return true;
        };
        render.draw_sprites = [](void* h, const sdk::SpriteDraw*, usize) -> bool {
            ++static_cast<MockHost*>(h)->draw_sprite_calls;
            return true;
        };

        services.abi_version = sdk::kContractABIVersion;
        services.struct_size = static_cast<u32>(sizeof(sdk::HostServiceTable));
        services.capability_flags = sdk::kServiceCapInstanceStorage | sdk::kServiceCapInput | sdk::kServiceCapDraw2D |
                                    sdk::kServiceCapFrameHUD | sdk::kServiceCapRender;
        services.host = this;
        services.instance_storage = [](void*, usize, usize) -> void* { return nullptr; };
        services.read_input = [](void* h, sdk::GameInput* out) -> bool {
            *out = static_cast<MockHost*>(h)->input;
            return true;
        };
        services.draw_2d = [](void* h, const sdk::DrawList2D*) -> bool {
            ++static_cast<MockHost*>(h)->draw_2d_calls;
            return true;
        };
        services.submit_hud = [](void* h, const sdk::FrameHUD*) -> bool {
            ++static_cast<MockHost*>(h)->hud_calls;
            return true;
        };
        services.render = &render;
    }
};

void Pulse(Session& s, MockHost& m, u32 btn) {
    m.input.held_mask = m.input.pressed_mask = btn;
    s.Tick(&m.services, kStepDt30Hz);
    m.input.held_mask = m.input.pressed_mask = 0u;
    s.Tick(&m.services, kStepDt30Hz);
}

Str ExecCmd(Session& s, StrView cmd) {
    std::array<char, kReplyBuf> b{};
    usize n = 0u;
    REQUIRE_MESSAGE(s.ExecDevCommand(cmd, b.data(), b.size(), &n), Str{cmd});
    return {b.data(), std::min(n, b.size() - 1u)};
}

Str QueryJson(const Session& s, StrView dom) {
    std::array<char, kReplyBuf> b{};
    usize n = 0u;
    REQUIRE(s.QueryDomainJSON(dom, b.data(), b.size(), &n));
    return {b.data(), std::min(n, b.size() - 1u)};
}

Enemy MakeEnemy(u32 id, StrView name, i32 hp, i32 pwr = 10, i32 def = 4, i32 agl = 8) {
    return Enemy{.name = Str{name}, .id = id, .hp = hp, .pwr = pwr, .def = def, .agl = agl};
}

party::Character MakeAlly(u32 cid, StrView name, i64 hp, i64 ap, i64 pwr, i64 agl) {
    party::Character ch{};
    ch.identity.character_id = cid;
    std::memcpy(ch.identity.name.data(), name.data(), std::min(name.size(), ch.identity.name.size() - 1u));
    ch.base = {
        .level = 10, .max_hp = hp, .max_ap = ap, .power = pwr, .defense = 10, .agility = agl, .intelligence = 12};
    ch.vitals = {.hp = hp, .ap = ap};
    ch.dirty_stats = true;
    return ch;
}

void RunZeroAlloc(Session& s, MockHost& m, const char* label) {
    for (u32 i = 0u; i < 4u; ++i) {
        s.Tick(&m.services, kStepDt30Hz);
        s.RenderExtract(&m.services, 1.0);
    }
    fixtures::AllocationCounter ctr;
    for (u32 i = 0u; i < kSteadyFrames; ++i) {
        s.Tick(&m.services, kStepDt30Hz);
        s.RenderExtract(&m.services, 1.0);
    }
    const u64 allocs = ctr.Finish();
    REQUIRE_MESSAGE(allocs == 0u, label);
}

TEST_CASE("session: title boot, glyph families, warp/dev_room/menu, oracle determinism, and zero-alloc steady state") {
    MockHost mock{};
    Session s{};
    Session b{};
    REQUIRE((s.Load(&mock.services, false) && b.Load(&mock.services, false)));
    for (u8 fam = 0u; fam <= static_cast<u8>(sim::InputGlyphFamily::Nintendo); ++fam) {
        mock.input.input_glyph_family = fam;
        s.Tick(&mock.services, kStepDt30Hz);
        b.Tick(&mock.services, kStepDt30Hz);
    }

    // Oracle determinism & domain queries.
    const Str oa = QueryJson(s, "oracle");
    const Str ob = QueryJson(b, "oracle");
    CHECK((oa == ob && oa.find(R"("rng":)") != Str::npos && oa.find(R"("flags_crc":)") != Str::npos &&
           oa.find(R"("inv_crc":)") != Str::npos && QueryJson(s, "world").find(R"("mode":"Title")") != Str::npos &&
           QueryJson(s, "party").find(R"("hero":"Ryu")") != Str::npos &&
           QueryJson(s, "entities").find(R"("count":)") != Str::npos));
    std::array<char, 64> tmp{};
    usize tn = 0u;
    CHECK_FALSE(s.QueryDomainJSON("nonexistent", tmp.data(), tmp.size(), &tn));

    // Zero-alloc across Title, Field, Battle (fresh session matching steady-state warmup).
    MockHost zm{};
    Session zs{};
    REQUIRE(zs.Load(&zm.services, false));
    RunZeroAlloc(zs, zm, "Title alloc");
    (void)ExecCmd(zs, "warp 24");
    zm.input.move_x = 0.5f;
    RunZeroAlloc(zs, zm, "Field alloc");
    zm.input.move_x = 0.0f;
    (void)ExecCmd(zs, "enter_battle 1");
    RunZeroAlloc(zs, zm, "Battle alloc");
    CHECK(zm.hud_calls >= kSteadyFrames * 3u);

    // Boot title sequence into Dauna Mine + warp/dev_room/menu flow.
    Session s2{};
    REQUIRE(s2.Load(&mock.services, false));
    s2.Tick(&mock.services, kStepDt30Hz);
    Pulse(s2, mock, sdk::kInputMenu);
    Pulse(s2, mock, sdk::kInputMenu);
    for (u32 i = 0u; i < 24u; ++i) s2.Tick(&mock.services, kStepDt30Hz);
    Pulse(s2, mock, sdk::kInputConfirm);
    Pulse(s2, mock, sdk::kInputMenu);
    Pulse(s2, mock, sdk::kInputMenu);
    CHECK((StrView{s2.ActiveModeName()} == "Field" && QueryJson(s2, "field").find(R"("area_id":24)") != Str::npos));

    CHECK(ExecCmd(s2, "warp 5").find("area005") != Str::npos);
    CHECK(ExecCmd(s2, "dev_room").find("ok:") != Str::npos);
    const Str before = QueryJson(s2, "field");
    mock.input.held_mask = sdk::kInputRight;
    mock.input.move_x = 1.0f;
    for (u32 i = 0u; i < 20u; ++i) s2.Tick(&mock.services, kStepDt30Hz);
    mock.input.held_mask = 0u;
    mock.input.move_x = 0.0f;
    CHECK((QueryJson(s2, "field") != before && ExecCmd(s2, "exit_dev_room").find("ok:") != Str::npos));
    CHECK((ExecCmd(s2, "open_menu").find("Menu") != Str::npos && StrView{s2.ActiveModeName()} == "Menu"));
    Pulse(s2, mock, sdk::kInputCancel);
    CHECK(StrView{s2.ActiveModeName()} == "Field");

    // Public Session opaque facade serialize/deserialize.
    Session s3_src{};
    REQUIRE(s3_src.Load(&mock.services, false));
    (void)ExecCmd(s3_src, "warp 5");
    std::vector<byte> sblob{};
    REQUIRE(s3_src.Serialize(sblob) > 0u);
    Session s3{};
    REQUIRE(s3.Deserialize(sblob));
    CHECK(StrView{s3.ActiveModeName()} == "Field");
    CHECK(QueryJson(s3, "oracle") == QueryJson(s3_src, "oracle"));
    s2.Quiesce(&mock.services, false);
    s2.Unload(&mock.services, false);
}

TEST_CASE(
    "session: unbounded battle, victory/escape, SpellRegistry safety, equip submenu, dev room gating, and stack") {
    MockHost mock{};
    SceneHost host{};
    REQUIRE(host.Load(&mock.services, false));

    // Dev room gating (Title -> Dauna -> Safe -> DevRoom -> Exit).
    CHECK(host.TryEnterDevRoom() == DevRoomEntryVerdict::BlockedNotInGameplay);
    host.EnterField(kDaunaMineAreaId, "area024", Vec3{4.0f, 0.0f, 4.0f});
    CHECK(host.TryEnterDevRoom() == DevRoomEntryVerdict::BlockedStoryLockArea);
    host.EnterField(kSafeArea, "area005", Vec3{7.0f, 0.0f, 9.0f});
    std::get<FieldScene>(host.ActiveScene()).controller.SetLeaderFacing(3u);
    REQUIRE(host.TryEnterDevRoom() == DevRoomEntryVerdict::Allowed);
    CHECK((host.CurrentScenePhase() == ScenePhase::DevRoom &&
           host.CanEnterDevRoom() == DevRoomEntryVerdict::BlockedAlreadyInside));

    // Field -> Menu/Battle/Inn/Shop -> Resume Field preserves exact suspended state.
    auto* fld = std::get_if<FieldScene>(&host.ActiveScene());
    REQUIRE((fld && !fld->npc_states.empty()));
    fld->controller.SetLeaderFacing(3u);
    fld->npc_states[0].position = {14.25f, 8.75f};
    fld->npc_states[0].waypoint_index = 2u;
    fld->npc_states[0].pause_timer = 0.5f;
    const Vec3 spos = fld->controller.Leader().position;
    auto check_resumed = [&] {
        CHECK((host.SceneStackDepth() == 1u && host.ActiveSceneKind() == SceneKind::Field));
        const auto& rf = std::get<FieldScene>(host.ActiveScene());
        CHECK((rf.controller.Leader().position == spos && rf.npc_states[0].position == Vec2{14.25f, 8.75f} &&
               rf.npc_states[0].waypoint_index == 2u));
    };
    host.EnterMenu(menu::CampMenuTab::Item, true);
    CHECK(host.SceneStackDepth() == 2u);
    host.ReturnToField();
    check_resumed();
    host.EnterInn({.base_cost = 20u});
    CHECK(host.ActiveSceneKind() == SceneKind::Inn);
    host.ReturnToField();
    check_resumed();
    GameContent dummy{};
    host.EnterShop(0u, dummy);
    CHECK(host.ActiveSceneKind() == SceneKind::Shop);
    host.ReturnToField();
    check_resumed();
    host.ExitDevRoom();
    CHECK(std::get<FieldScene>(host.ActiveScene()).area_id == kSafeArea);

    // Unbounded 5-ally vs 8-foe battle + Victory sync + Escape ring + SpellRegistry Upsert/Remove + equip submenu fail.
    auto& roster = host.Roster();
    for (u32 i = 0u; roster.ActiveCount() < 5u; ++i)
        REQUIRE(roster.AddMember(roster.CreateCharacter(MakeAlly(20u + i, "Ally", 200, 40, 40, 14)), true));
    roster.ResolveAllDirtyStats();
    std::vector<Enemy> horde;
    horde.reserve(8u);
    for (u32 i = 0u; i < 8u; ++i) horde.push_back(MakeEnemy(300u + i, "Slime", 1, 2, 0, 1));
    host.EnterBattle(99u, horde, false);
    auto* battle = std::get_if<BattleScene>(&host.ActiveScene());
    REQUIRE(battle != nullptr);
    CHECK((battle->allies.size() == roster.ActiveCount() && battle->enemies.size() == 8u));

    // SpellRegistry Upsert reallocation & Remove mid-cast without UAF.
    story::spells::BeginSpell(battle->bmagic_ctx, *host.Spells().Find(1u), Vec3{0.0f}, Vec3{2.0f, 0.0f, 0.0f},
                              &battle->vfx_emitter);
    battle->bmagic_ctx.magic_id = 1u;
    for (u32 id = 5000u; id < 5256u; ++id) host.Spells().Upsert(id, "mod_spell", {.magic_id = static_cast<u16>(id)});
    host.Tick(&mock.services, kStepDt30Hz);
    CHECK(battle->bmagic_ctx.tick >= 1u);
    REQUIRE(host.Spells().Remove(1u));
    host.Tick(&mock.services, kStepDt30Hz);
    CHECK((battle->bmagic_ctx.finished && battle->bmagic_ctx.magic_id == 0u));

    // Equip submenu failure preserves inventory stack.
    const StrID st_id("item.1.999");
    REQUIRE(party::AddStack(host.Inventory(), st_id, 1) == 1);
    battle->submenu_open = true;
    battle->submenu_kind = BattleSubmenuKind::Equip;
    battle->submenu_labels.emplace_back("Test Sword x1");
    battle->submenu_entries.emplace_back(battle->submenu_labels.back());
    battle->submenu_ids.push_back(999u);
    battle->submenu_ap_costs.push_back(0u);
    battle->submenu_quantities.push_back(1u);
    battle->submenu_stack_ids.push_back(st_id);
    battle->submenu_cursor = 0u;
    StepBattleSubmenu(host, *battle, 0u, sdk::kInputConfirm);
    CHECK((!battle->submenu_open && party::StackCount(host.Inventory(), st_id) == 1));

    // Drive to Victory + sync back to PartyRoster.
    battle->roster.Find(battle->allies[0])->vitals = {.hp = 17, .ap = 5};
    for (auto aid : battle->allies) {
        battle->roster.Find(aid)->stats.power = 999;
        battle->roster.Find(aid)->stats.agility = 200;
    }
    for (auto eid : battle->enemies) {
        battle->roster.Find(eid)->vitals.hp = 1;
        battle->roster.Find(eid)->stats.power = 0;
    }
    for (u32 t = 0u; t < 1500u && battle->phase != BattlePhase::Victory; ++t) {
        mock.input.held_mask = mock.input.pressed_mask = (t % 2u == 0u) ? sdk::kInputConfirm : 0u;
        host.Tick(&mock.services, kStepDt30Hz);
    }
    mock.input.held_mask = mock.input.pressed_mask = 0u;
    REQUIRE(battle->phase == BattlePhase::Victory);
    const i64 exp_hp = battle->roster.Find(battle->allies[0])->vitals.hp;
    battle->roster.SyncBackToParty(roster);
    CHECK((roster.Find(roster.active_members[0])->vitals.hp == exp_hp &&
           roster.Find(roster.active_members[0])->vitals.ap == 5));

    const std::array<Enemy, 1> single{MakeEnemy(401u, "Goblin", 500, 1, 1, 1)};
    host.EnterBattle(42u, single, false);
    battle = std::get_if<BattleScene>(&host.ActiveScene());
    (void)battle->ring.HandleInput({.shoulder_right = true});
    for (u32 i = 0u; i < 4u; ++i) (void)battle->ring.HandleInput({.right = true});
    CHECK(battle->ring.HandleInput({.confirm = true}).choice.kind == ActionKind::Escape);
    host.ReturnToField();
    CHECK(host.ActiveSceneKind() == SceneKind::Field);
}

TEST_CASE("session: SceneFactory custom scenes, F5 mid-battle snapshot/RNG/resume, rollback, >1024 NPCs, latches, "
          "ReloadMods") {
    MockHost mock{};
    SceneHost host{};
    REQUIRE(host.Load(&mock.services, false));

    // PsxAngle12 + Title SaveToSlot rejection + Memory card flag sync.
    CHECK(PsxAngle12{512}.ToRadians() == doctest::Approx(std::numbers::pi_v<f64> * 0.25));
    CHECK((!host.SaveToSlot(1u) && host.SaveCount() == 0u));
    host.EnterField(kSafeArea, "area005", Vec3{4.0f, 0.0f, 6.0f});
    host.Flags().Set(25u);
    host.Inventory().currency = 4321;
    REQUIRE(host.SaveToSlot(1u));
    host.Flags().Clear(25u);
    host.Flags().Set(99u);
    host.Inventory().currency = 0;
    REQUIRE(host.LoadFromSlot(1u));
    CHECK((host.Inventory().currency == 4321 && host.Flags().Test(25u) && !host.Flags().Test(99u) &&
           host.ScenarioHost().TestFlag(25u) && !host.ScenarioHost().TestFlag(99u)));

    // Custom SceneFactory registration, stacking, serialize/deserialize, and (owner, generation) teardown.
    struct Counters {
        u32 enters{}, exits{}, ticks{}, renders{}, score{};
    };
    class ModScene final : public IScene {
        Str m_id;
        Counters* m_c;

    public:
        ModScene(StrView id, Counters* c) : m_id(id), m_c(c) {}
        StrView SceneId() const noexcept override { return m_id; }
        const char* ModeName(const SceneHost&) const noexcept override { return m_id.c_str(); }
        bool RendersLowerScene() const noexcept override { return true; }
        void OnEnter(SceneHost&) override { ++m_c->enters; }
        void OnSuspend(SceneHost&) override {}
        void OnResume(SceneHost&) override {}
        void OnExit(SceneHost&) override { ++m_c->exits; }
        void Tick(SceneHost&, const SceneTickInput&) override {
            ++m_c->ticks;
            m_c->score += 10u;
        }
        void Render(const SceneHost&, const sdk::HostServiceTable*, f64) const override { ++m_c->renders; }
        bool SerializeFrame(const SceneHost&, std::vector<byte>& out) const override {
            AppendLe(out, m_c->score);
            return true;
        }
        bool DeserializeFrame(SceneHost&, ByteSpan pl) override {
            ByteReader r(pl);
            auto s = r.Le<u32>();
            if (!s) return false;
            m_c->score = *s;
            return true;
        }
    };
    for (StrView sid : {kSceneIdTitle, kSceneIdField, kSceneIdBattle, kSceneIdCamp, kSceneIdMenu, kSceneIdShop,
                        kSceneIdInn, kSceneIdWorldMap, kSceneIdDevRoom, kSceneIdGameOver, kSceneIdBattleVictory})
        CHECK(host.Factory().Contains(sid));
    Counters c1{};
    Counters c2{};
    const PackId mod_a{"mymod.pack"};
    const PackId mod_b{"othermod.pack"};
    REQUIRE(host.Factory().Register("mymod.mini", mod_a, 1u,
                                    [&] { return std::make_unique<ModScene>("mymod.mini", &c1); }));
    CHECK_FALSE(host.Factory().Register("mymod.mini", mod_a, 1u,
                                        [&] { return std::make_unique<ModScene>("mymod.mini", &c1); }));
    REQUIRE(host.Factory().Register("mymod.over", mod_a, 2u,
                                    [&] { return std::make_unique<ModScene>("mymod.over", &c1); }));
    REQUIRE(host.Factory().Register("othermod.s", mod_b, 1u,
                                    [&] { return std::make_unique<ModScene>("othermod.s", &c1); }));
    REQUIRE(host.PushScene("mymod.mini"));
    host.Tick(&mock.services, kStepDt30Hz);
    host.RenderExtract(&mock.services, 1.0);
    CHECK((c1.enters == 1u && c1.ticks == 1u && c1.renders == 1u && c1.score == 10u && !host.SaveToSlot(1u)));
    std::vector<byte> mblob{};
    REQUIRE(host.Serialize(mblob) > 0u);
    SceneHost mr{};
    REQUIRE(mr.Load(&mock.services, false));
    REQUIRE(
        mr.Factory().Register("mymod.mini", mod_a, 1u, [&] { return std::make_unique<ModScene>("mymod.mini", &c2); }));
    REQUIRE((mr.Deserialize(mblob) && mr.ActiveSceneId() == "mymod.mini" && c2.score == 10u));
    REQUIRE((host.PopScene() && c1.exits == 1u && host.Factory().RemoveByOwner(mod_a, 1u) == 1u &&
             !host.Factory().Contains("mymod.mini") && host.Factory().Contains("mymod.over") &&
             host.Factory().Contains("othermod.s")));

    // Mid-battle F5 snapshot with >1024 NPCs, ailment turns, RNG streams, victory resume, and corrupt-frame rollback.
    host.Flags().Set(17u);
    host.EnterField(kSafeArea, "area005", Vec3{9.5f, 0.0f, 11.25f});
    auto* f = std::get_if<FieldScene>(&host.ActiveScene());
    f->controller.SetLeaderFacing(2u);
    for (u32 i = 0u; i < 1100u; ++i)
        f->npc_states.push_back({.placement_id = 1000u + i,
                                 .prev_position = {static_cast<f32>(i) * 0.25f, 2.0f},
                                 .position = {static_cast<f32>(i) * 0.25f, 2.0f}});
    Enemy boss = MakeEnemy(501u, "Goo King", 120, 27, 15, 19);
    boss.xp = 650;
    boss.money = 320;
    boss.sprite_id = 88u;
    host.EnterBattle(12u, std::array{boss}, false);
    CHECK_FALSE(host.SaveToSlot(1u));
    for (u32 i = 0u; i < 7u; ++i) {
        (void)host.Rng().NextU32();
        (void)host.BattleRng().NextU32();
    }
    auto* b = std::get_if<BattleScene>(&host.ActiveScene());
    auto* ea = b->roster.Find(b->enemies[0]);
    auto* aa = b->roster.Find(b->allies[0]);
    ea->vitals.hp = 1;
    ea->ailments.mask = 0x15u;
    ea->ailments.turns[0] = 4u;
    ea->ailments.turns[15] = 3u;
    aa->stats.power = 500;
    aa->stats.agility = 200;
    aa->ailments.mask = 0x2Au;
    aa->ailments.turns[1] = 5u;

    SceneHost ra{};
    SceneHost rb{};
    REQUIRE((ra.Load(&mock.services, false) && rb.Load(&mock.services, false)));
    const auto t0 = std::chrono::steady_clock::now();
    std::vector<byte> blob{};
    REQUIRE(host.Serialize(blob) > 0u);
    REQUIRE(ra.Deserialize(blob));
    CHECK(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count() <
          50'000);
    REQUIRE(rb.Deserialize(blob));
    const auto* rba = std::get_if<BattleScene>(&ra.ActiveScene());
    CHECK((ra.ScenarioHost().TestFlag(17u) && rba->enemy_defs[0].xp == 650 && rba->enemy_defs[0].sprite_id == 88u &&
           rba->roster.Find(rba->enemies[0])->ailments.turns == ea->ailments.turns &&
           rba->roster.Find(rba->allies[0])->ailments.turns == aa->ailments.turns));
    for (u32 i = 0u; i < 8u; ++i)
        CHECK((ra.Rng().NextU32() == host.Rng().NextU32() && ra.BattleRng().NextU32() == host.BattleRng().NextU32()));

    // Victory & resume suspended FieldScene with 1100 NPCs intact.
    auto* rbl = std::get_if<BattleScene>(&rb.ActiveScene());
    rbl->roster.Find(rbl->allies[0])->ailments = {};
    rbl->roster.Find(rbl->allies[0])->stats.power = 500;
    rbl->roster.Find(rbl->allies[0])->stats.agility = 200;
    const i64 z0 = rb.Inventory().currency;
    for (u32 t = 0u; t < 400u && rbl->phase != BattlePhase::Victory; ++t) {
        mock.input.held_mask = mock.input.pressed_mask = (t % 2u == 0u) ? sdk::kInputConfirm : 0u;
        rb.Tick(&mock.services, kStepDt30Hz);
    }
    for (u32 t = 0u; t < 20u && rb.ActiveSceneKind() == SceneKind::Battle; ++t) {
        mock.input.held_mask = mock.input.pressed_mask = (t % 2u == 0u) ? sdk::kInputConfirm : 0u;
        rb.Tick(&mock.services, kStepDt30Hz);
    }
    mock.input = {};
    CHECK((rb.ActiveSceneKind() == SceneKind::Field && rb.Inventory().currency == z0 + 320 &&
           std::get<FieldScene>(rb.ActiveScene()).npc_states.size() >= 1100u));

    // Corrupt frame payload with valid outer checksum rolls back transactionally.
    std::vector<byte> bad_f = blob;
    const u32 bsz = *ReadLe<u32>(ByteSpan{bad_f}, 8u);
    for (usize i = 20u; i + kSceneIdBattle.size() + 5u <= bad_f.size(); ++i)
        if (std::memcmp(bad_f.data() + i, kSceneIdBattle.data(), kSceneIdBattle.size()) == 0) {
            bad_f[i + kSceneIdBattle.size() + 4u] = byte{0xFEu};
            break;
        }
    REQUIRE(WriteLe<u64>(std::span<byte>{bad_f}, 12u, Fnv1a64(ByteSpan{bad_f.data() + 20u, bsz})));
    SceneHost live{};
    REQUIRE(live.Load(&mock.services, false));
    live.EnterField(kSafeArea, "area005", Vec3{19.0f, 0.0f, 23.0f});
    live.Flags().Set(42u);
    const u32 lseed = live.Rng().RawSeed();
    CHECK((!live.Deserialize(bad_f) && live.ActiveSceneKind() == SceneKind::Field && live.Flags().Test(42u) &&
           live.Rng().RawSeed() == lseed &&
           std::get<FieldScene>(live.ActiveScene()).controller.Leader().position.x == doctest::Approx(19.0f)));

    // Pending edge latch survives 60Hz mid-accumulator snapshot.
    SceneHost lo{};
    SceneHost lr{};
    REQUIRE((lo.Load(&mock.services, false) && lr.Load(&mock.services, false)));
    lo.EnterField(kSafeArea, "area005", Vec3{5.0f, 0.0f, 5.0f});
    mock.input.held_mask = mock.input.pressed_mask = sdk::kInputMenu;
    lo.Tick(&mock.services, 1.0 / 60.0);
    CHECK(lo.ActiveSceneKind() == SceneKind::Field);
    std::vector<byte> lblob{};
    REQUIRE((lo.Serialize(lblob) > 0u && lr.Deserialize(lblob)));
    mock.input = {};
    lo.Tick(&mock.services, 1.0 / 60.0);
    lr.Tick(&mock.services, 1.0 / 60.0);
    CHECK((lo.ActiveSceneKind() == SceneKind::Menu && lr.ActiveSceneKind() == SceneKind::Menu));

    // ReloadMods live hydration + atomic rollback on broken control.luau.
    struct VfsMock : MockHost {
        sdk::VFSServiceTable vfs{};
        ankerl::unordered_dense::map<Str, Str> files{};
        VfsMock() {
            vfs.abi_version = sdk::kContractABIVersion;
            vfs.struct_size = sizeof(vfs);
            vfs.stat_file = [](void* h, const char* p, sdk::FileStat* out) -> bool {
                const auto& m = static_cast<VfsMock*>(h)->files;
                const auto it = m.find(Str{p});
                *out = it == m.end() ? sdk::FileStat{}
                                     : sdk::FileStat{.size = it->second.size(), .is_directory = false, .exists = true};
                return true;
            };
            vfs.read_file = [](void* h, const char* p, u8* buf, usize cap, usize* n) -> bool {
                const auto& m = static_cast<VfsMock*>(h)->files;
                const auto it = m.find(Str{p});
                if (it == m.end()) return false;
                const usize k = std::min(cap, it->second.size());
                if (k > 0u) std::copy_n(it->second.data(), k, reinterpret_cast<char*>(buf));
                if (n) *n = k;
                return true;
            };
            services.capability_flags |= sdk::kServiceCapVFS;
            services.vfs = &vfs;
        }
    };
    VfsMock vm{};
    vm.files["mods/pack_a/pack.toml"] = "[pack]\nid = \"pack_a\"\nversion = \"1.0.0\"\n";
    vm.files["mods/pack_a/scripts/data.luau"] = R"(
assert(data.patch("dragon_gene","flame",{ap_cost=9}))
assert(data.patch("master","bunyan",{pwr_mod=7}))
assert(data.patch("boss","boss001",{display_name="Modded Gary & Mogu"}))
assert(data.patch("spell","magic001",{total_ticks=42}))
)";
    vm.files["mods/pack_a/scripts/control.luau"] = R"(saves.set("status","ok"))";
    SceneHost mh{};
    REQUIRE(mh.Load(&vm.services, false));
    const Str mod_a_p{"mods/pack_a"};
    const sdk::StrView mv[1]{{mod_a_p.data(), mod_a_p.size()}};
    REQUIRE(mh.ReloadMods(&vm.services, mv, 1u));
    CHECK((mh.Dragons().Gene(party::GeneId::Flame).ap_cost == 9u &&
           mh.Masters().Get(party::MasterId::Bunyan).deltas.power == 7 &&
           mh.Bosses().Find(1u)->display_name == "Modded Gary & Mogu" && mh.Spells().Find(1u)->total_ticks == 42u));
    vm.files["mods/pack_a/scripts/data.luau"] = R"(assert(data.patch("dragon_gene","flame",{ap_cost=99})))";
    vm.files["mods/pack_a/scripts/control.luau"] = R"(error("forced control failure"))";
    CHECK((!mh.ReloadMods(&vm.services, mv, 1u) && mh.Dragons().Gene(party::GeneId::Flame).ap_cost == 9u &&
           mh.Bosses().Find(1u)->display_name == "Modded Gary & Mogu"));
}

TEST_CASE("session: deterministic oracle checkpoint hashes, ModernXoshiro handover, and atomic rollback") {
    // 1. Two clean-base Vanilla sessions with identical Act 1 inputs emit identical oracle checkpoint JSON.
    auto run_act1_session = [](MockHost& mock, Session& sess) -> Str {
        REQUIRE(sess.Load(&mock.services, false));
        (void)ExecCmd(sess, "vanilla on");
        sess.Tick(&mock.services, kStepDt30Hz);
        Pulse(sess, mock, sdk::kInputMenu);
        Pulse(sess, mock, sdk::kInputMenu);
        for (u32 i = 0u; i < 24u; ++i) sess.Tick(&mock.services, kStepDt30Hz);
        Pulse(sess, mock, sdk::kInputConfirm);
        Pulse(sess, mock, sdk::kInputMenu);
        Pulse(sess, mock, sdk::kInputMenu);
        mock.input.held_mask = sdk::kInputRight;
        mock.input.move_x = 1.0f;
        for (u32 i = 0u; i < 12u; ++i) sess.Tick(&mock.services, kStepDt30Hz);
        mock.input = {};
        return QueryJson(sess, "oracle");
    };

    MockHost mock_a{};
    MockHost mock_b{};
    Session sess_a{};
    Session sess_b{};
    const Str oracle_a = run_act1_session(mock_a, sess_a);
    const Str oracle_b = run_act1_session(mock_b, sess_b);
    CHECK(oracle_a == oracle_b);
    CHECK(oracle_a.find(R"("state_crc":)") != Str::npos);
    CHECK(oracle_a.find(R"("rng_xoshiro_crc":)") != Str::npos);
    CHECK(oracle_a.find(R"("battle_rng_crc":)") != Str::npos);
    CHECK(oracle_a.find(R"("pcm_crc":)") != Str::npos);
    CHECK(oracle_a.find(R"("pcm_samples":)") != Str::npos);
    CHECK(oracle_a.find(R"("card_crc":)") != Str::npos);
    CHECK(oracle_a.find(R"("open_domains":["ps1_ram","ps1_scratchpad","ps1_vram16","ps1_spu_ram"])") != Str::npos);

    // 2. GameRand in ModernXoshiro mode advances past a nonzero prefix, survives Serialize/Deserialize,
    //    and produces identical next draws.
    MockHost mock{};
    SceneHost src{};
    REQUIRE(src.Load(&mock.services, false));
    src.EnterField(kSafeArea, "area005", Vec3{6.0f, 0.0f, 8.0f});
    src.Rng().SetPolicy(bof3::core::RngPolicy::ModernXoshiro);
    src.Rng().Reseed(0x12345678u);
    for (u32 i = 0u; i < 19u; ++i) {
        (void)src.Rng().NextU32();
    }
    const bof3::core::GameRandSnapshot expected_rng_snap = src.Rng().SaveState();
    std::vector<byte> xoshiro_blob{};
    REQUIRE(src.Serialize(xoshiro_blob) > 0u);

    SceneHost dst{};
    REQUIRE(dst.Load(&mock.services, false));
    REQUIRE(dst.Deserialize(xoshiro_blob));
    CHECK(dst.Rng().SaveState() == expected_rng_snap);
    for (u32 i = 0u; i < 16u; ++i) {
        CHECK(dst.Rng().NextU32() == src.Rng().NextU32());
    }

    // 3. Corrupt/failing Deserialize leaves live SceneHost state completely untouched.
    SceneHost live{};
    REQUIRE(live.Load(&mock.services, false));
    live.EnterField(kSafeArea, "area005", Vec3{11.5f, 0.0f, 13.25f});
    live.Flags().Set(31u);
    live.Inventory().currency = 7777;
    live.Rng().SetPolicy(bof3::core::RngPolicy::ModernXoshiro);
    live.Rng().Reseed(0xABCDEF01u);
    for (u32 i = 0u; i < 5u; ++i) (void)live.Rng().NextU32();

    const bof3::core::GameRandSnapshot live_rng_before = live.Rng().SaveState();
    std::array<char, kReplyBuf> before_buf{};
    usize before_sz = 0u;
    REQUIRE(live.QueryDomainJson("oracle", before_buf.data(), before_buf.size(), &before_sz));
    const Str live_oracle_before{before_buf.data(), std::min(before_sz, before_buf.size() - 1u)};

    // Corrupt a valid OBSH blob's payload (truncated/garbage and flipped body byte).
    std::vector<byte> corrupt_blob = xoshiro_blob;
    corrupt_blob.back() ^= byte{0x5Au};
    CHECK_FALSE(live.Deserialize(corrupt_blob));

    // Also verify a custom scene that fails mid-DeserializeFrame rolls back atomically.
    class FailingScene final : public IScene {
    public:
        StrView SceneId() const noexcept override { return "test.fail_scene"; }
        const char* ModeName(const SceneHost&) const noexcept override { return "FailScene"; }
        void OnEnter(SceneHost&) override {}
        void OnSuspend(SceneHost&) override {}
        void OnResume(SceneHost&) override {}
        void OnExit(SceneHost&) override {}
        void Tick(SceneHost&, const SceneTickInput&) override {}
        void Render(const SceneHost&, const sdk::HostServiceTable*, f64) const override {}
        bool SerializeFrame(const SceneHost&, std::vector<byte>& out) const override {
            out.push_back(byte{1u});
            return true;
        }
        bool DeserializeFrame(SceneHost&, ByteSpan) override { return false; }
    };
    const PackId fail_owner{"test.fail.pack"};
    REQUIRE(src.Factory().Register("test.fail_scene", fail_owner, 1u, [] { return std::make_unique<FailingScene>(); }));
    REQUIRE(
        live.Factory().Register("test.fail_scene", fail_owner, 1u, [] { return std::make_unique<FailingScene>(); }));
    REQUIRE(src.PushScene("test.fail_scene"));
    std::vector<byte> fail_frame_blob{};
    REQUIRE(src.Serialize(fail_frame_blob) > 0u);
    CHECK_FALSE(live.Deserialize(fail_frame_blob));

    std::array<char, kReplyBuf> after_buf{};
    usize after_sz = 0u;
    REQUIRE(live.QueryDomainJson("oracle", after_buf.data(), after_buf.size(), &after_sz));
    const Str live_oracle_after{after_buf.data(), std::min(after_sz, after_buf.size() - 1u)};
    CHECK(live_oracle_after == live_oracle_before);
    CHECK((live.ActiveSceneKind() == SceneKind::Field && live.Flags().Test(31u) && live.Inventory().currency == 7777 &&
           live.Rng().SaveState() == live_rng_before));
}

TEST_CASE("session: Act 1 canonical progression determinism without synthetic warps") {
    struct Act1Outcome {
        u64 flags_crc = 0u;
        i64 hp = 0;
        i64 ap = 0;
        i64 xp = 0;
        i64 currency = 0;
        bof3::core::GameRandSnapshot rng{};
        sim::RngSnapshot battle_rng{};
        Str oracle{};
    };

    constexpr u16 kAct1WorldAreaId = 16u;
    constexpr u16 kCedarWoodsAreaId = 1u;
    WorldMapContent wm_content{};
    {
        WorldMapContent::Region reg{};
        reg.area = kAct1WorldAreaId;
        reg.title = 0u;
        reg.landmarks.reserve(2u);
        reg.landmarks.push_back(
            {.area = kDaunaMineAreaId, .caption = {}, .guide = {}, .spot = 0u, .position = {8.0f, 8.0f}});
        reg.landmarks.push_back(
            {.area = kCedarWoodsAreaId, .caption = {}, .guide = {}, .spot = 1u, .position = {8.2f, 8.0f}});
        wm_content.regions.push_back(std::move(reg));
    }

    auto pulse_host = [](SceneHost& h, MockHost& m, u32 btn) {
        m.input.held_mask = m.input.pressed_mask = btn;
        h.Tick(&m.services, kStepDt30Hz);
        m.input.held_mask = m.input.pressed_mask = 0u;
        h.Tick(&m.services, kStepDt30Hz);
    };

    auto run_act1 = [&]() -> Act1Outcome {
        MockHost mock{};
        SceneHost host{};
        REQUIRE(host.Load(&mock.services, false));

        // Title -> New Game -> Dauna Mine (SCENA00 / area024) using canonical inputs only.
        host.Tick(&mock.services, kStepDt30Hz);
        pulse_host(host, mock, sdk::kInputMenu);
        pulse_host(host, mock, sdk::kInputMenu);
        for (u32 i = 0u; i < 24u; ++i) host.Tick(&mock.services, kStepDt30Hz);
        pulse_host(host, mock, sdk::kInputConfirm);
        pulse_host(host, mock, sdk::kInputMenu);
        pulse_host(host, mock, sdk::kInputMenu);
        REQUIRE(host.ActiveSceneKind() == SceneKind::Field);
        const auto* dauna = std::get_if<FieldScene>(&host.ActiveScene());
        REQUIRE((dauna != nullptr && dauna->area_id == kDaunaMineAreaId));
        const Vec3 start_pos = dauna->controller.Leader().position;

        // Field movement in Dauna Mine.
        mock.input.held_mask = sdk::kInputRight;
        mock.input.move_x = 1.0f;
        for (u32 i = 0u; i < 20u; ++i) host.Tick(&mock.services, kStepDt30Hz);
        mock.input.held_mask = sdk::kInputDown;
        mock.input.move_x = 0.0f;
        mock.input.move_y = 1.0f;
        for (u32 i = 0u; i < 10u; ++i) host.Tick(&mock.services, kStepDt30Hz);
        mock.input = {};
        REQUIRE(host.ActiveSceneKind() == SceneKind::Field);
        CHECK(std::get<FieldScene>(host.ActiveScene()).controller.Leader().position != start_pos);

        // Battle -> Victory/rewards -> return to Field.
        Enemy mine_foe = MakeEnemy(101u, "Eye Goo", 1, 2, 0, 1);
        mine_foe.xp = 45;
        mine_foe.money = 30;
        const i64 zenny_before = host.Inventory().currency;
        const auto& active_ids = host.Roster().active_members;
        REQUIRE(!active_ids.empty());
        const i64 xp_before = host.Roster().Find(active_ids[0])->progression.total_exp;

        host.EnterBattle(1u, std::array{mine_foe}, false);
        auto* battle = std::get_if<BattleScene>(&host.ActiveScene());
        REQUIRE(battle != nullptr);
        battle->roster.Find(battle->allies[0])->stats.power = 200;
        battle->roster.Find(battle->allies[0])->stats.agility = 100;
        for (u32 t = 0u; t < 400u && battle->phase != BattlePhase::Victory; ++t) {
            mock.input.held_mask = mock.input.pressed_mask = (t % 2u == 0u) ? sdk::kInputConfirm : 0u;
            host.Tick(&mock.services, kStepDt30Hz);
        }
        REQUIRE(battle->phase == BattlePhase::Victory);
        for (u32 t = 0u; t < 24u && host.ActiveSceneKind() == SceneKind::Battle; ++t) {
            mock.input.held_mask = mock.input.pressed_mask = (t % 2u == 0u) ? sdk::kInputConfirm : 0u;
            host.Tick(&mock.services, kStepDt30Hz);
        }
        mock.input = {};
        REQUIRE(host.ActiveSceneKind() == SceneKind::Field);
        CHECK(host.Inventory().currency == zenny_before + 30);
        CHECK(host.Roster().Find(active_ids[0])->progression.total_exp >= xp_before);

        // World Map -> Cedar Woods traversal.
        REQUIRE(host.EnterWorldMap(kAct1WorldAreaId, nullptr, &wm_content, kDaunaMineAreaId));
        REQUIRE(host.ActiveSceneKind() == SceneKind::WorldMap);
        for (u32 i = 0u; i < 6u; ++i) {
            mock.input.held_mask = sdk::kInputRight;
            mock.input.move_x = 1.0f;
            host.Tick(&mock.services, kStepDt30Hz);
        }
        mock.input = {};
        pulse_host(host, mock, sdk::kInputConfirm);
        for (u32 i = 0u; i < 10u; ++i) host.Tick(&mock.services, kStepDt30Hz);

        const auto* hero = host.Roster().Find(active_ids[0]);
        REQUIRE(hero != nullptr);
        std::array<char, kReplyBuf> obuf{};
        usize osz = 0u;
        REQUIRE(host.QueryDomainJson("oracle", obuf.data(), obuf.size(), &osz));
        return Act1Outcome{
            .flags_crc = Fnv1a64(std::as_bytes(std::span<const u64>{host.Flags().Words()})),
            .hp = hero->vitals.hp,
            .ap = hero->vitals.ap,
            .xp = hero->progression.total_exp,
            .currency = host.Inventory().currency,
            .rng = host.Rng().SaveState(),
            .battle_rng = host.BattleRng().SaveState(),
            .oracle = Str{obuf.data(), std::min(osz, obuf.size() - 1u)},
        };
    };

    const Act1Outcome run_a = run_act1();
    const Act1Outcome run_b = run_act1();
    CHECK(run_a.flags_crc == run_b.flags_crc);
    CHECK((run_a.hp == run_b.hp && run_a.ap == run_b.ap && run_a.xp == run_b.xp && run_a.currency == run_b.currency));
    CHECK((run_a.rng == run_b.rng && run_a.battle_rng == run_b.battle_rng));
    CHECK(run_a.oracle == run_b.oracle);
}

TEST_CASE("SceneHost dev spell_sandbox launches authentic battle cast for Kyrie Thunder Strike and Thunder Clap") {
    SceneHost host{};
    MockHost mock{};
    REQUIRE(host.Load(&mock.services, false));

    std::array<char, kReplyBuf> reply{};
    usize reply_len = 0u;
    CHECK(host.ExecDevCommand("spell_sandbox", reply.data(), reply.size(), &reply_len));
    CHECK(StrView{reply.data(), reply_len}.starts_with("refused:"));

    for (const u32 spell_id : std::array<u32, 3>{4u, 105u, 143u}) {
        const Str cmd = std::format("spell_sandbox {} 36", spell_id);
        REQUIRE(host.ExecDevCommand(cmd, reply.data(), reply.size(), &reply_len));
        CHECK(StrView{reply.data(), reply_len}.starts_with("ok: spell_sandbox"));
        REQUIRE(host.ActiveSceneKind() == SceneKind::Battle);
        auto* battle = std::get_if<BattleScene>(&host.ActiveScene());
        REQUIRE(battle != nullptr);
        CHECK(battle->encounter_id == 36u);
        CHECK(battle->phase == BattlePhase::Execute);
        for (u32 tick = 0u; tick < 90u; ++tick) {
            host.Tick(&mock.services, kStepDt30Hz);
        }
        CHECK(host.ActiveSceneKind() == SceneKind::Battle);
    }

    host.Unload(&mock.services, false);
}

} // namespace
