#include <bof3/compat/sea_voyage_ship.hpp>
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

bool check_sea_voyage_ship_triggers() {
    // SCENA10: Steel Beach, Angel Tower, Cliff Gaist, Machine Guild Dock, Junk Town, Tidal Caves.
    if (sea_step(75, 1, 0, true, 4.f, 108.f, 0) != SeaShipTrigger{4, 0x1e, 0, 0, 0, 0, 0, 0.f, 0.f, true, true})
        return false;
    if (sea_step(82, 0, 1, false, 35.f, 61.f, 0) != SeaShipTrigger{0, 0, 0, 0, 0, 0x10, 0, 0.f, 0.f, true, true})
        return false;
    if (sea_step(82, 0, 1, true, 35.f, 61.f, 0) != SeaShipTrigger{0xb, 0x23, 0x33, 0, 0, 0, 0, 0.f, 0.f, true, true})
        return false;
    if (sea_step(82, 0, 1, true, 69.5f, 35.f, bit(0x3d)) != SeaShipTrigger{0, 0, 7, 0, 0, 0, 0, 0.f, 0.f, false, false})
        return false;
    if (sea_step(120, 0, 1, true, 5.5f, 18.f, 0) != SeaShipTrigger{0xd, 0, 0x37, 0, 0, 0, 120, 38.f, 113.f, true, true})
        return false;
    if (sea_step(120, 5, 1, true, 43.5f, 116.f, bit(0x3b)) !=
        SeaShipTrigger{0xd, 0xa, 0, 0, 0, 0, 0, 0.f, 0.f, true, true})
        return false;
    if (sea_step(128, 0, 1, true, 25.f, 17.5f, bit(0xb)) !=
        SeaShipTrigger{4, 0x14, 0, 0, 0, 0, 0, 0.f, 0.f, true, true})
        return false;
    if (sea_step(128, 3, 1, true, 82.f, 8.f, bit(0xc)) != SeaShipTrigger{4, 0, 0, 0xc, 0, 0, 0, 0.f, 0.f, true, true})
        return false;

    if (sea_arrive(58, 0, 29.f, 48.f, bit(8)) != SeaShipTrigger{0, 0, 9, 0, 67, 10, 0, 0.f, 0.f, true, true})
        return false;
    if (sea_arrive(105, 0, 10.f, 29.f, 0) != SeaShipTrigger{12, 0, 0, 0, 0, 0, 0, 0.f, 0.f, true, true}) return false;
    if (sea_arrive(120, 5, 37.f, 116.5f, bit(59)) != SeaShipTrigger{13, 15, 0, 0, 0, 0, 0, 0.f, 0.f, false, true})
        return false;
    if (sea_arrive(128, 0, 33.f, 42.f, 0) != SeaShipTrigger{3, 0, 0, 0, 0, 0, 0, 0.f, 0.f, true, true}) return false;
    if (sea_arrive(128, 0, 31.f, 55.f, bit(11)) != SeaShipTrigger{4, 10, 0, 0, 0, 0, 0, 0.f, 0.f, true, true})
        return false;

    // SCENA11: Steel Beach Map arrive trigger (sea facing vs non-sea facing vs revisit).
    if (voyage_arrive(121, 0, 22.f, 10.f, 0) != SeaShipTrigger{1, 0, 0, 0, 0, 0, 0, 0.f, 0.f, true, true}) return false;
    if (voyage_arrive(121, 3, 22.f, 10.f, 0) != SeaShipTrigger{1, 0x32, 0, 0, 0, 0, 0, 0.f, 0.f, true, true})
        return false;
    if (voyage_arrive(121, 3, 22.f, 10.f, bit(0)) != SeaShipTrigger{1, 0x3c, 0, 0, 0, 0, 0, 0.f, 0.f, true, true})
        return false;

    // SCENA12: Black Ship Ammonite, Boat After Black Ship, Boost Counter, Ship Deck & Cell Triggers.
    if (ship_step(134, 32.f, 37.f, 100.f, 0) != SeaShipTrigger{9, 0xa, 1, 0, 0, 0, 0, 0.f, 0.f, true, true})
        return false;
    if (ship_step(134, 46.5f, 41.5f, 100.f, bit(1)) != SeaShipTrigger{9, 0x21, 0, 0, 0, 0, 0, 0.f, 0.f, true, true})
        return false;
    if (ship_step(133, 51.5f, 41.f, 0.f, 0) != SeaShipTrigger{4, 0xa, 0, 0, 0, 0, 0, 0.f, 0.f, true, true})
        return false;
    if (ship_step(136, 28.f, 8.f, 0.f, bit(0x25)) != SeaShipTrigger{5, 0x1b, 0, 0, 0, 0, 0, 0.f, 0.f, true, true})
        return false;
    if (ship_step(188, 28.5f, 4.f, 0.f, 0) != SeaShipTrigger{7, 5, 0, 0, 0, 0, 0, 0.f, 0.f, true, true}) return false;
    if (ship_step(188, 57.5f, 71.5f, 0.f, 0) != SeaShipTrigger{7, 5, 0, 0, 0, 0, 0, 0.f, 0.f, true, true}) return false;
    if (ship_step(188, 54.5f, 63.f, 0.f, 0) != SeaShipTrigger{7, 0xa, 0, 0, 0, 0, 0, 0.f, 0.f, true, true})
        return false;
    if (ship_arrive(121, 22.f, 10.f, bit(0)) != SeaShipTrigger{2, 0x3c, 0, 0, 0, 0, 0, 0.f, 0.f, true, true})
        return false;
    if (ship_cell(136, 0, 9, 89, 0) != SeaShipTrigger{5, 0, 0, 0, 0, 0, 0, 0.f, 0.f, true, true}) return false;
    if (ship_cell(136, 5, 9, 90, 0) != SeaShipTrigger{5, 5, 0, 0, 0, 0, 0, 0.f, 0.f, true, true}) return false;
    if (ship_cell(188, 0, 15, 59, 0) != SeaShipTrigger{7, 0, 0, 0, 0, 0, 0, 0.f, 0.f, true, true}) return false;
    if (ship_cell(188, 0, 15, 59, bit(42)) != SeaShipTrigger{}) return false;

    constexpr std::array bad_coords{-1.f, 32768.f, std::numeric_limits<bof3::f32>::quiet_NaN()};
    const bool rejected_bad = std::ranges::all_of(bad_coords, [](bof3::f32 bad) {
        return sea_step(75, 1, 0, true, bad, 108.f, 0) == SeaShipTrigger{} &&
               voyage_arrive(121, 0, bad, 10.f, 0) == SeaShipTrigger{} &&
               ship_step(134, bad, 37.f, 0.f, 0) == SeaShipTrigger{};
    });

#ifdef COMPAT_NATIVE_SEA_VOYAGE_SHIP
    if (!rejected_bad) return false;
    constexpr Probe sea_probes[] = {
        {75u, 1u, 4.f, 108.f, 0u},         {82u, 0u, 35.f, 61.f, 0u},           {82u, 0u, 69.5f, 35.f, bit(0x3d)},
        {120u, 0u, 5.5f, 18.f, 0u},        {120u, 5u, 43.5f, 116.f, bit(0x3b)}, {128u, 0u, 25.f, 17.5f, bit(0xb)},
        {128u, 3u, 82.f, 8.f, bit(0xc)},   {58u, 0u, 29.f, 48.f, bit(8)},       {105u, 0u, 10.f, 29.f, 0u},
        {120u, 5u, 37.f, 116.5f, bit(59)}, {128u, 0u, 33.f, 42.f, 0u},          {128u, 0u, 31.f, 55.f, bit(11)},
    };
    for (bof3::u32 facing : {0u, 1u, 3u, 5u, 7u}) {
        for (bool garr : {false, true}) {
            for (const auto& p : sea_probes) {
                for (bof3::f32 d : {-0.5f, 0.f, 0.5f}) {
                    if (sea_step(p.area, p.room, facing, garr, p.x + d, p.y + d, p.flags) !=
                        portable_sea_step(p.area, p.room, facing, garr, p.x + d, p.y + d, p.flags))
                        return false;
                    if (sea_arrive(p.area, p.room, p.x + d, p.y + d, p.flags) !=
                        portable_sea_arrive(p.area, p.room, p.x + d, p.y + d, p.flags))
                        return false;
                }
            }
        }
    }
    for (bof3::u32 facing : {0u, 2u, 6u, 7u}) {
        for (bof3::u64 f : {bof3::u64{0}, bit(0)}) {
            for (bof3::f32 d : {-0.5f, 0.f, 0.5f}) {
                if (voyage_arrive(121u, facing, 22.f + d, 10.f, f) !=
                    portable_voyage_arrive(121u, facing, 22.f + d, 10.f, f))
                    return false;
                if (ship_arrive(121u, 22.f + d, 10.f, f) != portable_ship_arrive(121u, 22.f + d, 10.f, f)) return false;
            }
        }
    }
    constexpr Probe ship_probes[] = {
        {134u, 0u, 32.f, 37.f, 0u},       {134u, 0u, 46.5f, 41.5f, bit(1)}, {133u, 0u, 51.5f, 41.f, 0u},
        {136u, 0u, 28.f, 8.f, bit(0x25)}, {188u, 0u, 28.5f, 4.f, 0u},       {188u, 0u, 57.5f, 71.5f, 0u},
        {188u, 0u, 54.5f, 63.f, 0u},
    };
    for (bof3::f32 z : {0.f, 512.f, 513.f}) {
        for (const auto& p : ship_probes) {
            for (bof3::f32 d : {-0.5f, 0.f, 0.5f}) {
                if (ship_step(p.area, p.x + d, p.y + d, z, p.flags) !=
                    portable_ship_step(p.area, p.x + d, p.y + d, z, p.flags))
                    return false;
            }
        }
    }
    for (bof3::u32 leader : {0u, 5u}) {
        for (bof3::u32 cy : {88u, 89u, 90u, 91u, 92u}) {
            if (ship_cell(136u, leader, 9u, cy, 0u) != portable_ship_cell(136u, leader, 9u, cy, 0u)) return false;
        }
        for (bof3::u64 f : {bof3::u64{0}, bit(42)}) {
            if (ship_cell(188u, leader, 15u, 59u, f) != portable_ship_cell(188u, leader, 15u, 59u, f)) return false;
        }
    }
    std::puts("Matched native SCENA10/SCENA11/SCENA12 step, arrive and cell triggers across all boundaries");
    return true;
#else
    return rejected_bad;
#endif
}
