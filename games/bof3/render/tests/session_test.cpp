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

TEST_CASE("bof3_session: live input_glyph_family propagates cleanly across all 4 families") {
    MockHost mock{};
    Session session{};
    REQUIRE(session.Load(&mock.services, false));
    for (u8 fam = 0u; fam <= static_cast<u8>(sim::InputGlyphFamily::Nintendo); ++fam) {
        mock.input.input_glyph_family = fam;
        session.Tick(&mock.services, kStepDt30Hz);
    }
    session.Unload(&mock.services, false);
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

TEST_CASE("session: Field -> Camp Menu / Battle / Shop / Inn -> Resume Field preserves exact suspended state") {
    MockHost mock{};
    SceneHost host{};
    REQUIRE(host.Load(&mock.services, false));

    // Enter a real multi-chamber field map (DevRoom) with real placements/NPCs and move the leader.
    host.EnterField(kSafeFieldAreaId, "area005", Vec3{7.0f, 0.0f, 9.0f});
    REQUIRE(host.TryEnterDevRoom() == DevRoomEntryVerdict::Allowed);
    auto* field = std::get_if<FieldScene>(&host.ActiveScene());
    REQUIRE(field != nullptr);
    REQUIRE_FALSE(field->npc_states.empty());

    mock.input.held_mask = sdk::kInputRight;
    mock.input.move_x = 1.0f;
    for (u32 i = 0u; i < 12u; ++i) {
        host.Tick(&mock.services, kStepDt30Hz);
    }
    mock.input.held_mask = 0u;
    mock.input.move_x = 0.0f;

    field = std::get_if<FieldScene>(&host.ActiveScene());
    REQUIRE(field != nullptr);
    field->controller.SetLeaderFacing(3u);
    field->npc_states[0].position = Vec2{14.25f, 8.75f};
    field->npc_states[0].waypoint_index = 2u;
    field->npc_states[0].pause_timer = 0.5f;

    const u16 saved_area = field->area_id;
    const Str saved_slug = field->area_slug;
    const Vec3 saved_pos = field->controller.Leader().position;
    const u8 saved_facing = field->controller.Leader().facing;
    const u32 saved_npc_id = field->npc_states[0].placement_id;
    const Vec2 saved_npc_pos = field->npc_states[0].position;
    const usize saved_npc_wp = field->npc_states[0].waypoint_index;
    const f32 saved_npc_pause = field->npc_states[0].pause_timer;

    // 1) Field -> Camp Menu -> Resume Field.
    host.EnterMenu(menu::CampMenuTab::Item, true);
    CHECK(host.SceneStackDepth() == 2u);
    CHECK(host.ActiveSceneKind() == SceneKind::Menu);
    CHECK(host.ActiveSceneId() == kSceneIdMenu);
    host.ReturnToField();
    CHECK(host.SceneStackDepth() == 1u);
    CHECK(host.ActiveSceneKind() == SceneKind::Field);
    field = std::get_if<FieldScene>(&host.ActiveScene());
    REQUIRE(field != nullptr);
    CHECK(field->area_id == saved_area);
    CHECK(field->area_slug == saved_slug);
    CHECK(field->controller.Leader().position == saved_pos);
    CHECK(field->controller.Leader().facing == saved_facing);
    REQUIRE_FALSE(field->npc_states.empty());
    CHECK(field->npc_states[0].placement_id == saved_npc_id);
    CHECK(field->npc_states[0].position == saved_npc_pos);
    CHECK(field->npc_states[0].waypoint_index == saved_npc_wp);
    CHECK(field->npc_states[0].pause_timer == doctest::Approx(saved_npc_pause));

    // 2) Field -> Battle -> Resume Field.
    const std::array<Enemy, 1> foes{MakeEnemy(601u, "Slime", 30, 8, 4, 6)};
    host.EnterBattle(77u, foes, false);
    CHECK(host.SceneStackDepth() == 2u);
    CHECK(host.ActiveSceneKind() == SceneKind::Battle);
    CHECK(host.ActiveSceneId() == kSceneIdBattle);
    host.ReturnToField();
    CHECK(host.SceneStackDepth() == 1u);
    CHECK(host.ActiveSceneKind() == SceneKind::Field);
    field = std::get_if<FieldScene>(&host.ActiveScene());
    REQUIRE(field != nullptr);
    CHECK(field->area_id == saved_area);
    CHECK(field->area_slug == saved_slug);
    CHECK(field->controller.Leader().position == saved_pos);
    CHECK(field->controller.Leader().facing == saved_facing);
    CHECK(field->npc_states[0].position == saved_npc_pos);
    CHECK(field->npc_states[0].waypoint_index == saved_npc_wp);

    // 3) Field -> Inn -> Resume Field.
    host.EnterInn(menu::InnOffer{.base_cost = 20u});
    CHECK(host.SceneStackDepth() == 2u);
    CHECK(host.ActiveSceneKind() == SceneKind::Inn);
    host.ReturnToField();
    CHECK(host.SceneStackDepth() == 1u);
    field = std::get_if<FieldScene>(&host.ActiveScene());
    REQUIRE(field != nullptr);
    CHECK(field->controller.Leader().position == saved_pos);
    CHECK(field->npc_states[0].position == saved_npc_pos);

    // 4) Field -> Shop -> Resume Field.
    GameContent dummy_content{};
    host.EnterShop(0u, dummy_content);
    CHECK(host.SceneStackDepth() == 2u);
    CHECK(host.ActiveSceneKind() == SceneKind::Shop);
    host.ReturnToField();
    CHECK(host.SceneStackDepth() == 1u);
    field = std::get_if<FieldScene>(&host.ActiveScene());
    REQUIRE(field != nullptr);
    CHECK(field->controller.Leader().position == saved_pos);
    CHECK(field->npc_states[0].position == saved_npc_pos);
}

TEST_CASE("session: SceneFactory custom scene registration, stacking lifecycle, and (owner, generation) teardown") {
    struct CustomCounters {
        u32 enters = 0u;
        u32 exits = 0u;
        u32 suspends = 0u;
        u32 resumes = 0u;
        u32 ticks = 0u;
        u32 renders = 0u;
        u32 score = 0u;
    };

    class ModMinigameScene final : public IScene {
    public:
        ModMinigameScene(StrView id, CustomCounters* counters) : m_id(id), m_counters(counters) {}

        [[nodiscard]] StrView SceneId() const noexcept override { return m_id; }
        [[nodiscard]] const char* ModeName(const SceneHost&) const noexcept override { return m_id.c_str(); }
        [[nodiscard]] bool RendersLowerScene() const noexcept override { return true; }

        void OnEnter(SceneHost&) override { ++m_counters->enters; }
        void OnExit(SceneHost&) override { ++m_counters->exits; }
        void OnSuspend(SceneHost&) override { ++m_counters->suspends; }
        void OnResume(SceneHost&) override { ++m_counters->resumes; }
        void Tick(SceneHost&, const SceneTickInput&) override {
            ++m_counters->ticks;
            m_counters->score += 10u;
        }
        void Render(const SceneHost&, const sdk::HostServiceTable*, f64) const override { ++m_counters->renders; }

        [[nodiscard]] bool SerializeFrame(const SceneHost&, std::vector<byte>& out) const override {
            ::core::AppendLe(out, m_counters->score);
            return true;
        }
        [[nodiscard]] bool DeserializeFrame(SceneHost&, ByteSpan payload) override {
            ::core::ByteReader r(payload);
            const auto s = r.Le<u32>();
            if (!s) return false;
            m_counters->score = *s;
            return true;
        }

    private:
        Str m_id{};
        CustomCounters* m_counters = nullptr;
    };

    MockHost mock{};
    SceneHost host{};
    REQUIRE(host.Load(&mock.services, false));

    // Verify all built-in namespaced BOF3 scenes are registered.
    CHECK(host.Factory().Contains(kSceneIdTitle));
    CHECK(host.Factory().Contains(kSceneIdField));
    CHECK(host.Factory().Contains(kSceneIdBattle));
    CHECK(host.Factory().Contains(kSceneIdCamp));
    CHECK(host.Factory().Contains(kSceneIdMenu));
    CHECK(host.Factory().Contains(kSceneIdShop));
    CHECK(host.Factory().Contains(kSceneIdInn));
    CHECK(host.Factory().Contains(kSceneIdWorldMap));
    CHECK(host.Factory().Contains(kSceneIdDevRoom));
    CHECK(host.Factory().Contains(kSceneIdGameOver));
    CHECK(host.Factory().Contains(kSceneIdBattleVictory));

    CustomCounters counters{};
    const PackId mod_a{"mymod.pack"};
    const PackId mod_b{"othermod.pack"};
    REQUIRE(host.Factory().Register("mymod.minigame", mod_a, 1u,
                                    [&] { return std::make_unique<ModMinigameScene>("mymod.minigame", &counters); }));
    CHECK_FALSE(host.Factory().Register(
        "mymod.minigame", mod_a, 1u, [&] { return std::make_unique<ModMinigameScene>("mymod.minigame", &counters); }));
    REQUIRE(host.Factory().Register("mymod.overlay", mod_a, 2u,
                                    [&] { return std::make_unique<ModMinigameScene>("mymod.overlay", &counters); }));
    REQUIRE(host.Factory().Register("othermod.scene", mod_b, 1u,
                                    [&] { return std::make_unique<ModMinigameScene>("othermod.scene", &counters); }));

    host.EnterField(kSafeFieldAreaId, "area005", Vec3{5.0f, 0.0f, 8.0f});
    REQUIRE(host.PushScene("mymod.minigame"));
    CHECK(host.SceneStackDepth() == 2u);
    CHECK(host.ActiveSceneId() == "mymod.minigame");
    CHECK(host.ActiveSceneKind() == SceneKind::Custom);
    CHECK(counters.enters == 1u);

    host.Tick(&mock.services, kStepDt30Hz);
    host.RenderExtract(&mock.services, 1.0);
    CHECK(counters.ticks == 1u);
    CHECK(counters.renders == 1u);
    CHECK(counters.score == 10u);

    // Custom scenes are rejected cleanly by PS1 memory card SaveToSlot before any mutation.
    const u64 saves_before = host.SaveCount();
    CHECK_FALSE(host.SaveToSlot(1u));
    CHECK(host.SaveCount() == saves_before);

    // Full handover Serialize/Deserialize preserves custom scene stack + payload when registered.
    std::vector<byte> blob{};
    REQUIRE(host.Serialize(blob) > 0u);
    CustomCounters reloaded_counters{};
    SceneHost reloaded{};
    REQUIRE(reloaded.Load(&mock.services, false));
    REQUIRE(reloaded.Factory().Register("mymod.minigame", mod_a, 1u, [&] {
        return std::make_unique<ModMinigameScene>("mymod.minigame", &reloaded_counters);
    }));
    REQUIRE(reloaded.Deserialize(blob));
    CHECK(reloaded.SceneStackDepth() == 2u);
    CHECK(reloaded.ActiveSceneId() == "mymod.minigame");
    CHECK(reloaded_counters.score == 10u);

    // Popping custom scene invokes OnExit and resumes the suspended FieldScene.
    REQUIRE(host.PopScene());
    CHECK(counters.exits == 1u);
    CHECK(host.SceneStackDepth() == 1u);
    CHECK(host.ActiveSceneKind() == SceneKind::Field);

    // (owner, generation) teardown removes only matching generation for mod_a.
    CHECK(host.Factory().RemoveByOwner(mod_a, 1u) == 1u);
    CHECK_FALSE(host.Factory().Contains("mymod.minigame"));
    CHECK(host.Factory().Contains("mymod.overlay"));
    CHECK(host.Factory().Contains("othermod.scene"));
    CHECK(host.Factory().Contains(kSceneIdField));
}

TEST_CASE("session: F5 mid-battle snapshot preserves enemy stats/XP/sprites/RNG, suspended field, and flag sync") {
    MockHost mock{};
    SceneHost host{};
    REQUIRE(host.Load(&mock.services, false));

    // Set field state, custom NPC state, and scenario flags.
    host.Flags().Set(17u);
    host.Flags().Set(88u);
    host.EnterField(kSafeFieldAreaId, "area005", Vec3{9.5f, 0.0f, 11.25f});
    auto* field = std::get_if<FieldScene>(&host.ActiveScene());
    REQUIRE(field != nullptr);
    field->controller.SetLeaderFacing(2u);
    NpcRuntimeState npc{};
    npc.placement_id = 55u;
    npc.position = Vec2{6.5f, 4.25f};
    npc.prev_position = npc.position;
    npc.waypoint_index = 3u;
    npc.pause_timer = 0.25f;
    field->npc_states.push_back(npc);

    // Enter battle with rich enemy definition (stats, XP, zenny, sprite_id).
    Enemy boss = MakeEnemy(501u, "Goo King", 120, 27, 15, 19);
    boss.ap = 30u;
    boss.intellect = 14u;
    boss.level = 12u;
    boss.xp = 650;
    boss.money = 320;
    boss.sprite_id = 88u;
    const std::array<Enemy, 1> foes{boss};
    host.EnterBattle(12u, foes, false);
    REQUIRE(host.SceneStackDepth() == 2u);

    // Memory card SaveToSlot must reject mid-battle cleanly before any mutation.
    const u64 save_count_before = host.SaveCount();
    CHECK_FALSE(host.SaveToSlot(1u));
    CHECK(host.SaveCount() == save_count_before);

    // Advance both GameRand and BattleRng so non-initial seeds must survive F5 reload.
    for (u32 i = 0u; i < 7u; ++i) {
        (void)host.Rng().NextU32();
        (void)host.BattleRng().NextU32();
    }

    // Set enemy to 1 HP and buff hero so the very next attack finishes the battle.
    auto* battle = std::get_if<BattleScene>(&host.ActiveScene());
    REQUIRE(battle != nullptr);
    battle->roster.Find(battle->enemies[0])->vitals.hp = 1;
    auto* hero = battle->roster.Find(battle->allies[0]);
    REQUIRE(hero != nullptr);
    hero->stats.power = 500;
    hero->stats.agility = 200;

    std::vector<byte> blob{};
    REQUIRE(host.Serialize(blob) > 0u);

    // Corrupt handover blob must be rejected cleanly before mutating destination.
    std::vector<byte> corrupt = blob;
    corrupt.back() ^= byte{0xFFu};
    SceneHost untouched{};
    REQUIRE(untouched.Load(&mock.services, false));
    CHECK_FALSE(untouched.Deserialize(corrupt));
    CHECK(untouched.ActiveSceneKind() == SceneKind::Title);

    // Restore into two fresh hosts: one for RNG/stat assertions, one for next-action + victory resume check.
    SceneHost reloaded_a{};
    SceneHost reloaded_b{};
    REQUIRE(reloaded_a.Load(&mock.services, false));
    REQUIRE(reloaded_b.Load(&mock.services, false));
    REQUIRE(reloaded_a.Deserialize(blob));
    REQUIRE(reloaded_b.Deserialize(blob));

    // m_scenario_host.flags must be synced from m_flags immediately after load.
    CHECK(reloaded_a.ScenarioHost().TestFlag(17u));
    CHECK(reloaded_a.ScenarioHost().TestFlag(88u));
    CHECK_FALSE(reloaded_a.ScenarioHost().TestFlag(18u));

    // Verify battle enemy stats, XP, zenny, and sprite_id survived intact.
    CHECK(reloaded_a.ActiveSceneKind() == SceneKind::Battle);
    CHECK(reloaded_a.SceneStackDepth() == 2u);
    const auto* rb = std::get_if<BattleScene>(&reloaded_a.ActiveScene());
    REQUIRE(rb != nullptr);
    REQUIRE(rb->enemy_defs.size() == 1u);
    CHECK(rb->enemy_defs[0].id == 501u);
    CHECK(rb->enemy_defs[0].pwr == 27);
    CHECK(rb->enemy_defs[0].def == 15);
    CHECK(rb->enemy_defs[0].agl == 19);
    CHECK(rb->enemy_defs[0].xp == 650);
    CHECK(rb->enemy_defs[0].money == 320);
    CHECK(rb->enemy_defs[0].sprite_id == 88u);
    const auto* r_enemy = rb->roster.Find(rb->enemies[0]);
    REQUIRE(r_enemy != nullptr);
    CHECK(r_enemy->vitals.hp == 1);
    CHECK(r_enemy->stats.max_hp == 120);
    CHECK(r_enemy->stats.power == 27);
    CHECK(r_enemy->stats.defense == 15);
    CHECK(r_enemy->stats.agility == 19);
    const auto snap_after = reloaded_a.CaptureSnapshot();
    CHECK(snap_after.battle.pending_exp == 650u);
    CHECK(snap_after.battle.pending_zenny == 320u);

    // Verify BOTH GameRand and BattleRng match exact pre-F5 streams.
    for (u32 i = 0u; i < 8u; ++i) {
        CHECK(reloaded_a.Rng().NextU32() == host.Rng().NextU32());
        CHECK(reloaded_a.BattleRng().NextU32() == host.BattleRng().NextU32());
    }

    // Drive next battle action on reloaded_b until Victory, then confirm back to suspended FieldScene.
    auto* rb_live = std::get_if<BattleScene>(&reloaded_b.ActiveScene());
    REQUIRE(rb_live != nullptr);
    rb_live->roster.Find(rb_live->allies[0])->stats.power = 500;
    rb_live->roster.Find(rb_live->allies[0])->stats.agility = 200;
    const i64 zenny_before = reloaded_b.Inventory().currency;
    for (u32 t = 0u; t < 400u; ++t) {
        if (rb_live->phase == BattlePhase::Victory) break;
        const u32 mask = (t % 2u == 0u) ? sdk::kInputConfirm : 0u;
        mock.input.held_mask = mask;
        mock.input.pressed_mask = mask;
        reloaded_b.Tick(&mock.services, kStepDt30Hz);
    }
    mock.input.held_mask = 0u;
    mock.input.pressed_mask = 0u;
    REQUIRE(rb_live->phase == BattlePhase::Victory);
    CHECK(rb_live->end_state.rewards.total_xp == 650);
    CHECK(rb_live->end_state.rewards.total_zenny == 320);
    CHECK(reloaded_b.Inventory().currency == zenny_before + 320);

    // Acknowledge victory screen -> pops cleanly back to exact suspended FieldScene!
    for (u32 t = 0u; t < 20u && reloaded_b.ActiveSceneKind() == SceneKind::Battle; ++t) {
        const u32 mask = (t % 2u == 0u) ? sdk::kInputConfirm : 0u;
        mock.input.held_mask = mask;
        mock.input.pressed_mask = mask;
        reloaded_b.Tick(&mock.services, kStepDt30Hz);
    }
    mock.input.held_mask = 0u;
    mock.input.pressed_mask = 0u;
    CHECK(reloaded_b.ActiveSceneKind() == SceneKind::Field);
    CHECK(reloaded_b.SceneStackDepth() == 1u);
    const auto* resumed_field = std::get_if<FieldScene>(&reloaded_b.ActiveScene());
    REQUIRE(resumed_field != nullptr);
    CHECK(resumed_field->area_id == kSafeFieldAreaId);
    CHECK(resumed_field->controller.Leader().position.x == doctest::Approx(9.5f));
    CHECK(resumed_field->controller.Leader().position.z == doctest::Approx(11.25f));
    CHECK(resumed_field->controller.Leader().facing == 2u);
    bool found_npc = false;
    for (const auto& st : resumed_field->npc_states) {
        if (st.placement_id == 55u) {
            found_npc = true;
            CHECK(st.position.x == doctest::Approx(6.5f));
            CHECK(st.position.y == doctest::Approx(4.25f));
            CHECK(st.waypoint_index == 3u);
        }
    }
    CHECK(found_npc);
}

TEST_CASE("session: PsxAngle12 conversion and memory card load syncs scenario flags") {
    constexpr f64 kQuarterPi = std::numbers::pi_v<f64> * 0.25;
    constexpr f64 kRestPitchRad = -682.0 * (2.0 * std::numbers::pi_v<f64>) / 4096.0;
    CHECK(PsxAngle12{512}.ToRadians() == doctest::Approx(kQuarterPi));
    CHECK(PsxAngle12{-682}.ToRadians() == doctest::Approx(kRestPitchRad));

    MockHost mock{};
    SceneHost host{};
    REQUIRE(host.Load(&mock.services, false));

    // Title screen rejects PS1 memory card SaveToSlot cleanly before mutation.
    CHECK_FALSE(host.SaveToSlot(1u));
    CHECK(host.SaveCount() == 0u);

    host.EnterField(kSafeFieldAreaId, "area005", Vec3{4.0f, 0.0f, 6.0f});
    host.Flags().Set(25u);
    REQUIRE(host.SaveToSlot(1u));
    CHECK(host.SaveCount() == 1u);

    host.Flags().Clear(25u);
    host.Flags().Set(99u);
    REQUIRE(host.LoadFromSlot(1u));
    CHECK(host.Flags().Test(25u));
    CHECK_FALSE(host.Flags().Test(99u));
    CHECK(host.ScenarioHost().TestFlag(25u));
    CHECK_FALSE(host.ScenarioHost().TestFlag(99u));
}

TEST_CASE("session: transactional snapshot rollback on corrupt frame, ailment turns, >1024 list, and edge latches") {
    MockHost mock{};
    SceneHost src{};
    REQUIRE(src.Load(&mock.services, false));

    // Populate >1,024 NPCs to confirm dynamic serialization does NOT silently truncate at 1,024.
    src.EnterField(kSafeFieldAreaId, "area005", Vec3{3.0f, 0.0f, 7.0f});
    auto* field = std::get_if<FieldScene>(&src.ActiveScene());
    REQUIRE(field != nullptr);
    constexpr usize kModdedNpcCount = 1100u;
    field->npc_states.reserve(kModdedNpcCount);
    for (usize i = 0u; i < kModdedNpcCount; ++i) {
        NpcRuntimeState npc{};
        npc.placement_id = 1000u + static_cast<u32>(i);
        npc.position = Vec2{static_cast<f32>(i) * 0.25f, 2.0f};
        npc.prev_position = npc.position;
        field->npc_states.push_back(npc);
    }

    // Enter battle and set distinct ailment masks + ailment turn counters on both enemy and ally.
    Enemy foe = MakeEnemy(601u, "Poison Slime", 90, 18, 10, 12);
    const std::array<Enemy, 1> foes{foe};
    src.EnterBattle(21u, foes, false);
    auto* battle = std::get_if<BattleScene>(&src.ActiveScene());
    REQUIRE(battle != nullptr);
    auto* enemy_actor = battle->roster.Find(battle->enemies[0]);
    auto* ally_actor = battle->roster.Find(battle->allies[0]);
    REQUIRE(enemy_actor != nullptr);
    REQUIRE(ally_actor != nullptr);

    enemy_actor->ailments.mask = 0x0015u;
    enemy_actor->ailments.turns.fill(0u);
    enemy_actor->ailments.turns[0] = 4u;
    enemy_actor->ailments.turns[2] = 7u;
    enemy_actor->ailments.turns[4] = 11u;
    enemy_actor->ailments.turns[15] = 3u;

    ally_actor->ailments.mask = 0x002Au;
    ally_actor->ailments.turns.fill(0u);
    ally_actor->ailments.turns[1] = 5u;
    ally_actor->ailments.turns[3] = 9u;
    ally_actor->ailments.turns[5] = 2u;
    ally_actor->ailments.turns[14] = 6u;

    std::vector<byte> valid_blob{};
    REQUIRE(src.Serialize(valid_blob) > 0u);

    // 1. Round-trip ailment turn counters AND >1,024 NPC list in suspended FieldScene.
    SceneHost restored{};
    REQUIRE(restored.Load(&mock.services, false));
    REQUIRE(restored.Deserialize(valid_blob));
    REQUIRE(restored.ActiveSceneKind() == SceneKind::Battle);
    const auto* rb = std::get_if<BattleScene>(&restored.ActiveScene());
    REQUIRE(rb != nullptr);
    const auto* r_enemy = rb->roster.Find(rb->enemies[0]);
    const auto* r_ally = rb->roster.Find(rb->allies[0]);
    REQUIRE(r_enemy != nullptr);
    REQUIRE(r_ally != nullptr);
    CHECK(r_enemy->ailments.mask == 0x0015u);
    CHECK(r_enemy->ailments.turns == enemy_actor->ailments.turns);
    CHECK(r_ally->ailments.mask == 0x002Au);
    CHECK(r_ally->ailments.turns == ally_actor->ailments.turns);

    // Pop battle to inspect suspended FieldScene's 1,100 NPCs (zero silent truncation at 1,024).
    REQUIRE(restored.PopScene());
    const auto* r_field = std::get_if<FieldScene>(&restored.ActiveScene());
    REQUIRE(r_field != nullptr);
    CHECK(r_field->npc_states.size() >= kModdedNpcCount);
    bool found_last_npc = false;
    for (const auto& st : r_field->npc_states) {
        if (st.placement_id == 1000u + static_cast<u32>(kModdedNpcCount - 1u)) {
            found_last_npc = true;
            CHECK(st.position.x == doctest::Approx(static_cast<f32>(kModdedNpcCount - 1u) * 0.25f));
            break;
        }
    }
    CHECK(found_last_npc);

    // 2. Transactional rollback on valid-checksum envelope whose frame 1 payload is corrupt!
    //    Rebuild valid_blob with a truncated last frame payload AND recomputed body_size + FNV-1a checksum.
    std::vector<byte> corrupt_frame_blob = valid_blob;
    REQUIRE(corrupt_frame_blob.size() > 24u);
    // Corrupt the last frame's version/tail bytes by truncating 4 bytes from the body and updating header len + hash.
    // Specifically, keep frame 0 intact and corrupt the battle frame payload bytes inside the body while keeping
    // the outer envelope framing valid. We locate the battle frame payload (last bytes of body) and flip its version.
    constexpr usize kHeaderBytes = 20u; // magic(4) + version(4) + body_size(4) + checksum(8)
    const u32 body_size = *::core::ReadLe<u32>(ByteSpan{corrupt_frame_blob}, 8u);
    REQUIRE(body_size + kHeaderBytes == corrupt_frame_blob.size());
    // Locate "bof3.battle" inside body; immediately after it is u32 payload_len followed by u8 frame_version.
    const StrView battle_id = kSceneIdBattle;
    usize battle_id_pos = 0u;
    for (usize i = kHeaderBytes; i + battle_id.size() + 5u <= corrupt_frame_blob.size(); ++i) {
        if (std::memcmp(corrupt_frame_blob.data() + i, battle_id.data(), battle_id.size()) == 0) {
            battle_id_pos = i;
            break;
        }
    }
    REQUIRE(battle_id_pos >= kHeaderBytes);
    const usize battle_ver_pos = battle_id_pos + battle_id.size() + sizeof(u32);
    corrupt_frame_blob[battle_ver_pos] = byte{0xFEu}; // Invalid battle frame version!
    const u64 new_checksum = ::core::Fnv1a64(ByteSpan{corrupt_frame_blob.data() + kHeaderBytes, body_size});
    REQUIRE(::core::WriteLe<u64>(std::span<byte>{corrupt_frame_blob}, 12u, new_checksum));

    // Set up a distinct live SceneHost with known state; Deserialize MUST fail with ZERO partial mutation.
    SceneHost live{};
    REQUIRE(live.Load(&mock.services, false));
    live.EnterField(kSafeFieldAreaId, "area005", Vec3{19.0f, 0.0f, 23.0f});
    live.Flags().Set(42u);
    live.Flags().Clear(17u);
    const u64 live_ticks_before = live.TickCount();
    const u32 live_rng_seed_before = live.Rng().RawSeed();

    CHECK_FALSE(live.Deserialize(corrupt_frame_blob));
    CHECK(live.ActiveSceneKind() == SceneKind::Field);
    CHECK(live.SceneStackDepth() == 1u);
    CHECK(live.TickCount() == live_ticks_before);
    CHECK(live.Flags().Test(42u));
    CHECK_FALSE(live.Flags().Test(17u));
    CHECK(live.Rng().RawSeed() == live_rng_seed_before);
    const auto* live_field = std::get_if<FieldScene>(&live.ActiveScene());
    REQUIRE(live_field != nullptr);
    CHECK(live_field->controller.Leader().position.x == doctest::Approx(19.0f));
    CHECK(live_field->controller.Leader().position.z == doctest::Approx(23.0f));

    // 3. Pending edge latches survive a mid-accumulator (60 Hz frame in 30 Hz gameplay mode) snapshot!
    constexpr f64 kHalfStepDt60Hz = 1.0 / 60.0;
    SceneHost latch_orig{};
    REQUIRE(latch_orig.Load(&mock.services, false));
    latch_orig.EnterField(kSafeFieldAreaId, "area005", Vec3{5.0f, 0.0f, 5.0f});
    // First 60 Hz frame: tap Menu button -> accumulator steps=0, edge is latched in m_latched_pressed!
    mock.input = {};
    mock.input.held_mask = sdk::kInputMenu;
    mock.input.pressed_mask = sdk::kInputMenu;
    latch_orig.Tick(&mock.services, kHalfStepDt60Hz);
    CHECK(latch_orig.ActiveSceneKind() == SceneKind::Field); // 0 gameplay steps elapsed yet

    std::vector<byte> latch_blob{};
    REQUIRE(latch_orig.Serialize(latch_blob) > 0u);

    SceneHost latch_restored{};
    REQUIRE(latch_restored.Load(&mock.services, false));
    REQUIRE(latch_restored.Deserialize(latch_blob));
    CHECK(latch_restored.ActiveSceneKind() == SceneKind::Field);

    // Second 60 Hz frame with buttons released: BOTH original and restored hosts MUST fire the latched Menu tap!
    mock.input = {};
    latch_orig.Tick(&mock.services, kHalfStepDt60Hz);
    latch_restored.Tick(&mock.services, kHalfStepDt60Hz);
    CHECK(latch_orig.ActiveSceneKind() == SceneKind::Menu);
    CHECK(latch_restored.ActiveSceneKind() == SceneKind::Menu);
}

TEST_CASE("session: SceneHost ReloadMods hydrates live Dragons/Masters/Bosses/Spells and rolls back bad control.luau") {
    struct VfsMockHost : MockHost {
        sdk::VFSServiceTable vfs{};
        ankerl::unordered_dense::map<Str, Str> files{};

        VfsMockHost() {
            vfs.abi_version = sdk::kContractABIVersion;
            vfs.struct_size = static_cast<u32>(sizeof(sdk::VFSServiceTable));
            vfs.stat_file = [](void* h, const char* path, sdk::FileStat* out) -> bool {
                auto* self = static_cast<VfsMockHost*>(h);
                if (path == nullptr || out == nullptr) return false;
                const auto it = self->files.find(Str{path});
                sdk::FileStat st{};
                if (it == self->files.end()) {
                    st.exists = false;
                    *out = st;
                    return true;
                }
                st.exists = true;
                st.is_directory = false;
                st.size = static_cast<u64>(it->second.size());
                *out = st;
                return true;
            };
            vfs.read_file = [](void* h, const char* path, u8* buf, usize cap, usize* out_size) -> bool {
                auto* self = static_cast<VfsMockHost*>(h);
                const auto it = self->files.find(Str{path});
                if (it == self->files.end()) return false;
                const usize n = std::min(cap, it->second.size());
                if (n > 0u) std::copy_n(it->second.data(), n, reinterpret_cast<char*>(buf));
                if (out_size != nullptr) *out_size = n;
                return true;
            };
            services.capability_flags |= sdk::kServiceCapVFS;
            services.vfs = &vfs;
        }
    };

    VfsMockHost mock{};
    mock.files["mods/pack_a/pack.toml"] = "[pack]\nid = \"pack_a\"\nversion = \"1.0.0\"\n";
    mock.files["mods/pack_a/scripts/data.luau"] = R"luau(
assert(data.patch("dragon_gene", "flame", { ap_cost = 9 }))
assert(data.patch("master", "bunyan", { pwr_mod = 7 }))
assert(data.patch("boss", "boss001", { display_name = "Modded Gary & Mogu" }))
assert(data.patch("spell", "magic001", { total_ticks = 42 }))
)luau";
    mock.files["mods/pack_a/scripts/control.luau"] = R"luau(
saves.set("status", "ok")
)luau";

    SceneHost host{};
    REQUIRE(host.Load(&mock.services, false));
    CHECK(host.Dragons().Gene(party::GeneId::Flame).ap_cost == 5u);
    CHECK(host.Masters().Get(party::MasterId::Bunyan).deltas.power == 2);

    const Str mod_a{"mods/pack_a"};
    const sdk::StrView mod_views[1]{{mod_a.data(), mod_a.size()}};
    REQUIRE(host.ReloadMods(&mock.services, mod_views, 1u));
    CHECK(host.Dragons().Gene(party::GeneId::Flame).ap_cost == 9u);
    CHECK(host.Masters().Get(party::MasterId::Bunyan).deltas.power == 7);
    REQUIRE(host.Bosses().Find(1u) != nullptr);
    CHECK(host.Bosses().Find(1u)->display_name == "Modded Gary & Mogu");
    REQUIRE(host.Spells().Find(1u) != nullptr);
    CHECK(host.Spells().Find(1u)->total_ticks == 42u);

    // Inject broken control.luau and verify ReloadMods fails atomically, preserving live hydrated state.
    mock.files["mods/pack_a/scripts/data.luau"] = R"luau(
assert(data.patch("dragon_gene", "flame", { ap_cost = 99 }))
assert(data.patch("master", "bunyan", { pwr_mod = 99 }))
)luau";
    mock.files["mods/pack_a/scripts/control.luau"] = R"luau(
error("forced control failure")
)luau";
    CHECK_FALSE(host.ReloadMods(&mock.services, mod_views, 1u));
    CHECK(host.Dragons().Gene(party::GeneId::Flame).ap_cost == 9u);
    CHECK(host.Masters().Get(party::MasterId::Bunyan).deltas.power == 7);
    CHECK(host.Bosses().Find(1u)->display_name == "Modded Gary & Mogu");
    CHECK(host.Spells().Find(1u)->total_ticks == 42u);
}

} // namespace
