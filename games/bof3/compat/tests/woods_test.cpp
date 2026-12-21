#include <bof3/compat/woods.hpp>
#include <bof3/roster.hpp>
#include <bof3/types.hpp>

#ifdef COMPAT_NATIVE_CEDAR
  #include "cedar.hpp"
  #include "roster.h"
const bof3::PartyRoster& session_roster() {
    static constexpr bof3::PartyRoster rules{};
    return rules;
}
extern "C" bof3::i32 check_roster();
extern "C" bof3::i32 check_roster_swap();
extern "C" bof3::i32 check_cedar_scene();
CedarUpdate session_cedar(CedarInput input) {
    bof3::CedarScene scene;
    bof3::StoryBindings controls{};
    controls.cedar = &scene;
    return bof3::transition::dispatch_cedar(controls, input);
}
#endif

#include <algorithm>
#include <array>
#include <cstdio>
#include <limits>

#ifdef COMPAT_NATIVE_WOODS
  #include "woods.hpp"

extern "C" bof3::i32 check_woods_dispatch(bof3::u32 area, bof3::i32 x, bof3::i32 y, bof3::i32 facing, bof3::u64 flags,
                                          WoodsHit (*dispatch)(WoodsInput));

static WoodsHit dispatch(WoodsInput input) {
    static const bof3::WoodsTriggers woods;
    bof3::StoryBindings controls{};
    controls.woods = &woods;
    return bof3::transition::dispatch_woods(controls, input);
}
#endif

namespace {

using namespace bof3::compat;

constexpr bof3::f32 unit = 1.f / 65536.f;

constexpr bof3::u64 bit(bof3::u32 index) noexcept {
    return bof3::u64{1} << index;
}

bool check(bof3::u32 area, bof3::f32 x, bof3::f32 y, bof3::u64 flags, WoodsTrigger expected) {
    const auto actual = woods_step(area, x, y, flags);
    if (actual == expected) return true;
    std::fprintf(stderr,
                 "SCENA01 area %u (%.8f, %.8f) flags 0x%llx expected scene %u/%u warp %u flag %u block %d active %d, "
                 "got %u/%u warp %u flag %u block %d active %d\n",
                 area, static_cast<bof3::f64>(x), static_cast<bof3::f64>(y), static_cast<unsigned long long>(flags),
                 expected.scene, expected.sub_step, expected.warp_area, expected.set_flag, expected.blocks_step,
                 expected.script_active, actual.scene, actual.sub_step, actual.warp_area, actual.set_flag,
                 actual.blocks_step, actual.script_active);
    return false;
}

bool compare_point(bof3::u32 area, bof3::f32 x, bof3::f32 y, bof3::u64 flags) {
#ifdef COMPAT_NATIVE_WOODS
    if (!check_woods_dispatch(area, static_cast<bof3::i32>(x / unit), static_cast<bof3::i32>(y / unit), -1, flags,
                              dispatch)) {
        std::fprintf(stderr, "SCENA01 campaign adapter mismatch area=%u (%f,%f)\n", area, static_cast<bof3::f64>(x),
                     static_cast<bof3::f64>(y));
        return false;
    }
#endif
    return check(area, x, y, flags, portable_woods_step(area, x, y, flags));
}

} // namespace

