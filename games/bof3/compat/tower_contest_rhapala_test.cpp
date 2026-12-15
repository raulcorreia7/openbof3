#include <bof3/compat/tower_contest_rhapala.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <limits>

namespace {
using namespace bof3::compat;

constexpr std::uint64_t bit(unsigned index) noexcept {
    return std::uint64_t{1} << index;
}
} // namespace

bool check_tower_contest_rhapala_triggers() {
    // SCENA04: Momo's Tower step & Rocket launch cell.
    if (tower_step(40, 1, 88.f, 20.f, 0) != MidgameTrigger{1, 1, 2, 0, 0xffff, true, true}) return false;
    if (tower_step(40, 5, 88.f, 20.f, 0) != MidgameTrigger{}) return false;
    if (tower_step(40, 1, 88.f, 12.f, bit(2)) != MidgameTrigger{1, 0, 0, 0, 2, true, true}) return false;
    if (tower_step(40, 1, 77.5f, 24.f, bit(2)) != MidgameTrigger{1, 0, 0, 0, 3, true, true}) return false;
    if (tower_step(40, 1, 32.f, 36.5f, bit(2) | bit(3)) != MidgameTrigger{1, 0, 0, 0, 38, true, true}) return false;
    if (tower_step(40, 1, 32.f, 36.5f, bit(2) | bit(3) | bit(7)) != MidgameTrigger{}) return false;
    if (tower_cell(48, 0x83, 6, 5) != MidgameTrigger{2, 0, 0, 0, 0xffff, true, true}) return false;
    if (tower_cell(48, 0x84, 6, 5) != MidgameTrigger{2, 0, 0, 0, 0xffff, true, true}) return false;
    if (tower_cell(48, 0x83, 6, 1) != MidgameTrigger{}) return false;

    // SCENA05: Plant, Dump, Maekyss Gorge, Cafe, Contest Outer + Dump lever/gate cells.
    if (contest_step(49, 77.f, 35.f, bit(9)) != MidgameTrigger{7, 0, 0, 0, 0xffff, true, true}) return false;
    if (contest_step(52, 147.f, 6.f, 0) != MidgameTrigger{4, 0, 0, 0, 0xffff, true, true}) return false;
    if (contest_step(52, 132.f, 12.f, bit(5)) != MidgameTrigger{4, 20, 0, 0, 0xffff, true, true}) return false;
    if (contest_step(67, 29.f, 52.f, 0) != MidgameTrigger{11, 0, 0, 0, 0xffff, true, true}) return false;
    if (contest_step(68, 25.f, 36.f, 0) != MidgameTrigger{1, 0, 0, 0, 0xffff, true, true}) return false;
    if (contest_step(78, 40.5f, 127.f, bit(61)) != MidgameTrigger{19, 0, 0, 0, 0xffff, true, true}) return false;
    if (contest_step(78, 31.f, 113.f, bit(61)) != MidgameTrigger{20, 0, 0, 0, 0xffff, true, true}) return false;
    if (contest_step(78, 31.f, 113.f, bit(61) | bit(50)) != MidgameTrigger{22, 0, 0, 0, 0xffff, true, true})
        return false;
    if (contest_cell(52, 0x84, 0x10, 7, bit(6)) != MidgameTrigger{0, 1, 0, 0x26, 0xffff, true, true}) return false;
    if (contest_cell(52, 0x85, 0x13, 7, bit(6)) != MidgameTrigger{0, 0x19, 0, 0x25, 0xffff, true, true}) return false;
    if (contest_cell(52, 0x84, 0x10, 7, 0) != MidgameTrigger{}) return false;

    // SCENA06: Wyndia Castle, Rhapala Entrance, Maekyss Gorge, Lighthouse, Rhapala Dock + Lighthouse cells.
    if (rhapala_step(39, 49.f, 40.f, 0) != MidgameTrigger{2, 5, 0, 0, 0xffff, true, true}) return false;
    if (rhapala_step(39, 67.f, 55.f, bit(7)) != MidgameTrigger{3, 0, 8, 0, 0xffff, false, true}) return false;
    if (rhapala_step(57, 40.f, 82.f, bit(16)) != MidgameTrigger{5, 0, 0, 0, 0xffff, true, true}) return false;
    if (rhapala_step(67, 29.f, 31.f, 0) != MidgameTrigger{12, 0, 0, 0, 0xffff, true, true}) return false;
    if (rhapala_step(77, 48.f, 5.f, bit(39)) != MidgameTrigger{14, 0, 0, 0, 0xffff, true, true}) return false;
    if (rhapala_step(77, 28.f, 5.f, bit(39)) != MidgameTrigger{14, 20, 0, 0, 0xffff, true, true}) return false;
    if (rhapala_step(94, 67.f, 50.f, bit(13)) != MidgameTrigger{4, 10, 0, 0, 0xffff, true, true}) return false;
    if (rhapala_step(94, 28.f, 61.f, 0) != MidgameTrigger{4, 30, 0, 0, 0xffff, true, true}) return false;
    if (rhapala_step(94, 28.f, 61.f, bit(30)) != MidgameTrigger{10, 5, 0, 0, 0xffff, true, true}) return false;

    if (rhapala_cell(77, 0x5d, 0x34, 1, 0, 0, false) != MidgameTrigger{0xb, 0, 0, 0, 0xffff, true, true}) return false;
    if (rhapala_cell(77, 0x5d, 0x34, 1, 0, 0, true) != MidgameTrigger{0xb, 5, 0, 0, 0xffff, true, true}) return false;
    if (rhapala_cell(77, 0x5d, 0x2e, 1, 0, 0, false) != MidgameTrigger{0xd, 0, 0, 0, 0xffff, true, true}) return false;
    if (rhapala_cell(77, 0x74, 0x06, 1, 0, 0, false) != MidgameTrigger{15, 0, 0, 0, 0xffff, true, true}) return false;
    if (rhapala_cell(77, 0x74, 0x06, 1, bit(0x27), bit(5) | bit(6), false) !=
        MidgameTrigger{15, 5, 0, 0, 0xffff, true, true})
        return false;
    if (rhapala_cell(77, 0x74, 0x06, 1, bit(0x27) | bit(0x2c), bit(5) | bit(6), false) !=
        MidgameTrigger{15, 30, 0, 0, 0xffff, true, true})
        return false;

    // Out-of-domain coordinates.
    constexpr std::array bad_coords{-1.f, 32768.f, std::numeric_limits<float>::quiet_NaN()};
    const bool rejected_bad = std::ranges::all_of(bad_coords, [](float bad) {
        return tower_step(40, 1, bad, 20.f, 0) == MidgameTrigger{} &&
               contest_step(52, bad, 6.f, 0) == MidgameTrigger{} &&
               rhapala_step(77, bad, 5.f, bit(39)) == MidgameTrigger{};
    });

#ifdef COMPAT_NATIVE_TOWER_CONTEST_RHAPALA
    if (!rejected_bad) return false;
    for (unsigned facing = 0; facing < 8; ++facing) {
        for (const auto& [x, y] :
             std::array{std::pair{88.f, 20.f}, std::pair{88.f, 12.f}, std::pair{77.5f, 24.f}, std::pair{32.f, 36.5f}}) {
            for (const auto f : {std::uint64_t{0}, bit(2), bit(2) | bit(3), bit(2) | bit(3) | bit(7)}) {
                if (tower_step(40, facing, x, y, f) != portable_tower_step(40, facing, x, y, f)) return false;
            }
        }
        if (tower_cell(48, 0x83, 6, facing) != portable_tower_cell(48, 0x83, 6, facing)) return false;
    }
    for (unsigned area : {49u, 52u, 67u, 68u, 78u}) {
        for (const auto& [x, y] :
             std::array{std::pair{77.f, 35.f}, std::pair{147.f, 6.f}, std::pair{132.f, 12.f}, std::pair{29.f, 52.f},
                        std::pair{25.f, 36.f}, std::pair{40.5f, 127.f}, std::pair{31.f, 113.f}}) {
            for (const auto f : {std::uint64_t{0}, bit(5), bit(9), bit(61), bit(61) | bit(50)}) {
                if (contest_step(area, x, y, f) != portable_contest_step(area, x, y, f)) return false;
            }
        }
    }
    for (unsigned area : {39u, 57u, 67u, 77u, 94u}) {
        for (const auto& [x, y] :
             std::array{std::pair{49.f, 40.f}, std::pair{67.f, 55.f}, std::pair{40.f, 82.f}, std::pair{29.f, 31.f},
                        std::pair{48.f, 5.f}, std::pair{28.f, 5.f}, std::pair{67.f, 50.f}, std::pair{28.f, 61.f}}) {
            for (const auto f :
                 {std::uint64_t{0}, bit(7), bit(13), bit(16), bit(30), bit(39), bit(39) | bit(40) | bit(42)}) {
                if (rhapala_step(area, x, y, f) != portable_rhapala_step(area, x, y, f)) return false;
            }
        }
    }
    for (const bool flame : {false, true}) {
        for (const auto ev : {std::uint64_t{0}, bit(5) | bit(6)}) {
            for (const auto f : {std::uint64_t{0}, bit(39), bit(0x27), bit(0x27) | bit(0x2c)}) {
                for (const auto& [cx, cy] :
                     std::array{std::pair{0x5du, 0x34u}, std::pair{0x5du, 0x2eu}, std::pair{0x74u, 0x06u}}) {
                    if (rhapala_cell(77, cx, cy, 1, f, ev, flame) != portable_rhapala_cell(77, cx, cy, 1, f, ev, flame))
                        return false;
                }
            }
        }
    }
    std::puts("Matched native SCENA04/SCENA05/SCENA06 step and cell triggers across all boundaries");
    return true;
#else
    return rejected_bad;
#endif
}
