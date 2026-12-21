#include <bof3/compat/manor_wyndia.hpp>
#include <bof3/types.hpp>

#include <algorithm>
#include <array>
#include <cstdio>
#include <limits>

namespace {

using namespace bof3::compat;

constexpr bof3::f32 unit = 1.f / 65536.f;

constexpr bof3::u64 bit(bof3::u32 index) noexcept {
    return bof3::u64{1} << index;
}

bool check_manor(bof3::u32 area, bof3::u32 cell_type, bof3::u32 party_size, bof3::u32 var1, bof3::f32 x, bof3::f32 y,
                 bof3::u64 flags, ManorTrigger expected) {
    const auto actual = manor_step(area, cell_type, party_size, var1, x, y, flags);
    if (actual == expected) return true;
    std::fprintf(stderr,
                 "SCENA02 area %u cell %u party %u var1 %u (%.6f, %.6f) flags 0x%llx expected %u/%u warp %u "
                 "blk %d act %d, got %u/%u warp %u blk %d act %d\n",
                 area, cell_type, party_size, var1, static_cast<bof3::f64>(x), static_cast<bof3::f64>(y),
                 static_cast<unsigned long long>(flags), expected.scene, expected.sub_step, expected.warp_area,
                 expected.blocks_step, expected.script_active, actual.scene, actual.sub_step, actual.warp_area,
                 actual.blocks_step, actual.script_active);
    return false;
}

bool check_wyndia(bof3::u32 area, bof3::u32 cell_type, bof3::f32 x, bof3::f32 y, bof3::u64 flags,
                  ManorTrigger expected) {
    const auto actual = wyndia_step(area, cell_type, x, y, flags);
    if (actual == expected) return true;
    std::fprintf(stderr,
                 "SCENA03 area %u cell %u (%.6f, %.6f) flags 0x%llx expected %u/%u msg %u flag %u blk %d act %d, "
                 "got %u/%u msg %u flag %u blk %d act %d\n",
                 area, cell_type, static_cast<bof3::f64>(x), static_cast<bof3::f64>(y),
                 static_cast<unsigned long long>(flags), expected.scene, expected.sub_step, expected.message_id,
                 expected.set_flag, expected.blocks_step, expected.script_active, actual.scene, actual.sub_step,
                 actual.message_id, actual.set_flag, actual.blocks_step, actual.script_active);
    return false;
}

} // namespace

