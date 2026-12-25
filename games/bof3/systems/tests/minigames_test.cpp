#include <bof3/assets/import/retail_adapter.hpp>
#include <bof3/systems/field/fairy_village_controller.hpp>
#include <bof3/systems/field/fishing_controller.hpp>
#include <bof3/systems/field/menu_overlay_helpers.hpp>

#include <cstdlib>
#include <doctest/doctest.h>

namespace {

using namespace bof3;
using namespace bof3::minigames;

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

    // Tech rhythm builds tech meter and streak
    CHECK(fish.TriggerTech(1u) == TechRating::Good);
    CHECK(fish.TriggerTech(2u) == TechRating::Great);
    CHECK(fish.TriggerTech(3u) == TechRating::Tech);
    CHECK(fish.TechMeter() > 0.3f);

    // Step underwater until a fish bites, then reel in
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

    // Wired Manillo shop: fish barter + coin purchase
    systems::Inventory inv{};
    fish.OpenManilloShop();
    CHECK(fish.PurchaseManilloTrade(0u, &inv, false));
    CHECK(systems::StackCount(inv, menu::ShopController::ItemStackId(0u, 101u)) == 1);
    CHECK(fish.BagCount(56u) == 0u);

    fish.AddCoins(20u);
    CHECK(fish.PurchaseManilloTrade(0u, &inv, true));
    CHECK(systems::StackCount(inv, menu::ShopController::ItemStackId(0u, 101u)) == 2);
    CHECK(fish.TradesCompleted() == 2u);

    // Render emission
    overlays::PsxPrimEmitter emitter{};
    const auto rstats = fish.Render(emitter);
    CHECK(rstats.water_quads == 1u);
    CHECK(rstats.sprites_emitted >= 4u);
}

TEST_CASE("commu00..05 FairyVillageController covers jobs, shops, copy shop, casino slots/numbers, art, expeditions") {
    const auto db = MakeUnitMinigamesCatalog();
    const bof3::core::CatalogView view{db};

    FairyVillageController village{};
    village.HydrateFromCatalog(view);
    CHECK(village.FairyCount() == 1u);
    CHECK(village.ExpeditionTableCount() == 1u);
    CHECK(village.GiftCount() == 1u);
    CHECK(village.NumbersPrizeCount() == 1u);

    // Population growth, hunting, building
    CHECK(village.GrowPopulation(4u) == 4u);
    CHECK(village.FairyCount() == 5u);
    sim::EventBus bus{};
    REQUIRE(village.AssignJob(0u, FairyJob::Hunt, 0u, &bus));
    const u32 food_before = village.FoodStock();
    village.StepTicks(2u);
    CHECK(village.FoodStock() > food_before);

    // Build all key commu00..05 rooms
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

    // Copy shop
    systems::Inventory inv{};
    REQUIRE(village.SubmitCopyOrder(2u, 15u, 200u, 2u));
    village.StepTicks(2u, &inv);
    const auto order = village.CollectCopyOrder(2u, &inv);
    REQUIRE(order.has_value());
    CHECK(systems::StackCount(inv, menu::ShopController::ItemStackId(0u, 15u)) == 2);

    // Casino Numbers & Slots
    const auto num = village.PlayNumbersGame(3u, 42u, 0u, &inv, 42u);
    CHECK(num.won);
    CHECK(systems::StackCount(inv, menu::ShopController::ItemStackId(0u, 88u)) == 1);

    const auto spin = village.SpinSlots(3u, 10u);
    CHECK(spin.bet == 10u);

    // Music Jukebox & Art Gallery
    CHECK(village.SelectJukeboxTrack(4u, 7u));
    CHECK(village.SelectedJukeboxTrack() == 7u);
    CHECK(village.UnlockArtwork(5u, 3u));
    CHECK(village.UnlockedArtworks().size() == 1u);

    // Scholar & Fortune Gift
    CHECK_FALSE(village.ConsultScholar(6u).empty());
    village.RecordBattles(10u);
    const auto gift = village.ClaimFortuneGift(7u, &inv);
    REQUIRE(gift.has_value());
    CHECK(systems::StackCount(inv, menu::ShopController::ItemStackId(0u, 77u)) == 1);

    // Explorer Expedition
    REQUIRE(village.LaunchExpedition(0u, ExpeditionTier::Daytrip, 2u));
    village.StepTicks(2u, &inv);
    REQUIRE(village.ActiveExpeditions().size() == 1u);
    CHECK(village.ActiveExpeditions()[0].completed);

    // Render emission
    overlays::PsxPrimEmitter emitter{};
    const auto stats = village.Render(emitter);
    CHECK(stats.room_quads == village.RoomCount());
    CHECK(stats.fairy_sprites == village.FairyCount());
}

