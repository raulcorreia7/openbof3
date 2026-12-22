#include <bof3/domain/battle/post_battle_progress.hpp>
#include <bof3/domain/field/camera_motion.hpp>
#include <bof3/domain/party/character_stats_rebuild.hpp>
#include <bof3/domain/party/layout.hpp>
#include <bof3/domain/state/record_io.hpp>
#include <bof3/domain/state/scenario_dispatch.hpp>

#include <array>
#include <doctest/doctest.h>

using namespace bof3::domain::battle;
using namespace bof3::domain::field;
using namespace bof3::domain::party;
using namespace bof3::domain::state;

TEST_CASE("world_data_ops: master modifiers, rebuild stats, preview equip, fairy progress, and camera") {
    std::array<bof3::u8, kCharacterStride * 2> chars{};
    std::array<bof3::u8, 6> mod_stream{0u, 2u, 9u, 5u, kMasterModEnd, 0u};
    std::array<bof3::u8*, 2> master_mods{mod_stream.data(), nullptr};
    std::array<bof3::u8, kCharIndexCount * 5> bonuses{};
    bonuses[0] = 3u;

    bof3::u8* hero = chars.data();
    hero[kCharMasterIdOffset] = 0u;
    hero[kCharFatigueOffset] = 2u;
    hero[kCharInoculationsOffset] = 0x01u;
    write_at<bof3::u16>(hero + kCharBaseOffset, kStatsMaxHpOffset, 100u);
    write_at<bof3::u16>(hero, kCharRebuildHpFieldOffset, 95u);
    write_at<bof3::u16>(hero + kCharBaseOffset, kStatsPowerOffset, 20u);

    const RebuildStatsContext rctx{
        .save_characters = chars.data(),
        .master_mods = master_mods.data(),
        .char_stat_bonuses = bonuses.data(),
        .apply_weapon =
            [](bof3::u8* c) {
                if (c[kCharWeaponOffset] == 7u) {
                    write_at<bof3::u16>(c + kCharStatsOffset, kStatsPowerOffset, 30u);
                }
            },
        .apply_armor = [](bof3::u8*) {},
        .apply_accessories = [](bof3::u8*) {},
        .add_res = [](bof3::u8* slot, bof3::i8 d) { *slot = static_cast<bof3::u8>(*slot + d); },
        .add_pct = [](bof3::u8* slot, bof3::u8 d) { *slot = static_cast<bof3::u8>(*slot + d); },
    };

    char_rebuild_stats(rctx, hero);
    CHECK(read_at<bof3::u16>(hero + kCharStatsOffset, kStatsMaxHpOffset) == 80u);
    CHECK(read_at<bof3::u16>(hero, kCharRebuildHpFieldOffset) == 80u);
    CHECK(hero[kCharStatsOffset + kStatsResistancesOffset] == 4u);
    CHECK(hero[kCharStatsOffset + kStatsSurpriseOffset] == 8u);

    std::array<bof3::u8, 4> flags{};
    std::array<bof3::u16, 4> values{};
    char_preview_equip(rctx, 0u, 0u, 7u, flags.data(), values.data());
    CHECK(values[0] == 30u);
    CHECK(flags[0] == kEquipPreviewHigher);

    // Fairy post-battle progress.
    std::array<bof3::u8, 0x10B0> save{};
    std::array<bof3::u8, 8> masters_met{0x10u, 0u, 0u, 0u, 0u, 0u, 0u, 0u};
    std::array<bof3::u8, 10> thresholds{5u, 5u, 5u, 5u, 5u, 5u, 5u, 5u, 5u, 5u};
    save[kSaveFairyJobProgressOffset] = 1u;
    save[kSaveFairyCultureOffset] = 4u;
    save[kSaveFairyJobsOffset] = 1u;
    save[kSaveFairyJobsOffset + 1u] = 10u;
    write_at<bof3::u32>(save.data(), kSaveFairyCounterOffset, 4u);

    const FairyProgressContext fctx{
        .save_data = save.data(),
        .scenario_id = kScenarioAdultDauna,
        .masters_met = masters_met.data(),
        .construction_thresholds = thresholds.data(),
        .test_flag = [](const bof3::u8* buf, bof3::i32 bit) -> bof3::i32 {
            return (buf[bit >> 3] & (1u << (bit & 7))) ? 1 : 0;
        },
        .set_flag = [](bof3::u8* buf,
                       bof3::i32 bit) { buf[bit >> 3] = static_cast<bof3::u8>(buf[bit >> 3] | (1u << (bit & 7))); },
    };
    update_post_battle_progress(fctx);
    CHECK(save[kSaveMasterBattleStreakOffset] == 1u);
    CHECK(read_at<bof3::u32>(save.data(), kSaveFairyCounterOffset) == 0u);
    CHECK(fctx.test_flag(save.data() + kSaveSceneEventFlagsOffset, 246) == 1);
    CHECK(fctx.test_flag(save.data() + kSaveSceneEventFlagsOffset, kFairyCultureEventFlag) == 1);

    CHECK(direction_from_delta(-1, -1, 9u) == 0u);
    CHECK(direction_from_delta(1, 1, 9u) == 4u);
    CHECK(direction_from_delta(0, 0, 5u) == 5u);

    // Camera update and remainder wrap.
    bof3::i32 cam_x = 0x7F00;
    bof3::i32 cam_y = 0x8000;
    bof3::i32 cam_h = 0;
    bof3::i16 cam_speed = 4;
    bof3::i16 cam_hd = 0;
    bof3::u8 cam_moving = 0u;
    bof3::i16 rem_x = 0x204;
    bof3::i16 rem_y = 0;
    bof3::u8 refresh = 0u;
    static bof3::i32 col_next = 0;
    static bof3::i32 ring_calls = 0;
    col_next = 0;
    ring_calls = 0;
    const CameraUpdateContext cctx{
        .area_id = 1u,
        .cam_x = &cam_x,
        .cam_y = &cam_y,
        .cam_height = &cam_h,
        .cam_speed = &cam_speed,
        .cam_height_delta = &cam_hd,
        .cam_moving = &cam_moving,
        .rem_x = &rem_x,
        .rem_y = &rem_y,
        .refresh_count = &refresh,
        .target_x = 0x8000,
        .target_y = 0,
        .load_col_next = []() { ++col_next; },
        .load_col_prev = []() {},
        .load_rows_next = []() {},
        .load_rows_prev = []() {},
        .cell_index = []() {},
        .apply_camera_matrix = []() {},
        .draw_ring = []() { ++ring_calls; },
    };
    update_camera(cctx);
    CHECK(col_next == 1);
    CHECK(ring_calls == 1);
    CHECK(refresh == 1u);
}
