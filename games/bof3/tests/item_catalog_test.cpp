#include <bof3/item_catalog.hpp>

#include <array>
#include <cstring>
#include <doctest/doctest.h>
#include <string_view>
#include <vector>

namespace {

using bof3::i32;
using bof3::i64;
using bof3::u16;
using bof3::u32;
using bof3::u8;
using namespace bof3::item_catalog;

struct Fixture {
    std::array<u8, 4 * kItemStride> items{};
    std::array<u8, 4 * kWeaponStride> weapons{};
    std::array<u8, 4 * kArmorStride> armors{};
    std::array<u8, 4 * kAccessoryStride> accessories{};
    std::array<u8, 4 * kVitalItemStride> vital_items{};

    Fixture() {
        auto put_u16 = [](u8* base, std::size_t off, u16 v) { std::memcpy(base + off, &v, sizeof(v)); };

        items[2 * kItemStride + kItemFlagsOffset] = 0x11u;
        items[2 * kItemStride + kItemTypeOffset] = 0xA3u;
        put_u16(items.data() + 2 * kItemStride, kItemDescriptionOffset, 0x1234u);

        weapons[1 * kWeaponStride + kWeaponEquipabilityOffset] = 0x35u;
        weapons[1 * kWeaponStride + kWeaponFlagsOffset] = 0x22u;
        weapons[1 * kWeaponStride + kWeaponTypeOffset] = 0xB4u;
        weapons[1 * kWeaponStride + kWeaponPowerOffset] = 0x4Du;
        put_u16(weapons.data() + 1 * kWeaponStride, kWeaponDescriptionOffset, 0x2345u);

        armors[3 * kArmorStride + kArmorEquipabilityOffset] = 0x57u;
        armors[3 * kArmorStride + kArmorFlagsOffset] = 0x33u;
        armors[3 * kArmorStride + kArmorTypeOffset] = 0xC5u;
        armors[3 * kArmorStride + kArmorPowerOffset] = 0x61u;
        put_u16(armors.data() + 3 * kArmorStride, kArmorDescriptionOffset, 0x3456u);

        accessories[2 * kAccessoryStride + kAccessoryEquipabilityOffset] = 0x79u;
        accessories[2 * kAccessoryStride + kAccessoryFlagsOffset] = 0x44u;
        accessories[2 * kAccessoryStride + kAccessoryTypeOffset] = 0xD6u;
        put_u16(accessories.data() + 2 * kAccessoryStride, kAccessoryDescriptionOffset, 0x4567u);

        put_u16(vital_items.data() + 1 * kVitalItemStride, kVitalItemDescriptionOffset, 0x5678u);
    }

