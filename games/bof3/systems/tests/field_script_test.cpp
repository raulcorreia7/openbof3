#include <bof3/assets/import/retail_adapter.hpp>
#include <bof3/systems/field/camp_menu.hpp>
#include <bof3/systems/field/camp_scene.hpp>
#include <bof3/systems/field/controller.hpp>
#include <bof3/systems/field/dialogue_box.hpp>
#include <bof3/systems/field/fairy_village_controller.hpp>
#include <bof3/systems/field/fishing_controller.hpp>
#include <bof3/systems/field/inn_controller.hpp>
#include <bof3/systems/field/menu_overlay_helpers.hpp>
#include <bof3/systems/field/shop_controller.hpp>
#include <bof3/systems/script/actor_script_vm.hpp>
#include <bof3/systems/script/setup_stream_vm.hpp>

#include <array>
#include <cstdlib>
#include <doctest/doctest.h>

namespace {

using namespace ::core;
using namespace bof3;
using namespace bof3::dialogue;
using namespace bof3::field;
using namespace bof3::menu;
using namespace bof3::script;

CharacterId CreateMember(party::PartyRoster& roster, const char* name, i64 hp, i64 max_hp, i64 ap, i64 max_ap) {
    party::Character ch{};
    for (usize i = 0u; name[i] != '\0' && i < CharacterIdentity::kNameCapacity; ++i) {
        ch.identity.name[i] = name[i];
    }
    ch.base = party::BaseAttributes{
        .max_hp = max_hp,
        .max_ap = max_ap,
        .power = 15,
        .defense = 10,
        .agility = 12,
        .intelligence = 14,
    };
    ch.stats = party::ResolvedAttributes{
        .max_hp = max_hp,
        .max_ap = max_ap,
        .power = 15,
        .defense = 10,
        .agility = 12,
        .intelligence = 14,
    };
    ch.vitals = party::Vitals{.hp = hp, .ap = ap};
    const CharacterId id = roster.CreateCharacter(std::move(ch));
    (void)party::AddPartyMember(roster, id, true);
    return id;
}

sim::PrototypeDb MakeUnitMinigamesCatalog() {
    sim::PrototypeDb db{};
    const auto make_rec = [](const char* cat, const char* id) {
        sim::PrototypeRecord r{};
        r.category = cat;
        r.id = id;
        return r;
    };

    auto rod = make_rec("rod", "46");
    rod.numbers["range"] = 20.0;
    rod.numbers["strength"] = 18.0;
    db.Upsert(std::move(rod));

    auto lure = make_rec("lure", "28");
    lure.numbers["family"] = 1.0;
    lure.numbers["level"] = 2.0;
    db.Upsert(std::move(lure));

    auto fish = make_rec("fish", "56");
    fish.numbers["max_cm"] = 60.0;
    fish.numbers["points"] = 50.0;
    fish.numbers["lure_0"] = 28.0;
    db.Upsert(std::move(fish));

    auto trade = make_rec("manillo", "0");
    trade.numbers["item"] = 101.0;
    trade.numbers["category"] = 0.0;
    trade.numbers["coins"] = 10.0;
    trade.numbers["fish_56"] = 1.0;
    db.Upsert(std::move(trade));

    auto spot = make_rec("fishing_spot", "0");
    spot.numbers["fish_56"] = 3.0;
    spot.numbers["trade_0"] = 0.0;
    db.Upsert(std::move(spot));

    auto fairy = make_rec("fairy", "0");
    fairy.strings["name"] = "Lina";
    fairy.numbers["hunting"] = 3.0;
    fairy.numbers["strength"] = 4.0;
    fairy.numbers["business"] = 3.0;
    fairy.numbers["intelligence"] = 4.0;
    db.Upsert(std::move(fairy));

    auto exp = make_rec("expedition", "0");
    exp.numbers["item_0"] = 42.0;
    exp.numbers["category_0"] = 0.0;
    db.Upsert(std::move(exp));

    auto gift = make_rec("village_gift", "0");
    gift.numbers["threshold"] = 5.0;
    gift.numbers["item"] = 77.0;
    gift.numbers["category"] = 0.0;
    db.Upsert(std::move(gift));

    auto prize = make_rec("numbers_prize", "0");
    prize.numbers["item"] = 88.0;
    prize.numbers["category"] = 0.0;
    db.Upsert(std::move(prize));

    return db;
}

TEST_CASE("DialogueBox parses portrait/mood/pause tags, expands tokens, emits FacialCue, and resolves choices") {
    DialogueBox box;
    sim::EventBus bus{};
    usize started = 0u;
    i32 ended_choice = -99;

    struct Listener {
        usize* started = nullptr;
        i32* choice = nullptr;
        void OnStart(const bof3::DialogueStarted&) const noexcept { ++(*started); }
        void OnEnd(const bof3::DialogueFinished& e) const noexcept { *choice = e.choice; }
    } listener{&started, &ended_choice};

    auto sub_start = bus.Connect<bof3::DialogueStarted, &Listener::OnStart>(listener);
    auto sub_end = bus.Connect<bof3::DialogueFinished, &Listener::OnEnd>(listener);

    RetailMessageRequest req{};
    req.area_index = 24u;
    req.message_index = 1u;
    req.speaker = "Rei";
    req.raw_text = "[portrait:4][mood:happy]Hey {hero}! Ready to go?";
    req.choices = {"Yes", "No"};

    const DialogueTokens tokens{.hero_name = "Ryu", .gene_name = "Whelp"};
    box.Open(req, tokens, &bus);
    bus.Flush();

    CHECK(box.Active());
    CHECK(started == 1u);
    CHECK(box.PortraitId() == 4);
    CHECK(box.CurrentMood() == PortraitMood::Happy);
    CHECK(box.Speaker() == "Rei");

    bool saw_mood_change = false;
    bool saw_syllable = false;
    for (u32 i = 0u; i < 60u; ++i) {
        const auto cue = box.Tick(1.0 / 30.0, 0u, 0u, &bus);
        if (cue.mood_changed) saw_mood_change = true;
        if (cue.syllable_pulse) saw_syllable = true;
    }
    CHECK(saw_mood_change);
    CHECK(saw_syllable);
    CHECK(box.State() == BoxState::WaitPage);
    CHECK(box.VisiblePageText() == "Hey Ryu! Ready to go?");

    (void)box.Tick(1.0 / 30.0, 0u, DialogueBox::kInputConfirm, &bus);
    CHECK(box.State() == BoxState::Choosing);
    (void)box.Tick(1.0 / 30.0, DialogueBox::kInputDown, 0u, &bus);
    CHECK(box.SelectedChoice() == 1u);
    (void)box.Tick(1.0 / 30.0, 0u, DialogueBox::kInputConfirm, &bus);
    bus.Flush();

    CHECK_FALSE(box.Active());
    CHECK(box.LastChoice() == 1);
    CHECK(ended_choice == 1);
}

TEST_CASE("bof3_menu: Full 7-tab CampMenu supports 6 equip slots and field Magic Cure/Warp/Escape") {
    party::PartyRoster roster{};
    const CharacterId ryu = CreateMember(roster, "Ryu", 30, 100, 20, 30);
    party::Inventory inv{};
    CampMenuConfig cfg{};
    CampMenuBindings bindings{.roster = &roster, .inventory = &inv, .config = &cfg, .in_dungeon = true};

    CampMenu menu{};
    menu.Open(CampMenuTab::Item);
    CHECK(menu.IsOpen());
    CHECK(CampMenu::TabName(CampMenuTab::Item) == "Item");
    CHECK(CampMenu::TabName(CampMenuTab::Config) == "Config");

    const std::array<EquipSlot, kRetailEquipSlotCount> all_slots{
        EquipSlot::Weapon, EquipSlot::Shield, EquipSlot::Helm, EquipSlot::Armor, EquipSlot::Acc1, EquipSlot::Acc2,
    };
    for (usize i = 0u; i < all_slots.size(); ++i) {
        Item eq{};
        eq.id = static_cast<u32>(10u + i);
        eq.name = Str(CampMenu::EquipSlotName(all_slots[i]));
        eq.pwr = 2;
        eq.def = 3;
        CHECK(CampMenu::EquipItem(roster, ryu, inv, eq, all_slots[i], 1u));
    }
    const auto* ch = roster.Find(ryu);
    REQUIRE(ch != nullptr);
    CHECK(ch->unique_gear.slots.size() == kRetailEquipSlotCount);

    const FieldMagicRequest cure = menu.CastFieldMagic(FieldMagicKind::Cure, 3u, 45, ryu, ryu, bindings);
    CHECK(cure.kind == FieldMagicKind::Cure);
    CHECK(cure.amount_healed == 45);
    CHECK(ch->vitals.hp == 75);
    CHECK(ch->vitals.ap == 17);

    menu.SelectTab(CampMenuTab::Magic);
    (void)menu.Tick(sdk::kInputDown, 0u, bindings);
    (void)menu.Tick(sdk::kInputDown, 0u, bindings);
    const CampMenuResult esc = menu.Tick(0u, sdk::kInputConfirm, bindings);
    CHECK(esc == CampMenuResult::EscapeRequested);
}

TEST_CASE("bof3_menu: Interactive InnController quotes cost, deducts Zenny, and restores HP/AP/ailments") {
    party::PartyRoster roster{};
    const CharacterId ryu = CreateMember(roster, "Ryu", 12, 100, 4, 30);
    roster.Find(ryu)->ailments = StatusAilments{.mask = 0x10u};
    party::Inventory inv{};
    inv.currency = 100;

    InnController inn{};
    inn.Open(InnOffer{.base_cost = 40u});
    CHECK(inn.IsOpen());
    CHECK(inn.Mode() == InnMode::Prompt);

    const InnOutcome res = inn.Tick(sdk::kInputConfirm, roster, inv);
    CHECK(res == InnOutcome::Rested);
    CHECK(inv.currency == 60);
    CHECK(roster.Find(ryu)->vitals.hp == 100);
    CHECK(roster.Find(ryu)->vitals.ap == 30);
    CHECK(roster.Find(ryu)->ailments.mask == 0u);
}

TEST_CASE("bof3_menu: Interactive ShopController buys and sells using GameContent::stores") {
    GameContent content{};
    Item herb{};
    herb.id = 1u;
    herb.name = "Herb";
    herb.category = 0u;
    herb.price = 10;
    content.items.push_back(herb);

    Shop store{};
    store.slots.emplace_back(0u, 1u);
    content.stores.push_back(store);

    party::Inventory inv{};
    inv.currency = 100;

    ShopController shop{};
    shop.Open(0u, content);
    CHECK(shop.IsOpen());
    REQUIRE(shop.Listings().size() == 1u);

    CHECK(shop.BuyItem(1u, 3u, content, inv));
    CHECK(inv.currency == 70);
    CHECK(party::StackCount(inv, ShopController::ItemStackId(0u, 1u)) == 3);

    CHECK(shop.SellItem(1u, 1u, content, inv));
    CHECK(party::StackCount(inv, ShopController::ItemStackId(0u, 1u)) == 2);
    CHECK(inv.currency > 70);
}

TEST_CASE("bof3_menu: EMI 3D CampScene builds EMI geometry and places Master dolls with interior gating") {
    party::PartyRoster roster{};
    (void)CreateMember(roster, "Ryu", 80, 100, 20, 30);
    (void)CreateMember(roster, "Rei", 70, 90, 15, 25);

    FieldMap emi_camp{};
    MapQuad floor_quad{};
    floor_quad.vertices = {Vec3{-4.0f, 0.0f, -4.0f}, Vec3{4.0f, 0.0f, -4.0f}, Vec3{-4.0f, 0.0f, 4.0f},
                           Vec3{4.0f, 0.0f, 4.0f}};
    emi_camp.geometry.push_back(floor_quad);

    const std::array<MasterDollEntry, 2> masters{{
        {.master_id = 1u, .name = "Mygas", .texture_id = 0x5001ULL, .apprenticed = true},
        {.master_id = 2u, .name = "Bunyan", .texture_id = 0x5002ULL, .apprenticed = false},
    }};

    CampScene camp{};
    camp.Enter(1u, &emi_camp, roster, masters);
    CHECK(camp.IsActive());
    CHECK(camp.HasEmiGeometry());
    CHECK(camp.MasterDolls().size() == 2u);

    CampRenderBatch batch{};
    camp.BuildRenderBatch(batch, 0x1001ULL);
    CHECK(batch.used_emi_geometry);
    CHECK(batch.vertices.size() == 4u);
    CHECK(batch.indices.size() == 6u);
    CHECK(batch.master_doll_count == 2u);
    CHECK(batch.environment.interior);
    CHECK(batch.environment.weather_kind == 0u);
    CHECK(batch.sprites.size() == 4u);
}

TEST_CASE("bof3_menu: CampMenu resolves items by stack ID or name, heals by magnitude, and rejects gear") {
    GameContent content{};
    Item potion{};
    potion.id = 7u;
    potion.category = 0u;
    potion.name = "Vitamin";
    potion.magnitude = 85u;
    content.items.push_back(potion);

    Item sword{};
    sword.id = 12u;
    sword.category = 1u;
    sword.slot = 0u;
    sword.name = "Broad Sword";
    sword.pwr = 14;
    content.items.push_back(sword);

    const StrID potion_stack_id = ShopController::ItemStackId(0u, 7u);
    const StrID sword_name_id = StrID(sword.name);
    REQUIRE(CampMenu::FindItemByStackId(&content, potion_stack_id) != nullptr);
    CHECK(CampMenu::FindItemByStackId(&content, potion_stack_id)->name == "Vitamin");
    REQUIRE(CampMenu::FindItemByStackId(&content, sword_name_id) != nullptr);
    CHECK(CampMenu::FindItemByStackId(&content, sword_name_id)->id == 12u);

    party::PartyRoster roster{};
    const CharacterId ryu = CreateMember(roster, "Ryu", 10, 120, 20, 30);
    party::Inventory inv{};
    party::AddStack(inv, potion_stack_id, 2);
    party::AddStack(inv, sword_name_id, 1);

    CampMenuBindings bindings{.roster = &roster, .inventory = &inv, .content = &content};
    CampMenu menu{};
    menu.Open(CampMenuTab::Item);

    (void)menu.Tick(0u, sdk::kInputConfirm, bindings);
    CHECK(roster.Find(ryu)->vitals.hp == 95);
    CHECK(party::StackCount(inv, potion_stack_id) == 1);
    CHECK(menu.StatusText() == "Used Vitamin.");

    (void)menu.Tick(sdk::kInputDown, 0u, bindings);
    (void)menu.Tick(0u, sdk::kInputConfirm, bindings);
    CHECK(party::StackCount(inv, sword_name_id) == 1);
    CHECK(menu.StatusText() == "Cannot use here.");
}

TEST_CASE("bof3_menu: CampMenu TickEquip equips matching gear interactively and unequips on Menu") {
    GameContent content{};
    Item sword{};
    sword.id = 20u;
    sword.category = 1u;
    sword.slot = 0u;
    sword.name = "Iron Blade";
    sword.pwr = 10;
    content.items.push_back(sword);

    Item mail{};
    mail.id = 21u;
    mail.category = 2u;
    mail.slot = 0u;
    mail.name = "Chain Mail";
    mail.def = 12;
    content.items.push_back(mail);

    party::PartyRoster roster{};
    const CharacterId ryu = CreateMember(roster, "Ryu", 100, 100, 30, 30);
    party::Inventory inv{};
    const StrID sword_id = ShopController::ItemStackId(1u, 20u);
    const StrID mail_id = ShopController::ItemStackId(2u, 21u);
    party::AddStack(inv, sword_id, 1);
    party::AddStack(inv, mail_id, 1);

    CampMenuBindings bindings{.roster = &roster, .inventory = &inv, .content = &content};
    CampMenu menu{};
    menu.Open(CampMenuTab::Equip);

    (void)menu.Tick(0u, sdk::kInputConfirm, bindings);
    CHECK(menu.StatusText() == "Equipped Iron Blade.");
    CHECK(party::StackCount(inv, sword_id) == 0);
    const auto* ch = roster.Find(ryu);
    REQUIRE(ch != nullptr);
    const UniqueItemId equipped_weapon = ch->unique_gear.Find(CampMenu::EquipSlotId(EquipSlot::Weapon));
    REQUIRE(equipped_weapon.Valid());
    const auto* unique = inv.FindUnique(equipped_weapon);
    REQUIRE(unique != nullptr);
    CHECK(unique->display_name == "Iron Blade");

    menu.SelectEquipSlot(EquipSlot::Shield);
    (void)menu.Tick(0u, sdk::kInputConfirm, bindings);
    CHECK(menu.StatusText() == "No gear for slot.");

    menu.SelectEquipSlot(EquipSlot::Armor);
    (void)menu.Tick(0u, sdk::kInputConfirm, bindings);
    CHECK(menu.StatusText() == "Equipped Chain Mail.");
    CHECK(party::StackCount(inv, mail_id) == 0);

    (void)menu.Tick(0u, sdk::kInputMenu, bindings);
    CHECK(menu.StatusText() == "Unequipped Armor.");
    CHECK_FALSE(ch->unique_gear.Find(CampMenu::EquipSlotId(EquipSlot::Armor)).Valid());
}

TEST_CASE("bof3_menu: CampMenu TickSkill bounds cursor, transfers skills, and TickFormation names formations") {
    using ::core::literals::operator""_id;

    party::PartyRoster roster{};
    const CharacterId ryu = CreateMember(roster, "Ryu", 100, 100, 30, 30);
    const CharacterId nina = CreateMember(roster, "Nina", 80, 80, 40, 40);
    auto& ryu_prog = roster.Find(ryu)->progression;
    (void)ryu_prog.AddEnemySkill(101u);
    (void)ryu_prog.AddEnemySkill(102u);

    party::Inventory inv{};
    CampMenuBindings bindings{.roster = &roster, .inventory = &inv};

    CampMenu menu{};
    menu.Open(CampMenuTab::Skill);

    (void)menu.Tick(sdk::kInputDown, 0u, bindings);
    CHECK(menu.SelectedRow() == 1u);
    (void)menu.Tick(sdk::kInputDown, 0u, bindings);
    CHECK(menu.SelectedRow() == 0u);

    (void)menu.Tick(0u, sdk::kInputConfirm, bindings);
    CHECK(menu.StatusText() == "Need Skill Ink or recipient.");

    party::AddStack(inv, "item.skill_ink"_id, 1);
    (void)menu.Tick(0u, sdk::kInputConfirm, bindings);
    CHECK(menu.StatusText() == "Skill transferred.");
    CHECK(party::StackCount(inv, "item.skill_ink"_id) == 0);
    CHECK(roster.Find(nina)->progression.HasEnemySkill(101u));

    (void)menu.Tick(0u, sdk::kInputConfirm, bindings);
    CHECK(menu.StatusText() == "Already learned.");

    menu.SelectTab(CampMenuTab::Formation);
    (void)menu.Tick(sdk::kInputDown, 0u, bindings);
    (void)menu.Tick(0u, sdk::kInputConfirm, bindings);
    CHECK(menu.SelectedFormation() == battle::FormationId::Attack);
    CHECK(menu.StatusText() == "Formation set to Attack.");
}

TEST_CASE("bof3_menu: Equip swap preserves stacks, multi-candidate picker works, and field Purify/Revive work") {
    GameContent content{};
    Item sword_a{};
    sword_a.id = 30u;
    sword_a.category = 1u;
    sword_a.slot = 0u;
    sword_a.name = "Bronze Sword";
    sword_a.pwr = 8;
    Item sword_b{};
    sword_b.id = 31u;
    sword_b.category = 1u;
    sword_b.slot = 0u;
    sword_b.name = "Steel Sword";
    sword_b.pwr = 16;
    content.items = {sword_a, sword_b};

    party::PartyRoster roster{};
    const CharacterId ryu = CreateMember(roster, "Ryu", 100, 100, 30, 30);
    const CharacterId nina = CreateMember(roster, "Nina", 0, 80, 20, 40);
    roster.Find(ryu)->ailments = StatusAilments{.mask = 0x80u};
    party::Inventory inv{};
    const StrID id_a = ShopController::ItemStackId(1u, 30u);
    const StrID id_b = ShopController::ItemStackId(1u, 31u);
    party::AddStack(inv, id_a, 1);
    party::AddStack(inv, id_b, 1);

    CampMenuBindings bindings{.roster = &roster, .inventory = &inv, .content = &content};
    CampMenu menu{};
    menu.Open(CampMenuTab::Equip);

    (void)menu.Tick(0u, sdk::kInputConfirm, bindings);
    CHECK(menu.IsEquipPickerOpen());
    (void)menu.Tick(sdk::kInputDown, 0u, bindings);
    CHECK(menu.EquipPickerRow() == 1u);
    (void)menu.Tick(0u, sdk::kInputConfirm, bindings);
    CHECK_FALSE(menu.IsEquipPickerOpen());
    CHECK(menu.StatusText() == "Equipped Steel Sword.");
    CHECK(party::StackCount(inv, id_b) == 0);
    CHECK(party::StackCount(inv, id_a) == 1);

    (void)menu.Tick(0u, sdk::kInputConfirm, bindings);
    CHECK(menu.StatusText() == "Equipped Bronze Sword.");
    CHECK(party::StackCount(inv, id_a) == 0);
    CHECK(party::StackCount(inv, id_b) == 1);

    (void)menu.CastFieldMagic(FieldMagicKind::Purify, 2u, 0, ryu, ryu, bindings);
    CHECK(roster.Find(ryu)->ailments.mask == 0u);
    (void)menu.CastFieldMagic(FieldMagicKind::Revive, 5u, 0, ryu, nina, bindings);
    CHECK(roster.Find(nina)->vitals.hp == 40);
}

TEST_CASE("bof3_menu: CampScene Diary slot picker cycles slots/ports and emits SaveDiarySlot") {
    party::PartyRoster roster{};
    (void)CreateMember(roster, "Ryu", 100, 100, 30, 30);
    (void)CreateMember(roster, "Nina", 80, 80, 20, 40);

    CampScene camp{};
    camp.Enter(24u, nullptr, roster);
    Vec3 diary_pos{0.0f};
    for (const auto& st : camp.Stations()) {
        if (st.kind == CampStationKind::DiaryPedestal) diary_pos = st.position;
    }
    camp.SetLeaderPosition(diary_pos);
    const auto open_out = camp.Tick(1.0 / 30.0, 0.0f, 0.0f, sdk::kInputConfirm, roster);
    CHECK(open_out.action == CampAction::OpenDiary);
    CHECK(camp.IsDiaryOpen());
    (void)camp.Tick(1.0 / 30.0, 0.0f, 0.0f, sdk::kInputDown, roster);
    (void)camp.Tick(1.0 / 30.0, 0.0f, 0.0f, sdk::kInputRight, roster);
    CHECK(camp.DiarySlot() == 2u);
    CHECK(camp.DiaryPortIndex() == 1u);
    const auto save_out = camp.Tick(1.0 / 30.0, 0.0f, 0.0f, sdk::kInputConfirm, roster);
    CHECK(save_out.action == CampAction::SaveDiarySlot);
    CHECK(save_out.diary_slot == 2u);
    CHECK(save_out.diary_port_index == 1u);
}

TEST_CASE("area030 FishingController covers cast, tech meter, bite, reel, records, and Manillo coin/barter shop") {
    const auto db = MakeUnitMinigamesCatalog();
    const bof3::core::CatalogView view{db};

    FishingController fish{};
    fish.HydrateFromCatalog(view);
    CHECK(fish.SpeciesCount() == 1u);
    CHECK(fish.RodCount() == 1u);
    CHECK(fish.LureCount() == 1u);
    CHECK(fish.TradeCount() == 1u);
    CHECK(fish.SpotCount() == 1u);

    REQUIRE(fish.EnterSpot(0u));
    CHECK(fish.ActiveFish().size() == 3u);
    REQUIRE(fish.SelectTackle(46u, 28u));
    REQUIRE(fish.Cast(0.75f, 5.0f));
    CHECK(fish.Phase() == FishingPhase::UnderwaterWait);

    CHECK(fish.TriggerTech(1u) == TechRating::Good);
    CHECK(fish.TriggerTech(2u) == TechRating::Great);
    CHECK(fish.TriggerTech(3u) == TechRating::Tech);
    CHECK(fish.TechMeter() > 0.3f);

    sim::EventBus bus{};
    bool hooked = false;
    for (u32 i = 0u; i < 200u && !hooked; ++i) {
        fish.Step({.tech_button = static_cast<u8>((i % 4u) + 1u)}, 0.1f, &bus);
        if (fish.Phase() == FishingPhase::HookedReel) hooked = true;
    }
    REQUIRE(hooked);

    bool caught = false;
    for (u32 i = 0u; i < 200u && !caught; ++i) {
        const bool slack = fish.Tension() > 0.72f;
        (void)fish.ReelStep(0.08f, !slack, slack, &bus);
        if (fish.Phase() == FishingPhase::CatchCard) caught = true;
    }
    REQUIRE(caught);
    CHECK(fish.LastCatch().valid);
    CHECK(fish.LastCatch().new_record);
    CHECK(fish.RecordCm(56u) == fish.LastCatch().size_cm);
    CHECK(fish.BagCount(56u) == 1u);
    CHECK(fish.TotalPoints() == 50u);
    CHECK(fish.FisherRank() >= 1u);

    party::Inventory inv{};
    fish.OpenManilloShop();
    CHECK(fish.PurchaseManilloTrade(0u, &inv, false));
    CHECK(party::StackCount(inv, ShopController::ItemStackId(0u, 101u)) == 1);
    CHECK(fish.BagCount(56u) == 0u);

    fish.AddCoins(20u);
    CHECK(fish.PurchaseManilloTrade(0u, &inv, true));
    CHECK(party::StackCount(inv, ShopController::ItemStackId(0u, 101u)) == 2);
    CHECK(fish.TradesCompleted() == 2u);

    story::PsxPrimEmitter emitter{};
    const auto rstats = fish.Render(emitter);
    CHECK(rstats.water_quads == 1u);
    CHECK(rstats.sprites_emitted >= 4u);
}

TEST_CASE("commu00..05 FairyVillageController covers jobs, shops, copy shop, casino, art, and expeditions") {
    const auto db = MakeUnitMinigamesCatalog();
    const bof3::core::CatalogView view{db};

    FairyVillageController village{};
    village.HydrateFromCatalog(view);
    CHECK(village.FairyCount() == 1u);
    CHECK(village.ExpeditionTableCount() == 1u);
    CHECK(village.GiftCount() == 1u);
    CHECK(village.NumbersPrizeCount() == 1u);

    CHECK(village.GrowPopulation(4u) == 4u);
    CHECK(village.FairyCount() == 5u);
    sim::EventBus bus{};
    REQUIRE(village.AssignJob(0u, FairyJob::Hunt, 0u, &bus));
    const u32 food_before = village.FoodStock();
    village.StepTicks(2u);
    CHECK(village.FoodStock() > food_before);

    REQUIRE(village.BuildRoom(0u, VillageRoomKind::Inn));
    REQUIRE(village.BuildRoom(1u, VillageRoomKind::WeaponShop));
    REQUIRE(village.BuildRoom(2u, VillageRoomKind::CopyShop));
    REQUIRE(village.BuildRoom(3u, VillageRoomKind::Casino));
    REQUIRE(village.BuildRoom(4u, VillageRoomKind::Jukebox));
    REQUIRE(village.BuildRoom(5u, VillageRoomKind::ArtGallery));
    REQUIRE(village.BuildRoom(6u, VillageRoomKind::Scholar));
    REQUIRE(village.BuildRoom(7u, VillageRoomKind::FortuneGift));

    i64 inn_fee = 0;
    CHECK(village.RestAtInn(0u, &inn_fee));
    CHECK(inn_fee > 0);
    CHECK_FALSE(village.ShopStock(1u).empty());

    party::Inventory inv{};
    REQUIRE(village.SubmitCopyOrder(2u, 15u, 200u, 2u));
    village.StepTicks(2u, &inv);
    REQUIRE(village.CollectCopyOrder(2u, &inv).has_value());
    CHECK(party::StackCount(inv, ShopController::ItemStackId(0u, 15u)) == 2);

    const auto num = village.PlayNumbersGame(3u, 42u, 0u, &inv, 42u);
    CHECK(num.won);
    CHECK(party::StackCount(inv, ShopController::ItemStackId(0u, 88u)) == 1);
    CHECK(village.SpinSlots(3u, 10u).bet == 10u);

    CHECK(village.SelectJukeboxTrack(4u, 7u));
    CHECK(village.SelectedJukeboxTrack() == 7u);
    CHECK(village.UnlockArtwork(5u, 3u));
    CHECK(village.UnlockedArtworks().size() == 1u);

    CHECK_FALSE(village.ConsultScholar(6u).empty());
    village.RecordBattles(10u);
    REQUIRE(village.ClaimFortuneGift(7u, &inv).has_value());
    CHECK(party::StackCount(inv, ShopController::ItemStackId(0u, 77u)) == 1);

    REQUIRE(village.LaunchExpedition(0u, ExpeditionTier::Daytrip, 2u));
    village.StepTicks(2u, &inv);
    REQUIRE(village.ActiveExpeditions().size() == 1u);
    CHECK(village.ActiveExpeditions()[0].completed);

    story::PsxPrimEmitter emitter{};
    const auto stats = village.Render(emitter);
    CHECK(stats.room_quads == village.RoomCount());
    CHECK(stats.fairy_sprites == village.FairyCount());
}

TEST_CASE("Menu subsystem helpers cover Gene Splicing, Master Apprenticeship, Skill Ink, Save, Shisu, Bate") {
    party::DragonCatalog dragons{};
    GeneSpliceMenuController gene_menu{};
    const std::array<party::GeneId, 3> unlocked{party::GeneId::Flame, party::GeneId::Force, party::GeneId::Infinity};
    gene_menu.Open(&dragons, unlocked);
    CHECK(gene_menu.ToggleGene(party::GeneId::Flame));
    CHECK(gene_menu.ToggleGene(party::GeneId::Force));
    CHECK(gene_menu.Preview().gene_count == 2u);
    REQUIRE(gene_menu.Confirm().has_value());
    CHECK_FALSE(gene_menu.IsOpen());

    party::MasterRoster masters{};
    party::PartyRoster roster{};
    const CharacterId ryu = roster.CreateCharacter();
    MasterMenuController master_menu{};
    master_menu.Open(&masters, party::MasterId::Lang);
    REQUIRE(master_menu.EnrollMember(roster, ryu));
    roster.Find(ryu)->apprenticeship.levels_under_master = party::kSpecialMasterRewardLevels;
    CHECK(master_menu.InspectMember(roster, ryu).special_reward_ready);
    party::Inventory inv{};
    CHECK(master_menu.ClaimSpecialReward(roster, ryu, &inv));
    CHECK(party::StackCount(inv, ShopController::ItemStackId(3u, party::kCupidsLyreAccessoryId)) == 1);

    const CharacterId nina = roster.CreateCharacter();
    (void)roster.Find(ryu)->progression.AddEnemySkill(55u);
    using ::core::literals::operator""_id;
    (void)party::AddStack(inv, "item.skill_ink"_id, 1);

    SkillInkMenuController ink_menu{};
    ink_menu.Open(false);
    CHECK(ink_menu.TransferSkill(roster, inv, ryu, nina, 55u));
    CHECK(party::StackCount(inv, "item.skill_ink"_id) == 0);
    CHECK(roster.Find(nina)->progression.HasEnemySkill(55u));

    SubmenuOverlayController sub{};
    sub.OpenSave(save::MemoryCardPort::Port1);
    save::RetailSaveData save_data{};
    save_data.zenny = 1234u;
    REQUIRE(sub.SaveToSlot(1u, save_data).has_value());
    const auto loaded = sub.LoadFromSlot(1u);
    REQUIRE(loaded.has_value());
    CHECK(loaded->data.zenny == 1234u);

    sub.OpenShisu();
    CHECK(sub.AddShisuTopping(1u));
    CHECK(sub.AddShisuTopping(3u));
    CHECK(sub.FinalizeShisuDish() > 0u);
    CHECK(sub.ShisuState().completed);

    sub.OpenBate(2u);
    sub.SelectBateEquipmentSlot(EquipSlot::Armor);
    CHECK(sub.BateContestant() == 2u);
    CHECK(sub.BateEquipSlot() == EquipSlot::Armor);
}

TEST_CASE("Real-disc hydration of area030 Fishing and commu00..05 Fairy Village from BOF3_DISC") {
    const char* source = std::getenv("BOF3_DISC");
    if (source == nullptr || source[0] == '\0') return;

    sim::ContentPackage pkg{};
    Str error{};
    REQUIRE_MESSAGE(engine_load_content(source, &pkg, &error), error);
    const auto content = std::static_pointer_cast<const GameContent>(pkg.data);
    REQUIRE(content != nullptr);
    const bof3::core::CatalogView view{*content};

    FishingController fishing{};
    fishing.HydrateFromCatalog(view);
    CHECK(fishing.SpeciesCount() >= 20u);
    CHECK(fishing.RodCount() >= 5u);
    CHECK(fishing.LureCount() >= 10u);
    CHECK(fishing.TradeCount() >= 10u);
    CHECK(fishing.SpotCount() >= 15u);
    REQUIRE(fishing.EnterSpot(0u));
    CHECK_FALSE(fishing.ActiveFish().empty());

    FairyVillageController village{};
    village.HydrateFromCatalog(view);
    CHECK(village.FairyCount() == kRetailFairyCap);
    CHECK(village.ExpeditionTableCount() == 3u);
    CHECK(village.GiftCount() == 20u);
    CHECK(village.NumbersPrizeCount() == 48u);
    CHECK(village.MenuLabelCount() == 20u);
}

TEST_CASE("SetupStreamVM evaluates all 21 retail tests and runs If/IfNot/IfChain streams") {
    SetupStreamVM vm;
    SetupStreamState st{};
    st.scenario_id = 1u;
    st.area_id = 24u;
    st.scenario_state = 3u;
    st.cell_type = 2u;
    st.leader_id = 0u;
    st.script_vars = {10u, 20u, 30u, 40u};
    st.scene_flags[5u] = true;
    st.scenario_flags[7u] = true;
    st.event_flags[9u] = true;
    st.party_flags[2u] = true;
    st.vital_items[4u] = true;
    st.genes_found[1u] = true;

    CHECK(SetupStreamVM::EvaluateTest(SetupTestId::IsScenarioEqual, 1u, st));
    CHECK(SetupStreamVM::EvaluateTest(SetupTestId::IsAreaEqual, 24u, st));
    CHECK(SetupStreamVM::EvaluateTest(SetupTestId::TestSceneFlag, 5u, st));
    CHECK(SetupStreamVM::EvaluateTest(SetupTestId::IsScriptVar0Equal, 10u, st));
    CHECK(SetupStreamVM::EvaluateTest(SetupTestId::IsScriptVar1Equal, 20u, st));
    CHECK(SetupStreamVM::EvaluateTest(SetupTestId::IsScriptVar2Equal, 30u, st));
    CHECK(SetupStreamVM::EvaluateTest(SetupTestId::IsScriptVar3Equal, 40u, st));
    CHECK(SetupStreamVM::EvaluateTest(SetupTestId::IsScenarioStateEqual, 3u, st));
    CHECK(SetupStreamVM::EvaluateTest(SetupTestId::IsCellTypeEqual, 2u, st));
    CHECK(SetupStreamVM::EvaluateTest(SetupTestId::TestScenarioFlag, 7u, st));
    CHECK_FALSE(SetupStreamVM::EvaluateTest(SetupTestId::ReservedSlot10, 0u, st));
    CHECK(SetupStreamVM::EvaluateTest(SetupTestId::IsLeaderEqual, 0u, st));
    CHECK(SetupStreamVM::EvaluateTest(SetupTestId::TestEventFlag, 9u, st));
    CHECK(SetupStreamVM::EvaluateTest(SetupTestId::HasVitalItem, 4u, st));
    CHECK(SetupStreamVM::EvaluateTest(SetupTestId::IsScenarioAtMost, 2u, st));
    CHECK(SetupStreamVM::EvaluateTest(SetupTestId::HasPartyFlag, 2u, st));
    CHECK(SetupStreamVM::EvaluateTest(SetupTestId::IsGeneFound, 1u, st));
    CHECK(SetupStreamVM::EvaluateTest(SetupTestId::VarSet, 0x02u, st));
    CHECK(SetupStreamVM::EvaluateTest(SetupTestId::VarIsEqual, 0x02u, st));
    CHECK(SetupStreamVM::EvaluateTest(SetupTestId::VarInc, 0x00u, st));
    CHECK(st.script_vars[0] == 3u);
    CHECK_FALSE(SetupStreamVM::EvaluateTest(SetupTestId::TestNever, 0u, st));

    const std::vector<u8> stream{
        0xF0u, 0x01u, 24u, 0x01u, 0xAAu, 0xBBu, 0xCCu, 0xFDu, 0x02u, 0x11u, 0x22u, 0x33u, 0xFEu, 0xF9u, 0x02u, 0xFFu,
    };
    const auto res = vm.Execute(stream, st);
    CHECK(res.records_executed == 1u);
    REQUIRE(res.records.size() == 1u);
    CHECK(res.records[0].opcode == 0x01u);
    CHECK(res.final_scenario_id == 2u);
}

TEST_CASE("ActorScriptVM executes flow, walk, stage, sound, appearance, wait, control, and motion ops") {
    story::PsxPrimEmitter emitter;
    ActorScriptHost host{};
    host.prim_emitter = &emitter;
    ActorScriptState st{};
    st.actor_id = 7u;

    const std::vector<u8> code{
        0x80u, 0x0Du, 5u,    0u,    8u,  0u,  0xB0u, 0x0Bu, 0xC0u, 15u,   0u,
        0u,    4u,    0xDCu, 0x84u, 10u, 12u, 0x85u, 0x28u, 0xCDu, 0x81u, 0xE5u,
    };

    const auto step1 = ActorScriptVM::Step(code, st, host);
    CHECK(step1.yielded);
    CHECK_FALSE(step1.ended);
    CHECK(st.script_active);
    CHECK(emitter.ActivePaletteFadeCount() == 1u);
    CHECK(emitter.CellGetPalette(5u, 8u).has_value());
    CHECK(host.camera_target.x == doctest::Approx(10.0f));
    CHECK(host.camera_target.z == doctest::Approx(12.0f));

    const auto step2 = ActorScriptVM::Step(code, st, host);
    CHECK(step2.ended);
    CHECK_FALSE(st.script_active);
    CHECK(emitter.ActivePaletteFadeCount() == 0u);
}

TEST_CASE("ActorScriptVM resolves 4KB label jumps, first duplicate label, and trailing 0x0A safely") {
    constexpr usize kSize = 4096u;
    std::vector<u8> code(kSize, 0x80u);
    code[0] = 0x01u;
    code[1] = 0x40u;
    code[2] = 0x10u;

    const usize p10 = kSize - 24u;
    code[p10 + 0u] = 0x0Au;
    code[p10 + 1u] = 0x10u;
    code[p10 + 2u] = 0xA2u;
    code[p10 + 3u] = 0x04u;
    code[p10 + 4u] = 4u;
    code[p10 + 5u] = 0u;
    code[p10 + 6u] = 0x40u;
    code[p10 + 7u] = 0x20u;
    code[p10 + 8u] = 0x40u;
    code[p10 + 9u] = 0x11u;

    const usize p11 = kSize - 12u;
    code[p11 + 0u] = 0x0Au;
    code[p11 + 1u] = 0x11u;
    code[p11 + 2u] = 0x01u;
    code[p11 + 3u] = 0x40u;
    code[p11 + 4u] = 0x10u;

    const usize p20 = kSize - 6u;
    code[p20 + 0u] = 0x0Au;
    code[p20 + 1u] = 0x20u;
    code[p20 + 2u] = 0xE5u;

    code[kSize - 3u] = 0x0Au;
    code[kSize - 2u] = 0x10u;
    code[kSize - 1u] = 0x0Au;

    CHECK(ActorScriptVM::FindLabel(code, 0x10u) == static_cast<u16>(p10 + 2u));
    CHECK(ActorScriptVM::FindLabel(code, 0x20u) == static_cast<u16>(p20 + 2u));
    CHECK_FALSE(ActorScriptVM::FindLabel(code, 0x99u).has_value());

    ActorScriptHost host{};
    ActorScriptState st{};
    const auto out = ActorScriptVM::Step(code, st, host);
    CHECK(out.ended);
    CHECK(host.vars[0] == 4u);
    CHECK(st.pc == static_cast<u16>(p20 + 2u));
}

TEST_CASE("ActorScriptVM ignores 0x0A operand bytes as labels and bounds kOpAppTurnTo and ExecVar fuel") {
    // 0x0D (SetPos: 5 bytes) contains 0x0A 0x42 in its operands; real label 0x42 comes afterwards.
    const std::vector<u8> label_code{
        0x01u, 0x40u, 0x42u,               // Jump to label 0x42 (pc 0..2)
        0x0Du, 0x0Au, 0x42u, 0x00u, 0x00u, // SetPos with operand bytes 0x0A, 0x42 (pc 3..7)
        0x0Au, 0x42u,                      // Real label 0x42 (pc 8..9 -> target pc 10)
        0xA0u, 0x77u,                      // Set var0 = 0x77 (pc 10..11)
        0xE5u,                             // End (pc 12)
    };
    CHECK(ActorScriptVM::FindLabel(label_code, 0x42u) == 10u);
    ActorScriptHost host{};
    ActorScriptState st{};
    const auto out = ActorScriptVM::Step(label_code, st, host);
    CHECK(out.ended);
    CHECK(host.vars[0] == 0x77u);

    // kOpAppTurnTo with delta == 0 or unreachable parity completes cleanly within kMaxTurnSteps.
    const std::vector<u8> turn_zero_code{0xC8u, 0x03u, 0x00u, 0xE5u};
    ActorScriptState turn_st{};
    turn_st.direction = 0u;
    const auto turn_out = ActorScriptVM::Step(turn_zero_code, turn_st, host);
    CHECK(turn_out.ended);
    CHECK(turn_st.direction == 3u);

    const std::vector<u8> turn_parity_code{0xC8u, 0x01u, 0x02u, 0xE5u};
    ActorScriptState parity_st{};
    parity_st.direction = 0u;
    bool parity_ended = false;
    for (u32 t = 0u; t < ActorScriptState::kMaxTurnSteps + 4u && !parity_ended; ++t) {
        parity_ended = ActorScriptVM::Step(turn_parity_code, parity_st, host).ended;
    }
    CHECK(parity_ended);
    CHECK(parity_st.direction == 1u);

    // ExecVar WaitEq (0xA1) with never-matching var and sub_op 3 (0xA3) both exhaust fuel and advance cleanly.
    const std::vector<u8> var_stall_code{0xA1u, 0x99u, 0xA3u, 0xE5u};
    ActorScriptHost wait_host{};
    ActorScriptState wait_st{};
    bool wait_ended = false;
    for (u32 t = 0u; t < ActorScriptState::kMaxVarWaitTicks * 2u + 8u && !wait_ended; ++t) {
        wait_ended = ActorScriptVM::Step(var_stall_code, wait_st, wait_host).ended;
    }
    CHECK(wait_ended);
}

TEST_CASE("CampMenu equip failure preserves inventory stack and MasterMenuController sets FormationId bits") {
    party::PartyRoster roster{};
    const CharacterId ryu = CreateMember(roster, "Ryu", 80, 100, 20, 30);
    roster.Find(ryu)->identity.character_id = 0u;

    GameContent content{};
    Item nina_rod{};
    nina_rod.name = "Nina Rod";
    nina_rod.id = 77u;
    nina_rod.category = 1u;
    nina_rod.slot = static_cast<u32>(EquipSlot::Weapon);
    nina_rod.eligible = 1u << 1u; // Nina only, not Ryu (bit 0).
    content.items.push_back(nina_rod);

    party::Inventory inv{};
    const StrID stack_id("item.1.77");
    REQUIRE(party::AddStack(inv, stack_id, 1) == 1);

    // Direct EquipItem on ineligible character must fail and leave inventory untouched.
    CHECK_FALSE(CampMenu::EquipItem(roster, ryu, inv, nina_rod, EquipSlot::Weapon, 1u << 0u, &content));
    CHECK(party::StackCount(inv, stack_id) == 1);

    // MasterMenuController special rewards unlock exact FormationId enum bits.
    party::MasterRoster masters{};
    MasterMenuController master_menu{};
    u32 formation_flags = 0u;

    master_menu.Open(&masters, party::MasterId::Bais);
    REQUIRE(master_menu.EnrollMember(roster, ryu));
    roster.Find(ryu)->apprenticeship.levels_under_master = 20u;
    REQUIRE(master_menu.ClaimSpecialReward(roster, ryu, &inv, &formation_flags));
    CHECK((formation_flags & (1u << static_cast<u32>(battle::FormationId::Attack))) != 0u);

    formation_flags = 0u;
    master_menu.Open(&masters, party::MasterId::Lee);
    REQUIRE(master_menu.EnrollMember(roster, ryu));
    roster.Find(ryu)->apprenticeship.levels_under_master = 20u;
    REQUIRE(master_menu.ClaimSpecialReward(roster, ryu, &inv, &formation_flags));
    CHECK(formation_flags == (1u << static_cast<u32>(battle::FormationId::Chain)));

    formation_flags = 0u;
    master_menu.Open(&masters, party::MasterId::Wynn);
    REQUIRE(master_menu.EnrollMember(roster, ryu));
    roster.Find(ryu)->apprenticeship.levels_under_master = 20u;
    REQUIRE(master_menu.ClaimSpecialReward(roster, ryu, &inv, &formation_flags));
    CHECK(formation_flags == (1u << static_cast<u32>(battle::FormationId::Refuge)));
}

TEST_CASE("ActorScriptVM and SetupStreamVM invoke optional opcode, event, record, and branch hooks") {
    // 1. ActorScriptVM: custom opcode override, yield, and event suppression hook.
    struct ActorHookState {
        u32 opcodes_seen = 0u;
        u32 custom_handled = 0u;
        u32 suppressed_se = 0u;
        u32 observed_bgm = 0u;
    } actor_cb{};

    const std::vector<u8> actor_code{
        0xB0u, 0x07u, // PlaySe(7) -> suppressed by on_event hook
        0x7Eu, 0x2Au, // Custom mod opcode -> handled & yields via on_opcode hook
        0xB4u, 0x05u, // PlayBgm(5) -> observed and passed through
        0xE5u,        // End
    };

    ActorScriptHost host{};
    host.hooks.userdata = &actor_cb;
    host.hooks.on_opcode = [](void* ud, Span<const u8> code, u8 op, ActorScriptState& st, ActorScriptHost& h,
                              ActorStepOutcome&) -> ActorHookDecision {
        auto* cb = static_cast<ActorHookState*>(ud);
        ++cb->opcodes_seen;
        if (op == 0x7Eu) {
            h.vars[0] = (st.pc + 1u < code.size()) ? code[st.pc + 1u] : 0u;
            st.pc = static_cast<u16>(st.pc + 2u);
            ++cb->custom_handled;
            return ActorHookDecision::Yield;
        }
        return ActorHookDecision::Continue;
    };
    host.hooks.on_event = [](void* ud, const ActorScriptEvent& ev, ActorScriptHost&) -> ActorHookDecision {
        auto* cb = static_cast<ActorHookState*>(ud);
        if (ev.kind == ActorScriptEvent::Kind::PlaySe) {
            ++cb->suppressed_se;
            return ActorHookDecision::Handled;
        }
        if (ev.kind == ActorScriptEvent::Kind::PlayBgm) ++cb->observed_bgm;
        return ActorHookDecision::Continue;
    };

    ActorScriptState st{};
    const ActorStepOutcome first = ActorScriptVM::Step(actor_code, st, host);
    CHECK(first.yielded);
    CHECK_FALSE(first.ended);
    CHECK(actor_cb.custom_handled == 1u);
    CHECK(actor_cb.suppressed_se == 1u);
    CHECK(host.vars[0] == 0x2Au);
    CHECK(host.events.empty());

    const ActorStepOutcome second = ActorScriptVM::Step(actor_code, st, host);
    CHECK(second.ended);
    CHECK(actor_cb.observed_bgm == 1u);
    REQUIRE(host.events.size() == 1u);
    CHECK(host.events[0].kind == ActorScriptEvent::Kind::PlayBgm);
    CHECK(host.events[0].param_a == 5u);

    // 2. SetupStreamVM: record hook (suppresses custom opcode & mutates state), branch hook, scenario change hook.
    struct SetupHookState {
        u32 handled_custom = 0u;
        u32 branches_seen = 0u;
        bool last_branch_result = false;
        u8 old_scenario = 0u;
        u8 new_scenario = 0u;
    } setup_cb{};

    SetupStreamVM vm{};
    vm.SetHooks(SetupStreamHooks{
        .userdata = &setup_cb,
        .on_record = [](void* ud, const SetupRecord& rec, SetupStreamState& s) -> SetupHookDecision {
            auto* cb = static_cast<SetupHookState*>(ud);
            if (rec.opcode == 0x20u) {
                ++cb->handled_custom;
                s.script_vars[1] = rec.payload.empty() ? 0u : rec.payload[0];
                return SetupHookDecision::Handled;
            }
            return SetupHookDecision::Continue;
        },
        .on_branch =
            [](void* ud, u8, u8, bool res, const SetupStreamState&) {
                auto* cb = static_cast<SetupHookState*>(ud);
                ++cb->branches_seen;
                cb->last_branch_result = res;
            },
        .on_scenario_change =
            [](void* ud, u8 old_id, u8 new_id, SetupStreamState&) {
                auto* cb = static_cast<SetupHookState*>(ud);
                cb->old_scenario = old_id;
                cb->new_scenario = new_id;
            },
    });

    const std::vector<u8> stream{
        static_cast<u8>(story::SetupControl::If),
        static_cast<u8>(SetupTestId::IsScenarioEqual),
        3u,
        0x20u,
        0x55u,
        0x00u,
        0x00u, // Handled by on_record hook -> sets script_vars[1] = 0x55, omitted from records
        0x10u,
        0x01u,
        0x02u,
        0x03u, // Passed through to result.records
        static_cast<u8>(story::SetupControl::SetScenarioIdByte),
        7u,
        static_cast<u8>(story::SetupControl::BlockEnd),
        static_cast<u8>(story::SetupControl::StreamEnd),
    };

    SetupStreamState sstate{};
    sstate.scenario_id = 3u;
    const SetupStreamResult sres = vm.Execute(stream, sstate);
    CHECK(sres.records_executed == 2u);
    REQUIRE(sres.records.size() == 1u);
    CHECK(sres.records[0].opcode == 0x10u);
    CHECK(sstate.script_vars[1] == 0x55u);
    CHECK(setup_cb.handled_custom == 1u);
    CHECK(setup_cb.branches_seen == 1u);
    CHECK(setup_cb.last_branch_result);
    CHECK(setup_cb.old_scenario == 3u);
    CHECK(setup_cb.new_scenario == 7u);
    CHECK(sres.final_scenario_id == 7u);
}

TEST_CASE("Field bridge elevation heights[], typed Heal lookup, and Inoculation clinic parity") {
    // 1. Bridge elevation lifted_corner_heights selects ground vs elevated bridge surface by actor Y.
    FieldMap bridge_map{};
    bridge_map.width = 4u;
    bridge_map.height = 4u;
    bridge_map.corner_heights.assign(16u, {0.0f, 0.0f, 0.0f, 0.0f});
    bridge_map.lifted_corner_heights.assign(16u, {0.0f, 0.0f, 0.0f, 0.0f});
    bridge_map.lifted_corner_heights[usize{1u} * 4u + 1u] = {2.0f, 2.0f, 2.0f, 2.0f};
    CHECK(FieldController::SampleWalkmeshHeight(bridge_map, 1.5, 1.5, 0.1) == doctest::Approx(0.0));
    CHECK(FieldController::SampleWalkmeshHeight(bridge_map, 1.5, 1.5, 1.8) == doctest::Approx(2.0));
    CHECK(FieldController::SampleCellHeightFixed(bridge_map, 1, 1, 0) == 0);
    CHECK(FieldController::SampleCellHeightFixed(bridge_map, 1, 1, 240) == 256);

    // 2. CampMenu field magic resolves Heal by typed retail ID (70) regardless of localized name.
    party::PartyRoster roster{};
    const CharacterId ryu = CreateMember(roster, "Ryu", 20, 100, 30, 30);
    roster.Find(ryu)->base.level = 12;
    GameContent localized_content{};
    Ability heal_fr{};
    heal_fr.name = "Soin";
    heal_fr.id = 70u;
    heal_fr.cost = 3u;
    heal_fr.power = 40u;
    localized_content.abilities.push_back(std::move(heal_fr));
    party::Inventory inv{.currency = 150};
    CampMenuBindings bindings{.roster = &roster, .inventory = &inv, .content = &localized_content};
    CampMenu menu{};
    menu.Open(CampMenuTab::Magic);
    (void)menu.Tick(0u, sdk::kInputConfirm, bindings);
    CHECK(roster.Find(ryu)->vitals.hp > 20);

    // 3. InoculationMenuController quotes level * 10Z, enforces single inoculation, and boosts resistance.
    u8 inoc_bits = 0u;
    CHECK(InoculationMenuController::QuoteCost(*roster.Find(ryu)) == 120);
    const auto applied = InoculationMenuController::ApplyInoculation(roster, inv, ryu, 0u, inoc_bits);
    CHECK(applied.result == InoculationResult::Applied);
    CHECK(applied.cost_zenny == 120);
    CHECK(inv.currency == 30);
    CHECK(inoc_bits == 1u);
    CHECK(roster.Find(ryu)->affinity.resistance[0] == 1u);
    const auto dup = InoculationMenuController::ApplyInoculation(roster, inv, ryu, 1u, inoc_bits);
    CHECK(dup.result == InoculationResult::AlreadyInoculated);
}

TEST_CASE("M4U CampMenu: L1/R1 tabs, Left/Right config/equip, cursor_memory, picker reset, item target & QuickHeal") {
    GameContent content{};
    Item herb{};
    herb.id = 1u;
    herb.category = 0u;
    herb.name = "Herb";
    herb.magnitude = 30u;
    Item wisdom{};
    wisdom.id = 2u;
    wisdom.category = 0u;
    wisdom.name = "Wisdom Seed";
    wisdom.magnitude = 15u;
    Item antidote{};
    antidote.id = 3u;
    antidote.category = 0u;
    antidote.name = "Antidote";
    antidote.magnitude = 0u;
    Item ammonia{};
    ammonia.id = 4u;
    ammonia.category = 0u;
    ammonia.name = "Ammonia";
    ammonia.magnitude = 0u;
    Item sword_a{};
    sword_a.id = 10u;
    sword_a.category = 1u;
    sword_a.slot = 0u;
    sword_a.name = "Iron Sword";
    sword_a.pwr = 8;
    Item sword_b{};
    sword_b.id = 11u;
    sword_b.category = 1u;
    sword_b.slot = 0u;
    sword_b.name = "Silver Sword";
    sword_b.pwr = 14;
    content.items = {herb, wisdom, antidote, ammonia, sword_a, sword_b};

    party::PartyRoster roster{};
    const CharacterId ryu = CreateMember(roster, "Ryu", 80, 100, 10, 30);
    const CharacterId nina = CreateMember(roster, "Nina", 0, 80, 5, 40);
    roster.Find(ryu)->ailments = StatusAilments{.mask = 0x80u};
    party::Inventory inv{};
    const StrID id_herb = ShopController::ItemStackId(0u, 1u);
    const StrID id_wisdom = ShopController::ItemStackId(0u, 2u);
    const StrID id_antidote = ShopController::ItemStackId(0u, 3u);
    const StrID id_ammonia = ShopController::ItemStackId(0u, 4u);
    party::AddStack(inv, id_herb, 2);
    party::AddStack(inv, id_wisdom, 1);
    party::AddStack(inv, id_antidote, 1);
    party::AddStack(inv, id_ammonia, 1);
    party::AddStack(inv, ShopController::ItemStackId(1u, 10u), 1);
    party::AddStack(inv, ShopController::ItemStackId(1u, 11u), 1);

    CampMenuConfig cfg{.window_skin = 0u, .message_speed = 1u, .cursor_memory = true};
    CampCursorMemory mem{};
    CampMenuBindings bindings{
        .roster = &roster, .inventory = &inv, .content = &content, .config = &cfg, .cursor_memory = &mem};

    CampMenu menu{};
    menu.Open(CampMenuTab::Item);

    // Move to row 2 (Antidote), switch to Equip via R1, verify cursor_memory saves row 2.
    (void)menu.Tick(sdk::kInputDown, 0u, bindings);
    (void)menu.Tick(sdk::kInputDown, 0u, bindings);
    CHECK(menu.SelectedRow() == 2u);
    (void)menu.Tick(0u, sdk::kInputNext, bindings);
    CHECK(menu.ActiveTab() == CampMenuTab::Equip);

    // Open multi-candidate equip picker, then switch tab via L1 -> picker must reset & Item row restored.
    (void)menu.Tick(0u, sdk::kInputConfirm, bindings);
    CHECK(menu.IsEquipPickerOpen());
    (void)menu.Tick(0u, sdk::kInputPrevious, bindings);
    CHECK(menu.ActiveTab() == CampMenuTab::Item);
    CHECK_FALSE(menu.IsEquipPickerOpen());
    CHECK(menu.EquipPickerRow() == 0u);
    CHECK(menu.SelectedRow() == 2u);

    // Closing and reopening a fresh CampMenu restores cursor_memory row.
    (void)menu.Tick(0u, sdk::kInputCancel, bindings);
    CHECK_FALSE(menu.IsOpen());
    CampMenu reopened{};
    reopened.Open(CampMenuTab::Item);
    (void)reopened.Tick(0u, 0u, bindings);
    CHECK(reopened.SelectedRow() == 2u);

    // Type-aware Antidote cures Ryu's poison via target-select sub-state.
    (void)reopened.Tick(0u, sdk::kInputConfirm, bindings);
    CHECK(reopened.IsItemTargetOpen());
    (void)reopened.Tick(0u, sdk::kInputConfirm, bindings);
    CHECK_FALSE(reopened.IsItemTargetOpen());
    CHECK(roster.Find(ryu)->ailments.mask == 0u);

    // Revive Nina with Ammonia using target select (row 2 after Antidote removed).
    (void)reopened.Tick(0u, sdk::kInputConfirm, bindings);
    (void)reopened.Tick(sdk::kInputDown, 0u, bindings);
    (void)reopened.Tick(0u, sdk::kInputConfirm, bindings);
    CHECK(roster.Find(nina)->vitals.hp == 40);

    // QuickHeal heals most-injured living ally (Nina 40/80 vs Ryu 80/100).
    CHECK(reopened.QuickHeal(bindings));
    CHECK(roster.Find(nina)->vitals.hp == 70);

    // Equip Left/Right switches active member and resets submenus.
    reopened.SelectTab(CampMenuTab::Equip);
    CHECK(reopened.SelectedMemberIndex() == 0u);
    (void)reopened.Tick(0u, sdk::kInputRight, bindings);
    CHECK(reopened.SelectedMemberIndex() == 1u);
    (void)reopened.Tick(0u, sdk::kInputLeft, bindings);
    CHECK(reopened.SelectedMemberIndex() == 0u);

    // Config Left decrements (-1 wrap) and Right increments (+1).
    reopened.SelectTab(CampMenuTab::Config);
    (void)reopened.Tick(0u, sdk::kInputLeft, bindings);
    CHECK(cfg.window_skin == 3u);
    (void)reopened.Tick(0u, sdk::kInputRight, bindings);
    CHECK(cfg.window_skin == 0u);
    (void)reopened.Tick(sdk::kInputDown, 0u, bindings);
    (void)reopened.Tick(0u, sdk::kInputLeft, bindings);
    CHECK(cfg.message_speed == 0u);
    (void)reopened.Tick(0u, sdk::kInputRight, bindings);
    CHECK(cfg.message_speed == 1u);
}

TEST_CASE("M4U Shop L1/R1 +/-10 max-affordable clamp, offer_equip prompt, and Inn repeated/skip") {
    GameContent content{};
    Item herb{};
    herb.id = 1u;
    herb.name = "Herb";
    herb.category = 0u;
    herb.price = 10;
    Item blade{};
    blade.id = 2u;
    blade.name = "Dirk";
    blade.category = 1u;
    blade.slot = 0u;
    blade.price = 25;
    blade.pwr = 5;
    content.items = {herb, blade};
    Shop store{};
    store.slots = {{0u, 1u}, {1u, 2u}};
    content.stores.push_back(store);

    party::Inventory inv{};
    inv.currency = 150;
    ShopController shop{};
    shop.Open(0u, content, ShopConfig{.offers_equip_on_buy = true});
    (void)shop.Tick(0u, sdk::kInputConfirm, content, inv); // Root -> Buy
    (void)shop.Tick(0u, sdk::kInputConfirm, content, inv); // Buy -> Quantity (Herb, 10Z each, max 15)
    CHECK(shop.Quantity() == 1u);
    (void)shop.Tick(0u, sdk::kInputNext, content, inv); // +10 -> 11
    CHECK(shop.Quantity() == 11u);
    (void)shop.Tick(0u, sdk::kInputNext, content, inv); // clamp to max affordable 15
    CHECK(shop.Quantity() == 15u);
    (void)shop.Tick(0u, sdk::kInputPrevious, content, inv); // -10 -> 5
    CHECK(shop.Quantity() == 5u);
    (void)shop.Tick(0u, sdk::kInputCancel, content, inv); // back to Buy list

    // Buy Dirk and verify buy-and-equip prompt triggers & equips on Confirm.
    party::PartyRoster roster{};
    const CharacterId ryu = CreateMember(roster, "Ryu", 50, 100, 10, 20);
    (void)shop.Tick(sdk::kInputDown, 0u, content, inv);
    (void)shop.Tick(0u, sdk::kInputConfirm, content, inv); // Quantity
    (void)shop.Tick(0u, sdk::kInputConfirm, content, inv); // Confirm
    (void)shop.Tick(0u, sdk::kInputConfirm, content, inv); // Buy Dirk
    CHECK(shop.IsEquipPromptOpen());
    shop.Tick(0u, sdk::kInputConfirm, content, inv, &roster);
    CHECK_FALSE(shop.IsEquipPromptOpen());
    CHECK(roster.Find(ryu)->unique_gear.Find(CampMenu::EquipSlotId(EquipSlot::Weapon)).Valid());

    // Inn accepts repeated mask for Yes/No toggle and supports skippable rest beat.
    InnController inn{};
    inn.Open(InnOffer{.base_cost = 10u});
    (void)inn.Tick(sdk::kInputDown, 0u, roster, inv);
    CHECK_FALSE(inn.SelectedYes());
    (void)inn.Tick(sdk::kInputUp, 0u, roster, inv);
    CHECK(inn.SelectedYes());
    CHECK(inn.Tick(0u, sdk::kInputConfirm, roster, inv) == InnOutcome::Rested);
    CHECK(inn.Mode() == InnMode::Resting);
    CHECK(inn.RestTicksRemaining() == InnController::kRestTransitionTicks);
    (void)inn.Tick(0u, sdk::kInputConfirm, roster, inv);
    CHECK(inn.Mode() == InnMode::Result);
}

TEST_CASE("M4U DialogueBox: Instant speed, dt-based pause timer, and UTF-8 codepoint wrapping") {
    DialogueBox box{};
    box.SetConfig(BoxConfig{.max_chars_per_line = 8u, .max_lines_per_page = 3u, .message_speed = 3u});
    RetailMessageRequest req{};
    req.raw_text = "Café résumé naïve!";
    box.Open(req);
    (void)box.Tick(1.0 / 60.0, 0u, 0u);
    CHECK(box.State() == BoxState::WaitPage);
    CHECK(box.VisiblePageText().find('\xEF') == Str::npos);
    CHECK(box.VisiblePageText().find("Café") != Str::npos);
    CHECK(box.VisiblePageText().find("résumé") != Str::npos);

    // Pause duration is frame-rate independent in seconds (12 ticks @ 60Hz = 0.2s).
    DialogueBox pause_box{};
    pause_box.SetConfig(BoxConfig{.max_chars_per_line = 38u, .max_lines_per_page = 3u, .message_speed = 3u});
    RetailMessageRequest pause_req{};
    pause_req.raw_text = "Hi[pause:12]Bye";
    pause_box.Open(pause_req);
    (void)pause_box.Tick(1.0 / 60.0, 0u, 0u);
    CHECK(pause_box.State() == BoxState::Paused);
    (void)pause_box.Tick(0.10, 0u, 0u);
    CHECK(pause_box.State() == BoxState::Paused);
    (void)pause_box.Tick(0.15, 0u, 0u);
    CHECK(pause_box.State() == BoxState::Typing);
    (void)pause_box.Tick(1.0 / 60.0, 0u, 0u);
    CHECK(pause_box.State() == BoxState::WaitPage);
    CHECK(pause_box.VisiblePageText() == "HiBye");
}

} // namespace
