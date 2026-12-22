#include <bof3/domain/commu/casino_bet.hpp>
#include <bof3/domain/menu/ability_use.hpp>
#include <bof3/domain/menu/camp_cards.hpp>
#include <bof3/domain/menu/shop_list_cursor.hpp>

#include <array>
#include <doctest/doctest.h>

namespace {

using namespace bof3::domain;
using namespace bof3::domain::menu;

bof3::i32 g_restore_calls = 0;
bof3::u16 g_last_amount = 0u;
bof3::i32 g_hook_target = -1;
bof3::i32 g_se_calls = 0;
bof3::i32 g_draws = 0;
bof3::i32 g_card_status = 0;

} // namespace

TEST_CASE("menu_commu_wave10: ability classification, heal formulas, and AP spend") {
    constexpr bof3::i16 kTestInt = 20;
    constexpr bof3::u16 kTestAp = 10u;
    constexpr bof3::u16 kTestHealInt20 = 24u;
    constexpr bof3::i32 kTestHealPct40 = 40;
    constexpr bof3::u16 kTestHealInt40 = 48u;
    constexpr bof3::u8 kTestApCost = 4u;
    constexpr bof3::i32 kTestUnmappedAbility = 0x10;
    constexpr bof3::usize kHandlerTableSize = 10u;

    std::array<bof3::u8, kSaveCharactersOffset + 2u * kCharStride> save{};
    std::array<bof3::u8, 3u * kMemberStride> members{};
    write_at<bof3::i16>(save.data(), kSaveCharactersOffset + kCharIntOffset, kTestInt);
    write_at<bof3::u16>(save.data(), kSaveCharactersOffset + kCharApOffset, kTestAp);
    CHECK(heal_amount_int20(save.data(), 0u) == kTestHealInt20);
    CHECK(heal_amount_int_pct(save.data(), 0u, kTestHealPct40) == kTestHealInt40);
    CHECK(classify_ability_handler(kAbilityHeal) == 1u);
    CHECK(classify_ability_handler(kAbilityRemedy) == kAbilitySlotRemedy);
    CHECK(classify_ability_handler(kAbilityNoting80) == kAbilitySlotNoting80);
    CHECK(classify_ability_handler(kAbilityCure) == kAbilitySlotCure);
    CHECK(classify_ability_handler(kTestUnmappedAbility) == 0u);

    g_restore_calls = 0;
    g_last_amount = 0u;
    members[0u * kMemberStride + kMemberIndexOffset] = 0u;
    members[1u * kMemberStride + kMemberIndexOffset] = 1u;
    CHECK(ability_restore_hp_party(
              save.data(), members.data(), 0, 0, kTestHealPct40, [](bof3::i32) -> bof3::u8 { return 2u; },
              [](bof3::u32, bof3::u16 amt, bof3::u32) -> bof3::u8 {
                  ++g_restore_calls;
                  g_last_amount = amt;
                  return 1u;
              }) == kAbilityResultApplied);
    CHECK(g_restore_calls == 2);
    CHECK(g_last_amount == kTestHealInt40);

    std::array<AbilityHandler, kHandlerTableSize> handlers{};
    handlers.fill([](bof3::i32, bof3::i32, bof3::i32) { return kAbilityResultNoEffect; });
    handlers[1] = [](bof3::i32, bof3::i32, bof3::i32) { return kAbilityResultApplied; };
    g_hook_target = -1;
    CHECK(use_menu_ability(
              save.data(), members.data(), 0, 1, kAbilityHeal, 0, handlers.data(),
              [](bof3::u32, bof3::u32, bof3::u32) -> bof3::u8 { return kTestApCost; },
              [](bof3::i32, bof3::i32 target, bof3::i32) { g_hook_target = target; }) == kAbilityResultApplied);
    CHECK(g_hook_target == 1);
    CHECK(read_at<bof3::u16>(save.data(), kSaveCharactersOffset + kCharApOffset) == kTestAp - kTestApCost);
}

TEST_CASE("menu_commu_wave10: save card scan, shadow band, shop list cursor, and casino bet") {
    constexpr bof3::i32 kExpectedFullMask = 0x0303;
    constexpr bof3::usize kTestPrimBytes = 64u;
    constexpr bof3::i16 kTestTileY = 40;
    constexpr bof3::u8 kTestTileColor = 0x55u;
    constexpr bof3::i32 kTestStake = 25;
    constexpr bof3::u32 kTestZenny = 20u;

    bof3::i32 port = 0;
    std::array<bof3::u8, kCardDirRowStride> dir{};
    write_at<bof3::u32>(dir.data(), kCardDirSizeOffset, static_cast<bof3::u32>(kCardMaxBlocks) << kCardBlockShift);
    g_card_status = kCardEventOk;
    const bof3::i32 mask = scan_save_cards(
        &port, &g_card_status, dir.data(), dir.data(), dir.data(),
        [](bof3::i32, const void*, bof3::i32, bof3::i32, bof3::i32) {},
        [](const bof3::u8*, bof3::i32) -> bof3::u8 { return 1u; },
        [](const bof3::u8*, const bof3::u8*, bof3::i32) { return 1; });
    CHECK(mask == kExpectedFullMask);

    std::array<bof3::u8, kTestPrimBytes> prim_buf{};
    bof3::u8* cursor = prim_buf.data();
    g_draws = 0;
    draw_menu_shadow_band(
        &cursor, kTestTileY, kTestTileColor, [](bof3::i32) { ++g_draws; }, [](void*) {}, [](void*, bof3::i32) {},
        [](bof3::u32, bof3::i32) { ++g_draws; });
    CHECK(g_draws == 2);
    CHECK(read_at<bof3::i16>(prim_buf.data(), kPrimY0Offset) == kTestTileY);
    CHECK(prim_buf[kPrimRgb0Offset] == kTestTileColor);

    std::array<bof3::u8, kPanelStride> panel{};
    step_shop9_list_cursor(panel.data(), kPadR1);
    CHECK(panel[kPanelRowsFirstOffset] == kShop9LastPageFirst);
    CHECK(panel[kPanelRowsCursorOffset] == kShop9LastPageFirst);
    step_shop9_list_cursor(panel.data(), kPadL1);
    CHECK(panel[kPanelRowsFirstOffset] == 0u);
    CHECK(panel[kPanelRowsCursorOffset] == 0u);

    bof3::i32 stake = kTestStake;
    bof3::u8 sel = 0u;
    bof3::u8 tick = 0u;
    bof3::u8 sub_sub = 0u;
    bof3::u32 zenny = kTestZenny;
    std::array<bof3::u8, kShop9LastPageFirst> scratch{};
    g_se_calls = 0;
    g_draws = 0;
    bof3::domain::commu::edit_casino_bet(
        &stake, &sel, &tick, &sub_sub, bof3::domain::commu::kBetDrawStep, bof3::domain::commu::kBetDrawSubStep, &zenny,
        kPadUp, kPadCircle, kPadCross, scratch.data(), [](bof3::i32 m) { return m; }, [](bof3::u32) { ++g_se_calls; },
        [](bof3::i32, bof3::i32) { ++g_draws; }, [](bof3::i32, bof3::i32, bof3::u32) { ++g_draws; },
        [](bof3::i32, bof3::i32) { ++g_draws; });
    CHECK(stake == static_cast<bof3::i32>(kTestZenny));
    CHECK(g_se_calls == 1);
    CHECK(g_draws == 3);
}