    ItemTables tables() const noexcept {
        return ItemTables{
            .items = items.data(),
            .weapons = weapons.data(),
            .armors = armors.data(),
            .accessories = accessories.data(),
            .vital_items = vital_items.data(),
        };
    }
};

void* passthrough_table(const char*, const volatile void* base) {
    return const_cast<void*>(base);
}

TEST_CASE("item_catalog get_power reads weapon/armor power and returns 0 otherwise") {
    const Fixture fx;
    static std::vector<std::string_view> seen;
    seen.clear();
    auto hook = [](const char* name, const volatile void* base) -> void* {
        seen.emplace_back(name);
        return const_cast<void*>(base);
    };

    CHECK(get_power(kCategoryWeapon, 1u, fx.tables(), hook) == 0x4Du);
    CHECK(get_power(kCategoryArmor, 3u, fx.tables(), hook) == 0x61u);
    CHECK(get_power(kCategoryItem, 2u, fx.tables(), hook) == 0u);
    CHECK(get_power(kCategoryAccessory, 2u, fx.tables(), hook) == 0u);
    CHECK(get_power(kCategoryVital, 1u, fx.tables(), hook) == 0u);
    REQUIRE(seen.size() == 2u);
    CHECK(seen[0] == "weapons");
    CHECK(seen[1] == "armors");
}

TEST_CASE("item_catalog get_equipability hooks equipment categories only") {
    const Fixture fx;
    static std::vector<std::string_view> tables_seen;
    static i32 last_id = 0;
    static i64 last_val = 0;
    static i32 last_cat = 0;
    static i32 last_item = 0;
    static i32 hook_calls = 0;
    tables_seen.clear();
    hook_calls = 0;

    auto table_hook = [](const char* name, const volatile void* base) -> void* {
        tables_seen.emplace_back(name);
        return const_cast<void*>(base);
    };
    auto equip_hook = [](i32 id, i64 val, i32 cat, i32 item) -> i64 {
        ++hook_calls;
        last_id = id;
        last_val = val;
        last_cat = cat;
        last_item = item;
        return val ^ 0x0Fu;
    };

    CHECK(get_equipability(kCategoryWeapon, 1u, fx.tables(), table_hook, equip_hook) == (0x35u ^ 0x0Fu));
    CHECK(last_id == kHookCanEquip);
    CHECK(last_val == 0x35);
    CHECK(last_cat == kCategoryWeapon);
    CHECK(last_item == 1);

    CHECK(get_equipability(kCategoryArmor, 3u, fx.tables(), table_hook, equip_hook) == (0x57u ^ 0x0Fu));
    CHECK(last_cat == kCategoryArmor);
    CHECK(last_item == 3);

    CHECK(get_equipability(kCategoryAccessory, 2u, fx.tables(), table_hook, equip_hook) == (0x79u ^ 0x0Fu));
    CHECK(last_cat == kCategoryAccessory);
    CHECK(last_item == 2);

    CHECK(get_equipability(kCategoryItem, 2u, fx.tables(), table_hook, equip_hook) == 0xFFu);
    CHECK(get_equipability(kCategoryVital, 1u, fx.tables(), table_hook, equip_hook) == 0xFFu);
    CHECK(get_equipability(9u, 0u, fx.tables(), table_hook, equip_hook) == 0xFFu);
    CHECK(hook_calls == 3);
    REQUIRE(tables_seen.size() == 3u);
    CHECK(tables_seen[0] == "weapons");
    CHECK(tables_seen[1] == "armors");
    CHECK(tables_seen[2] == "accessories");
}

TEST_CASE("item_catalog get_description masks category and item id and reads u16 across all 5 tables") {
    const Fixture fx;
    CHECK(get_description(0x100 + kCategoryItem, 0x200 + 2, fx.tables(), passthrough_table) == 0x1234);
    CHECK(get_description(0x100 + kCategoryWeapon, 0x200 + 1, fx.tables(), passthrough_table) == 0x2345);
    CHECK(get_description(0x100 + kCategoryArmor, 0x200 + 3, fx.tables(), passthrough_table) == 0x3456);
    CHECK(get_description(0x100 + kCategoryAccessory, 0x200 + 2, fx.tables(), passthrough_table) == 0x4567);
    CHECK(get_description(0x100 + kCategoryVital, 0x200 + 1, fx.tables(), passthrough_table) == 0x5678);
    CHECK(get_description(0xFF, 2, fx.tables(), passthrough_table) == 0x1234);
}

TEST_CASE("item_catalog get_flags returns zero for vital items and reads table flags otherwise") {
    const Fixture fx;
    CHECK(get_flags(0x300u + kCategoryItem, 0x400u + 2u, fx.tables(), passthrough_table) == 0x11u);
    CHECK(get_flags(0x300u + kCategoryWeapon, 0x400u + 1u, fx.tables(), passthrough_table) == 0x22u);
    CHECK(get_flags(0x300u + kCategoryArmor, 0x400u + 3u, fx.tables(), passthrough_table) == 0x33u);
    CHECK(get_flags(0x300u + kCategoryAccessory, 0x400u + 2u, fx.tables(), passthrough_table) == 0x44u);
    CHECK(get_flags(0x300u + kCategoryVital, 0x400u + 1u, fx.tables(), passthrough_table) == 0u);
    CHECK(get_flags(0xFEu, 2u, fx.tables(), passthrough_table) == 0x11u);
}

TEST_CASE("item_catalog get_icon returns low nibble of type and defaults to items table") {
    const Fixture fx;
    CHECK(get_icon(0x100 + kCategoryItem, 0x200 + 2, fx.tables(), passthrough_table) == 0x3);
    CHECK(get_icon(0x100 + kCategoryWeapon, 0x200 + 1, fx.tables(), passthrough_table) == 0x4);
    CHECK(get_icon(0x100 + kCategoryArmor, 0x200 + 3, fx.tables(), passthrough_table) == 0x5);
    CHECK(get_icon(0x100 + kCategoryAccessory, 0x200 + 2, fx.tables(), passthrough_table) == 0x6);
    CHECK(get_icon(kCategoryVital, 2, fx.tables(), passthrough_table) == 0x3);
}

} // namespace
