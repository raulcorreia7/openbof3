#include <bof3/compat/dragnier_desert_myria.hpp>
#include <bof3/types.hpp>

#include <algorithm>
#include <array>
#include <cstdio>
#include <initializer_list>
#include <limits>

namespace {
using namespace bof3::compat;

constexpr bof3::u64 bit(bof3::u32 index) noexcept {
    return bof3::u64{1} << index;
}

struct Probe {
    bof3::u32 area{};
    bof3::u32 room{};
    bof3::f32 x{};
    bof3::f32 y{};
    bof3::u64 flags{};
};
} // namespace

bool check_dragnier_desert_myria_triggers() {
    // SCENA13: Freighter, Portal, Steel Grave, Dragnier Surface, Elder Fight, Colony Outside, Kombinat.
    if (dragnier_step(86, 1, 0, 0, false, 66.5f, 58.f, 0) != EndgameTrigger{4, 20, 0, 0xff, 0, true, true})
        return false;
    if (dragnier_step(112, 4, 2, 0, false, 55.f, 51.f, 0) != EndgameTrigger{4, 0, 0, 0xff, 0, true, true}) return false;
    if (dragnier_step(127, 0, 0, 0, false, 3.5f, 7.f, 0) != EndgameTrigger{0, 0, 6, 0xff, 0, false, false})
        return false;
    if (dragnier_step(143, 0, 0, 0, false, 59.5f, 32.f, 0) != EndgameTrigger{6, 20, 0, 0xff, 0, true, true})
        return false;
    if (dragnier_step(143, 0, 0, 0, false, 59.5f, 32.f, bit(20) | bit(29)) !=
        EndgameTrigger{8, 5, 0, 0xff, 0, true, true})
        return false;
    if (dragnier_step(143, 1, 0, 0, false, 66.5f, 101.f, 0) != EndgameTrigger{6, 0, 0, 0xff, 0, true, true})
        return false;
    if (dragnier_step(144, 2, 0, 2, false, 37.f, 29.f, 0) != EndgameTrigger{0, 0, 0, 1, 1, true, true}) return false;
    if (dragnier_step(145, 0, 6, 0, true, 10.f, 99.f, 0) != EndgameTrigger{3, 20, 0, 9, 0, true, false}) return false;
    if (dragnier_step(151, 0, 0, 0, false, 20.5f, 20.f, 0) != EndgameTrigger{8, 4, 0, 0xff, 0, true, true})
        return false;
    if (dragnier_step(155, 0, 0, 0, false, 2.5f, 48.f, 0) != EndgameTrigger{2, 0, 0, 0xff, 0, true, true}) return false;
    if (dragnier_arrive(143, 0, 46.f, 32.f, bit(0x1c)) != EndgameTrigger{8, 0, 0, 0xff, 0, true, true}) return false;
    if (dragnier_arrive(145, 5, 64.f, 106.f, 0) != EndgameTrigger{0, 0, 0xa, 0xff, 0, false, false}) return false;

    // SCENA14: Caer Xhan Lift, Desert Camp, Ryu Dream First/Last, Eden Teepo Fight.
    if (desert_step(148, 4, false, 115.5f, 54.f, 0) != EndgameTrigger{4, 0, 0, 0xff, 0, true, true}) return false;
    if (desert_step(191, 0, true, 20.f, 20.f, bit(5)) != EndgameTrigger{2, 20, 0, 0xff, 0, true, true}) return false;
    if (desert_arrive(141, 0, false, 78.f, 10.f, 0) != EndgameTrigger{7, 0, 0, 0xff, 0, false, true}) return false;
    if (desert_arrive(141, 0, false, 72.f, 10.f, bit(21)) != EndgameTrigger{7, 1, 0, 0xff, 0, false, true})
        return false;
    if (desert_arrive(141, 1, true, 56.f, 50.f, 0) != EndgameTrigger{7, 3, 0, 0xff, 0, false, true}) return false;
    if (desert_arrive(142, 1, false, 20.f, 28.f, 0) != EndgameTrigger{7, 5, 0, 0xff, 0, false, true}) return false;
    if (desert_arrive(142, 3, false, 43.f, 39.f, 0) != EndgameTrigger{7, 10, 0, 0xff, 0, false, true}) return false;
    if (desert_arrive(148, 0, false, 19.f, 28.f, 0) != EndgameTrigger{4, 10, 0, 0xff, 0, true, true}) return false;
    if (desert_arrive(172, 0, false, 10.f, 63.f, 0) != EndgameTrigger{6, 10, 0, 0xff, 0, false, true}) return false;
    if (desert_arrive(191, 0, false, 30.f, 20.f, bit(8)) != EndgameTrigger{2, 0x1d, 0, 0xff, 0, true, true})
        return false;

    // SCENA15: Myria Station After Samples, Myria Room character swap & final visions/Teepo/Myria room entry.
    if (myria_step(173, 1, false, 10.f, 72.f, 0) != EndgameTrigger{3, 15, 0, 0xff, 0, false, true}) return false;
    if (myria_step(173, 2, false, 45.f, 122.f, 0) != EndgameTrigger{3, 0, 0, 0xff, 0, false, true}) return false;
    if (myria_step(174, 0, false, 65.5f, 35.f, 0) != EndgameTrigger{4, 0, 0, 0xff, 0, true, true}) return false;
    if (myria_arrive(174, 68.f, 3.f, 0) != EndgameTrigger{3, 0x14, 0, 0xff, 0, false, true}) return false;
    if (myria_arrive(174, 83.f, 47.f, bit(2)) != EndgameTrigger{3, 0x1e, 0, 0xff, 0, false, true}) return false;
    if (myria_arrive(174, 36.f, 58.f, bit(2) | bit(4)) != EndgameTrigger{3, 0x28, 0, 0xff, 0, false, true})
        return false;
    const auto base15 = bit(2) | bit(4) | bit(5);
    if (myria_arrive(174, 49.f, 39.f, base15) != EndgameTrigger{5, 0, 0, 0xff, 0, false, true}) return false;
    const auto all_friends = base15 | bit(12) | bit(13) | bit(14) | bit(15) | bit(16);
    if (myria_arrive(174, 49.f, 39.f, all_friends) != EndgameTrigger{5, 5, 0, 0xff, 0, false, true}) return false;

    constexpr std::array bad_coords{-1.f, 32768.f, std::numeric_limits<bof3::f32>::quiet_NaN()};
    const bool rejected_bad = std::ranges::all_of(bad_coords, [](bof3::f32 bad) {
        return dragnier_step(86, 1, 0, 0, false, bad, 58.f, 0) == EndgameTrigger{} &&
               desert_step(148, 4, false, bad, 54.f, 0) == EndgameTrigger{} &&
               myria_step(174, 0, false, bad, 35.f, 0) == EndgameTrigger{};
    });

#ifdef COMPAT_NATIVE_DRAGNIER_DESERT_MYRIA
    if (!rejected_bad) return false;
    constexpr Probe dragnier_probes[] = {
        {86u, 1u, 66.5f, 58.f, 0u},
        {112u, 4u, 55.f, 51.f, 0u},
        {127u, 0u, 3.5f, 7.f, 0u},
        {143u, 0u, 59.5f, 32.f, 0u},
        {143u, 0u, 59.5f, 32.f, bit(20) | bit(29)},
        {143u, 1u, 66.5f, 101.f, 0u},
        {144u, 2u, 37.f, 29.f, 0u},
        {144u, 2u, 37.f, 29.f, bit(0x18)},
        {144u, 2u, 37.f, 29.f, bit(0x18) | bit(0x19)},
        {144u, 2u, 37.f, 29.f, bit(0x18) | bit(0x19) | bit(0x1a)},
        {145u, 0u, 10.f, 99.f, 0u},
        {151u, 0u, 20.5f, 20.f, 0u},
        {155u, 0u, 2.5f, 48.f, 0u},
        {143u, 0u, 46.f, 32.f, bit(0x1c)},
        {145u, 5u, 64.f, 106.f, 0u},
    };
    for (bof3::u32 facing : {0u, 2u, 6u, 7u}) {
        for (bof3::u32 leader : {2u, 5u, 7u, 8u}) {
            for (const auto& p : dragnier_probes) {
                for (bof3::f32 d : {-0.5f, 0.f, 0.5f}) {
                    if (dragnier_step(p.area, p.room, facing, leader, true, p.x + d, p.y + d, p.flags) !=
                        portable_dragnier_step(p.area, p.room, facing, leader, true, p.x + d, p.y + d, p.flags))
                        return false;
                    if (dragnier_arrive(p.area, p.room, p.x + d, p.y + d, p.flags) !=
                        portable_dragnier_arrive(p.area, p.room, p.x + d, p.y + d, p.flags))
                        return false;
                }
            }
        }
    }
    constexpr Probe desert_probes[] = {
        {148u, 4u, 115.5f, 54.f, 0u},
        {191u, 0u, 20.f, 20.f, bit(5)},
        {141u, 0u, 78.f, 10.f, 0u},
        {141u, 0u, 72.f, 10.f, bit(21)},
        {141u, 0u, 63.f, 10.f, bit(21) | bit(22)},
        {141u, 1u, 56.f, 50.f, 0u},
        {141u, 1u, 44.f, 50.f, bit(25)},
        {142u, 1u, 20.f, 28.f, 0u},
        {142u, 3u, 43.f, 39.f, 0u},
        {148u, 0u, 19.f, 28.f, 0u},
        {172u, 0u, 10.f, 63.f, 0u},
        {191u, 0u, 30.f, 20.f, bit(8)},
    };
    for (bool flag : {false, true}) {
        for (const auto& p : desert_probes) {
            for (bof3::f32 d : {-0.5f, 0.f, 0.5f}) {
                if (desert_step(p.area, p.room, flag, p.x + d, p.y + d, p.flags) !=
                    portable_desert_step(p.area, p.room, flag, p.x + d, p.y + d, p.flags))
                    return false;
                if (desert_arrive(p.area, p.room, flag, p.x + d, p.y + d, p.flags) !=
                    portable_desert_arrive(p.area, p.room, flag, p.x + d, p.y + d, p.flags))
                    return false;
            }
        }
    }
    constexpr Probe myria_probes[] = {
        {173u, 1u, 10.f, 72.f, 0u},     {173u, 2u, 45.f, 122.f, 0u},         {174u, 0u, 65.5f, 35.f, 0u},
        {174u, 0u, 68.f, 3.f, 0u},      {174u, 0u, 83.f, 47.f, bit(2)},      {174u, 0u, 36.f, 58.f, bit(2) | bit(4)},
        {174u, 0u, 49.f, 39.f, base15}, {174u, 0u, 49.f, 39.f, all_friends},
    };
    for (bool ev81 : {false, true}) {
        for (const auto& p : myria_probes) {
            for (bof3::f32 d : {-0.5f, 0.f, 0.5f}) {
                if (myria_step(p.area, p.room, ev81, p.x + d, p.y + d, p.flags) !=
                    portable_myria_step(p.area, p.room, ev81, p.x + d, p.y + d, p.flags))
                    return false;
                if (myria_arrive(p.area, p.x + d, p.y + d, p.flags) !=
                    portable_myria_arrive(p.area, p.x + d, p.y + d, p.flags))
                    return false;
            }
        }
    }
    std::puts("Matched native SCENA13/SCENA14/SCENA15 step and arrive triggers across all boundaries");
    return true;
#else
    return rejected_bad;
#endif
}
