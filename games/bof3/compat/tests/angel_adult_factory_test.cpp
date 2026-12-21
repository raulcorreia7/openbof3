#include <bof3/compat/angel_adult_factory.hpp>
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
    bof3::f32 x{};
    bof3::f32 y{};
    bof3::u64 flags{};
};
} // namespace

bool check_angel_adult_factory_triggers() {
    // SCENA07: Urkan Tapa, Angel Tower, Garr Fight, Tidal Caves, Fairy Village Dolphin, Mt. Zublo Gisshan.
    if (angel_step(74, 1, true, 52.5f, 20.f, bit(4)) != TimeskipTrigger{5, 0, 0, 0xffff, true, true}) return false;
    if (angel_step(82, 1, false, 35.f, 61.f, bit(4)) != TimeskipTrigger{0, 0, 0, 0xffff, true, true}) return false;
    if (angel_step(82, 1, true, 35.f, 61.f, bit(4)) != TimeskipTrigger{}) return false;
    if (angel_step(85, 1, true, 37.f, 28.5f, 0) != TimeskipTrigger{6, 5, 0, 2, true, true}) return false;
    if (angel_step(105, 5, true, 10.f, 30.f, 0) != TimeskipTrigger{8, 0, 0, 1, true, true}) return false;
    if (angel_step(175, 1, true, 30.f, 33.f, bit(0)) != TimeskipTrigger{2, 0, 0, 0xffff, true, true}) return false;
    if (gisshan_arrive(103, 74.f, 32.f, 0) != TimeskipTrigger{4, 0, 0, 0xffff, true, true}) return false;
    if (gisshan_arrive(103, 74.f, 32.f, bit(3)) != TimeskipTrigger{}) return false;

    // SCENA08: Dauna Mine Adult, Mt. Levett, Cedar Woods House memory, Farm, Ogre Road, Mikba Checkpoint.
    if (adult_step(1, 51.5f, 39.f, 0) != TimeskipTrigger{4, 5, 0, 0xffff, true, true}) return false;
    if (adult_step(1, 51.5f, 39.f, bit(6)) != TimeskipTrigger{5, 0, 0, 0xffff, true, true}) return false;
    if (adult_step(70, 56.5f, 47.f, 0) != TimeskipTrigger{0, 0, 22, 0xffff, false, false}) return false;
    if (adult_arrive(1, 1, 0, 28.f, 43.f, 0) != TimeskipTrigger{4, 0, 0, 0xffff, true, true}) return false;
    if (adult_arrive(12, 1, 0, 47.f, 31.f, bit(0xb)) != TimeskipTrigger{8, 10, 0, 0xffff, true, true}) return false;
    if (adult_arrive(12, 1, 0, 7.f, 19.f, bit(0xb)) != TimeskipTrigger{8, 20, 0, 0xffff, true, true}) return false;
    if (adult_arrive(13, 1, 0, 28.f, 3.5f, bit(0xf)) != TimeskipTrigger{9, 5, 0, 0xffff, true, true}) return false;
    if (adult_arrive(35, 1, 0, 70.f, 56.f, 0) != TimeskipTrigger{6, 0, 0, 0xffff, true, true}) return false;
    if (adult_arrive(43, 1, 0, 33.f, 16.f, bit(0x14)) != TimeskipTrigger{0xb, 0, 0, 0xffff, true, true}) return false;

    // SCENA09: Wyndia, Rhapala, Plant, Durandal, Hidden Factory, Angel Tower Garr Door.
    if (factory_step(37, 0, 1, 0, 33.f, 65.f, bit(0x2e)) != TimeskipTrigger{0xf, 0xf, 0, 0xffff, true, true})
        return false;
    if (factory_step(39, 0, 1, 0, 49.f, 40.f, 0) != TimeskipTrigger{0xf, 0x1e, 0, 0xffff, true, true}) return false;
    if (factory_step(41, 0, 1, 0, 64.f, 39.f, bit(0x38)) != TimeskipTrigger{0xf, 0x64, 0, 0xffff, true, true})
        return false;
    if (factory_step(46, 0, 1, 0, 15.f, 34.f, bit(0x23)) != TimeskipTrigger{0x10, 0, 0, 0xffff, true, true})
        return false;
    if (factory_step(49, 0, 1, 0, 39.f, 44.f, 0) != TimeskipTrigger{2, 0, 0x25, 0xffff, true, true}) return false;
    if (factory_step(49, 0, 1, 0, 78.f, 35.f, bit(2) | bit(4) | bit(0x1e)) !=
        TimeskipTrigger{0xe, 0, 0, 0xffff, true, true})
        return false;
    if (factory_step(59, 0, 1, 0, 71.f, 9.f, bit(0x3a)) != TimeskipTrigger{0xf, 0x82, 0, 0xffff, true, true})
        return false;
    if (factory_step(119, 0, 1, 0, 66.f, 60.f, bit(0x3d)) != TimeskipTrigger{8, 0x14, 0x15, 0xffff, true, true})
        return false;
    if (factory_step(119, 0, 1, 0, 10.f, 2.f, 0) != TimeskipTrigger{9, 0, 0, 0xffff, true, true}) return false;
    if (factory_step(82, 0, 1, 2, 35.f, 61.f, 0) != TimeskipTrigger{0xb, 0, 0, 0xffff, true, true}) return false;
    if (factory_step(82, 0, 1, 0, 35.f, 61.f, 0) != TimeskipTrigger{0, 0, 0, 0xffff, true, true}) return false;
    if (factory_step(82, 0, 1, 2, 35.f, 65.f, bit(0x20)) != TimeskipTrigger{0xb, 0x1e, 0x21, 0xffff, true, true})
        return false;

    constexpr std::array bad_coords{-1.f, 32768.f, std::numeric_limits<bof3::f32>::quiet_NaN()};
    const bool rejected_bad = std::ranges::all_of(bad_coords, [](bof3::f32 bad) {
        return angel_step(74, 1, true, bad, 20.f, bit(4)) == TimeskipTrigger{} &&
               adult_step(1, bad, 39.f, 0) == TimeskipTrigger{} &&
               factory_step(82, 0, 1, 2, bad, 61.f, 0) == TimeskipTrigger{};
    });

#ifdef COMPAT_NATIVE_ANGEL_ADULT_FACTORY
    if (!rejected_bad) return false;
    constexpr Probe angel_probes[] = {
        {74u, 52.5f, 20.f, bit(4)}, {82u, 35.f, 61.f, bit(4)},  {85u, 37.f, 28.5f, 0u},
        {105u, 10.f, 30.f, 0u},     {175u, 30.f, 33.f, bit(0)},
    };
    for (bof3::u32 facing : {0u, 1u, 3u, 5u, 7u}) {
        for (bool garr : {false, true}) {
            for (const auto& p : angel_probes) {
                for (bof3::f32 d : {-0.5f, 0.f, 0.5f}) {
                    if (angel_step(p.area, facing, garr, p.x + d, p.y + d, p.flags) !=
                        portable_angel_step(p.area, facing, garr, p.x + d, p.y + d, p.flags))
                        return false;
                }
            }
        }
    }
    for (const auto f : {bof3::u64{0}, bit(3)}) {
        for (bof3::f32 d : {-0.5f, 0.f, 0.5f}) {
            if (gisshan_arrive(103, 74.f + d, 32.f + d, f) != portable_gisshan_arrive(103, 74.f + d, 32.f + d, f))
                return false;
        }
    }
    constexpr Probe adult_probes[] = {
        {1u, 51.5f, 39.f, 0u},       {1u, 51.5f, 39.f, bit(6)},   {1u, 28.f, 43.f, 0u},
        {70u, 56.5f, 47.f, 0u},      {12u, 47.f, 31.f, bit(0xb)}, {12u, 7.f, 19.f, bit(0xb)},
        {13u, 28.f, 3.5f, bit(0xf)}, {35u, 70.f, 56.f, 0u},       {43u, 33.f, 16.f, bit(0x14)},
    };
    for (const auto& p : adult_probes) {
        for (bof3::f32 d : {-0.5f, 0.f, 0.5f}) {
            if (adult_step(p.area, p.x + d, p.y + d, p.flags) != portable_adult_step(p.area, p.x + d, p.y + d, p.flags))
                return false;
            if (adult_arrive(p.area, 1, 0, p.x + d, p.y + d, p.flags) !=
                portable_adult_arrive(p.area, 1, 0, p.x + d, p.y + d, p.flags))
                return false;
        }
    }
    constexpr Probe factory_probes[] = {
        {37u, 33.f, 65.f, bit(0x2e)}, {39u, 49.f, 40.f, 0u},         {41u, 64.f, 39.f, bit(0x38)},
        {46u, 15.f, 34.f, bit(0x23)}, {49u, 39.f, 44.f, 0u},         {49u, 78.f, 35.f, bit(2) | bit(4) | bit(0x1e)},
        {59u, 71.f, 9.f, bit(0x3a)},  {119u, 66.f, 60.f, bit(0x3d)}, {119u, 10.f, 2.f, 0u},
        {82u, 35.f, 61.f, 0u},        {82u, 35.f, 65.f, bit(0x20)},
    };
    for (bof3::u32 leader : {0u, 2u}) {
        for (const auto& p : factory_probes) {
            for (bof3::f32 d : {-0.5f, 0.f, 0.5f}) {
                if (factory_step(p.area, 0, 1, leader, p.x + d, p.y + d, p.flags) !=
                    portable_factory_step(p.area, 0, 1, leader, p.x + d, p.y + d, p.flags))
                    return false;
            }
        }
    }
    std::puts("Matched native SCENA07/SCENA08/SCENA09 step and arrive triggers across all boundaries");
    return true;
#else
    return rejected_bad;
#endif
}
