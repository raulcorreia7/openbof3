#include <bof3/systems/field/camp_menu.hpp>
#include <bof3/systems/field/camp_scene.hpp>
#include <bof3/systems/field/inn_controller.hpp>
#include <bof3/systems/field/shop_controller.hpp>

#include <doctest/doctest.h>

namespace {

using namespace core;
using namespace bof3;
using namespace bof3::menu;

sim::Entity CreateMember(sim::EntityStore& reg, const char* name, i64 hp, i64 max_hp, i64 ap, i64 max_ap) {
    const sim::Entity e = reg.create();
    CharacterIdentity id{};
    for (usize i = 0u; name[i] != '\0' && i < CharacterIdentity::kNameCapacity; ++i) {
        id.name[i] = name[i];
    }
    reg.emplace<CharacterIdentity>(e, id);
    reg.emplace<party::BaseAttributes>(e, party::BaseAttributes{
                                              .max_hp = max_hp,
                                              .max_ap = max_ap,
                                              .power = 15,
                                              .defense = 10,
                                              .agility = 12,
                                              .intelligence = 14,
                                          });
    reg.emplace<party::ResolvedAttributes>(e, party::ResolvedAttributes{
                                                  .max_hp = max_hp,
                                                  .max_ap = max_ap,
                                                  .power = 15,
                                                  .defense = 10,
                                                  .agility = 12,
                                                  .intelligence = 14,
                                              });
    reg.emplace<party::Vitals>(e, party::Vitals{.hp = hp, .ap = ap});
    return e;
}

TEST_CASE("bof3_menu: Full 7-tab CampMenu supports 6 equip slots and field Magic Cure/Warp/Escape") {
    sim::EntityStore reg{};
    const sim::Entity ryu = CreateMember(reg, "Ryu", 30, 100, 20, 30);
    party::PartyRoster roster{};
    party::AddPartyMember(roster, ryu, true);
    party::Inventory inv{};
    CampMenuConfig cfg{};

    CampMenuBindings bindings{
        .registry = &reg,
        .roster = &roster,
        .inventory = &inv,
        .config = &cfg,
        .in_dungeon = true,
    };

    CampMenu menu{};
    menu.Open(CampMenuTab::Item);
    CHECK(menu.IsOpen());
    CHECK(CampMenu::TabName(CampMenuTab::Item) == "Item");
    CHECK(CampMenu::TabName(CampMenuTab::Config) == "Config");

    // 6-slot equipment check: equip Weapon, Shield, Helm, Armor, Acc1, Acc2.
    const std::array<EquipSlot, kRetailEquipSlotCount> all_slots{
        EquipSlot::Weapon, EquipSlot::Shield, EquipSlot::Helm, EquipSlot::Armor, EquipSlot::Acc1, EquipSlot::Acc2,
    };
    for (usize i = 0u; i < all_slots.size(); ++i) {
        Item eq{};
        eq.id = static_cast<u32>(10u + i);
        eq.name = Str(CampMenu::EquipSlotName(all_slots[i]));
        eq.pwr = 2;
        eq.def = 3;
        CHECK(CampMenu::EquipItem(reg, ryu, inv, eq, all_slots[i], 1u));
    }
    const auto* gear = reg.try_get<party::EquippedGear>(ryu);
    REQUIRE(gear != nullptr);
    CHECK(gear->slots.size() == kRetailEquipSlotCount);

    // Field Magic: Cure restores HP and spends AP.
    const FieldMagicRequest cure = menu.CastFieldMagic(FieldMagicKind::Cure, 3u, 45, ryu, ryu, bindings);
    CHECK(cure.kind == FieldMagicKind::Cure);
    CHECK(cure.amount_healed == 45);
    CHECK(reg.get<party::Vitals>(ryu).hp == 75);
    CHECK(reg.get<party::Vitals>(ryu).ap == 17);

    // Field Magic: Escape succeeds inside dungeon.
    menu.SelectTab(CampMenuTab::Magic);
    (void)menu.Tick(openbof::kInputDown, 0u, bindings);
    (void)menu.Tick(openbof::kInputDown, 0u, bindings);
    const CampMenuResult esc = menu.Tick(0u, openbof::kInputConfirm, bindings);
    CHECK(esc == CampMenuResult::EscapeRequested);
}

TEST_CASE("bof3_menu: Interactive InnController quotes cost, deducts Zenny, and restores HP/AP/ailments") {
    sim::EntityStore reg{};
    const sim::Entity ryu = CreateMember(reg, "Ryu", 12, 100, 4, 30);
    reg.emplace<StatusAilments>(ryu, StatusAilments{.mask = 0x10u});
    party::PartyRoster roster{};
    party::AddPartyMember(roster, ryu, true);
    party::Inventory inv{};
    inv.currency = 100;

    InnController inn{};
    inn.Open(InnOffer{.base_cost = 40u});
    CHECK(inn.IsOpen());
    CHECK(inn.Mode() == InnMode::Prompt);

    const InnOutcome res = inn.Tick(openbof::kInputConfirm, reg, roster, inv);
    CHECK(res == InnOutcome::Rested);
    CHECK(inv.currency == 60);
    CHECK(reg.get<party::Vitals>(ryu).hp == 100);
    CHECK(reg.get<party::Vitals>(ryu).ap == 30);
    CHECK(reg.get<StatusAilments>(ryu).mask == 0u);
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
    sim::EntityStore reg{};
    const sim::Entity ryu = CreateMember(reg, "Ryu", 80, 100, 20, 30);
    const sim::Entity rei = CreateMember(reg, "Rei", 70, 90, 15, 25);
    party::PartyRoster roster{};
    party::AddPartyMember(roster, ryu, true);
    party::AddPartyMember(roster, rei, true);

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
    camp.Enter(1u, &emi_camp, reg, roster, masters);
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
    // 1 leader + 1 companion + 2 Master dolls = 4 sprites.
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

    const core::StrID potion_stack_id = ShopController::ItemStackId(0u, 7u);
    const core::StrID sword_name_id = core::StrID(sword.name);
    REQUIRE(CampMenu::FindItemByStackId(&content, potion_stack_id) != nullptr);
    CHECK(CampMenu::FindItemByStackId(&content, potion_stack_id)->name == "Vitamin");
    REQUIRE(CampMenu::FindItemByStackId(&content, sword_name_id) != nullptr);
    CHECK(CampMenu::FindItemByStackId(&content, sword_name_id)->id == 12u);

    sim::EntityStore reg{};
    const sim::Entity ryu = CreateMember(reg, "Ryu", 10, 120, 20, 30);
    party::PartyRoster roster{};
    party::AddPartyMember(roster, ryu, true);
    party::Inventory inv{};
    party::AddStack(inv, potion_stack_id, 2);
    party::AddStack(inv, sword_name_id, 1);

    CampMenuBindings bindings{
        .registry = &reg,
        .roster = &roster,
        .inventory = &inv,
        .content = &content,
    };

    CampMenu menu{};
    menu.Open(CampMenuTab::Item);

    // Row 0: consumable Vitamin heals by its real magnitude (85).
    (void)menu.Tick(0u, openbof::kInputConfirm, bindings);
    CHECK(reg.get<party::Vitals>(ryu).hp == 95);
    CHECK(party::StackCount(inv, potion_stack_id) == 1);
    CHECK(menu.StatusText() == "Used Vitamin.");

    // Row 1: non-consumable weapon is rejected and not consumed.
    (void)menu.Tick(openbof::kInputDown, 0u, bindings);
    (void)menu.Tick(0u, openbof::kInputConfirm, bindings);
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
    mail.slot = 0u; // Category fallback -> EquipSlot::Armor.
    mail.name = "Chain Mail";
    mail.def = 12;
    content.items.push_back(mail);

    sim::EntityStore reg{};
    const sim::Entity ryu = CreateMember(reg, "Ryu", 100, 100, 30, 30);
    party::PartyRoster roster{};
    party::AddPartyMember(roster, ryu, true);
    party::Inventory inv{};
    const core::StrID sword_id = ShopController::ItemStackId(1u, 20u);
    const core::StrID mail_id = ShopController::ItemStackId(2u, 21u);
    party::AddStack(inv, sword_id, 1);
    party::AddStack(inv, mail_id, 1);

    CampMenuBindings bindings{
        .registry = &reg,
        .roster = &roster,
        .inventory = &inv,
        .content = &content,
    };

    CampMenu menu{};
    menu.Open(CampMenuTab::Equip);

    // Weapon slot: equips Iron Blade and removes 1 from stack.
    (void)menu.Tick(0u, openbof::kInputConfirm, bindings);
    CHECK(menu.StatusText() == "Equipped Iron Blade.");
    CHECK(party::StackCount(inv, sword_id) == 0);
    const auto* gear = reg.try_get<party::EquippedGear>(ryu);
    REQUIRE(gear != nullptr);
    const sim::Entity equipped_weapon = gear->find(CampMenu::EquipSlotId(EquipSlot::Weapon));
    REQUIRE(equipped_weapon != sim::kNullEntity);
    CHECK(reg.get<party::UniqueItem>(equipped_weapon).display_name == "Iron Blade");

    // Shield slot has no matching gear.
    menu.SelectEquipSlot(EquipSlot::Shield);
    (void)menu.Tick(0u, openbof::kInputConfirm, bindings);
    CHECK(menu.StatusText() == "No gear for slot.");

    // Armor slot equips Chain Mail via slot==0 category fallback.
    menu.SelectEquipSlot(EquipSlot::Armor);
    (void)menu.Tick(0u, openbof::kInputConfirm, bindings);
    CHECK(menu.StatusText() == "Equipped Chain Mail.");
    CHECK(party::StackCount(inv, mail_id) == 0);

    // Unequip Armor via Menu input.
    (void)menu.Tick(0u, openbof::kInputMenu, bindings);
    CHECK(menu.StatusText() == "Unequipped Armor.");
    CHECK(gear->find(CampMenu::EquipSlotId(EquipSlot::Armor)) == sim::kNullEntity);
}

TEST_CASE("bof3_menu: CampMenu TickSkill bounds cursor, transfers skills, and TickFormation names formations") {
    using namespace core::literals;

    sim::EntityStore reg{};
    const sim::Entity ryu = CreateMember(reg, "Ryu", 100, 100, 30, 30);
    const sim::Entity nina = CreateMember(reg, "Nina", 80, 80, 40, 40);
    auto& ryu_book = reg.emplace<SkillNoteBook>(ryu);
    ryu_book.AddSkill(101u);
    ryu_book.AddSkill(102u);

    party::PartyRoster roster{};
    party::AddPartyMember(roster, ryu, true);
    party::AddPartyMember(roster, nina, true);
    party::Inventory inv{};

    CampMenuBindings bindings{
        .registry = &reg,
        .roster = &roster,
        .inventory = &inv,
    };

    CampMenu menu{};
    menu.Open(CampMenuTab::Skill);

    // Bounded scrolling wraps over the 2 skills instead of growing unboundedly.
    (void)menu.Tick(openbof::kInputDown, 0u, bindings);
    CHECK(menu.SelectedRow() == 1u);
    (void)menu.Tick(openbof::kInputDown, 0u, bindings);
    CHECK(menu.SelectedRow() == 0u);

    // Without Skill Ink, transfer reports missing ink/recipient.
    (void)menu.Tick(0u, openbof::kInputConfirm, bindings);
    CHECK(menu.StatusText() == "Need Skill Ink or recipient.");

    // With Skill Ink, transfer succeeds and consumes 1 ink.
    party::AddStack(inv, "item.skill_ink"_id, 1);
    (void)menu.Tick(0u, openbof::kInputConfirm, bindings);
    CHECK(menu.StatusText() == "Skill transferred.");
    CHECK(party::StackCount(inv, "item.skill_ink"_id) == 0);
    REQUIRE(reg.try_get<SkillNoteBook>(nina) != nullptr);
    CHECK(reg.get<SkillNoteBook>(nina).HasSkill(101u));

    // Confirming again reports already learned.
    (void)menu.Tick(0u, openbof::kInputConfirm, bindings);
    CHECK(menu.StatusText() == "Already learned.");

    // Formation tab reports human-readable formation name.
    menu.SelectTab(CampMenuTab::Formation);
    (void)menu.Tick(openbof::kInputDown, 0u, bindings);
    (void)menu.Tick(0u, openbof::kInputConfirm, bindings);
    CHECK(menu.SelectedFormation() == battle::FormationId::Attack);
    CHECK(menu.StatusText() == "Formation set to Attack.");
}

TEST_CASE(
    "bof3_menu: Equip swap preserves stacks, multi-candidate picker works, field Purify/Revive, and Diary slots") {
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

    sim::EntityStore reg{};
    const sim::Entity ryu = CreateMember(reg, "Ryu", 100, 100, 30, 30);
    const sim::Entity nina = CreateMember(reg, "Nina", 0, 80, 20, 40);
    reg.emplace<StatusAilments>(ryu, StatusAilments{.mask = 0x80u});
    party::PartyRoster roster{};
    party::AddPartyMember(roster, ryu, true);
    party::AddPartyMember(roster, nina, true);
    party::Inventory inv{};
    const core::StrID id_a = ShopController::ItemStackId(1u, 30u);
    const core::StrID id_b = ShopController::ItemStackId(1u, 31u);
    party::AddStack(inv, id_a, 1);
    party::AddStack(inv, id_b, 1);

    CampMenuBindings bindings{.registry = &reg, .roster = &roster, .inventory = &inv, .content = &content};
    CampMenu menu{};
    menu.Open(CampMenuTab::Equip);

    // 2 matching weapons -> Confirm opens candidate picker; Down picks Steel Sword; Confirm equips it.
    (void)menu.Tick(0u, openbof::kInputConfirm, bindings);
    CHECK(menu.IsEquipPickerOpen());
    (void)menu.Tick(openbof::kInputDown, 0u, bindings);
    CHECK(menu.EquipPickerRow() == 1u);
    (void)menu.Tick(0u, openbof::kInputConfirm, bindings);
    CHECK_FALSE(menu.IsEquipPickerOpen());
    CHECK(menu.StatusText() == "Equipped Steel Sword.");
    CHECK(party::StackCount(inv, id_b) == 0);
    CHECK(party::StackCount(inv, id_a) == 1);

    // Now only 1 weapon remains in inventory -> Confirm swaps directly AND returns Steel Sword to stack!
    (void)menu.Tick(0u, openbof::kInputConfirm, bindings);
    CHECK(menu.StatusText() == "Equipped Bronze Sword.");
    CHECK(party::StackCount(inv, id_a) == 0);
    CHECK(party::StackCount(inv, id_b) == 1);

    // Field Magic Purify clears status; Revive revives KO'd ally.
    (void)menu.CastFieldMagic(FieldMagicKind::Purify, 2u, 0, ryu, ryu, bindings);
    CHECK(reg.get<StatusAilments>(ryu).mask == 0u);
    (void)menu.CastFieldMagic(FieldMagicKind::Revive, 5u, 0, ryu, nina, bindings);
    CHECK(reg.get<party::Vitals>(nina).hp == 40);

    // CampScene Diary slot picker cycles slots/ports and emits SaveDiarySlot.
    CampScene camp{};
    camp.Enter(24u, nullptr, reg, roster);
    Vec3 diary_pos{0.0f};
    for (const auto& st : camp.Stations()) {
        if (st.kind == CampStationKind::DiaryPedestal) diary_pos = st.position;
    }
    camp.SetLeaderPosition(diary_pos);
    const auto open_out = camp.Tick(1.0 / 30.0, 0.0f, 0.0f, openbof::kInputConfirm, reg, roster);
    CHECK(open_out.action == CampAction::OpenDiary);
    CHECK(camp.IsDiaryOpen());
    (void)camp.Tick(1.0 / 30.0, 0.0f, 0.0f, openbof::kInputDown, reg, roster);
    (void)camp.Tick(1.0 / 30.0, 0.0f, 0.0f, openbof::kInputRight, reg, roster);
    CHECK(camp.DiarySlot() == 2u);
    CHECK(camp.DiaryPortIndex() == 1u);
    const auto save_out = camp.Tick(1.0 / 30.0, 0.0f, 0.0f, openbof::kInputConfirm, reg, roster);
    CHECK(save_out.action == CampAction::SaveDiarySlot);
    CHECK(save_out.diary_slot == 2u);
    CHECK(save_out.diary_port_index == 1u);
}

} // namespace
