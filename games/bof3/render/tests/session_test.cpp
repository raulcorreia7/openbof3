#include <bof3/render/scene/host_internal.hpp>
#include <bof3/render/scene/session.hpp>
#include <bof3/systems/save/memory_card.hpp>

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
constexpr u32 kTitleWarmupFrames = 4u;
constexpr u32 kSteadyStateFrames = 120u;
constexpr usize kReplyBufSize = 1024u;
constexpr u16 kSafeFieldAreaId = 5u;

struct MockHost {
    sdk::GameInput input{};
    sdk::RenderServiceTable render{};
    sdk::HostServiceTable services{};
    u64 hud_calls = 0u;
    u64 draw_2d_calls = 0u;
    u64 draw_mesh_calls = 0u;
    u64 draw_sprite_calls = 0u;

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

void PulseButton(Session& session, MockHost& mock, u32 button) {
    mock.input.held_mask = button;
    mock.input.pressed_mask = button;
    session.Tick(&mock.services, kStepDt30Hz);
    mock.input.held_mask = 0u;
    mock.input.pressed_mask = 0u;
    session.Tick(&mock.services, kStepDt30Hz);
}

Str ExecCmd(Session& session, StrView cmd) {
    std::array<char, kReplyBufSize> buf{};
    usize out_size = 0u;
    const bool ok = session.ExecDevCommand(cmd, buf.data(), buf.size(), &out_size);
    REQUIRE_MESSAGE(ok, Str{cmd});
    return Str{buf.data(), std::min(out_size, buf.size() - 1u)};
}

Str QueryJson(const Session& session, StrView domain) {
    std::array<char, kReplyBufSize> buf{};
    usize out_size = 0u;
    REQUIRE(session.QueryDomainJSON(domain, buf.data(), buf.size(), &out_size));
    return Str{buf.data(), std::min(out_size, buf.size() - 1u)};
}

Enemy MakeEnemy(u32 id, StrView name, i32 hp, i32 pwr = 10, i32 def = 4, i32 agl = 8) {
    Enemy foe{};
    foe.id = id;
    foe.name = Str{name};
    foe.hp = hp;
    foe.pwr = pwr;
    foe.def = def;
    foe.agl = agl;
    return foe;
}

party::Character MakeAlly(u32 char_id, StrView name, i64 hp, i64 ap, i64 pwr, i64 agl) {
    party::Character ch{};
    ch.identity.character_id = char_id;
    const usize name_len = std::min(name.size(), ch.identity.name.size() - 1u);
    std::memcpy(ch.identity.name.data(), name.data(), name_len);
    ch.identity.name[name_len] = '\0';
    ch.base.level = 10;
    ch.base.max_hp = hp;
    ch.base.max_ap = ap;
    ch.base.power = pwr;
    ch.base.defense = 10;
    ch.base.agility = agl;
    ch.base.intelligence = 12;
    ch.vitals.hp = hp;
    ch.vitals.ap = ap;
    ch.dirty_stats = true;
    return ch;
}

void RunZeroAllocWindow(Session& session, MockHost& mock, const char* label) {
    for (u32 i = 0u; i < kTitleWarmupFrames; ++i) {
        session.Tick(&mock.services, kStepDt30Hz);
        session.RenderExtract(&mock.services, 1.0);
    }
    fixtures::AllocationCounter counter;
    for (u32 i = 0u; i < kSteadyStateFrames; ++i) {
        session.Tick(&mock.services, kStepDt30Hz);
        session.RenderExtract(&mock.services, 1.0);
    }
    const u64 allocs = counter.Finish();
    REQUIRE_MESSAGE(allocs == 0u, label);
}

void DriveTitleToDaunaMine(Session& session, MockHost& mock) {
    // Mural -> WaitStart -> FadeOut -> StartMenu -> NameEntry -> Config -> Field (area024).
    session.Tick(&mock.services, kStepDt30Hz);
    PulseButton(session, mock, sdk::kInputMenu);
    PulseButton(session, mock, sdk::kInputMenu);
    for (u32 i = 0u; i < 24u; ++i) {
        session.Tick(&mock.services, kStepDt30Hz);
    }
    PulseButton(session, mock, sdk::kInputConfirm);
    PulseButton(session, mock, sdk::kInputMenu);
    PulseButton(session, mock, sdk::kInputMenu);
}

TEST_CASE("session: boot title sequence navigates into Dauna Mine field") {
    MockHost mock{};
    Session session{};
    REQUIRE(session.Load(&mock.services, false));
    CHECK(StrView{session.ActiveModeName()} == "Title");
    CHECK(session.TickCount() == 0u);

    DriveTitleToDaunaMine(session, mock);
    CHECK(StrView{session.ActiveModeName()} == "Field");
    CHECK(session.TickCount() > 0u);

    const Str field_json = QueryJson(session, "field");
    CHECK(field_json.find(R"("area_id":24)") != Str::npos);
    CHECK(field_json.find(R"("area":"area024")") != Str::npos);

    session.Quiesce(&mock.services, false);
    session.Unload(&mock.services, false);
}

TEST_CASE("session: field movement, area warp transition, and camp menu open/close") {
    MockHost mock{};
    Session session{};
    REQUIRE(session.Load(&mock.services, false));

    const Str warp_reply = ExecCmd(session, "warp 5");
    CHECK(warp_reply.find("area005") != Str::npos);
    CHECK(StrView{session.ActiveModeName()} == "Field");

    // Walk on the real multi-chamber Dev Room FieldMap so movement advances coordinates.
    CHECK(ExecCmd(session, "dev_room").find("ok:") != Str::npos);
    const Str before = QueryJson(session, "field");
    mock.input.held_mask = sdk::kInputRight;
    mock.input.move_x = 1.0f;
    for (u32 i = 0u; i < 20u; ++i) {
        session.Tick(&mock.services, kStepDt30Hz);
    }
    mock.input.held_mask = 0u;
    mock.input.move_x = 0.0f;
    const Str after = QueryJson(session, "field");
    CHECK(after != before);
    CHECK(ExecCmd(session, "exit_dev_room").find("ok:") != Str::npos);

    CHECK(ExecCmd(session, "warp 24").find("area024") != Str::npos);
    CHECK(QueryJson(session, "field").find(R"("area_id":24)") != Str::npos);

    CHECK(ExecCmd(session, "open_menu").find("Menu") != Str::npos);
    CHECK(StrView{session.ActiveModeName()} == "Menu");

    PulseButton(session, mock, sdk::kInputCancel);
    CHECK(StrView{session.ActiveModeName()} == "Field");
}

TEST_CASE("session: battle command execution, victory, escape, and unbounded BattleRoster sync") {
    MockHost mock{};
    SceneHost host{};
    REQUIRE(host.Load(&mock.services, false));

    // Grow beyond retail 3-ally party cap (5 active heroes) and spawn 8 foes (> 6 retail cap).
    auto& roster = host.Roster();
    for (u32 i = 0u; roster.ActiveCount() < 5u; ++i) {
        const CharacterId extra = roster.CreateCharacter(MakeAlly(20u + i, "Ally", 200, 40, 40, 14));
        REQUIRE(roster.AddMember(extra, true));
    }
    roster.ResolveAllDirtyStats();
    REQUIRE(roster.ActiveCount() >= 5u);

    std::vector<Enemy> horde{};
    horde.reserve(8u);
    for (u32 i = 0u; i < 8u; ++i) {
        horde.push_back(MakeEnemy(300u + i, "Slime", 1, 2, 0, 1));
    }
    host.EnterBattle(99u, horde, false);
    auto* battle = std::get_if<BattleScene>(&host.ActiveScene());
    REQUIRE(battle != nullptr);
    CHECK(battle->allies.size() == roster.ActiveCount());
    CHECK(battle->enemies.size() == 8u);
    CHECK(battle->roster.Size() == roster.ActiveCount() + 8u);

    // Mutate ally vitals in BattleRoster, run Attack commands until Victory, and verify sync back.
    auto* lead_actor = battle->roster.Find(battle->allies[0]);
    REQUIRE(lead_actor != nullptr);
    lead_actor->vitals.hp = 17;
    lead_actor->vitals.ap = 5;
    for (const BattlerId aid : battle->allies) {
        if (auto* ally = battle->roster.Find(aid)) {
            ally->stats.power = 999;
            ally->stats.agility = 200;
        }
    }
    for (const BattlerId eid : battle->enemies) {
        if (auto* foe = battle->roster.Find(eid)) {
            foe->vitals.hp = 1;
            foe->stats.power = 0;
            foe->stats.agility = 1;
        }
    }

    for (u32 t = 0u; t < 1500u; ++t) {
        if (battle->phase == BattlePhase::Victory) break;
        const u32 mask = (t % 2u == 0u) ? sdk::kInputConfirm : 0u;
        mock.input.held_mask = mask;
        mock.input.pressed_mask = mask;
        host.Tick(&mock.services, kStepDt30Hz);
    }
    mock.input.held_mask = 0u;
    mock.input.pressed_mask = 0u;
    CHECK(battle->phase == BattlePhase::Victory);

    const auto* final_lead = battle->roster.Find(battle->allies[0]);
    REQUIRE(final_lead != nullptr);
    const i64 expected_hp = final_lead->vitals.hp;
    battle->roster.SyncBackToParty(roster);
    const auto* lead_ch = roster.Find(roster.active_members[0]);
    REQUIRE(lead_ch != nullptr);
    CHECK(lead_ch->vitals.hp == expected_hp);
    CHECK(lead_ch->vitals.hp > 0);
    CHECK(lead_ch->vitals.ap == 5);

    // Verify non-scripted escape command selection on CommandRing and sync back to PartyRoster.
    const std::array<Enemy, 1> single{MakeEnemy(401u, "Goblin", 500, 1, 1, 1)};
    host.EnterBattle(42u, single, false);
    battle = std::get_if<BattleScene>(&host.ActiveScene());
    REQUIRE(battle != nullptr);
    if (auto* ally0 = battle->roster.Find(battle->allies[0])) ally0->vitals.hp = 23;
    (void)battle->ring.HandleInput(battle::RingInput{.shoulder_right = true});
    for (u32 i = 0u; i < 4u; ++i) {
        (void)battle->ring.HandleInput(battle::RingInput{.right = true});
    }
    const auto esc = battle->ring.HandleInput(battle::RingInput{.confirm = true});
    CHECK(esc.committed);
    CHECK(esc.choice.kind == ActionKind::Escape);
    battle->roster.SyncBackToParty(roster);
    CHECK(roster.Find(roster.active_members[0])->vitals.hp == 23);
    host.ReturnToField();
    CHECK(host.ActiveSceneKind() == SceneKind::Field);
}

TEST_CASE("session: dev room gating refuses blocked areas and allows safe entry/exit") {
    MockHost mock{};
    SceneHost host{};
    REQUIRE(host.Load(&mock.services, false));

    // Title screen refusal.
    CHECK(host.CanEnterDevRoom() == DevRoomEntryVerdict::BlockedNotInGameplay);
    CHECK(host.TryEnterDevRoom() == DevRoomEntryVerdict::BlockedNotInGameplay);

    // Dauna Mine opening step refusal.
    host.EnterField(kDaunaMineAreaId, "area024", Vec3{4.0f, 0.0f, 4.0f});
    CHECK(host.CanEnterDevRoom() == DevRoomEntryVerdict::BlockedStoryLockArea);
    CHECK(host.TryEnterDevRoom() == DevRoomEntryVerdict::BlockedStoryLockArea);

    // Safe area allows entry, blocks re-entry, and restores location on exit.
    host.EnterField(kSafeFieldAreaId, "area005", Vec3{7.0f, 0.0f, 9.0f});
    if (auto* f = std::get_if<FieldScene>(&host.ActiveScene())) f->controller.SetLeaderFacing(3u);
    CHECK(host.CanEnterDevRoom() == DevRoomEntryVerdict::Allowed);
    REQUIRE(host.TryEnterDevRoom() == DevRoomEntryVerdict::Allowed);
    CHECK(host.CurrentScenePhase() == ScenePhase::DevRoom);
    CHECK(host.CanEnterDevRoom() == DevRoomEntryVerdict::BlockedAlreadyInside);

    host.ExitDevRoom();
    const auto* returned = std::get_if<FieldScene>(&host.ActiveScene());
    REQUIRE(returned != nullptr);
    CHECK(returned->area_id == kSafeFieldAreaId);
    CHECK(returned->controller.Leader().facing == 3u);

    // Dev command surface round-trip.
    std::array<char, kReplyBufSize> reply{};
    usize out_size = 0u;
    REQUIRE(host.ExecDevCommand("dev_room", reply.data(), reply.size(), &out_size));
    CHECK(StrView{reply.data(), out_size}.find("ok: entered dev_room") != StrView::npos);
    REQUIRE(host.ExecDevCommand("exit_dev_room", reply.data(), reply.size(), &out_size));
    CHECK(StrView{reply.data(), out_size}.find("ok: exited dev_room") != StrView::npos);
}

TEST_CASE("session: save/load slot and mid-battle Serialize/Deserialize hot-reload round-trips") {
    MockHost mock{};
    SceneHost host{};
    REQUIRE(host.Load(&mock.services, false));
    host.Flags().Set(42u);
    host.Inventory().currency = 777;
    host.EnterField(kSafeFieldAreaId, "area005", Vec3{8.0f, 0.0f, 6.0f});
    REQUIRE(host.SaveToSlot(1u));

    host.Inventory().currency = 111;
    host.Flags().Clear(42u);
    REQUIRE(host.LoadFromSlot(1u));
    CHECK(host.Inventory().currency == 777);
    CHECK(host.Flags().Test(42u));

    // Mid-battle Session::Serialize / Deserialize round-trip (< 50 ms).
    const std::array<Enemy, 2> foes{MakeEnemy(101u, "Gary", 90, 14, 8, 12), MakeEnemy(102u, "Mogu", 75, 12, 6, 10)};
    host.EnterBattle(1u, foes, true);
    auto* battle = std::get_if<BattleScene>(&host.ActiveScene());
    REQUIRE(battle != nullptr);
    battle->roster.Find(battle->enemies[0])->vitals.hp = 37;
    battle->roster.Find(battle->enemies[1])->vitals.hp = 52;
    const CharacterId ryu_id = host.Roster().active_members[0];
    host.Roster().Find(ryu_id)->vitals.hp = 28;
    host.Roster().Find(ryu_id)->vitals.ap = 6;
    battle->roster.Find(battle->allies[0])->vitals.hp = 28;
    battle->roster.Find(battle->allies[0])->vitals.ap = 6;

    const auto t0 = std::chrono::steady_clock::now();
    std::vector<byte> blob{};
    REQUIRE(host.Serialize(blob) > 0u);
    SceneHost reloaded{};
    REQUIRE(reloaded.Deserialize(blob));
    const auto elapsed_us =
        std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0);
    CHECK(elapsed_us.count() < 50'000);

    CHECK(reloaded.ActiveSceneKind() == SceneKind::Battle);
    CHECK(reloaded.Inventory().currency == 777);
    CHECK(reloaded.Flags().Test(42u));
    const auto* rb = std::get_if<BattleScene>(&reloaded.ActiveScene());
    REQUIRE(rb != nullptr);
    REQUIRE(rb->enemies.size() == 2u);
    CHECK(rb->roster.Find(rb->enemies[0])->vitals.hp == 37);
    CHECK(rb->roster.Find(rb->enemies[1])->vitals.hp == 52);
    CHECK(rb->roster.Find(rb->allies[0])->vitals.hp == 28);
    CHECK(rb->roster.Find(rb->allies[0])->vitals.ap == 6);

    // Public Session opaque facade serialize/deserialize check.
    Session s1{};
    REQUIRE(s1.Load(&mock.services, false));
    (void)ExecCmd(s1, "warp 5");
    std::vector<byte> sblob{};
    REQUIRE(s1.Serialize(sblob) > 0u);
    Session s2{};
    REQUIRE(s2.Deserialize(sblob));
    CHECK(StrView{s2.ActiveModeName()} == "Field");
    CHECK(QueryJson(s2, "oracle") == QueryJson(s1, "oracle"));
}

TEST_CASE("session: QueryDomainJSON oracle is deterministic across sessions and domains") {
    MockHost mock{};
    Session a{};
    Session b{};
    REQUIRE(a.Load(&mock.services, false));
    REQUIRE(b.Load(&mock.services, false));

    const Str oa = QueryJson(a, "oracle");
    const Str ob = QueryJson(b, "oracle");
    CHECK(oa == ob);
    CHECK(oa.find(R"("rng":)") != Str::npos);
    CHECK(oa.find(R"("area":)") != Str::npos);
    CHECK(oa.find(R"("scene":)") != Str::npos);
    CHECK(oa.find(R"("flags_crc":)") != Str::npos);
    CHECK(oa.find(R"("party_hp":)") != Str::npos);
    CHECK(oa.find(R"("party_ap":)") != Str::npos);
    CHECK(oa.find(R"("party_xp":)") != Str::npos);
    CHECK(oa.find(R"("inv_crc":)") != Str::npos);

    CHECK(QueryJson(a, "world").find(R"("mode":"Title")") != Str::npos);
    CHECK(QueryJson(a, "party").find(R"("hero":"Ryu")") != Str::npos);
    CHECK(QueryJson(a, "entities").find(R"("count":)") != Str::npos);
    std::array<char, kReplyBufSize> dummy{};
    usize out_size = 0u;
    CHECK_FALSE(a.QueryDomainJSON("nonexistent", dummy.data(), dummy.size(), &out_size));
}

TEST_CASE("session: steady-state zero heap allocations across Title, Field, and Battle") {
    MockHost mock{};
    Session session{};
    REQUIRE(session.Load(&mock.services, false));

    RunZeroAllocWindow(session, mock, "Title steady-state Tick+RenderExtract allocated");

    (void)ExecCmd(session, "warp 24");
    mock.input.move_x = 0.5f;
    RunZeroAllocWindow(session, mock, "Field steady-state Tick+RenderExtract allocated");

    mock.input.move_x = 0.0f;
    (void)ExecCmd(session, "enter_battle 1");
    RunZeroAllocWindow(session, mock, "Battle steady-state Tick+RenderExtract allocated");

    CHECK(mock.hud_calls >= kSteadyStateFrames * 3u);
}

TEST_CASE("session: BattleScene active spell survives SpellRegistry Upsert reallocation and Remove without UAF") {
    MockHost mock{};
    SceneHost host{};
    REQUIRE(host.Load(&mock.services, false));

    std::vector<Enemy> foes{Enemy{.name = "Eye Goo", .id = 1u, .hp = 200, .pwr = 5, .def = 5, .agl = 5}};
    host.EnterBattle(1u, foes, false);
    auto* battle = std::get_if<BattleScene>(&host.ActiveScene());
    REQUIRE(battle != nullptr);

    // Start an active registered spell VFX in bmagic_ctx.
    constexpr u16 kSpellId = 1u;
    const auto* prog = host.Spells().Find(kSpellId);
    REQUIRE(prog != nullptr);
    story::spells::BeginSpell(battle->bmagic_ctx, *prog, Vec3{0.0f}, Vec3{2.0f, 0.0f, 0.0f}, &battle->vfx_emitter);
    battle->bmagic_ctx.magic_id = kSpellId;
    CHECK_FALSE(battle->bmagic_ctx.finished);

    // Force ProgramRegistry reallocation via many Upserts while the spell is mid-cast.
    for (u32 id = 5000u; id < 5256u; ++id) {
        host.Spells().Upsert(id, "mod_spell", story::spells::SpellProgram{.magic_id = static_cast<u16>(id)});
    }
    host.Tick(&mock.services, kStepDt30Hz);
    CHECK(battle->bmagic_ctx.tick >= 1u);

    // Removing the active spell mid-animation terminates it cleanly without UAF.
    REQUIRE(host.Spells().Remove(kSpellId));
    host.Tick(&mock.services, kStepDt30Hz);
    CHECK(battle->bmagic_ctx.finished);
    CHECK(battle->bmagic_ctx.magic_id == 0u);
}

TEST_CASE("session: SaveToSlot/LoadFromSlot round-trips cleanly with v1 ObsExtension") {
    MockHost mock{};
    SceneHost host{};
    REQUIRE(host.Load(&mock.services, false));
    host.EnterField(kSafeFieldAreaId, "area005", Vec3{4.0f, 0.0f, 6.0f});
    host.Inventory().currency = 4321;

    REQUIRE(host.SaveToSlot(1u, save::MemoryCardPort::Port1));
    host.Inventory().currency = 0;
    REQUIRE(host.LoadFromSlot(1u, save::MemoryCardPort::Port1));
    CHECK(host.Inventory().currency == 4321);
}

TEST_CASE("session: Battle equip submenu failure does not delete item from inventory") {
    MockHost mock{};
    SceneHost host{};
    REQUIRE(host.Load(&mock.services, false));

    std::vector<Enemy> foes{Enemy{.name = "Eye Goo", .id = 1u, .hp = 100, .pwr = 5, .def = 5, .agl = 5}};
    host.EnterBattle(1u, foes, false);
    auto* battle = std::get_if<BattleScene>(&host.ActiveScene());
    REQUIRE(battle != nullptr);

    // Seed an inventory stack and simulate confirming equip when active actor has no matching content item.
    const ::core::StrID stack_id("item.1.999");
    REQUIRE(party::AddStack(host.Inventory(), stack_id, 1) == 1);
    battle->submenu_open = true;
    battle->submenu_kind = BattleSubmenuKind::Equip;
    battle->submenu_labels.emplace_back("Test Sword x1");
    battle->submenu_entries.emplace_back(battle->submenu_labels.back());
    battle->submenu_ids.push_back(999u);
    battle->submenu_ap_costs.push_back(0u);
    battle->submenu_quantities.push_back(1u);
    battle->submenu_stack_ids.push_back(stack_id);
    battle->submenu_cursor = 0u;

    StepBattleSubmenu(host, *battle, 0u, sdk::kInputConfirm);
    CHECK_FALSE(battle->submenu_open);
    CHECK(party::StackCount(host.Inventory(), stack_id) == 1);
}

} // namespace
