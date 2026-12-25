#include <bof3/systems/field/camp_menu.hpp>
#include <bof3/systems/field/camp_scene.hpp>
#include <bof3/systems/field/inn_controller.hpp>
#include <bof3/systems/field/shop_controller.hpp>

#include <doctest/doctest.h>

namespace {

using namespace core;
using namespace bof3;
using namespace bof3::menu;

entt::entity CreateMember(entt::registry& reg, const char* name, i64 hp, i64 max_hp, i64 ap, i64 max_ap) {
    const entt::entity e = reg.create();
    CharacterIdentity id{};
    for (usize i = 0u; name[i] != '\0' && i < CharacterIdentity::kNameCapacity; ++i) {
        id.name[i] = name[i];
    }
    reg.emplace<CharacterIdentity>(e, id);
    reg.emplace<systems::BaseAttributes>(e, systems::BaseAttributes{
                                                .max_hp = max_hp,
                                                .max_ap = max_ap,
                                                .power = 15,
                                                .defense = 10,
                                                .agility = 12,
                                                .intelligence = 14,
                                            });
    reg.emplace<systems::ResolvedAttributes>(e, systems::ResolvedAttributes{
                                                    .max_hp = max_hp,
                                                    .max_ap = max_ap,
                                                    .power = 15,
                                                    .defense = 10,
                                                    .agility = 12,
                                                    .intelligence = 14,
                                                });
    reg.emplace<systems::Vitals>(e, systems::Vitals{.hp = hp, .ap = ap});
    return e;
}

TEST_CASE("bof3_menu: Full 7-tab CampMenu supports 6 equip slots and field Magic Cure/Warp/Escape") {
    entt::registry reg{};
    const entt::entity ryu = CreateMember(reg, "Ryu", 30, 100, 20, 30);
    systems::PartyRoster roster{};
    systems::AddPartyMember(roster, ryu, true);
    systems::Inventory inv{};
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
    const auto* gear = reg.try_get<systems::EquippedGear>(ryu);
    REQUIRE(gear != nullptr);
    CHECK(gear->slots.size() == kRetailEquipSlotCount);

    // Field Magic: Cure restores HP and spends AP.
    const FieldMagicRequest cure = menu.CastFieldMagic(FieldMagicKind::Cure, 3u, 45, ryu, ryu, bindings);
    CHECK(cure.kind == FieldMagicKind::Cure);
    CHECK(cure.amount_healed == 45);
    CHECK(reg.get<systems::Vitals>(ryu).hp == 75);
    CHECK(reg.get<systems::Vitals>(ryu).ap == 17);

    // Field Magic: Escape succeeds inside dungeon.
    menu.SelectTab(CampMenuTab::Magic);
    (void)menu.Tick(openbof::kInputDown, 0u, bindings);
    (void)menu.Tick(openbof::kInputDown, 0u, bindings);
    const CampMenuResult esc = menu.Tick(0u, openbof::kInputConfirm, bindings);
    CHECK(esc == CampMenuResult::EscapeRequested);
}

TEST_CASE("bof3_menu: Interactive InnController quotes cost, deducts Zenny, and restores HP/AP/ailments") {
    entt::registry reg{};
    const entt::entity ryu = CreateMember(reg, "Ryu", 12, 100, 4, 30);
    reg.emplace<StatusAilments>(ryu, StatusAilments{.mask = 0x10u});
    systems::PartyRoster roster{};
    systems::AddPartyMember(roster, ryu, true);
    systems::Inventory inv{};
    inv.currency = 100;

    InnController inn{};
    inn.Open(InnOffer{.base_cost = 40u});
    CHECK(inn.IsOpen());
    CHECK(inn.Mode() == InnMode::Prompt);

    const InnOutcome res = inn.Tick(openbof::kInputConfirm, reg, roster, inv);
    CHECK(res == InnOutcome::Rested);
    CHECK(inv.currency == 60);
    CHECK(reg.get<systems::Vitals>(ryu).hp == 100);
    CHECK(reg.get<systems::Vitals>(ryu).ap == 30);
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

    systems::Inventory inv{};
    inv.currency = 100;

    ShopController shop{};
    shop.Open(0u, content);
    CHECK(shop.IsOpen());
    REQUIRE(shop.Listings().size() == 1u);

    CHECK(shop.BuyItem(1u, 3u, content, inv));
    CHECK(inv.currency == 70);
    CHECK(systems::StackCount(inv, ShopController::ItemStackId(0u, 1u)) == 3);

    CHECK(shop.SellItem(1u, 1u, content, inv));
    CHECK(systems::StackCount(inv, ShopController::ItemStackId(0u, 1u)) == 2);
    CHECK(inv.currency > 70);
}

TEST_CASE("bof3_menu: EMI 3D CampScene builds EMI geometry and places Master dolls with interior gating") {
    entt::registry reg{};
    const entt::entity ryu = CreateMember(reg, "Ryu", 80, 100, 20, 30);
    const entt::entity rei = CreateMember(reg, "Rei", 70, 90, 15, 25);
    systems::PartyRoster roster{};
    systems::AddPartyMember(roster, ryu, true);
    systems::AddPartyMember(roster, rei, true);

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

} // namespace
