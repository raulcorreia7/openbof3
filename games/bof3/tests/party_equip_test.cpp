#include <bof3/party_equip.hpp>

#include <array>
#include <cstring>
#include <doctest/doctest.h>
#include <string_view>
#include <vector>

namespace {

using bof3::i16;
using bof3::i32;
using bof3::u16;
using bof3::u32;
using bof3::u8;

TEST_CASE("party_equip battlers_show and battlers_hide toggle only ACTOR_FLAG_HIDDEN") {
    std::array<u8, 3u * bof3::party_equip::kBattleMemberStride> members{};
    members[0] = 0x5Au;
    members[bof3::party_equip::kBattleMemberStride] = 0x12u;
    members[2u * bof3::party_equip::kBattleMemberStride] = 0xFFu;

    bof3::party_equip::battlers_show(members.data());
    CHECK(members[0] == 0x1Au);
    CHECK(members[bof3::party_equip::kBattleMemberStride] == 0x12u);
    CHECK(members[2u * bof3::party_equip::kBattleMemberStride] == 0xBFu);

    bof3::party_equip::battlers_hide(members.data());
    CHECK(members[0] == 0x5Au);
    CHECK(members[bof3::party_equip::kBattleMemberStride] == 0x52u);
    CHECK(members[2u * bof3::party_equip::kBattleMemberStride] == 0xFFu);
}

TEST_CASE("party_equip preview_equip_stats patches copy and reports [pow,def,int,agi] order") {
    std::array<u8, bof3::party_equip::kSaveCharactersOffset + 2u * bof3::party_equip::kCharacterSize> save{};
    const std::size_t base = bof3::party_equip::kSaveCharactersOffset + bof3::party_equip::kCharacterSize;

    auto write_u16 = [](u8* ptr, u16 val) { std::memcpy(ptr, &val, sizeof(u16)); };
    write_u16(save.data() + base + bof3::party_equip::kStatsPowerOffset, 100u);
    write_u16(save.data() + base + bof3::party_equip::kStatsDefenseOffset, 50u);
    write_u16(save.data() + base + bof3::party_equip::kStatsAgilityOffset, 30u);
    write_u16(save.data() + base + bof3::party_equip::kStatsIntelligenceOffset, 40u);

    static std::array<u8, 6> seen_patch{};
    auto rebuild = [](u8* copy) {
        std::memcpy(seen_patch.data(), copy + bof3::party_equip::kCharacterEquipOffset, 6u);
        auto w = [](u8* p, u16 v) { std::memcpy(p, &v, sizeof(u16)); };
        w(copy + bof3::party_equip::kStatsPowerOffset, 120u);        // higher -> 3
        w(copy + bof3::party_equip::kStatsDefenseOffset, 40u);       // lower -> 2
        w(copy + bof3::party_equip::kStatsIntelligenceOffset, 40u);  // equal -> 0
        w(copy + bof3::party_equip::kStatsAgilityOffset, 55u);       // higher -> 3
    };

    const std::array<u8, 6> patch{1u, 2u, 3u, 4u, 5u, 6u};
    std::array<u8, 4> flags{};
    std::array<u16, 4> values{};
    // Index masked to low byte (0x101 -> 1).
    bof3::party_equip::preview_equip_stats(save.data(), 0x101, patch.data(), flags.data(), values.data(), rebuild);

    CHECK(seen_patch == patch);
    CHECK(flags == std::array<u8, 4>{3u, 2u, 0u, 3u});
    CHECK(values == std::array<u16, 4>{120u, 40u, 40u, 55u});
    // Original record stays untouched.
    u16 orig_power = 0u;
    std::memcpy(&orig_power, save.data() + base + bof3::party_equip::kStatsPowerOffset, sizeof(u16));
    CHECK(orig_power == 100u);
}

TEST_CASE("party_equip apply_weapon preserves double hook call and applies special bonuses") {
    static std::array<u8, 80u * bof3::party_equip::kWeaponStride> weapons{};
    static std::vector<std::string_view> events;
    static std::vector<std::pair<std::size_t, i32>> stat_calls;
    static std::vector<std::pair<std::size_t, u8>> pct_calls;
    static std::vector<std::pair<std::size_t, i32>> res_calls;
    static u8* char_base = nullptr;

    auto hook = [](const char* name, const volatile void*) -> void* {
        events.emplace_back(name);
        return weapons.data();
    };
    auto add_stat = [](u16* value, i32 change) -> i16 {
        stat_calls.emplace_back(static_cast<std::size_t>(reinterpret_cast<u8*>(value) - char_base), change);
        return 0;
    };
    auto add_pct = [](u8* value, u8 delta) -> u32 {
        pct_calls.emplace_back(static_cast<std::size_t>(value - char_base), delta);
        return 0u;
    };
    auto add_res = [](u8* counter, i32 delta) -> i32 {
        res_calls.emplace_back(static_cast<std::size_t>(counter - char_base), delta);
        return 0;
    };

    std::array<u8, bof3::party_equip::kCharacterSize> ch{};
    char_base = ch.data();

    // Ouroboros (40): power=35, weight=7, +10 int, +1 death res, +1 status res.
    weapons[40u * bof3::party_equip::kWeaponStride + bof3::party_equip::kWeaponPowerOffset] = 35u;
    weapons[40u * bof3::party_equip::kWeaponStride + bof3::party_equip::kWeaponWeightOffset] = 7u;
    ch[bof3::party_equip::kCharacterEquipOffset] = bof3::party_equip::kWeaponOuroboros;

    events.clear();
    stat_calls.clear();
    pct_calls.clear();
    res_calls.clear();
    bof3::party_equip::apply_weapon(ch.data(), weapons.data(), hook, add_stat, add_pct, add_res);
    REQUIRE(events.size() == 2u);
    CHECK(events[0] == "weapons");
    CHECK(events[1] == "weapons");
    REQUIRE(stat_calls.size() == 3u);
    CHECK(stat_calls[0] == std::pair<std::size_t, i32>{0x20u, 35});
    CHECK(stat_calls[1] == std::pair<std::size_t, i32>{0x24u, -7});
    CHECK(stat_calls[2] == std::pair<std::size_t, i32>{0x26u, 10});
    CHECK(pct_calls.empty());
    REQUIRE(res_calls.size() == 2u);
    CHECK(res_calls[0] == std::pair<std::size_t, i32>{0x33u, 1});
    CHECK(res_calls[1] == std::pair<std::size_t, i32>{0x32u, 1});

    // Thieves Knife (65): +5 surprise, +4 crit.
    ch[bof3::party_equip::kCharacterEquipOffset] = bof3::party_equip::kWeaponThievesKnife;
    events.clear();
    stat_calls.clear();
    pct_calls.clear();
    res_calls.clear();
    bof3::party_equip::apply_weapon(ch.data(), weapons.data(), hook, add_stat, add_pct, add_res);
    REQUIRE(pct_calls.size() == 2u);
    CHECK(pct_calls[0] == std::pair<std::size_t, u8>{0x34u, 5u});
    CHECK(pct_calls[1] == std::pair<std::size_t, u8>{0x36u, 4u});

    // Seeking Sword (21): +5 def, +5 agi, +5 int.
    ch[bof3::party_equip::kCharacterEquipOffset] = bof3::party_equip::kWeaponSeekingSword;
    stat_calls.clear();
    pct_calls.clear();
    res_calls.clear();
    bof3::party_equip::apply_weapon(ch.data(), weapons.data(), hook, add_stat, add_pct, add_res);
    REQUIRE(stat_calls.size() == 5u);
    CHECK(stat_calls[2] == std::pair<std::size_t, i32>{0x22u, 5});
    CHECK(stat_calls[3] == std::pair<std::size_t, i32>{0x24u, 5});
    CHECK(stat_calls[4] == std::pair<std::size_t, i32>{0x26u, 5});

    // Homing Bomb (77): +30 accuracy.
    ch[bof3::party_equip::kCharacterEquipOffset] = bof3::party_equip::kWeaponHomingBomb;
    pct_calls.clear();
    bof3::party_equip::apply_weapon(ch.data(), weapons.data(), hook, add_stat, add_pct, add_res);
    REQUIRE(pct_calls.size() == 1u);
    CHECK(pct_calls[0] == std::pair<std::size_t, u8>{0x38u, 30u});
}

} // namespace