bool check_manor_wyndia_triggers() {
    // SCENA02: Bunyan recovery exit (area 3, flags 0x1f & !0x20).
    if (!check_manor(3, 0, 1, 0, 85.5f, 28.f, bit(0x1f), {0x15, 5, 3, 51.f, 20.f, 0x81, 0, 0xffff, true, true}))
        return false;
    if (!check_manor(3, 0, 1, 0, 85.5f, 28.f, bit(0x1f) | bit(0x20), {})) return false;

    // SCENA02: Manor Area boundary (area 15, !flag 0x19, y > 81, x in [54, 55.5]).
    if (!check_manor(15, 0, 3, 0, 54.f, 81.f + unit, 0, {5, 0, 0, 0.f, 0.f, 0, 0, 0xffff, true, true})) return false;
    if (!check_manor(15, 0, 3, 0, 54.f, 81.f, 0, {})) return false;
    if (!check_manor(15, 0, 3, 0, 54.f, 82.f, bit(0x19), {})) return false;

    // SCENA02: Courtyard (area 26) — Rocky gate warp, post-retreat gate, kennel, manor front, retreat, wallet, alarms,
    // bribe.
    if (!check_manor(26, 0, 3, 0, 52.f, 8.f, bit(0x32), {8, 0, 26, 7.f, 13.f, 0x80, 0, 0xffff, false, false}))
        return false;
    if (!check_manor(26, 0, 3, 0, 53.5f, 8.f, bit(0x32) | bit(7) | bit(0x34),
                     {8, 5, 26, 7.f, 13.f, 0x81, 0, 0xffff, false, false}))
        return false;
    if (!check_manor(26, 1, 3, 0, 7.f, 16.f, bit(0x34), {8, 6, 0, 0.f, 0.f, 0, 0, 0xffff, true, true})) return false;
    if (!check_manor(26, 0, 3, 0, 30.f, 50.f, bit(7), {9, 0, 0, 0.f, 0.f, 0, 0, 0xffff, true, true})) return false;
    if (!check_manor(26, 0, 3, 0, 53.f, 76.f, 0, {6, 0, 0, 0.f, 0.f, 0, 0, 0xffff, true, true})) return false;
    if (!check_manor(26, 0, 3, 0, 37.f, 76.f, 0, {0x19, 0xf, 0, 0.f, 0.f, 0, 0, 0xffff, true, true})) return false;
    if (!check_manor(26, 0, 3, 0, 48.f, 42.f, 0, {0x1a, 5, 0, 0.f, 0.f, 0, 0, 0xffff, true, true})) return false;
    if (!check_manor(26, 0, 3, 0, 49.f, 37.f, bit(0x2f), {0x1a, 0xf, 0, 0.f, 0.f, 0, 0, 0xffff, true, true}))
        return false;
    if (!check_manor(26, 0, 3, 0, 59.f, 38.f, bit(0x2f), {0x1a, 0x14, 0, 0.f, 0.f, 0, 0, 0xffff, true, true}))
        return false;
    if (!check_manor(26, 0, 3, 0, 41.5f, 80.f, 0, {0x18, 0, 0, 0.f, 0.f, 0, 0, 0xffff, true, true})) return false;
    if (!check_manor(26, 0, 3, 0, 41.5f, 80.f, bit(0x25), {0x18, 0xa, 0, 0.f, 0.f, 0, 0, 0xffff, true, true}))
        return false;
    if (!check_manor(26, 0, 3, 1, 42.5f, 84.f, bit(0x25), {0x18, 0x14, 0, 0.f, 0.f, 0, 0, 0xffff, true, true}))
        return false;

    // SCENA02: Manor interior (area 27) and Roof (area 28).
    if (!check_manor(27, 0, 2, 0, 39.5f, 37.f, 0, {0x1b, 0, 0, 0.f, 0.f, 0, 0, 0xffff, true, true})) return false;
    if (!check_manor(27, 0, 2, 0, 27.f, 28.5f, 0, {0xa, 0, 0, 0.f, 0.f, 0, 0, 0xffff, true, false})) return false;
    if (!check_manor(27, 0, 3, 0, 27.f, 28.5f, 0, {})) return false;
    if (!check_manor(27, 0, 2, 0, 23.5f, 37.f, 0, {0xa, 5, 0, 0.f, 0.f, 0, 0, 0xffff, true, true})) return false;
    if (!check_manor(27, 0, 2, 0, 9.f, 64.f, 0, {0xc, 0, 0, 0.f, 0.f, 0, 0, 0xffff, true, true})) return false;
    if (!check_manor(27, 0, 2, 0, 13.5f, 3.f, 0, {0xd, 0, 0, 0.f, 0.f, 0, 0, 0xffff, true, true})) return false;
    if (!check_manor(27, 0, 2, 0, 57.f, 72.f, 0, {0xe, 0, 0, 0.f, 0.f, 0, 0, 0xffff, true, true})) return false;
    if (!check_manor(27, 0, 2, 0, 32.5f, 52.f, 0, {0xf, 0xa, 0, 0.f, 0.f, 0, 0, 0xffff, true, false})) return false;
    if (!check_manor(28, 0, 2, 0, 35.f, 95.f, 0, {0x11, 0, 0, 0.f, 0.f, 0, 0, 0xffff, true, true})) return false;
    if (!check_manor(28, 0, 2, 0, 35.f, 95.f, bit(0x19), {})) return false;

    // SCENA03: Wyndia Lower, Castle Basement, Genmel, Mt. Myrneg, Eygnock Road, Mt. Boumore 1st & 2nd, Burst Cell.
    if (!check_wyndia(37, 0, 33.f, 65.5f, 0, {4, 5, 0, 0.f, 0.f, 0, 0, 51, true, true})) return false;
    if (!check_wyndia(37, 0, 33.f, 65.5f, bit(21), {})) return false;
    if (!check_wyndia(41, 0, 92.f, 7.f, 0, {3, 10, 0, 0.f, 0.f, 0, 7, 0xffff, true, false})) return false;
    if (!check_wyndia(41, 0, 92.f, 7.f, bit(7), {})) return false;
    if (!check_wyndia(50, 0, 21.f, 52.f, bit(26), {5, 16, 0, 0.f, 0.f, 0, 0, 31, true, true})) return false;
    if (!check_wyndia(50, 0, 21.f, 52.f, 0, {})) return false;
    if (!check_wyndia(51, 0, 3.f, 6.f, 0, {2, 0, 0, 0.f, 0.f, 0, 0, 0xffff, false, false})) return false;
    if (!check_wyndia(51, 0, 3.f, 4.f, bit(0), {1, 0, 0, 0.f, 0.f, 0, 0, 0xffff, false, false})) return false;
    if (!check_wyndia(51, 0, 3.f, 4.f, bit(0) | bit(1), {})) return false;
    if (!check_wyndia(69, 0, 58.5f, 60.f, 0, {5, 0, 0, 0.f, 0.f, 0, 0, 18, true, true})) return false;
    if (!check_wyndia(69, 0, 31.f, 2.5f, 0, {5, 0, 0, 0.f, 0.f, 0, 0, 18, true, true})) return false;
    if (!check_wyndia(69, 0, 32.f, 76.5f, 0, {5, 0, 0, 0.f, 0.f, 0, 0, 18, true, true})) return false;
    if (!check_wyndia(69, 0, 58.5f, 60.f, bit(24), {})) return false;
    if (!check_wyndia(99, 2, 10.5f, 36.f, 0, {6, 5, 0, 0.f, 0.f, 0, 0, 12, true, true})) return false;
    if (!check_wyndia(99, 3, 5.f, 11.5f, bit(27), {6, 15, 0, 0.f, 0.f, 0, 0, 0xffff, true, true})) return false;
    if (!check_wyndia(99, 3, 6.f, 11.5f, bit(27) | bit(28), {6, 13, 0, 0.f, 0.f, 0, 0, 17, true, true})) return false;

    if (wyndia_arrive(71, 15.f, 73.f, 0) != ManorTrigger{8, 2, 0, 0.f, 0.f, 0, 0, 0xffff, true, true}) return false;
    if (wyndia_arrive(71, 15.f, 73.f, bit(30)) != ManorTrigger{}) return false;
    if (wyndia_cell(99, 35, 79, 1) != ManorTrigger{7, 0, 0, 0.f, 0.f, 0, 0, 25, true, true}) return false;
    if (wyndia_cell(99, 35, 79, 3) != ManorTrigger{}) return false;
    if (wyndia_cell(99, 36, 79, 1) != ManorTrigger{}) return false;

    // Out-of-domain coordinates.
    constexpr std::array bad_coords{-1.f, 32768.f, std::numeric_limits<bof3::f32>::quiet_NaN()};
    const bool rejected_bad = std::ranges::all_of(bad_coords, [](bof3::f32 bad) {
        return check_manor(15, 0, 3, 0, bad, 82.f, 0, {}) && check_wyndia(37, 0, bad, 65.5f, 0, {}) &&
               wyndia_arrive(71, bad, 73.f, 0) == ManorTrigger{};
    });

#ifdef COMPAT_NATIVE_MANOR_WYNDIA
    if (!rejected_bad) return false;
    // Exhaustive portable vs verbatim native decomp cross-check across boundaries.
    const std::array manor_cases{
        std::array{3u, 0u, 1u, 0u},  std::array{15u, 0u, 3u, 0u}, std::array{26u, 0u, 3u, 0u},
        std::array{26u, 1u, 3u, 0u}, std::array{26u, 0u, 3u, 1u}, std::array{27u, 0u, 2u, 0u},
        std::array{27u, 0u, 3u, 0u}, std::array{28u, 0u, 2u, 0u},
    };
    const std::array manor_pts{
        std::pair{85.5f, 28.f}, std::pair{54.f, 81.f + unit}, std::pair{52.f, 8.f},   std::pair{7.f, 16.f},
        std::pair{29.f, 50.f},  std::pair{53.f, 76.f},        std::pair{37.f, 76.f},  std::pair{48.f, 42.f},
        std::pair{49.f, 37.f},  std::pair{59.f, 38.f},        std::pair{41.5f, 80.f}, std::pair{39.5f, 37.f},
        std::pair{27.f, 28.5f}, std::pair{23.5f, 37.f},       std::pair{9.f, 64.f},   std::pair{13.5f, 3.f},
        std::pair{57.f, 72.f},  std::pair{32.5f, 52.f},       std::pair{35.f, 95.f},
    };
    const std::array manor_flags{
        bof3::u64{0},
        bit(7),
        bit(0x1f),
        bit(0x1f) | bit(0x20),
        bit(0x32),
        bit(0x32) | bit(7) | bit(0x34),
        bit(0x34) | bit(0x35),
        bit(0x2f) | bit(0x30),
        bit(0x25),
        bit(0x24),
        bit(0x19),
    };
    for (const auto& c : manor_cases) {
        for (const auto& [x, y] : manor_pts) {
            for (const auto f : manor_flags) {
                const auto expected = portable_manor_step(c[0], c[1], c[2], c[3], x, y, f);
                if (!check_manor(c[0], c[1], c[2], c[3], x, y, f, expected)) return false;
            }
        }
    }
    const std::array wyndia_pts{
        std::pair{33.f, 65.5f}, std::pair{92.f, 7.f},   std::pair{21.f, 52.f}, std::pair{3.f, 6.f},
        std::pair{3.f, 4.f},    std::pair{58.5f, 60.f}, std::pair{31.f, 2.5f}, std::pair{32.f, 76.5f},
        std::pair{10.5f, 36.f}, std::pair{5.f, 11.5f},  std::pair{15.f, 73.f},
    };
    const std::array wyndia_flags{
        bof3::u64{0}, bit(0), bit(1), bit(7), bit(21), bit(24), bit(26), bit(27), bit(27) | bit(28), bit(30),
    };
    for (bof3::u32 area : {37u, 41u, 50u, 51u, 69u, 71u, 99u}) {
        for (bof3::u32 cell : {0u, 2u, 3u}) {
            for (const auto& [x, y] : wyndia_pts) {
                for (const auto f : wyndia_flags) {
                    if (!check_wyndia(area, cell, x, y, f, portable_wyndia_step(area, cell, x, y, f))) return false;
                    if (wyndia_arrive(area, x, y, f) != portable_wyndia_arrive(area, x, y, f)) return false;
                }
            }
        }
    }
    for (bof3::u32 area : {71u, 99u}) {
        for (bof3::u32 cx : {34u, 35u, 36u}) {
            for (bof3::u32 cy : {78u, 79u, 80u}) {
                for (bof3::u32 facing = 0; facing < 8; ++facing) {
                    if (wyndia_cell(area, cx, cy, facing) != portable_wyndia_cell(area, cx, cy, facing)) return false;
                }
            }
        }
    }
    std::puts("Matched native SCENA02/SCENA03 step, arrive, and cell triggers across all boundaries");
    return true;
#else
    return rejected_bad;
#endif
}
