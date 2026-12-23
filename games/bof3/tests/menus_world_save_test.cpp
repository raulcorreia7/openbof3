#include <bof3/systems/post_battle_recovery.hpp>

#include "camp/camp_scene.hpp"
#include "dialogue/dialogue_box.hpp"
#include "inn/inn_service.hpp"
#include "menu/field_menu.hpp"
#include "menu/window_chrome.hpp"
#include "save/save_system.hpp"
#include "shop/shop_screen.hpp"
#include "title/opening_flow.hpp"
#include "world_map/world_map.hpp"

#include <algorithm>
#include <cstring>
#include <doctest/doctest.h>
#include <entt/entity/registry.hpp>
#include <entt/signal/dispatcher.hpp>
#include <vector>

namespace {

using namespace bof3;
using namespace core::literals;

struct EventLog {
    u32 dialogue_started = 0u;
    u32 dialogue_finished = 0u;
    i32 finished_choice = -99;
    i32 picked_choice = -99;
    u32 shop_opened = 0u;
    u32 shop_store = 99u;
    u32 inn_rested = 0u;
    u32 inn_cost = 0u;
    u32 camp_entered = 0u;
    u32 world_map_entered = 0u;
    u32 portal_entered = 0u;
    u32 portal_target = 0u;
    u32 battle_started = 0u;
    u32 game_saved = 0u;
    u32 game_loaded = 0u;

    void OnDialogueStarted(const DialogueStarted&) { ++dialogue_started; }
    void OnDialogueFinished(const DialogueFinished& e) {
        ++dialogue_finished;
        finished_choice = e.choice;
    }
    void OnChoicePicked(const ChoicePicked& e) { picked_choice = e.choice; }
    void OnShopOpened(const ShopOpened& e) {
        ++shop_opened;
        shop_store = e.store_index;
    }
    void OnInnRested(const InnRested& e) {
        ++inn_rested;
        inn_cost = e.cost;
    }
    void OnCampEntered(const CampEntered&) { ++camp_entered; }
    void OnWorldMapEntered(const WorldMapEntered&) { ++world_map_entered; }
    void OnPortalEntered(const PortalEntered& e) {
        ++portal_entered;
        portal_target = e.target_area;
    }
    void OnBattleStarted(const BattleStarted&) { ++battle_started; }
    void OnGameSaved(const GameSaved&) { ++game_saved; }
    void OnGameLoaded(const GameLoaded&) { ++game_loaded; }