TEST_CASE("overlays/menu/ helpers cover Gene Splicing, Master Apprenticeship, Skill Ink, Save, Shisu, Bate") {
    // 1. Gene Splicing
    party::DragonCatalog dragons{};
    GeneSpliceMenuController gene_menu{};
    const std::array<party::GeneId, 3> unlocked{party::GeneId::Flame, party::GeneId::Force, party::GeneId::Infinity};
    gene_menu.Open(&dragons, unlocked);
    CHECK(gene_menu.ToggleGene(party::GeneId::Flame));
    CHECK(gene_menu.ToggleGene(party::GeneId::Force));
    const auto preview = gene_menu.Preview();
    CHECK(preview.gene_count == 2u);
    const auto confirmed = gene_menu.Confirm();
    REQUIRE(confirmed.has_value());
    CHECK_FALSE(gene_menu.IsOpen());

    // 2. Master Apprenticeship (including Lang Cupid's Lyre special reward)
    party::MasterRoster masters{};
    entt::registry reg{};
    const auto ryu = reg.create();
    reg.emplace<party::CharacterProgression>(ryu);
    MasterMenuController master_menu{};
    master_menu.Open(&masters, party::MasterId::Lang);
    REQUIRE(master_menu.EnrollMember(reg, ryu));
    auto& app = reg.get<party::MasterApprenticeship>(ryu);
    app.levels_under_master = party::kSpecialMasterRewardLevels;
    const auto status = master_menu.InspectMember(reg, ryu);
    CHECK(status.special_reward_ready);
    systems::Inventory inv{};
    CHECK(master_menu.ClaimSpecialReward(reg, ryu, &inv));
    CHECK(systems::StackCount(inv, menu::ShopController::ItemStackId(3u, party::kCupidsLyreAccessoryId)) == 1);

    // 3. Skill Ink & Party Swap
    const auto nina = reg.create();
    auto& ryu_notes = reg.emplace<menu::SkillNoteBook>(ryu);
    ryu_notes.AddSkill(55u);
    using namespace ::core::literals;
    (void)systems::AddStack(inv, "item.skill_ink"_id, 1);

    SkillInkMenuController ink_menu{};
    ink_menu.Open(false);
    CHECK(ink_menu.TransferSkill(reg, inv, ryu, nina, 55u));
    CHECK(systems::StackCount(inv, "item.skill_ink"_id) == 0);
    CHECK(reg.get<menu::SkillNoteBook>(nina).HasSkill(55u));

    // 4. Save / Shisu / Bate submenus
    SubmenuOverlayController sub{};
    sub.OpenSave(save::MemoryCardPort::Port1);
    save::RetailSaveData save_data{};
    save_data.zenny = 1234u;
    const auto saved = sub.SaveToSlot(1u, save_data);
    REQUIRE(saved.has_value());
    const auto loaded = sub.LoadFromSlot(1u);
    REQUIRE(loaded.has_value());
    CHECK(loaded->data.zenny == 1234u);

    sub.OpenShisu();
    CHECK(sub.AddShisuTopping(1u));
    CHECK(sub.AddShisuTopping(3u));
    CHECK(sub.FinalizeShisuDish() > 0u);
    CHECK(sub.ShisuState().completed);

    sub.OpenBate(2u);
    sub.SelectBateEquipmentSlot(menu::EquipSlot::Armor);
    CHECK(sub.BateContestant() == 2u);
    CHECK(sub.BateEquipSlot() == menu::EquipSlot::Armor);
}

TEST_CASE("Real-disc hydration of area030 Fishing and commu00..05 Fairy Village from BOF3_DISC") {
    const char* source = std::getenv("BOF3_DISC");
    if (source == nullptr || source[0] == '\0') return;

    sim::ContentPackage pkg{};
    ::core::Str error{};
    REQUIRE_MESSAGE(engine_load_content(source, &pkg, &error), error);
    const auto content = std::static_pointer_cast<const bof3::GameContent>(pkg.data);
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

} // namespace
