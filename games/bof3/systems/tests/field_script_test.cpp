#include <bof3/assets/import/retail_adapter.hpp>
#include <bof3/systems/field/camp_menu.hpp>
#include <bof3/systems/field/camp_scene.hpp>
#include <bof3/systems/field/controller.hpp>
#include <bof3/systems/field/dialogue.hpp>
#include <bof3/systems/field/dialogue_box.hpp>
#include <bof3/systems/field/fairy_village_controller.hpp>
#include <bof3/systems/field/fishing_controller.hpp>
#include <bof3/systems/field/inn_controller.hpp>
#include <bof3/systems/field/shop_controller.hpp>
#include <bof3/systems/script/actor_script_vm.hpp>
#include <bof3/systems/script/setup_stream_vm.hpp>

#include <array>
#include <doctest/doctest.h>
#include <fixtures/test_helpers.hpp>
#include <limits>

namespace {

using namespace ::core;
using ::core::literals::operator""_id;
using namespace bof3;
using namespace bof3::dialogue;
using namespace bof3::field;
using namespace bof3::menu;
using namespace bof3::script;

CharacterId CreateMember(party::PartyRoster& roster, const char* name, i64 hp, i64 max_hp, i64 ap, i64 max_ap) {
    party::Character ch{};
    for (usize i = 0u; name[i] != '\0' && i < CharacterIdentity::kNameCapacity; ++i) ch.identity.name[i] = name[i];
    ch.base = {.max_hp = max_hp, .max_ap = max_ap, .power = 15, .defense = 10, .agility = 12, .intelligence = 14};
    ch.stats = {.max_hp = max_hp, .max_ap = max_ap, .power = 15, .defense = 10, .agility = 12, .intelligence = 14};
    ch.vitals = {.hp = hp, .ap = ap};
    const CharacterId id = roster.CreateCharacter(std::move(ch));
    (void)party::AddPartyMember(roster, id, true);
    return id;
}

sim::PrototypeDb MakeMinigamesCatalog() {
    sim::PrototypeDb db{};
    auto add = [&](const char* cat, const char* id, std::initializer_list<std::pair<const char*, f64>> nums,
                   const char* name = nullptr) {
        sim::PrototypeRecord r{};
        r.category = cat;
        r.id = id;
        for (const auto& [k, v] : nums) r.numbers[k] = v;
        if (name) r.strings["name"] = name;
        db.Upsert(std::move(r));
    };
    add("rod", "46", {{"range", 20}, {"strength", 18}});
    add("lure", "28", {{"family", 1}, {"level", 2}});
    add("fish", "56", {{"max_cm", 60}, {"points", 50}, {"lure_0", 28}});
    add("manillo", "0", {{"item", 101}, {"category", 0}, {"coins", 10}, {"fish_56", 1}});
    add("fishing_spot", "0", {{"fish_56", 3}, {"trade_0", 0}});
    add("fairy", "0", {{"hunting", 3}, {"strength", 4}, {"business", 3}, {"intelligence", 4}}, "Lina");
    add("expedition", "0", {{"item_0", 42}, {"category_0", 0}});
    add("village_gift", "0", {{"threshold", 5}, {"item", 77}, {"category", 0}});
    add("numbers_prize", "0", {{"item", 88}, {"category", 0}});
    return db;
}

TEST_CASE("DialogueBox: tags, tokens, FacialCue, choices, instant UTF-8 wrap, and dt-based pause") {
    DialogueBox box;
    sim::EventBus bus{};
    usize started = 0u;
    i32 ended_choice = -99;
    struct L {
        usize* s;
        i32* c;
        void OnStart(const DialogueStarted&) const noexcept { ++*s; }
        void OnEnd(const DialogueFinished& e) const noexcept { *c = e.choice; }
    } l{&started, &ended_choice};
    auto s1 = bus.Connect<DialogueStarted, &L::OnStart>(l);
    auto s2 = bus.Connect<DialogueFinished, &L::OnEnd>(l);

    box.Open({.area_index = 24u,
              .message_index = 1u,
              .speaker = "Rei",
              .raw_text = "[portrait:4][mood:happy]Hey {hero}! Ready to go?",
              .choices = {"Yes", "No"}},
             {.hero_name = "Ryu", .gene_name = "Whelp"}, &bus);
    bus.Flush();
    CHECK((box.Active() && started == 1u && box.PortraitId() == 4 && box.CurrentMood() == PortraitMood::Happy &&
           box.Speaker() == "Rei"));
    bool mood = false;
    bool syl = false;
    for (u32 i = 0u; i < 60u; ++i) {
        const auto c = box.Tick(1.0 / 30.0, 0u, 0u, &bus);
        mood |= c.mood_changed;
        syl |= c.syllable_pulse;
    }
    CHECK((mood && syl && box.State() == BoxState::WaitPage && box.VisiblePageText() == "Hey Ryu! Ready to go?"));
    (void)box.Tick(1.0 / 30.0, 0u, DialogueBox::kInputConfirm, &bus);
    CHECK(box.State() == BoxState::Choosing);
    (void)box.Tick(1.0 / 30.0, DialogueBox::kInputDown, 0u, &bus);
    (void)box.Tick(1.0 / 30.0, 0u, DialogueBox::kInputConfirm, &bus);
    bus.Flush();
    CHECK((!box.Active() && box.LastChoice() == 1 && ended_choice == 1));

    // Instant UTF-8 wrapping + frame-rate independent pause.
    DialogueBox ubox{};
    DialogueBox pbox{};
    ubox.SetConfig({.max_chars_per_line = 8u, .max_lines_per_page = 3u, .message_speed = 3u});
    ubox.Open({.raw_text = "Café résumé naïve!"});
    (void)ubox.Tick(1.0 / 60.0, 0u, 0u);
    CHECK((ubox.State() == BoxState::WaitPage && ubox.VisiblePageText().find('\xEF') == Str::npos &&
           ubox.VisiblePageText().find("Café") != Str::npos && ubox.VisiblePageText().find("résumé") != Str::npos));

    pbox.SetConfig({.max_chars_per_line = 38u, .max_lines_per_page = 3u, .message_speed = 3u});
    pbox.Open({.raw_text = "Hi[pause:12]Bye"});
    (void)pbox.Tick(1.0 / 60.0, 0u, 0u);
    CHECK(pbox.State() == BoxState::Paused);
    (void)pbox.Tick(0.10, 0u, 0u);
    CHECK(pbox.State() == BoxState::Paused);
    (void)pbox.Tick(0.15, 0u, 0u);
    CHECK(pbox.State() == BoxState::Typing);
    (void)pbox.Tick(1.0 / 60.0, 0u, 0u);
    CHECK((pbox.State() == BoxState::WaitPage && pbox.VisiblePageText() == "HiBye"));
}

TEST_CASE(
    "bof3_menu: CampMenu tabs, 6-slot equip, picker/swap/fail, skill transfer, formation, magic, QuickHeal, config") {
    GameContent content{};
    content.items = {
        Item{.name = "Herb", .id = 1u, .category = 0u, .price = 0, .pwr = 0, .def = 0, .agl = 0, .magnitude = 30u},
        Item{.name = "Vitamin", .id = 7u, .category = 0u, .price = 0, .pwr = 0, .def = 0, .agl = 0, .magnitude = 85u},
        Item{.name = "Antidote", .id = 3u, .category = 0u, .price = 0, .pwr = 0, .def = 0, .agl = 0},
        Item{.name = "Ammonia", .id = 4u, .category = 0u, .price = 0, .pwr = 0, .def = 0, .agl = 0},
        Item{.name = "Iron Blade", .id = 20u, .category = 1u, .price = 0, .pwr = 10, .def = 0, .agl = 0, .slot = 0u},
        Item{.name = "Silver Blade", .id = 21u, .category = 1u, .price = 0, .pwr = 16, .def = 0, .agl = 0, .slot = 0u},
        Item{.name = "Chain Mail", .id = 22u, .category = 2u, .price = 0, .pwr = 0, .def = 12, .agl = 0, .slot = 0u},
        Item{.name = "Nina Rod",
             .id = 77u,
             .category = 1u,
             .price = 0,
             .pwr = 0,
             .def = 0,
             .agl = 0,
             .slot = 0u,
             .eligible = 2u},
    };
    content.abilities.push_back(Ability{.name = "Soin",
                                        .id = 70u,
                                        .cost = 3u,
                                        .power = 40u,
                                        .elements = 0u,
                                        .type = 0u,
                                        .flags = 0u,
                                        .ability_flags = 0u});

    party::PartyRoster roster{};
    const CharacterId ryu = CreateMember(roster, "Ryu", 80, 100, 30, 30);
    const CharacterId nina = CreateMember(roster, "Nina", 0, 80, 20, 40);
    roster.Find(ryu)->identity.character_id = 0u;
    roster.Find(ryu)->ailments = {.mask = 0x80u};
    (void)roster.Find(ryu)->progression.AddEnemySkill(101u);
    (void)roster.Find(ryu)->progression.AddEnemySkill(102u);

    party::Inventory inv{};
    const StrID id_herb = ShopController::ItemStackId(0u, 1u);
    const StrID id_vit = ShopController::ItemStackId(0u, 7u);
    const StrID id_anti = ShopController::ItemStackId(0u, 3u);
    const StrID id_ammo = ShopController::ItemStackId(0u, 4u);
    const StrID id_sw1 = ShopController::ItemStackId(1u, 20u);
    const StrID id_sw2 = ShopController::ItemStackId(1u, 21u);
    const StrID id_mail = ShopController::ItemStackId(2u, 22u);
    const StrID id_rod = ShopController::ItemStackId(1u, 77u);
    party::AddStack(inv, id_herb, 2);
    party::AddStack(inv, id_vit, 1);
    party::AddStack(inv, id_anti, 1);
    party::AddStack(inv, id_ammo, 1);
    party::AddStack(inv, id_sw1, 1);
    party::AddStack(inv, id_sw2, 1);
    party::AddStack(inv, id_mail, 1);
    party::AddStack(inv, id_rod, 1);

    // Lookup + ineligible equip preserves stack.
    CHECK((CampMenu::FindItemByStackId(&content, id_vit)->name == "Vitamin" &&
           CampMenu::FindItemByStackId(&content, "Iron Blade"_id)->id == 20u));
    CHECK_FALSE(CampMenu::EquipItem(roster, ryu, inv, content.items.back(), EquipSlot::Weapon, 1u, &content));
    CHECK(party::StackCount(inv, id_rod) == 1);

    CampMenuConfig cfg{.window_skin = 0u, .message_speed = 1u, .cursor_memory = true};
    CampCursorMemory mem{};
    CampMenuBindings b{.roster = &roster,
                       .inventory = &inv,
                       .content = &content,
                       .config = &cfg,
                       .in_dungeon = true,
                       .cursor_memory = &mem};
    CampMenu menu{};
    menu.Open(CampMenuTab::Item);

    // Cursor memory + L1/R1 tab switching + equip picker reset.
    (void)menu.Tick(sdk::kInputDown, 0u, b);
    (void)menu.Tick(sdk::kInputDown, 0u, b);
    CHECK(menu.SelectedRow() == 2u);
    (void)menu.Tick(0u, sdk::kInputNext, b);
    CHECK(menu.ActiveTab() == CampMenuTab::Equip);
    (void)menu.Tick(0u, sdk::kInputConfirm, b);
    CHECK(menu.IsEquipPickerOpen());
    (void)menu.Tick(0u, sdk::kInputPrevious, b);
    CHECK((menu.ActiveTab() == CampMenuTab::Item && !menu.IsEquipPickerOpen() && menu.SelectedRow() == 2u));

    // Antidote cures Ryu via target select; Ammonia revives Nina; QuickHeal heals Nina.
    (void)menu.Tick(0u, sdk::kInputConfirm, b);
    CHECK(menu.IsItemTargetOpen());
    (void)menu.Tick(0u, sdk::kInputConfirm, b);
    CHECK(roster.Find(ryu)->ailments.mask == 0u);
    (void)menu.Tick(0u, sdk::kInputConfirm, b);
    (void)menu.Tick(sdk::kInputDown, 0u, b);
    (void)menu.Tick(0u, sdk::kInputConfirm, b);
    CHECK(roster.Find(nina)->vitals.hp == 40);
    CHECK((menu.QuickHeal(b) && roster.Find(nina)->vitals.hp == 70));

    // Multi-candidate equip picker swap + Armor equip/unequip + member Left/Right.
    menu.SelectTab(CampMenuTab::Equip);
    (void)menu.Tick(0u, sdk::kInputConfirm, b);
    (void)menu.Tick(sdk::kInputDown, 0u, b);
    (void)menu.Tick(0u, sdk::kInputConfirm, b);
    CHECK((menu.StatusText() == "Equipped Silver Blade." && party::StackCount(inv, id_sw2) == 0 &&
           party::StackCount(inv, id_sw1) == 1));
    (void)menu.Tick(0u, sdk::kInputConfirm, b);
    CHECK((menu.StatusText() == "Equipped Iron Blade." && party::StackCount(inv, id_sw1) == 0 &&
           party::StackCount(inv, id_sw2) == 1));
    menu.SelectEquipSlot(EquipSlot::Armor);
    (void)menu.Tick(0u, sdk::kInputConfirm, b);
    CHECK(menu.StatusText() == "Equipped Chain Mail.");
    (void)menu.Tick(0u, sdk::kInputMenu, b);
    CHECK((menu.StatusText() == "Unequipped Armor." &&
           !roster.Find(ryu)->unique_gear.Find(CampMenu::EquipSlotId(EquipSlot::Armor)).Valid()));
    (void)menu.Tick(0u, sdk::kInputRight, b);
    CHECK(menu.SelectedMemberIndex() == 1u);
    (void)menu.Tick(0u, sdk::kInputLeft, b);
    CHECK(menu.SelectedMemberIndex() == 0u);

    // Skill transfer + Formation + Magic (typed Heal ID 70 + Purify + Revive + Escape) + Config wrap.
    menu.SelectTab(CampMenuTab::Skill);
    (void)menu.Tick(sdk::kInputDown, 0u, b);
    CHECK(menu.SelectedRow() == 1u);
    (void)menu.Tick(sdk::kInputDown, 0u, b);
    CHECK(menu.SelectedRow() == 0u);
    (void)menu.Tick(0u, sdk::kInputConfirm, b);
    CHECK(menu.StatusText() == "Need Skill Ink or recipient.");
    party::AddStack(inv, "item.skill_ink"_id, 1);
    (void)menu.Tick(0u, sdk::kInputConfirm, b);
    CHECK((menu.StatusText() == "Skill transferred." && roster.Find(nina)->progression.HasEnemySkill(101u)));
    (void)menu.Tick(0u, sdk::kInputConfirm, b);
    CHECK(menu.StatusText() == "Already learned.");

    menu.SelectTab(CampMenuTab::Formation);
    (void)menu.Tick(sdk::kInputDown, 0u, b);
    (void)menu.Tick(0u, sdk::kInputConfirm, b);
    CHECK((menu.SelectedFormation() == battle::FormationId::Attack && menu.StatusText() == "Formation set to Attack."));

    menu.SelectTab(CampMenuTab::Magic);
    const i64 hp_before = roster.Find(ryu)->vitals.hp;
    (void)menu.Tick(0u, sdk::kInputConfirm, b);
    CHECK(roster.Find(ryu)->vitals.hp > hp_before);
    (void)menu.Tick(sdk::kInputDown, 0u, b);
    (void)menu.Tick(sdk::kInputDown, 0u, b);
    CHECK(menu.Tick(0u, sdk::kInputConfirm, b) == CampMenuResult::EscapeRequested);

    menu.Open(CampMenuTab::Config);
    (void)menu.Tick(0u, sdk::kInputLeft, b);
    CHECK(cfg.window_skin == 3u);
    (void)menu.Tick(0u, sdk::kInputRight, b);
    CHECK(cfg.window_skin == 0u);
    (void)menu.Tick(sdk::kInputDown, 0u, b);
    (void)menu.Tick(0u, sdk::kInputLeft, b);
    CHECK(cfg.message_speed == 0u);
}

TEST_CASE("bof3_menu: InnController, ShopController (+/-10 & offer_equip), and CampScene EMI/Diary") {
    GameContent content{};
    content.items = {
        Item{.name = "Herb", .id = 1u, .category = 0u, .price = 10, .pwr = 0, .def = 0, .agl = 0},
        Item{.name = "Dirk", .id = 2u, .category = 1u, .price = 25, .pwr = 5, .def = 0, .agl = 0, .slot = 0u}};
    content.stores.push_back({.slots = {{0u, 1u}, {1u, 2u}}});

    party::PartyRoster roster{};
    const CharacterId ryu = CreateMember(roster, "Ryu", 12, 100, 4, 30);
    (void)CreateMember(roster, "Rei", 70, 90, 15, 25);
    roster.Find(ryu)->ailments = {.mask = 0x10u};
    party::Inventory inv{.currency = 150};

    ShopController shop{};
    shop.Open(0u, content, {.offers_equip_on_buy = true});
    shop.Tick(0u, sdk::kInputConfirm, content, inv);
    shop.Tick(0u, sdk::kInputConfirm, content, inv);
    shop.Tick(0u, sdk::kInputNext, content, inv);
    CHECK(shop.Quantity() == 11u);
    shop.Tick(0u, sdk::kInputNext, content, inv);
    CHECK(shop.Quantity() == 15u);
    shop.Tick(0u, sdk::kInputPrevious, content, inv);
    CHECK(shop.Quantity() == 5u);
    shop.Tick(0u, sdk::kInputCancel, content, inv);
    shop.Tick(sdk::kInputDown, 0u, content, inv);
    for (int i = 0; i < 3; ++i) shop.Tick(0u, sdk::kInputConfirm, content, inv);
    CHECK(shop.IsEquipPromptOpen());
    shop.Tick(0u, sdk::kInputConfirm, content, inv, &roster);
    CHECK((!shop.IsEquipPromptOpen() &&
           roster.Find(ryu)->unique_gear.Find(CampMenu::EquipSlotId(EquipSlot::Weapon)).Valid()));
    CHECK((shop.BuyItem(1u, 3u, content, inv) && shop.SellItem(1u, 1u, content, inv) &&
           party::StackCount(inv, ShopController::ItemStackId(0u, 1u)) == 2));

    InnController inn{};
    inn.Open({.base_cost = 40u});
    (void)inn.Tick(sdk::kInputDown, 0u, roster, inv);
    CHECK_FALSE(inn.SelectedYes());
    (void)inn.Tick(sdk::kInputUp, 0u, roster, inv);
    CHECK(inn.SelectedYes());
    CHECK((inn.Tick(0u, sdk::kInputConfirm, roster, inv) == InnOutcome::Rested && inn.Mode() == InnMode::Resting &&
           roster.Find(ryu)->vitals.hp == 100 && roster.Find(ryu)->ailments.mask == 0u));
    (void)inn.Tick(0u, sdk::kInputConfirm, roster, inv);
    CHECK(inn.Mode() == InnMode::Result);

    // CampScene EMI geometry, Master dolls, and Diary slot picker.
    FieldMap emi_camp{};
    MapQuad camp_quad{};
    camp_quad.vertices = {Vec3{-4.0f, 0.0f, -4.0f}, Vec3{4.0f, 0.0f, -4.0f}, Vec3{-4.0f, 0.0f, 4.0f},
                          Vec3{4.0f, 0.0f, 4.0f}};
    emi_camp.geometry.push_back(camp_quad);
    const std::array<MasterDollEntry, 2> dolls{{{1u, "Mygas", 0x5001ULL, true}, {2u, "Bunyan", 0x5002ULL, false}}};
    CampScene camp{};
    camp.Enter(1u, &emi_camp, roster, dolls);
    CampRenderBatch batch{};
    camp.BuildRenderBatch(batch, 0x1001ULL);
    CHECK((camp.HasEmiGeometry() && batch.used_emi_geometry && batch.vertices.size() == 4u &&
           batch.master_doll_count == 2u && batch.environment.interior));

    Vec3 dpos{};
    for (const auto& s : camp.Stations())
        if (s.kind == CampStationKind::DiaryPedestal) dpos = s.position;
    camp.SetLeaderPosition(dpos);
    CHECK((camp.Tick(1.0 / 30.0, 0, 0, sdk::kInputConfirm, roster).action == CampAction::OpenDiary &&
           camp.IsDiaryOpen()));
    (void)camp.Tick(1.0 / 30.0, 0, 0, sdk::kInputDown, roster);
    (void)camp.Tick(1.0 / 30.0, 0, 0, sdk::kInputRight, roster);
    const auto sout = camp.Tick(1.0 / 30.0, 0, 0, sdk::kInputConfirm, roster);
    CHECK((sout.action == CampAction::SaveDiarySlot && sout.diary_slot == 2u && sout.diary_port_index == 1u));
}

TEST_CASE("Minigames: FishingController, FairyVillageController, and optional real-disc hydration") {
    const auto db = MakeMinigamesCatalog();
    const bof3::core::CatalogView view{db};
    sim::EventBus bus{};
    party::Inventory inv{};
    story::PsxPrimEmitter emitter{};

    FishingController fish{};
    fish.HydrateFromCatalog(view);
    REQUIRE((fish.EnterSpot(0u) && fish.SelectTackle(46u, 28u) && fish.Cast(0.75f, 5.0f)));
    CHECK((fish.TriggerTech(1u) == TechRating::Good && fish.TriggerTech(2u) == TechRating::Great &&
           fish.TriggerTech(3u) == TechRating::Tech));
    for (u32 i = 0u; i < 200u && fish.Phase() != FishingPhase::HookedReel; ++i)
        fish.Step({.tech_button = static_cast<u8>((i % 4u) + 1u)}, 0.1f, &bus);
    REQUIRE(fish.Phase() == FishingPhase::HookedReel);
    for (u32 i = 0u; i < 200u && fish.Phase() != FishingPhase::CatchCard; ++i)
        (void)fish.ReelStep(0.08f, fish.Tension() <= 0.72f, fish.Tension() > 0.72f, &bus);
    REQUIRE((fish.Phase() == FishingPhase::CatchCard && fish.LastCatch().valid && fish.LastCatch().new_record &&
             fish.TotalPoints() == 50u));
    fish.OpenManilloShop();
    CHECK((fish.PurchaseManilloTrade(0u, &inv, false) && fish.BagCount(56u) == 0u));
    fish.AddCoins(20u);
    CHECK((fish.PurchaseManilloTrade(0u, &inv, true) && fish.TradesCompleted() == 2u &&
           party::StackCount(inv, ShopController::ItemStackId(0u, 101u)) == 2 &&
           fish.Render(emitter).water_quads == 1u));

    FairyVillageController vil{};
    vil.HydrateFromCatalog(view);
    CHECK((vil.GrowPopulation(4u) == 4u && vil.FairyCount() == 5u && vil.AssignJob(0u, FairyJob::Hunt, 0u, &bus)));
    const u32 f0 = vil.FoodStock();
    vil.StepTicks(2u);
    CHECK(vil.FoodStock() > f0);
    constexpr std::array<VillageRoomKind, 8> kRooms{
        VillageRoomKind::Inn,     VillageRoomKind::WeaponShop, VillageRoomKind::CopyShop, VillageRoomKind::Casino,
        VillageRoomKind::Jukebox, VillageRoomKind::ArtGallery, VillageRoomKind::Scholar,  VillageRoomKind::FortuneGift};
    for (u32 i = 0u; i < 8u; ++i) REQUIRE(vil.BuildRoom(i, kRooms[i]));
    i64 fee = 0;
    CHECK((vil.RestAtInn(0u, &fee) && fee > 0 && !vil.ShopStock(1u).empty()));
    REQUIRE(vil.SubmitCopyOrder(2u, 15u, 200u, 2u));
    vil.StepTicks(2u, &inv);
    CHECK((vil.CollectCopyOrder(2u, &inv).has_value() &&
           party::StackCount(inv, ShopController::ItemStackId(0u, 15u)) == 2));
    CHECK((vil.PlayNumbersGame(3u, 42u, 0u, &inv, 42u).won && vil.SpinSlots(3u, 10u).bet == 10u &&
           vil.SelectJukeboxTrack(4u, 7u) && vil.UnlockArtwork(5u, 3u) && !vil.ConsultScholar(6u).empty()));
    vil.RecordBattles(10u);
    CHECK(vil.ClaimFortuneGift(7u, &inv).has_value());
    REQUIRE(vil.LaunchExpedition(0u, ExpeditionTier::Daytrip, 2u));
    vil.StepTicks(2u, &inv);
    CHECK((vil.ActiveExpeditions()[0].completed && vil.Render(emitter).room_quads == vil.RoomCount()));

    if (const auto src = fixtures::GetEnvOpt("BOF3_DISC")) {
        sim::ContentPackage pkg{};
        Str err{};
        REQUIRE_MESSAGE(engine_load_content(src->c_str(), &pkg, &err), err);
        const bof3::core::CatalogView dview{*std::static_pointer_cast<const GameContent>(pkg.data)};
        FishingController df{};
        df.HydrateFromCatalog(dview);
        FairyVillageController dv{};
        dv.HydrateFromCatalog(dview);
        CHECK((df.SpeciesCount() >= 20u && df.SpotCount() >= 15u && df.EnterSpot(0u) &&
               dv.FairyCount() == kRetailFairyCap && dv.GiftCount() == 20u && dv.NumbersPrizeCount() == 48u));
    }
}

TEST_CASE("Script VMs: SetupStreamVM 21 tests, ActorScriptVM ops/labels/fuel, VM hooks, and bridge elevation") {
    SetupStreamVM svm;
    SetupStreamState ss{.scenario_id = 1u,
                        .scenario_state = 3u,
                        .area_id = 24u,
                        .cell_type = 2u,
                        .leader_id = 0u,
                        .script_vars = {10, 20, 30, 40}};
    ss.scene_flags[5] = ss.scenario_flags[7] = ss.event_flags[9] = ss.party_flags[2] = ss.vital_items[4] =
        ss.genes_found[1] = true;
    CHECK((SetupStreamVM::EvaluateTest(SetupTestId::IsScenarioEqual, 1u, ss) &&
           SetupStreamVM::EvaluateTest(SetupTestId::IsAreaEqual, 24u, ss) &&
           SetupStreamVM::EvaluateTest(SetupTestId::TestSceneFlag, 5u, ss) &&
           SetupStreamVM::EvaluateTest(SetupTestId::IsScriptVar0Equal, 10u, ss) &&
           SetupStreamVM::EvaluateTest(SetupTestId::IsScriptVar3Equal, 40u, ss) &&
           SetupStreamVM::EvaluateTest(SetupTestId::TestScenarioFlag, 7u, ss) &&
           !SetupStreamVM::EvaluateTest(SetupTestId::ReservedSlot10, 0u, ss) &&
           SetupStreamVM::EvaluateTest(SetupTestId::TestEventFlag, 9u, ss) &&
           SetupStreamVM::EvaluateTest(SetupTestId::HasVitalItem, 4u, ss) &&
           SetupStreamVM::EvaluateTest(SetupTestId::IsScenarioAtMost, 2u, ss) &&
           SetupStreamVM::EvaluateTest(SetupTestId::HasPartyFlag, 2u, ss) &&
           SetupStreamVM::EvaluateTest(SetupTestId::IsGeneFound, 1u, ss) &&
           SetupStreamVM::EvaluateTest(SetupTestId::VarSet, 2u, ss) &&
           SetupStreamVM::EvaluateTest(SetupTestId::VarIsEqual, 2u, ss) &&
           SetupStreamVM::EvaluateTest(SetupTestId::VarInc, 0u, ss) && ss.script_vars[0] == 3u &&
           !SetupStreamVM::EvaluateTest(SetupTestId::TestNever, 0u, ss)));

    const auto sres = svm.Execute(std::vector<u8>{0xF0u, 1u, 24u, 1u, 0xAAu, 0xBBu, 0xCCu, 0xFDu, 2u, 0x11u, 0x22u,
                                                  0x33u, 0xFEu, 0xF9u, 2u, 0xFFu},
                                  ss);
    CHECK((sres.records_executed == 1u && sres.records[0].opcode == 1u && sres.final_scenario_id == 2u));

    // ActorScriptVM ops, 4KB label jumps, 0x0A operand skip, turn parity, and ExecVar fuel.
    story::PsxPrimEmitter em;
    ActorScriptHost ah{.prim_emitter = &em};
    ActorScriptState as{.actor_id = 7u};
    const std::vector<u8> code{0x80u, 0x0Du, 5u,    0u,    8u,  0u,  0xB0u, 0x0Bu, 0xC0u, 15u,   0u,
                               0u,    4u,    0xDCu, 0x84u, 10u, 12u, 0x85u, 0x28u, 0xCDu, 0x81u, 0xE5u};
    CHECK((ActorScriptVM::Step(code, as, ah).yielded && em.ActivePaletteFadeCount() == 1u &&
           em.CellGetPalette(5u, 8u).has_value() && ah.camera_target.x == doctest::Approx(10.0f)));
    CHECK((ActorScriptVM::Step(code, as, ah).ended && em.ActivePaletteFadeCount() == 0u));

    std::vector<u8> big(4096u, 0x80u);
    big[0] = 1u;
    big[1] = 0x40u;
    big[2] = 0x10u;
    const usize p10 = 4072u;
    const usize p11 = 4084u;
    const usize p20 = 4090u;
    big[p10] = 0x0Au;
    big[p10 + 1] = 0x10u;
    big[p10 + 2] = 0xA2u;
    big[p10 + 3] = 4u;
    big[p10 + 4] = 4u;
    big[p10 + 5] = 0u;
    big[p10 + 6] = 0x40u;
    big[p10 + 7] = 0x20u;
    big[p10 + 8] = 0x40u;
    big[p10 + 9] = 0x11u;
    big[p11] = 0x0Au;
    big[p11 + 1] = 0x11u;
    big[p11 + 2] = 1u;
    big[p11 + 3] = 0x40u;
    big[p11 + 4] = 0x10u;
    big[p20] = 0x0Au;
    big[p20 + 1] = 0x20u;
    big[p20 + 2] = 0xE5u;
    big[4095] = 0x0Au;
    CHECK((ActorScriptVM::FindLabel(big, 0x10u) == static_cast<u16>(p10 + 2u) &&
           !ActorScriptVM::FindLabel(big, 0x99u).has_value()));
    ActorScriptHost bh{};
    ActorScriptState bs{};
    CHECK((ActorScriptVM::Step(big, bs, bh).ended && bh.vars[0] == 4u && bs.pc == static_cast<u16>(p20 + 2u)));

    const std::vector<u8> op_lbl{1u, 0x40u, 0x42u, 0x0Du, 0x0Au, 0x42u, 0u, 0u, 0x0Au, 0x42u, 0xA0u, 0x77u, 0xE5u};
    CHECK(ActorScriptVM::FindLabel(op_lbl, 0x42u) == 10u);
    ActorScriptState ls{};
    CHECK((ActorScriptVM::Step(op_lbl, ls, bh).ended && bh.vars[0] == 0x77u));

    ActorScriptState ts{};
    ActorScriptState ps{};
    ActorScriptState ws{};
    CHECK((ActorScriptVM::Step(std::vector<u8>{0xC8u, 3u, 0u, 0xE5u}, ts, bh).ended && ts.direction == 3u));
    bool pend = false;
    bool wend = false;
    for (u32 t = 0; t < ActorScriptState::kMaxTurnSteps + 4u && !pend; ++t)
        pend = ActorScriptVM::Step(std::vector<u8>{0xC8u, 1u, 2u, 0xE5u}, ps, bh).ended;
    for (u32 t = 0; t < ActorScriptState::kMaxVarWaitTicks * 2u + 8u && !wend; ++t)
        wend = ActorScriptVM::Step(std::vector<u8>{0xA1u, 0x99u, 0xA3u, 0xE5u}, ws, bh).ended;
    CHECK((pend && ps.direction == 1u && wend));

    // ActorScriptVM + SetupStreamVM hooks.
    u32 custom_hit = 0u;
    u32 sup_se = 0u;
    u32 rec_hit = 0u;
    u32 br_seen = 0u;
    ActorScriptHost hh{};
    hh.hooks.userdata = &custom_hit;
    hh.hooks.on_opcode = [](void* u, Span<const u8> c, u8 op, ActorScriptState& s, ActorScriptHost& h,
                            ActorStepOutcome&) {
        if (op == 0x7Eu) {
            h.vars[0] = c[s.pc + 1u];
            s.pc += 2u;
            ++*static_cast<u32*>(u);
            return ActorHookDecision::Yield;
        }
        return ActorHookDecision::Continue;
    };
    hh.hooks.on_event = [](void*, const ActorScriptEvent& e, ActorScriptHost&) {
        return e.kind == ActorScriptEvent::Kind::PlaySe ? ActorHookDecision::Handled : ActorHookDecision::Continue;
    };
    (void)sup_se;
    ActorScriptState hs{};
    const std::vector<u8> hcode{0xB0u, 7u, 0x7Eu, 0x2Au, 0xB4u, 5u, 0xE5u};
    CHECK((ActorScriptVM::Step(hcode, hs, hh).yielded && custom_hit == 1u && hh.vars[0] == 0x2Au && hh.events.empty()));
    CHECK((ActorScriptVM::Step(hcode, hs, hh).ended && hh.events.size() == 1u && hh.events[0].param_a == 5u));

    struct SCb {
        u32* r;
        u32* b;
        u8 ns{};
    } scb{&rec_hit, &br_seen};
    svm.SetHooks({.userdata = &scb,
                  .on_record =
                      [](void* u, const SetupRecord& r, SetupStreamState& s) {
                          if (r.opcode == 0x20u) {
                              ++*static_cast<SCb*>(u)->r;
                              s.script_vars[1] = r.payload[0];
                              return SetupHookDecision::Handled;
                          }
                          return SetupHookDecision::Continue;
                      },
                  .on_branch = [](void* u, u8, u8, bool, const SetupStreamState&) { ++*static_cast<SCb*>(u)->b; },
                  .on_scenario_change = [](void* u, u8, u8 n, SetupStreamState&) { static_cast<SCb*>(u)->ns = n; }});
    SetupStreamState hss{.scenario_id = 3u};
    const auto hres = svm.Execute(
        std::vector<u8>{0xF0u, 0u, 3u, 0x20u, 0x55u, 0u, 0u, 0x10u, 1u, 2u, 3u, 0xF9u, 7u, 0xFEu, 0xFFu}, hss);
    CHECK((hres.records_executed == 2u && hres.records.size() == 1u && hss.script_vars[1] == 0x55u && rec_hit == 1u &&
           br_seen == 1u && scb.ns == 7u));

    // Bridge elevation heights.
    FieldMap bm{};
    bm.width = 4u;
    bm.height = 4u;
    bm.corner_heights.assign(16u, {0, 0, 0, 0});
    bm.lifted_corner_heights.assign(16u, {0, 0, 0, 0});
    bm.lifted_corner_heights[5u] = {2, 2, 2, 2};
    CHECK((FieldController::SampleWalkmeshHeight(bm, 1.5, 1.5, 0.1) == doctest::Approx(0.0) &&
           FieldController::SampleWalkmeshHeight(bm, 1.5, 1.5, 1.8) == doctest::Approx(2.0) &&
           FieldController::SampleCellHeightFixed(bm, 1, 1, 0) == 0 &&
           FieldController::SampleCellHeightFixed(bm, 1, 1, 240) == 256));
}

TEST_CASE("Bounds & softlock guards (#4124): FairyVillageController and DialogueRunner") {
    FairyVillageController vil{};
    REQUIRE(vil.GrowPopulation(2u) == 2u);
    CHECK_FALSE(vil.AssignJob(0u, FairyJob::RoomWork, 128u));
    CHECK_FALSE(vil.BuildRoom(128u, VillageRoomKind::Inn));
    CHECK_FALSE(vil.LaunchExpedition(0u, static_cast<ExpeditionTier>(9u), 2u));

    // Bounded population growth and tick stepping prevent runaway/softlock loops.
    const u32 capped_added = vil.GrowPopulation(1'000'000u);
    CHECK((capped_added > 0u && capped_added <= 256u));
    vil.StepTicks(1'000'000u);
    CHECK(vil.FairyCount() == 2u + capped_added);

    // Cyclic dialogue branch graph terminates via kMaxEvalSteps even with max_branch_steps == UINT32_MAX.
    DialogueStory story{};
    story.id = "cyclic_guard";
    story.initial = "loop";
    DialogueNode loop_node{};
    loop_node.id = "loop";
    DialogueBranch branch{};
    DialogueBranchEdge edge{};
    edge.target = "loop";
    branch.edges.push_back(std::move(edge));
    loop_node.body = std::move(branch);
    story.nodes.push_back(std::move(loop_node));

    DialogueContext ctx{};
    ctx.max_branch_steps = std::numeric_limits<u32>::max();
    DialogueRunner runner{story, ctx};
    CHECK_FALSE(runner.Start());
    const auto cur = runner.Cursor();
    CHECK((cur.status == DialogueStatus::Blocked && cur.blocked == DialogueBlock::BranchStepLimit));
}

TEST_CASE("W2-B: SetupStreamVM decoded records and unified 18-bit found_genes bitmask") {
    SetupStreamVM svm{};
    SetupStreamState st{};
    u32 gene_mask = 0u;
    gene_mask = SetFoundGeneBit(gene_mask, 0u);
    gene_mask = SetFoundGeneBit(gene_mask, 5u);
    gene_mask = SetFoundGeneBit(gene_mask, 17u);
    gene_mask = SetFoundGeneBit(gene_mask, 18u); // Out-of-range retail gene bit ignored.
    CHECK((TestFoundGeneBit(gene_mask, 0u) && TestFoundGeneBit(gene_mask, 5u) && TestFoundGeneBit(gene_mask, 17u) &&
           !TestFoundGeneBit(gene_mask, 18u) && !TestFoundGeneBit(gene_mask, 3u)));

    SyncFoundGenesMaskToSetupState(gene_mask, st);
    CHECK((ExtractFoundGenesMaskFromSetupState(st) == gene_mask &&
           SetupStreamVM::EvaluateTest(SetupTestId::IsGeneFound, 5u, st) &&
           !SetupStreamVM::EvaluateTest(SetupTestId::IsGeneFound, 4u, st)));

    // Execute retail-length area setup stream gated on IsGeneFound(5) across major record families.
    std::vector<u8> stream{0xF0u, 16u, 5u}; // If IsGeneFound(5)
    // 0x83: EntityBlocker (12 bytes total: op + 11 payload) at (6.5, 9.0), dir=3, scene_record=0x0102
    const std::array<u8, 12u> blocker{0x83u, 0x01u, 0x02u, 0x00u, 0x01u, 6u, 0x00u, 9u, 0u, 0u, 0u, 0u};
    stream.insert(stream.end(), blocker.begin(), blocker.end());
    // 0x91: EntitySearchSpot (13 bytes total: op + 12 payload) at (7.0, 8.5), flag=12, item=4, cat=0
    const std::array<u8, 13u> spot{0x91u, 0x00u, 0x05u, 0x00u, 0x00u, 7u, 0x01u, 8u, 12u, 4u, 0u, 0u, 1u};
    stream.insert(stream.end(), spot.begin(), spot.end());
    // 0xC0: ScrollRoute (2 bytes total: op + route_id=9)
    stream.push_back(0xC0u);
    stream.push_back(9u);
    // 0xD0: EntityCallback message_id=0x0007 (4 bytes total)
    stream.insert(stream.end(), {0xD0u, 0x00u, 0x00u, 0x07u});
    // 0xD0: EntityCallback callback_index=3 (4 bytes total)
    stream.insert(stream.end(), {0xD0u, 0x01u, 0x00u, 0x03u});
    // 0xE5: StagedActor (7 bytes total) at (4.5, 5.5), actor_type=2, link_slot=1
    stream.insert(stream.end(), {0xE5u, 2u, 1u, 4u, 1u, 5u, 1u});
    stream.push_back(0xFEu); // EndIf
    stream.push_back(0xFFu); // EndStream

    const auto res = svm.Execute(stream, st);
    REQUIRE(res.decoded.size() == 6u);
    CHECK((res.decoded[0].kind == SetupRecordKind::EntityBlocker && res.decoded[0].blocks_walk &&
           res.decoded[0].direction == 3u && res.decoded[0].position.x == doctest::Approx(6.5f) &&
           res.decoded[0].position.y == doctest::Approx(9.0f)));
    CHECK((res.decoded[1].kind == SetupRecordKind::EntitySearchSpot && res.decoded[1].search_flag_bit == 12u &&
           res.decoded[1].reward_item_id == 4u && res.decoded[1].position.x == doctest::Approx(7.0f) &&
           res.decoded[1].position.y == doctest::Approx(8.5f)));
    CHECK((res.decoded[2].kind == SetupRecordKind::ScrollRoute && res.decoded[2].route_id == 9u));
    CHECK((res.decoded[3].kind == SetupRecordKind::EntityCallback && res.decoded[3].sets_message_id &&
           res.decoded[3].message_id == 7u && !res.decoded[3].sets_callback));
    CHECK((res.decoded[4].kind == SetupRecordKind::EntityCallback && res.decoded[4].sets_callback &&
           res.decoded[4].callback_index == 3u && !res.decoded[4].sets_message_id));
    CHECK((res.decoded[5].kind == SetupRecordKind::StagedActor && res.decoded[5].actor_type == 2u &&
           res.decoded[5].position.x == doctest::Approx(4.5f) && res.decoded[5].position.y == doctest::Approx(5.5f)));
}

TEST_CASE("W2-B: ActorScriptVM extended events (ShowBattlers, SnapParty, MoveParty, fades, helper, palettes)") {
    story::PsxPrimEmitter emitter{};
    ActorScriptHost host{.prim_emitter = &emitter};
    ActorScriptState state{.actor_id = 4u, .position = Vec3{2.0f, 0.0f, 3.0f}};

    const std::vector<u8> code{
        0x0Cu, 1u,                                           // kOpFlowShowBattlers(1)
        0x84u, 10u,   14u,                                   // kOpStageSetTarget(10, 14)
        0xD0u,                                               // kOpWaitSnapParty -> SnapParty(10, 14)
        0x82u,                                               // kOpStageFadeWhite -> FadeWhite
        0x83u,                                               // kOpStageFadeBlack -> FadeBlack
        0x8Cu, 5u,                                           // kOpStageSpawnAt(5) -> SpawnHelper(5)
        0xDCu,                                               // kOpWaitSetCellPal -> SetCellPalette(2, 3)
        0xDDu,                                               // kOpWaitClrCellPal -> ClearCellPalette(2, 3)
        0xD4u, 0x01u, 0x00u, 0x02u, 0x00u, 0x00u, 0x00u, 1u, // kOpMovePartySlot (1 tick -> MoveParty)
        0xE5u,                                               // kOpCtrlEndScript
    };
    ActorStepOutcome out{};
    for (u32 step = 0u; step < 8u && !out.ended; ++step) {
        out = ActorScriptVM::Step(code, state, host);
    }
    CHECK(out.ended);
    bool saw_battlers = false;
    bool saw_snap = false;
    bool saw_move = false;
    bool saw_white = false;
    bool saw_black = false;
    bool saw_helper = false;
    bool saw_set_pal = false;
    bool saw_clr_pal = false;
    for (const auto& ev : host.events) {
        if (ev.kind == ActorScriptEvent::Kind::ShowBattlers && ev.param_a == 1u) saw_battlers = true;
        if (ev.kind == ActorScriptEvent::Kind::SnapParty && ev.target_pos.x == doctest::Approx(10.0f) &&
            ev.target_pos.z == doctest::Approx(14.0f)) {
            saw_snap = true;
        }
        if (ev.kind == ActorScriptEvent::Kind::MoveParty && ev.param_a == 1u) saw_move = true;
        if (ev.kind == ActorScriptEvent::Kind::FadeWhite) saw_white = true;
        if (ev.kind == ActorScriptEvent::Kind::FadeBlack) saw_black = true;
        if (ev.kind == ActorScriptEvent::Kind::SpawnHelper && ev.param_a == 5u) saw_helper = true;
        if (ev.kind == ActorScriptEvent::Kind::SetCellPalette && ev.param_a == 2u && ev.param_b == 3u) {
            saw_set_pal = true;
        }
        if (ev.kind == ActorScriptEvent::Kind::ClearCellPalette && ev.param_a == 2u && ev.param_b == 3u) {
            saw_clr_pal = true;
        }
    }
    CHECK((saw_battlers && saw_snap && saw_move && saw_white && saw_black && saw_helper && saw_set_pal && saw_clr_pal));
}

TEST_CASE("W2-B: DialogueBox retail message opcodes and SaveBrowserScene choice hookup") {
    // Decode retail byte stream covering Box, Style, SE, Color, Shake, Insert, Goto(leader), Page, Var, Choice.
    const std::vector<u8> raw_stream{
        0x0Cu, 1u,                      // kRetailOpBox(1 = bottom)
        0x0Fu, 2u,                      // kRetailOpStyle(2)
        0x0Au, 9u,                      // kRetailOpSe(9)
        0x05u, 3u,                      // kRetailOpColor(3)
        0x0Du,                          // kRetailOpOffset (shake on)
        0x04u, 0u,                      // kRetailOpInsert(0 -> {hero_name})
        0xFFu, 0x8Bu, 0xFFu,            // " + "
        0x03u,                          // kRetailOpGoto -> {leader}
        0x06u,                          // kRetailOpNoColor
        0x0Eu,                          // kRetailOpCursor (shake off)
        0x02u,                          // kRetailOpPage (hard page break)
        0x07u, 0u,    0xFFu, 0x07u, 1u, // {item} {number}
        0x14u, 0u,    0x0Cu, 2u,        // kRetailOpChoice + kRetailOpBox(2 choices)
        'Y',   'e',   's',   0x00u,     // Choice 0
        'N',   'o',   0x00u,            // Choice 1
    };
    std::vector<Str> decoded_choices{};
    const Str decoded = DialogueBox::DecodeRetailMessageStream(raw_stream, &decoded_choices);
    REQUIRE(decoded_choices.size() == 2u);
    CHECK((decoded_choices[0] == "Yes" && decoded_choices[1] == "No"));

    DialogueBox box{};
    box.SetConfig({.max_chars_per_line = 38u, .max_lines_per_page = 3u, .message_speed = 3u});
    box.Open(
        {.raw_text = decoded, .choices = decoded_choices},
        {.hero_name = "Ryu", .gene_name = "Flame", .leader_name = "Nina", .item_name = "Herb", .number_text = "42"});
    (void)box.Tick(1.0 / 30.0, 0u, 0u);
    CHECK((box.PageCount() == 2u && box.VisiblePageText() == "Ryu + Nina" && box.PanelPlacement() == 1u));
    std::vector<MessageOpcodeEvent> evs{};
    box.DrainOpcodeEvents(evs);
    bool saw_se = false;
    bool saw_color = false;
    bool saw_style = false;
    for (const auto& ev : evs) {
        if (ev.kind == MessageOpcodeKind::PlaySe && ev.param_a == 9u) saw_se = true;
        if (ev.kind == MessageOpcodeKind::SetColor && ev.param_a == 3u) saw_color = true;
        if (ev.kind == MessageOpcodeKind::SetStyle && ev.param_a == 2u) saw_style = true;
    }
    CHECK((saw_se && saw_color && saw_style));

    // Advance to page 2 and verify expanded tokens.
    (void)box.Tick(1.0 / 30.0, 0u, DialogueBox::kInputConfirm);
    (void)box.Tick(1.0 / 30.0, 0u, 0u);
    CHECK(box.VisiblePageText() == "Herb 42");

    // Opcode-driven SaveBrowserScene hookup: emits OpenSaveBrowser on choice 0 confirm, never on choice 1 cancel.
    DialogueBox save_box{};
    save_box.SetConfig({.max_chars_per_line = 38u, .max_lines_per_page = 3u, .message_speed = 3u});
    save_box.Open({.raw_text = "[save:3:1]Record your adventure?", .choices = {"Yes", "No"}});
    CHECK(save_box.HasPendingSaveBrowser());
    (void)save_box.Tick(1.0 / 30.0, 0u, 0u);
    (void)save_box.Tick(1.0 / 30.0, 0u, DialogueBox::kInputConfirm);
    CHECK(save_box.State() == BoxState::Choosing);
    (void)save_box.Tick(1.0 / 30.0, 0u, DialogueBox::kInputConfirm);
    std::vector<MessageOpcodeEvent> save_evs{};
    save_box.DrainOpcodeEvents(save_evs);
    CHECK((!save_box.Active() && save_evs.size() == 1u && save_evs[0].kind == MessageOpcodeKind::OpenSaveBrowser &&
           save_evs[0].param_a == 3u && save_evs[0].param_b == 1u));

    DialogueBox decline_box{};
    decline_box.SetConfig({.max_chars_per_line = 38u, .max_lines_per_page = 3u, .message_speed = 3u});
    decline_box.Open({.raw_text = "[save:2:0]Record your adventure?", .choices = {"Yes", "No"}});
    (void)decline_box.Tick(1.0 / 30.0, 0u, 0u);
    (void)decline_box.Tick(1.0 / 30.0, 0u, DialogueBox::kInputConfirm);
    (void)decline_box.Tick(1.0 / 30.0, DialogueBox::kInputDown, 0u);
    (void)decline_box.Tick(1.0 / 30.0, 0u, DialogueBox::kInputConfirm);
    std::vector<MessageOpcodeEvent> decline_evs{};
    decline_box.DrainOpcodeEvents(decline_evs);
    CHECK((!decline_box.Active() && decline_box.LastChoice() == 1 && decline_evs.empty()));
}

TEST_CASE("W2-B: Warp half_extent AABB, dynamic NPC collision blocking, and TeleportLeader") {
    // Warp AABB bounds (horizontal 4-tile portal, vertical 3-tile portal, zero-extent circular fallback).
    Placement horiz{};
    horiz.kind = PlacementKind::Warp;
    horiz.position = {5.0f, 2.0f};
    horiz.half_extent = {2.0f, 0.5f};
    CHECK((FieldController::IsPointInWarpTrigger({3.1f, 2.0f}, horiz) &&
           FieldController::IsPointInWarpTrigger({6.9f, 2.0f}, horiz) &&
           !FieldController::IsPointInWarpTrigger({7.2f, 2.0f}, horiz) &&
           !FieldController::IsPointInWarpTrigger({5.0f, 2.7f}, horiz)));

    Placement vert{};
    vert.kind = PlacementKind::Warp;
    vert.position = {1.5f, 5.0f};
    vert.half_extent = {0.5f, 1.5f};
    CHECK((FieldController::IsPointInWarpTrigger({1.5f, 6.4f}, vert) &&
           !FieldController::IsPointInWarpTrigger({1.5f, 6.7f}, vert)));

    Placement point_warp{};
    point_warp.kind = PlacementKind::Warp;
    point_warp.position = {4.0f, 4.0f};
    point_warp.half_extent = {0.0f, 0.0f};
    CHECK((FieldController::IsPointInWarpTrigger({4.5f, 4.0f}, point_warp) &&
           !FieldController::IsPointInWarpTrigger({5.0f, 4.0f}, point_warp)));

    // Dynamic NPC collision blocking overrides stale static positions and blocks live positions.
    FieldMap map{};
    map.width = 10u;
    map.height = 10u;
    map.cell_flags.assign(100u, CellFlags::None);
    map.cell_codes.assign(100u, 0u);
    map.corner_heights.assign(100u, {0.0f, 0.0f, 0.0f, 0.0f});
    Placement npc{};
    npc.id = 42u;
    npc.kind = PlacementKind::Actor;
    npc.position = {4.5f, 4.5f};
    npc.blocks_walk = true;
    map.placements.push_back(npc);

    FieldController retail_ctrl{0x1234ULL, sim::RngMode::Original, bof3::core::PrecisionPolicy::Retail()};
    retail_ctrl.LoadArea(map, {3.5f, 0.0f, 4.5f}, 3u);
    // NPC moved dynamically from (4.5, 4.5) -> (6.5, 4.5): old cell (4,4) must now be walkable.
    const std::array<DynamicBlocker, 1> moved{
        {{.position = {6.5f, 4.5f}, .radius = 0.4f, .placement_id = 42u, .active = true}}};
    retail_ctrl.SetDynamicBlockers(moved);
    const auto r_old = retail_ctrl.Tick(map, {.move_x = 1});
    CHECK(r_old.moved);

    // Teleport right next to the live NPC cell (5.5, 4.5) and attempt to walk east into (6.5, 4.5).
    retail_ctrl.TeleportLeader(map, {5.5f, 0.0f, 4.5f});
    const auto r_blocked = retail_ctrl.Tick(map, {.move_x = 1});
    CHECK((!r_blocked.moved && r_blocked.walk_action == WalkStep::Action::Blocked));
    CHECK_FALSE(retail_ctrl.TryPushRock(map, {5.5f, 4.5f}, 3u, 0));

    // Hiding the NPC clears collision immediately.
    const std::array<DynamicBlocker, 1> hidden{
        {{.position = {6.5f, 4.5f}, .radius = 0.4f, .placement_id = 42u, .active = false}}};
    retail_ctrl.SetDynamicBlockers(hidden);
    const auto r_unblocked = retail_ctrl.Tick(map, {.move_x = 1});
    CHECK((r_unblocked.moved && retail_ctrl.TryPushRock(map, {5.5f, 4.5f}, 3u, 0)));

    // ModernContinuous mode also pushes circle out of active dynamic blocker.
    FieldController modern_ctrl{0x1234ULL, sim::RngMode::Original, bof3::core::PrecisionPolicy::Modern()};
    modern_ctrl.LoadArea(map, {5.5f, 0.0f, 4.5f}, 3u);
    modern_ctrl.SetDynamicBlockers(moved);
    for (u32 i = 0u; i < 20u; ++i) (void)modern_ctrl.Tick(map, {.analog_x = 1.0f});
    CHECK(modern_ctrl.Leader().position.x < 6.0f);
}

TEST_CASE("W2-B: PersonalActionHitResult for all 7 characters (Ryu, Rei, Teepo, Nina, Momo, Peco, Garr)") {
    const auto make_open_map = []() {
        FieldMap m{};
        m.width = 12u;
        m.height = 12u;
        m.cell_flags.assign(144u, CellFlags::None);
        m.cell_codes.assign(144u, 0u);
        m.corner_heights.assign(144u, {0.0f, 0.0f, 0.0f, 0.0f});
        return m;
    };
    const auto run_action = [](FieldController& ctrl, const FieldMap& area, u32 max_ticks = 20u) {
        std::vector<PersonalActionHitResult> all{};
        for (u32 t = 0u; t < max_ticks; ++t) {
            const auto rep = ctrl.Tick(area, {.personal_action = (t == 0u)});
            all.insert(all.end(), rep.personal_hits.begin(), rep.personal_hits.end());
            if (!all.empty()) break;
        }
        return all;
    };

    // 1. Ryu (RyuSlash): slashes destructible target & triggers switch.
    {
        FieldMap m = make_open_map();
        Placement target{};
        target.id = 101u;
        target.kind = PlacementKind::Actor;
        target.position = {5.5f, 4.5f};
        target.blocks_walk = true;
        target.value = 1u;
        m.placements.push_back(target);
        FieldController ctrl{};
        const std::array<CharacterForm, 1> party{CharacterForm::RyuAdult};
        ctrl.SetParty(party);
        ctrl.LoadArea(m, {4.5f, 0.0f, 4.5f}, 3u);
        const auto hits = run_action(ctrl, m);
        REQUIRE(!hits.empty());
        CHECK((hits[0].kind == PersonalEntityKind::RyuSlash && hits[0].slashed_target && hits[0].triggered_switch &&
               hits[0].hit_placement_id == 101u));
    }

    // 2. Rei (ReiLockpick): unlocks chest and unlocks locked warp door.
    {
        FieldMap m = make_open_map();
        Placement chest{};
        chest.id = 201u;
        chest.kind = PlacementKind::Chest;
        chest.position = {5.5f, 4.5f};
        m.placements.push_back(chest);
        FieldController ctrl{};
        const std::array<CharacterForm, 1> party{CharacterForm::Rei};
        ctrl.SetParty(party);
        ctrl.LoadArea(m, {4.5f, 0.0f, 4.5f}, 3u);
        const auto chest_hits = run_action(ctrl, m);
        REQUIRE(!chest_hits.empty());
        CHECK((chest_hits[0].kind == PersonalEntityKind::ReiLockpick && chest_hits[0].unlocked_chest &&
               chest_hits[0].hit_placement_id == 201u));

        FieldMap dm = make_open_map();
        Placement door{};
        door.id = 202u;
        door.kind = PlacementKind::Warp;
        door.position = {5.5f, 4.5f};
        door.blocks_walk = true;
        dm.placements.push_back(door);
        ctrl.LoadArea(dm, {4.5f, 0.0f, 4.5f}, 3u);
        const auto door_hits = run_action(ctrl, dm);
        REQUIRE(!door_hits.empty());
        CHECK((door_hits[0].kind == PersonalEntityKind::ReiLockpick && door_hits[0].unlocked_door &&
               door_hits[0].hit_placement_id == 202u));
    }

    // 3. Teepo (TeepoKick): kicks target & switch.
    {
        FieldMap m = make_open_map();
        Placement crate{};
        crate.id = 301u;
        crate.kind = PlacementKind::Actor;
        crate.position = {5.5f, 4.5f};
        crate.blocks_walk = true;
        m.placements.push_back(crate);
        FieldController ctrl{};
        const std::array<CharacterForm, 1> party{CharacterForm::Teepo};
        ctrl.SetParty(party);
        ctrl.LoadArea(m, {4.5f, 0.0f, 4.5f}, 3u);
        const auto hits = run_action(ctrl, m);
        REQUIRE(!hits.empty());
        CHECK((hits[0].kind == PersonalEntityKind::TeepoKick && hits[0].kicked_target &&
               hits[0].hit_placement_id == 301u));
    }

    // 4. Nina (NinaWing): calls birds at roost decoration spot.
    {
        FieldMap m = make_open_map();
        Placement roost{};
        roost.id = 401u;
        roost.kind = PlacementKind::Decoration;
        roost.position = {5.5f, 4.5f};
        roost.value = 1u;
        m.placements.push_back(roost);
        FieldController ctrl{};
        const std::array<CharacterForm, 1> party{CharacterForm::NinaAdult};
        ctrl.SetParty(party);
        ctrl.LoadArea(m, {4.5f, 0.0f, 4.5f}, 3u);
        const auto hits = run_action(ctrl, m);
        REQUIRE(!hits.empty());
        CHECK(
            (hits[0].kind == PersonalEntityKind::NinaWing && hits[0].called_birds && hits[0].hit_placement_id == 401u));
    }

    // 5. Momo (MomoCannon): projectile travels across tiles and blasts distant cracked obstacle.
    {
        FieldMap m = make_open_map();
        Placement cracked{};
        cracked.id = 501u;
        cracked.kind = PlacementKind::Actor;
        cracked.position = {7.5f, 4.5f};
        cracked.blocks_walk = true;
        m.placements.push_back(cracked);
        FieldController ctrl{};
        const std::array<CharacterForm, 1> party{CharacterForm::Momo};
        ctrl.SetParty(party);
        ctrl.LoadArea(m, {4.5f, 0.0f, 4.5f}, 3u);
        const auto hits = run_action(ctrl, m, 24u);
        REQUIRE(!hits.empty());
        CHECK((hits[0].kind == PersonalEntityKind::MomoCannon && hits[0].blasted_target &&
               hits[0].hit_placement_id == 501u));
    }

    // 6. Peco (PecoHeadbutt): headbutts & pushes rock.
    {
        FieldMap m = make_open_map();
        Placement rock{};
        rock.id = 601u;
        rock.kind = PlacementKind::Actor;
        rock.position = {5.5f, 4.5f};
        rock.blocks_walk = true;
        m.placements.push_back(rock);
        FieldController ctrl{};
        const std::array<CharacterForm, 1> party{CharacterForm::Peco};
        ctrl.SetParty(party);
        ctrl.LoadArea(m, {4.5f, 0.0f, 4.5f}, 3u);
        const auto hits = run_action(ctrl, m);
        REQUIRE(!hits.empty());
        CHECK((hits[0].kind == PersonalEntityKind::PecoHeadbutt && hits[0].headbutted_target && hits[0].pushed_rock &&
               hits[0].hit_placement_id == 601u));
    }

    // 7. Garr (GarrPush): pushes heavy rock & presses heavy switch.
    {
        FieldMap m = make_open_map();
        Placement pillar{};
        pillar.id = 701u;
        pillar.kind = PlacementKind::Actor;
        pillar.position = {5.5f, 4.5f};
        pillar.blocks_walk = true;
        pillar.value = 1u;
        m.placements.push_back(pillar);
        FieldController ctrl{};
        const std::array<CharacterForm, 1> party{CharacterForm::Garr};
        ctrl.SetParty(party);
        ctrl.LoadArea(m, {4.5f, 0.0f, 4.5f}, 3u);
        const auto hits = run_action(ctrl, m);
        REQUIRE(!hits.empty());
        CHECK((hits[0].kind == PersonalEntityKind::GarrPush && hits[0].pushed_rock && hits[0].triggered_switch &&
               hits[0].hit_placement_id == 701u));
    }
}

} // namespace