    void Bind(entt::dispatcher& bus) {
        bus.sink<DialogueStarted>().connect<&EventLog::OnDialogueStarted>(*this);
        bus.sink<DialogueFinished>().connect<&EventLog::OnDialogueFinished>(*this);
        bus.sink<ChoicePicked>().connect<&EventLog::OnChoicePicked>(*this);
        bus.sink<ShopOpened>().connect<&EventLog::OnShopOpened>(*this);
        bus.sink<InnRested>().connect<&EventLog::OnInnRested>(*this);
        bus.sink<CampEntered>().connect<&EventLog::OnCampEntered>(*this);
        bus.sink<WorldMapEntered>().connect<&EventLog::OnWorldMapEntered>(*this);
        bus.sink<PortalEntered>().connect<&EventLog::OnPortalEntered>(*this);
        bus.sink<BattleStarted>().connect<&EventLog::OnBattleStarted>(*this);
        bus.sink<GameSaved>().connect<&EventLog::OnGameSaved>(*this);
        bus.sink<GameLoaded>().connect<&EventLog::OnGameLoaded>(*this);
    }
};

entt::entity SpawnMember(entt::registry& reg, u32 char_id, StrView name, i64 hp, i64 ap, i64 pwr, bool joined = true) {
    const entt::entity e = reg.create();
    CharacterIdentity id{};
    id.character_id = char_id;
    id.slug = core::StrID{name};
    const usize n = std::min<usize>(CharacterIdentity::kNameCapacity - 1u, name.size());
    std::memcpy(id.name.data(), name.data(), n);
    id.joined = joined;
    reg.emplace<CharacterIdentity>(e, id);

    systems::BaseAttributes base{};
    base.level = 12;
    base.max_hp = hp;
    base.max_ap = ap;
    base.power = pwr;
    base.defense = 18;
    base.agility = 14;
    base.intelligence = 16;
    base.luck = 7;
    reg.emplace<systems::BaseAttributes>(e, base);
    reg.emplace<systems::Vitals>(e, systems::Vitals{.hp = hp, .ap = ap});
    reg.emplace<systems::PartyCondition>(e, systems::PartyCondition{systems::kStatusNone, 0, 50, 50, joined});
    reg.emplace<ElementalAffinity>(e, ElementalAffinity{});
    reg.emplace<MemberProgression>(e, MemberProgression{340, 160, char_id, {10u}, {}});
    (void)systems::ResolveDirtyStats(reg);
    return e;
}

GameContent MakeSyntheticContent() {
    GameContent content{};
    Item tonic{};
    tonic.id = 1u;
    tonic.name = "Healing Herb";
    tonic.category = 0u;
    tonic.price = 10;
    tonic.slot = 0u;
    tonic.magnitude = 50u;
    tonic.effect = 1u;

    Item antique{};
    antique.id = 45u;
    antique.name = "Ancient Urn";
    antique.category = 0u;
    antique.price = 100;
    antique.slot = 0u;

    Item sword{};
    sword.id = 10u;
    sword.name = "Broad Sword";
    sword.category = 1u;
    sword.price = 200;
    sword.pwr = 14;
    sword.def = 0;
    sword.agl = -1;
    sword.intl = 2;
    sword.slot = 1u;
    sword.eligible = (1u << 0u); // Ryu only

    Item armor{};
    armor.id = 20u;
    armor.name = "Chain Mail";
    armor.category = 2u;
    armor.price = 180;
    armor.def = 12;
    armor.agl = -2;
    armor.slot = 2u;
    armor.eligible = 0u; // All

    content.items = {tonic, antique, sword, armor};

    Ability heal{};
    heal.id = 10u;
    heal.name = "Heal";
    heal.cost = 5u;
    heal.power = 60u;
    content.abilities = {heal};

    Shop smith{};
    smith.slots = {{0u, 1u}, {1u, 10u}, {2u, 20u}};
    content.stores = {smith};

    WorldMapContent::Region reg0{};
    reg0.area = 24u;
    reg0.title = 0u;
    reg0.landmarks.push_back({24u, {}, {}, 0u, {16.0f, 16.0f}});
    reg0.landmarks.push_back({30u, {}, {}, 1u, {26.0f, 16.0f}});
    content.world_map.regions.push_back(std::move(reg0));
    return content;
}

} // namespace

TEST_CASE("OpeningFlow advances full boot sequence and handles Load Game slot browser") {
    OpeningFlow flow;
    SessionState session{};
    flow.SetStageDurations(4u, 4u);
    flow.Reset("Ryu", false);
    REQUIRE(flow.CurrentMode() == GameMode::Logo);

    // Logo -> OpeningMovie -> Title
    (void)flow.Tick(0u, openbof::kInputConfirm, session);
    CHECK(session.mode == GameMode::OpeningMovie);
    (void)flow.Tick(0u, openbof::kInputConfirm, session);
    CHECK(session.mode == GameMode::Title);

    // Skip title fade and confirm -> StartMenu
    (void)flow.Tick(0u, openbof::kInputConfirm, session);
    CHECK(session.title_state == static_cast<u32>(TitleState::WaitStart));
    (void)flow.Tick(0u, openbof::kInputConfirm, session);
    for (u32 i = 0u; i < 24u && session.mode == GameMode::Title; ++i) {
        (void)flow.Tick(0u, 0u, session);
    }
    CHECK(session.mode == GameMode::StartMenu);

    // Test Load Game slot browser with empty, corrupt, and valid occupied slots
    flow.SetSlotPreviews({
        SaveSlotPreview{.slot = 0u, .occupied = false},
        SaveSlotPreview{.slot = 1u, .hero_name = "Bad", .occupied = true, .corrupt = true},
        SaveSlotPreview{.slot = 2u,
                        .hero_name = "Ryu",
                        .area_id = "area024",
                        .level = 9,
                        .play_seconds = 123.0,
                        .occupied = true,
                        .corrupt = false},
    });
    (void)flow.Tick(openbof::kInputDown, openbof::kInputConfirm, session); // Select Load Game
    REQUIRE(flow.SlotBrowserOpen());
    (void)flow.Tick(0u, openbof::kInputConfirm, session); // Empty slot blocked
    CHECK(flow.SlotBrowserOpen());
    CHECK(session.status_banner == "Empty slot");

    (void)flow.Tick(openbof::kInputDown, openbof::kInputConfirm, session); // Corrupt slot blocked
    CHECK(flow.SlotBrowserOpen());
    CHECK(session.status_banner == "Corrupt save");

    const auto loaded = flow.Tick(openbof::kInputDown, openbof::kInputConfirm, session); // Valid slot 2
    CHECK(loaded.result == OpeningResult::LoadSlot);
    CHECK(loaded.selected_slot == 2u);
    CHECK(!flow.SlotBrowserOpen());

    // New Game -> NameEntry -> Config -> Field (area024)
    (void)flow.Tick(openbof::kInputUp, openbof::kInputConfirm, session);
    CHECK(session.mode == GameMode::NameEntry);
    (void)flow.Tick(0u, openbof::kInputMenu, session); // Commit default name
    CHECK(session.mode == GameMode::Config);
    const auto entered = flow.Tick(0u, openbof::kInputMenu, session); // Confirm Config
    CHECK(entered.result == OpeningResult::EnterField);
    CHECK(session.mode == GameMode::Field);
    CHECK(session.current_area_index == kDaunaMineAreaIndex);
    CHECK(session.current_area_id == "area024");

    sim::RenderFrameOutput frame{};
    ChromeDrawBuffer chrome{};
    flow.Render(frame, chrome, {}, 16.0f / 9.0f, session);
}