bool check_woods_triggers() {
    using Roster = bof3::PartyRoster;
    std::array<bof3::u32, 513> field{};
    std::array<bof3::u32, 513> battle{};
    constexpr bof3::u32 vacant = std::numeric_limits<bof3::u32>::max();
    Roster::Orders<bof3::u32> rows{field, battle, field.size() - 1, vacant};
    const Roster roster;
    if (roster.add(rows, 70000u) != Roster::Placement::Appended || field.back() != 70000 || battle.back() != 70000)
        return false;
    ++rows.active;
    struct Row {
        bof3::u32 character, placement, command;
    };
    Row leader{70000, 25, 4};
    Row follower{22, 38, 17};
    roster.exchange(leader, follower, true);
    if (follower.character != 70000 || follower.placement != 38 || follower.command != 4) return false;
    bof3::usize marks = 0;
    const auto opening = roster.initiative.roll(
        rows.active, [] { return 100u; }, [](bof3::usize) { return 100u; }, [&](bof3::usize) { ++marks; });
    if (opening != Roster::Surprise::Party || marks != rows.active) return false;
    if (!rows.remove(
            70000, [](bof3::usize) {}, [](bof3::usize) {}) ||
        field.back() != vacant || battle.back() != vacant)
        return false;
#ifdef COMPAT_NATIVE_CEDAR
    if (!check_roster() || !check_roster_swap() || !check_cedar_scene()) return false;
#endif
    // Area 10 (Cedar Woods house): flag 28 clear, exact X=105.5, integer Y in {6, 7}.
    const WoodsTrigger house_warning{20, 0, 0, 0.f, 0.f, 0, 0, true, true};
    if (!check(10, 105.5f, 6.f, 0, house_warning)) return false;
    if (!check(10, 105.5f, 7.f, 0, house_warning)) return false;
    if (!check(10, 105.5f, 8.f - unit, 0, house_warning)) return false;
    // Negative sides of the house guard: flag 28 set, X off by 1/65536, Y=5.99998 or Y=8.0.
    if (!check(10, 105.5f, 6.f, bit(28), {})) return false;
    if (!check(10, 105.5f, 7.f, bit(28), {})) return false;
    if (!check(10, 105.5f - unit, 6.f, 0, {})) return false;
    if (!check(10, 105.5f + unit, 6.f, 0, {})) return false;
    if (!check(10, 105.5f, 6.f - unit, 0, {})) return false;
    if (!check(10, 105.5f, 8.f, 0, {})) return false;

    // Area 7 (McNeil Village before Nue): flag 27 clear blocks all three exits.
    const WoodsTrigger mcneil_warning{11, 10, 0, 0.f, 0.f, 0, 0, true, true};
    for (bof3::f32 x : {0.5f, 1.f}) {
        if (!check(7, x, 19.f, 0, mcneil_warning)) return false;
        if (!check(7, x, 21.5f, 0, mcneil_warning)) return false;
        if (!check(7, x, 19.f - unit, 0, {})) return false;
        if (!check(7, x, 21.5f + unit, 0, {})) return false;
        if (!check(7, x, 20.f, bit(27), {})) return false;
    }
    for (bof3::f32 y : {0.5f, 1.f}) {
        if (!check(7, 21.f, y, 0, mcneil_warning)) return false;
        if (!check(7, 22.5f, y, 0, mcneil_warning)) return false;
        if (!check(7, 21.f - unit, y, 0, {})) return false;
        if (!check(7, 22.5f + unit, y, 0, {})) return false;
        if (!check(7, 22.f, y, bit(27), {})) return false;
    }
    for (bof3::f32 x : {39.f, 39.5f}) {
        if (!check(7, x, 24.f, 0, mcneil_warning)) return false;
        if (!check(7, x, 25.5f, 0, mcneil_warning)) return false;
        if (!check(7, x, 24.f - unit, 0, {})) return false;
        if (!check(7, x, 25.5f + unit, 0, {})) return false;
        if (!check(7, x, 25.f, bit(27), {})) return false;
    }

    // Area 8 (Bunyan's cabin): flag 6 clear shows warning; flag 6 set & flag 5 clear warps out.
    if (!check(8, 84.5f, 28.f, 0, {21, 0, 0, 0.f, 0.f, 0, 0, true, true})) return false;
    if (!check(8, 84.5f, 30.f - unit, 0, {21, 0, 0, 0.f, 0.f, 0, 0, true, true})) return false;
    if (!check(8, 84.5f, 30.f, 0, {})) return false;
    if (!check(8, 85.5f, 28.f, bit(6), {0, 0, 8, 52.f, 23.5f, 0x83u, 0, true, true})) return false;
    if (!check(8, 85.5f, 28.f, bit(6) | bit(5), {})) return false;

    // Area 19 (Yraall Road): ambush steps 0 and 10.
    if (!check(19, 26.f, 26.f, bit(27), {3, 0, 0, 0.f, 0.f, 0, 0, true, true})) return false;
    if (!check(19, 26.f, 26.f, 0, {})) return false;
    if (!check(19, 26.f, 26.f, bit(27) | bit(2), {})) return false;
    if (!check(19, 22.f, 12.f, bit(2), {3, 10, 0, 0.f, 0.f, 0, 0, true, true})) return false;
    if (!check(19, 22.f, 12.f, bit(2) | bit(3), {})) return false;

    // Out-of-domain coordinates.
    constexpr std::array bad_coords{-1.f, 32768.f, std::numeric_limits<bof3::f32>::quiet_NaN()};
    if (!std::ranges::all_of(
            bad_coords, [](bof3::f32 bad) { return check(10, bad, 6.f, 0, {}) && check(10, 105.5f, bad, 0, {}); })) {
        return false;
    }

    // Area 23 (Mt. Glaus) and Area 22 (Nue Cave) and Area 96 (Before Mt. Glaus).
    if (!check(23, 72.f, 12.5f, 0, {0, 0, 23, 24.f, 24.f, 0x82u, 0, true, true})) return false;
    if (!check(23, 72.f, 12.5f, bit(10), {})) return false;
    if (!check(22, 81.f, 31.5f, bit(12), {0, 8, 22, 5.5f, 20.f, 0x80u, 0, true, false})) return false;
    if (!check(22, 2.5f, 7.f, bit(12) | bit(13), {0, 11, 22, 69.f, 11.5f, 0x81u, 0, true, true})) return false;
    if (!check(22, 48.f, 8.5f, bit(12) | bit(13), {0, 11, 22, 69.f, 11.5f, 0x81u, 0, true, true})) return false;
    if (!check(22, 61.f, 10.f, bit(12) | bit(13) | bit(15), {0, 18, 0, 0.f, 0.f, 0, 0, true, true})) return false;
    if (!check(22, 61.f, 10.f, bit(12) | bit(13) | bit(15) | bit(16), {})) return false;
    if (!check(96, 1.f, 17.f, 0, {0, 0, 0, 0.f, 0.f, 0, 24, false, false})) return false;
    if (!check(96, 1.5f, 18.5f, 0, {0, 0, 0, 0.f, 0.f, 0, 24, false, false})) return false;

    // Area 8 Bunyan cabin locked door cell trigger (Scene_CheckWoodsCell + Scene_BunyanPlateBegin).
    const WoodsTrigger bunyan_door{5, 0, 0, 0.f, 0.f, 0, 0, true, true};
    if (woods_cell(8, 50, 22, 7, bit(3)) != bunyan_door) return false;
    if (woods_cell(8, 51, 22, 7, bit(3)) != bunyan_door) return false;
    if (woods_cell(8, 50, 22, 7, 0) != WoodsTrigger{}) return false;
    if (woods_cell(8, 50, 22, 7, bit(3) | bit(4)) != WoodsTrigger{}) return false;
    if (woods_cell(8, 50, 22, 3, bit(3)) != WoodsTrigger{}) return false;
    if (woods_cell(8, 49, 22, 7, bit(3)) != WoodsTrigger{}) return false;
    if (woods_cell(8, 52, 22, 7, bit(3)) != WoodsTrigger{}) return false;
    if (woods_cell(8, 50, 21, 7, bit(3)) != WoodsTrigger{}) return false;
    if (woods_cell(10, 50, 22, 7, bit(3)) != WoodsTrigger{}) return false;

#ifdef COMPAT_NATIVE_WOODS
    constexpr std::array xs{0.5f,  1.f,   1.5f,  2.5f,  21.f,          22.f,   22.5f,        26.f,
                            28.5f, 39.f,  39.5f, 48.f,  61.f,          72.f,   73.5f,        81.f,
                            82.f,  84.5f, 85.5f, 86.5f, 105.5f - unit, 105.5f, 105.5f + unit};
    constexpr std::array ys{0.5f,  1.f,  6.f - unit, 6.f,  7.f,   8.f - unit, 8.f,   8.5f, 10.f, 11.5f, 12.f,  12.5f,
                            13.5f, 17.f, 18.5f,      19.f, 21.5f, 24.f,       25.5f, 26.f, 28.f, 29.5f, 31.5f, 32.f};
    constexpr std::array flag_sets{
        bof3::u64{0},
        bit(28),
        bit(27),
        bit(27) | bit(2),
        bit(2),
        bit(2) | bit(3),
        bit(6),
        bit(6) | bit(5),
        bit(10),
        bit(12),
        bit(12) | bit(13),
        bit(12) | bit(13) | bit(15),
        bit(12) | bit(13) | bit(15) | bit(16),
        bit(12) | bit(13) | bit(15) | bit(18),
    };
    for (bof3::u32 area = 0; area < 200; ++area) {
        if (area != 7 && area != 8 && area != 10 && area != 19 && area != 22 && area != 23 && area != 96) {
            if (!compare_point(area, 105.5f, 6.f, 0)) return false;
            continue;
        }
        for (const auto flags : flag_sets) {
            for (const bof3::f32 x : xs) {
                for (const bof3::f32 y : ys) {
                    if (!compare_point(area, x, y, flags)) return false;
                }
            }
        }
    }
    for (bof3::u32 area : {7u, 8u, 10u, 19u}) {
        for (bof3::u32 cx = 49; cx <= 52; ++cx) {
            for (bof3::u32 cy = 21; cy <= 23; ++cy) {
                for (bof3::u32 facing = 0; facing < 9; ++facing) {
                    for (bof3::u64 flags : {bof3::u64{0}, bit(3), bit(4), bit(3) | bit(4)}) {
                        if (!check_woods_dispatch(area, static_cast<bof3::i32>(cx), static_cast<bof3::i32>(cy),
                                                  static_cast<bof3::i32>(facing), flags, dispatch) ||
                            woods_cell(area, cx, cy, facing, flags) !=
                                portable_woods_cell(area, cx, cy, facing, flags)) {
                            std::fprintf(stderr, "SCENA01 cell mismatch area=%u (%u,%u) f=%u flags=0x%llx\n", area, cx,
                                         cy, facing, static_cast<unsigned long long>(flags));
                            return false;
                        }
                    }
                }
            }
        }
    }
    std::puts("Matched native SCENA01 Scene_StartPositionEvent and Scene_CheckWoodsCell across all guarded areas and "
              "boundaries");
#endif
    return true;
}