TEST_CASE("DialogueBox tokenizes, paginates, respects typewriter speed, emits choices, and resolves 13 locales") {
    entt::dispatcher bus;
    EventLog log;
    log.Bind(bus);

    systems::LocalizationCatalog catalog;
    REQUIRE(catalog.LoadToml(R"(
version = 1
[strings]
"greet.npc.en" = "Hello, {hero_name}! {gene} awaits."
"greet.npc.ja" = "Konnichiwa, {hero_name}!"
"greet.npc.fr" = "Bonjour, {hero_name}!"
)"));
    CHECK(kSupportedLocales.size() == 13u);
    CHECK(DialogueBox::ResolveLocaleText(&catalog, "ja", "greet.npc", "FB") == "Konnichiwa, {hero_name}!");
    CHECK(DialogueBox::ResolveLocaleText(&catalog, "fr", "greet.npc", "FB") == "Bonjour, {hero_name}!");
    CHECK(DialogueBox::ResolveLocaleText(&catalog, "de", "greet.npc", "FB") == "Hello, {hero_name}! {gene} awaits.");
    CHECK(DialogueBox::ResolveLocaleText(&catalog, "nl", "missing.key", "Literal") == "Literal");

    DialogueTokens tokens{.hero_name = "Ryu", .gene_name = "Flame"};
    DialogueScriptRequest req{};
    req.area_index = 24u;
    req.message_index = 7u;
    req.speaker = "Nina";
    req.fallback_text = "{portrait:1}[mood:happy]Hi {hero_name}!{pause:2} Got {gene}?{page}Ready to go?";
    req.choices = {"Yes", "No"};

    DialogueBox box;
    box.SetLocale("en");
    box.Open(req, tokens, &catalog, &bus);
    CHECK(log.dialogue_started == 1u);
    CHECK(box.PageCount() == 2u);
    CHECK(box.PortraitSlot() == 1);
    CHECK(box.CurrentMood() == PortraitMood::Happy);

    // Slow reveals fewer characters than Fast over same dt.
    DialogueBox slow_box;
    slow_box.Open(req, tokens, nullptr, nullptr);
    slow_box.Tick(0.25, 0u, 0u, 0u, nullptr);
    DialogueBox fast_box;
    fast_box.Open(req, tokens, nullptr, nullptr);
    fast_box.Tick(0.25, 0u, 0u, 2u, nullptr);
    CHECK(fast_box.RevealedChars() > slow_box.RevealedChars());

    // Advance through page 1 -> page 2 -> choice 1
    box.Tick(0.0, 0u, openbof::kInputConfirm, 1u, &bus); // instant reveal page 1
    CHECK(box.State() == DialogueBoxState::WaitPage);
    box.Tick(0.0, 0u, openbof::kInputConfirm, 1u, &bus); // enter page 2
    CHECK(box.CurrentPageIndex() == 1u);
    box.Tick(0.0, 0u, openbof::kInputConfirm, 1u, &bus); // instant reveal page 2 -> Choosing
    REQUIRE(box.State() == DialogueBoxState::Choosing);
    box.Tick(0.0, openbof::kInputDown, openbof::kInputConfirm, 1u, &bus);
    CHECK(!box.Active());
    CHECK(log.picked_choice == 1);
    CHECK(log.finished_choice == 1);
    CHECK(log.dialogue_finished == 1u);

    ChromeDrawBuffer chrome;
    box.Open(req, tokens, &catalog, nullptr);
    box.Tick(0.0, 0u, openbof::kInputConfirm, 1u, nullptr);
    box.Render(chrome, SkinFromIndex(5u, 2u), MakeViewportCanvas(16.0f / 9.0f));
    CHECK(!chrome.quads.empty());
    CHECK(!chrome.labels.empty());
}

TEST_CASE("WindowChrome emits all 8 skins and FieldMenu covers Auto-Sort, Equip delta, Formation, Switch, SkillNotes") {
    ChromeDrawBuffer chrome;
    const ViewportCanvas canvas = MakeViewportCanvas(16.0f / 9.0f);
    for (u8 skin_idx = 0u; skin_idx < kWindowSkinCount; ++skin_idx) {
        chrome.Clear();
        const WindowSkin skin = SkinFromIndex(skin_idx, skin_idx % kWindowBackdropCount);
        CHECK(skin.Index() == skin_idx);
        DrawChromeBackdrop(chrome, skin, 16.0f / 9.0f);
        DrawChromeWindow(chrome, skin, canvas, {20.0f, 20.0f, 120.0f, 80.0f});
        CHECK(chrome.quads.size() >= 10u);
    }

    const GameContent content = MakeSyntheticContent();
    entt::registry reg;
    systems::RegisterStatReactors(reg);
    systems::PartyRoster roster;
    systems::Inventory inv;
    SessionConfig cfg{};
    cfg.party_change = systems::PartyChangeMode::AnywhereJoined;

    const entt::entity ryu = SpawnMember(reg, 0u, "Ryu", 120, 40, 20, true);
    const entt::entity nina = SpawnMember(reg, 1u, "Nina", 90, 60, 12, true);
    const entt::entity garr = SpawnMember(reg, 2u, "Garr", 180, 20, 30, true);
    const entt::entity unjoined = SpawnMember(reg, 3u, "Peco", 150, 25, 22, false);
    REQUIRE(systems::AddPartyMember(roster, ryu, true));
    REQUIRE(systems::AddPartyMember(roster, nina, true));
    REQUIRE(systems::AddPartyMember(roster, garr, false));
    REQUIRE(systems::AddPartyMember(roster, unjoined, false));

    // Unsorted inventory -> Auto-Sort orders by category then id
    (void)systems::AddStack(inv, "item.20"_id, 1);
    (void)systems::AddStack(inv, "item.10"_id, 1);
    (void)systems::AddStack(inv, "item.1"_id, 3);
    FieldMenu::AutoSortInventory(inv, &content);
    REQUIRE(inv.stacks.size() == 3u);
    CHECK(inv.stacks[0].item_id == "item.1"_id);
    CHECK(inv.stacks[1].item_id == "item.10"_id);
    CHECK(inv.stacks[2].item_id == "item.20"_id);

    // Equip 4-stat preview + eligibility
    const auto ryu_delta = FieldMenu::PreviewEquipDelta(reg, ryu, content.items[2], 1u, &content);
    CHECK(ryu_delta.power == 14);
    CHECK(ryu_delta.defense == 0);
    CHECK(ryu_delta.agility == -1);
    CHECK(ryu_delta.intelligence == 2);
    CHECK(ryu_delta.eligible);
    const auto nina_delta = FieldMenu::PreviewEquipDelta(reg, nina, content.items[2], 1u, &content);
    CHECK(!nina_delta.eligible);
    CHECK(!FieldMenu::EquipCatalogItem(reg, nina, inv, content.items[2], "slot.weapon"_id, 1u));
    CHECK(FieldMenu::EquipCatalogItem(reg, ryu, inv, content.items[2], "slot.weapon"_id, 0u));
    CHECK(reg.get<systems::ResolvedAttributes>(ryu).power == 34);

    // Formation presets (6 BOF3 formations)
    FieldMenu menu;
    menu.Open(MenuTab::Formation);
    CHECK(StrView(GetFormationSpec(0u).name) == "Normal");
    CHECK(StrView(GetFormationSpec(1u).name) == "Attack");
    CHECK(StrView(GetFormationSpec(2u).name) == "Defense");
    CHECK(StrView(GetFormationSpec(3u).name) == "Chain");
    CHECK(StrView(GetFormationSpec(4u).name) == "Magic");
    CHECK(StrView(GetFormationSpec(5u).name) == "Refuge");

    // Party Change Anywhere respecting SessionConfig::party_change
    MenuBindings bindings{&reg, &roster, &inv, &content, &cfg, {}, false};
    cfg.party_change = systems::PartyChangeMode::Off;
    menu.SelectTab(MenuTab::Switch);
    (void)menu.Tick(0u, openbof::kInputConfirm, bindings);
    CHECK(roster.active_members[0] == ryu);

    cfg.party_change = systems::PartyChangeMode::AnywhereJoined;
    (void)menu.Tick(0u, openbof::kInputConfirm, bindings); // Swap Ryu <-> Garr (joined)
    CHECK(roster.active_members[0] == garr);
    CHECK(roster.reserve_members[0] == ryu);

    // Cannot swap unjoined member in AnywhereJoined mode
    CHECK(!systems::CanSwapPartyMember(reg, roster, unjoined, systems::PartyChangeMode::AnywhereJoined));
    CHECK(systems::CanSwapPartyMember(reg, roster, unjoined, systems::PartyChangeMode::AnywhereAll));

    // SkillNotes transfer using Skill Ink
    reg.get<MemberProgression>(ryu).learned_enemy_skills.push_back(77u);
    CHECK(!FieldMenu::TransferSkillNote(reg, inv, ryu, nina, 77u, false)); // No ink yet
    (void)systems::AddStack(inv, kSkillInkItemKey, 1);
    CHECK(FieldMenu::TransferSkillNote(reg, inv, ryu, nina, 77u, false));
    CHECK(systems::StackCount(inv, kSkillInkItemKey) == 0);
    CHECK(std::ranges::contains(reg.get<MemberProgression>(nina).learned_enemy_skills, 77u));

    chrome.Clear();
    menu.Render(chrome, canvas, bindings);
    CHECK(!chrome.quads.empty());
}

TEST_CASE("ShopScreen reads GameContent stores and InnService restores party with zenny validation") {
    const GameContent content = MakeSyntheticContent();
    entt::dispatcher bus;
    EventLog log;
    log.Bind(bus);

    systems::Inventory inv;
    inv.currency = 150;
    ShopConfig scfg{};
    scfg.antique_buyer = true;
    scfg.discounts = {.coupons = true, .flier = true, .accepts_flier = true}; // 70% flier wins over 80% coupon

    ShopScreen shop;
    shop.Open(0u, content, scfg, &bus);
    CHECK(log.shop_opened == 1u);
    CHECK(log.shop_store == 0u);
    REQUIRE(shop.Listings().size() == 3u);
    CHECK(shop.Listings()[1].item_id == 10u);
    CHECK(shop.Listings()[1].unit_price == 140); // 200 * 70%

    shop.SetTab(ShopTab::Weapons, content);
    REQUIRE(shop.Listings().size() == 1u);
    CHECK(shop.Listings()[0].item_id == 10u);

    CHECK(shop.BuyItem(10u, 1u, content, inv));
    CHECK(inv.currency == 10);
    CHECK(systems::StackCount(inv, "item.10"_id) == 1);
    CHECK(!shop.BuyItem(10u, 1u, content, inv)); // Insufficient zenny

    // Antique Urn (item 45, cat 0, base 100) sells for 50x at antique buyer
    (void)systems::AddStack(inv, "item.45"_id, 1);
    CHECK(shop.SellItem(45u, 1u, content, inv));
    CHECK(inv.currency == 5010);

    // InnService checks zenny & restores HP/AP/ailments/fatigue
    entt::registry reg;
    systems::RegisterStatReactors(reg);
    systems::PartyRoster roster;
    const entt::entity ryu = SpawnMember(reg, 0u, "Ryu", 120, 40, 20);
    REQUIRE(systems::AddPartyMember(roster, ryu, true));
    reg.get<systems::Vitals>(ryu).hp = 12;
    reg.get<systems::Vitals>(ryu).ap = 2;
    reg.get<systems::PartyCondition>(ryu).status_mask = systems::kStatusAilmentMask;
    reg.get<systems::PartyCondition>(ryu).fatigue = 9;
    reg.emplace<StatusAilments>(ryu, StatusAilments{0x0Fu, {}});

    inv.currency = 10;
    const InnOffer offer{50u, 10u, true}; // 50 + 10*1 = 60
    CHECK(InnService::CalculateCost(offer, roster) == 60u);
    CHECK(InnService::Rest(reg, roster, inv, offer, &bus) == InnOutcome::InsufficientZenny);

    inv.currency = 100;
    u32 paid = 0u;
    CHECK(InnService::Rest(reg, roster, inv, offer, &bus, &paid) == InnOutcome::Rested);
    CHECK(paid == 60u);
    CHECK(inv.currency == 40);
    CHECK(log.inn_rested == 1u);
    CHECK(log.inn_cost == 60u);
    CHECK(reg.get<systems::Vitals>(ryu).hp == 120);
    CHECK(reg.get<systems::Vitals>(ryu).ap == 40);
    CHECK(reg.get<systems::PartyCondition>(ryu).status_mask == 0u);
    CHECK(reg.get<systems::PartyCondition>(ryu).fatigue == 0);
    CHECK(reg.get<StatusAilments>(ryu).mask == 0u);
}

TEST_CASE("CampScene gates outdoor weather indoors and supports walk, rest, talk, and diary triggers") {
    entt::registry reg;
    systems::RegisterStatReactors(reg);
    systems::PartyRoster roster;
    const entt::entity ryu = SpawnMember(reg, 0u, "Ryu", 120, 40, 20);
    const entt::entity rei = SpawnMember(reg, 1u, "Rei", 100, 35, 18);
    reg.get<systems::PartyCondition>(rei).fatigue = 9;
    reg.get<systems::Vitals>(ryu).hp = 10;
    REQUIRE(systems::AddPartyMember(roster, ryu, true));
    REQUIRE(systems::AddPartyMember(roster, rei, true));

    entt::dispatcher bus;
    EventLog log;
    log.Bind(bus);

    CampScene camp;
    camp.Enter(24u, reg, roster, &bus);
    CHECK(camp.IsActive());
    CHECK(log.camp_entered == 1u);

    CampMeshBatch batch{};
    ChromeDrawBuffer hud{};
    camp.BuildRenderBatch(batch, hud, SkinFromIndex(4u, 0u), MakeViewportCanvas(16.0f / 9.0f), reg, roster, 1u, 2u);
    CHECK(batch.environment.interior);
    CHECK(batch.environment.weather_kind == 0u);
    CHECK(batch.environment.weather_intensity == doctest::Approx(0.0f));
    CHECK(!batch.vertices.empty());
    CHECK(batch.sprites.size() == 3u); // tent + leader + 1 companion

    // Rest at bed
    camp.SetLeaderPosition({-2.9f, 0.0f, -1.6f});
    const auto rest = camp.Tick(0.016, 0.0f, 0.0f, openbof::kInputConfirm, reg, roster, 1u);
    CHECK(rest.action == CampAction::Rested);
    CHECK(reg.get<systems::Vitals>(ryu).hp == 120);

    // Talk to fatigued companion
    Vec3 comp_pos{};
    for (const auto& s : camp.Stations()) {
        if (s.kind == CampStationKind::Companion) comp_pos = s.position;
    }
    camp.SetLeaderPosition(comp_pos);
    const auto talk = camp.Tick(0.016, 0.0f, 0.0f, openbof::kInputConfirm, reg, roster, 1u);
    CHECK(talk.action == CampAction::Talked);
    CHECK(talk.dialogue.find("Rei") != Str::npos);

    // Diary trigger
    camp.SetLeaderPosition({0.0f, 0.0f, -2.8f});
    const auto diary = camp.Tick(0.016, 0.0f, 0.0f, openbof::kInputConfirm, reg, roster, 1u);
    CHECK(diary.action == CampAction::OpenDiary);
}

TEST_CASE("WorldMap handles terrain/water movement, pin entry, Fairy Village, Camp, and encounter warning pulse") {
    const GameContent content = MakeSyntheticContent();
    entt::dispatcher bus;
    EventLog log;
    log.Bind(bus);

    WorldMap wm;
    wm.Enter(24u, content.world_map, &bus);
    CHECK(wm.IsActive());
    CHECK(log.world_map_entered == 1u);
    wm.RegisterFairyNode(55u, {20.0f, 20.0f}, "Fairy Village");

    WorldMapRenderBatch batch{};
    ChromeDrawBuffer hud{};
    wm.BuildRenderBatch(batch, hud, SkinFromIndex(1u, 1u), MakeViewportCanvas(16.0f / 9.0f), 1u, 2u);
    CHECK(!batch.environment.interior);
    CHECK(!batch.terrain_vertices.empty());
    CHECK(!batch.water_vertices.empty());
    CHECK(batch.sprites.size() >= 4u);

    // Vehicle passability rules
    CHECK(!WorldMap::IsPassable({1.0f, 1.0f}, TravelVehicle::Walk));
    CHECK(WorldMap::IsPassable({1.0f, 1.0f}, TravelVehicle::Ship));
    CHECK(WorldMap::IsPassable({1.0f, 1.0f}, TravelVehicle::Air));

    // Pin entry emits PortalEntered
    wm.SetPosition({26.0f, 16.0f});
    const auto enter = wm.Tick(0.016, 0.0f, 0.0f, openbof::kInputConfirm, 0.0f, &bus);
    CHECK(enter.action == WorldMapAction::EnterLocation);
    CHECK(enter.target_area == 30u);
    CHECK(log.portal_entered == 1u);
    CHECK(log.portal_target == 30u);

    // Camp trigger
    const auto camp = wm.Tick(0.016, 0.0f, 0.0f, openbof::kInputMenu, 0.0f, &bus);
    CHECK(camp.action == WorldMapAction::EnterCamp);
    CHECK(log.camp_entered == 1u);

    // Fairy Village entry
    wm.SetPosition({20.0f, 20.0f});
    const auto fairy = wm.Tick(0.016, 0.0f, 0.0f, openbof::kInputConfirm, 0.0f, &bus);
    CHECK(fairy.action == WorldMapAction::EnterFairyVillage);
    CHECK(fairy.target_area == 55u);

    // `!` encounter warning pulse then BattleStarted
    bool saw_warn = false;
    bool started = false;
    wm.SetPosition({16.0f, 16.0f});
    for (u32 i = 0u; i < 60u && !started; ++i) {
        const auto step = wm.Tick(0.1, 1.0f, 0.0f, 0u, 1.5f, &bus);
        if (wm.EncounterWarning()) saw_warn = true;
        if (step.action == WorldMapAction::StartEncounter) started = true;
    }
    CHECK(saw_warn);
    CHECK(started);
    CHECK(log.battle_started == 1u);
}

TEST_CASE("SaveSystem round-trips Zstd+CRC32C Save v2 archive and lossless 128 KiB PS1 .mcr card") {
    entt::registry reg;
    systems::RegisterStatReactors(reg);
    GameContext ctx{};
    ctx.session.hero_name = "RyuTest";
    ctx.session.current_area_index = 24u;
    ctx.session.current_area_id = "area024";
    ctx.session.play_seconds = 3725.5;
    ctx.session.return_point = {12u, {4.5f, 9.25f}};
    ctx.session.story.chapter = 2u;
    ctx.session.story.conditions = {0x0201u, 0x0205u};
    ctx.session.story.script_vars = {1, -3, 7, 42};
    ctx.session.config.message_speed = 2u;
    ctx.session.config.window_style = 6u;
    ctx.session.config.party_change = systems::PartyChangeMode::AnywhereAll;
    ctx.flags = {0xDEADBEEFCAFEBABEULL};
    ctx.rng_state = 0x123456789ABCDEF0ULL;
    ctx.inventory.currency = 98765;
    (void)systems::AddStack(ctx.inventory, "item.1"_id, 12);

    const entt::entity ryu = SpawnMember(reg, 0u, "RyuTest", 240, 80, 45, true);
    systems::EnrollMaster(reg, ryu, "master.mygas"_id);
    (void)systems::UnlockGene(reg, ryu, "gene.flame"_id);
    reg.get<MemberProgression>(ryu).learned_enemy_skills = {12u, 44u};
    REQUIRE(systems::AddPartyMember(ctx.party, ryu, true));
    REQUIRE(systems::SetPartyLeader(ctx.party, ryu));

    entt::dispatcher bus;
    EventLog log;
    log.Bind(bus);

    io::SaveArchive archive{};
    archive.profile_id = "test_profile";
    const SaveSnapshot snap = CaptureSnapshot(ctx, reg);
    REQUIRE(SaveToArchive(archive, 3u, snap, &bus).has_value());
    CHECK(log.game_saved == 1u);

    const auto archive_bytes = io::EncodeSaveArchive(archive);
    REQUIRE(archive_bytes.has_value());
    const auto decoded_archive = io::DecodeSaveArchive(*archive_bytes);
    REQUIRE(decoded_archive.has_value());

    const auto previews = ListArchivePreviews(*decoded_archive, 5u);
    REQUIRE(previews.size() == 5u);
    CHECK(previews[3].occupied);
    CHECK(!previews[3].corrupt);
    CHECK(previews[3].hero_name == "RyuTest");
    CHECK(previews[3].area_id == "area024");

    const auto loaded_snap = LoadFromArchive(*decoded_archive, 3u, &bus);
    REQUIRE(loaded_snap.has_value());
    CHECK(log.game_loaded == 1u);

    entt::registry restored_reg;
    GameContext restored_ctx{};
    RestoreSnapshot(*loaded_snap, restored_ctx, restored_reg);
    CHECK(restored_ctx.session.hero_name == "RyuTest");
    CHECK(restored_ctx.session.play_seconds == doctest::Approx(3725.5));
    CHECK(restored_ctx.session.return_point.area_index == 12u);
    CHECK(restored_ctx.session.story.conditions == std::vector<u16>{0x0201u, 0x0205u});
    CHECK(restored_ctx.session.story.script_vars[3] == 42);
    CHECK(restored_ctx.session.config.window_style == 6u);
    CHECK(restored_ctx.inventory.currency == 98765);
    CHECK(systems::StackCount(restored_ctx.inventory, "item.1"_id) == 12);
    REQUIRE(restored_ctx.party.ActiveCount() == 1u);
    const entt::entity r_ryu = restored_ctx.party.leader;
    CHECK(restored_reg.get<systems::MasterApprenticeship>(r_ryu).current_master == "master.mygas"_id);
    CHECK(restored_reg.get<systems::DragonGenes>(r_ryu).unlocked_genes.size() == 1u);
    CHECK(restored_reg.get<MemberProgression>(r_ryu).learned_enemy_skills.size() == 2u);

    // Tampered payload must fail CRC32C check
    auto encoded_payload = EncodeSavePayload(snap);
    REQUIRE(encoded_payload.has_value());
    (*encoded_payload)[encoded_payload->size() - 1u] ^= byte{0x55u};
    const auto bad = DecodeSavePayload(*encoded_payload);
    REQUIRE(!bad.has_value());
    CHECK(bad.error() == SaveError::ChecksumMismatch);

    // Lossless 128 KiB PS1 .mcr memory card round-trip (multi-block payload > 8 KiB)
    std::vector<byte> card = MakeBlankMemoryCard();
    REQUIRE(card.size() == kPs1MemCardSize);
    REQUIRE(ValidateMemoryCard(card));
    std::vector<byte> big_payload(12000u);
    for (usize i = 0u; i < big_payload.size(); ++i) {
        big_payload[i] = byte{static_cast<u8>((i * 37u + 13u) & 0xFFu)};
    }
    const auto head_slot = WriteMemoryCardSave(card, "BASLUS-00422BOF3-01", big_payload, 1u);
    REQUIRE(head_slot.has_value());
    CHECK(*head_slot == 1u);
    const auto slots = ListMemoryCardSlots(card);
    REQUIRE(slots.has_value());
    REQUIRE(slots->size() == 1u);
    CHECK((*slots)[0].blocks.size() == 2u);
    const auto read_back = ReadMemoryCardSave(card, 1u);
    REQUIRE(read_back.has_value());
    CHECK(*read_back == big_payload);

    // Truncated / corrupt cards must be rejected without modifying the buffer
    std::vector<byte> truncated(1024u, byte{0xABu});
    const auto trunc_copy = truncated;
    CHECK(!ValidateMemoryCard(truncated));
    CHECK(!WriteMemoryCardSave(truncated, "TEST", big_payload).has_value());
    CHECK(truncated == trunc_copy);

    auto corrupt_card = card;
    corrupt_card[129u] ^= byte{0xFFu}; // break directory checksum
    const auto corrupt_copy = corrupt_card;
    CHECK(!ValidateMemoryCard(corrupt_card));
    CHECK(!ReadMemoryCardSave(corrupt_card, 1u).has_value());
    CHECK(!WriteMemoryCardSave(corrupt_card, "OVERWRITE", big_payload).has_value());
    CHECK(corrupt_card == corrupt_copy);
}
